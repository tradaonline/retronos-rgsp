/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM's pages (src/romm_screen.h), drawn as the owner's mockup draws them
 * (DESIGN.md 11.80): the library by system, a system's games with the
 * selected one's cover beside them, a search of every system's with what it
 * finds shown as it is typed, what is downloading, the pairing in two
 * steps, Save Sync, and the page that says which step failed when RomM
 * could not be reached. Each page is drawn on the ground in a loop of its
 * own (rp_run), as Downloads' pages are; the account is a panel over
 * Downloads (menu_run), as Settings' rows are. The network is the threads'
 * (src/romm.h, rommcat.h, rommdl.h, rommsave.h), polled as the pages draw.
 *
 * Every size here is the mockup's, in the launcher's units (768 high, as
 * wide as the screen's shape makes it): text by its size and its middle,
 * as ui_cap_y places it. Where the screen is SIDE_W or wider a column stands
 * at the right (the server's facts, a system's, the cover, the search's
 * results); narrower, its words go on the line over the keys. */
#include "romm_screen.h"

#include "app.h"
#include "biosfile.h"
#include "ds/layout.h"
#include "ds/mark.h"
#include "ds/page.h"
#include "home.h"
#include "hotpanel.h"
#include "keyboard.h"
#include "net.h"
#include "panel.h"
#include "romm.h"
#include "rommcat.h"
#include "rommdl.h"
#include "rommopt.h"
#include "rommra.h"
#include "rommsave.h"
#include "rommstate.h"
#include "search.h"
#include "shelfbuild.h"
#include "uisound.h"
#include "usbdrive_screen.h"
#include "wifi.h"
#include "zyperdraw.h"

#include <SDL_image.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* A column at the right from this width (the mockup's 16:9) */
#define SIDE_W   1300
#define WIDE()   (ZYPEROS_SCREEN_W > 1024)
#define SIDE()   (ZYPEROS_SCREEN_W >= SIDE_W)

/* ---- drawing ------------------------------------------------------------------- */

#define COL(f) ui_col(theme()->f, 255)

static TTF_Font *face(int pt, bool sb)
{
	TTF_Font *f = ui_face_at(pt, sb);

	return f ? f : ui_font(UI_F_META);
}

/* `s` at `pt`, its capitals' middle at `mid`; anchor -1 left, 0 middle, 1
 * right. Its width. */
static int tx(SDL_Renderer *r, int pt, bool sb, const char *s, int x, int mid, int anchor, SDL_Color c)
{
	TTF_Font *f = face(pt, sb);

	if (!s || !*s) return 0;
	return ui_text(r, f, s, x, ui_cap_y(f, mid), anchor, c);
}

static int tw(int pt, bool sb, const char *s)
{
	return s && *s ? ui_text_width(face(pt, sb), s) : 0;
}

/* `s` from `x`, no wider than `w`: what is past it fades out, as a row's
 * name does */
static void tx_fit(SDL_Renderer *r, int pt, bool sb, const char *s, int x, int mid, int w, SDL_Color c)
{
	TTF_Font *f = face(pt, sb);

	if (!s || !*s || w <= 0) return;
	if (ui_text_width(f, s) <= w) ui_text(r, f, s, x, ui_cap_y(f, mid), -1, c);
	else ui_text_faded(r, f, s, x, ui_cap_y(f, mid), x - 40, x + w, 40, c);
}

/* `s` cut to `w`, its end marked: a line that must read whole */
static void tx_cut(SDL_Renderer *r, int pt, bool sb, const char *s, int x, int mid, int anchor, int w,
                   SDL_Color c)
{
	char cut[256];
	TTF_Font *f = face(pt, sb);

	if (!s || !*s || w <= 0) return;
	ui_fit_text(f, s, cut, sizeof cut, w);
	ui_text(r, f, cut, x, ui_cap_y(f, mid), anchor, c);
}

static void fill(SDL_Renderer *r, int x, int y, int w, int h, int rad, SDL_Color c)
{
	ui_round_rect(r, &(SDL_Rect){ x, y, w, h }, rad, c);
}

/* A rounded box in `in`, ringed `width` wide in `ring` */
static void ringed(SDL_Renderer *r, int x, int y, int w, int h, int rad, int width, SDL_Color ring, SDL_Color in)
{
	fill(r, x, y, w, h, rad, ring);
	fill(r, x + width, y + width, w - 2 * width, h - 2 * width, rad > width ? rad - width : 0, in);
}

static void hline(SDL_Renderer *r, int x, int y, int w, SDL_Color c)
{
	SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
	SDL_RenderFillRect(r, &(SDL_Rect){ x, y, w, DS_RULE });
}

/* A stroke from one point to another, `w` wide, as two triangles */
static void stroke(SDL_Renderer *r, float x0, float y0, float x1, float y1, float w, SDL_Color c)
{
	float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy), nx, ny;
	SDL_Vertex v[4];
	int idx[6] = { 0, 1, 2, 2, 1, 3 }, i;

	if (l <= 0) return;
	nx = -dy / l * w / 2;
	ny = dx / l * w / 2;
	v[0].position = (SDL_FPoint){ x0 + nx, y0 + ny };
	v[1].position = (SDL_FPoint){ x0 - nx, y0 - ny };
	v[2].position = (SDL_FPoint){ x1 + nx, y1 + ny };
	v[3].position = (SDL_FPoint){ x1 - nx, y1 - ny };
	for (i = 0; i < 4; i++) { v[i].color = c; v[i].tex_coord = (SDL_FPoint){ 0, 0 }; }
	SDL_RenderGeometry(r, NULL, v, 4, idx, 6);
}

/* An arc about (cx, cy) of radius `rad`, `w` wide, from a0 to a1 (radians,
 * clockwise from the right) */
static void arc(SDL_Renderer *r, float cx, float cy, float rad, float w, float a0, float a1, SDL_Color c)
{
	enum { SEG = 40 };
	SDL_Vertex v[2 * (SEG + 1)];
	int idx[6 * SEG], n, i;
	float ro = rad + w / 2, ri = rad - w / 2;

	n = (int)ceilf(SEG * fabsf(a1 - a0) / (2 * (float)M_PI));
	if (n < 1) n = 1;
	if (n > SEG) n = SEG;
	for (i = 0; i <= n; i++) {
		float t = a0 + (a1 - a0) * i / n;

		v[2 * i].position = (SDL_FPoint){ cx + ro * cosf(t), cy + ro * sinf(t) };
		v[2 * i + 1].position = (SDL_FPoint){ cx + ri * cosf(t), cy + ri * sinf(t) };
		v[2 * i].color = v[2 * i + 1].color = c;
		v[2 * i].tex_coord = v[2 * i + 1].tex_coord = (SDL_FPoint){ 0, 0 };
	}
	for (i = 0; i < n; i++) {
		int b = 2 * i;

		idx[6 * i] = b;
		idx[6 * i + 1] = b + 1;
		idx[6 * i + 2] = b + 2;
		idx[6 * i + 3] = b + 2;
		idx[6 * i + 4] = b + 1;
		idx[6 * i + 5] = b + 3;
	}
	SDL_RenderGeometry(r, NULL, v, 2 * (n + 1), idx, 6 * n);
}

/* A download's ring `s` across about (cx, cy), the status corner's mark
 * (src/status.c): the whole in **text-dim**, as far as it has got in `c`
 * from the top, an arrow down in its middle in `arrow` */
static void ring(SDL_Renderer *r, int cx, int cy, int s, int pct, SDL_Color c, SDL_Color arrow)
{
	float k = s / 24.0f, rad = 10 * k, w = 3 * k, top = -(float)M_PI / 2;

	arc(r, cx, cy, rad, w, 0, 2 * (float)M_PI, COL(text_dim));
	if (pct > 0) arc(r, cx, cy, rad, w, top, top + 2 * (float)M_PI * (pct > 100 ? 100 : pct) / 100, c);
	stroke(r, cx, cy - 5 * k, cx, cy + 3 * k, 2.2f * k, arrow);
	stroke(r, cx - 3.5f * k, cy - 0.5f * k, cx + 0.4f * k, cy + 3.4f * k, 2.2f * k, arrow);
	stroke(r, cx + 3.5f * k, cy - 0.5f * k, cx - 0.4f * k, cy + 3.4f * k, 2.2f * k, arrow);
}

/* A progress bar 8 high: the track, and as far as it has got */
static void bar(SDL_Renderer *r, int x, int y, int w, int pct, SDL_Color track, SDL_Color c)
{
	fill(r, x, y, w, 8, 4, track);
	if (pct > 0) fill(r, x, y, w * (pct > 100 ? 100 : pct) / 100, 8, 4, c);
}

/* A chip at the top right, its right edge at `x1`: **raised** under
 * **text** when `on`, else an **edge** ring round **text-dim**, both in
 * `ink` when given (a warning); a mark before its words, UI_GLYPH_COUNT for
 * none. Its width. */
static int chip(SDL_Renderer *r, int x1, int top, const char *s, ui_glyph g, bool on, const SDL_Color *ink)
{
	int w = tw(28, false, s) + 36 + (g != UI_GLYPH_COUNT ? 36 : 0), x = x1 - w;
	SDL_Color c = ink ? *ink : on ? COL(text) : COL(text_dim);

	if (on) fill(r, x, top, w, 44, 22, COL(raised));
	else ringed(r, x, top, w, 44, 22, 2, ink ? *ink : COL(edge), COL(ground));
	if (g != UI_GLYPH_COUNT) {
		ui_glyph_draw(r, g, x + 18 + 13, top + 22, 26, c);
		x += 36;
	}
	tx(r, 28, false, s, x + 18, top + 22, -1, c);
	return w;
}

/* A system's still icon (system-icons/<key>-still.png), kept while its page
 * is up */
#define ICONS 64
static struct { char tag[8]; SDL_Texture *t; } g_icon[ICONS];
static int g_nicon;

static SDL_Texture *icon_of(SDL_Renderer *r, const char *tag)
{
	char path[600];
	const char *key;
	int i;

	if (!tag || !*tag) return NULL;
	for (i = 0; i < g_nicon; i++) if (!strcmp(g_icon[i].tag, tag)) return g_icon[i].t;
	if (g_nicon == ICONS) return NULL;
	snprintf(g_icon[g_nicon].tag, sizeof g_icon[0].tag, "%s", tag);
	g_icon[g_nicon].t = NULL;
	if ((key = home_art_key(tag)) && *key &&
	    snprintf(path, sizeof path, "%s/system-icons/%s-still.png", P_ROOT, key) < (int)sizeof path &&
	    (g_icon[g_nicon].t = IMG_LoadTexture(r, path))) {
		SDL_SetTextureScaleMode(g_icon[g_nicon].t, SDL_ScaleModeNearest);
		SDL_SetTextureBlendMode(g_icon[g_nicon].t, SDL_BLENDMODE_BLEND);
	}
	return g_icon[g_nicon++].t;
}

static void icon(SDL_Renderer *r, const char *tag, int x, int y, int s, Uint8 alpha)
{
	SDL_Texture *t = icon_of(r, tag);

	if (!t) {
		/* No icon: a quiet square, so the rows stay in line */
		fill(r, x + s / 8, y + s / 8, s * 3 / 4, s * 3 / 4, DS_RADIUS_CHIP, ui_col(theme()->raised, alpha));
		return;
	}
	SDL_SetTextureAlphaMod(t, alpha);
	SDL_RenderCopy(r, t, NULL, &(SDL_Rect){ x, y, s, s });
	SDL_SetTextureAlphaMod(t, 255);
}

static void icons_free(void)
{
	int i;

	for (i = 0; i < g_nicon; i++) if (g_icon[i].t) SDL_DestroyTexture(g_icon[i].t);
	g_nicon = 0;
}

/* A page's heading with Zyper beside it, as Downloads' is: the title in
 * **title** **text**, and under it a mark (or a download's ring, `ring_pct`
 * >= 0) and a line in `sc` */
static ds_page_frame head(app *a, const char *title, const char *sub, ui_glyph g, int ring_pct, SDL_Color sc,
                          SDL_Color mc)
{
	ds_page_frame pf = page_top(a, 1.0f);
	int x = pf.head_x;

	tx_cut(a->r, 60, true, title, x, 150, -1, ZYPEROS_SCREEN_W - 64 - x, COL(text));
	if (sub && *sub) {
		if (ring_pct >= 0) {
			ring(a->r, x + 16, 208, 32, ring_pct, COL(accent_ink), COL(text));
			x += 44;
		} else if (g != UI_GLYPH_COUNT) {
			ui_glyph_draw(a->r, g, x + 16, 208, 32, mc);
			x += 44;
		}
		tx_cut(a->r, 37, false, sub, x, 208, -1, ZYPEROS_SCREEN_W - 64 - x, sc);
	}
	return pf;
}

/* A page with no Zyper: the ground, and the frame for its keys */
static ds_page_frame plain(app *a)
{
	draw_background(a);
	return ds_page_frame_of(false);
}

static void keys(app *a, const ds_page_frame *pf, const char *const *k, const char *const *w, int n)
{
	ds_page_foot(a->r, pf, k, w, n, DS_PAGE_FOOT_GAP, DS_PAGE_FOOT_GAP_TIGHT);
}

/* A line centred on `y`: a mark in `mc` and words in `c` */
static void line_at(app *a, int y, ui_glyph g, const char *s, SDL_Color mc, SDL_Color c)
{
	int w = tw(28, false, s), gw = g != UI_GLYPH_COUNT ? 30 + 14 : 0, room = ZYPEROS_SCREEN_W - 128, x;

	if (gw + w > room) w = room - gw;
	x = (ZYPEROS_SCREEN_W - gw - w) / 2;
	if (gw) ui_glyph_draw(a->r, g, x + 15, y, 30, mc);
	tx_cut(a->r, 28, false, s, x + gw, y, -1, w, c);
}

static void row_fill(SDL_Renderer *r, int x0, int x1, int y, int h)
{
	fill(r, x0, y, x1 - x0, h, DS_RADIUS_ROW, COL(accent));
}

/* The ground coming in over the foot of a cover, so the facts on it read:
 * clear at `y`, `most` from a third of the way down */
static void fade_up(SDL_Renderer *r, int x, int y, int w, int h, Uint8 most)
{
	ds_rgb g = theme()->ground;
	SDL_Vertex v[4];
	int idx[6] = { 0, 1, 2, 2, 1, 3 }, i, mid = h / 3;

	v[0].position = (SDL_FPoint){ x, y };
	v[1].position = (SDL_FPoint){ x + w, y };
	v[2].position = (SDL_FPoint){ x, y + mid };
	v[3].position = (SDL_FPoint){ x + w, y + mid };
	for (i = 0; i < 4; i++) {
		v[i].color = (SDL_Color){ g.r, g.g, g.b, i < 2 ? 0 : most };
		v[i].tex_coord = (SDL_FPoint){ 0, 0 };
	}
	SDL_RenderGeometry(r, NULL, v, 4, idx, 6);
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
	SDL_SetRenderDrawColor(r, g.r, g.g, g.b, most);
	SDL_RenderFillRect(r, &(SDL_Rect){ x, y + mid, w, h - mid });
}

/* ---- the page's loop ------------------------------------------------------------- */

typedef struct {
	void (*draw)(app *a, void *ctx, unsigned now);
	void *ctx;
} rp;

static void rp_base(app *a, void *ctx)
{
	rp *p = ctx;

	p->draw(a, p->ctx, anim_now());
}

/* A page's frames until its keys close it, MENU closes every screen or the
 * handheld sleeps: the input every frame; a frame drawn when something was
 * pressed and four times a second besides (a ring, a list that came) */
static void rp_run(app *a, void (*draw)(app *, void *, unsigned), bool (*keys_fn)(app *, void *), void *ctx)
{
	rp p = { draw, ctx };
	void (*was_page)(app *, void *) = g_base_page;
	void *was_ctx = g_base_ctx;
	int base = panel_base(), b;
	unsigned drawn = 0;

	g_base_page = rp_base;
	g_base_ctx = &p;
	while (!want_quit && a->running) {
		unsigned now;
		bool pressed = false;

		plat_input_poll(&a->in);
		mp4_poll();
		if (a->in.quit_requested) { a->running = false; break; }
		if (a->in.pressed[IN_POWER] || idle_due(a)) { power_off(a); break; }
		if (in_repeat(&a->in, IN_VOLUP))    plat_volume_nudge(+1);
		if (in_repeat(&a->in, IN_VOLDN))    plat_volume_nudge(-1);
		if (in_repeat(&a->in, IN_BRIGHTUP)) plat_brightness_nudge(+1);
		if (in_repeat(&a->in, IN_BRIGHTDN)) plat_brightness_nudge(-1);
		if (a->in.pressed[IN_MENU]) { menu_leaving(a); break; }
		for (b = 0; b < IN_COUNT; b++) if (a->in.pressed[b] || a->in.down[b]) pressed = true;
		if (!keys_fn(a, ctx) || g_menu_closing || !a->running) break;
		now = anim_now();
		if (!pressed && drawn && now - drawn < 250) {
			plat_input_wait(250 - (now - drawn));
			continue;
		}
		drawn = now ? now : 1;
		tick_tint(a);
		tick_theme(a);
		draw(a, ctx, now);
		panel_leave_draw(a, 0);
		plat_draw_osd(a->r);
		plat_present();
		ui_frame_rest(8);
	}
	mm_close(base, anim_now(), 0, g_menu_closing);
	g_base_page = was_page;
	g_base_ctx = was_ctx;
}

/* Up and down a list of `n`, the cursor kept in a window of `shown` from
 * `*top`; L1 and R1 a window at a time */
static void list_step(in_state *in, int *sel, int *top, int n, int shown)
{
	int was = *sel;

	if (n <= 0) return;
	if (in_repeat(in, IN_UP))   *sel = *sel > 0 ? *sel - 1 : n - 1;
	if (in_repeat(in, IN_DOWN)) *sel = *sel < n - 1 ? *sel + 1 : 0;
	if (in_repeat(in, IN_L1))   *sel = *sel - shown > 0 ? *sel - shown : 0;
	if (in_repeat(in, IN_R1))   *sel = *sel + shown < n - 1 ? *sel + shown : n - 1;
	if (*sel < *top) *top = *sel;
	if (*sel >= *top + shown) *top = *sel - shown + 1;
	if (*top > n - shown) *top = n - shown > 0 ? n - shown : 0;
	if (*sel != was) uisound_play(DS_SOUND_MOVE);
}

