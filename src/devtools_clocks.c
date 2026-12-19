/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Clocks page (DESIGN.md 11.80): the CPU's clock large,
 * the step it is on of every step it has and its governor, its last 15
 * seconds, then each other clock the kernel scales (every devfreq device:
 * the GPU's, the memory's), the same way, live twice a second. Read from
 * cpufreq and devfreq as the kernel writes them; nothing is set here. */
#include "devtools_page.h"

#include "pace.h"
#include "panel.h"
#include "uisound.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#define CK_STEPS 32
#define CK_DEVS  6
#define CK_HIST  30

typedef struct {
	char name[48];      /* the device's folder: "ff400000.gpu", "dmc" */
	int  mhz[CK_STEPS];
	int  n, cur;        /* its steps, and the one on (by its MHz) */
	int  now_mhz;
	char gov[32];
} ck_clock;

static struct {
	ck_clock cpu;
	ck_clock dev[CK_DEVS];
	int      ndev;
	long     switches;
	float    hist[CK_HIST];
	int      nhist;
	unsigned read_at;
} g_ck;

static int step_of(const ck_clock *c)
{
	int i, best = -1;

	for (i = 0; i < c->n; i++)
		if (best < 0 || abs(c->mhz[i] - c->now_mhz) < abs(c->mhz[best] - c->now_mhz)) best = i;
	return best;
}

/* The CPU's: policy0's, or cpu0's where the kernel has no policies */
static void cpu_read(void)
{
	static const char *const BASE[] = { "/sys/devices/system/cpu/cpufreq/policy0",
	                                    "/sys/devices/system/cpu/cpu0/cpufreq" };
	char abs[128], v[512];
	long x;
	size_t b;

	memset(&g_ck.cpu, 0, sizeof g_ck.cpu);
	snprintf(g_ck.cpu.name, sizeof g_ck.cpu.name, "CPU");
	for (b = 0; b < sizeof BASE / sizeof BASE[0]; b++) {
		snprintf(abs, sizeof abs, "%s/scaling_cur_freq", BASE[b]);
		if (!dt_read(abs, v, sizeof v) || !devtools_long(v, &x)) continue;
		g_ck.cpu.now_mhz = (int)((x + 500) / 1000);
		snprintf(abs, sizeof abs, "%s/scaling_available_frequencies", BASE[b]);
		if (dt_read_all(abs, v, sizeof v) > 0) g_ck.cpu.n = devtools_freqs(v, 1000, g_ck.cpu.mhz, CK_STEPS);
		snprintf(abs, sizeof abs, "%s/scaling_governor", BASE[b]);
		dt_read(abs, g_ck.cpu.gov, sizeof g_ck.cpu.gov);
		snprintf(abs, sizeof abs, "%s/stats/total_trans", BASE[b]);
		g_ck.switches = dt_read(abs, v, sizeof v) && devtools_long(v, &x) ? x : -1;
		break;
	}
	g_ck.cpu.cur = step_of(&g_ck.cpu);
}

static void devs_read(void)
{
	char path[512];
	DIR *d = opendir(dt_path("/sys/class/devfreq", path, sizeof path));
	struct dirent *e;

	g_ck.ndev = 0;
	while (d && (e = readdir(d)) && g_ck.ndev < CK_DEVS) {
		ck_clock *c = &g_ck.dev[g_ck.ndev];
		char abs[200], v[512];
		long x;

		if (e->d_name[0] == '.') continue;
		memset(c, 0, sizeof *c);
		snprintf(c->name, sizeof c->name, "%.47s", e->d_name);
		snprintf(abs, sizeof abs, "/sys/class/devfreq/%s/cur_freq", e->d_name);
		if (!dt_read(abs, v, sizeof v) || !devtools_long(v, &x)) continue;
		c->now_mhz = (int)((x + 500000) / 1000000);
		snprintf(abs, sizeof abs, "/sys/class/devfreq/%s/available_frequencies", e->d_name);
		if (dt_read_all(abs, v, sizeof v) > 0) c->n = devtools_freqs(v, 1000000, c->mhz, CK_STEPS);
		snprintf(abs, sizeof abs, "/sys/class/devfreq/%s/governor", e->d_name);
		dt_read(abs, c->gov, sizeof c->gov);
		c->cur = step_of(c);
		g_ck.ndev++;
	}
	if (d) closedir(d);
}

static void read_all(void)
{
	cpu_read();
	devs_read();
	if (g_ck.nhist == CK_HIST) memmove(g_ck.hist, g_ck.hist + 1, (CK_HIST - 1) * sizeof g_ck.hist[0]);
	else g_ck.nhist++;
	g_ck.hist[g_ck.nhist - 1] = (float)g_ck.cpu.now_mhz;
}

