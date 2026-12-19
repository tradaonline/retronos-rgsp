/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Memory and Card page (DESIGN.md 11.80): the RAM used,
 * cached and free as a bar, every process by the memory it holds (each
 * /proc/<pid>/status's VmRSS, about 3 ms for sixty processes, read twice a
 * second while the page is open), and the card: what it is, its size, and
 * on A its read speed, 64 MB read straight from its partition past the page
 * cache (O_DIRECT) on a thread of its own, the bar filling as it goes.
 * Nothing is written. */
#include "devtools_page.h"

#include "panel.h"
#include "uisound.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define MM_PROCS   48
#define MM_READ_MB 64
#define MM_CHUNK   (1 << 20)

typedef struct { char name[24]; long kb; } mm_proc;

static struct {
	long     total, avail, cached;
	mm_proc  proc[MM_PROCS];
	int      nproc;
	int      sel, top;
	unsigned read_at;
	char     dev[64];                /* the card's partition, "/dev/mmcblk0p3" */
	char     card[64];               /* its name and size */
	/* the read: its thread, how far (0 to 1000), its MB/s in tenths */
	SDL_Thread  *th;
	SDL_atomic_t done, permille, speed10, failed;
	bool         ran;
} g_mm;

static int proc_cmp(const void *a, const void *b)
{
	const mm_proc *x = a, *y = b;

	return x->kb < y->kb ? 1 : x->kb > y->kb ? -1 : strcmp(x->name, y->name);
}

static void read_all(void)
{
	static char text[4096];
	char path[512];
	DIR *d;
	struct dirent *e;

	if (dt_read_all("/proc/meminfo", text, sizeof text) < 0 ||
	    !devtools_meminfo(text, &g_mm.total, &g_mm.avail, &g_mm.cached))
		g_mm.total = 0;
	g_mm.nproc = 0;
	d = opendir(dt_path("/proc", path, sizeof path));
	while (d && (e = readdir(d))) {
		char abs[64];
		mm_proc p;

		if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
		snprintf(abs, sizeof abs, "/proc/%s/status", e->d_name);
		if (dt_read_all(abs, text, sizeof text) < 0 || !devtools_proc_status(text, p.name, sizeof p.name, &p.kb) ||
		    p.kb <= 0)
			continue;
		if (g_mm.nproc < MM_PROCS) g_mm.proc[g_mm.nproc++] = p;
		else {
			/* the smallest goes when a bigger comes */
			int k, least = 0;

			for (k = 1; k < MM_PROCS; k++) if (g_mm.proc[k].kb < g_mm.proc[least].kb) least = k;
			if (p.kb > g_mm.proc[least].kb) g_mm.proc[least] = p;
		}
	}
	if (d) closedir(d);
	qsort(g_mm.proc, (size_t)g_mm.nproc, sizeof g_mm.proc[0], proc_cmp);
}

/* The card's partition, from the mounts: the one mounted at the card */
static void card_find(void)
{
	static char text[8192];
	char *line, *save = NULL;
	struct statvfs st;

	g_mm.dev[0] = '\0';
	if (dt_read_all("/proc/mounts", text, sizeof text) > 0)
		for (line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
			char dev[64], at[256];

			if (sscanf(line, "%63s %255s", dev, at) == 2 && !strcmp(at, P_CARD) && !strncmp(dev, "/dev/", 5))
				snprintf(g_mm.dev, sizeof g_mm.dev, "%s", dev);
		}
	if (statvfs(P_CARD, &st) == 0)
		snprintf(g_mm.card, sizeof g_mm.card, "%.1f GB", (double)st.f_blocks * st.f_frsize / 1e9);
	else
		snprintf(g_mm.card, sizeof g_mm.card, "Not Mounted");
}