static void list_keys(app *a, int *sel, int *top, int n, int shown)
{
	list_step(&a->in, sel, top, n, shown);
}

/* ---- what the pages say --------------------------------------------------------- */

/* The shelf a RomM system's games go on: every system the handheld has
 * (systems.cfg), with the folder its shelf reads, not only those the home
 * shows - the home leaves out a system with no game on the card yet, and
 * that is the system a download is wanted for */
static const system_cfg *shelf_of(app *a, const char *tag)
{
	static systems_cfg *all;
	int i;

	(void)a;
	if (!tag) return NULL;
	if (!all) {
		char path[CFG_STR * 2];

		snprintf(path, sizeof path, "%s/systems.cfg", P_ROOT);
		if (!(all = calloc(1, sizeof *all))) return NULL;
		if (cfg_load_systems(path, all)) shelf_folders_apply(all);
		else fprintf(stderr, "romm: %s not read\n", path);
	}
	for (i = 0; i < all->count; i++)
		if (!strcmp(all->systems[i].tag, tag)) return &all->systems[i];
	return NULL;
}

static void host_of(const char *url, char *out, size_t n)
{
	const char *h = strstr(url, "://");

	snprintf(out, n, "%s", h ? h + 3 : url);
}

static void size_text(long long b, char *out, size_t n)
{
	if (b >= 1024LL * 1024 * 1024) snprintf(out, n, "%.1f GB", b / (1024.0 * 1024 * 1024));
	else if (b >= 10 * 1024 * 1024) snprintf(out, n, "%lld MB", (b + 512 * 1024) / (1024 * 1024));
	else if (b >= 1024 * 1024) snprintf(out, n, "%.1f MB", b / (1024.0 * 1024));
	else snprintf(out, n, "%lld KB", (b + 1023) / 1024);
}

static void when_text(time_t t, char *out, size_t n)
{
	time_t now = time(NULL);
	struct tm a, b;

	localtime_r(&t, &a);
	localtime_r(&now, &b);
	strftime(out, n, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : "%d/%m %H:%M", &a);
}

/* A system's name as the handheld says it (its shelf's), else RomM's */
static const char *sys_name(app *a, const romm_platform *p)
{
	const system_cfg *sc = p ? shelf_of(a, p->tag) : NULL;

	return sc ? sc->name : p ? p->name : "?";
}

static unsigned sys_rgb(app *a, const romm_platform *p)
{
	const system_cfg *sc = p ? shelf_of(a, p->tag) : NULL;

	return sc ? sc->accent : CFG_NO_COLOR;
}

/* Where a game of the catalog goes on the card: its shelf's folder, and
 * the file in it (`path` NULL for the folder alone) */
static bool rom_path(app *a, const rommcat_rom *r, char *dir, size_t dn, char *path, size_t pn)
{
	const romm_platform *p = rommcat_platform(r->platform);
	const system_cfg *sc = p ? shelf_of(a, p->tag) : NULL;

	if (!sc || snprintf(dir, dn, "%s/%s", P_ROMS, sc->folder) >= (int)dn) return false;
	return !path || snprintf(path, pn, "%s/%s", dir, r->file) < (int)pn;
}

/* The first name of a shelf's BIOS, and whether it is in Bios/: false for
 * a shelf that needs none */
static bool bios_of(const system_cfg *sc, char *name, size_t n, bool *here)
{
	char dir[600];
	bios_result br;

	if (!sc || (!sc->disc_bios[0] && !sc->type_bios[0])) return false;
	snprintf(dir, sizeof dir, "%s/Bios", P_CARD);
	memset(&br, 0, sizeof br);
	*here = bios_check(sc, dir, &br) == BIOS_OK;
	snprintf(name, n, "%s", !*here && br.name[0] ? br.name : sc->disc_bios[0] ? sc->disc_bios : sc->type_bios);
	name[strcspn(name, ",")] = '\0';
	return true;
}

/* ---- what is on the card ----------------------------------------------------------
 *
 * Which of the catalog's games are on the card: a look at each file once
 * for each catalog and again when a download ends, never every frame. The
 * library's "41 here", a system's "12 on this card", a row's tick. */

static struct {
	unsigned gen, done, ver; /* the catalog, finished downloads, and scan generation */
	bool made;
	unsigned char *here;    /* one for each game of the catalog */
	int n, all_here;
	int plat_here[ROMMCAT_PLATFORMS];
	long long plat_bytes[ROMMCAT_PLATFORMS];
} g_card;

void romm_card_invalidate(void)
{
	g_card.made = false;
}

static int plat_index(long id)
{
	int n, i;
	const romm_platform *p = rommcat_platforms(&n);

	for (i = 0; i < n; i++) if (p[i].id == id) return i;
	return -1;
}

static void card_scan(app *a)
{
	int n, i;
	const rommcat_rom *roms = rommcat_roms(&n);
	unsigned done = rommdl_done_gen();
	char dir[512], path[800];
	struct stat st;

	if (g_card.made && g_card.gen == rommcat_gen() && g_card.done == done) return;
	g_card.made = true;
	g_card.gen = rommcat_gen();
	g_card.done = done;
	g_card.ver++;
	free(g_card.here);
	g_card.here = n > 0 ? calloc((size_t)n, 1) : NULL;
	g_card.n = g_card.here ? n : 0;
	memset(g_card.plat_here, 0, sizeof g_card.plat_here);
	memset(g_card.plat_bytes, 0, sizeof g_card.plat_bytes);
	g_card.all_here = 0;
	for (i = 0; i < g_card.n; i++) {
		int pi;

		if (roms[i].multi || !rom_path(a, &roms[i], dir, sizeof dir, path, sizeof path) || stat(path, &st) != 0)
			continue;
		g_card.here[i] = 1;
		g_card.all_here++;
		if ((pi = plat_index(roms[i].platform)) >= 0) {
			g_card.plat_here[pi]++;
			g_card.plat_bytes[pi] += st.st_size;
		}
	}
}

static bool here_at(int i)
{
	return i >= 0 && i < g_card.n && g_card.here[i];
}

/* A game's download in the queue that is not over, the newest; NULL none */
static const rommdl_item *queued_of(long rom)
{
	int n, i;
	const rommdl_item *it = rommdl_items(&n);

	for (i = n - 1; i >= 0; i--)
		if (it[i].rom == rom && it[i].state != ROMMDL_DONE && it[i].state != ROMMDL_HAD) return &it[i];
	return NULL;
}

/* ---- the selected game's cover --------------------------------------------------------
 *
 * RomM's small cover, fetched once into <userdata>/romm/covers/<id> and
 * read from there after; a game RomM has none for keeps an empty file
 * there, so it is not asked for again. One request at a time, on a thread
 * of its own: the page asks for the selected game's, and when the selection
 * moved on while one was coming, the one selected then is asked for next. */

static struct {
	pthread_t thr;
	bool on;
	_Atomic int state;       /* 1 asking, 2 came, 3 none came */
	long asked;
	char url[ROMM_URL_MAX * 2], path[600], hdr[ROMM_TOKEN_MAX + 32];
	SDL_Texture *t, *gen;    /* the cover that came; the generated card */
	long t_id, gen_id;
	int tw, th;
} g_cover;

static void cover_path(long id, char *out, size_t n)
{
	snprintf(out, n, "%s/romm/covers/%ld", P_USERDATA, id);
}

static void *cover_main(void *arg)
{
	net_call_req q = { .url = g_cover.url, .header = g_cover.hdr, .to = g_cover.path, .timeout_s = ROMM_TIMEOUT_S };
	int http = 0;

	(void)arg;
	atomic_store(&g_cover.state, net_call(&q, NULL, 0, &http) >= 0 ? 2 : 3);
	if (http == 404) atomic_store(&g_cover.state, 4);
	return NULL;
}

/* The one asked for, settled: a 404 is kept as none */
static void cover_settle(void)
{
	int st;

	if (!g_cover.on || (st = atomic_load(&g_cover.state)) == 1) return;
	pthread_join(g_cover.thr, NULL);
	g_cover.on = false;
	memset(g_cover.hdr, 0, sizeof g_cover.hdr);
	if (st == 4) {
		FILE *f = fopen(g_cover.path, "w");

		if (!f || fclose(f) != 0) fprintf(stderr, "romm: %s not kept\n", g_cover.path);
	} else if (st == 3) {
		fprintf(stderr, "romm: game %ld's cover did not come\n", g_cover.asked);
	}
}

/* Game `r`'s cover, or NULL while there is none here */
static SDL_Texture *cover_of(app *a, const rommcat_rom *r)
{
	struct stat st;
	char path[600], dir[600];

	if (!r) return NULL;
	cover_settle();
	if (g_cover.t && g_cover.t_id == r->id) return g_cover.t;
	cover_path(r->id, path, sizeof path);
	if (stat(path, &st) == 0) {
		if (st.st_size == 0) return NULL;
		if (g_cover.t) SDL_DestroyTexture(g_cover.t);
		g_cover.t = IMG_LoadTexture(a->r, path);
		g_cover.t_id = r->id;
		if (g_cover.t) {
			SDL_QueryTexture(g_cover.t, NULL, NULL, &g_cover.tw, &g_cover.th);
			SDL_SetTextureScaleMode(g_cover.t, SDL_ScaleModeLinear);
		} else {
			fprintf(stderr, "romm: %s is no picture: %s\n", path, IMG_GetError());
		}
		return g_cover.t;
	}
	if (g_cover.on || !r->cover || !r->cover[0] || !romm_paired() || !net_online()) return NULL;
	snprintf(dir, sizeof dir, "%s/romm/covers", P_USERDATA);
	if (mkdir(dir, 0700) != 0 && stat(dir, &st) != 0) return NULL;
	if (!romm_cover_url(romm_server(), r->cover, g_cover.url, sizeof g_cover.url) ||
	    !romm_auth_header(g_cover.hdr, sizeof g_cover.hdr))
		return NULL;
	snprintf(g_cover.path, sizeof g_cover.path, "%s", path);
	g_cover.asked = r->id;
	atomic_store(&g_cover.state, 1);
	if (pthread_create(&g_cover.thr, NULL, cover_main, NULL) != 0) {
		memset(g_cover.hdr, 0, sizeof g_cover.hdr);
		return NULL;
	}
	g_cover.on = true;
	return NULL;
}

static void covers_free(void)
{
	if (g_cover.on) {
		pthread_join(g_cover.thr, NULL);
		g_cover.on = false;
		memset(g_cover.hdr, 0, sizeof g_cover.hdr);
	}
	if (g_cover.t) SDL_DestroyTexture(g_cover.t);
	if (g_cover.gen) SDL_DestroyTexture(g_cover.gen);
	g_cover.t = g_cover.gen = NULL;
	g_cover.t_id = g_cover.gen_id = 0;
}

/* The selected game's card at (x, y), w by h: its cover from RomM at its
 * own shape, or the launcher's generated card for it in its system's
 * colour while there is none */
