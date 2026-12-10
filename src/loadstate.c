/* SPDX-License-Identifier: GPL-3.0-only */
#include "loadstate.h"

#include "canvas.h"
#include "design.h"
#include "ds/layout.h"
#include "i18n.h"
#include "platform.h"
#include "portload.h"
#include "theme.h"
#include "ui.h"

#include <SDL.h>
#include <SDL_image.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The stages as Diatom numbers them (diatom/src/loadpic.h, loadpic_stage):
 * the file says which words go with which */
enum { LS_UNPACK = 1, LS_LOAD, LS_RESTORE, LS_RESUME };

/* A start's words, by the stage LOADING and the shots name */
static const struct { const char *name; int stage; str_id id; } START_WORDS[] = {
	{ "unpack",  LS_UNPACK,  S_LOADSTATE_UNPACKING },
	{ "load",    LS_LOAD,    S_LOADSTATE_LOADING },
	{ "restore", LS_RESTORE, S_LOADSTATE_RESTORING },
};
#define START_STAGES ((int)(sizeof START_WORDS / sizeof START_WORDS[0]))

static const str_id RESUME_WORDS[] = {
	[LOADSTATE_CONTINUE] = S_LOADSTATE_RESUMING,
	[LOADSTATE_LOAD]     = S_LOADSTATE_SAVE_STATE,
	[LOADSTATE_RESET]    = S_LOADSTATE_RESETTING,
};

/* The lab's zoom option at its end, in units on the 4:3 column, centered on
 * the canvas, its places the layout tokens' (src/ds/layout.h, load-*): the
 * cover in the shelf's focused box, zoomed to 1.25 and risen; the game's name
 * in **title** **text**; the bar's line in **track**, lit in **accent-ink**;
 * the words in **meta** **text-soft**, each line by its capitals' middle. */
#define LS_ZOOM       1.25f
#define LS_NAME_MID   DS_LOAD_NAME_MID
#define LS_WORDS_MID  DS_LOAD_WORDS_MID
/* A resume's: Zyper's loading loop (res/loading) centered, and the words
 * under him, all over the paused frame under scrim.game, in Salt & Pepper's
 * roles as everything over a paused game is (src/ingame_screen.c) */
#define LS_ZYPER_FRAMES 12
#define LS_ZYPER_FPS  12
#define LS_RESUME_MID DS_LOAD_RESUME_MID
/* What text is owed over the backdrop (DESIGN.md 3.2), and the scrim's
 * step up while it is short, as the port loading screen's (src/portload.c) */
#define LS_OWED       4.5f
#define LS_FLOOR_STEP 6.0f

/* The start or resume last begun, which a LOADING is for */
static struct {
	app *a;
	bool resume;
	loadstate_resume_kind kind;
	int sys, cursor;
} g_ls;

const char *loadstate_path(void)
{
	static char path[64];

	if (!path[0]) snprintf(path, sizeof path, "/tmp/zyperos-loading-%d.dtld", (int)getpid());
	return path;
}

static void keys_add(char *keys, size_t n)
{
	size_t at = strlen(keys);

	snprintf(keys + at, n - at, "%sloading=%s\tloadhold=%d\tloadin=%d", at ? "\t" : "",
	         loadstate_path(), DS_MS_HOLD_LOAD, DS_MS_LOAD_IN);
}

void loadstate_start(app *a, char *keys, size_t n)
{
	g_ls.a = a;
	g_ls.resume = false;
	g_ls.sys = a->sys_cursor;
	g_ls.cursor = a->view[a->sys_cursor].cursor;
	keys_add(keys, n);
}

void loadstate_resume(app *a, loadstate_resume_kind kind)
{
	char keys[256] = "", line[300];

	g_ls.a = a;
	g_ls.resume = true;
	g_ls.kind = kind;
	keys_add(keys, sizeof keys);
	snprintf(line, sizeof line, "RESUMING\t%s", keys);
	/* plat_resident_line lets the display go before a line that starts with
	 * RESUME, as it does for RESUME itself */
	plat_resident_line("%s", line);
}

/* ---- the pictures, in units ------------------------------------------------ */

static int cx(void) { return ZYPEROS_SCREEN_W / 2; }

