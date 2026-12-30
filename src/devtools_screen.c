/* SPDX-License-Identifier: GPL-3.0-only */
/* MENU > About > Developer Tools: src/devtools_screen.h, its rules
 * src/devtools.h, DESIGN.md 11.80.
 *
 * Its first screen is a menu with tabs, one a group, as MENU's are: the
 * group's pages as rows, each with a line that says what it holds. A page is
 * a panel of its own, as wide as a panel gets, its heading the page's name
 * and the group's count beside it, and under the heading the page's body
 * (src/devtools_page.h: each page in a file of its own): its readout, its
 * rows of 37-unit words, 48 units a row, so a 640 x 480
 * screen shows a page at a glance, and its keys at the foot. This file is
 * the shell: the list, the heading and its count, L1/R1 through the group,
 * Y's snapshot, B, MENU, POWER and the redraw clock. English only, as the
 * test kits' pages were: no string here is in res/strings. */
#include "devtools_screen.h"

#include "devmode.h"        /* DEVMODE_KEYS_DIR: the card's Developer folder */
#include "devtools_page.h"
#include "canvas.h"
#include "ds/mark.h"         /* ds_more */
#include "keyhints_draw.h"
#include "levels.h"
#include "menu_panel.h"
#include "pace.h"
#include "panel.h"
#include "uisound.h"
#include "zyperdraw.h"      /* idle_due */

#include <SDL.h>
#include <SDL_image.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Each page's file, by its dt_page (src/devtools.h) */
static const dt_page_ops *const OPS[DT_PAGES] = {
	[DT_BUTTONS] = &devtools_buttons_ops,
	[DT_GPIO]    = &devtools_gpio_ops,
	[DT_HWCHECK] = &devtools_hwcheck_ops,
	[DT_SCREEN]  = &devtools_screen_ops,
	[DT_SOUND]   = &devtools_sound_ops,
	[DT_POWER]   = &devtools_power_ops,
	[DT_CLOCKS]  = &devtools_clocks_ops,
	[DT_MEMORY]  = &devtools_memory_ops,
	[DT_NETWORK] = &devtools_network_ops,
	[DT_LOGS]    = &devtools_logs_ops,
	[DT_DSYS]    = &devtools_design_ops,
	[DT_GLYPHS]  = &devtools_glyphs_ops,
	[DT_MODEL]   = &devtools_model_ops,
	[DT_TEXT]    = &devtools_text_ops,
};

static struct {
	dt_group  groups[DT_GROUPS];
	int       ngroups;
	menu_tabs tabs;
	int       list_sel[DT_GROUPS];
	/* the group's pages, and the one open */
	dt_page   pages[DT_PAGES];
	int       npages, at;
	unsigned  now;
	bool      shot;
	/* the snapshot's line, for a moment */
	char      saved[200];
	unsigned  saved_at;
	bool      writing;
	/* the page's body as it is drawn, the room a line has (dt_line_draw) */
	SDL_Rect  body;
	unsigned  frame;
} g_dt;

/* The lines that slide (dt_text), each by where it is drawn: its words, and
 * when they came there. A line not drawn the frame before starts again from
 * its start, as a menu's row does when the cursor comes back to it */
#define DT_SLIDES 16
static struct { int x, y; unsigned hash, t0, frame; } g_slide[DT_SLIDES];

static dt_page page_on(void) { return g_dt.pages[g_dt.at]; }

static const dt_page_ops *ops(void) { return OPS[page_on()]; }

/* ---- what the pages draw with (devtools_page.h) --------------------------------- */

unsigned dt_now(void) { return g_dt.now; }
void dt_set_now(unsigned now) { g_dt.now = now; }
bool dt_shooting(void) { return g_dt.shot; }

SDL_Color dt_col(ds_rgb c) { return ui_col(c, 255); }

bool dt_fits(TTF_Font *f, const char *s, int room)
{
	if (ui_text_width(f, s) <= room) return true;
	fprintf(stderr, "devtools: cut: %s\n", s);
	return false;
}

/* How long the line at (x, y) has been sliding: 0 for one new there, or
 * whose words changed, or not drawn the frame before */
