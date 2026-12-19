/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Screen page (DESIGN.md 11.80): the panel's facts, the
 * backlight's steps, and test patterns on the whole screen. A shows the
 * pattern chosen; there Up/Down change it, Left/Right step the backlight
 * through its rungs, a line names both for a moment, and B leaves, the
 * backlight back at the step it had: a test, nothing kept. The frame time
 * is the patterns' own loop's, which draws every frame. */
#include "devtools_page.h"

#include "canvas.h"
#include "panel.h"
#include "uisound.h"
#include "zyperdraw.h"      /* idle_due */

#include <string.h>

static const char *const PATTERN[] = {
	"Color Bars", "Grey Ramp", "Checker", "Red", "Green", "Blue", "White", "Black", "Gradient", "Tearing",
};
#define SC_PATTERNS ((int)(sizeof PATTERN / sizeof PATTERN[0]))
/* The line naming the pattern and the step, over the pattern a moment */
#define SC_SAY_MS DS_MS_HOLD_SHORT

static struct {
	int      pattern;
	bool     start;
	float    frame_ms;     /* the patterns' loop's frame, smoothed; 0 not yet */
	int      fps10;        /* ...as frames a second, tenths */
} g_sc;

/* The backlight's rungs: how many the device's ladder has (its raw value
 * for each, plat_brightness_raw, -1 past the last), 0 where it says none */
static int rungs(void)
{
	int n = 0;

	while (n < 64 && plat_brightness_raw(n) >= 0) n++;
	return n;
}

/* Pattern `i` over `r`, the tearing bar at `bar` (0 to 1) of its way */
static void pattern_draw(SDL_Renderer *r, const SDL_Rect *q, int i, float bar)
{
	static const unsigned BARS[7] = { 0xc0c0c0, 0xc0c000, 0x00c0c0, 0x00c000, 0xc000c0, 0xc00000, 0x0000c0 };
	static const unsigned UNDER[7] = { 0x0000c0, 0x131313, 0xc000c0, 0x131313, 0x00c0c0, 0x131313, 0xc0c0c0 };
	int k;

#define FILL(rgb, x, y, w, h) do { \
		SDL_SetRenderDrawColor(r, (Uint8)((rgb) >> 16), (Uint8)((rgb) >> 8), (Uint8)(rgb), 255); \
		SDL_RenderFillRect(r, &(SDL_Rect){ (x), (y), (w), (h) }); \
	} while (0)
	switch (i) {
	case 0:   /* SMPTE's bars, and the row under them */
		for (k = 0; k < 7; k++) {
			const int x0 = q->x + q->w * k / 7, x1 = q->x + q->w * (k + 1) / 7;

			FILL(BARS[k], x0, q->y, x1 - x0, q->h * 3 / 4);
			FILL(UNDER[k], x0, q->y + q->h * 3 / 4, x1 - x0, q->h - q->h * 3 / 4);
		}
		break;
	case 1:   /* sixteen greys */
		for (k = 0; k < 16; k++) {
			const unsigned g = (unsigned)k * 17;
			const int x0 = q->x + q->w * k / 16, x1 = q->x + q->w * (k + 1) / 16;

			FILL(g << 16 | g << 8 | g, x0, q->y, x1 - x0, q->h);
		}
		break;
	case 2: {   /* one unit squares' worth of pixels: a cell of the grid */
		const int c = q->w > 600 ? DS_GRID : DS_GRID / 2;
		int x, y;

		FILL(0x000000, q->x, q->y, q->w, q->h);
		for (y = 0; y < q->h; y += c)
			for (x = (y / c) % 2 ? c : 0; x < q->w; x += 2 * c)
				FILL(0xffffff, q->x + x, q->y + y, c, c);
		break;
	}
	case 3: FILL(0xff0000, q->x, q->y, q->w, q->h); break;
	case 4: FILL(0x00ff00, q->x, q->y, q->w, q->h); break;
	case 5: FILL(0x0000ff, q->x, q->y, q->w, q->h); break;
	case 6: FILL(0xffffff, q->x, q->y, q->w, q->h); break;
	case 7: FILL(0x000000, q->x, q->y, q->w, q->h); break;
	case 8:   /* black to white over the top half, a colored ramp under it */
		for (k = 0; k < q->w; k += 2) {
			const float t = (float)k / (q->w - 1);
			const unsigned g = (unsigned)(t * 255.0f);
			const unsigned cr = (unsigned)(t < 0.5f ? t * 2 * 0x40 : 0x40 + (t - 0.5f) * 2 * (0xff - 0x40));
			const unsigned cg = (unsigned)(t < 0.5f ? 0x10 + t * 2 * (0x80 - 0x10) : 0x80 + (t - 0.5f) * 2 * (0xd0 - 0x80));
			const unsigned cb = (unsigned)(t < 0.5f ? 0x40 + t * 2 * (0xff - 0x40) : 0xff - (t - 0.5f) * 2 * (0xff - 0x60));

			FILL(g << 16 | g << 8 | g, q->x + k, q->y, 2, q->h / 2);
			FILL(cr << 16 | cg << 8 | cb, q->x + k, q->y + q->h / 2, 2, q->h - q->h / 2);
		}
		break;
	default: {   /* a white bar crossing black: a tear shows as its break */
		const int w = q->w > 600 ? 8 * DS_GRID : 3 * DS_GRID;

		FILL(0x000000, q->x, q->y, q->w, q->h);
		FILL(0xffffff, q->x + (int)(bar * (q->w - w)), q->y, w, q->h);
		break;
	}
	}