/* The cover's rect at the zoom's end, for a cover `tw` x `th` */
static SDL_Rect cover_rect(int tw, int th)
{
	float r = tw > 0 && th > 0 ? (float)tw / (float)th : 1.0f;
	float k = (float)DS_LOAD_BOX_W / r < DS_LOAD_BOX_H ? (float)DS_LOAD_BOX_W / r : (float)DS_LOAD_BOX_H;
	float w = r * k * LS_ZOOM, h = k * LS_ZOOM;

	return (SDL_Rect){ (int)lroundf(cx() - w / 2), (int)lroundf(DS_LOAD_COVER_Y - DS_LOAD_RISE - h / 2),
	                   (int)lroundf(w), (int)lroundf(h) };
}

static SDL_Rect bar_rect(void)
{
	return (SDL_Rect){ cx() - DS_LOAD_BAR_W / 2, DS_LOAD_BAR_Y, DS_LOAD_BAR_W, DS_LOAD_BAR_H };
}

/* A line of `f` centered on the canvas, its capitals' middle at `mid`: what
 * it says (fitted to `maxw`) into `out`, and the rect it covers */
static SDL_Rect line_rect(TTF_Font *f, const char *text, int mid, int maxw, char *out, size_t n)
{
	int w;

	ui_fit_text(f, text, out, n, maxw);
	w = ui_text_width(f, out);
	return (SDL_Rect){ cx() - w / 2, ui_cap_y(f, mid), w, TTF_FontHeight(f) };
}

typedef struct {
	SDL_Texture *cover;
	int tw, th;
	float cb;
	bool own;
	void *grid;
	unsigned accent;
	const char *title;
} ls_game;

static bool game_open(app *a, int sys, int cursor, ls_game *g)
{
	sysview *v;

	memset(g, 0, sizeof *g);
	if (sys < 0 || sys >= a->sys.count) return false;
	v = &a->view[sys];
	if (cursor < 0 || cursor >= v->list.count) return false;
	/* loading_cover reads the shelf under the cursor's system, which is
	 * the one the start was from */
	g->cover = loading_cover(a, cursor, &g->tw, &g->th, &g->cb, &g->own);
	g->grid = loading_backdrop_read(a, g->cover, g->tw, g->th);
	g->accent = a->sys.systems[shelf_owner(a, sys, cursor)].accent;
	g->title = v->list.items[cursor].title;
	return true;
}

static void game_close(ls_game *g)
{
	free(g->grid);
	if (g->own && g->cover) SDL_DestroyTexture(g->cover);
	memset(g, 0, sizeof *g);
}

/* The start's picture but its moving parts: the backdrop, the cover lifted,
 * the name and the bar's line. The scrim is raised as far as the name and
 * every stage's words need to read over this cover (the port loading
 * screen's rule), read back from the target as it is drawn. False when a
 * line is still short with the scrim whole, or nothing could be read. */
static bool draw_start_base(app *a, const ls_game *g)
{
	TTF_Font *title = ui_font(UI_F_TITLE), *meta = ui_font(UI_F_META);
	char name[256], words[256];
	SDL_Rect cover = cover_rect(g->tw, g->th), lifted = cover, nq = line_rect(title, g->title,
	         LS_NAME_MID, DS_LOAD_LINE_W, name, sizeof name), bar = bar_rect(), wq = { 0, 0, 0, 0 };
	float floor = 0.0f, worst = 0.0f;
	int i;

	for (i = 0; i < START_STAGES; i++) {
		SDL_Rect q = line_rect(meta, T(START_WORDS[i].id), LS_WORDS_MID, DS_LOAD_LINE_W, words,
		                       sizeof words);

		if (!wq.w) wq = q;
		else SDL_UnionRect(&wq, &q, &wq);
	}
	lifted.h = (int)lroundf((float)cover.h * (g->cb > 0.0f ? g->cb : 1.0f));
	for (;;) {
		float wn, ww;

		loading_backdrop_draw(a, g->grid, floor);
		ui_lift(a->r, &lifted, g->accent, UI_LIFT_FOCUS);
		if (g->cover) SDL_RenderCopy(a->r, g->cover, NULL, &cover);
		wn = loading_worst(a, &nq, UI_TEXT);
		ww = loading_worst(a, &wq, UI_TEXT_SOFT);
		worst = wn < ww ? wn : ww;
		if (worst >= LS_OWED || !g->grid || floor >= 255.0f) break;
		if (floor < loading_scrim_at((float)nq.y, 0.0f)) floor = loading_scrim_at((float)nq.y, 0.0f);
		floor = worst <= 0.0f || floor + LS_FLOOR_STEP > 255.0f ? 255.0f : floor + LS_FLOOR_STEP;
	}
	ui_text(a->r, title, name, cx(), nq.y, 0, UI_TEXT);
	ui_round_rect(a->r, &bar, DS_LOAD_BAR_H / 2, ui_col(theme()->track, 255));
	if (worst < LS_OWED)
		fprintf(stderr, "loading: short of contrast over %s's cover: %.2f:1, owed %.1f:1\n",
		        g->title, worst, LS_OWED);
	return worst >= LS_OWED;
}

