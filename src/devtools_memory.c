/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Memory and Card page (DESIGN.md 11.80): the RAM used,
 * cached and free as a bar, every process by the memory it holds (each
 * /proc/<pid>/status's VmRSS, about 3 ms for sixty processes, read twice a
 * second while the page is open), and the card: its size and on A a
 * Read/Write + 4 KB sync benchmark using a temporary file on the card
 * (removed immediately on completion or exit), with a performance rating
 * (Poor / Good / Excellent). */
#include "devtools_page.h"

#include "i18n.h"
#include "panel.h"
#include "uisound.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define MM_PROCS       48
#define MM_BENCH_MB    32
#define MM_CHUNK       (1 << 20)
#define MM_SYNC_OPS    16
#define MM_MIN_FREE_MB 64ULL

typedef struct { char name[24]; long kb; } mm_proc;

static struct {
	long     total, avail, cached;
	mm_proc  proc[MM_PROCS];
	int      nproc;
	int      sel, top;
	unsigned read_at;
	char     dev[64];                /* the card's partition, "/dev/mmcblk0p3" */
	char     card[64];               /* its size */
	/* the benchmark: its thread, cancel flag, stage (1=write, 2=read, 3=sync),
	 * progress (0..1000), read/write tenths of MB/s, 4K sync tenths of ms */
	SDL_Thread  *th;
	SDL_atomic_t done, cancel, stage, permille, read10, write10, sync10, failed;
	char         fail_msg[48];
	bool         ran;
} g_mm;

static bool is_vi(void) { return i18n_lang() == LANG_VI; }

static void bench_tmp_path(char *out, size_t n)
{
	snprintf(out, n, "%s/.retronos-card-bench.tmp", P_CARD);
}

static const char *grade_label(dt_card_grade g, bool vi)
{
	switch (g) {
	case DT_CARD_EXCELLENT: return vi ? "Tuyệt vời" : "Excellent";
	case DT_CARD_GOOD:      return vi ? "Tốt" : "Good";
	default:                return vi ? "Kém" : "Poor";
	}
}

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
		snprintf(g_mm.card, sizeof g_mm.card, "%s", is_vi() ? "Chưa gắn thẻ" : "Not Mounted");
}

static bool write_all(int fd, const char *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		ssize_t w = write(fd, buf + off, len - off);

		if (w < 0) {
			if (errno == EINTR) continue;
			return false;
		}
		if (w == 0) return false;
		off += (size_t)w;
	}
	return true;
}

static bool read_all_chunk(int fd, char *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		ssize_t r = read(fd, buf + off, len - off);

		if (r < 0) {
			if (errno == EINTR) continue;
			return false;
		}
		if (r == 0) return false;
		off += (size_t)r;
	}
	return true;
}

static void fail_bench(const char *msg)
{
	snprintf(g_mm.fail_msg, sizeof g_mm.fail_msg, "%s", msg);
	SDL_AtomicSet(&g_mm.failed, 1);
}

/* 32 MB sequential write + fsync, 32 MB uncached read, 16x 4 KB fdatasync */
static int card_bench(void *unused)
{
	const bool vi = is_vi();
	char tmp[512];
	char *buf = NULL;
	struct statvfs st;
	int fd = -1, mb, i;
	unsigned t0, ms;
	bool direct = false;

	(void)unused;
	bench_tmp_path(tmp, sizeof tmp);
	if (statvfs(P_CARD, &st) != 0 ||
	    (unsigned long long)st.f_bavail * st.f_frsize < MM_MIN_FREE_MB * 1024ULL * 1024ULL) {
		fail_bench(vi ? "Không đủ chỗ trống" : "Need 64 MB Free");
		goto out;
	}
	if (posix_memalign((void **)&buf, 4096, MM_CHUNK) != 0) {
		fail_bench(vi ? "Lỗi cấp phát RAM" : "Out of Memory");
		goto out;
	}
	for (i = 0; i < MM_CHUNK; i++)
		buf[i] = (char)(((unsigned)i * 131u + 17u) ^ ((unsigned)i >> 8));

	/* Stage 1: sequential write + fsync */
	SDL_AtomicSet(&g_mm.stage, 1);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		fail_bench(errno == EROFS ? (vi ? "Thẻ chỉ đọc" : "Read-Only Card")
		                          : (vi ? "Không ghi được" : "Write Failed"));
		goto out;
	}
	t0 = SDL_GetTicks();
	for (mb = 0; mb < MM_BENCH_MB; mb++) {
		if (SDL_AtomicGet(&g_mm.cancel)) goto out;
		if (!write_all(fd, buf, MM_CHUNK)) {
			fail_bench(vi ? "Lỗi ghi thẻ" : "Write Failed");
			goto out;
		}
		SDL_AtomicSet(&g_mm.permille, (mb + 1) * 350 / MM_BENCH_MB);
	}
	if (fsync(fd) != 0) {
		fail_bench(vi ? "Lỗi fsync" : "Sync Failed");
		goto out;
	}
	ms = SDL_GetTicks() - t0;
	SDL_AtomicSet(&g_mm.permille, 400);
	SDL_AtomicSet(&g_mm.write10, ms > 0 ? (int)((long long)MM_BENCH_MB * 10000 / ms) : 0);