#undef FILL
}

static int rows_of(dt_row *rows, char (*v)[64])
{
	const device_profile *p = plat_profile();
	const int steps = rungs();
	int n = 0;

	rows[n++] = (dt_row){ "Pattern", PATTERN[g_sc.pattern], false };
	snprintf(v[n], 64, "%d x %d%s", p->screen.panel_w, p->screen.panel_h, p->screen.turn ? ", Turned" : "");
	rows[n] = (dt_row){ "Panel", v[n], false };
	n++;
	snprintf(v[n], 64, "%d x %d", canvas_w, CANVAS_H);
	rows[n] = (dt_row){ "Canvas", v[n], false };
	n++;
	if (steps) snprintf(v[n], 64, "Step %d of %d", plat_brightness_get() + 1, steps);
	else snprintf(v[n], 64, "Step %d", plat_brightness_get() + 1);
	rows[n] = (dt_row){ "Backlight", v[n], false };
	n++;
	if (g_sc.frame_ms > 0.0f) snprintf(v[n], 64, "%.1f ms \xc2\xb7 %d.%d fps", g_sc.frame_ms, g_sc.fps10 / 10, g_sc.fps10 % 10);
	else snprintf(v[n], 64, "On A, Measured");
	rows[n] = (dt_row){ "Frame", v[n], false };
	return n + 1;
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	SDL_Rect ro, rw, pic;
	dt_row rows[8];
	char v[8][64];
	const int n = rows_of(rows, v);
	int i;

	dt_split(r, DT_READOUT_W, 0, &ro, &rw);
	/* The pattern small at the rows' right (or the readout's, wide) */
	if (dt_wide(r)) pic = (SDL_Rect){ ro.x, ro.y, ro.w, ro.w * 3 / 4 };
	else {
		pic = (SDL_Rect){ r->x + r->w - 40 * DS_GRID, r->y + DS_GRID, 40 * DS_GRID, 30 * DS_GRID };
		rw.w -= 43 * DS_GRID;
	}
	pattern_draw(a->r, &pic, g_sc.pattern, 0.3f);
	ui_round_rect(a->r, &(SDL_Rect){ pic.x - 3, pic.y - 3, pic.w + 6, 3 }, 0, dt_col(t->edge));
	ui_round_rect(a->r, &(SDL_Rect){ pic.x - 3, pic.y + pic.h, pic.w + 6, 3 }, 0, dt_col(t->edge));
	ui_round_rect(a->r, &(SDL_Rect){ pic.x - 3, pic.y, 3, pic.h }, 0, dt_col(t->edge));
	ui_round_rect(a->r, &(SDL_Rect){ pic.x + pic.w, pic.y, 3, pic.h }, 0, dt_col(t->edge));
	for (i = 0; i < n && rw.y + (i + 1) * DT_ROW_H <= rw.y + rw.h; i++)
		dt_row_draw(a, rw.x, rw.y + i * DT_ROW_H, rw.w, &rows[i], i == 0);
	dt_foot(a, r, (key_hint[]){ { "A", "Show" }, { KEYHINT_LEFT_RIGHT, "Pattern" }, { "Y", "Snapshot" },
	                            { "L1/R1", "Page" }, { "B", "Back" } }, 5);
}