/* A start's words for `stage`, in the target */
static void draw_start_words(app *a, int stage)
{
	TTF_Font *meta = ui_font(UI_F_META);
	char words[256];
	int i;

	for (i = 0; i < START_STAGES; i++)
		if (START_WORDS[i].stage == stage) {
			SDL_Rect q = line_rect(meta, T(START_WORDS[i].id), LS_WORDS_MID, DS_LOAD_LINE_W,
			                       words, sizeof words);

			ui_text(a->r, meta, words, cx(), q.y, 0, UI_TEXT_SOFT);
		}
}

/* The paused frame as the launcher presents it last (gm_resume): where the
 * game is, black around it, as Diatom's own pages are */
static void draw_paused(app *a, SDL_Texture *paused)
{
	SDL_Rect r;

	SDL_SetRenderDrawColor(a->r, 0, 0, 0, 255);
	SDL_RenderClear(a->r);
	if (!paused) return;
	if (plat_resident_rect(&r)) SDL_RenderCopy(a->r, paused, NULL, &r);
	else                        SDL_RenderCopy(a->r, paused, NULL, NULL);
}

static void draw_resume_words(app *a, loadstate_resume_kind kind)
{
	TTF_Font *meta = ui_font(UI_F_META);
	char words[256];
	SDL_Rect q = line_rect(meta, T(RESUME_WORDS[kind]), LS_RESUME_MID, DS_LOAD_LINE_W, words, sizeof words);

	ui_text(a->r, meta, words, cx(), q.y, 0, ui_col(theme_at(DS_DARK)->text, 255));
}

static SDL_Rect zyper_rect(void)
{
	return (SDL_Rect){ cx() - DS_LOAD_ZYPER_W / 2, DS_LOAD_ZYPER_Y, DS_LOAD_ZYPER_W, DS_LOAD_ZYPER_H };
}

/* Procedural tri-color retro loading indicator (replaces upstream mascot frames). */
static void retro_loading_draw(app *a, unsigned at_ms)
{
	static const SDL_Color cols[3] = {
		{ 232, 93, 74, 255 },
		{ 244, 162, 89, 255 },
		{ 79, 179, 165, 255 },
	};
	static const SDL_Color dim_col = { 92, 98, 114, 255 };
	int active = (int)((at_ms * 3u / 1000u) % 3u);
	int mid_x = cx();
	int mid_y = DS_LOAD_ZYPER_Y + DS_LOAD_ZYPER_H / 2;
	int gap = DS_LOAD_ZYPER_H / 3;

	if (gap < 16) gap = 16;
	for (int i = 0; i < 3; i++) {
		int r = (i == active) ? 7 : 5;
		SDL_Rect dot = { mid_x + (i - 1) * gap - r, mid_y - r, r * 2, r * 2 };

		ui_round_rect(a->r, &dot, r, i == active ? cols[i] : dim_col);
	}
}

/* ---- the shots' --loadstate --------------------------------------------- */