static void big_card(app *a, const rommcat_rom *r, int x, int y, int w, int h)
{
	SDL_Texture *t = cover_of(a, r);
	SDL_Rect q = { x, y, w, h };

	if (t && g_cover.tw > 0 && g_cover.th > 0) {
		float k = fminf((float)w / g_cover.tw, (float)h / g_cover.th);
		int dw = (int)(g_cover.tw * k), dh = (int)(g_cover.th * k);

		q = (SDL_Rect){ x + (w - dw) / 2, y, dw, dh };
		ui_lift(a->r, &q, CFG_NO_COLOR, UI_LIFT_FOCUS);
		SDL_RenderCopy(a->r, t, NULL, &q);
		return;
	}
	{
		/* No cover yet: the card in its system's colour, as the mockup's
		 * stand-in, with no words on it - the name is under it */
		unsigned rgb = sys_rgb(a, rommcat_platform(r->platform));
		SDL_Color c = rgb == CFG_NO_COLOR ? COL(raised)
		                                  : (SDL_Color){ (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255 };

		ui_lift(a->r, &q, CFG_NO_COLOR, UI_LIFT_FOCUS);
		fill(a->r, x, y, w, h, DS_RADIUS_CARD, c);
		fill(a->r, x + w / 12, y + w / 6, w - w / 6, h * 3 / 5, DS_RADIUS_CARD - 6, ui_fade(COL(text_soft), 0.18f));
	}
}

/* ---- the pairing: where the server is, the code, and paired ------------------------ */

static void paired_page(app *a);
static void library_page(app *a);

typedef struct {
	romm_pair_state st;
	bool done;
	/* What RomM gave: its code, the page it is typed on, until when */
	const char *code, *link;
	time_t until;
} pair_ctx;

static void pair_read(pair_ctx *p)
{
	p->st = romm_pair_poll();
	p->code = romm_pair_code();
	p->link = romm_pair_link();
	p->until = romm_pair_until();
}

/* The code's letters on keys, a gap at its middle, as RomM's page shows it */
static void code_keys(app *a, const char *code, int x, int y, int kw)
{
	char c[16];
	int n = 0, i, kh = kw * 13 / 10;

	for (i = 0; code[i] && n < (int)sizeof c - 1; i++)
		if (code[i] != '-' && code[i] != ' ') c[n++] = code[i];
	for (i = 0; i < n; i++) {
		char one[2] = { c[i], 0 };

		ringed(a->r, x, y, kw, kh, DS_RADIUS_KEY, 2, COL(edge), COL(surface));
		tx(a->r, kw * 8 / 10, true, one, x + kw / 2, y + kh / 2, 0, COL(text));
		x += kw + 8 + (i == n / 2 - 1 ? 24 : 0);
	}
}

static void pair_draw(app *a, void *ctx, unsigned now)
{
	pair_ctx *p = ctx;
	ds_page_frame pf;
	char step[64], sub[192], line[160];
	const char *k[2] = { "X", "B" };
	const char *w[2] = { T(S_ROMM_NEW_CODE), T(S_PANEL_CANCEL) };
	int W = ZYPEROS_SCREEN_W;

	(void)now;
	snprintf(step, sizeof step, T(S_ROMM_STEP_N), 2, 2);
	snprintf(sub, sizeof sub, "%s \xc2\xb7 %s", step, T(S_ROMM_APPROVE_PHONE));
	pf = head(a, T(S_ROMM_PAIR_HEADING), sub, UI_GLYPH_PHONE, -1, COL(text_soft), COL(text_soft));
	if (p->st == ROMM_PAIR_CODE) {
		int qs = WIDE() ? 336 : 296, qx = WIDE() ? 96 : 64, qy = 272, side, module;
		int rx = qx + qs + (WIDE() ? 64 : 40), rw = W - 64 - rx, kw, sy, i;
		const char *link = p->link;
		const char *steps[3];
		char approve[160], open[ROMM_URL_MAX + 128], host[ROMM_URL_MAX + 96], *qm;
		time_t left = p->until - time(NULL);

		/* The code to scan on the launcher's own tile for codes (src/hotpanel.h) */
		side = hotpanel_code_side(link, 1);
		module = side > 0 ? qs / side : 0;
		if (module > 0) hotpanel_code_in(a->r, qx, qy, qs, module, link);
		/* Or by hand: the page, and the code on keys */
		host_of(link, host, sizeof host);
		if ((qm = strchr(host, '?'))) *qm = '\0';
		snprintf(open, sizeof open, T(S_ROMM_OR_OPEN), host);
		tx_cut(a->r, 28, false, open, rx, 300, -1, rw, COL(text_soft));
		kw = WIDE() ? 64 : (rw - 7 * 8 - 24) / 8;
		code_keys(a, p->code, rx, 340, kw);
		sy = 340 + kw * 13 / 10 + 40;
		snprintf(approve, sizeof approve, T(S_ROMM_STEP_APPROVE), ROMM_CLIENT);
		steps[0] = T(S_ROMM_STEP_SCAN);
		steps[1] = T(S_ROMM_STEP_SIGN_IN);
		steps[2] = approve;
		for (i = 0; i < 3; i++) {
			char num[4];
			int mid = sy + i * 48 + 18;

			snprintf(num, sizeof num, "%d", i + 1);
			fill(a->r, rx, mid - 18, 36, 36, 18, COL(raised));
			tx(a->r, 22, true, num, rx + 18, mid, 0, COL(text));
			tx_cut(a->r, WIDE() ? 37 : 30, false, steps[i], rx + 52, mid, -1, rw - 52, COL(text_soft));
		}
		if (left < 0) left = 0;
		snprintf(line, sizeof line, T(S_ROMM_WAITING_APPROVAL), (int)(left / 60), (int)(left % 60));
		line_at(a, pf.line_y, UI_GLYPH_SYNC, line, COL(accent_ink), COL(text_dim));
	} else {
		const char *said = T(S_ROMM_PAIR_ASKING);
		bool bad = true;

		switch (p->st) {
		case ROMM_PAIR_DENIED:    said = T(S_ROMM_PAIR_DENIED); break;
		case ROMM_PAIR_EXPIRED:   said = T(S_ROMM_PAIR_EXPIRED); break;
		case ROMM_PAIR_NO_SERVER: said = T(S_ROMM_PAIR_NO_SERVER); break;
		case ROMM_PAIR_REFUSED:   said = T(S_ROMM_PAIR_REFUSED); break;
		default:                  bad = false; break;
		}
		line_at(a, 420, bad ? UI_GLYPH_WARN : UI_GLYPH_SYNC, said, bad ? COL(warning) : COL(accent_ink),
		        bad ? COL(warning) : COL(text_soft));
	}
	keys(a, &pf, k, w, 2);
}

static bool pair_keys(app *a, void *ctx)
{
	pair_ctx *p = ctx;

	pair_read(p);
	if (p->st == ROMM_PAIR_PAIRED) { p->done = true; return false; }
	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	/* X a new code; A too, once the last one ended */
	if (a->in.pressed[IN_X] ||
	    (a->in.pressed[IN_ACCEPT] && p->st != ROMM_PAIR_ASKING && p->st != ROMM_PAIR_CODE)) {
		uisound_play(DS_SOUND_ACCEPT);
		romm_pair_stop();
		romm_pair_begin();
		pair_read(p);
	}
	return true;
}

/* Step 2: the code, until RomM says yes; then what came */
static bool pair_page(app *a)
{
	pair_ctx p;

	memset(&p, 0, sizeof p);
	if (!romm_pair_begin()) return false;
	pair_read(&p);
	rp_run(a, pair_draw, pair_keys, &p);
	romm_pair_stop();
	if (p.done) {
		uisound_play(DS_SOUND_ACCEPT);
		rommcat_refresh();
		paired_page(a);
	}
	return p.done;
}

/* Step 1: where the server is, typed here; a good address goes on to step 2 */
typedef struct {
	bool go;
} server_ctx;

static void server_draw(app *a, void *ctx, unsigned now)
{
	ds_page_frame pf;
	char step[64], sub[192], host[ROMM_URL_MAX], ssid[WIFI_SSID_MAX] = "", line[160];
	const char *k[2] = { "A", "B" };
	const char *w[2] = { T(S_KEYHINT_CHOOSE), T(S_DOWNLOADS_KEY_BACK) };
	int tile_w = WIDE() ? 520 : 440, th = 296, x = (ZYPEROS_SCREEN_W - tile_w) / 2, y = 288;

	(void)ctx; (void)now;
	snprintf(step, sizeof step, T(S_ROMM_STEP_N), 1, 2);
	snprintf(sub, sizeof sub, "%s \xc2\xb7 %s", step, T(S_ROMM_WHERE));
	pf = head(a, T(S_ROMM_PAIR_HEADING), sub, UI_GLYPH_SERVER, -1, COL(text_soft), COL(text_soft));
	fill(a->r, x, y, tile_w, th, DS_RADIUS_PANEL, COL(accent));
	ui_glyph_draw(a->r, UI_GLYPH_KEYBOARD, x + tile_w / 2, y + 32 + 36, 72, COL(on_accent));
	tx(a->r, WIDE() ? 49 : 40, false, T(S_ROMM_TYPE_ADDRESS), x + tile_w / 2, y + 32 + 72 + 20 + 22, 0, COL(on_accent));
	if (romm_server()[0]) host_of(romm_server(), host, sizeof host);
	else snprintf(host, sizeof host, "https://romm.home.lan");
	tx_cut(a->r, 28, false, host, x + tile_w / 2, y + 32 + 72 + 20 + 50 + 12 + 14, 0, tile_w - 64,
	       ui_fade(COL(on_accent), 0.75f));
	if (wifi_status(ssid, sizeof ssid, NULL, 0) == WIFI_CONNECTED && ssid[0])
		snprintf(line, sizeof line, T(S_ROMM_CONNECTED_TO), ssid);
	else
		snprintf(line, sizeof line, "%s", T(S_MENU_NEEDS_WIFI));
	line_at(a, pf.line_y, UI_GLYPH_WIFI, line, COL(text_dim), COL(text_dim));
	keys(a, &pf, k, w, 2);
}

static bool server_keys(app *a, void *ctx)
{
	server_ctx *s = ctx;
	char typed[ROMM_URL_MAX];

	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	if (!a->in.pressed[IN_ACCEPT]) return true;
	uisound_play(DS_SOUND_ACCEPT);
	snprintf(typed, sizeof typed, "%s", romm_server());
	kb_placeholder_next("https://romm.home.lan");
	if (keyboard_prompt(a, T(S_ROMM_SERVER_PROMPT), typed, (int)sizeof typed) != KB_ACCEPT) return true;
	if (!romm_server_keep(typed)) {
		uisound_play(DS_SOUND_DENY);
		result_message(a, T(S_ROMM_PAIR_HEADING), T(S_ROMM_SERVER_BAD));
		return true;
	}
	s->go = true;
	return false;
}

static bool server_page(app *a)
{
	server_ctx s = { false };

	rp_run(a, server_draw, server_keys, &s);
	return s.go && pair_page(a);
}

/* Paired: who, where, and what is there */
typedef struct {
	bool open;
} paired_ctx;

static void paired_draw(app *a, void *ctx, unsigned now)
{
	ds_page_frame pf;
	int W = ZYPEROS_SCREEN_W, cx = W / 2, fw = 232, fx = cx - (fw * 3 + 48) / 2, i, n, np;
	char who[ROMM_URL_MAX + 96], host[ROMM_URL_MAX], shows[160], num[3][24];
	const char *k[2] = { "A", "B" };
	const char *w[2] = { T(S_ROMM_OPEN_LIBRARY), T(S_SCRAPER_KEY_CLOSE) };
	const char *lab[3] = { T(S_ROMM_GAMES_WORD), T(S_ROMM_SYSTEMS_WORD), T(S_ROMM_SYNC_TITLE) };
	bool listed = rommcat_when() && rommcat_poll() != ROMMCAT_RUNNING;

	(void)ctx; (void)now;
	pf = plain(a);
	draw_zyper(a->r, cx, 196, 168, 0.0f, 1.0f, 0.0f, 255);
	fill(a->r, cx + 36, 104, 64, 64, 32, COL(accent));
	ui_glyph_draw(a->r, UI_GLYPH_CHECK, cx + 68, 136, 40, COL(on_accent));
	tx(a->r, 60, true, T(S_ROMM_PAIR_DONE), cx, 336, 0, COL(text));
	host_of(romm_server(), host, sizeof host);
	if (rommcat_user()[0]) snprintf(who, sizeof who, T(S_ROMM_WHO_ON), rommcat_user(), host);
	else snprintf(who, sizeof who, "%s", host);
	tx_cut(a->r, 37, false, who, cx, 392, 0, W - 128, COL(text_soft));
	snprintf(shows, sizeof shows, T(S_ROMM_SHOWS_AS), ROMM_CLIENT);
	tx_cut(a->r, 28, false, shows, cx, 436, 0, W - 128, COL(text_dim));
	rommcat_roms(&n);
	rommcat_platforms(&np);
	if (listed) {
		snprintf(num[0], sizeof num[0], "%d", n);
		snprintf(num[1], sizeof num[1], "%d", np);
	} else {
		snprintf(num[0], sizeof num[0], "\xe2\x80\xa6");
		snprintf(num[1], sizeof num[1], "\xe2\x80\xa6");
	}
	snprintf(num[2], sizeof num[2], "%s", T(S_ROMM_ON));
	for (i = 0; i < 3; i++) {
		int x = fx + i * (fw + 24);

		ringed(a->r, x, 472, fw, 128, DS_RADIUS_CARD, 3, COL(edge), COL(surface));
		tx(a->r, 49, true, num[i], x + fw / 2, 472 + 48, 0, COL(text));
		tx_cut(a->r, 28, false, lab[i], x + fw / 2, 472 + 92, 0, fw - 24, COL(text_dim));
	}
	keys(a, &pf, k, w, 2);
}

static bool paired_keys(app *a, void *ctx)
{
	paired_ctx *p = ctx;

	rommcat_poll();
	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	if (a->in.pressed[IN_ACCEPT]) { uisound_play(DS_SOUND_ACCEPT); p->open = true; return false; }
	return true;
}

static void paired_page(app *a)
{
	paired_ctx p = { false };

	rp_run(a, paired_draw, paired_keys, &p);
	if (p.open) library_page(a);
}

/* ---- why RomM could not be reached ------------------------------------------------
 *
 * The steps in the order they are taken - the Wi-Fi, the server's name,
 * RomM's own answer - each with what it came to: a tick, the one that
 * failed in **warning**, and what is after it not tried. A Try Again (Pair
 * Again when RomM refused the pairing), Y the list kept on the card. */

typedef enum { REACH_BACK, REACH_AGAIN, REACH_OFFLINE, REACH_PAIR } reach_answer;

typedef struct {
	romm_err err;
	bool offline_ok;
	char val[3][ROMM_URL_MAX], sub[ROMM_URL_MAX + 96];
	int bad;                   /* the step that failed */
	reach_answer said;
} reach_ctx;

static void reach_draw(app *a, void *ctx, unsigned now)
{
	reach_ctx *r = ctx;
	ds_page_frame pf;
	int W = ZYPEROS_SCREEN_W, pw = W - 128 < 896 ? W - 128 : 896, px = (W - pw) / 2, i, n = 0;
	const char *lab[3] = { T(S_ROMM_REACH_WIFI), T(S_ROMM_REACH_NAME), T(S_ROMM_REACH_ANSWERS) };
	const char *k[3], *w[3];

	(void)now;
	pf = head(a, T(S_ROMM_REACH_HEADING), r->sub, UI_GLYPH_WARN, -1, COL(warning), COL(warning));
	ui_panel(a->r, &(SDL_Rect){ px, 272, pw, 280 }, DS_RADIUS_PANEL);
	for (i = 0; i < 3; i++) {
		int y = 300 + i * 80, lw;
		bool ok = i < r->bad, bad = i == r->bad;

		ui_glyph_draw(a->r, ok ? UI_GLYPH_CHECK : bad ? UI_GLYPH_WARN : UI_GLYPH_CLOCK, px + 40 + 16, y + 24, 32,
		              ok ? COL(accent_ink) : bad ? COL(warning) : COL(text_dim));
		lw = tx(a->r, 37, false, lab[i], px + 96, y + 24, -1, ok || bad ? COL(text) : COL(text_dim));
		tx_cut(a->r, 28, false, r->val[i], px + pw - 40, y + 24, 1, pw - 96 - 40 - lw - 24,
		       bad ? COL(warning) : ok ? COL(text_soft) : COL(text_dim));
		if (i < 2) hline(a->r, px + 40, y + 63, pw - 80, COL(edge));
	}
	line_at(a, pf.line_y, UI_GLYPH_COUNT, T(S_ROMM_REACH_NOTE), COL(text_dim), COL(text_dim));
	k[n] = "A";
	w[n++] = T(r->err == ROMM_E_UNPAIRED ? S_ROMM_PAIR_AGAIN : S_ROMM_TRY_AGAIN);
	if (r->offline_ok) { k[n] = "Y"; w[n++] = T(S_ROMM_OFFLINE_LIST); }
	k[n] = "B";
	w[n++] = T(S_DOWNLOADS_KEY_BACK);
	keys(a, &pf, k, w, n);
}

static bool reach_keys(app *a, void *ctx)
{
	reach_ctx *r = ctx;

	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); r->said = REACH_BACK; return false; }
	if (a->in.pressed[IN_Y] && r->offline_ok) {
		uisound_play(DS_SOUND_ACCEPT);
		r->said = REACH_OFFLINE;
		return false;
	}
	if (a->in.pressed[IN_ACCEPT]) {
		uisound_play(DS_SOUND_ACCEPT);
		r->said = r->err == ROMM_E_UNPAIRED ? REACH_PAIR : REACH_AGAIN;
		return false;
	}
	return true;
}

static reach_answer reach_page(app *a, romm_err err, int http, bool offline_ok)
{
	reach_ctx r;
	char host[ROMM_URL_MAX], ssid[WIFI_SSID_MAX] = "";

	memset(&r, 0, sizeof r);
	r.err = net_online() ? err : ROMM_E_WIFI;
	r.offline_ok = offline_ok;
	host_of(romm_server(), host, sizeof host);
	if (wifi_status(ssid, sizeof ssid, NULL, 0) == WIFI_CONNECTED && ssid[0])
		snprintf(r.val[0], sizeof r.val[0], T(S_ROMM_WIFI_CONNECTED), ssid);
	else
		snprintf(r.val[0], sizeof r.val[0], "%s", T(S_ROMM_STEP_OK));
	snprintf(r.val[1], sizeof r.val[1], "%s", host);
	snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_STEP_OK));
	r.bad = 2;
	switch (r.err) {
	case ROMM_E_WIFI:
		r.bad = 0;
		snprintf(r.val[0], sizeof r.val[0], "%s", T(S_ROMM_WIFI_OFF));
		snprintf(r.val[1], sizeof r.val[1], "%s", T(S_ROMM_STEP_SKIPPED));
		snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_STEP_SKIPPED));
		break;
	case ROMM_E_DNS:
		r.bad = 1;
		snprintf(r.val[1], sizeof r.val[1], "%s", T(S_ROMM_NAME_BAD));
		snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_STEP_SKIPPED));
		break;
	case ROMM_E_TIMEOUT:  snprintf(r.val[2], sizeof r.val[2], T(S_ROMM_NO_ANSWER), ROMM_TIMEOUT_S); break;
	case ROMM_E_TLS:      snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_TLS_BAD)); break;
	case ROMM_E_SERVER:
	case ROMM_E_REFUSED:  snprintf(r.val[2], sizeof r.val[2], T(S_ROMM_SERVER_ERR), http); break;
	case ROMM_E_UNPAIRED: snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_TAKEN_BACK)); break;
	default:              snprintf(r.val[2], sizeof r.val[2], "%s", T(S_ROMM_NO_LISTENER)); break;
	}
	/* The heading's line: the step that failed, of which server */
	if (r.bad == 0) snprintf(r.sub, sizeof r.sub, "%s", T(S_MENU_NEEDS_WIFI));
	else snprintf(r.sub, sizeof r.sub, "%s \xc2\xb7 %s", host, r.val[r.bad]);
	uisound_play(DS_SOUND_DENY);
	r.said = REACH_BACK;
	rp_run(a, reach_draw, reach_keys, &r);
	return r.said;
}

/* ---- the queue: RomM's downloads, in the order they go ----------------------------- */

typedef struct {
	int sel, top;
} queue_ctx;

#define QUEUE_SHOWN 5

static bool queue_stuck(void)
{
	int n, i;
	const rommdl_item *it = rommdl_items(&n);

	for (i = 0; i < n; i++)
		if (it[i].state == ROMMDL_WAIT_SERVER || it[i].state == ROMMDL_FAILED) return true;
	return false;
}

static const romm_platform *plat_of_tag(const char *tag)
{
	int n, i;
	const romm_platform *p = rommcat_platforms(&n);

	for (i = 0; i < n; i++) if (p[i].tag && !strcmp(p[i].tag, tag)) return &p[i];
	return NULL;
}

static void queue_draw(app *a, void *ctx, unsigned now)
{
	queue_ctx *q = ctx;
	int n, i, going = 0, at = 0, total = 0, pct = dlq_lane_pct(DLQ_ROMM), W = ZYPEROS_SCREEN_W;
	const rommdl_item *it = rommdl_items(&n);
	ds_page_frame pf;
	char sub[160], line[160];
	bool stuck = queue_stuck();
	int x0 = 40, x1 = W - 40, y = 268, bw = WIDE() ? 280 : 200;

	(void)now;
	for (i = 0; i < n; i++) {
		if (it[i].state == ROMMDL_FAILED || it[i].state == ROMMDL_HAD) continue;
		total++;
		if (it[i].state == ROMMDL_GOING) at = total;
		going += it[i].state == ROMMDL_QUEUED || it[i].state == ROMMDL_GOING;
	}
	if (stuck) {
		snprintf(sub, sizeof sub, T(S_ROMM_WAITING_ROMM), pct);
		pf = head(a, T(S_ROMM_DOWNLOADING), sub, UI_GLYPH_WARN, -1, COL(warning), COL(warning));
	} else if (going) {
		snprintf(sub, sizeof sub, T(S_ROMM_N_OF_N), at ? at : 1, total, pct);
		pf = head(a, T(S_ROMM_DOWNLOADING), sub, UI_GLYPH_COUNT, pct, COL(text_soft), COL(text_soft));
	} else {
		pf = head(a, T(S_ROMM_DOWNLOADING), T(n ? S_ROMM_ALL_CAME : S_ROMM_QUEUE_EMPTY), UI_GLYPH_CHECK, -1,
		          COL(text_soft), COL(accent_ink));
	}
	bar(a->r, pf.head_x, 236, W - pf.head_x - 64, going || stuck ? pct : n ? 100 : 0, COL(track), COL(accent_ink));
	for (i = q->top; i < n && i < q->top + QUEUE_SHOWN; i++, y += 72) {
		const rommdl_item *e = &it[i];
		const romm_platform *p = plat_of_tag(e->tag);
		bool sel = i == q->sel;
		SDL_Color tc = sel ? COL(on_accent) : COL(text_soft), mc = sel ? ui_fade(COL(on_accent), 0.75f) : COL(text_dim);
		char s1[32], s2[32], what[192];
		const char *sys = p ? sys_name(a, p) : e->tag;

		if (sel) row_fill(a->r, x0, x1, y, 68);
		icon(a->r, e->tag, x0 + 20, y + 10, 48, 255);
		tx_fit(a->r, 30, false, e->title, x0 + 88, y + 22, x1 - x0 - 88 - bw - 120, tc);
		size_text(e->bytes, s2, sizeof s2);
		switch (e->state) {
		case ROMMDL_GOING:
			size_text(e->bytes * rommdl_going_pct() / 100, s1, sizeof s1);
			snprintf(what, sizeof what, T(S_ROMM_X_OF_Y), sys, s1, s2);
			break;
		case ROMMDL_QUEUED:      snprintf(what, sizeof what, "%s \xc2\xb7 %s", T(S_ROMM_QUEUED), s2); break;
		case ROMMDL_WAIT_NET:    snprintf(what, sizeof what, "%s \xc2\xb7 %s", T(S_ROMM_WAIT_NET), s2); break;
		case ROMMDL_WAIT_SERVER: snprintf(what, sizeof what, "%s \xc2\xb7 %s", T(S_ROMM_WAIT_SERVER), s2); break;
		case ROMMDL_FAILED:
			if (e->http) snprintf(what, sizeof what, T(S_ROMM_FAILED_HTTP), e->http);
			else snprintf(what, sizeof what, "%s", T(S_ROMM_FAILED));
			break;
		default: snprintf(what, sizeof what, "%s \xc2\xb7 %s", sys, s2); break;
		}
		tx_fit(a->r, 22, false, what, x0 + 88, y + 50, x1 - x0 - 88 - bw - 120,
		       e->state == ROMMDL_FAILED && !sel ? COL(warning) : mc);
		if (e->state == ROMMDL_DONE || e->state == ROMMDL_HAD) {
			ui_glyph_draw(a->r, UI_GLYPH_CHECK, x1 - 24 - 16, y + 34, 32, sel ? COL(on_accent) : COL(accent_ink));
		} else if (e->state != ROMMDL_QUEUED && e->state != ROMMDL_FAILED) {
			int pc = e->state == ROMMDL_GOING ? rommdl_going_pct() : 0;
			char ps[8];

			bar(a->r, x1 - 24 - bw - 72, y + 30, bw, pc, sel ? (SDL_Color){ 17, 19, 16, 46 } : COL(track),
			    sel ? COL(on_accent) : COL(accent_ink));
			snprintf(ps, sizeof ps, "%d%%", pc);
			tx(a->r, 24, false, ps, x1 - 24, y + 34, 1, mc);
		} else if (e->state == ROMMDL_QUEUED) {
			tx(a->r, 24, false, T(S_ROMM_WAITING), x1 - 24, y + 34, 1, mc);
		}
	}
	if (q->top + QUEUE_SHOWN < n) ds_more(a->r, W / 2.0f, (float)(y + 4), false, COL(text_dim));
	if (q->top > 0) ds_more(a->r, W / 2.0f, 268 - DS_MORE_H - 4, true, COL(text_dim));
	if (!n) line_at(a, 420, UI_GLYPH_COUNT, T(S_ROMM_QUEUE_EMPTY), COL(text_dim), COL(text_dim));
	if (stuck) {
		const char *k[3] = { "A", "B", "X" };
		const char *w[3] = { T(S_ROMM_TRY_AGAIN), T(S_ROMM_IN_BACKGROUND), T(S_ROMM_REMOVE) };

		snprintf(line, sizeof line, T(S_ROMM_NO_ANSWER_KEPT), ROMM_TIMEOUT_S);
		line_at(a, pf.line_y, UI_GLYPH_WARN, line, COL(warning), COL(warning));
		keys(a, &pf, k, w, 3);
	} else {
		const char *k[2] = { "B", "X" };
		const char *w[2] = { T(S_ROMM_IN_BACKGROUND), T(S_ROMM_REMOVE) };

		keys(a, &pf, k, w, n ? 2 : 1);
	}
}