static unsigned slide_phase(int x, int y, const char *s)
{
	unsigned h = 5381, oldest = 0;
	int i, slot = -1;

	for (const char *p = s; *p; p++) h = h * 33 + (unsigned char)*p;
	for (i = 0; i < DT_SLIDES; i++) {
		if (g_slide[i].x == x && g_slide[i].y == y && g_slide[i].frame) {
			slot = i;
			break;
		}
		if (slot < 0 || g_slide[i].frame < oldest) {
			oldest = g_slide[i].frame;
			slot = i;
		}
	}
	if (g_slide[slot].x != x || g_slide[slot].y != y || !g_slide[slot].frame || g_slide[slot].hash != h ||
	    g_slide[slot].frame + 1 < g_dt.frame) {
		g_slide[slot].x = x;
		g_slide[slot].y = y;
		g_slide[slot].hash = h;
		g_slide[slot].t0 = g_dt.now;
	}
	g_slide[slot].frame = g_dt.frame;
	return g_dt.now - g_slide[slot].t0;
}

void dt_text(app *a, TTF_Font *f, const char *s, int x, int top, int room, SDL_Color c, bool moves)
{
	char fit[256];
	int over;

	if (!s || !*s || room <= 0) return;
	over = ui_text_width(f, s) - room;
	if (over <= 0) {
		ui_text(a->r, f, s, x, top, -1, c);
		return;
	}
	if (!moves) {
		ui_fit_text(f, s, fit, sizeof fit, room);
		ui_text(a->r, f, fit, x, top, -1, c);
		return;
	}
	{
		/* a shot holds it at its start, as a menu's shot does */
		const unsigned phase = g_dt.shot ? 0 : slide_phase(x, top, s);

		/* its words are said whole by sliding, not cut: nothing for the
		 * host's cut checks (ui_fit_away) */
		ui_fit_away(true);
		ui_text_marquee(a->r, f, s, x, top, room, phase, c);
		ui_fit_away(false);
		if (!g_dt.shot) redraw_at(plat_now_ms() + ui_pingpong_wait(over, phase));
	}
}

void dt_row_draw(app *a, int x, int y, int w, const dt_row *row, bool sel)
{
	TTF_Font *f = ui_font(UI_F_META);
	const ds_theme *t = theme();
	const int mid = y + DT_ROW_H / 2;
	SDL_Color lc = dt_col(row->dim ? t->text_dim : t->text_soft), vc = dt_col(row->dim ? t->text_dim : t->text);
	int vw = 0;

	if (sel) {
		ui_round_rect(a->r, &(SDL_Rect){ x, y, w, DT_ROW_H }, DS_RADIUS_ROW, dt_col(t->accent));
		lc = vc = dt_col(t->on_accent);
	}
	if (row->v && *row->v) {
		/* a value longer than the label leaves it (a device's name, read
		 * from the handheld) takes that room and slides in it, on every
		 * row: it is the handheld's to read whole, never cut */
		const int lw = row->l && *row->l ? ui_text_width(f, row->l) + DT_ROW_IN : 0;
		const int vroom = w - 2 * DT_ROW_IN - lw;

		vw = ui_text_tabular_width(f, row->v);
		if (vw <= vroom || vroom <= 0) {
			ui_text_tabular(a->r, f, row->v, x + w - DT_ROW_IN, ui_cap_y(f, mid), 1, vc);
		} else {
			dt_text(a, f, row->v, x + w - DT_ROW_IN - vroom, ui_cap_y(f, mid), vroom, vc, true);
			vw = vroom;
		}
	}
	if (row->l && *row->l) {
		/* never under the value: a label that runs long slides on the row
		 * under the cursor and is shortened with the ellipsis rule on the
		 * others (dt_text), and the shots say so (dt_fits) */
		const int room = w - 2 * DT_ROW_IN - (vw ? vw + DT_ROW_IN : 0);

		if (!sel) dt_fits(f, row->l, room);
		dt_text(a, f, row->l, x + DT_ROW_IN, ui_cap_y(f, mid), room, lc, sel);
	}
}