#ifdef POSIX_FADV_DONTNEED
	(void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
	close(fd);
	fd = -1;

	/* Stage 2: sequential uncached read */
	SDL_AtomicSet(&g_mm.stage, 2);
#ifdef O_DIRECT
	fd = open(tmp, O_RDONLY | O_DIRECT);
	direct = (fd >= 0);
#endif
	if (fd < 0) {
		fd = open(tmp, O_RDONLY);
		direct = false;
#ifdef POSIX_FADV_DONTNEED
		if (fd >= 0) (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
	}
	if (fd < 0) {
		fail_bench(vi ? "Lỗi đọc thẻ" : "Read Failed");
		goto out;
	}
	t0 = SDL_GetTicks();
	for (mb = 0; mb < MM_BENCH_MB; mb++) {
		if (SDL_AtomicGet(&g_mm.cancel)) goto out;
		if (!read_all_chunk(fd, buf, MM_CHUNK)) {
			if (direct && mb == 0) {
				close(fd);
				direct = false;
				fd = open(tmp, O_RDONLY);
				if (fd >= 0) {
#ifdef POSIX_FADV_DONTNEED
					(void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
					t0 = SDL_GetTicks();
					if (read_all_chunk(fd, buf, MM_CHUNK)) {
						SDL_AtomicSet(&g_mm.permille, 400 + (mb + 1) * 400 / MM_BENCH_MB);
						continue;
					}
				}
			}
			fail_bench(vi ? "Lỗi đọc thẻ" : "Read Failed");
			goto out;
		}
		SDL_AtomicSet(&g_mm.permille, 400 + (mb + 1) * 400 / MM_BENCH_MB);
	}
	ms = SDL_GetTicks() - t0;
	SDL_AtomicSet(&g_mm.read10, ms > 0 ? (int)((long long)MM_BENCH_MB * 10000 / ms) : 0);
	close(fd);
	fd = -1;

	/* Stage 3: 4 KB sync write latency (real SRAM / save state cost) */
	SDL_AtomicSet(&g_mm.stage, 3);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || !write_all(fd, buf, 65536) || fdatasync(fd) != 0) {
		fail_bench(vi ? "Lỗi test 4K" : "4K Sync Failed");
		goto out;
	}
	t0 = SDL_GetTicks();
	for (i = 0; i < MM_SYNC_OPS; i++) {
		if (SDL_AtomicGet(&g_mm.cancel)) goto out;
		if (pwrite(fd, buf + ((i * 4096) & 0xFFFF), 4096, (off_t)(((i * 5) % 16) * 4096)) != 4096 ||
		    fdatasync(fd) != 0) {
			fail_bench(vi ? "Lỗi test 4K" : "4K Sync Failed");
			goto out;
		}
		SDL_AtomicSet(&g_mm.permille, 800 + (i + 1) * 200 / MM_SYNC_OPS);
	}
	ms = SDL_GetTicks() - t0;
	{
		int s10 = (int)((long long)ms * 10 / MM_SYNC_OPS);

		SDL_AtomicSet(&g_mm.sync10, s10 > 0 ? s10 : 1);
	}
	fprintf(stderr, "devtools: card: read %d.%d MB/s, write %d.%d MB/s, 4K sync %d.%d ms\n",
	        SDL_AtomicGet(&g_mm.read10) / 10, SDL_AtomicGet(&g_mm.read10) % 10,
	        SDL_AtomicGet(&g_mm.write10) / 10, SDL_AtomicGet(&g_mm.write10) % 10,
	        SDL_AtomicGet(&g_mm.sync10) / 10, SDL_AtomicGet(&g_mm.sync10) % 10);

out:
	if (fd >= 0) close(fd);
	unlink(tmp);
	free(buf);
	SDL_AtomicSet(&g_mm.stage, 0);
	SDL_AtomicSet(&g_mm.done, 1);
	return 0;
}

static bool bench_running(void) { return g_mm.th && !SDL_AtomicGet(&g_mm.done); }

static void rating_row_draw(app *a, int x, int y, int w, const char *label, const char *val, ds_rgb val_col)
{
	TTF_Font *f = ui_font(UI_F_META);
	const ds_theme *t = theme();
	const int mid = y + DT_ROW_H / 2;

	ui_text(a->r, f, label, x + DT_ROW_IN, ui_cap_y(f, mid), -1, dt_col(t->text_soft));
	ui_text_tabular(a->r, f, val, x + w - DT_ROW_IN, ui_cap_y(f, mid), 1, dt_col(val_col));
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	const bool vi = is_vi();
	SDL_Rect ro, rw;
	dt_row rows[MM_PROCS];
	char v[MM_PROCS][24], line[96];
	int i;

	dt_split(r, DT_READOUT_W, 6 * DT_ROW_H, &ro, &rw);
	/* the readout: used, cached and free; the bar; the card benchmark */
	if (g_mm.total > 0) {
		const long used = g_mm.total - g_mm.avail, w = ro.w - 2 * DT_ROW_IN;
		const int uw = (int)(w * used / g_mm.total), cw = (int)(w * g_mm.cached / g_mm.total);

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
		char rv[64], wv[64];
		const int pct = SDL_AtomicGet(&g_mm.permille) / 10;
		const int stg = SDL_AtomicGet(&g_mm.stage);
		const int r10 = SDL_AtomicGet(&g_mm.read10);
		const int w10 = SDL_AtomicGet(&g_mm.write10);
		const int s10 = SDL_AtomicGet(&g_mm.sync10);
		const bool busy = bench_running();
		const bool ok = g_mm.ran && !busy && !SDL_AtomicGet(&g_mm.failed);
		dt_row card = { vi ? "Thẻ nhớ" : "Card", g_mm.card, false };
		dt_row read_row = { vi ? "Đọc" : "Read", rv, false };
		dt_row write_row = { vi ? "Ghi" : "Write", wv, false };

		dt_row_draw(a, ro.x, ro.y + 2 * DT_ROW_H, ro.w, &card, false);
		if (busy) {
			const char *sn = stg == 1 ? (vi ? "Đang ghi" : "Writing")
			               : stg == 2 ? (vi ? "Đang đọc" : "Reading")
			                          : (vi ? "Test 4K" : "4K Sync");
			const int bw = ro.w - 2 * DT_ROW_IN;
			const int fw = bw * SDL_AtomicGet(&g_mm.permille) / 1000;

			snprintf(rv, sizeof rv, "%s %d%%", sn, pct);
			dt_row_draw(a, ro.x, ro.y + 3 * DT_ROW_H, ro.w, &read_row, false);
			ui_round_rect(a->r, &(SDL_Rect){ ro.x + DT_ROW_IN, ro.y + 4 * DT_ROW_H + DT_ROW_H / 2 - DS_GRID,
			                                 bw, 2 * DS_GRID }, DS_RADIUS_BAR, dt_col(t->track));
			if (fw > 0)
				ui_round_rect(a->r, &(SDL_Rect){ ro.x + DT_ROW_IN, ro.y + 4 * DT_ROW_H + DT_ROW_H / 2 - DS_GRID,
				                                 fw, 2 * DS_GRID }, DS_RADIUS_BAR, dt_col(t->accent_ink));
			rating_row_draw(a, ro.x, ro.y + 5 * DT_ROW_H, ro.w,
			                vi ? "Đánh giá" : "Rating", "—", t->text_dim);
		} else if (ok) {
			const dt_card_grade g = devtools_card_grade(r10, w10, s10);
			const ds_rgb gcol = g == DT_CARD_EXCELLENT ? t->accent_ink
			                  : g == DT_CARD_GOOD      ? t->text
			                                           : t->warning;

			snprintf(rv, sizeof rv, "%d.%d MB/s", r10 / 10, r10 % 10);
			snprintf(wv, sizeof wv, "%d.%d MB/s · 4K %d.%d ms", w10 / 10, w10 % 10, s10 / 10, s10 % 10);
			dt_row_draw(a, ro.x, ro.y + 3 * DT_ROW_H, ro.w, &read_row, false);
			dt_row_draw(a, ro.x, ro.y + 4 * DT_ROW_H, ro.w, &write_row, false);
			rating_row_draw(a, ro.x, ro.y + 5 * DT_ROW_H, ro.w,
			                vi ? "Đánh giá" : "Rating", grade_label(g, vi), gcol);
		} else if (g_mm.ran && SDL_AtomicGet(&g_mm.failed)) {
			snprintf(rv, sizeof rv, "%s", g_mm.fail_msg[0] ? g_mm.fail_msg : (vi ? "Lỗi test" : "Test Failed"));
			dt_row_draw(a, ro.x, ro.y + 3 * DT_ROW_H, ro.w, &read_row, false);
			rating_row_draw(a, ro.x, ro.y + 5 * DT_ROW_H, ro.w,
			                vi ? "Đánh giá" : "Rating", "—", t->warning);
		} else {
			snprintf(rv, sizeof rv, "%s", vi ? "Bấm A để test" : "Press A to Test");
			snprintf(wv, sizeof wv, "32 MB R/W + 4K Sync");
			dt_row_draw(a, ro.x, ro.y + 3 * DT_ROW_H, ro.w, &read_row, false);
			dt_row_draw(a, ro.x, ro.y + 4 * DT_ROW_H, ro.w, &write_row, false);
			rating_row_draw(a, ro.x, ro.y + 5 * DT_ROW_H, ro.w,
			                vi ? "Đánh giá" : "Rating", "—", t->text_dim);
		}
	}
	for (i = 0; i < g_mm.nproc; i++) {
		snprintf(v[i], sizeof v[i], "%ld.%ld MB", g_mm.proc[i].kb / 1024, g_mm.proc[i].kb % 1024 * 10 / 1024);
		rows[i] = (dt_row){ g_mm.proc[i].name, v[i], false };
	}
	rw.y += DS_GRID;
	rw.h -= DS_GRID;
	g_mm.top = dt_list(a, &rw, rows, g_mm.nproc, g_mm.sel, g_mm.top);
	dt_foot(a, r, (key_hint[]){ { "A", vi ? "Test thẻ nhớ" : "Measure Card" },
	                            { "Y", "Snapshot" }, { "L1/R1", "Page" }, { "B", "Back" } }, 4);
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
	char tmp[512];

	if (g_mm.th) {
		SDL_AtomicSet(&g_mm.cancel, 1);
		SDL_WaitThread(g_mm.th, NULL);
		g_mm.th = NULL;
	}
	bench_tmp_path(tmp, sizeof tmp);
	unlink(tmp);
}

static void keys(app *a)
{
	struct statvfs st;

	if (g_mm.nproc && in_repeat(&a->in, IN_UP)) g_mm.sel = list_step_heard(a, IN_UP, g_mm.nproc, g_mm.sel);
	if (g_mm.nproc && in_repeat(&a->in, IN_DOWN)) g_mm.sel = list_step_heard(a, IN_DOWN, g_mm.nproc, g_mm.sel);
	if (!a->in.pressed[IN_ACCEPT]) return;
	if (bench_running() || statvfs(P_CARD, &st) != 0) {
		uisound_play(DS_SOUND_DENY);
		return;
	}
	leave();
	SDL_AtomicSet(&g_mm.done, 0);
	SDL_AtomicSet(&g_mm.cancel, 0);
	SDL_AtomicSet(&g_mm.stage, 0);
	SDL_AtomicSet(&g_mm.failed, 0);
	SDL_AtomicSet(&g_mm.permille, 0);
	SDL_AtomicSet(&g_mm.read10, 0);
	SDL_AtomicSet(&g_mm.write10, 0);
	SDL_AtomicSet(&g_mm.sync10, 0);
	g_mm.fail_msg[0] = '\0';
	g_mm.ran = true;
	if (!(g_mm.th = SDL_CreateThread(card_bench, "devtools-card", NULL))) {
		fail_bench(is_vi() ? "Không tạo được luồng" : "Thread Failed");
		SDL_AtomicSet(&g_mm.done, 1);
	}
	uisound_play(DS_SOUND_ACCEPT);
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	int i;

	fprintf(f, "RAM: %ld kB, %ld kB available, %ld kB cached\n", g_mm.total, g_mm.avail, g_mm.cached);
	if (g_mm.ran && !bench_running() && !SDL_AtomicGet(&g_mm.failed)) {
		const int r10 = SDL_AtomicGet(&g_mm.read10);
		const int w10 = SDL_AtomicGet(&g_mm.write10);
		const int s10 = SDL_AtomicGet(&g_mm.sync10);

		fprintf(f, "Card: %s, %s, Read %d.%d MB/s, Write %d.%d MB/s, 4K sync %d.%d ms, Rating: %s\n",
		        g_mm.dev[0] ? g_mm.dev : "-", g_mm.card,
		        r10 / 10, r10 % 10, w10 / 10, w10 % 10, s10 / 10, s10 % 10,
		        grade_label(devtools_card_grade(r10, w10, s10), false));
	} else {
		fprintf(f, "Card: %s, %s, Not Measured\n", g_mm.dev[0] ? g_mm.dev : "-", g_mm.card);
	}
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
	unsigned key = (unsigned)(g_mm.sel * 1000 + SDL_AtomicGet(&g_mm.permille) + SDL_AtomicGet(&g_mm.stage) * 10000) +
	               (unsigned)SDL_AtomicGet(&g_mm.read10) + (unsigned)SDL_AtomicGet(&g_mm.write10);

	if (now - g_mm.read_at >= DS_MS_DEV_READ) {
		read_all();
		g_mm.read_at = now;
	}
	redraw_at(bench_running() ? now + 50 : g_mm.read_at + DS_MS_DEV_READ);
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