bool loadstate_draw_start(app *a, const char *stage, float fill, unsigned at_ms)
{
	sysview *v = &a->view[a->sys_cursor];
	SDL_Rect bar = bar_rect();
	ls_game g;
	bool held;
	int i, s = LS_LOAD;

	for (i = 0; i < START_STAGES; i++)
		if (stage && !strcmp(stage, START_WORDS[i].name)) s = START_WORDS[i].stage;
	if (!game_open(a, a->sys_cursor, v->cursor, &g)) return false;
	plat_draw_to_screen();
	held = draw_start_base(a, &g);
	{
		/* The bar's lit part as Diatom draws it (loadpic_bar_span) */
		float x0, x1, p = DS_MS_SWEEP ? fmodf((float)at_ms / DS_MS_SWEEP, 2.0f) : 0.0f;
		float e = p < 1.0f ? p : 2.0f - p;

		e = e * e * (3.0f - 2.0f * e);
		if (fill >= 0.0f) { x0 = 0.0f; x1 = (fill > 1.0f ? 1.0f : fill) * DS_LOAD_BAR_W; }
		else { x0 = e * 0.75f * DS_LOAD_BAR_W; x1 = x0 + 0.25f * DS_LOAD_BAR_W; }
		if (x1 > x0) {
			SDL_Rect lit = { bar.x + (int)lroundf(x0), bar.y, (int)lroundf(x1 - x0), bar.h };

			ui_round_rect(a->r, &lit, DS_LOAD_BAR_H / 2, ui_col(theme()->accent_ink, 255));
		}
	}
	draw_start_words(a, s);
	game_close(&g);
	return held;
}

bool loadstate_draw_resume(app *a, loadstate_resume_kind kind, SDL_Texture *paused, unsigned at_ms)
{
	plat_draw_to_screen();
	draw_paused(a, paused);
	ui_scrim_k(a->r, 1, 1.0f);
	retro_loading_draw(a, at_ms);
	draw_resume_words(a, kind);
	return true;
}

/* ---- the file Diatom reads (diatom/src/loadpic.h) ---------------------- */

typedef struct {
	Uint8 *p;
	size_t n, cap;
	bool ok;
} ls_buf;

static void put(ls_buf *b, const void *src, size_t n)
{
	if (!b->ok) return;
	if (b->n + n > b->cap) {
		size_t cap = b->cap ? b->cap * 2 : (1u << 20);
		Uint8 *p;

		while (cap < b->n + n) cap *= 2;
		if (!(p = realloc(b->p, cap))) {
			b->ok = false;
			return;
		}
		b->p = p;
		b->cap = cap;
	}
	memcpy(b->p + b->n, src, n);
	b->n += n;
}

static void put16(ls_buf *b, unsigned v)
{
	Uint8 x[2] = { (Uint8)v, (Uint8)(v >> 8) };

	put(b, x, 2);
}

static void put32(ls_buf *b, Uint32 v)
{
	Uint8 x[4] = { (Uint8)v, (Uint8)(v >> 8), (Uint8)(v >> 16), (Uint8)(v >> 24) };

	put(b, x, 4);
}

/* The pixels, 0xAARRGGBB, little-endian as Diatom reads them */
static void put_px(ls_buf *b, const Uint32 *px, size_t n)
{
	size_t i;

	for (i = 0; i < n && b->ok; i++) put32(b, px[i]);
}

static bool buf_save(const char *path, const ls_buf *b)
{
	char tmp[1100];
	FILE *o;
	bool ok;

	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (!b->ok || !(o = fopen(tmp, "wb"))) return false;
	ok = fwrite(b->p, 1, b->n, o) == b->n;
	if (fclose(o) != 0) ok = false;
	if (!ok || rename(tmp, path) != 0) {
		unlink(tmp);
		return false;
	}
	return true;
}

/* Drawing off the panel: a target of the canvas's size for the units, one
 * of the surface's for what Diatom gets, the renderer's state as it was put
 * back after */
typedef struct {
	SDL_Texture *target;
	int lw, lh;
	float sx, sy;
	SDL_Rect viewport, clip;
	bool clipped;
	Uint8 r, g, b, a;
	SDL_BlendMode blend;
} ls_saved;