void dt_line_room(app *a, int x, int y, const char *s, ds_rgb c, int anchor, int room)
{
	TTF_Font *f = ui_font(UI_F_META);
	const int w = ui_text_width(f, s), top = ui_line_y(UI_F_META, y);

	if (w <= room || room <= 0) {
		ui_text(a->r, f, s, x, top, anchor, dt_col(c));
		return;
	}
	/* wider than its room: set left in it, sliding */
	dt_text(a, f, s, anchor < 0 ? x : anchor > 0 ? x - room : x - room / 2, top, room, dt_col(c), true);
}

void dt_line_draw(app *a, int x, int y, const char *s, ds_rgb c, int anchor)
{
	const int lo = g_dt.body.x + DT_ROW_IN, hi = g_dt.body.x + g_dt.body.w - DT_ROW_IN;
	int room = anchor < 0 ? hi - x : anchor > 0 ? x - lo : 2 * (x - lo < hi - x ? x - lo : hi - x);

	/* drawn outside a page's body (none set): as it is */
	if (!g_dt.body.w) room = ui_text_width(ui_font(UI_F_META), s);
	dt_line_room(a, x, y, s, c, anchor, room);
}

void dt_foot(app *a, const SDL_Rect *r, const key_hint *h, int n)
{
	keyhints_draw(a->r, h, n, r->x, r->x + r->w, r->y + r->h - KEYHINTS_ROW / 2,
	              KEYHINTS_CENTER, true, 255);
}

int dt_content_bottom(const SDL_Rect *r)
{
	return r->y + r->h - KEYHINTS_ROW - 2 * DS_GRID;
}

const char *dt_path(const char *abs, char *out, size_t n)
{
	const char *root = getenv("ZYPEROS_DEVTOOLS_ROOT");

	if (root && *root) snprintf(out, n, "%s%s", root, abs);
	else snprintf(out, n, "%s", abs);
	return out;
}

long dt_read_all(const char *abs, char *out, size_t n)
{
	char path[512];
	FILE *f = fopen(dt_path(abs, path, sizeof path), "r");
	size_t got;

	if (n) out[0] = '\0';
	if (!f) return -1;
	got = n ? fread(out, 1, n - 1, f) : 0;
	fclose(f);
	if (n) out[got] = '\0';
	return (long)got;
}

bool dt_read(const char *abs, char *out, size_t n)
{
	char buf[512];
	size_t len;
	char *p;

	if (!n) return false;
	if (dt_read_all(abs, buf, sizeof buf) < 0) {
		if (n) out[0] = '\0';
		return false;
	}
	p = buf;
	while (*p == ' ' || *p == '\t') p++;
	len = strcspn(p, "\n");
	while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\r')) len--;
	if (len >= n) len = n - 1;
	memcpy(out, p, len);
	out[len] = '\0';
	return true;
}

bool dt_wide(const SDL_Rect *r) { return r->w > menu_most_w(); }

void dt_split(const SDL_Rect *r, int readout_w, int readout_h, SDL_Rect *readout, SDL_Rect *rows)
{
	const int bottom = dt_content_bottom(r);

	if (dt_wide(r)) {
		*readout = (SDL_Rect){ r->x, r->y, readout_w, bottom - r->y };
		*rows = (SDL_Rect){ r->x + readout_w + 4 * DS_GRID, r->y, r->w - readout_w - 4 * DS_GRID, bottom - r->y };
	} else {
		*readout = (SDL_Rect){ r->x, r->y, r->w, readout_h };
		*rows = (SDL_Rect){ r->x, r->y + readout_h, r->w, bottom - r->y - readout_h };
	}
}

int dt_list(app *a, const SDL_Rect *box, const dt_row *rows, int n, int sel, int top)
{
	const int vis = box->h / DT_ROW_H > 0 ? box->h / DT_ROW_H : 1;
	const SDL_Color dim = dt_col(theme()->text_dim);
	int i;

	if (sel >= 0 && sel < top) top = sel;
	if (sel >= top + vis) top = sel - vis + 1;
	if (top > n - vis) top = n - vis;
	if (top < 0) top = 0;
	for (i = top; i < n && i < top + vis; i++)
		dt_row_draw(a, box->x, box->y + (i - top) * DT_ROW_H, box->w, &rows[i], i == sel);
	if (top > 0) ds_more(a->r, (float)(box->x + box->w / 2), (float)(box->y - DS_MORE_H - 2), true, dim);
	if (top + vis < n)
		ds_more(a->r, (float)(box->x + box->w / 2), (float)(box->y + vis * DT_ROW_H + 2), false, dim);
	return top;
}