static bool queue_keys(app *a, void *ctx)
{
	queue_ctx *q = ctx;
	int n;

	rommdl_items(&n);
	if (q->sel >= n) q->sel = n ? n - 1 : 0;
	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	list_keys(a, &q->sel, &q->top, n, QUEUE_SHOWN);
	if (a->in.pressed[IN_ACCEPT] && queue_stuck()) {
		uisound_play(DS_SOUND_ACCEPT);
		rommdl_retry(true);
	}
	if (a->in.pressed[IN_X] && n) {
		uisound_play(DS_SOUND_BACK);
		rommdl_remove(q->sel);
	}
	return true;
}

static void queue_open(queue_ctx *q)
{
	int n, i;
	const rommdl_item *it = rommdl_items(&n);

	memset(q, 0, sizeof *q);
	/* On the one going, else the last added */
	q->sel = n ? n - 1 : 0;
	for (i = 0; i < n; i++) if (it[i].state == ROMMDL_GOING) q->sel = i;
	q->top = q->sel >= QUEUE_SHOWN ? q->sel - QUEUE_SHOWN + 1 : 0;
}

static void queue_page(app *a)
{
	queue_ctx q;

	queue_open(&q);
	rp_run(a, queue_draw, queue_keys, &q);
}

/* ---- games: a system's, or what a search of every system found -------------------- */

#define SMALL 16

typedef struct {
	app *a;
	char query[128];
	long only;                 /* a system's RomM id, 0 every system */
	bool system_page;          /* a system's games, opened from the library */
	int filter;                /* the system page's X: 0 all, 1 on the card, 2 not */
	int *hit;                  /* indices into the catalog, best first */
	int nhit, sel, top;
	unsigned gen, card_ver;    /* the catalog and the card's look the hits are of */
	long want_files;           /* a game of several files, its details asked for */
	int  want_at;
	struct { long id; SDL_Texture *t; } small[SMALL];   /* the rows' generated cards */
} games_ctx;

static const rommcat_rom *hit_rom(const games_ctx *g, int i, int *cat)
{
	int n;
	const rommcat_rom *roms = rommcat_roms(&n);

	if (!g->hit || i < 0 || i >= g->nhit || g->hit[i] >= n) return NULL;
	if (cat) *cat = g->hit[i];
	return &roms[g->hit[i]];
}

/* The catalog's games that the query, the system and the filter find:
 * into `hit` (room for every game), how many */
static int find_in(app *a, const char *query, long only, int filter, int *hit)
{
	int n, i, k = 0;
	const rommcat_rom *roms = rommcat_roms(&n);
	sr_item *items, *out;
	int m = 0, found;

	card_scan(a);
	if (n <= 0 || !hit) return 0;
	if (!query[0]) {
		/* No words: A to Z, as the catalog has them */
		for (i = 0; i < n; i++)
			if ((!only || roms[i].platform == only) && (!filter || here_at(i) == (filter == 1))) hit[k++] = i;
		return k;
	}
	items = malloc((size_t)n * sizeof *items);
	out = malloc((size_t)n * sizeof *out);
	if (items && out) {
		for (i = 0; i < n; i++)
			if ((!only || roms[i].platform == only) && (!filter || here_at(i) == (filter == 1)))
				items[m++] = (sr_item){ roms[i].name, roms[i].file, i, 0 };
		found = sr_search(query, items, m, out, m);
		for (i = 0; i < found && i < m; i++) hit[k++] = out[i].shelf;
	}
	free(items);
	free(out);
	return k;
}

static int games_shown(const games_ctx *g);

static void games_select_id(games_ctx *g, long id)
{
	int i, shown = games_shown(g);

	if (!id || g->nhit <= 0) return;
	for (i = 0; i < g->nhit; i++) {
		const rommcat_rom *r = hit_rom(g, i, NULL);

		if (r && r->id == id) {
			g->sel = i;
			if (g->sel < g->top) g->top = g->sel;
			if (g->sel >= g->top + shown) g->top = g->sel - shown + 1;
			if (g->top > g->nhit - shown) g->top = g->nhit - shown > 0 ? g->nhit - shown : 0;
			return;
		}
	}
}

static void games_find(games_ctx *g)
{
	int n;

	rommcat_roms(&n);
	free(g->hit);
	g->hit = n > 0 ? malloc((size_t)n * sizeof *g->hit) : NULL;
	g->gen = rommcat_gen();
	g->nhit = find_in(g->a, g->query, g->only, g->filter, g->hit);
	g->card_ver = g_card.ver;
}

/* The catalog replaced under the page, or a download ended / card rescanned
 * under a filter: found again, the cursor on the same game while it is there */
static void games_fresh(games_ctx *g)
{
	const rommcat_rom *r = hit_rom(g, g->sel, NULL);
	long id = r ? r->id : 0;
	int i, shown = games_shown(g);

	if (!g->want_files) rommcat_poll();
	card_scan(g->a);
	if (g->gen == rommcat_gen() && (!g->filter || g->card_ver == g_card.ver)) return;
	games_find(g);
	for (i = 0; i < g->nhit; i++) if (hit_rom(g, i, NULL)->id == id) { g->sel = i; break; }
	if (g->sel >= g->nhit) g->sel = g->nhit ? g->nhit - 1 : 0;
	if (g->top > g->sel) g->top = g->sel;
	if (g->sel >= g->top + shown) g->top = g->sel - shown + 1;
	if (g->top > g->nhit - shown) g->top = g->nhit - shown > 0 ? g->nhit - shown : 0;
}

static void small_free(games_ctx *g)
{
	int i;

	for (i = 0; i < SMALL; i++) {
		if (g->small[i].t) SDL_DestroyTexture(g->small[i].t);
		g->small[i].t = NULL;
		g->small[i].id = 0;
	}
}

/* A row's small card: the launcher's generated card for the game, made
 * once while it is on the page */
static SDL_Texture *small_card(games_ctx *g, const rommcat_rom *r)
{
	int i, at = -1, w, h;

	for (i = 0; i < SMALL; i++) {
		if (g->small[i].id == r->id) return g->small[i].t;
		if (at < 0 && !g->small[i].id) at = i;
	}
	if (at < 0) { small_free(g); at = 0; }
	g->small[at].id = r->id;
	g->small[at].t = ui_make_card(g->a->r, r->name, sys_rgb(g->a, rommcat_platform(r->platform)), &w, &h);
	return g->small[at].t;
}

/* A game's state: on the card, a download's, or none yet (its size) */
typedef enum { GS_GET, GS_HERE, GS_GOING, GS_QUEUED, GS_WAITING, GS_FAILED } game_st;

static game_st game_state(const rommcat_rom *r, int cat, int *pct)
{
	const rommdl_item *q = queued_of(r->id);

	*pct = 0;
	if (q) {
		switch (q->state) {
		case ROMMDL_GOING:  *pct = rommdl_going_pct(); return GS_GOING;
		case ROMMDL_QUEUED: return GS_QUEUED;
		case ROMMDL_FAILED: return GS_FAILED;
		default:            return GS_WAITING;
		}
	}
	return here_at(cat) ? GS_HERE : GS_GET;
}

/* The selected game's facts: "16 MB · USA · 2003" (and on the card), and
 * its save's last sync with RomM, "" for none */
static void game_facts(const rommcat_rom *r, int cat, char *l1, size_t n1, char *l2, size_t n2, ui_glyph *g2)
{
	const romm_platform *p = rommcat_platform(r->platform);
	rommsave_event ev;
	char sz[24];
	int w;

	size_text(r->bytes, sz, sizeof sz);
	w = snprintf(l1, n1, "%s", sz);
	if (r->region && r->region[0] && w < (int)n1) w += snprintf(l1 + w, n1 - (size_t)w, " \xc2\xb7 %s", r->region);
	if (r->year > 0 && w < (int)n1) w += snprintf(l1 + w, n1 - (size_t)w, " \xc2\xb7 %d", r->year);
	if (here_at(cat) && w < (int)n1) snprintf(l1 + w, n1 - (size_t)w, " \xc2\xb7 %s", T(S_ROMM_ON_THIS_CARD));
	l2[0] = '\0';
	*g2 = UI_GLYPH_COUNT;
	if (p && p->tag && rommsave_last_of(p->tag, r->file, &ev)) {
		char t[32];

		when_text(ev.when, t, sizeof t);
		snprintf(l2, n2, T(ev.warn ? S_ROMM_SAVE_DECIDE : S_ROMM_SAVE_SYNCED), t);
		*g2 = ev.warn ? UI_GLYPH_WARN : UI_GLYPH_CHECK;
	}
}

/* A game's RetroAchievements progress as RomM last had it for the account,
 * "12/40 achievements"; false for a game with none kept */
static bool ra_fact(const rommcat_rom *r, char *out, size_t n)
{
	int got, max;

	out[0] = '\0';
	if (!rommcat_ra_of(r->ra_id, &got, &max)) return false;
	snprintf(out, n, TN(S_ROMM_ACHIEVEMENTS, max), got, max);
	return true;
}

/* What a game's system needs to start it, in a line */
static void bios_line(app *a, const rommcat_rom *r, char *out, size_t n)
{
	const romm_platform *p = rommcat_platform(r->platform);
	char name[CFG_STR];
	bool here;

	if (!bios_of(p ? shelf_of(a, p->tag) : NULL, name, sizeof name, &here))
		snprintf(out, n, "%s", T(S_ROMM_NO_BIOS));
	else
		snprintf(out, n, T(here ? S_ROMM_BIOS_HERE : S_ROMM_BIOS_MISSING), name);
}

/* What a game's row says at its right edge `x1`: a tick (and Here), a ring
 * and how far, Queued, Failed, or its size (a down mark, with `words`) */
static void state_mark(app *a, game_st st, int pct, const char *size, int x1, int mid, int pt, bool sel, bool words)
{
	SDL_Color ink = sel ? COL(on_accent) : COL(accent_ink), c = sel ? ui_fade(COL(on_accent), 0.75f) : COL(text_dim);
	char s[16];
	int x = x1;

	switch (st) {
	case GS_HERE:
		if (words) x -= tx(a->r, pt, false, T(S_ROMM_HERE), x, mid, 1, c) + 6;
		ui_glyph_draw(a->r, UI_GLYPH_CHECK, x - pt / 2 - 2, mid, pt + 4, ink);
		break;
	case GS_GOING:
		snprintf(s, sizeof s, "%d%%", pct);
		x -= tx(a->r, pt, false, s, x, mid, 1, c) + 8;
		ring(a->r, x - pt / 2 - 2, mid, pt + 6, pct, ink, sel ? COL(on_accent) : COL(text));
		break;
	case GS_QUEUED:
	case GS_WAITING:
		x -= tx(a->r, pt, false, T(st == GS_QUEUED ? S_ROMM_QUEUED : S_ROMM_WAITING), x, mid, 1, c) + 8;
		ui_glyph_draw(a->r, UI_GLYPH_CLOCK, x - pt / 2, mid, pt + 2, c);
		break;
	case GS_FAILED:
		x -= tx(a->r, pt, false, T(S_ROMM_FAILED), x, mid, 1, sel ? c : COL(warning)) + 8;
		ui_glyph_draw(a->r, UI_GLYPH_WARN, x - pt / 2, mid, pt + 2, sel ? c : COL(warning));
		break;
	default:
		if (words) ui_glyph_draw(a->r, UI_GLYPH_TO_CARD, x - pt / 2 - 2, mid, pt + 4, c);
		else tx(a->r, pt, false, size, x, mid, 1, c);
		break;
	}
}

/* The selected game's column at the right: its cover, and over the cover's
 * foot its name, its facts (each with a mark, or UI_GLYPH_COUNT) and what A
 * does */
static void cover_column(app *a, const rommcat_rom *r, int bx, int bw, int cw, int fade_h, const char *const *facts,
                         const ui_glyph *marks, int nf, int fpt, const char *aword)
{
	int i;

	big_card(a, r, bx + (bw - cw) / 2, 184, cw, 448);
	fade_up(a->r, bx, 632 - fade_h, bw, fade_h, 244);
	tx_fit(a->r, 28, true, r->name, bx + 24, 588 - 44 - nf * 34, bw - 48, COL(text));
	for (i = 0; i < nf; i++) {
		int x = bx + 24, mid = 588 - 44 - (nf - 1 - i) * 34;

		if (marks[i] != UI_GLYPH_COUNT) {
			ui_glyph_draw(a->r, marks[i], x + 11, mid, 22,
			              marks[i] == UI_GLYPH_WARN ? COL(warning)
			              : marks[i] == UI_GLYPH_CHECK ? COL(accent_ink) : COL(text_soft));
			x += 32;
		}
		tx_fit(a->r, fpt, false, facts[i], x, mid, bw - 24 - (x - bx), COL(text_soft));
	}
	if (aword && aword[0]) {
		ui_button(a->r, "A", bx + 24 + 16, 588, 32, UI_BUTTON_PLAIN);
		tx_fit(a->r, 24, false, aword, bx + 24 + 44, 588, bw - 92, COL(text_soft));
	}
}

static int games_shown(const games_ctx *g)
{
	return g->system_page ? 8 : 6;
}

/* A system's games: the shelf's List view, from RomM */
static void system_games_draw(app *a, games_ctx *g)
{
	int W = ZYPEROS_SCREEN_W, bw = WIDE() ? (SIDE() ? 448 : 384) : 0;
	int lx0 = 40, lx1 = WIDE() ? W - 64 - bw - 40 : W - 40, y = 184, i, cat = -1;
	const romm_platform *p = rommcat_platform(g->only);
	const rommcat_rom *cur = hit_rom(g, g->sel, &cat);
	ds_page_frame pf = plain(a);
	char chipw[192], l1[160], l2[160], sz[24], aword[64] = "";
	ui_glyph g2;
	int cw;

	icon(a->r, p ? p->tag : NULL, 64, 104, 56, 255);
	if (g->query[0] && g->filter)
		snprintf(chipw, sizeof chipw, "\xe2\x80\x9c%s\xe2\x80\x9d \xc2\xb7 %s \xc2\xb7 %d", g->query,
		         T(g->filter == 1 ? S_ROMM_FILTER_HERE : S_ROMM_FILTER_NOT_HERE), g->nhit);
	else if (g->query[0])
		snprintf(chipw, sizeof chipw, "\xe2\x80\x9c%s\xe2\x80\x9d \xc2\xb7 %d", g->query, g->nhit);
	else snprintf(chipw, sizeof chipw, "%s \xc2\xb7 %d",
	              T(g->filter == 1 ? S_ROMM_FILTER_HERE : g->filter == 2 ? S_ROMM_FILTER_NOT_HERE : S_ROMM_ALL),
	              g->nhit);
	cw = chip(a->r, W - 64, 110, chipw, g->query[0] ? UI_GLYPH_SEARCH : UI_GLYPH_COUNT, true, NULL);
	tx_cut(a->r, 49, true, sys_name(a, p), 136, 132, -1, W - 64 - cw - 32 - 136, COL(text));
	for (i = g->top; i < g->nhit && i < g->top + games_shown(g); i++, y += 56) {
		int c = -1, pct;
		const rommcat_rom *r = hit_rom(g, i, &c);
		bool sel = i == g->sel;
		game_st st = game_state(r, c, &pct);
		SDL_Texture *t;

		if (sel) row_fill(a->r, lx0, lx1, y, 56);
		if ((t = small_card(g, r))) SDL_RenderCopy(a->r, t, NULL, &(SDL_Rect){ lx0 + 22, y + 5, 36, 46 });
		size_text(r->bytes, sz, sizeof sz);
		tx_fit(a->r, 37, false, r->name, lx0 + 80, y + 28, lx1 - lx0 - 80 - 170, sel ? COL(on_accent) : COL(text_soft));
		state_mark(a, st, pct, sz, lx1 - 20, y + 28, 24, sel, false);
	}
	if (g->top + games_shown(g) < g->nhit) ds_more(a->r, (lx0 + lx1) / 2.0f, (float)(y + 2), false, COL(text_dim));
	if (g->top > 0) ds_more(a->r, (lx0 + lx1) / 2.0f, 184 - DS_MORE_H - 4, true, COL(text_dim));
	if (!g->nhit) {
		char none[192];

		if (g->query[0]) snprintf(none, sizeof none, T(S_ROMM_NO_RESULTS), g->query);
		else snprintf(none, sizeof none, "%s", T(S_ROMM_EMPTY));
		tx_cut(a->r, 37, false, none, (lx0 + lx1) / 2, 300, 0, lx1 - lx0 - 48, COL(text_dim));
	}
	if (cur) {
		int pct;

		char ra[64];
		bool has_ra;

		game_facts(cur, cat, l1, sizeof l1, l2, sizeof l2, &g2);
		has_ra = ra_fact(cur, ra, sizeof ra);
		if (game_state(cur, cat, &pct) == GS_GET) {
			size_text(cur->bytes, sz, sizeof sz);
			snprintf(aword, sizeof aword, "%s \xc2\xb7 %s", T(S_RADL_KEY_DOWNLOAD), sz);
		}
		if (WIDE()) {
			const char *f[3] = { l1 };
			ui_glyph m[3] = { UI_GLYPH_COUNT };
			int nf = 1;

			if (has_ra) { f[nf] = ra; m[nf++] = UI_GLYPH_TROPHY; }
			if (l2[0])  { f[nf] = l2; m[nf++] = g2; }
			cover_column(a, cur, W - 64 - bw, bw, bw >= 448 ? 336 : 288, 280 + (nf > 2 ? (nf - 2) * 34 : 0), f, m, nf, 24, aword);
		} else {
			char both[400];
			int w = snprintf(both, sizeof both, "%s", l1);

			if (has_ra && w < (int)sizeof both) w += snprintf(both + w, sizeof both - (size_t)w, " \xc2\xb7 %s", ra);
			if (l2[0] && w < (int)sizeof both) snprintf(both + w, sizeof both - (size_t)w, " \xc2\xb7 %s", l2);
			line_at(a, 664, UI_GLYPH_COUNT, both, COL(text_dim), COL(text_dim));
		}
	}
	{
		const char *k[5] = { "A", "X", "Y", "L1", "B" };
		const char *w[5] = { T(S_RADL_KEY_DOWNLOAD), T(S_ROMM_KEY_FILTER), T(S_KEYHINT_SEARCH), T(S_ROMM_KEY_PAGE),
		                     T(S_DOWNLOADS_KEY_BACK) };

		/* A does nothing on a game that is here or coming */
		if (aword[0]) keys(a, &pf, k, w, 5);
		else keys(a, &pf, k + 1, w + 1, 4);
	}
}