/* 64 MB read from the partition's start past the page cache, timed */
static int card_read(void *unused)
{
	char *buf = NULL;
	int fd, mb = 0;
	unsigned t0;

	(void)unused;
#ifdef O_DIRECT
	fd = open(g_mm.dev, O_RDONLY | O_DIRECT);
#else
	fd = open(g_mm.dev, O_RDONLY);
#endif
	if (fd < 0 || posix_memalign((void **)&buf, 4096, MM_CHUNK) != 0) {
		if (fd >= 0) close(fd);
		SDL_AtomicSet(&g_mm.failed, 1);
		SDL_AtomicSet(&g_mm.done, 1);
		return 0;
	}
	t0 = SDL_GetTicks();
	for (mb = 0; mb < MM_READ_MB; mb++) {
		if (read(fd, buf, MM_CHUNK) != MM_CHUNK) break;
		SDL_AtomicSet(&g_mm.permille, (mb + 1) * 1000 / MM_READ_MB);
	}
	{
		const unsigned ms = SDL_GetTicks() - t0;

		if (mb == MM_READ_MB && ms > 0) SDL_AtomicSet(&g_mm.speed10, (int)((long)MM_READ_MB * 10000 / ms));
		else SDL_AtomicSet(&g_mm.failed, 1);
		fprintf(stderr, "devtools: card: %d MB read from %s in %u ms\n", mb, g_mm.dev, ms);
	}
	free(buf);
	close(fd);
	SDL_AtomicSet(&g_mm.done, 1);
	return 0;
}

static bool reading(void) { return g_mm.th && !SDL_AtomicGet(&g_mm.done); }

static void card_value(char *out, size_t n)
{
	if (reading()) snprintf(out, n, "Reading %d%%", SDL_AtomicGet(&g_mm.permille) / 10);
	else if (g_mm.ran && SDL_AtomicGet(&g_mm.failed)) snprintf(out, n, "Could Not Read");
	else if (g_mm.ran) snprintf(out, n, "Read %d.%d MB/s", SDL_AtomicGet(&g_mm.speed10) / 10,
	                            SDL_AtomicGet(&g_mm.speed10) % 10);
	else snprintf(out, n, g_mm.dev[0] ? "A Measures" : "No Partition");
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	SDL_Rect ro, rw;
	dt_row rows[MM_PROCS];
	char v[MM_PROCS][24], line[96];
	int i;

	dt_split(r, DT_READOUT_W, 4 * DT_ROW_H, &ro, &rw);
	/* the readout: used, cached and free; the bar; the card */
	if (g_mm.total > 0) {
		const long used = g_mm.total - g_mm.avail, w = ro.w - 2 * DT_ROW_IN;
		const int uw = (int)(w * used / g_mm.total), cw = (int)(w * g_mm.cached / g_mm.total);

		/* used of all; the bar shows the cached part in **text-dim**
		 * after the used, and the snapshot says each */
		snprintf(line, sizeof line, "%ld of %ld MB used", used / 1024, g_mm.total / 1024);
		dt_fits(ui_font(UI_F_META), line, ro.w - 2 * DT_ROW_IN);
		dt_line_draw(a, ro.x + DT_ROW_IN, ro.y, line, t->text, -1);
		ui_round_rect(a->r, &(SDL_Rect){ ro.x + DT_ROW_IN, ro.y + DT_ROW_H, (int)w, 3 * DS_GRID }, DS_RADIUS_BAR,
		              dt_col(t->track));
		ui_round_rect(a->r, &(SDL_Rect){ ro.x + DT_ROW_IN, ro.y + DT_ROW_H, uw, 3 * DS_GRID }, DS_RADIUS_BAR,
		              dt_col(t->accent_ink));
		if (cw > 0 && uw + cw <= w)
			ui_round_rect(a->r, &(SDL_Rect){ ro.x + DT_ROW_IN + uw, ro.y + DT_ROW_H, cw, 3 * DS_GRID }, 0,
			              dt_col(t->text_dim));
	}
	{
		char val[64];
		dt_row card = { "Card", g_mm.card, false };
		dt_row speed = { "Speed", val, false };

		card_value(val, sizeof val);
		dt_row_draw(a, ro.x, ro.y + 2 * DT_ROW_H, ro.w, &card, false);
		dt_row_draw(a, ro.x, ro.y + 3 * DT_ROW_H, ro.w, &speed, false);
	}
	for (i = 0; i < g_mm.nproc; i++) {
		snprintf(v[i], sizeof v[i], "%ld.%ld MB", g_mm.proc[i].kb / 1024, g_mm.proc[i].kb % 1024 * 10 / 1024);
		rows[i] = (dt_row){ g_mm.proc[i].name, v[i], false };
	}
	rw.y += DS_GRID;
	rw.h -= DS_GRID;
	g_mm.top = dt_list(a, &rw, rows, g_mm.nproc, g_mm.sel, g_mm.top);
	dt_foot(a, r, (key_hint[]){ { "A", "Measure Card" }, { "Y", "Snapshot" }, { "L1/R1", "Page" },
	                            { "B", "Back" } }, 4);
}