int dt_figure(app *a, int x, int y, const char *big, const char *small)
{
	const int line = ui_font_line(UI_F_TITLE);

	ui_text_tabular(a->r, ui_font(UI_F_TITLE), big, x, ui_line_y(UI_F_TITLE, y), -1, dt_col(theme()->text));
	if (small && *small) dt_line_draw(a, x, y + line + DS_GRID, small, theme()->text_soft, -1);
	return line + (small && *small ? DS_GRID + ui_font_line(UI_F_META) : 0);
}

void dt_spark(app *a, int x, int y, int w, int h, const float *v, int n, float lo, float hi)
{
	const SDL_Color c = dt_col(theme()->accent_ink);
	int i, k;

	if (n < 2 || hi <= lo) return;
	SDL_SetRenderDrawColor(a->r, c.r, c.g, c.b, 255);
	for (i = 1; i < n; i++) {
		float y0 = (v[i - 1] - lo) / (hi - lo), y1 = (v[i] - lo) / (hi - lo);

		y0 = y0 < 0 ? 0 : y0 > 1 ? 1 : y0;
		y1 = y1 < 0 ? 0 : y1 > 1 ? 1 : y1;
		/* four units thick, as the accent's other lines */
		for (k = -2; k <= 2; k++)
			SDL_RenderDrawLineF(a->r, x + (float)(i - 1) * w / (n - 1), y + h - y0 * h + k,
			                    x + (float)i * w / (n - 1), y + h - y1 * h + k);
	}
}

void dt_steps(app *a, int x, int y, int w, int n, int cur)
{
	const ds_theme *t = theme();
	const int gap = DS_GRID - 2;
	int i;

	if (n <= 0) return;
	for (i = 0; i < n; i++) {
		const int x0 = x + i * (w + gap) / n, x1 = x + (i + 1) * (w + gap) / n - gap;
		SDL_Color c = i == cur ? dt_col(t->accent_ink) : dt_col(t->track);

		if (i < cur) {
			/* the steps under it, the lit one's color most of the way to the track */
			const unsigned m = ui_mix((unsigned)t->accent_ink.r << 16 | t->accent_ink.g << 8 | t->accent_ink.b,
			                          (unsigned)t->track.r << 16 | t->track.g << 8 | t->track.b, 0.7f);

			c = (SDL_Color){ (Uint8)(m >> 16), (Uint8)(m >> 8), (Uint8)m, 255 };
		}
		ui_round_rect(a->r, &(SDL_Rect){ x0, y, x1 - x0, 2 * DS_GRID + 2 }, DS_RADIUS_BAR, c);
	}
}

void dt_tabs(app *a, int x, int y, const char *const *names, int n, int on)
{
	TTF_Font *f = ui_font(UI_F_META);
	const ds_theme *t = theme();
	const int mid = y + DT_ROW_H / 2, gw = ui_button_width(KEYHINT_LEFT_RIGHT, 32);
	int i;

	ui_button(a->r, KEYHINT_LEFT_RIGHT, x + gw / 2, mid, 32, UI_BUTTON_PLAIN);
	x += gw + 2 * DS_GRID;
	for (i = 0; i < n; i++) {
		const int w = ui_text_width(f, names[i]);

		ui_text(a->r, f, names[i], x, ui_cap_y(f, mid), -1, dt_col(i == on ? t->text : t->text_dim));
		if (i == on)
			ui_round_rect(a->r, &(SDL_Rect){ x, mid + ui_cap_height(f) / 2 + DS_GRID, w, 5 }, DS_RADIUS_BAR,
			              dt_col(t->accent_ink));
		x += w + 2 * DS_GRID;
	}
}

/* ---- a page ---------------------------------------------------------------------- */

/* The height of a page's body: what a panel with no rows has under its
 * heading (menu_draw_caption's), less the pad under the body */