/* A clock's block: its name and governor, its MHz, its step of its steps */
static int block(app *a, int x, int y, int w, const ck_clock *c, bool big)
{
	const ds_theme *t = theme();
	char mhz[32], of[64];
	int h;

	snprintf(mhz, sizeof mhz, "%d MHz", c->now_mhz);
	if (c->n) snprintf(of, sizeof of, "%s \xc2\xb7 %d of %d", c->gov[0] ? c->gov : "-", c->cur + 1, c->n);
	else snprintf(of, sizeof of, "%s", c->gov[0] ? c->gov : "-");
	dt_line_draw(a, x, y, c->name, t->text_soft, -1);
	dt_line_draw(a, x + w, y, of, t->text_dim, 1);
	y += ui_font_line(UI_F_META) + DS_GRID;
	if (big) {
		ui_text_tabular(a->r, ui_font(UI_F_TITLE), mhz, x, ui_line_y(UI_F_TITLE, y), -1, dt_col(t->text));
		h = ui_font_line(UI_F_TITLE) + DS_GRID;
	} else {
		dt_line_draw(a, x, y, mhz, t->text, -1);
		h = ui_font_line(UI_F_META) + DS_GRID;
	}
	if (c->n) dt_steps(a, x, y + h, w, c->n, c->cur);
	return ui_font_line(UI_F_META) + DS_GRID + h + 2 * DS_GRID + 2;
}

static void body(app *a, const SDL_Rect *r)
{
	SDL_Rect ro, rw;
	const int cpu_h = ui_font_line(UI_F_META) + ui_font_line(UI_F_TITLE) + 5 * DS_GRID + 2;
	int y, i;

	dt_split(r, DT_READOUT_W, cpu_h + 7 * DS_GRID, &ro, &rw);
	y = ro.y + block(a, ro.x + DT_ROW_IN, ro.y, ro.w - 2 * DT_ROW_IN, &g_ck.cpu, true);
	if (g_ck.cpu.n) {
		dt_spark(a, ro.x + DT_ROW_IN, y + DS_GRID, ro.w - 2 * DT_ROW_IN, 4 * DS_GRID, g_ck.hist, g_ck.nhist,
		         (float)g_ck.cpu.mhz[0], (float)g_ck.cpu.mhz[g_ck.cpu.n - 1]);
	}
	y = rw.y + DS_GRID;
	for (i = 0; i < g_ck.ndev && y + 10 * DS_GRID <= rw.y + rw.h; i++)
		y += block(a, rw.x + DT_ROW_IN, y, rw.w - 2 * DT_ROW_IN, &g_ck.dev[i], false) + DS_GRID;
	if (g_ck.switches >= 0 && y + DT_ROW_H <= rw.y + rw.h) {
		char line[64];

		snprintf(line, sizeof line, "%ld CPU switches", g_ck.switches);
		dt_line_draw(a, rw.x + DT_ROW_IN, y, line, theme()->text_dim, -1);
	}
	dt_foot(a, r, (key_hint[]){ { "Y", "Snapshot" }, { "L1/R1", "Page" }, { "B", "Back" } }, 3);
}

static void enter(void)
{
	g_ck.nhist = 0;
	read_all();
	g_ck.read_at = plat_now_ms();
}

static void leave(void) { }

static void keys(app *a)
{
	int b;

	for (b = 0; b < IN_COUNT; b++)
		if (a->in.pressed[b] && (b == IN_ACCEPT || b == IN_UP || b == IN_DOWN || b == IN_LEFT || b == IN_RIGHT))
			uisound_play(DS_SOUND_EDGE);
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	const ck_clock *all[1 + CK_DEVS];
	int i, k, n = 0;

	all[n++] = &g_ck.cpu;
	for (i = 0; i < g_ck.ndev; i++) all[n++] = &g_ck.dev[i];
	for (i = 0; i < n; i++) {
		fprintf(f, "%s: %d MHz, %s, steps", all[i]->name, all[i]->now_mhz, all[i]->gov);
		for (k = 0; k < all[i]->n; k++) fprintf(f, " %d", all[i]->mhz[k]);
		fprintf(f, "\n");
	}
	if (g_ck.switches >= 0) fprintf(f, "CPU switches: %ld\n", g_ck.switches);
}

static void line(char *out, size_t n)
{
	cpu_read();
	if (g_ck.cpu.now_mhz) snprintf(out, n, "CPU %d MHz", g_ck.cpu.now_mhz);
	else snprintf(out, n, "Not Read");
}

static unsigned tick(unsigned now)
{
	unsigned key;
	int i;

	if (now - g_ck.read_at >= DS_MS_DEV_READ) {
		read_all();
		g_ck.read_at = now;
	}
	redraw_at(g_ck.read_at + DS_MS_DEV_READ);
	key = (unsigned)g_ck.cpu.now_mhz * 31u + (unsigned)g_ck.switches;
	for (i = 0; i < g_ck.ndev; i++) key = key * 31u + (unsigned)g_ck.dev[i].now_mhz;
	return key + (unsigned)g_ck.nhist;
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	int i;

	if (strcmp(what, "clocks")) return false;
	enter();
	/* fifteen seconds of a menu's steps */
	for (i = 0; i < CK_HIST && g_ck.cpu.n; i++)
		g_ck.hist[i] = (float)g_ck.cpu.mhz[(i / 4) % 2 ? g_ck.cpu.n - 1 : g_ck.cpu.n / 3];
	g_ck.nhist = g_ck.cpu.n ? CK_HIST : 0;
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_clocks_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