static void enter(void)
{
	g_mm.sel = g_mm.top = 0;
	read_all();
	card_find();
	g_mm.read_at = plat_now_ms();
}

static void leave(void)
{
	if (g_mm.th) {
		SDL_WaitThread(g_mm.th, NULL);
		g_mm.th = NULL;
	}
}

static void keys(app *a)
{
	if (g_mm.nproc && in_repeat(&a->in, IN_UP)) g_mm.sel = list_step_heard(a, IN_UP, g_mm.nproc, g_mm.sel);
	if (g_mm.nproc && in_repeat(&a->in, IN_DOWN)) g_mm.sel = list_step_heard(a, IN_DOWN, g_mm.nproc, g_mm.sel);
	if (!a->in.pressed[IN_ACCEPT]) return;
	if (reading() || !g_mm.dev[0]) {
		uisound_play(DS_SOUND_DENY);
		return;
	}
	leave();
	SDL_AtomicSet(&g_mm.done, 0);
	SDL_AtomicSet(&g_mm.failed, 0);
	SDL_AtomicSet(&g_mm.permille, 0);
	g_mm.ran = true;
	if (!(g_mm.th = SDL_CreateThread(card_read, "devtools-card", NULL))) {
		SDL_AtomicSet(&g_mm.failed, 1);
		SDL_AtomicSet(&g_mm.done, 1);
	}
	uisound_play(DS_SOUND_ACCEPT);
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	char val[64];
	int i;

	card_value(val, sizeof val);
	fprintf(f, "RAM: %ld kB, %ld kB available, %ld kB cached\n", g_mm.total, g_mm.avail, g_mm.cached);
	fprintf(f, "Card: %s, %s, %s\n", g_mm.dev[0] ? g_mm.dev : "-", g_mm.card, val);
	fprintf(f, "\nProcesses (VmRSS, kB):\n");
	for (i = 0; i < g_mm.nproc; i++) fprintf(f, "%s\t%ld\n", g_mm.proc[i].name, g_mm.proc[i].kb);
}

static void line(char *out, size_t n)
{
	static char text[4096];
	long total, avail, cached;

	if (dt_read_all("/proc/meminfo", text, sizeof text) > 0 && devtools_meminfo(text, &total, &avail, &cached))
		snprintf(out, n, "%ld of %ld MB", (total - avail) / 1024, total / 1024);
	else
		snprintf(out, n, "Not Read");
}

static unsigned tick(unsigned now)
{
	unsigned key = (unsigned)(g_mm.sel * 1000 + SDL_AtomicGet(&g_mm.permille)) + (unsigned)SDL_AtomicGet(&g_mm.speed10);

	if (now - g_mm.read_at >= DS_MS_DEV_READ) {
		read_all();
		g_mm.read_at = now;
	}
	redraw_at(reading() ? now + 50 : g_mm.read_at + DS_MS_DEV_READ);
	return key * 31u + (unsigned)(g_mm.total - g_mm.avail) + (unsigned)(g_mm.nproc ? g_mm.proc[0].kb : 0);
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "memory")) return false;
	enter();
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_memory_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