static void enter(void) { g_sc.start = false; }
static void leave(void) { g_sc.start = false; }

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (dir) {
		g_sc.pattern = (g_sc.pattern + dir + SC_PATTERNS) % SC_PATTERNS;
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
	}
	if (a->in.pressed[IN_UP] || a->in.pressed[IN_DOWN]) uisound_play(DS_SOUND_EDGE);
	if (a->in.pressed[IN_ACCEPT]) {
		uisound_play(DS_SOUND_ACCEPT);
		g_sc.start = true;
	}
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	dt_row rows[8];
	char v[8][64];
	const int n = rows_of(rows, v);
	int i, k = rungs();

	for (i = 0; i < n; i++) fprintf(f, "%s: %s\n", rows[i].l, rows[i].v);
	fprintf(f, "\nBacklight rungs (step, raw):\n");
	for (i = 0; i < k; i++) fprintf(f, "%d\t%d\n", i + 1, plat_brightness_raw(i));
}

static void line(char *out, size_t n)
{
	const device_profile *p = plat_profile();

	snprintf(out, n, "%d x %d", p->screen.panel_w, p->screen.panel_h);
}

static unsigned tick(unsigned now)
{
	(void)now;
	return (unsigned)g_sc.pattern * 4096u + (unsigned)g_sc.fps10;
}

static bool wants_run(void) { return g_sc.start; }

/* The pattern on the whole screen, drawn every frame, until B */
static bool run(app *a, int lv)
{
	const int was = plat_brightness_get(), steps = rungs();
	int level = was;
	unsigned said = plat_now_ms(), last = 0;
	float bar = 0.0f;
	bool power = false;

	(void)lv;
	g_sc.start = false;
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	fprintf(stderr, "devtools: screen: %s\n", PATTERN[g_sc.pattern]);
	while (!want_quit && a->running) {
		const unsigned now = plat_now_ms();
		int dir;

		plat_input_poll(&a->in);
		if (a->in.quit_requested) { a->running = false; break; }
		if (a->in.pressed[IN_POWER] || idle_due(a)) { power = true; break; }
		if (a->in.pressed[IN_BACK] || a->in.pressed[IN_MENU]) {
			uisound_play(DS_SOUND_BACK);
			break;
		}
		dir = a->in.pressed[IN_UP] ? -1 : (a->in.pressed[IN_DOWN] || a->in.pressed[IN_ACCEPT]) ? 1 : 0;
		if (dir) {
			g_sc.pattern = (g_sc.pattern + dir + SC_PATTERNS) % SC_PATTERNS;
			said = now;
			uisound_play(DS_SOUND_MOVE);
		}
		/* The backlight's steps, for this test alone */
		dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;
		if (dir && steps > 0) {
			const int to = level + dir;

			if (to < 0 || to >= steps) uisound_play(DS_SOUND_EDGE);
			else {
				level = to;
				plat_brightness_set(level);
				said = now;
				uisound_play(DS_SOUND_MOVE);
			}
		}
		if (last) {
			const float dt = (float)(now - last);

			g_sc.frame_ms = g_sc.frame_ms > 0.0f ? g_sc.frame_ms + (dt - g_sc.frame_ms) * 0.08f : dt;
			bar += dt / 1000.0f * 1.2f;
			while (bar > 1.0f) bar -= 1.0f;
		}
		last = now;
		pattern_draw(a->r, &(SDL_Rect){ 0, 0, ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H }, g_sc.pattern, bar);
		if (now - said < SC_SAY_MS) {
			TTF_Font *f = ui_font(UI_F_META);
			char text[96];
			int w, x, y = ZYPEROS_SCREEN_H - 3 * DT_ROW_H;

			snprintf(text, sizeof text, "%s \xc2\xb7 Step %d of %d \xc2\xb7 %.1f ms", PATTERN[g_sc.pattern],
			         level + 1, steps > 0 ? steps : level + 1, g_sc.frame_ms);
			w = ui_text_width(f, text) + 2 * DT_ROW_IN;
			x = (ZYPEROS_SCREEN_W - w) / 2;
			ui_round_rect(a->r, &(SDL_Rect){ x, y, w, DT_ROW_H }, DT_ROW_H / 2, dt_col(theme()->raised));
			ui_text(a->r, f, text, x + DT_ROW_IN, ui_cap_y(f, y + DT_ROW_H / 2), -1, dt_col(theme()->text));
		}
		plat_draw_osd(a->r);
		plat_present();
	}
	if (g_sc.frame_ms > 0.0f) g_sc.fps10 = (int)(10000.0f / g_sc.frame_ms + 0.5f);
	if (level != was) plat_brightness_set(was);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	return power;
}

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "screen") && strcmp(what, "screen-bars")) return false;
	g_sc.pattern = 0;
	if (!strcmp(what, "screen-bars")) {
		pattern_draw(a->r, &(SDL_Rect){ 0, 0, ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H }, 0, 0.0f);
		return true;
	}
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_screen_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = wants_run, .run = run, .shot = shot,
};
