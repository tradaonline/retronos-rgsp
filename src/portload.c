/* SPDX-License-Identifier: GPL-3.0-only */
#include "portload.h"

#include "blur.h"
#include "design.h"
#include "device/profile.h"   /* dev_menu_word */
#include "ds/layout.h"  /* DS_FOOT_Y */
#include "home.h"       /* page_font: **support** */
#include "linebreak.h"
#include "platform.h"   /* PLAT_TARGET_FORMAT */
#include "shelfbuild.h"
#include "theme.h"
#include "ui.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* What the panel shows while a port loads, which can be a minute (Stardew
 * Valley's Mono), saved for plastron's splash --still, which launch.sh starts
 * to hold it once this process has let go of the display, with Zyper's bounce
 * loop drawn over it at the corner res/loading/loading.txt names. Without it
 * the panel was black for that minute, and a player who took that for a hang
 * pressed POWER.
 *
 * DESIGN.md 11.11, my pick from the loading lab (2026-11-04: "2 with
 * backdrop"): option 2's layout on option 3's backdrop. The cover large on
 * the left with the focus lift; a column of words on the right - a band in
 * the system's color, the system's name, the game's name, and a line that
 * says the wait is a start and not a hang - centered on one height; Zyper
 * under the column; and behind it all the cover itself, blurred to fill the
 * screen under the theme's ground. In units. */
#define PORT_LOADING "/tmp/zyperos_loading.raw"
/* The same screen with the line after a minute (portload.still_go_back):
 * splash writes it into its own buffer a minute in (SPLASH_LATER) */
#define PORT_LOADING_LATER "/tmp/zyperos_loading_later.raw"
/* The letters and the box splash draws the port's latest output with, at
 * the screen's foot (port_out_write, plastron's splash/src/portout.h) */
#define PORT_LOADING_OUT "/tmp/zyperos_loading_out"
/* The still's landscape picture on the panel, plat_save_screen's 640 x 480:
 * the pixels of a saved picture, which the letters are drawn at, not places
 * on the screen */
static const SDL_Point port_still = { 640, 480 };

/* Which line the next draw writes: the start's, or the one after a minute */
bool g_port_loading_later;
/* The last draw's output box and the line its capitals are centered on, in
 * units, for port_out_write */
/* The words that say which buttons to hold to go back, the MENU key's as
 * the handheld prints it (FN on the R36S): into one of a few buffers, as
 * a layout says the same words more than once */
static const char *load_hold(str_id id)
{
	static char buf[4][224];
	static int at;
	char *b = buf[at++ % 4];

	snprintf(b, sizeof buf[0], T(id), dev_menu_word(plat_profile()));
	return b;
}

static SDL_Rect g_load_out;
static int g_load_out_mid;

#define LOAD_COVER_AREA (368 * 512)  /* the cover's area, any shape (equal area) */
#define LOAD_COVER_CX   (272 + canvas_col_x())   /* ...centered here (the 4:3 column's) */
#define LOAD_COVER_CY   376
#define LOAD_MARGIN     40           /* the cover from the screen's edges and the column */
#define LOAD_COL_X      (536 + canvas_col_x())   /* the column of words, left aligned */
#define LOAD_COL_W      456
#define LOAD_MID        312          /* the block of words is centered on this */
#define LOAD_BAND_W     48           /* the system's band, DS_BAR high */
#define LOAD_GAP_BAND   20           /* the band to the system's capitals */
#define LOAD_GAP_SYS    28           /* the system's capitals to the name's */
#define LOAD_GAP_NAME   40           /* the name's last capitals to the line's */
#define LOAD_NAME_LINES 3
/* Each of the line's two sentences in up to two balanced lines: the one after
 * a minute says a first start can install for hours, and which buttons to
 * hold, both long in most languages. So a role holds up to four. */
#define LOAD_SAY_LINES  2
#define LOAD_LINES      (2 * LOAD_SAY_LINES)
#define LOAD_NAME_STEP  64           /* one line of the name to the next */
#define LOAD_SAY_STEP   48           /* and of the line under it */
#define LOAD_SAY_A      T(g_port_loading_later ? S_PORTLOAD_STILL : S_PORTLOAD_STARTING)
#define LOAD_SAY_B      (g_port_loading_later ? load_hold(S_PORTLOAD_GO_BACK) : T(S_PORTLOAD_A_MINUTE))
/* the two on one line */
#define LOAD_SAY_AB     (g_port_loading_later ? load_hold(S_PORTLOAD_STILL_GO_BACK) : T(S_PORTLOAD_STARTING_A_MINUTE))
/* Zyper's frame, where splash draws his loop: 120 x 116 panel pixels with its
 * top left at loading.txt's x 315 y 330, which is these units. Neither the
 * words nor the cover go in it: the block of words ends above it, centered
 * and, when that would reach it (a name in three lines over the line in
 * four), raised just clear (load_layout_make), and the cover ends 40 short of
 * the column, at 496. Only the backdrop is under him,
 * and the soft edge of the cover's lift where it reaches, a few levels at the
 * most. So splash must copy the still back under his frame before it draws
 * each one, and not fill it with the ground, which would show as a box on the
 * backdrop: that is plastron's, and comes with loading.txt's new corner. */
#define LOAD_ZYPER_X    (504 + canvas_col_x())
#define LOAD_ZYPER_Y    528
#define LOAD_ZYPER_W    192
#define LOAD_ZYPER_H    186

/* The port's output (1.0.6: a first start that installed for five hours
 * behind this screen showed no sign of it, and its player stopped it more
 * than once): the latest line its script and PortMaster print, which splash
 * draws as it comes (port_out_write). One line on the screen's foot, in
 * **support** **text-dim**, from the cover's left edge to the column's
 * right: its capitals centered on DS_FOOT_Y as every screen's foot, or just
 * under Zyper's frame when they would reach it. Its box is the font's whole
 * height, held to 4.5:1 for any letter in it as the words are. */
#define LOAD_OUT_INK    (theme()->text_dim)

/* The backdrop, option 3's: the cover a quarter larger than it takes to
 * cover the screen, blurred as the lab's CSS blur(40px) blurs it, under the
 * theme's **ground** from 70% at the top through 76% halfway to 90% at the
 * foot. Made on the CPU, small: the cover drawn into a target at BACK_SS
 * samples a texel, averaged to a texel a BACK_TEXEL units, blurred by
 * src/blur.c's three box passes (three of 5 texels, a Gaussian of 39 units)
 * with the scrim laid on, and drawn back over the screen by the texture's
 * linear filtering, which leaves nothing a blur this wide has in it. The
 * grid reads BACK_PAD texels past the screen on every side, as far as the
 * three boxes reach, so its edges are blurred from the cover there and not
 * from the nothing past the grid; the cover at a quarter more than fills the
 * screen always reaches that far. */
#define BACK_TEXEL 16
#define BACK_W     (ZYPEROS_SCREEN_W / BACK_TEXEL)   /* 64 x 48 over a 4:3 screen */
#define BACK_W_MAX (CANVAS_W_MAX / BACK_TEXEL)       /* the widest canvas's */
#define BACK_H     (ZYPEROS_SCREEN_H / BACK_TEXEL)
#define BACK_RAD   2
#define BACK_PAD   (3 * BACK_RAD)
#define BACK_GW    (BACK_W + 2 * BACK_PAD)
#define BACK_GW_MAX (BACK_W_MAX + 2 * BACK_PAD)
#define BACK_GH    (BACK_H + 2 * BACK_PAD)
#define BACK_SS    4
#define BACK_FILL  1.25f                             /* the lab's scale over a cover's fill */

typedef struct {
	float c[3][BACK_GW_MAX * BACK_GH];   /* red, green, blue, 0-255, BACK_GW apart */
} back_grid;

/* The cover, `tw` x `th`, as the backdrop's blurred grid; NULL when it cannot
 * be read back, and the screen is then the ground with no backdrop. */
static back_grid *back_read(app *a, SDL_Texture *cover, int tw, int th)
{
	const int sw = BACK_GW * BACK_SS, sh = BACK_GH * BACK_SS;
	const ds_rgb g0 = theme()->ground;
	const float ar = (float)tw / (float)th, k = (float)BACK_SS / BACK_TEXEL;
	float fw = (float)ZYPEROS_SCREEN_W, fh, line[BACK_GW_MAX > BACK_GH ? BACK_GW_MAX : BACK_GH];
	back_grid *g = malloc(sizeof *g);
	Uint8 *px = malloc((size_t)sw * sh * 4);
	SDL_Texture *t = NULL;
	bool ok = false;
	int x, y, c;

	if (!g || !px || !cover || tw <= 0 || th <= 0) goto out;
	if ((float)ZYPEROS_SCREEN_H * ar > fw) fw = (float)ZYPEROS_SCREEN_H * ar;
	fw *= BACK_FILL;
	fh = fw / ar;
	t = SDL_CreateTexture(a->r, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET, sw, sh);
	if (!t || SDL_SetRenderTarget(a->r, t) != 0) goto out;
	SDL_SetRenderDrawColor(a->r, g0.r, g0.g, g0.b, 255);
	SDL_RenderClear(a->r);
	SDL_RenderCopyF(a->r, cover, NULL, &(SDL_FRect){
		((float)(BACK_PAD * BACK_TEXEL) + ((float)ZYPEROS_SCREEN_W - fw) / 2.0f) * k,
		((float)(BACK_PAD * BACK_TEXEL) + ((float)ZYPEROS_SCREEN_H - fh) / 2.0f) * k,
		fw * k, fh * k });
	ok = SDL_RenderReadPixels(a->r, NULL, SDL_PIXELFORMAT_RGBA32, px, sw * 4) == 0;
	if (!ok) goto out;

	for (y = 0; y < BACK_GH; y++)
		for (x = 0; x < BACK_GW; x++)
			for (c = 0; c < 3; c++) {
				unsigned sum = 0;
				int i, j;

				for (j = 0; j < BACK_SS; j++)
					for (i = 0; i < BACK_SS; i++)
						sum += px[((size_t)(y * BACK_SS + j) * sw + x * BACK_SS + i) * 4 + c];
				g->c[c][y * BACK_GW + x] = (float)sum / (BACK_SS * BACK_SS);
			}
	for (c = 0; c < 3; c++) blur_box3(g->c[c], BACK_GW, BACK_GH, BACK_RAD, line);
out:
	/* Back to the screen whichever way this ends, and before `t` goes: a
	 * target that failed to be set may still be the renderer's, and SDL
	 * destroying the target sets NULL, which on the Pixel 2 is the panel and
	 * not the screen texture everything is drawn to. */
	plat_draw_to_screen();
	if (t) SDL_DestroyTexture(t);
	free(px);
	if (!ok) {
		fprintf(stderr, "port: no backdrop: %s\n", cover ? SDL_GetError() : "no cover");
		free(g);
		return NULL;
	}
	return g;
}

/* The scrim's opacity `y` units down, 0-255: the gradient, and never under
 * `floor`. */
static float back_scrim(float y, float floor)
{
	const float h = (float)ZYPEROS_SCREEN_H / 2.0f;
	float a = y < h ? 0.70f + 0.06f * (y / h) : 0.76f + 0.14f * ((y - h) / h);

	a *= 255.0f;
	return a < floor ? floor : a;
}

/* The backdrop with its scrim at `floor` and up, into `tex` (BACK_W x BACK_H,
 * streaming), and drawn over the whole screen; the plain ground for none. */
static void back_draw(app *a, const back_grid *g, SDL_Texture *tex, float floor)
{
	const ds_rgb g0 = theme()->ground;
	const float gc[3] = { g0.r, g0.g, g0.b };
	Uint32 px[BACK_W_MAX * BACK_H];
	int x, y, c;

	if (!g || !tex) {
		SDL_SetRenderDrawColor(a->r, g0.r, g0.g, g0.b, 255);
		SDL_RenderClear(a->r);
		return;
	}
	for (y = 0; y < BACK_H; y++) {
		const float s = back_scrim(((float)y + 0.5f) * BACK_TEXEL, floor) / 255.0f;

		for (x = 0; x < BACK_W; x++) {
			Uint32 v = 255u << 24;   /* opaque */

			for (c = 0; c < 3; c++) {
				float p = g->c[c][(y + BACK_PAD) * BACK_GW + x + BACK_PAD];
				int q = (int)(p + (gc[c] - p) * s + 0.5f);

				q = q < 0 ? 0 : (q > 255 ? 255 : q);
				v |= (Uint32)q << (16 - 8 * c);
			}
			px[y * BACK_W + x] = v;
		}
	}
	SDL_UpdateTexture(tex, NULL, px, BACK_W * 4);
	SDL_RenderCopy(a->r, tex, NULL, NULL);
}

/* WCAG 2's relative luminance of a byte of sRGB, a table made once. */
static float srgb_lin(Uint8 v)
{
	static float lut[256];
	static bool made;

	if (!made) {
		for (int i = 0; i < 256; i++) {
			float c = (float)i / 255.0f;

			lut[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
		}
		made = true;
	}
	return lut[v];
}

static float luminance(Uint8 r, Uint8 g, Uint8 b)
{
	return 0.2126f * srgb_lin(r) + 0.7152f * srgb_lin(g) + 0.0722f * srgb_lin(b);
}

static float contrast(float la, float lb)
{
	return la > lb ? (la + 0.05f) / (lb + 0.05f) : (lb + 0.05f) / (la + 0.05f);
}

/* The port loading screen's words and where they go: the cover's rect, the
 * band, and each role's lines with the top of their capitals. */
enum { LOAD_SYS, LOAD_NAME, LOAD_SAY, LOAD_ROLES };

/* What is held to a contrast over the backdrop, every pixel under it: the
 * three roles of words, owed DESIGN.md 3.2's 4.5:1 as text, which the scrim
 * rises for, and after them the band, owed 3:1 as a mark, which it does not:
 * a mark 48 by 6 is no reason to take away the backdrop, and the band's
 * color moves instead (load_band_fit). */
#define LOAD_BAND LOAD_ROLES
#define LOAD_HELD (LOAD_ROLES + 1)
/* How far the band's color may move toward **text**, in twentieths of the
 * way from the mark to it: step 0 is the mark as it is and step
 * LOAD_BAND_STEPS is text itself. */
#define LOAD_BAND_STEPS 20
static const float LOAD_OWED[LOAD_HELD] = { 4.5f, 4.5f, 4.5f, 3.0f };
static const char *const LOAD_HELD_NAME[LOAD_HELD] = {
	"text-dim (the system)", "text (the name)", "text-soft (the line)", "the band"
};
typedef struct {
	SDL_Rect cover;
	SDL_Rect band;
	SDL_Rect out;                    /* the output's box */
	int out_mid;                     /* ...its capitals centered on this */
	char line[LOAD_ROLES][LOAD_LINES][LB_LINE];
	int  lines[LOAD_ROLES];
	int  top[LOAD_ROLES];            /* the first line's capitals start here */
} load_layout;

static TTF_Font *load_out_font(void)
{
	return page_font(PAGE_META);
}

static TTF_Font *load_font(int role)
{
	return ui_font(role == LOAD_NAME ? UI_F_TITLE : UI_F_META);
}

static int load_step(int role)
{
	return role == LOAD_NAME ? LOAD_NAME_STEP : LOAD_SAY_STEP;
}

static SDL_Color load_color(int role)
{
	return role == LOAD_SYS ? UI_TEXT_DIM : role == LOAD_NAME ? UI_TEXT : UI_TEXT_SOFT;
}

/* Line `i` of `role` as ui_text draws it: the rect its texture covers. */
static SDL_Rect load_line_rect(const load_layout *L, int role, int i)
{
	TTF_Font *f = load_font(role);
	int top = L->top[role] + i * load_step(role);

	return (SDL_Rect){ LOAD_COL_X, ui_cap_y(f, top + ui_cap_height(f) / 2),
	                   ui_text_width(f, L->line[role][i]), TTF_FontHeight(f) };
}

/* One sentence of the line in up to LOAD_SAY_LINES balanced lines; how many */
static int load_sentence(TTF_Font *meta, const char *text, char lines[][LB_LINE])
{
	int n = ui_balance_lines(meta, text, LOAD_COL_W, LOAD_SAY_LINES, lines);

	if (n > 1) ui_fit_drawn(text);    /* drawn in lines, said whole to the host's check */
	if (n < 1) {
		ui_fit_text(meta, text, lines[0], LB_LINE, LOAD_COL_W);
		n = 1;
	}
	return n;
}

/* The layout for a game called `title` of system `s`, its cover `tw` x `th`.
 *
 * The cover takes the lab's area whatever its shape, as the shelf's
 * equal_area does, centered at (272, 376); one wider than about 1.07:1 is
 * held to 448 wide, 40 short of the column, so it never reaches the words
 * or Zyper's frame, and one taller than about 1:1.8 to 672 high, 40 inside
 * the screen. The block of words is centered on LOAD_MID by its capitals:
 * the band, the system's name (systems.cfg's, "Ports" for a port) in
 * **meta** **text-dim**, the game's name in **title** in up to three
 * balanced lines, and the line in **meta** **text-soft**, broken after
 * "Starting." when it does not fit the column. Nothing is cut that fits:
 * the name is cut only past three lines or in a word wider than the column
 * (ui_balance_lines), the rest only wider than the column (ui_fit_text). */
static void load_layout_make(load_layout *L, const system_cfg *s, const char *title,
                             int tw, int th)
{
	TTF_Font *meta = ui_font(UI_F_META), *big = ui_font(UI_F_TITLE);
	const float maxw = 2.0f * (LOAD_COL_X - LOAD_MARGIN - LOAD_COVER_CX);
	const float maxh = 2.0f * (LOAD_COVER_CY - LOAD_MARGIN);
	float ar = tw > 0 && th > 0 ? (float)tw / (float)th : 1.0f;
	float w = sqrtf(LOAD_COVER_AREA * ar), h = sqrtf(LOAD_COVER_AREA / ar);
	int cm = ui_cap_height(meta), ct = ui_cap_height(big), total, y;

	if (w > maxw) { h *= maxw / w; w = maxw; }
	if (h > maxh) { w *= maxh / h; h = maxh; }
	L->cover = (SDL_Rect){ (int)lroundf(LOAD_COVER_CX - w / 2.0f),
	                       (int)lroundf(LOAD_COVER_CY - h / 2.0f),
	                       (int)lroundf(w), (int)lroundf(h) };

	ui_fit_text(meta, s->name, L->line[LOAD_SYS][0], LB_LINE, LOAD_COL_W);
	L->lines[LOAD_SYS] = 1;
	L->lines[LOAD_NAME] = ui_balance_lines(big, title, LOAD_COL_W, LOAD_NAME_LINES,
	                                       L->line[LOAD_NAME]);
	if (L->lines[LOAD_NAME] < 1) {
		L->line[LOAD_NAME][0][0] = '\0';
		L->lines[LOAD_NAME] = 1;
	}
	if (ui_text_width(meta, LOAD_SAY_AB) <= LOAD_COL_W) {
		snprintf(L->line[LOAD_SAY][0], LB_LINE, "%s", LOAD_SAY_AB);
		L->lines[LOAD_SAY] = 1;
	} else {
		/* Each sentence in up to two balanced lines when it needs them
		 * (LOAD_SAY_LINES): after a minute, that a first start can install
		 * for hours, and which buttons to hold */
		int na = load_sentence(meta, LOAD_SAY_A, L->line[LOAD_SAY]);

		L->lines[LOAD_SAY] = na + load_sentence(meta, LOAD_SAY_B, &L->line[LOAD_SAY][na]);
	}

	total = DS_BAR + LOAD_GAP_BAND + cm + LOAD_GAP_SYS +
	        (L->lines[LOAD_NAME] - 1) * LOAD_NAME_STEP + ct + LOAD_GAP_NAME +
	        (L->lines[LOAD_SAY] - 1) * LOAD_SAY_STEP + cm;
	y = LOAD_MID - total / 2;
	L->band = (SDL_Rect){ LOAD_COL_X, y, LOAD_BAND_W, DS_BAR };
	y += DS_BAR + LOAD_GAP_BAND;
	L->top[LOAD_SYS] = y;
	y += cm + LOAD_GAP_SYS;
	L->top[LOAD_NAME] = y;
	y += (L->lines[LOAD_NAME] - 1) * LOAD_NAME_STEP + ct + LOAD_GAP_NAME;
	L->top[LOAD_SAY] = y;

	/* Centered, unless that reaches Zyper's frame: a name in three lines
	 * over the line in four (after a minute, in most languages) rises just
	 * clear of it. Nothing shorter moves. */
	{
		const SDL_Rect last = load_line_rect(L, LOAD_SAY, L->lines[LOAD_SAY] - 1);
		const int over = last.y + last.h - LOAD_ZYPER_Y;
		int r;

		if (over > 0) {
			L->band.y -= over;
			for (r = 0; r < LOAD_ROLES; r++) L->top[r] -= over;
		}
	}

	/* The output's line on the foot, under Zyper's frame (LOAD_OUT_INK) */
	{
		TTF_Font *f = load_out_font();
		const int cap = ui_cap_height(f), clear = LOAD_ZYPER_Y + LOAD_ZYPER_H;

		L->out_mid = DS_FOOT_Y;
		if (L->out_mid - cap / 2 < clear) L->out_mid = clear + (cap + 1) / 2;
		L->out = (SDL_Rect){ L->cover.x, ui_cap_y(f, L->out_mid),
		                     LOAD_COL_X + LOAD_COL_W - L->cover.x, TTF_FontHeight(f) };
	}
}

/* The lowest contrast luminance `lt` has with any pixel of `q`, in `px`, the
 * pixels of `box`; no lower than `worst`. */
static float load_worst_in(const Uint8 *px, const SDL_Rect *box, const SDL_Rect *q,
                           float lt, float worst)
{
	int x, y;

	for (y = q->y; y < q->y + q->h; y++)
		for (x = q->x; x < q->x + q->w; x++) {
			const Uint8 *p;
			float k;

			if (y < box->y || y >= box->y + box->h || x < box->x || x >= box->x + box->w)
				continue;
			p = px + ((size_t)(y - box->y) * box->w + (x - box->x)) * 4;
			k = contrast(lt, luminance(p[0], p[1], p[2]));
			if (k < worst) worst = k;
		}
	return worst;
}

/* How far the words would read on what is drawn under them now: for each
 * role, the lowest contrast its color has with any pixel its lines will
 * cover, read back from the frame before they are drawn. Into `worst`, one a
 * role; false when the frame cannot be read. */
static bool load_read_under(app *a, const load_layout *L, float worst[LOAD_ROLES])
{
	const SDL_Rect first = load_line_rect(L, LOAD_SYS, 0);
	const SDL_Rect last = load_line_rect(L, LOAD_SAY, L->lines[LOAD_SAY] - 1);
	const SDL_Rect box = { LOAD_COL_X, first.y, LOAD_COL_W, last.y + last.h - first.y };
	Uint8 *px = malloc((size_t)box.w * box.h * 4);
	int k, i;

	if (!px || SDL_RenderReadPixels(a->r, &box, SDL_PIXELFORMAT_RGBA32, px, box.w * 4) != 0) {
		free(px);
		return false;
	}
	for (k = 0; k < LOAD_ROLES; k++) {
		const SDL_Color c = load_color(k);
		const float lt = luminance(c.r, c.g, c.b);

		worst[k] = 21.0f;
		for (i = 0; i < L->lines[k]; i++) {
			const SDL_Rect q = load_line_rect(L, k, i);

			worst[k] = load_worst_in(px, &box, &q, lt, worst[k]);
		}
	}
	free(px);
	return true;
}

/* The lowest contrast the output's ink has with any pixel of its box, read
 * back from the frame: 0 when it cannot be read */
static float load_read_out(app *a, const load_layout *L)
{
	const ds_rgb c = LOAD_OUT_INK;
	Uint8 *px = malloc((size_t)L->out.w * L->out.h * 4);
	float worst = 0.0f;

	if (px && SDL_RenderReadPixels(a->r, &L->out, SDL_PIXELFORMAT_RGBA32, px, L->out.w * 4) == 0)
		worst = load_worst_in(px, &L->out, &L->out, luminance(c.r, c.g, c.b), 21.0f);
	free(px);
	return worst;
}

/* The band's color over what is drawn under it now: the system's mark,
 * `mark`, moved toward **text** a step of LOAD_BAND_STEPS at a time until it
 * has a mark's 3:1 against every pixel under the band, read back from the
 * frame, and at the most all the way to **text**. Toward text in both themes,
 * since text is what reads on each one's ground: the dark of Beard, the light
 * of Salt & Pepper. Its contrast into `worst` and the steps it took into
 * `moved`; `mark` as it is, and a `worst` of 0, when the frame cannot be
 * read. A mark that reads already does not move. */
static unsigned load_band_fit(app *a, const load_layout *L, unsigned mark, float *worst,
                              int *moved)
{
	const unsigned text = ui_rgb(theme()->text);
	Uint8 px[LOAD_BAND_W * DS_BAR * 4];
	unsigned c = mark;
	int n;

	*worst = 0.0f;
	*moved = 0;
	if (L->band.w * L->band.h * 4 > (int)sizeof px ||
	    SDL_RenderReadPixels(a->r, &L->band, SDL_PIXELFORMAT_RGBA32, px, L->band.w * 4) != 0)
		return mark;
	for (n = 0; n <= LOAD_BAND_STEPS; n++) {
		c = ui_mix(mark, text, (float)n / LOAD_BAND_STEPS);
		*worst = load_worst_in(px, &L->band, &L->band,
		                       luminance((Uint8)(c >> 16), (Uint8)(c >> 8), (Uint8)c), 21.0f);
		*moved = n;
		if (*worst >= LOAD_OWED[LOAD_BAND]) break;
	}
	return c;
}

/* The still, drawn and left on the screen: game `i` of the shelf under the
 * cursor, a port or a "run:" game of system `s`, lifted in that system's
 * color as its band is.
 *
 * The words keep 4.5:1 and the band 3:1 over any cover. The lab's scrim does
 * that for **text**, but at its 70% a white cover under Salt & Pepper's
 * ground leaves **text-dim** at 2.4:1 and a black one under Beard's at 2.5:1;
 * held to 4.5:1 there it needs 87% and 93%, which over most covers hides the
 * backdrop it is for. So the scrim keeps the lab's gradient and is raised
 * only as far as this cover's words need: the frame is drawn and read back
 * under each line before the words go on - the backdrop, its scrim, and the
 * cover's lift where it reaches them - and while any is short the scrim's
 * floor comes up a step and the frame is drawn again. Most covers need no
 * step; a white one under Salt & Pepper or a dark one under Beard about ten.
 * A frame that cannot be read back is drawn with the scrim whole, on the
 * plain ground. The band does not raise the scrim: where it is short its
 * color moves toward **text** until it reads (load_band_fit), which also
 * holds a system's color that is pale on the plain ground itself, as
 * Nintendo DS's silver is on Beard.
 *
 * True when it held: every one of them at what it is owed, read back and
 * not assumed, and neither the words nor the cover in Zyper's frame, which
 * the layout does not let happen (LOAD_ZYPER_X). Otherwise it says on stderr
 * which fell short and by how much, and --portload fails the shot. */
SDL_Texture *loading_cover(app *a, int i, int *tw, int *th, float *cb, bool *own)
{
	sysview *v = &a->view[a->sys_cursor];
	if (v->list.count <= 0 || i < 0 || i >= v->list.count) {
		const system_cfg *sc = &a->sys.systems[a->sys_cursor];
		char art[LIB_PATH * 3], stem[CFG_STR];
		SDL_Texture *cover = NULL;
		char *dot;

		*own = false;
		snprintf(stem, sizeof stem, "%s", sc->card);
		if ((dot = strrchr(stem, '.'))) *dot = '\0';
		if (stem[0]) {
			snprintf(art, sizeof art, "%s/system-icons/%s-still.png", P_ROOT, stem);
			cover = load_image(a->r, art, tw, th, cb);
		}
		if (!cover) {
			cover = ui_make_card(a->r, sc->name, sc->accent, tw, th);
			*cb = 1.0f;
		}
		*own = cover != NULL;
		return cover;
	}
	const char *title = v->list.items[i].title;
	int o = shelf_owner(a, a->sys_cursor, i);
	SDL_Texture *cover = game_get_tex(a, i, tw, th, cb);

	*own = false;
	/* The shelf's card when it has one for this theme, and otherwise one
	 * read or made now, as the shelf would with no worker: the shelf may not
	 * have drawn it yet, or holds the card of the theme that was. */
	if (!cover || tex_stale(cover)) {
		char art[LIB_PATH * 3], prev[LIB_PATH * 3];

		/* PortMaster's own cover in this theme, else the box art */
		if (!own_cover_path(a, o, &v->list.items[i], theme_index(), art, sizeof art))
			box_art_path(a->sys.systems[o].folder, v->list.items[i].name, art, sizeof art);
		preview_path(a, o, &v->list.items[i], prev, sizeof prev);
		cover = load_image(a->r, art, tw, th, cb);
		if (!cover) cover = load_image(a->r, prev, tw, th, cb);
		if (!cover) {
			cover = ui_make_card(a->r, title, a->sys.systems[o].accent, tw, th);
			*cb = 1.0f;
		}
		*own = cover != NULL;
	}
	/* As it is: the shelf's texture may be drawn faded elsewhere */
	if (cover) {
		SDL_SetTextureBlendMode(cover, SDL_BLENDMODE_BLEND);
		SDL_SetTextureAlphaMod(cover, 255);
		SDL_SetTextureColorMod(cover, 255, 255, 255);
	}
	return cover;
}

void *loading_backdrop_read(app *a, SDL_Texture *cover, int tw, int th)
{
	return back_read(a, cover, tw, th);
}

void loading_backdrop_draw(app *a, void *grid, float floor)
{
	SDL_Texture *tex = NULL;

	if (grid) {
		tex = SDL_CreateTexture(a->r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
		                        BACK_W, BACK_H);
		if (tex) {
			SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
			SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
		}
	}
	back_draw(a, grid, tex, floor);
	if (tex) SDL_DestroyTexture(tex);
}

float loading_scrim_at(float y, float floor) { return back_scrim(y, floor); }

float loading_worst(app *a, const SDL_Rect *q, SDL_Color c)
{
	Uint8 *px = q->w > 0 && q->h > 0 ? malloc((size_t)q->w * q->h * 4) : NULL;
	float worst = 0.0f;

	if (px && SDL_RenderReadPixels(a->r, q, SDL_PIXELFORMAT_RGBA32, px, q->w * 4) == 0)
		worst = load_worst_in(px, q, q, luminance(c.r, c.g, c.b), 21.0f);
	free(px);
	return worst;
}

bool port_loading_draw(app *a, const system_cfg *s, int i)
{
	sysview *v = &a->view[a->sys_cursor];
	const char *title = (v->list.count > 0 && i >= 0 && i < v->list.count)
	                  ? v->list.items[i].title : s->name;
	int tw = 0, th = 0, role, k, steps = 0;
	int moved = 0;
	float cb = 1.0f, floor = 0.0f, top, out = 0.0f;
	float worst[LOAD_HELD] = { 21.0f, 21.0f, 21.0f, 0.0f };
	SDL_Texture *cover, *tex = NULL;
	const unsigned mark = ui_sys_mark(s->accent);
	const SDL_Rect zyper = { LOAD_ZYPER_X, LOAD_ZYPER_Y, LOAD_ZYPER_W, LOAD_ZYPER_H };
	const Uint64 t0 = SDL_GetPerformanceCounter();
	unsigned band = mark;
	bool own = false, read = false, clear, held;
	back_grid *g;
	load_layout L;
	SDL_Rect lifted, last;

	cover = loading_cover(a, i, &tw, &th, &cb, &own);

	load_layout_make(&L, s, title, tw, th);
	last = load_line_rect(&L, LOAD_SAY, L.lines[LOAD_SAY] - 1);
	clear = !SDL_HasIntersection(&L.cover, &zyper) && last.y + last.h <= LOAD_ZYPER_Y;
	if (!clear) fprintf(stderr, "port: the loading screen reaches Zyper's frame\n");
	lifted = L.cover;
	lifted.h = (int)lroundf((float)L.cover.h * (cb > 0.0f ? cb : 1.0f));
	plat_draw_to_screen();
	g = back_read(a, cover, tw, th);
	if (g) {
		tex = SDL_CreateTexture(a->r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
		                        BACK_W, BACK_H);
		if (tex) {
			SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
			SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
		}
	}

	for (;;) {
		bool short_of = false, words_short = false;

		back_draw(a, g, tex, floor);
		ui_lift(a->r, &lifted, s->accent, UI_LIFT_FOCUS);
		if (cover) SDL_RenderCopy(a->r, cover, NULL, &L.cover);
		read = load_read_under(a, &L, worst) && (out = load_read_out(a, &L)) > 0.0f;
		for (k = 0; k < LOAD_ROLES; k++)
			if (!read || worst[k] < LOAD_OWED[k]) words_short = true;
		short_of = words_short || out < LOAD_OWED[LOAD_SAY];
		if (!short_of || !g || !tex || floor >= 255.0f) break;
		/* A step up from where the gradient is at the first line that is
		 * short: under that, a floor is not seen where it is short (the
		 * output's box alone, the foot's) */
		top = (float)(words_short ? load_line_rect(&L, LOAD_SYS, 0).y : L.out.y);
		if (floor < back_scrim(top, 0.0f)) floor = back_scrim(top, 0.0f);
		floor = !read || floor + 6.0f > 255.0f ? 255.0f : floor + 6.0f;
		steps++;
	}

	if (read) band = load_band_fit(a, &L, mark, &worst[LOAD_BAND], &moved);
	ui_round_rect(a->r, &L.band, DS_BAR / 2,
	              ui_col((ds_rgb){ (Uint8)(band >> 16), (Uint8)(band >> 8), (Uint8)band }, 255));
	for (role = 0; role < LOAD_ROLES; role++) {
		TTF_Font *f = load_font(role);

		for (k = 0; k < L.lines[role]; k++) {
			SDL_Rect q = load_line_rect(&L, role, k);

			ui_text(a->r, f, L.line[role][k], q.x, q.y, -1, load_color(role));
		}
	}
	held = read && clear;
	if (read) {
		fprintf(stderr, "port: loading screen in %.0f ms, the scrim from %d%% at the "
		        "top (%d steps up); at their least the words at %.2f:1 (text-dim), "
		        "%.2f:1 (text), %.2f:1 (text-soft), the band at %.2f:1 (%d/%d of the "
		        "way to text), the output's box at %.2f:1 (text-dim)\n",
		        (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 /
		        (double)SDL_GetPerformanceFrequency(),
		        (int)lroundf(back_scrim(0.0f, floor) * 100.0f / 255.0f), steps,
		        worst[LOAD_SYS], worst[LOAD_NAME], worst[LOAD_SAY], worst[LOAD_BAND],
		        moved, LOAD_BAND_STEPS, out);
		if (out < LOAD_OWED[LOAD_SAY]) {
			fprintf(stderr, "port: loading screen short: text-dim (the output's box) at "
			        "%.2f:1, owed %.1f:1\n", out, LOAD_OWED[LOAD_SAY]);
			held = false;
		}
		for (k = 0; k < LOAD_HELD; k++)
			if (worst[k] < LOAD_OWED[k]) {
				/* A contrast is never under 1:1, so a band at 0 was not
				 * measured: load_band_fit could not read its pixels. */
				if (k == LOAD_BAND && worst[k] <= 0.0f)
					fprintf(stderr, "port: loading screen short: the band could "
					        "not be read back, owed %.1f:1\n", LOAD_OWED[k]);
				else
					fprintf(stderr, "port: loading screen short: %s at %.2f:1, owed "
					        "%.1f:1%s\n", LOAD_HELD_NAME[k], worst[k], LOAD_OWED[k],
					        k == LOAD_BAND && moved == LOAD_BAND_STEPS
					        ? ", even moved all the way to text" : "");
				held = false;
			}
	} else {
		fprintf(stderr, "port: loading screen short: nothing could be read back, so "
		        "the scrim is whole and nothing was measured\n");
	}
	g_load_out = L.out;
	g_load_out_mid = L.out_mid;
	if (tex) SDL_DestroyTexture(tex);
	free(g);
	if (own) SDL_DestroyTexture(cover);
	return held;
}

static void put16(Uint8 *p, unsigned v)
{
	p[0] = (Uint8)v;
	p[1] = (Uint8)(v >> 8);
}

/* A growing buffer of bytes; `ok` false once one would not fit */
typedef struct {
	Uint8 *p;
	size_t n, cap;
	bool ok;
} out_bytes;

static void out_put(out_bytes *b, const void *src, size_t n)
{
	if (!b->ok) return;
	if (b->n + n > b->cap) {
		size_t cap = b->cap ? b->cap * 2 : 65536;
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

/* The letters, each splash may draw: printable ASCII, Latin-1 and the
 * ellipsis, in `f`, each cell `h` high, into `b` as portout.h reads them
 * after its header: the count, then each letter. Rendered by SDL_ttf as the
 * screen's words are, one letter at a time. */
static void out_letters(TTF_Font *f, int h, out_bytes *b)
{
	static const Uint32 ranges[][2] = { { 0x20, 0x7E }, { 0xA0, 0xFF }, { 0x2026, 0x2026 } };
	const SDL_Color white = { 255, 255, 255, 255 };
	Uint8 cell[10], *col = malloc(128);
	size_t r, at = b->n;
	int count = 0;

	out_put(b, "\0\0", 2);
	for (r = 0; col && b->ok && r < sizeof ranges / sizeof ranges[0]; r++)
		for (Uint32 cp = ranges[r][0]; b->ok && cp <= ranges[r][1]; cp++) {
			int minx, maxx, miny, maxy, adv, gy, gx;
			SDL_Surface *g0, *g;

			if (!TTF_GlyphIsProvided32(f, cp) ||
			    TTF_GlyphMetrics32(f, cp, &minx, &maxx, &miny, &maxy, &adv) != 0 ||
			    !(g0 = TTF_RenderGlyph32_Blended(f, cp, white)))
				continue;
			g = SDL_ConvertSurfaceFormat(g0, SDL_PIXELFORMAT_ARGB8888, 0);
			SDL_FreeSurface(g0);
			if (!g) continue;
			if (g->w > 128 || adv < 0 || adv > 128) {
				SDL_FreeSurface(g);
				continue;
			}
			cell[0] = (Uint8)cp;
			cell[1] = (Uint8)(cp >> 8);
			cell[2] = (Uint8)(cp >> 16);
			cell[3] = (Uint8)(cp >> 24);
			put16(cell + 4, (unsigned)adv);
			put16(cell + 6, (unsigned)(Uint16)(Sint16)(minx < 0 ? minx : 0));
			put16(cell + 8, (unsigned)g->w);
			out_put(b, cell, sizeof cell);
			for (gy = 0; gy < h; gy++) {
				const Uint32 *row = (const Uint32 *)((const Uint8 *)g->pixels + (size_t)gy * g->pitch);

				for (gx = 0; gx < g->w; gx++) col[gx] = gy < g->h ? (Uint8)(row[gx] >> 24) : 0;
				out_put(b, col, (size_t)g->w);
			}
			SDL_FreeSurface(g);
			count++;
		}
	if (!col) b->ok = false;
	free(col);
	if (b->ok) put16(b->p + at, (unsigned)count);
}

/* `b` into `path`, whole, then renamed into place */
static bool out_save(const char *path, const out_bytes *b)
{
	char tmp[LIB_PATH * 2];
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

/* The letters and the box splash draws the port's latest output with
 * (plastron's splash/src/portout.h has the file's layout and what splash
 * does with it): the last draw's output box at the still's panel size,
 * port_still's 640 x 480, its capitals on the same line; the ink,
 * **text-dim** of the theme that is on; and the letters (out_letters) in the
 * language's Regular face at **support**'s size on the panel (28 units, 18
 * pixels on the Pixel 2). Splash sets them side by side by their advances,
 * with no kerning.
 *
 * The letters are drawn once and kept on the card, PORT_OUT_LETTERS in the
 * handheld's .userdata folder, under a first line naming the face (its file,
 * size and time) and the size: SDL_ttf draws the 191 of them in 14 ms on an
 * M3, many times that on a Pixel 2, and a port's start is not to wait for it.
 * Each start after reads them back, and only the box and the ink are new.
 * False, and no file, when the face would not open or a file would not
 * write. */
#define PORT_OUT_LETTERS "portout-letters.bin"
bool port_out_write(const char *path)
{
	const float k = (float)port_still.x / (float)ZYPEROS_SCREEN_W;
	const int pt = (int)lroundf(DS_TYPE_SUPPORT * k);
	const ds_rgb ink = LOAD_OUT_INK;
	const Uint64 t0 = SDL_GetPerformanceCounter();
	char face[LIB_PATH * 2], key[LIB_PATH * 3], kept[LIB_PATH * 2];
	Uint8 head[24] = { 'Z', 'P', 'O', 'U' };
	out_bytes cache = { NULL, 0, 0, true }, out = { NULL, 0, 0, true };
	size_t kn, letters = 0;
	struct stat st;
	TTF_Font *f;
	int x0, x1, y, h;
	bool ok, made = false;
	FILE *c;

	unlink(path);
	if (!ui_regular_font_path(face, sizeof face)[0] || stat(face, &st) != 0 ||
	    !(f = ui_face_open(face, pt)))
		return false;
	h = TTF_FontHeight(f);
	x0 = (int)lroundf((float)g_load_out.x * k);
	x1 = (int)lroundf((float)(g_load_out.x + g_load_out.w) * k);
	y = ui_cap_y(f, (int)lroundf((float)g_load_out_mid * k));
	if (x0 < 0) x0 = 0;
	if (x1 > port_still.x) x1 = port_still.x;
	if (y + h > port_still.y) y = port_still.y - h;
	if (y < 0 || x1 <= x0 || h > 128) {
		ui_face_close(f);
		return false;
	}

	/* The letters kept, when they are this face's at this size */
	snprintf(key, sizeof key, "ZPOL 1 %d %d %lld %lld %s\n", pt, h, (long long)st.st_size,
	         (long long)st.st_mtime, face);
	kn = strlen(key);
	snprintf(kept, sizeof kept, "%s/%s", P_USERDATA, PORT_OUT_LETTERS);
	if ((c = fopen(kept, "rb"))) {
		Uint8 chunk[16384];
		size_t got;

		while ((got = fread(chunk, 1, sizeof chunk, c)) > 0 && cache.n < (1u << 20))
			out_put(&cache, chunk, got);
		fclose(c);
		if (cache.ok && cache.n > kn + 2 && !memcmp(cache.p, key, kn)) letters = kn;
	}
	if (!letters) {
		cache.n = 0;
		cache.ok = true;
		out_put(&cache, key, kn);
		out_letters(f, h, &cache);
		letters = kn;
		made = cache.ok;
		if (made && !out_save(kept, &cache))
			fprintf(stderr, "port: could not keep the output's letters in %s\n", kept);
	}
	ui_face_close(f);

	put16(head + 4, 1);
	put16(head + 6, (unsigned)port_still.x);
	put16(head + 8, (unsigned)port_still.y);
	put16(head + 10, (unsigned)x0);
	put16(head + 12, (unsigned)y);
	put16(head + 14, (unsigned)(x1 - x0));
	put16(head + 16, (unsigned)h);
	head[18] = ink.r;
	head[19] = ink.g;
	head[20] = ink.b;
	out_put(&out, head, sizeof head);
	if (cache.ok) out_put(&out, cache.p + letters, cache.n - letters);
	ok = cache.ok && out_save(path, &out);
	free(cache.p);
	free(out.p);
	if (!ok) return false;
	fprintf(stderr, "port: the output's letters for splash in %.0f ms (%s), its box %dx%d at %d,%d\n",
	        (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency(),
	        made ? "drawn and kept" : "the kept ones", x1 - x0, h, x0, y);
	return true;
}

/* The still for the game under the cursor, written for splash, and the same
 * with the line after a minute, for splash a minute in (1.0.6: a port that
 * hung under the still looked the same as one starting, and nothing said how
 * to leave). The later one first, so the screen ends on the start's. And the
 * letters splash draws the port's output with, where there is a still. */
void port_loading_screen(app *a, const system_cfg *s)
{
	bool held;

	unlink(PORT_LOADING_LATER);
	g_port_loading_later = true;
	port_loading_draw(a, s, a->view[a->sys_cursor].cursor);
	if (!plat_save_screen(PORT_LOADING_LATER)) unlink(PORT_LOADING_LATER);
	g_port_loading_later = false;
	port_loading_draw(a, s, a->view[a->sys_cursor].cursor);
	unlink(PORT_LOADING);
	held = plat_save_screen(PORT_LOADING);
	if (!held) plat_present();
	if (!held || !port_out_write(PORT_LOADING_OUT)) unlink(PORT_LOADING_OUT);
}