/* What a search of every system found: two lines a row, so the system,
 * the region and the size show on every handheld */
static void results_draw(app *a, games_ctx *g)
{
	int W = ZYPEROS_SCREEN_W, bw = SIDE() ? 360 : 0;
	int lx0 = 40, lx1 = SIDE() ? W - 64 - bw - 32 : W - 40, y = 184, i, cat = -1, cw;
	const rommcat_rom *cur = hit_rom(g, g->sel, &cat);
	ds_page_frame pf = plain(a);
	char chipw[192], q[160], l1[200], l2[160], bios[160], sz[24], aword[64] = "";
	ui_glyph g2;

	ui_glyph_draw(a->r, UI_GLYPH_SEARCH, 64 + 26, 104 + 26, 52, COL(text_soft));
	snprintf(q, sizeof q, "\xe2\x80\x9c%s\xe2\x80\x9d", g->query);
	if (g->only) snprintf(chipw, sizeof chipw, "%s \xc2\xb7 %d", sys_name(a, rommcat_platform(g->only)), g->nhit);
	else snprintf(chipw, sizeof chipw, T(S_ROMM_FILTER_ALL), g->nhit);
	cw = chip(a->r, W - 64, 110, chipw, UI_GLYPH_COUNT, true, NULL);
	tx_cut(a->r, 49, true, q, 136, 132, -1, W - 64 - cw - 32 - 136, COL(text));
	for (i = g->top; i < g->nhit && i < g->top + games_shown(g); i++, y += 72) {
		int c = -1, pct, w;
		const rommcat_rom *r = hit_rom(g, i, &c);
		const romm_platform *p = rommcat_platform(r->platform);
		bool sel = i == g->sel;
		game_st st = game_state(r, c, &pct);
		SDL_Color tc = sel ? COL(on_accent) : COL(text_soft), mc = sel ? ui_fade(COL(on_accent), 0.8f) : COL(text_dim);
		char meta[200];

		if (sel) row_fill(a->r, lx0, lx1, y, 72);
		icon(a->r, p ? p->tag : NULL, lx0 + 16, y + 12, 48, 255);
		tx_fit(a->r, 32, false, r->name, lx0 + 80, y + 26, lx1 - lx0 - 80 - 150, tc);
		w = snprintf(meta, sizeof meta, "%s", sys_name(a, p));
		if (r->region && r->region[0] && w < (int)sizeof meta)
			w += snprintf(meta + w, sizeof meta - (size_t)w, " \xc2\xb7 %s", r->region);
		if (r->year > 0 && w < (int)sizeof meta) snprintf(meta + w, sizeof meta - (size_t)w, " \xc2\xb7 %d", r->year);
		tx_fit(a->r, 22, false, meta, lx0 + 80, y + 56, lx1 - lx0 - 80 - 150, mc);
		size_text(r->bytes, sz, sizeof sz);
		tx(a->r, 26, false, sz, lx1 - 20, y + 25, 1, tc);
		state_mark(a, st, pct, sz, lx1 - 20, y + 54, 20, sel, true);
	}
	if (g->top + games_shown(g) < g->nhit) ds_more(a->r, (lx0 + lx1) / 2.0f, (float)(y + 4), false, COL(text_dim));
	if (g->top > 0) ds_more(a->r, (lx0 + lx1) / 2.0f, 184 - DS_MORE_H - 4, true, COL(text_dim));
	if (!g->nhit) {
		char none[192];

		snprintf(none, sizeof none, T(S_ROMM_NO_RESULTS), g->query);
		tx_cut(a->r, 37, false, none, (lx0 + lx1) / 2, 300, 0, lx1 - lx0 - 48, COL(text_dim));
	}
	if (cur) {
		int pct;

		char ra[64];
		bool has_ra;

		game_facts(cur, cat, l1, sizeof l1, l2, sizeof l2, &g2);
		bios_line(a, cur, bios, sizeof bios);
		has_ra = ra_fact(cur, ra, sizeof ra);
		if (game_state(cur, cat, &pct) == GS_GET) {
			size_text(cur->bytes, sz, sizeof sz);
			snprintf(aword, sizeof aword, "%s \xc2\xb7 %s", T(S_RADL_KEY_DOWNLOAD), sz);
		}
		if (SIDE()) {
			const char *f[4] = { l1, bios };
			ui_glyph m[4] = { UI_GLYPH_COUNT, UI_GLYPH_CHIP };
			int nf = 2;

			if (has_ra) { f[nf] = ra; m[nf++] = UI_GLYPH_TROPHY; }
			if (l2[0])  { f[nf] = l2; m[nf++] = g2; }
			cover_column(a, cur, W - 64 - bw, bw, 288, 320 + (nf > 3 ? (nf - 3) * 34 : 0), f, m, nf, 22, aword);
		} else {
			char both[460];
			int w = snprintf(both, sizeof both, "%s", bios);

			if (has_ra && w < (int)sizeof both) w += snprintf(both + w, sizeof both - (size_t)w, " \xc2\xb7 %s", ra);
			if (l2[0] && w < (int)sizeof both) snprintf(both + w, sizeof both - (size_t)w, " \xc2\xb7 %s", l2);
			line_at(a, 664, UI_GLYPH_CHIP, both, COL(text_dim), COL(text_dim));
		}
	}
	{
		const char *k[4] = { "A", "X", "Y", "B" };
		const char *w[4] = { T(S_RADL_KEY_DOWNLOAD), T(S_ROMM_KEY_SYSTEM), T(S_ROMM_KEY_EDIT_SEARCH),
		                     T(S_DOWNLOADS_KEY_BACK) };

		if (aword[0]) keys(a, &pf, k, w, 4);
		else keys(a, &pf, k + 1, w + 1, 3);
	}
}

static void gp_draw(app *a, void *ctx, unsigned now)
{
	games_ctx *g = ctx;

	(void)now;
	games_fresh(g);
	/* A game of several files, its details asked for: each file its own
	 * download */
	if (g->want_files) {
		romm_job_state st = romm_job_poll();

		if (st == ROMM_JOB_DONE) {
			romm_file f[32];
			size_t len;
			const char *body = romm_job_body(&len);
			const rommcat_rom *r = hit_rom(g, g->want_at, NULL);
			const romm_platform *p = r ? rommcat_platform(r->platform) : NULL;
			char dir[512];
			int nf = romm_read_files(body, len, f, 32), j;

			if (r && p && rom_path(a, r, dir, sizeof dir, NULL, 0)) {
				const system_cfg *sc = shelf_of(a, p->tag);
				int cover_at = 0;

				for (j = 0; j < nf; j++) {
					const char *dot = strrchr(f[j].name, '.');

					if (dot && !strcasecmp(dot, ".m3u")) { cover_at = j; break; }
					if (dot && !strcasecmp(dot, ".cue") && !cover_at) cover_at = j;
				}
				for (j = 0; j < nf; j++)
					if (rommdl_add(g->want_files, f[j].id, p->tag,
					               j == cover_at && sc ? sc->folder : NULL,
					               dir, f[j].name, r->name, f[j].bytes,
					               j == cover_at ? r->cover_large : NULL,
					               j == cover_at ? r->cover : NULL))
						romm_queue_wake();
					else
						fprintf(stderr, "romm: %s not queued\n", f[j].name);
			}
			g->want_files = 0;
		} else if (st == ROMM_JOB_FAILED) {
			g->want_files = 0;
			uisound_play(DS_SOUND_DENY);
		}
	}
	if (g->system_page) system_games_draw(a, g);
	else results_draw(a, g);
}

/* ---- the search's keyboard: what it finds, as it is typed -------------------------- */

#define LIVE_SHOWN 7

typedef struct {
	app *a;
	long only;
	int *hit, nhit, systems;
	int sel, top;
	bool focused;
	long picked_id;
} live_ctx;

static void live_typed(void *ctx, const char *text, char *count, size_t n)
{
	live_ctx *l = ctx;
	int nr, i, j;
	const rommcat_rom *roms = rommcat_roms(&nr);
	long seen[ROMMCAT_PLATFORMS];

	l->nhit = l->systems = 0;
	l->sel = l->top = 0;
	count[0] = '\0';
	if (!text[0]) return;
	l->nhit = find_in(l->a, text, l->only, 0, l->hit);
	for (i = 0; i < l->nhit; i++) {
		long p = roms[l->hit[i]].platform;

		for (j = 0; j < l->systems && seen[j] != p; j++) {}
		if (j == l->systems && l->systems < ROMMCAT_PLATFORMS) seen[l->systems++] = p;
	}
	(void)nr;
	snprintf(count, n, T(S_ROMM_N_FOUND), l->nhit);
}

static bool live_can_focus(void *ctx)
{
	const live_ctx *l = ctx;

	return SIDE() && l->nhit > 0;
}

static void live_focus_set(void *ctx, bool focused)
{
	live_ctx *l = ctx;

	l->focused = focused;
	if (l->sel >= l->nhit) l->sel = l->nhit > 0 ? l->nhit - 1 : 0;
	if (l->sel < 0) l->sel = 0;
	if (l->sel < l->top) l->top = l->sel;
	if (l->sel >= l->top + LIVE_SHOWN) l->top = l->sel - LIVE_SHOWN + 1;
	if (l->top > l->nhit - LIVE_SHOWN) l->top = l->nhit - LIVE_SHOWN > 0 ? l->nhit - LIVE_SHOWN : 0;
}

static bool live_side_key(void *ctx, in_state *in, bool *accept)
{
	live_ctx *l = ctx;
	int nr;

	if (in->pressed[IN_LEFT]) {
		uisound_play(DS_SOUND_MOVE);
		return false;
	}
	if (in->pressed[IN_BACK]) {
		uisound_play(DS_SOUND_BACK);
		return false;
	}
	list_step(in, &l->sel, &l->top, l->nhit, LIVE_SHOWN);
	if (in->pressed[IN_ACCEPT] || in->pressed[IN_START]) {
		const rommcat_rom *roms = rommcat_roms(&nr);

		if (l->nhit > 0 && l->sel >= 0 && l->sel < l->nhit && l->hit[l->sel] < nr)
			l->picked_id = roms[l->hit[l->sel]].id;
		uisound_play(DS_SOUND_ACCEPT);
		*accept = true;
		return true;
	}
	return true;
}

/* The ground over the screen behind, and beside the panel the first of
 * what the text so far finds */
static void live_draw(void *ctx, SDL_Renderer *r, const SDL_Rect *panel)
{
	live_ctx *l = ctx;
	int nr, i, cx = panel->x + panel->w + 32, cw = ZYPEROS_SCREEN_W - 40 - cx;
	const rommcat_rom *roms = rommcat_roms(&nr);
	char line[192], sz[24];

	draw_background(l->a);
	if (!SIDE() || cw < 160) return;
	if (l->nhit) {
		snprintf(line, sizeof line, T(S_ROMM_GAMES_SYSTEMS), l->nhit, l->systems);
		tx_fit(r, 28, false, line, cx + 8, 124, cw - 8, COL(text_dim));
	}
	if (l->top > 0) ds_more(r, cx + cw / 2.0f, 152 - DS_MORE_H - 2, true, COL(text_dim));
	for (i = l->top; i < l->nhit && i < l->top + LIVE_SHOWN; i++) {
		const rommcat_rom *g = &roms[l->hit[i]];
		const romm_platform *p = rommcat_platform(g->platform);
		int y = 152 + (i - l->top) * 72;
		bool sel = l->focused && i == l->sel;
		SDL_Color tc = sel ? COL(on_accent) : COL(text_soft);
		SDL_Color mc = sel ? ui_fade(COL(on_accent), 0.78f) : COL(text_dim);

		if (sel) row_fill(r, cx - 8, cx + cw + 8, y, 68);
		icon(r, p ? p->tag : NULL, cx + 4, y + 10, 44, 255);
		tx_fit(r, 26, false, g->name, cx + 60, y + 23, cw - 64, tc);
		size_text(g->bytes, sz, sizeof sz);
		if (here_at(l->hit[i]))
			snprintf(line, sizeof line, "%s \xc2\xb7 %s \xc2\xb7 %s", sys_name(l->a, p), sz, T(S_ROMM_HERE));
		else
			snprintf(line, sizeof line, "%s \xc2\xb7 %s", sys_name(l->a, p), sz);
		tx_fit(r, 22, false, line, cx + 60, y + 50, cw - 64, mc);
	}
	if (l->top + LIVE_SHOWN < l->nhit)
		ds_more(r, cx + cw / 2.0f, (float)(152 + LIVE_SHOWN * 72 + 2), false, COL(text_dim));
	if (l->focused) {
		int hx = cx + 8, hy = 688, bw;

		bw = ui_button_width("A", 28);
		ui_button(r, "A", hx + bw / 2, hy, 28, UI_BUTTON_PLAIN);
		hx += bw + 10;
		hx += tx(r, 24, false, T(S_KEYHINT_CHOOSE), hx, hy, -1, COL(text_soft)) + 28;
		bw = ui_button_width("B", 28);
		ui_button(r, "B", hx + bw / 2, hy, 28, UI_BUTTON_PLAIN);
		hx += bw + 10;
		tx_fit(r, 24, false, T(S_DOWNLOADS_KEY_BACK), hx, hy, cx + cw - hx, COL(text_soft));
	}
}

static void live_set(live_ctx *l, app *a, long only)
{
	int nr;
	kb_live kl;

	memset(l, 0, sizeof *l);
	l->a = a;
	l->only = only;
	rommcat_roms(&nr);
	l->hit = nr > 0 ? malloc((size_t)nr * sizeof *l->hit) : NULL;
	kl = (kb_live){
		.typed = live_typed,
		.draw = live_draw,
		.x = SIDE() ? 40 : -1,
		.ctx = l,
		.can_focus = SIDE() ? live_can_focus : NULL,
		.side_key = SIDE() ? live_side_key : NULL,
		.focus_set = SIDE() ? live_focus_set : NULL,
	};
	kb_live_next(&kl);
}

/* The keyboard for a search, `q` in and out; false when it was left or
 * nothing was typed. `*picked_id` receives the selected ROM id if picked
 * from the side results panel, else 0. */
static bool search_keyboard(app *a, long only, char *q, size_t qn, long *picked_id)
{
	live_ctx l;
	bool ok;

	live_set(&l, a, only);
	ok = keyboard_prompt(a, T(S_ROMM_SEARCH_ROMM), q, (int)qn) == KB_ACCEPT && q[0];
	if (picked_id) *picked_id = ok ? l.picked_id : 0;
	free(l.hit);
	return ok;
}

static bool games_keys(app *a, void *ctx)
{
	games_ctx *g = ctx;
	int cat = -1;

	games_fresh(g);
	if (a->in.pressed[IN_BACK]) {
		uisound_play(DS_SOUND_BACK);
		/* B on a system's search: back to all its games */
		if (g->system_page && g->query[0]) {
			g->query[0] = '\0';
			games_find(g);
			g->sel = g->top = 0;
			return true;
		}
		return false;
	}
	list_keys(a, &g->sel, &g->top, g->nhit, games_shown(g));
	if (a->in.pressed[IN_Y]) {
		char q[128];
		long pick = 0;

		uisound_play(DS_SOUND_ACCEPT);
		snprintf(q, sizeof q, "%s", g->query);
		if (search_keyboard(a, g->system_page ? g->only : 0, q, sizeof q, &pick)) {
			snprintf(g->query, sizeof g->query, "%s", q);
			if (!g->system_page) g->only = 0;
			g->filter = 0;
			games_find(g);
			g->sel = g->top = 0;
			if (pick) games_select_id(g, pick);
		}
		return true;
	}
	if (a->in.pressed[IN_X]) {
		uisound_play(DS_SOUND_MOVE);
		if (g->system_page) {
			/* All its games, those on the card, those not */
			g->filter = (g->filter + 1) % 3;
		} else {
			/* The next system among what was found, then every system */
			int n, i, j;
			const rommcat_rom *roms = rommcat_roms(&n);
			long was = g->only, next = 0;
			bool past = was == 0;

			g->only = 0;
			games_find(g);
			for (i = 0; i < g->nhit && !next; i++) {
				long p = roms[g->hit[i]].platform;
				bool seen = false;

				for (j = 0; j < i && !seen; j++) seen = roms[g->hit[j]].platform == p;
				if (seen) continue;
				if (past) next = p;
				else if (p == was) past = true;
			}
			g->only = next;
		}
		games_find(g);
		g->sel = g->top = 0;
		return true;
	}
	if (a->in.pressed[IN_ACCEPT]) {
		const rommcat_rom *r = hit_rom(g, g->sel, &cat);
		const romm_platform *p = r ? rommcat_platform(r->platform) : NULL;
		char dir[512], path[800];
		struct stat st;
		int pct;
		game_st st_now;

		if (!r || !p || !p->tag || !rom_path(a, r, dir, sizeof dir, NULL, 0) || g->want_files) {
			uisound_play(DS_SOUND_DENY);
			return true;
		}
		st_now = game_state(r, cat, &pct);
		if (st_now == GS_HERE && !r->multi &&
		    rom_path(a, r, dir, sizeof dir, path, sizeof path) && stat(path, &st) != 0) {
			romm_card_invalidate();
			card_scan(a);
			st_now = game_state(r, cat, &pct);
		}
		if (st_now != GS_GET) {
			uisound_play(DS_SOUND_DENY);
			return true;
		}
		if (r->multi) {
			/* Its files first: a disc set is downloaded file by file */
			if (!romm_job_rom(r->id)) { uisound_play(DS_SOUND_DENY); return true; }
			g->want_files = r->id;
			g->want_at = g->sel;
		} else if (!rommdl_add(r->id, 0, p->tag, shelf_of(a, p->tag) ? shelf_of(a, p->tag)->folder : NULL,
		                       dir, r->file, r->name, r->bytes, r->cover_large, r->cover)) {
			uisound_play(DS_SOUND_DENY);
			return true;
		} else {
			romm_queue_wake();
		}
		uisound_play(DS_SOUND_ACCEPT);
	}
	return true;
}