static void state_save(SDL_Renderer *r, ls_saved *s)
{
	s->target = SDL_GetRenderTarget(r);
	SDL_RenderGetLogicalSize(r, &s->lw, &s->lh);
	SDL_RenderGetScale(r, &s->sx, &s->sy);
	SDL_RenderGetViewport(r, &s->viewport);
	s->clipped = SDL_RenderIsClipEnabled(r);
	SDL_RenderGetClipRect(r, &s->clip);
	SDL_GetRenderDrawColor(r, &s->r, &s->g, &s->b, &s->a);
	SDL_GetRenderDrawBlendMode(r, &s->blend);
}

static void state_restore(SDL_Renderer *r, const ls_saved *s)
{
	SDL_SetRenderTarget(r, s->target);
	SDL_RenderSetLogicalSize(r, s->lw, s->lh);
	SDL_RenderSetScale(r, s->sx, s->sy);
	SDL_RenderSetViewport(r, &s->viewport);
	SDL_RenderSetClipRect(r, s->clipped ? &s->clip : NULL);
	SDL_SetRenderDrawColor(r, s->r, s->g, s->b, s->a);
	SDL_SetRenderDrawBlendMode(r, s->blend);
}

static bool target_on(SDL_Renderer *r, SDL_Texture *t)
{
	if (!t || SDL_SetRenderTarget(r, t) != 0) return false;
	SDL_RenderSetLogicalSize(r, 0, 0);
	SDL_RenderSetScale(r, 1.0f, 1.0f);
	SDL_RenderSetViewport(r, NULL);
	SDL_RenderSetClipRect(r, NULL);
	return true;
}

static void clear(SDL_Renderer *r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
	SDL_RenderClear(r);
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
}

/* `src` (all of it, or `from`, in its pixels) drawn over all of `out`'s
 * surface-sized target, as it is (no blending: its alpha kept), smoothly
 * scaled, and the part `q` of that read back into `px` */
static bool scaled_read(SDL_Renderer *r, SDL_Texture *src, const SDL_Rect *from, SDL_Texture *out,
                        const SDL_Rect *to, const SDL_Rect *q, Uint32 *px)
{
	SDL_BlendMode was;
	bool ok;

	if (!target_on(r, out)) return false;
	clear(r, 0, 0, 0, 0);
	SDL_GetTextureBlendMode(src, &was);
	SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
	SDL_SetTextureScaleMode(src, SDL_ScaleModeLinear);
	SDL_RenderCopy(r, src, from, to);
	SDL_SetTextureBlendMode(src, was);
	ok = SDL_RenderReadPixels(r, q, SDL_PIXELFORMAT_ARGB8888, px, q->w * 4) == 0;
	return ok;
}

/* Words drawn on a clear target come out with their colors premultiplied by
 * their alpha (the blend over nothing): put back straight, as Diatom blends
 * them */
static void unpremultiply(Uint32 *px, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		Uint32 a = px[i] >> 24, c = px[i], v = a << 24;
		int k;

		if (!a) {
			px[i] = 0;
			continue;
		}
		for (k = 0; k < 24; k += 8) {
			Uint32 x = ((c >> k) & 255) * 255 / a;

			v |= (x > 255 ? 255 : x) << k;
		}
		px[i] = v;
	}
}

typedef struct {
	SDL_Renderer *r;
	SDL_Texture *canvas, *words, *out;   /* units; the words' units; the surface */
	int w, h;
	float kx, ky;                        /* surface pixels a unit */
	Uint32 *px;                          /* w * h */
} ls_draw;

/* What is drawn in d->words now, cut to the band of rows around capitals at
 * `mid` units and to its ink, as a stage's words in the file */
static void words_put(ls_draw *d, int stage, int mid, int *count, ls_buf *words)
{
	TTF_Font *meta = ui_font(UI_F_META);
	const int fh = TTF_FontHeight(meta);
	SDL_Rect band = { 0, (int)floorf((float)(mid - fh) * d->ky), d->w, 0 };
	int x, y, x0 = d->w, x1 = -1, y0 = -1, y1 = -1;

	if (band.y < 0) band.y = 0;
	band.h = (int)ceilf((float)(mid + fh) * d->ky) - band.y;
	if (band.y + band.h > d->h) band.h = d->h - band.y;
	if (band.h <= 0 || !scaled_read(d->r, d->words, NULL, d->out, NULL, &band, d->px)) return;
	for (y = 0; y < band.h; y++)
		for (x = 0; x < band.w; x++)
			if (d->px[y * band.w + x] >> 24) {
				if (x < x0) x0 = x;
				if (x > x1) x1 = x;
				if (y0 < 0) y0 = y;
				y1 = y;
			}
	if (x1 < x0 || y0 < 0) return;
	put16(words, (unsigned)stage);
	put16(words, (unsigned)x0);
	put16(words, (unsigned)(band.y + y0));
	put16(words, (unsigned)(x1 - x0 + 1));
	put16(words, (unsigned)(y1 - y0 + 1));
	put16(words, 0);
	for (y = y0; y <= y1; y++) {
		Uint32 *row = d->px + (size_t)y * band.w + x0;

		unpremultiply(row, (size_t)(x1 - x0 + 1));
		put_px(words, row, (size_t)(x1 - x0 + 1));
	}
	(*count)++;
}