static int body_h(void)
{
	const int pad = menu_pad();

	return MENU_AVAIL_H - (ui_font_line(UI_F_LABEL) + pad + pad / 2) - pad;
}

/* The body: the page's, and the snapshot's line over its foot a moment */
static void body(app *a, const SDL_Rect *r)
{
	g_dt.body = *r;
	ops()->body(a, r);
	if (g_dt.saved[0] && g_dt.now - g_dt.saved_at < DS_MS_HOLD_LONG) {
		TTF_Font *f = ui_font(UI_F_META);
		const int y = dt_content_bottom(r) - DT_ROW_H;
		const int w = ui_text_width(f, g_dt.saved) + 2 * DT_ROW_IN;
		SDL_Rect q = { r->x + (r->w - w) / 2, y, w, DT_ROW_H };

		ui_round_rect(a->r, &q, DS_RADIUS_ROW, dt_col(theme()->raised));
		ui_text(a->r, f, g_dt.saved, q.x + DT_ROW_IN, ui_cap_y(f, y + DT_ROW_H / 2), -1, dt_col(theme()->text));
	}
}

void dt_page_draw(app *a)
{
	char count[16];

	snprintf(count, sizeof count, "%d / %d", g_dt.at + 1, g_dt.npages);
	g_dt.frame++;
	g_menu_header = body;
	g_menu_header_h = body_h();
	/* On a wide screen the whole width: the readout beside the rows */
	g_menu_wide = canvas_wide();
	menu_draw_caption(a, devtools_page_name(page_on()), NULL, 0, -1,
	                  g_menu_wide ? menu_wide_w() : menu_most_w(), MENU_ZYPEROS, NULL, false, 0, count);
	g_menu_wide = false;
	g_menu_header = NULL;
	g_menu_header_h = 0;
}

static void page_enter(void)
{
	g_dt.saved[0] = 0;
	/* a page's lines slide from their start each time it opens */
	memset(g_slide, 0, sizeof g_slide);
	ops()->enter();
}

/* ---- the snapshot (Y) ------------------------------------------------------------ */

static char g_snap_png[600];