static void games_free(games_ctx *g)
{
	if (g->want_files) romm_job_drop();
	small_free(g);
	covers_free();
	free(g->hit);
	free(g);
}

/* A system's games (only, from the library), or what `query` finds in
 * every system's */
static void games_page(app *a, long only, const char *query, long pick_id)
{
	games_ctx *g = calloc(1, sizeof *g);

	if (!g) return;
	g->a = a;
	g->only = only;
	g->system_page = only != 0;
	snprintf(g->query, sizeof g->query, "%s", query ? query : "");
	romm_card_invalidate();
	games_find(g);
	if (pick_id) games_select_id(g, pick_id);
	rp_run(a, gp_draw, games_keys, g);
	games_free(g);
}

/* Search: the keyboard, then what it found, in every system */
static void search(app *a)
{
	char q[128] = "";
	long pick = 0;

	if (search_keyboard(a, 0, q, sizeof q, &pick)) games_page(a, 0, q, pick);
}

/* ---- the library: its systems, from the catalog --------------------------------- */

typedef struct {
	app *a;
	/* The platforms in the rows' order, those with a shelf first: made
	 * again when the catalog changes */
	const romm_platform *order[ROMMCAT_PLATFORMS];
	int pi[ROMMCAT_PLATFORMS];  /* each one's place in the catalog's */
	bool here[ROMMCAT_PLATFORMS];
	int n, sel, top;
	unsigned gen;
	bool made, told;
	rommcat_state st;
	reach_answer want;
} lib_ctx;

#define LIB_SHOWN 7

static void lib_order(lib_ctx *l)
{
	int n, i, pass;
	const romm_platform *p = rommcat_platforms(&n);

	if (l->made && l->gen == rommcat_gen()) return;
	l->made = true;
	l->gen = rommcat_gen();
	l->n = 0;
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < n && l->n < ROMMCAT_PLATFORMS; i++) {
			bool here = p[i].tag && shelf_of(l->a, p[i].tag);

			if (here != (pass == 0)) continue;
			l->order[l->n] = &p[i];
			l->pi[l->n] = i;
			l->here[l->n] = here;
			l->n++;
		}
	if (l->sel >= l->n) l->sel = l->n ? l->n - 1 : 0;
}

/* The selected system's facts, up to four, each with its mark: on RomM, on
 * the card, its BIOS, its saves in step */
static int sys_facts(app *a, const lib_ctx *l, char f[4][160], ui_glyph *m)
{
	const romm_platform *p = l->order[l->sel];
	const system_cfg *sc = shelf_of(a, p->tag);
	char sz[24], name[CFG_STR];
	int nf = 0, synced;
	bool here;

	m[nf] = UI_GLYPH_CLOUD;
	snprintf(f[nf++], 160, TN(S_ROMM_N_ON_ROMM, p->roms), p->roms);
	if (!sc) return nf;
	size_text(g_card.plat_bytes[l->pi[l->sel]], sz, sizeof sz);
	m[nf] = UI_GLYPH_CHECK;
	snprintf(f[nf++], 160, T(S_ROMM_N_ON_CARD), g_card.plat_here[l->pi[l->sel]], sz);
	if (bios_of(sc, name, sizeof name, &here)) {
		m[nf] = here ? UI_GLYPH_CHIP : UI_GLYPH_WARN;
		snprintf(f[nf++], 160, T(here ? S_ROMM_BIOS_HERE : S_ROMM_BIOS_MISSING), name);
	}
	synced = rommsave_synced(sc->tag);
	m[nf] = UI_GLYPH_SAVE;
	snprintf(f[nf++], 160, TN(S_ROMM_SAVES_SYNCED, synced), synced);
	return nf;
}

static void lib_draw(app *a, void *ctx, unsigned now)
{
	lib_ctx *l = ctx;
	int W = ZYPEROS_SCREEN_W, x0 = 40, x1 = WIDE() ? W - 64 - (SIDE() ? 440 : 360) - 40 : W - 40, y = 184, i, nr, tw_;
	ds_page_frame pf = plain(a);
	char s[192], when[32];
	bool off = l->st == ROMMCAT_FAILED || !net_online();

	(void)now;
	card_scan(a);
	lib_order(l);
	rommcat_roms(&nr);
	tw_ = tx(a->r, 60, true, T(S_ROMM_LIBRARY_ROW), 64, 132, -1, COL(text));
	if (off && rommcat_when()) {
		SDL_Color warn = COL(warning);

		when_text(rommcat_when(), when, sizeof when);
		snprintf(s, sizeof s, T(S_ROMM_OFFLINE_SINCE), when);
		chip(a->r, W - 64, 110, s, UI_GLYPH_WIFI, false, &warn);
	} else {
		if (l->st == ROMMCAT_RUNNING) chip(a->r, W - 64, 110, T(S_ROMM_UPDATING), UI_GLYPH_SYNC, false, NULL);
		if (nr) {
			snprintf(s, sizeof s, T(S_ROMM_GAMES_SYSTEMS), nr, l->n);
			tx(a->r, 28, false, s, 64 + tw_ + 40, 132, -1, COL(text_dim));
		}
	}
	for (i = l->top; i < l->n && i < l->top + LIB_SHOWN; i++, y += 64) {
		const romm_platform *p = l->order[i];
		bool sel = i == l->sel;
		SDL_Color c = sel ? COL(on_accent) : l->here[i] ? COL(text_soft) : COL(text_dim);
		char v[96];
		int vw;

		if (sel) row_fill(a->r, x0, x1, y, 60);
		icon(a->r, p->tag, x0 + 18, y + 4, 52, l->here[i] ? 255 : 115);
		if (!l->here[i]) snprintf(v, sizeof v, "%s", T(S_ROMM_NO_SHELF));
		else if (g_card.plat_here[l->pi[i]]) snprintf(v, sizeof v, T(S_ROMM_N_HERE), p->roms, g_card.plat_here[l->pi[i]]);
		else snprintf(v, sizeof v, T(S_ROMM_NONE_HERE), p->roms);
		vw = tx(a->r, 28, false, v, x1 - 24, y + 30, 1, sel ? ui_fade(COL(on_accent), 0.75f) : COL(text_dim));
		tx_fit(a->r, 37, false, sys_name(a, p), x0 + 92, y + 30, x1 - x0 - 92 - vw - 48, c);
	}
	if (l->top + LIB_SHOWN < l->n) ds_more(a->r, (x0 + x1) / 2.0f, (float)(y + 4), false, COL(text_dim));
	if (l->top > 0) ds_more(a->r, (x0 + x1) / 2.0f, 184 - DS_MORE_H - 4, true, COL(text_dim));
	if (!l->n)
		tx(a->r, 37, false, T(l->st == ROMMCAT_RUNNING ? S_ROMM_LOADING : S_ROMM_EMPTY), (x0 + x1) / 2, 300, 0,
		   COL(text_dim));
	/* The selected system's facts: at the right, or on the line */
	if (l->n) {
		char f[4][160];
		ui_glyph m[4];
		int nf = sys_facts(a, l, f, m), k;

		if (WIDE()) {
			int bx = x1 + 48, bw = W - 64 - bx;
			SDL_Texture *t = icon_of(a->r, l->order[l->sel]->tag);

			if (t) SDL_RenderCopy(a->r, t, NULL, &(SDL_Rect){ bx + bw / 2 - 96, 196, 192, 192 });
			tx_cut(a->r, 49, true, sys_name(a, l->order[l->sel]), bx + bw / 2, 432, 0, bw, COL(text));
			for (k = 0; k < nf; k++) {
				SDL_Color mc = m[k] == UI_GLYPH_CHECK ? COL(accent_ink) : m[k] == UI_GLYPH_WARN ? COL(warning)
				                                                                               : COL(text_soft);

				ui_glyph_draw(a->r, m[k], bx + 24 + 15, 488 + k * 40 + 15, 30, mc);
				tx_fit(a->r, 28, false, f[k], bx + 24 + 44, 488 + k * 40 + 15, bw - 24 - 44, COL(text_soft));
			}
		} else if (!off && nf > 2) {
			char both[330];

			if (nf > 3) snprintf(both, sizeof both, "%s \xc2\xb7 %s", f[2], f[3]);
			else snprintf(both, sizeof both, "%s", f[2]);
			line_at(a, 664, m[2], both, COL(text_dim), COL(text_dim));
		}
	}
	if (off) {
		ds_rgb gr = theme()->ground;

		SDL_SetRenderDrawColor(a->r, gr.r, gr.g, gr.b, 255);
		SDL_RenderFillRect(a->r, &(SDL_Rect){ 0, 644, W, 40 });
		line_at(a, 664, UI_GLYPH_WARN, T(!net_online() ? S_ROMM_NO_WIFI_QUEUE : S_ROMM_NO_ROMM_QUEUE), COL(warning),
		        COL(warning));
	}
	{
		const char *k[5] = { "A", "Y", "SELECT", "X", "B" };
		const char *w[5] = { T(S_DOWNLOADS_KEY_OPEN), T(S_ROMM_SEARCH_ALL_KEY), T(S_ROMM_KEY_QUEUE), T(S_ROMM_WHY),
		                     T(S_DOWNLOADS_KEY_BACK) };

		if (l->st == ROMMCAT_FAILED) {
			keys(a, &pf, k, w, 5);
		} else {
			const char *k2[4] = { k[0], k[1], k[2], k[4] };
			const char *w2[4] = { w[0], w[1], w[2], w[4] };

			keys(a, &pf, k2, w2, 4);
		}
	}
}

static bool lib_keys(app *a, void *ctx)
{
	lib_ctx *l = ctx;

	l->st = rommcat_poll();
	lib_order(l);
	/* Nothing on the card to show and RomM out of reach: why, at once */
	if (l->st == ROMMCAT_FAILED && !l->n && !l->told) {
		l->told = true;
		l->want = reach_page(a, rommcat_err(), rommcat_http(), false);
		if (l->want == REACH_AGAIN) { rommcat_refresh(); l->told = false; return true; }
		return false;
	}
	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	list_keys(a, &l->sel, &l->top, l->n, LIB_SHOWN);
	if (a->in.pressed[IN_SELECT]) { uisound_play(DS_SOUND_ACCEPT); queue_page(a); return true; }
	if (a->in.pressed[IN_X] && l->st == ROMMCAT_FAILED) {
		uisound_play(DS_SOUND_ACCEPT);
		l->want = reach_page(a, rommcat_err(), rommcat_http(), true);
		if (l->want == REACH_AGAIN) rommcat_refresh();
		return l->want != REACH_PAIR;
	}
	if (a->in.pressed[IN_Y] && l->n) { uisound_play(DS_SOUND_ACCEPT); search(a); return true; }
	if (a->in.pressed[IN_ACCEPT] && l->n) {
		if (!l->here[l->sel]) { uisound_play(DS_SOUND_DENY); return true; }
		uisound_play(DS_SOUND_ACCEPT);
		games_page(a, l->order[l->sel]->id, "", 0);
	}
	return true;
}

/* The library: the list on the card at once, brought up to date behind it;
 * with none on the card and RomM out of reach, why */
static void library_page(app *a)
{
	lib_ctx *l = calloc(1, sizeof *l);

	if (!l) return;
	for (;;) {
		memset(l, 0, sizeof *l);
		l->a = a;
		romm_card_invalidate();
		if (!rommcat_when()) rommcat_load();
		rommcat_refresh();
		l->st = rommcat_poll();
		rp_run(a, lib_draw, lib_keys, l);
		icons_free();
		if (l->want == REACH_PAIR && romm_server()[0] && pair_page(a)) continue;
		break;
	}
	free(l);
}

/* ---- Save Sync ------------------------------------------------------------------------ */

/* Sync Now, then Save Sync's choices (src/rommopt.h), SYNC_SHOWN of them at
 * a time below the rule, each changed with left and right */
#define SYNC_SHOWN 4

typedef struct {
	int sel;   /* 0 Sync Now, 1 + a rommopt */
	int top;   /* the first choice in the window */
} sync_ctx;

static const str_id g_opt_label[ROMMOPT_COUNT] = {
	S_ROMM_BEFORE_GAME, S_ROMM_AFTER_GAME, S_ROMM_BOTH_CHANGED, S_ROMM_BACKUPS,
	S_ROMM_RESUME_POINTS, S_ROMM_ON_PHONE,
};

/* An option's value as the row shows it */
static void opt_value(rommopt o, char *out, size_t n)
{
	static const int keep[4] = { 1, 3, 5, 10 };
	static const str_id before[2] = { S_ROMM_GET_NEWEST, S_ROMM_DONT_ASK };
	static const str_id after[2] = { S_ROMM_SEND_IT, S_ROMM_DONT_SEND };
	static const str_id both[3] = { S_ROMM_ASK_ME, S_ROMM_KEEP_HERE, S_ROMM_KEEP_SERVER };
	static const str_id onoff[2] = { S_ROMM_ON, S_SCRAPER_OFF };
	static const str_id phone[3] = { S_ROMM_SAVES_ONLY, S_ROMM_SAVES_AND_POINTS, S_ROMM_SYNC_NOTHING };
	int v = rommopt_get(o);

	switch (o) {
	case ROMMOPT_BEFORE:  snprintf(out, n, "%s", T(before[v])); break;
	case ROMMOPT_AFTER:   snprintf(out, n, "%s", T(after[v])); break;
	case ROMMOPT_BOTH:    snprintf(out, n, "%s", T(both[v])); break;
	case ROMMOPT_BACKUPS: snprintf(out, n, TN(S_ROMM_KEEP_N, keep[v]), keep[v]); break;
	case ROMMOPT_STATES:  snprintf(out, n, "%s", T(onoff[v])); break;
	case ROMMOPT_PHONE:   snprintf(out, n, "%s", T(phone[v])); break;
	default:              out[0] = '\0'; break;
	}
}

static time_t g_offline_at;

