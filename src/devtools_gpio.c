/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' GPIO page (DESIGN.md 11.80): every line the handheld's
 * device tree names (src/device/<id>_gpio.h, its profile's `gpio`), with
 * its direction and state as the kernel says them now (src/devtools.h,
 * devtools_gpio_read), 1 for active: the pin's level turned by its
 * active-low (devtools_gpio_active), so a key held down reads 1 on a line
 * that goes low for it. Read twice a second while the page is open. It
 * only reads: nothing here writes a line. */
#include "devtools_page.h"

#include "ds/mark.h"        /* ds_more */
#include "panel.h"
#include "uisound.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/mount.h>
#endif

/* The most lines a table has */
#define GP_MAX      48
/* The kernel's list of the GPIOs its drivers hold */
#define DEBUGFS     "/sys/kernel/debug"
#define DEBUG_GPIO  DEBUGFS "/gpio"

static const char *const FILTER[1 + DEV_GPIO_GROUPS] = { "All", "Keys", "Power", "Lights", "Other" };

static struct {
	int         filter;        /* 0 All, else 1 + its dev_gpio_group */
	int         sel, top;
	bool        detail;        /* the line under the cursor's facts */
	dt_gpio_now now[GP_MAX];
	bool        read;          /* the kernel's list was read */
	bool        mounted;       /* debugfs mounted for this page */
	unsigned    read_at;
} g_gp;

static const device_profile *prof(void) { return plat_profile(); }

static int lines_n(void) { return prof()->n_gpio < GP_MAX ? prof()->n_gpio : GP_MAX; }

/* The table's rows the filter shows, by their place in the table */
static int rows_of(int *out)
{
	const device_profile *p = prof();
	int i, n = 0;

	for (i = 0; i < lines_n(); i++)
		if (!g_gp.filter || (int)p->gpio[i].group == g_gp.filter - 1) out[n++] = i;
	return n;
}

/* A line's value: what the kernel says it is now, 1 for active (its
 * active-low taken in, devtools_gpio_active: a key held reads 1), or the
 * tree's direction where it says nothing of it */
static void value(int i, char *out, size_t n)
{
	const dev_gpio *g = &prof()->gpio[i];
	const dt_gpio_now *k = &g_gp.now[i];
	const int act = devtools_gpio_active(k, g);

	if (act >= 0) snprintf(out, n, "%s \xc2\xb7 %d", k->out ? "Out" : "In", act);
	else if (k->known) snprintf(out, n, "%s \xc2\xb7 ?", k->out ? "Out" : "In");
	else if (g_gp.read) snprintf(out, n, "%s \xc2\xb7 Unused", g->out ? "Out" : "In");
	else snprintf(out, n, "%s", g->out ? "Out" : "In");
}

/* The kernel's list read again: ZYPEROS_DEBUG_GPIO's file where it is set
 * (a stand-in for a computer), else debugfs's */
static void read_now(void)
{
	const char *path = getenv("ZYPEROS_DEBUG_GPIO");
	FILE *f;

	if (!path) path = DEBUG_GPIO;
	f = fopen(path, "r");
	g_gp.read = f != NULL;
	devtools_gpio_read(f, prof()->gpio, lines_n(), g_gp.now);
	if (f) fclose(f);
}

/* Mounted read-only for the page where it is not, as the kits' Hardware
 * Check mounts it (src/device/brick_kit.c), and unmounted as it leaves */
static void enter(void)
{
	g_gp.sel = g_gp.top = 0;
	g_gp.detail = false;
	g_gp.mounted = false;
#ifdef __linux__
	if (!getenv("ZYPEROS_DEBUG_GPIO") && access(DEBUG_GPIO, R_OK) != 0 &&
	    mount("debugfs", DEBUGFS, "debugfs", MS_RDONLY, NULL) == 0) {
		g_gp.mounted = true;
		fprintf(stderr, "devtools: debugfs mounted read-only for the GPIO page\n");
	}
#endif
	read_now();
	g_gp.read_at = plat_now_ms();
}

static void leave(void)
{
#ifdef __linux__
	if (g_gp.mounted) umount2(DEBUGFS, MNT_DETACH);
#endif
	g_gp.mounted = false;
	g_gp.detail = false;
}

/* A line's facts, the page's rows while they are open */
static int facts(int i, dt_row *rows, char (*v)[96])
{
	const dev_gpio *g = &prof()->gpio[i];
	const dt_gpio_now *k = &g_gp.now[i];
	int n = 0;

	snprintf(v[n], 96, "%s \xc2\xb7 %d", g->pin, g->number);
	rows[n] = (dt_row){ "Line", v[n], false };
	n++;
	snprintf(v[n], 96, "%s \xc2\xb7 %s", g->name, devtools_gpio_group_name(g->group));
	rows[n] = (dt_row){ "Name", v[n], false };
	n++;
	if (k->known && k->level >= 0)
		snprintf(v[n], 96, "%s \xc2\xb7 %s (%d) \xc2\xb7 Pin %s", k->out ? "Out" : "In",
		         devtools_gpio_active(k, g) ? "Active" : "Not Active", devtools_gpio_active(k, g),
		         k->level ? "High" : "Low");
	else if (k->known) snprintf(v[n], 96, "%s \xc2\xb7 Level Not Read", k->out ? "Out" : "In");
	else snprintf(v[n], 96, "%s", g_gp.read ? "Not Held by a Driver" : "Not Read");
	rows[n] = (dt_row){ "Now", v[n], false };
	n++;
	snprintf(v[n], 96, "%s \xc2\xb7 Active %s \xc2\xb7 Pull %s", g->out ? "Out" : "In",
	         g->active_low || (k->known && k->active_low) ? "Low" : "High", devtools_pull_name(g->pull));
	rows[n] = (dt_row){ "Tree", v[n], false };
	n++;
	snprintf(v[n], 96, "%s", g->owner);
	rows[n] = (dt_row){ "Owner", v[n], false };
	n++;
	snprintf(v[n], 96, "%s", k->known && k->consumer[0] ? k->consumer : "None");
	rows[n] = (dt_row){ "Kernel's Label", v[n], false };
	n++;
	rows[n++] = (dt_row){ "Writes", "Read Only", true };
	return n;
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	const device_profile *p = prof();
	TTF_Font *f = ui_font(UI_F_META);
	const int bottom = dt_content_bottom(r);
	int ids[GP_MAX], n = rows_of(ids), i, y, x, vis, num_r = 0, name_x = 0;

	if (g_gp.detail && n > 0) {
		dt_row rows[8];
		char v[8][96];
		int k = facts(ids[g_gp.sel], rows, v);

		for (i = 0, y = r->y; i < k && y + DT_ROW_H <= bottom; i++, y += DT_ROW_H)
			dt_row_draw(a, r->x, y, r->w, &rows[i], false);
		dt_foot(a, r, (key_hint[]){ { "B", "Close" }, { "Y", "Snapshot" } }, 2);
		return;
	}
	/* The filters, Left/Right going round them, the one on underlined; and
	 * what the page does to the lines: nothing */
	{
		const int mid = r->y + DT_ROW_H / 2;
		const int gw = ui_button_width(KEYHINT_LEFT_RIGHT, 32);

		x = r->x + DT_ROW_IN;
		ui_button(a->r, KEYHINT_LEFT_RIGHT, x + gw / 2, mid, 32, UI_BUTTON_PLAIN);
		x += gw + 2 * DS_GRID;
		for (i = 0; i <= DEV_GPIO_GROUPS; i++) {
			const int w = ui_text_width(f, FILTER[i]);
			const bool on = i == g_gp.filter;

			ui_text(a->r, f, FILTER[i], x, ui_cap_y(f, mid), -1, dt_col(on ? t->text : t->text_dim));
			if (on)
				ui_round_rect(a->r, &(SDL_Rect){ x, mid + ui_cap_height(f) / 2 + DS_GRID, w, 5 },
				              DS_RADIUS_BAR, dt_col(t->accent_ink));
			x += w + 2 * DS_GRID;
		}
		dt_fits(f, "Read Only", r->x + r->w - DT_ROW_IN - x);
		ui_text(a->r, f, "Read Only", r->x + r->w - DT_ROW_IN, ui_cap_y(f, mid), 1, dt_col(t->text_dim));
	}
	y = r->y + DT_ROW_H + DS_GRID;
	vis = (bottom - y) / DT_ROW_H;
	if (vis < 1) vis = 1;
	if (g_gp.sel < g_gp.top) g_gp.top = g_gp.sel;
	if (g_gp.sel >= g_gp.top + vis) g_gp.top = g_gp.sel - vis + 1;
	if (g_gp.top > n - vis) g_gp.top = n - vis > 0 ? n - vis : 0;
	/* The rows' columns from the table's own words: the pin, its number
	 * right-aligned after the widest pin, the name after the widest number */
	{
		int pw = 0, nw = 0, k;

		for (k = 0; k < lines_n(); k++) {
			char num[16];
			int w = ui_text_width(f, p->gpio[k].pin);

			snprintf(num, sizeof num, "%d", p->gpio[k].number);
			if (w > pw) pw = w;
			if ((w = ui_text_tabular_width(f, num)) > nw) nw = w;
		}
		num_r = DT_ROW_IN + pw + 2 * DS_GRID + nw;
		name_x = num_r + 3 * DS_GRID;
	}
	if (!n) dt_line_draw(a, r->x + DT_ROW_IN, y, p->n_gpio ? "No line here" : "No lines stated for this handheld",
	                     t->text_soft, -1);
	for (i = g_gp.top; i < n && i < g_gp.top + vis; i++) {
		const dev_gpio *g = &p->gpio[ids[i]];
		const int ry = y + (i - g_gp.top) * DT_ROW_H, mid = ry + DT_ROW_H / 2;
		const bool sel = i == g_gp.sel;
		const SDL_Color soft = dt_col(sel ? t->on_accent : t->text_soft);
		const SDL_Color dim = dt_col(sel ? t->on_accent : t->text_dim);
		char num[16], val[48], fit[64];
		dt_row row = { NULL, val, false };
		int room;

		value(ids[i], val, sizeof val);
		dt_row_draw(a, r->x, ry, r->w, &row, sel);
		/* the label in three columns: the pin, its number, its name */
		ui_text(a->r, f, g->pin, r->x + DT_ROW_IN, ui_cap_y(f, mid), -1, soft);
		snprintf(num, sizeof num, "%d", g->number);
		ui_text_tabular(a->r, f, num, r->x + num_r, ui_cap_y(f, mid), 1, dim);
		room = r->w - name_x - 2 * DT_ROW_IN - ui_text_tabular_width(f, val);
		dt_fits(f, g->name, room);
		ui_fit_text(f, g->name, fit, sizeof fit, room);
		ui_text(a->r, f, fit, r->x + name_x, ui_cap_y(f, mid), -1, soft);
	}
	if (g_gp.top > 0)
		ds_more(a->r, (float)(r->x + r->w / 2), (float)(y - DS_MORE_H - 2), true, dt_col(t->text_dim));
	if (g_gp.top + vis < n)
		ds_more(a->r, (float)(r->x + r->w / 2), (float)(y + vis * DT_ROW_H + 2), false, dt_col(t->text_dim));
	dt_foot(a, r, (key_hint[]){ { "A", "Details" }, { KEYHINT_LEFT_RIGHT, "Filter" }, { "Y", "Snapshot" },
	                            { "L1/R1", "Page" }, { "B", "Back" } }, 5);
}

static void keys(app *a)
{
	int ids[GP_MAX], n = rows_of(ids);
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (g_gp.detail) {
		if (a->in.pressed[IN_ACCEPT]) uisound_play(DS_SOUND_DENY);
		return;
	}
	if (dir) {
		g_gp.filter = (g_gp.filter + dir + 1 + DEV_GPIO_GROUPS) % (1 + DEV_GPIO_GROUPS);
		g_gp.sel = g_gp.top = 0;
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
		n = rows_of(ids);
	}
	if (n > 0 && in_repeat(&a->in, IN_UP)) g_gp.sel = list_step_heard(a, IN_UP, n, g_gp.sel);
	if (n > 0 && in_repeat(&a->in, IN_DOWN)) g_gp.sel = list_step_heard(a, IN_DOWN, n, g_gp.sel);
	if (a->in.pressed[IN_ACCEPT]) {
		g_gp.detail = n > 0;
		uisound_play(n > 0 ? DS_SOUND_ACCEPT : DS_SOUND_DENY);
	}
}

/* B closes a line's facts first */
static bool back(app *a)
{
	(void)a;
	if (!g_gp.detail) return false;
	g_gp.detail = false;
	uisound_play(DS_SOUND_BACK);
	return true;
}

static void snap(FILE *f)
{
	const device_profile *p = prof();
	int i;

	fprintf(f, "Levels: %s; now is 1 active (active-low taken in), then the pin's own level\n\n",
	        g_gp.read ? "the kernel's (debugfs gpio)" : "not read");
	fprintf(f, "pin\tnumber\tname\tgroup\ttree\tpull\tnow\tlabel\n");
	for (i = 0; i < lines_n(); i++) {
		const dev_gpio *g = &p->gpio[i];
		const dt_gpio_now *k = &g_gp.now[i];
		char now[32];

		if (k->known && k->level >= 0)
			snprintf(now, sizeof now, "%s %d (pin %s)", k->out ? "out" : "in", devtools_gpio_active(k, g),
			         k->level ? "hi" : "lo");
		else if (k->known) snprintf(now, sizeof now, "%s ?", k->out ? "out" : "in");
		else snprintf(now, sizeof now, "-");
		fprintf(f, "%s\t%d\t%s\t%s\t%s%s\t%s\t%s\t%s\n", g->pin, g->number, g->name,
		        devtools_gpio_group_name(g->group), g->out ? "out" : "in",
		        g->active_low ? " active-low" : "", devtools_pull_name(g->pull), now,
		        k->known ? k->consumer : "");
	}
}

static void line(char *out, size_t n)
{
	if (prof()->n_gpio) snprintf(out, n, "%d Lines", prof()->n_gpio);
	else snprintf(out, n, "None Stated");
}

/* The levels again twice a second while the page is open; its picture's
 * key the cursor, the filter, the facts and the levels */
static unsigned tick(unsigned now)
{
	unsigned key = (unsigned)(g_gp.sel * 64 + g_gp.filter * 4 + g_gp.detail), i;

	if (now - g_gp.read_at >= DS_MS_DEV_READ) {
		read_now();
		g_gp.read_at = now;
	}
	redraw_at(g_gp.read_at + DS_MS_DEV_READ);
	for (i = 0; i < (unsigned)lines_n(); i++)
		key = key * 3u + (unsigned)(g_gp.now[i].known ? g_gp.now[i].level + 1 : 0);
	return key;
}

/* The levels at rest, as a handheld left alone reads them: a shot's, with no
 * kernel to ask (each key up, each output and each other input low) */
static void at_rest(void)
{
	const device_profile *p = prof();
	int i;

	for (i = 0; i < lines_n(); i++) {
		const dev_gpio *g = &p->gpio[i];

		memset(&g_gp.now[i], 0, sizeof g_gp.now[i]);
		g_gp.now[i].number = g->number;
		g_gp.now[i].known = true;
		g_gp.now[i].out = g->out;
		g_gp.now[i].active_low = g->active_low;
		g_gp.now[i].level = g->group == DEV_GPIO_KEYS && g->active_low ? 1 : 0;
		snprintf(g_gp.now[i].consumer, sizeof g_gp.now[i].consumer, "%s", g->name);
	}
	g_gp.read = true;
}

static bool shot(app *a, const char *what)
{
	const bool detail = !strcmp(what, "gpio-line");

	if (!detail && strcmp(what, "gpio")) return false;
	memset(&g_gp, 0, sizeof g_gp);
	at_rest();
	g_gp.detail = detail;
	dt_page_draw(a);
	return true;
}

static bool no_run(void) { return false; }

const dt_page_ops devtools_gpio_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