/* The load the picture is drawn for ended (plat_resident_load_over): it will
 * not be shown, and the drawing stops at the step it is at, nothing written.
 * Asked between the steps, each a few to a few tens of ms on a Pixel 2. */
#define LS_OVER() do { if (plat_resident_load_over()) { over = true; goto out; } } while (0)

void loadstate_answer(const char *path, int w, int h, unsigned seq, const char *stage)
{
	app *a = g_ls.a;
	const Uint64 t0 = SDL_GetPerformanceCounter();
	ls_saved saved;
	ls_draw d;
	ls_buf b = { NULL, 0, 0, true }, words = { NULL, 0, 0, true }, sprites = { NULL, 0, 0, true };
	Uint32 *to = NULL, *from = NULL;
	SDL_Texture *shown = plat_shown(), *paused = NULL;
	SDL_Rect all = { 0, 0, w, h }, bar = { 0, 0, 0, 0 }, zr = { 0, 0, 0, 0 };
	int nwords = 0, nsprites = 0, i;
	bool ok = false, have_from = false, over = false;
	ls_game g;

	(void)stage;
	if (!a || w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
	memset(&g, 0, sizeof g);
	memset(&d, 0, sizeof d);
	state_save(a->r, &saved);
	d.r = a->r;
	d.w = w;
	d.h = h;
	d.kx = (float)w / (float)ZYPEROS_SCREEN_W;
	d.ky = (float)h / (float)ZYPEROS_SCREEN_H;
	d.px = malloc((size_t)w * h * 4);
	to = malloc((size_t)w * h * 4);
	from = malloc((size_t)w * h * 4);
	d.canvas = SDL_CreateTexture(a->r, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET,
	                             ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H);
	d.words = SDL_CreateTexture(a->r, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET,
	                            ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H);
	d.out = SDL_CreateTexture(a->r, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET, w, h);
	if (!d.px || !to || !from || !d.canvas || !d.words || !d.out) {
		fprintf(stderr, "loading: no room to draw the picture: %s\n", SDL_GetError());
		goto out;
	}

	if (!g_ls.resume) {
		/* What the panel shows, first, before anything is drawn: the
		 * shelf's last frame, where the device keeps it (plat_shown) */
		have_from = shown && scaled_read(a->r, shown, NULL, d.out, NULL, &all, from);
		LS_OVER();
		if (!game_open(a, g_ls.sys, g_ls.cursor, &g)) goto out;
		LS_OVER();
		if (!target_on(a->r, d.canvas)) goto out;
		draw_start_base(a, &g);
		if (!scaled_read(a->r, d.canvas, NULL, d.out, NULL, &all, to)) goto out;
		for (i = 0; i < START_STAGES; i++) {
			LS_OVER();
			if (!target_on(a->r, d.words)) goto out;
			clear(a->r, 0, 0, 0, 0);
			draw_start_words(a, START_WORDS[i].stage);
			words_put(&d, START_WORDS[i].stage, LS_WORDS_MID, &nwords, &words);
		}
		{
			SDL_Rect u = bar_rect();

			bar = (SDL_Rect){ (int)lroundf(u.x * d.kx), (int)lroundf(u.y * d.ky),
			                  (int)lroundf(u.w * d.kx), (int)lroundf(u.h * d.ky) };
			if (bar.h < 2) bar.h = 2;
		}
	} else {
		const char *pv = plat_resident_last_preview();
		SDL_Rect zu = zyper_rect();

		if (pv && *pv) paused = IMG_LoadTexture(a->r, pv);
		if (!target_on(a->r, d.canvas)) goto out;
		draw_paused(a, paused);
		have_from = scaled_read(a->r, d.canvas, NULL, d.out, NULL, &all, from);
		LS_OVER();
		if (!target_on(a->r, d.canvas)) goto out;
		ui_scrim_k(a->r, 1, 1.0f);
		if (!scaled_read(a->r, d.canvas, NULL, d.out, NULL, &all, to)) goto out;
		LS_OVER();
		if (!target_on(a->r, d.words)) goto out;
		clear(a->r, 0, 0, 0, 0);
		draw_resume_words(a, g_ls.kind);
		words_put(&d, LS_RESUME, LS_RESUME_MID, &nwords, &words);
		/* Zyper's frames, straight onto the surface's pixels: on the Pixel
		 * 2 they are its own 120 x 116, drawn as they are */
		zr = (SDL_Rect){ (int)lroundf(zu.x * d.kx), (int)lroundf(zu.y * d.ky),
		                 (int)lroundf(zu.w * d.kx), (int)lroundf(zu.h * d.ky) };
		for (i = 0; i < LS_ZYPER_FRAMES; i++) {
			LS_OVER();
			if (!target_on(a->r, d.words)) break;
			clear(a->r, 0, 0, 0, 0);
			retro_loading_draw(a, (unsigned)i * 1000u / LS_ZYPER_FPS);
			if (!scaled_read(a->r, d.words, &zu, d.out, &zr, &zr, d.px)) break;
			put_px(&sprites, d.px, (size_t)zr.w * zr.h);
			nsprites++;
		}
	}

	LS_OVER();
	/* The file: its head, the pictures, the sprite's frames, the words */
	put(&b, "DTLD", 4);
	put16(&b, 1);
	put16(&b, (unsigned)w);
	put16(&b, (unsigned)h);
	put32(&b, seq);
	put16(&b, have_from ? 1 : 0);
	put16(&b, (unsigned)bar.x);
	put16(&b, (unsigned)bar.y);
	put16(&b, (unsigned)bar.w);
	put16(&b, (unsigned)bar.h);
	{
		const ds_rgb c = theme()->accent_ink;

		put32(&b, 0xFF000000u | (Uint32)c.r << 16 | (Uint32)c.g << 8 | c.b);
	}
	put16(&b, DS_MS_SWEEP);
	put16(&b, (unsigned)nsprites);
	put16(&b, (unsigned)zr.x);
	put16(&b, (unsigned)zr.y);
	put16(&b, (unsigned)zr.w);
	put16(&b, (unsigned)zr.h);
	put16(&b, LS_ZYPER_FPS);
	put16(&b, (unsigned)nwords);
	for (i = 0; i < w * h; i++) to[i] |= 0xFF000000u;
	put_px(&b, to, (size_t)w * h);
	if (have_from) {
		for (i = 0; i < w * h; i++) from[i] |= 0xFF000000u;
		put_px(&b, from, (size_t)w * h);
	}
	if (nsprites) put(&b, sprites.p, sprites.n);
	put(&b, words.p, words.n);
	ok = words.ok && sprites.ok && buf_save(path, &b);
	fprintf(stderr, "loading: the %s's picture, %dx%d%s, %d lines%s, %s in %.0f ms\n",
	        g_ls.resume ? "resume" : "start", w, h, have_from ? " over the panel's frame" : "",
	        nwords, nsprites ? " and Zyper" : "", ok ? "written" : "NOT written",
	        (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
out:
	if (over)
		fprintf(stderr, "loading: the load ended %.0f ms into its picture; it stops, nothing written\n",
		        (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
	state_restore(a->r, &saved);
	game_close(&g);
	if (paused) SDL_DestroyTexture(paused);
	if (d.canvas) SDL_DestroyTexture(d.canvas);
	if (d.words) SDL_DestroyTexture(d.words);
	if (d.out) SDL_DestroyTexture(d.out);
	free(d.px);
	free(to);
	free(from);
	free(b.p);
	free(words.p);
	free(sprites.p);
}