static void sync_draw(app *a, void *ctx, unsigned now)
{
	sync_ctx *c = ctx;
	int W = ZYPEROS_SCREEN_W, colw = SIDE() ? 460 : 0, x0 = 32, x1 = SIDE() ? W - 64 - colw - 32 : W - 32, y = 264, i;
	int waiting = rommsave_waiting(), vw;
	time_t last = rommsave_last_sync();
	char sub[128], when[32], v[64];
	ds_page_frame pf;
	const char *k[3] = { "A", "< >", "B" };
	const char *w[3] = { T(S_ROMM_SYNC_NOW), T(S_KEYHINT_CHANGE), T(S_DOWNLOADS_KEY_BACK) };

	(void)now;
	if (last) when_text(last, when, sizeof when);
	if (rommsave_pushing() || rommstate_busy() || rommcat_poll() == ROMMCAT_RUNNING) {
		pf = head(a, T(S_ROMM_SYNC_TITLE), T(S_ROMM_SYNCING), UI_GLYPH_SYNC, -1, COL(text_soft), COL(accent_ink));
	} else if (waiting) {
		snprintf(sub, sizeof sub, TN(S_ROMM_SYNC_WAITING, waiting), waiting);
		pf = head(a, T(S_ROMM_SYNC_TITLE), sub, UI_GLYPH_CLOCK, -1, COL(text_soft), COL(text_soft));
	} else if (last) {
		snprintf(sub, sizeof sub, T(S_ROMM_ALL_MATCH), when);
		pf = head(a, T(S_ROMM_SYNC_TITLE), sub, UI_GLYPH_CHECK, -1, COL(text_soft), COL(accent_ink));
	} else {
		pf = head(a, T(S_ROMM_SYNC_TITLE), T(S_ROMM_SYNC_NONE_YET), UI_GLYPH_SYNC, -1, COL(text_soft), COL(text_soft));
	}
	/* Sync Now, and how many wait */
	snprintf(v, sizeof v, TN(S_ROMM_SYNC_WAITING, waiting), waiting);
	if (c->sel == 0) {
		row_fill(a->r, x0, x1, y, 56);
		vw = tx(a->r, 30, false, v, x1 - 24, y + 28, 1, ui_fade(COL(on_accent), 0.75f));
		tx_fit(a->r, 44, false, T(S_ROMM_SYNC_NOW), x0 + 24, y + 28, x1 - x0 - 72 - vw, COL(on_accent));
	} else {
		vw = tx(a->r, 30, false, v, x1 - 24, y + 28, 1, COL(text_dim));
		tx_fit(a->r, 44, false, T(S_ROMM_SYNC_NOW), x0 + 24, y + 28, x1 - x0 - 72 - vw, COL(text_soft));
	}
	y += 56;
	hline(a->r, x0 + 24, y + 11, x1 - x0 - 48, COL(edge));
	y += 24;
	/* The choices in their window */
	for (i = c->top; i < ROMMOPT_COUNT && i < c->top + SYNC_SHOWN; i++, y += 56) {
		bool on = c->sel == 1 + i;

		opt_value((rommopt)i, v, sizeof v);
		if (on) row_fill(a->r, x0, x1, y, 56);
		vw = tx(a->r, 30, false, v, x1 - 24, y + 28, 1, on ? ui_fade(COL(on_accent), 0.75f) : COL(text_dim));
		tx_fit(a->r, 44, false, T(g_opt_label[i]), x0 + 24, y + 28, x1 - x0 - 72 - vw,
		       on ? COL(on_accent) : COL(text_soft));
	}
	if (c->top + SYNC_SHOWN < ROMMOPT_COUNT) ds_more(a->r, (x0 + x1) / 2.0f, (float)(y + 4), false, COL(text_dim));
	if (c->top > 0) ds_more(a->r, (x0 + x1) / 2.0f, 264 + 56 + 24 - DS_MORE_H - 4, true, COL(text_dim));
	if (SIDE()) {
		int px = W - 64 - colw, n, nr;
		rommsave_event ev[4];
		const rommcat_rom *roms = rommcat_roms(&nr);

		ui_panel(a->r, &(SDL_Rect){ px, 256, colw, 352 }, DS_RADIUS_PANEL);
		tx(a->r, 28, false, T(S_ROMM_LATEST), px + 32, 296, -1, COL(text_dim));
		n = rommsave_latest(ev, 4);
		/* The last four, newest first, and the states' last */
		for (i = 0; i <= n; i++) {
			int mid = 328 + i * 52 + 20, ww, j;
			char name[ROMM_NAME_MAX], *dot;
			ui_glyph g = UI_GLYPH_CLOCK;
			SDL_Color gc = COL(text_dim);

			if (i < n) {
				snprintf(name, sizeof name, "%s", ev[i].file);
				if ((dot = strrchr(name, '.'))) *dot = '\0';
				for (j = 0; j < nr; j++)
					if (!strcmp(roms[j].file, ev[i].file)) { snprintf(name, sizeof name, "%s", roms[j].name); break; }
				when_text(ev[i].when, when, sizeof when);
				g = ev[i].warn ? UI_GLYPH_WARN : UI_GLYPH_CHECK;
				gc = ev[i].warn ? COL(warning) : COL(accent_ink);
			} else {
				int sw = rommstate_waiting();
				time_t sl = rommstate_last_sync();

				snprintf(name, sizeof name, "%s", T(S_ROMM_STATES));
				if (rommstate_busy()) {
					snprintf(when, sizeof when, "%s", T(S_ROMM_SYNCING));
					g = UI_GLYPH_SYNC;
					gc = COL(accent_ink);
				} else if (rommopt_get(ROMMOPT_STATES) != 0) {
					snprintf(when, sizeof when, "%s", T(S_SCRAPER_OFF));
				} else if (sw) {
					snprintf(when, sizeof when, TN(S_ROMM_STATES_WAITING, sw), sw);
				} else if (sl) {
					when_text(sl, when, sizeof when);
					g = UI_GLYPH_CHECK;
					gc = COL(accent_ink);
				} else {
					snprintf(when, sizeof when, "%s", T(S_ROMM_LATER));
				}
			}
			ui_glyph_draw(a->r, g, px + 32 + 13, mid, 26, gc);
			ww = tx(a->r, 24, false, when, px + colw - 32, mid, 1, COL(text_dim));
			tx_fit(a->r, 28, false, name, px + 32 + 38, mid, colw - 64 - 38 - ww - 12, COL(text_soft));
		}
	}
	if (rommopt_get(ROMMOPT_STATES) == 0)
		line_at(a, pf.line_y, UI_GLYPH_COUNT, T(S_ROMM_STATES_LATER), COL(text_dim), COL(text_dim));
	keys(a, &pf, k, w, 3);
}

static bool sync_keys(app *a, void *ctx)
{
	sync_ctx *c = ctx;
	int top = c->top + 1;   /* list_keys' window over the whole list */

	rommcat_poll();
	rommsave_push_poll();
	rommstate_poll();
	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); return false; }
	/* The cursor over Sync Now and the choices; the window over the
	 * choices alone, Sync Now always in view above them */
	list_keys(a, &c->sel, &top, 1 + ROMMOPT_COUNT, SYNC_SHOWN + 1);
	if (c->sel == 0) c->top = 0;
	else if (c->sel - 1 < c->top) c->top = c->sel - 1;
	else if (c->sel - 1 >= c->top + SYNC_SHOWN) c->top = c->sel - SYNC_SHOWN;
	if (c->sel > 0) {
		int d = in_repeat(&a->in, IN_RIGHT) ? 1 : in_repeat(&a->in, IN_LEFT) ? -1 : 0;

		if (d) {
			rommopt_step((rommopt)(c->sel - 1), d);
			uisound_play(DS_SOUND_MOVE);
		}
		return true;
	}
	if (!a->in.pressed[IN_ACCEPT]) return true;
	if (!net_online()) { reach_page(a, ROMM_E_WIFI, 0, false); return true; }
	g_offline_at = 0;
	romm_queue_wake();
	rommsave_clear_fresh();
	rommstate_clear_fresh();
	if (rommcat_poll() != ROMMCAT_RUNNING) rommcat_refresh();
	/* Saves first; a state only when no save is going (one at a time) */
	if (!rommsave_push_waiting() && !rommsave_pushing() && !rommsave_waiting())
		rommstate_step();
	uisound_play(DS_SOUND_ACCEPT);
	return true;
}

void romm_sync_page(app *a)
{
	sync_ctx c = { 0, 0 };

	romm_load();
	if (!romm_paired()) return;
	if (!rommcat_when()) rommcat_load();
	rp_run(a, sync_draw, sync_keys, &c);
}

void romm_library(app *a)
{
	romm_load();
	/* Not paired: the two steps, and from Paired on to the library */
	if (!romm_paired()) server_page(a);
	else library_page(a);
}

/* ---- the Downloads hub's rows and panel ------------------------------------------- */

void romm_row_values(char *lib, size_t ln, char *sync, size_t sn)
{
	/* Read once a second: the hub draws every frame, and the saves that
	 * wait are a look in the database */
	static char l_was[64], s_was[64];
	static unsigned at;
	unsigned now = SDL_GetTicks();
	int n, w;

	if (at && now - at < 1000) {
		snprintf(lib, ln, "%s", l_was);
		snprintf(sync, sn, "%s", s_was);
		return;
	}
	at = now ? now : 1;
	if (!romm_paired()) {
		snprintf(lib, ln, "%s", T(S_ROMM_PAIR_FIRST));
		snprintf(sync, sn, "%s", T(S_SCRAPER_OFF));
	} else {
		if (!rommcat_when()) rommcat_load();
		rommcat_roms(&n);
		if (n) snprintf(lib, ln, TN(S_ROMM_GAMES_N, n), n);
		else lib[0] = '\0';
		w = rommsave_waiting();
		if (w) snprintf(sync, sn, TN(S_ROMM_SYNC_WAITING, w), w);
		else if (rommsave_last_sync()) when_text(rommsave_last_sync(), sync, sn);
		else sync[0] = '\0';
	}
	snprintf(l_was, sizeof l_was, "%s", lib);
	snprintf(s_was, sizeof s_was, "%s", sync);
}

bool romm_sync_ok(void)
{
	return romm_paired() && !rommsave_waiting() && !rommstate_waiting() && rommsave_last_sync() != 0;
}

bool romm_hub_side(void)
{
	return SIDE() && romm_paired();
}

/* The server's panel beside the hub's rows: which server, whose and which
 * RomM, and four facts. Read twice a second at most. */
void romm_hub_panel(app *a, int px, int top, int colw, int h)
{
	static unsigned at;
	static int nr, np, going, waiting;
	unsigned now = SDL_GetTicks();
	char host[ROMM_URL_MAX], s[128], num[4][24], l0[96], l2[96];
	const char *lab[4];
	TTF_Font *fn = face(37, true);
	int i;

	if (!at || now - at >= 500) {
		int n;
		const rommdl_item *it = rommdl_items(&n);

		at = now ? now : 1;
		if (!rommcat_when()) rommcat_load();
		card_scan(a);
		rommcat_roms(&nr);
		rommcat_platforms(&np);
		waiting = rommsave_waiting();
		going = 0;
		for (i = 0; i < n; i++) going += it[i].state == ROMMDL_QUEUED || it[i].state == ROMMDL_GOING;
	}
	ui_panel(a->r, &(SDL_Rect){ px, top, colw, h }, DS_RADIUS_PANEL);
	ui_glyph_draw(a->r, UI_GLYPH_SERVER, px + 32 + 28, top + 32 + 28, 56, COL(text_soft));
	host_of(romm_server(), host, sizeof host);
	tx_fit(a->r, 37, false, host, px + 104, top + 48, colw - 104 - 24, COL(text));
	if (rommcat_user()[0] && rommcat_version()[0])
		snprintf(s, sizeof s, "%s \xc2\xb7 RomM %s", rommcat_user(), rommcat_version());
	else if (rommcat_version()[0])
		snprintf(s, sizeof s, "RomM %s", rommcat_version());
	else
		snprintf(s, sizeof s, "RomM");
	tx_fit(a->r, 28, false, s, px + 104, top + 88, colw - 104 - 24, COL(text_dim));
	snprintf(num[0], sizeof num[0], "%d", nr);
	snprintf(num[1], sizeof num[1], "%d", g_card.all_here);
	snprintf(num[2], sizeof num[2], "%d", going);
	snprintf(num[3], sizeof num[3], "%d", waiting);
	snprintf(l0, sizeof l0, TN(S_ROMM_GAMES_SYSTEMS_LABEL, np), np);
	snprintf(l2, sizeof l2, T(S_ROMM_DOWNLOADING_PCT), dlq_lane_pct(DLQ_ROMM));
	lab[0] = l0;
	lab[1] = T(S_ROMM_ON_THIS_CARD);
	lab[2] = going ? l2 : T(S_ROMM_DOWNLOADING_WORD);
	lab[3] = T(S_ROMM_SAVES_WAITING);
	for (i = 0; i < 4; i++) {
		int mid = top + 160 + i * 48;

		ui_text_tabular(a->r, fn, num[i], px + 32, ui_cap_y(fn, mid), -1, COL(text));
		tx_fit(a->r, 26, false, lab[i], px + 32 + 140, mid, colw - 32 - 140 - 24, COL(text_soft));
	}
}

static bool     g_queue_dirty = true;
static unsigned g_tick_last;

void romm_queue_wake(void)
{
	g_queue_dirty = true;
	g_tick_last = 0;
}

/* Every frame, from the shelf's loop: settle active background jobs, and
 * drain queued work only when something is dirty (at most once a minute). */
void romm_tick(void)
{
	static unsigned saves_at, states_at, ra_at;
	unsigned now = SDL_GetTicks();
	rommsave_result sr;
	rommstate_result str;

	rommcat_poll();
	sr = rommsave_push_poll();
	rommra_poll();
	str = rommstate_poll();
	if (sr == ROMMSAVE_SENT || sr == ROMMSAVE_SAME ||
	    str == ROMMSTATE_SENT || str == ROMMSTATE_SAME)
		g_offline_at = 0;
	if (str == ROMMSTATE_OFFLINE) states_at = now ? now : 1;
	if (!romm_paired()) return;
	/* When a save push just settled, start the waiting state right away
	 * instead of waiting for the 60s tick */
	if (sr != ROMMSAVE_NONE && net_online() &&
	    !rommsave_pushing() && !rommsave_waiting() && !rommstate_busy() &&
	    !dlq_running(DLQ_ROMM) && (!states_at || now - states_at >= 60000) && rommstate_waiting())
		rommstate_step();
	if (!g_queue_dirty) return;
	if (g_tick_last && now - g_tick_last < 60000u) return;
	g_tick_last = now ? now : 1;
	if (!net_online()) return;
	/* Downloads that waited for the Wi-Fi: it is back */
	if (rommdl_waiting(true)) rommdl_retry(false);
	/* Saves that waited for RomM: once a minute at most, so a RomM that
	 * is down is not asked over and over */
	if (!rommsave_pushing() && (!saves_at || now - saves_at >= 60000) && rommsave_waiting()) {
		saves_at = now ? now : 1;
		rommsave_push_waiting();
	}
	/* Resume points (src/rommstate.h): one at a time, and only when nothing
	 * else is: no save going or waiting, no game downloading. One that
	 * found RomM out of reach is tried again a minute later at the soonest. */
	if (!rommsave_pushing() && !rommsave_waiting() && !rommstate_busy() &&
	    !dlq_running(DLQ_ROMM) && (!states_at || now - states_at >= 60000) && rommstate_waiting())
		rommstate_step();
	/* RomM told to bring RetroAchievements again (src/rommra.h): last, and
	 * only with nothing else of RomM's going; once a minute at most */
	else if (!rommsave_pushing() && !rommstate_busy() && !rommra_busy() && !dlq_running(DLQ_ROMM) &&
	         (!ra_at || now - ra_at >= 60000) && rommra_is_due() && rommra_step())
		ra_at = now ? now : 1;
	if (!rommdl_waiting(true) && !rommsave_pushing() && !rommsave_waiting() &&
	    !rommstate_busy() && !rommstate_waiting() && !rommra_busy() && !rommra_is_due() &&
	    !dlq_running(DLQ_ROMM))
		g_queue_dirty = false;
}

/* ---- the account: Settings > RomM ------------------------------------------------ */

typedef struct {
	char server[ROMM_URL_MAX];
	const char *said;
} home_ctx;

enum { R_SERVER, R_ACCOUNT, R_HANDHELD, R_GO_TO, R_UNPAIR };

static int home_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	home_ctx *h = ctx;
	int k = 0;

	(void)max;
	*heading = T(S_ROMM_TITLE);
	if (romm_server()[0]) host_of(romm_server(), h->server, sizeof h->server);
	else snprintf(h->server, sizeof h->server, "%s", T(S_ROMM_SET_UP));
	rows[k++] = (menu_row){ T(S_ROMM_SERVER), h->server, true };
	if (!romm_paired()) {
		rows[k++] = (menu_row){ T(S_ROMM_PAIRING), T(S_ROMM_PAIR), romm_server()[0] != '\0' };
		rows[k++] = MENU_NOTE(h->said ? h->said : T(S_ROMM_PAIR_NOTE));
		return k;
	}
	if (!rommcat_when()) rommcat_load();
	rows[k++] = (menu_row){ T(S_ROMM_ACCOUNT), rommcat_user()[0] ? rommcat_user() : "\xe2\x80\x94", false };
	rows[k++] = (menu_row){ T(S_ROMM_PAIRING), ROMM_CLIENT, false };
	rows[k++] = (menu_row){ T(S_ROMM_GO_TO), T(S_ROMM_GO_TO_WHERE), false };
	rows[k++] = (menu_row){ T(S_ROMM_UNPAIR), NULL, true };
	rows[k++] = MENU_NOTE(h->said ? h->said : T(S_ROMM_UNPAIR_NOTE));
	return k;
}

static menu_result home_key(app *a, void *ctx, in_button key, int sel)
{
	home_ctx *h = ctx;

	if (key != IN_ACCEPT) return MENU_STAY;
	if (sel == R_SERVER) {
		char typed[ROMM_URL_MAX];

		snprintf(typed, sizeof typed, "%s", romm_server());
		kb_placeholder_next("https://romm.home.lan");
		if (keyboard_prompt(a, T(S_ROMM_SERVER_PROMPT), typed, (int)sizeof typed) != KB_ACCEPT) return MENU_STAY;
		if (!romm_server_keep(typed)) {
			h->said = T(S_ROMM_SERVER_BAD);
			uisound_play(DS_SOUND_DENY);
			return MENU_FAILED;
		}
		h->said = NULL;
		/* A new server: straight on to pairing with it */
		if (!romm_paired()) pair_page(a);
		return MENU_CHANGED;
	}
	if (!romm_paired()) {
		if (romm_server()[0]) pair_page(a);
		return MENU_CHANGED;
	}
	if (sel != R_UNPAIR) return MENU_STAY;
	if (!confirm_ask(a, CQ_ROMM_FORGET, T(S_ROMM_FORGET_Q))) return MENU_STAY;
	romm_forget();
	menu_cursor_to(1);
	return MENU_CHANGED;
}

void romm_screen(app *a)
{
	static home_ctx h;

	memset(&h, 0, sizeof h);
	romm_load();
	if (!romm_server()[0]) {
		/* Nothing set up: the first step, as the library's row has it */
		server_page(a);
		return;
	}
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS,
	                           .fixed_w = ZYPEROS_SCREEN_W - 48 < 800 ? ZYPEROS_SCREEN_W - 48 : 800 },
	         home_build, home_key, &h);
}

/* ---- around a game ---------------------------------------------------------------- */

/* The game's card and its name over a line: what is on the screen while its
 * save comes */
static void loading_frame(app *a, const system_cfg *s, const char *file, const char *said, bool warn)
{
	int W = ZYPEROS_SCREEN_W, cx = W / 2, nr, i, gw, gh;
	const rommcat_rom *roms, *r = NULL;
	char name[ROMM_NAME_MAX], *dot, path[600];
	SDL_Texture *t = NULL;
	SDL_Rect q = { cx - 150, 140, 300, 400 };
	int tw = 0, th = 0;
	struct stat st;

	if (!rommcat_when()) rommcat_load();
	roms = rommcat_roms(&nr);
	snprintf(name, sizeof name, "%s", file);
	if ((dot = strrchr(name, '.'))) *dot = '\0';
	for (i = 0; i < nr; i++)
		if (!strcmp(roms[i].file, file)) { r = &roms[i]; snprintf(name, sizeof name, "%s", r->name); break; }
	draw_background(a);
	if (r) cover_path(r->id, path, sizeof path);
	if (r && stat(path, &st) == 0 && st.st_size > 0) t = IMG_LoadTexture(a->r, path);
	if (!t) t = ui_make_card(a->r, name, s->accent, &gw, &gh);
	if (t && SDL_QueryTexture(t, NULL, NULL, &tw, &th) == 0 && tw > 0 && th > 0) {
		float k = fminf(400.0f / (float)tw, 400.0f / (float)th);
		int dw = (int)(tw * k + 0.5f), dh = (int)(th * k + 0.5f);

		SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
		q = (SDL_Rect){ cx - dw / 2, 140 + (400 - dh) / 2, dw, dh };
	}
	ui_lift(a->r, &q, CFG_NO_COLOR, UI_LIFT_FOCUS);
	if (t) SDL_RenderCopy(a->r, t, NULL, &q);
	tx_cut(a->r, 49, true, name, cx, 592, 0, W - 128, COL(text));
	line_at(a, 690, warn ? UI_GLYPH_WARN : UI_GLYPH_CLOUD, said, warn ? COL(warning) : COL(accent_ink),
	        warn ? COL(warning) : COL(text_soft));
	plat_draw_osd(a->r);
	plat_present();
	if (t) SDL_DestroyTexture(t);
}