static int mkdir_p(const char *dir)
{
	return mkdir(dir, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

/* The page's values as text: the handheld, the version, then the page's */
static void snap_text(FILE *f)
{
	fprintf(f, "%s, Developer Tools: %s\n", plat_profile()->name, devtools_page_name(page_on()));
	fprintf(f, "Retronos %s\n\n", ZYPEROS_VERSION);
	ops()->snap(f);
}

static int snap_write(void *arg)
{
	SDL_Surface *s = arg;
	char tmp[620];

	snprintf(tmp, sizeof tmp, "%s.part", g_snap_png);
	if (IMG_SavePNG(s, tmp) == 0 && rename(tmp, g_snap_png) == 0) {
		fprintf(stderr, "devtools: snapshot %s\n", g_snap_png);
	} else {
		fprintf(stderr, "devtools: %s not written: %s\n", g_snap_png, SDL_GetError());
		unlink(tmp);
	}
	SDL_FreeSurface(s);
	g_dt.writing = false;
	return 0;
}

/* The frame, read back as it was presented, written beside the text off the
 * frame's thread, as the Screenshot hotkey's is (src/menukeys_screen.c) */
static void snap_grabbed(SDL_Surface *frame)
{
	SDL_Thread *th;

	if (!frame) {
		g_dt.writing = false;
		return;
	}
	if (!(th = SDL_CreateThread(snap_write, "devtools-snap", frame))) snap_write(frame);
	else SDL_DetachThread(th);
}

/* Y: the text now, its picture the next frame, in the card's Developer
 * folder, "<page>-<yyyymmdd>-<hhmmss>" */
static void snapshot(void)
{
	char dir[512], txt[600], when[32], stem[80];
	time_t now = time(NULL);
	struct tm tm;
	FILE *f;

	if (g_dt.writing) return;
	localtime_r(&now, &tm);
	strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
	snprintf(stem, sizeof stem, "%s-%s", devtools_page_id(page_on()), when);
	snprintf(dir, sizeof dir, "%s/%s", P_CARD, DEVMODE_KEYS_DIR);
	snprintf(txt, sizeof txt, "%s/%s.txt", dir, stem);
	if (mkdir_p(dir) || !(f = fopen(txt, "w"))) {
		fprintf(stderr, "devtools: no snapshot: %s not writable\n", dir);
		uisound_play(DS_SOUND_DENY);
		return;
	}
	snap_text(f);
	if (fclose(f) != 0) {
		uisound_play(DS_SOUND_DENY);
		return;
	}
	fprintf(stderr, "devtools: snapshot %s\n", txt);
	snprintf(g_snap_png, sizeof g_snap_png, "%s/%s.png", dir, stem);
	g_dt.writing = true;
	plat_grab_next(snap_grabbed);
	redraw_now();
	snprintf(g_dt.saved, sizeof g_dt.saved, "Saved %s/%s", DEVMODE_KEYS_DIR, stem);
	g_dt.saved_at = plat_now_ms();
	uisound_play(DS_SOUND_SHUTTER);
}

/* ---- the pages' loop -------------------------------------------------------------- */

static void page_turn(app *a, int dir)
{
	ops()->leave();
	g_dt.at = (g_dt.at + dir + g_dt.npages) % g_dt.npages;
	page_enter();
	moved_sound(a, dir > 0 ? IN_R1 : IN_L1);
}

/* The pages of the group, from page `at`, until B; the page it was left on */
static int pages_run(app *a, dt_group grp, int at)
{
	int lv = panel_open();
	bool power = false;
	pace pc;
	float k;

	g_dt.npages = devtools_group_pages(grp, g_dt.pages);
	g_dt.at = at < g_dt.npages ? at : 0;
	page_enter();
	pace_init(&pc, plat_now_ms());
	while (!want_quit && a->running) {
		const unsigned now = plat_now_ms();
		unsigned key;
		bool busy;
		int b;

		g_dt.now = now;
		plat_input_poll(&a->in);
		if (a->in.quit_requested) { a->running = false; break; }
		if (a->in.pressed[IN_POWER] || idle_due(a)) {
			power = true;
			break;
		}
		/* B closes what the page has open first (a line's facts); MENU
		 * leaves from anywhere */
		if (a->in.pressed[IN_BACK] && !a->in.pressed[IN_MENU] && ops()->back(a)) {
			plat_input_flush();
			memset(&a->in, 0, sizeof a->in);
		} else if (menu_leaving(a)) {
			break;
		}
		levels_keys(&a->in, BOOST_HIDE);
		if (a->in.pressed[IN_L1] || a->in.pressed[IN_R1]) {
			if (g_dt.npages > 1) page_turn(a, a->in.pressed[IN_R1] ? 1 : -1);
			else uisound_play(DS_SOUND_EDGE);
		}
		if (a->in.pressed[IN_Y]) snapshot();
		ops()->keys(a);
		if (ops()->wants_run()) {
			if (ops()->run(a, lv)) {
				power = true;
				break;
			}
			if (!a->running || want_quit) break;
			pace_init(&pc, plat_now_ms());
			continue;
		}
		key = ops()->tick(now);
		if (!panel_frame(a, lv, &k)) continue;
		tick_theme(a);
		busy = pace_busy(a);
		for (b = 0; b < IN_COUNT && !busy; b++) busy = a->in.held[b];
		key = pace_int(pace_int(key, (int)page_on()), g_dt.saved[0]);
		if (g_dt.saved[0] && now - g_dt.saved_at <= DS_MS_HOLD_LONG) redraw_at(g_dt.saved_at + DS_MS_HOLD_LONG + 1);
		if (!pace_due(&pc, key, now, g_redraw_at, busy)) {
			plat_input_wait(pace_rest(&pc, now, g_redraw_at, DS_MS_DEV_READ));
			continue;
		}
		g_redraw_at = REDRAW_NEVER;
		pace_drawn(&pc, key, now);
		draw_shelf(a);
		ui_scrim_k(a->r, 0, k);
		dt_page_draw(a);
		plat_draw_osd(a->r);
		plat_present();
		ui_frame_rest(8);
	}
	ops()->leave();
	if (power) {
		power_off(a);
		return g_dt.at;
	}
	panel_close(a, lv, false);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	return g_dt.at;
}

/* ---- the groups' list ----------------------------------------------------------------- */

static const char *tab_name(int i) { return devtools_group_name(g_dt.groups[i]); }

static dt_group group_on(void) { return g_dt.groups[g_dt.tabs.at]; }

static int list_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	static char lines[DT_PAGES][64];
	dt_page pages[DT_PAGES];
	int n = devtools_group_pages(group_on(), pages), i;

	(void)ctx;
	*heading = "Developer Tools";
	for (i = 0; i < n && i < max; i++) {
		OPS[pages[i]]->line(lines[i], sizeof lines[i]);
		rows[i] = (menu_row){ devtools_page_name(pages[i]), lines[i], true };
	}
	return n;
}

static menu_result list_key(app *a, void *ctx, in_button key, int sel)
{
	(void)ctx;
	if (key == IN_L1 || key == IN_R1) {
		if (g_dt.ngroups < 2) {
			uisound_play(DS_SOUND_EDGE);
			return MENU_STAY;
		}
		g_dt.list_sel[g_dt.tabs.at] = sel;
		tabs_turn(&g_dt.tabs, key == IN_R1 ? +1 : -1);
		menu_cursor_to(g_dt.list_sel[g_dt.tabs.at]);
		moved_sound(a, key);
		redraw_now();
		return MENU_STAY;
	}
	if (key == IN_ACCEPT) {
		g_dt.list_sel[g_dt.tabs.at] = pages_run(a, group_on(), sel);
		menu_cursor_to(g_dt.list_sel[g_dt.tabs.at]);
	}
	return MENU_STAY;
}

static void tools_init(void)
{
	memset(&g_dt, 0, sizeof g_dt);
	g_dt.ngroups = devtools_groups(g_dt.groups);
	g_dt.tabs = (menu_tabs){ .count = g_dt.ngroups, .name = tab_name };
}

static menu_style list_style(void)
{
	menu_style st;

	memset(&st, 0, sizeof st);
	/* as wide as a page, so a page's name and its line sit on one row */
	st.fixed_w = menu_most_w();
	st.accent = MENU_ZYPEROS;
	st.tabs = &g_dt.tabs;
	return st;
}

void devtools_screen(app *a)
{
	menu_style st;

	tools_init();
	if (!g_dt.ngroups) return;
	fprintf(stderr, "devtools: open\n");
	st = list_style();
	menu_run(a, &st, list_build, list_key, NULL);
}

/* ---- the shots ----------------------------------------------------------------------- */

bool devtools_shot(app *a, const char *what)
{
	bool drawn = false;
	int p, i;

	tools_init();
	g_dt.shot = true;
	/* "list" is the first group's tab, "list-output" and the rest each
	 * group's */
	for (i = 0; i < g_dt.ngroups && !strncmp(what, "list-", 5); i++) {
		char id[16];

		snprintf(id, sizeof id, "%s", devtools_group_name(g_dt.groups[i]));
		for (char *c = id; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
		if (!strcmp(what + 5, id)) g_dt.tabs.at = i;
	}
	if (!strcmp(what, "list") || (!strncmp(what, "list-", 5) && g_dt.tabs.at > 0)) {
		menu_style st = list_style();
		menu_row rows[DT_PAGES];
		const char *heading;
		int n = list_build(NULL, rows, DT_PAGES, &heading);

		menu_draw_styled(a, &st, heading, rows, n, 0);
		drawn = true;
	}
	/* Each page answers for its own names: its id, and its states */
	for (p = 0; p < DT_PAGES && !drawn; p++) {
		g_dt.npages = devtools_group_pages(devtools_page_group((dt_page)p), g_dt.pages);
		for (i = 0; i < g_dt.npages; i++)
			if (g_dt.pages[i] == (dt_page)p) g_dt.at = i;
		drawn = OPS[p]->shot(a, what);
	}
	g_dt.shot = false;
	/* the shots' check holds the wide screen's side by side to this */
	if (drawn && strncmp(what, "list", 4)) fprintf(stderr, "devtools: layout %s\n", canvas_wide() ? "wide" : "stacked");
	return drawn;
}