/* Both changed: which to keep, two tiles on a panel */
typedef struct {
	const char *name;
	char here_when[64];
	int sel, ans;              /* 0 this one, 1 RomM's; -1 none yet, 2 later */
} conflict_ctx;

static void conflict_draw(app *a, void *ctx, unsigned now)
{
	conflict_ctx *c = ctx;
	int W = ZYPEROS_SCREEN_W, most = WIDE() ? 1040 : 928, pw = W - 96 < most ? W - 96 : most;
	int px = (W - pw) / 2, py = 96, ph = 576, gap = 24, tile_w = (pw - 52 - gap) / 2, ty = py + 184, th = 296, i;
	char body[256];
	ds_page_frame pf;
	const char *k[3] = { "A", "< >", "B" };
	const char *w[3] = { T(S_KEYHINT_CHOOSE), T(S_KEYHINT_MOVE), T(S_ROMM_DECIDE_LATER) };

	(void)now;
	pf = plain(a);
	ui_scrim(a->r, 0);
	ui_panel(a->r, &(SDL_Rect){ px, py, pw, ph }, DS_RADIUS_PANEL);
	tx(a->r, 55, false, T(S_ROMM_TWO_SAVES), px + pw / 2, py + 72, 0, COL(text));
	snprintf(body, sizeof body, T(S_ROMM_CHANGED_BOTH), c->name);
	tx_cut(a->r, 30, false, body, px + pw / 2, py + 136, 0, pw - 80, COL(text_soft));
	for (i = 0; i < 2; i++) {
		int x = px + 26 + i * (tile_w + gap);
		bool sel = i == c->sel;
		SDL_Color tc = sel ? COL(on_accent) : COL(text), lc = sel ? COL(on_accent) : COL(text_soft),
		          dc = sel ? ui_fade(COL(on_accent), 0.75f) : COL(text_dim);

		fill(a->r, x, ty, tile_w, th, DS_RADIUS_PANEL, sel ? COL(accent) : COL(raised));
		ui_glyph_draw(a->r, i == 0 ? UI_GLYPH_HANDHELD : UI_GLYPH_CLOUD, x + 28 + 28, ty + 28 + 28, 56, tc);
		tx_fit(a->r, WIDE() ? 44 : 40, false, T(i == 0 ? S_ROMM_KEEP_HERE : S_ROMM_KEEP_SERVER), x + 28 + 72,
		       ty + 28 + 28, tile_w - 28 - 72 - 20, tc);
		tx_fit(a->r, WIDE() ? 30 : 26, false, i == 0 ? c->here_when : T(S_ROMM_ON_ROMM_SAVE), x + 28,
		       ty + 28 + 56 + 24 + 16, tile_w - 56, lc);
		tx_fit(a->r, WIDE() ? 26 : 24, false, T(i == 0 ? S_ROMM_SENT_AFTER : S_ROMM_REPLACES_HERE), x + 28,
		       ty + 28 + 56 + 24 + 32 + 8 + 14, tile_w - 56, dc);
	}
	tx_cut(a->r, 24, false, T(S_ROMM_OTHER_KEPT), px + pw / 2, py + ph - 44, 0, pw - 80, COL(text_dim));
	keys(a, &pf, k, w, 3);
}

static bool conflict_keys(app *a, void *ctx)
{
	conflict_ctx *c = ctx;

	if (a->in.pressed[IN_BACK]) { uisound_play(DS_SOUND_BACK); c->ans = 2; return false; }
	if (in_repeat(&a->in, IN_LEFT) || in_repeat(&a->in, IN_RIGHT)) {
		c->sel ^= 1;
		uisound_play(DS_SOUND_MOVE);
	}
	if (a->in.pressed[IN_ACCEPT]) { uisound_play(DS_SOUND_ACCEPT); c->ans = c->sel; return false; }
	return true;
}

static void conflict_open(conflict_ctx *c, const char *file, const char *saves_dir, char *base, size_t bn)
{
	char path[800], t[32], *dot;
	struct stat st;
	int nr, i;
	const rommcat_rom *roms;

	memset(c, 0, sizeof *c);
	c->ans = -1;
	snprintf(base, bn, "%s", file);
	if ((dot = strrchr(base, '.'))) *dot = '\0';
	c->name = base;
	if (!rommcat_when()) rommcat_load();
	roms = rommcat_roms(&nr);
	for (i = 0; i < nr; i++) if (!strcmp(roms[i].file, file)) { c->name = roms[i].name; break; }
	snprintf(path, sizeof path, "%s/%s.srm", saves_dir, base);
	if (stat(path, &st) == 0) {
		when_text(st.st_mtime, t, sizeof t);
		snprintf(c->here_when, sizeof c->here_when, T(S_ROMM_THIS_HANDHELD_AT), t);
	} else {
		snprintf(c->here_when, sizeof c->here_when, "%s", T(S_ROMM_THIS_HANDHELD));
	}
}

/* The save's part of romm_before_game: false when RomM was out of reach */
static bool save_before_game(app *a, const system_cfg *s, const char *file, const char *saves_dir,
                             bool *fetched)
{
	rommsave_result r;
	conflict_ctx c;
	char base[ROMM_FILE_MAX];

	*fetched = false;
	loading_frame(a, s, file, T(S_ROMM_GETTING_SAVE), false);
	/* A save still going up behind the shelf is let finish first: it may
	 * be this game's */
	rommsave_push_wait();
	r = rommsave_pull(s->tag, s->core, file, saves_dir);
	if (r == ROMMSAVE_FETCHED) {
		*fetched = true;
		return true;
	}
	if (r == ROMMSAVE_OFFLINE) {
		/* The card's save it is; it goes up when RomM is back */
		loading_frame(a, s, file, T(S_ROMM_SAVE_LATER), true);
		return false;
	}
	if (r != ROMMSAVE_CONFLICT) return true;
	/* Both changed, and Save Sync's Both Changed says which wins: done as
	 * the question's answer would do it, without the question */
	if (rommopt_get(ROMMOPT_BOTH) != ROMMOPT_BOTH_ASK) {
		loading_frame(a, s, file, T(S_ROMM_GETTING_SAVE), false);
		r = rommsave_resolve(s->tag, s->core, file, saves_dir,
		                     rommopt_get(ROMMOPT_BOTH) == ROMMOPT_BOTH_ROMM);
		if (r == ROMMSAVE_FETCHED) *fetched = true;
		return true;
	}
	conflict_open(&c, file, saves_dir, base, sizeof base);
	rp_run(a, conflict_draw, conflict_keys, &c);
	/* No answer (B, MENU, POWER): nothing changes on either side, the game
	 * starts on the card's save, and the next sync asks again */
	if (c.ans != 0 && c.ans != 1) {
		rommsave_later(s->tag, file);
		return true;
	}
	loading_frame(a, s, file, T(S_ROMM_GETTING_SAVE), false);
	r = rommsave_resolve(s->tag, s->core, file, saves_dir, c.ans == 1);
	if (r == ROMMSAVE_FETCHED) *fetched = true;
	return true;
}

bool romm_before_game(app *a, const system_cfg *s, const char *file, const char *saves_dir,
                      const char *state_path)
{
	bool saves = rommsave_shelf_ok(s->tag, s->core), states = rommstate_shelf_ok(s->tag, s->core);
	bool got_save = false, got_state = false;
	time_t now;

	if (!romm_paired() || (!saves && !states) || !net_online()) return false;
	if (rommdl_rom_of(s->tag, file) <= 0) return false;
	now = time(NULL);
	if (g_offline_at && now >= g_offline_at && (now - g_offline_at) < ROMM_SYNC_FRESH_S) return false;
	/* The save, then the resume point: one after the other. Each is skipped
	 * silently when cleanly synced within ROMM_SYNC_FRESH_S so launches stay
	 * instant. RomM out of reach for the save is out of reach for the state too. */
	if (saves && rommopt_pull_saves() && rommopt_saves_now() && !rommsave_is_fresh(s->tag, file, now)) {
		if (!save_before_game(a, s, file, saves_dir, &got_save)) {
			g_offline_at = time(NULL);
			romm_queue_wake();
			return false;
		}
		g_offline_at = 0;
	}
	if (states && rommopt_get(ROMMOPT_STATES) == 0 && rommopt_states_now() &&
	    (got_save || !rommstate_is_fresh(s->tag, file, now))) {
		rommstate_result sr;

		/* This game's state still going up behind the shelf: let finish */
		rommstate_wait_for(s->tag, file);
		loading_frame(a, s, file, T(S_ROMM_GETTING_STATE), false);
		sr = rommstate_pull(s->tag, s->core, file, state_path);
		if (sr == ROMMSTATE_FETCHED) got_state = true;
		if (sr == ROMMSTATE_OFFLINE) { g_offline_at = time(NULL); romm_queue_wake(); }
		else {
			if (sr == ROMMSTATE_KEPT) romm_queue_wake();
			if (sr != ROMMSTATE_FAILED) g_offline_at = 0;
		}
	}
	return got_save && !got_state;
}

void romm_after_game(const system_cfg *s, const char *file, const char *saves_dir,
                     const char *state_path)
{
	if (!romm_paired()) return;
	if (rommsave_shelf_ok(s->tag, s->core)) rommsave_push_start(s->tag, s->core, file, saves_dir);
	/* The state is only marked: it goes from the shelf, after the save */
	if (rommstate_shelf_ok(s->tag, s->core)) rommstate_after(s->tag, s->core, file, state_path);
	if (rommsave_pushing() || rommsave_waiting() || rommstate_waiting())
		romm_queue_wake();
}

/* ---- shots ------------------------------------------------------------------------- */

/* --romm SCREEN (src/shots.c): a page from a catalog made up here, as the
 * mockup has it: systems, libraryoffline, games, search, results,
 * searchkb, queue, pair, server, paired, sync, syncopts, unreachable, conflict,
 * loading */
const char *shot_romm;

static const char SHOT_CAT[] =
	"#rommcat 3\t1765400000\t\tjack\t5.5.2\n"
	"U\t1\tjack\n"
	"A\t515\t12\t0\t40\n"
	"A\t228\t31\t31\t57\n"
	"A\t1288\t8\t0\t43\n"
	"P\t1\tgba\tgba\tGame Boy Advance\t312\n"
	"P\t2\tsnes\tsnes\tSuper Nintendo\t286\n"
	"P\t3\tps\tpsx\tPlayStation\t94\n"
	"P\t4\tnes\tnes\tNintendo Entertainment System\t201\n"
	"P\t5\tgenesis\tgenesis\tSega Genesis\t148\n"
	"P\t6\tn64\tn64\tNintendo 64\t57\n"
	"P\t7\tnds\tnds\tNintendo DS\t73\n"
	"P\t8\tgbc\tgbc\tGame Boy Color\t40\n"
	"R\t101\t1\t8388608\t0\t2001\tUSA\t\tAdvance Wars\tAdvance Wars (USA).gba\t515\n"
	"R\t102\t1\t8388608\t0\t2003\tUSA\t\tCastlevania: Aria of Sorrow\tCastlevania - Aria of Sorrow (USA).gba\n"
	"R\t103\t1\t8388608\t0\t2003\tUSA\t\tFire Emblem\tFire Emblem (USA).gba\n"
	"R\t104\t1\t8388608\t0\t2001\tUSA\t\tGolden Sun\tGolden Sun (USA).gba\n"
	"R\t105\t1\t8388608\t0\t2004\tUSA\t\tKirby & the Amazing Mirror\tKirby (USA).gba\n"
	"R\t106\t1\t16777216\t0\t2003\tUSA\t\tMario & Luigi: Superstar Saga\tMario & Luigi (USA).gba\t1288\n"
	"R\t107\t1\t8388608\t0\t2002\tUSA\t\tMetroid Fusion\tMetroid Fusion (USA).gba\n"
	"R\t108\t1\t16777216\t0\t2004\tUSA\t\tPok\xc3\xa9mon Emerald\tPokemon Emerald (USA).gba\n"
	"R\t110\t1\t16777216\t0\t2004\tUSA\t\tPok\xc3\xa9mon FireRed\tPokemon FireRed (USA).gba\n"
	"R\t111\t1\t33554432\t0\t2006\tUSA\t\tPok\xc3\xa9mon Mystery Dungeon: Red\tPMD Red (USA).gba\n"
	"R\t109\t1\t16777216\t0\t2005\tUSA\t\tThe Legend of Zelda: The Minish Cap\tMinish Cap (USA).gba\n"
	"R\t201\t2\t1048576\t0\t1992\tUSA\t\tThe Legend of Zelda: A Link to the Past\tZelda LttP (USA).sfc\t228\n"
	"R\t202\t2\t4194304\t0\t1995\tUSA\t\tChrono Trigger\tChrono Trigger (USA).sfc\n"
	"R\t601\t6\t33554432\t0\t1998\tUSA\t\tThe Legend of Zelda: Ocarina of Time\tOcarina (USA).z64\n"
	"R\t801\t8\t1048576\t0\t1998\tUSA\t\tThe Legend of Zelda: Link's Awakening DX\tLADX (USA).gbc\n"
	"R\t701\t7\t67108864\t0\t2007\tEurope\t\tThe Legend of Zelda: Phantom Hourglass\tPH (Europe).nds\n"
	"R\t401\t4\t262144\t0\t1988\tUSA\t\tZelda II: The Adventure of Link\tZelda II (USA).nes\n"
	"R\t602\t6\t33554432\t0\t2000\tEurope\t\tThe Legend of Zelda: Majora's Mask\tMajora (Europe).z64\n"
	"R\t301\t3\t713031680\t1\t2000\tUSA\t\tFinal Fantasy IX\tFinal Fantasy IX\n";

void romm_shot(app *a)
{
	const char *s = shot_romm;
	char *text = malloc(sizeof SHOT_CAT);

	if (!text) return;
	memcpy(text, SHOT_CAT, sizeof SHOT_CAT);
	if (!rommcat_parse(text, sizeof SHOT_CAT - 1, romm_server())) {
		fprintf(stderr, "--romm: the shot's catalog was not read\n");
		return;
	}
	if (!strcmp(s, "systems") || !strcmp(s, "libraryoffline")) {
		lib_ctx *l = calloc(1, sizeof *l);

		if (!l) return;
		l->a = a;
		l->st = !strcmp(s, "libraryoffline") ? ROMMCAT_FAILED : ROMMCAT_DONE;
		lib_order(l);
		l->sel = 2;
		lib_draw(a, l, 0);
		free(l);
	} else if (!strcmp(s, "games") || !strcmp(s, "results") || !strcmp(s, "search")) {
		games_ctx *g = calloc(1, sizeof *g);

		if (!g) return;
		g->a = a;
		g->system_page = strcmp(s, "results") != 0;
		g->only = g->system_page ? 1 : 0;
		snprintf(g->query, sizeof g->query, "%s", !strcmp(s, "results") ? "zelda" : !strcmp(s, "search") ? "poke" : "");
		games_find(g);
		g->sel = !strcmp(s, "games") ? 5 : 1;
		gp_draw(a, g, 0);
		g->want_files = 0;
		games_free(g);
	} else if (!strcmp(s, "searchkb")) {
		live_ctx l;

		live_set(&l, a, 0);
		kb_preview(a->r, T(S_ROMM_SEARCH_ROMM), "zel", 0, 1, 3);
		free(l.hit);
	} else if (!strcmp(s, "queue") || !strcmp(s, "queuewait")) {
		queue_ctx q;

		queue_open(&q);
		queue_draw(a, &q, 0);
	} else if (!strcmp(s, "pair")) {
		pair_ctx p = { ROMM_PAIR_CODE, false, "K7QP4XMD", "https://romm.home.lan/pair?code=K7QP4XMD",
		               time(NULL) + 252 };

		pair_draw(a, &p, 0);
	} else if (!strcmp(s, "server")) {
		server_draw(a, NULL, 0);
	} else if (!strcmp(s, "paired")) {
		paired_draw(a, NULL, 0);
	} else if (!strcmp(s, "sync")) {
		sync_ctx c = { 0, 0 };

		sync_draw(a, &c, 0);
	} else if (!strcmp(s, "syncopts")) {
		/* The window at its foot, its last choice on the cursor */
		sync_ctx c = { ROMMOPT_COUNT, ROMMOPT_COUNT - SYNC_SHOWN };

		sync_draw(a, &c, 0);
	} else if (!strcmp(s, "unreachable")) {
		reach_ctx r;

		memset(&r, 0, sizeof r);
		r.err = ROMM_E_TIMEOUT;
		r.offline_ok = true;
		r.bad = 2;
		snprintf(r.val[0], sizeof r.val[0], T(S_ROMM_WIFI_CONNECTED), "Home-5G");
		snprintf(r.val[1], sizeof r.val[1], "romm.home.lan");
		snprintf(r.val[2], sizeof r.val[2], T(S_ROMM_NO_ANSWER), ROMM_TIMEOUT_S);
		snprintf(r.sub, sizeof r.sub, "romm.home.lan \xc2\xb7 %s", r.val[2]);
		reach_draw(a, &r, 0);
	} else if (!strcmp(s, "conflict")) {
		conflict_ctx c;

		memset(&c, 0, sizeof c);
		c.name = "Pok\xc3\xa9mon Emerald";
		c.ans = -1;
		snprintf(c.here_when, sizeof c.here_when, T(S_ROMM_THIS_HANDHELD_AT), "21:04");
		conflict_draw(a, &c, 0);
	} else if (!strcmp(s, "panel")) {
		draw_background(a);
		romm_hub_panel(a, ZYPEROS_SCREEN_W - 64 - 440, 256, 440, 352);
	} else {
		fprintf(stderr, "--romm: no page \"%s\"\n", s);
	}
	icons_free();
}
