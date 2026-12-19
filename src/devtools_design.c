/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Design System page (DESIGN.md 11.80): the tokens as this
 * handheld draws them (src/design.h), in four sections Left/Right go round:
 * the theme's colors with each one's contrast on the ground, the type's
 * sizes in its own font, the motion's times with A playing each, and every
 * Zyper the launcher has, in a gallery. The same tokens the web mock and
 * the site read (tools/designdef.py), so a color here is the one there. */
#include "devtools_page.h"

#include "devtools.h"
#include "ds/mark.h"         /* ds_more */
#include "panel.h"
#include "uisound.h"
#include "zyperdraw.h"
#include "zyperrig.h"

#include <SDL_image.h>
#include <math.h>
#include <string.h>

static const char *const SECTION[] = { "Colors", "Type", "Motion", "Zyper" };
#define DS_SECTIONS ((int)(sizeof SECTION / sizeof SECTION[0]))

static const struct { const char *name; int ms; } MOTION[] = {
	{ "press", DS_MS_PRESS }, { "quick", DS_MS_QUICK }, { "move", DS_MS_MOVE }, { "exit", DS_MS_EXIT },
	{ "turn", DS_MS_TURN }, { "spin", DS_MS_SPIN }, { "zyper-hop", DS_MS_ZYPER_HOP },
	{ "zyper-pop", DS_MS_ZYPER_POP }, { "hold-short", DS_MS_HOLD_SHORT }, { "dev-read", DS_MS_DEV_READ },
};
#define DS_MOTIONS ((int)(sizeof MOTION / sizeof MOTION[0]))

/* ---- Zyper's gallery ------------------------------------------------------------
 *
 * Every Zyper the launcher has (DESIGN.md 10), each in a cell of a grid on
 * the panel's surface, drawn as the place it is from draws him, live, with
 * the place under him. His head in each pose the screens give it
 * (src/zyper.h, zyperdraw.c), his whole body in Try It's poses
 * (zyperbody.c), and the two pictures on the card: the loading loop's
 * frames and About's photo. Up/Down scroll the rows. */
typedef enum { ZG_HEAD, ZG_BODY, ZG_LOOP, ZG_PHOTO } zg_kind;
enum { ZH_REST, ZH_SONG, ZH_LOWBATT, ZH_PIN, ZH_WRONG, ZH_OFF, ZH_CHARGE, ZH_BOOT, ZH_HELLO };
enum { ZB_STAND, ZB_WALK, ZB_RUN, ZB_JUMP, ZB_CRAWL, ZB_DOZE, ZB_SLEEP, ZB_WAKE, ZB_CAPE, ZB_FLY };

static const struct {
	const char *label;   /* where he is, short: the cell's line */
	zg_kind     kind;
	int         pose;
	const char *where;   /* ...and everywhere, for the snapshot */
} ZYPERS[] = {
	{ "Menus", ZG_HEAD, ZH_REST, "MENU's corner, the pages' tops, the empty home, System Update; still, an "
	  "achievement's notice. Breathing, blinking every 3 to 6 s" },
	{ "PIN Typed", ZG_HEAD, ZH_PIN, "The File Transfer page while a PIN is typed: his eyes shut "
	  "(res/web/zyper-shut.svg)" },
	{ "Wrong PIN", ZG_HEAD, ZH_WRONG, "The File Transfer page at a wrong PIN: looking away, -8 degrees, his "
	  "tongue in (res/web/zyper-wrong.svg)" },
	{ "New Song", ZG_HEAD, ZH_SONG, "The menu music's new song, getting hot, and MENU when something works: a hop "
	  "and a pant" },
	{ "Low Battery", ZG_HEAD, ZH_LOWBATT, "A battery too low to start, Storage's first walk, and MENU when "
	  "something fails: his head cocked 18 degrees, his tongue in" },
	{ "Power Off", ZG_HEAD, ZH_OFF, "The power-off: in from the left, his head straight and his tongue in, "
	  "then dimmed into the ground" },
	{ "Charging", ZG_HEAD, ZH_CHARGE, "Charging while off: asleep, his eyes and mouth shut, breathing slowly, "
	  "his z's going up" },
	{ "Boot", ZG_HEAD, ZH_BOOT, "The boot (plastron's splash, tools/genboot.py): woken by the name, then "
	  "panting three times a second and blinking" },
	{ "Tutorial", ZG_HEAD, ZH_HELLO, "The tutorial: his hello with his ears swinging, his bubble, and up from "
	  "the bottom edge for each step" },
	{ "Try It", ZG_BODY, ZB_STAND, "Try It (stick calibration), the hero: standing, wagging, panting" },
	{ "Try It \xc2\xb7 Walk", ZG_BODY, ZB_WALK, "Try It: a stick pushed a little" },
	{ "Try It \xc2\xb7 Run", ZG_BODY, ZB_RUN, "Try It: a stick pushed all the way" },
	{ "Try It \xc2\xb7 Jump", ZG_BODY, ZB_JUMP, "Try It: a stick pushed up" },
	{ "Try It \xc2\xb7 Crawl", ZG_BODY, ZB_CRAWL, "Try It: down and along, on his belly" },
	{ "Try It \xc2\xb7 Doze", ZG_BODY, ZB_DOZE, "Try It's secret: dozing off, his head on his paws" },
	{ "Try It \xc2\xb7 Sleep", ZG_BODY, ZB_SLEEP, "Try It's secret: curled up asleep, his z's going up" },
	{ "Try It \xc2\xb7 Wake", ZG_BODY, ZB_WAKE, "Try It's secret: waking, the play bow, a yawn, the stretch" },
	{ "Try It \xc2\xb7 Cape", ZG_BODY, ZB_CAPE, "Try It's secret: his cape, the accent you chose" },
	{ "Try It \xc2\xb7 Fly", ZG_BODY, ZB_FLY, "Try It's secret: flying in his cape" },
	{ "Loading", ZG_LOOP, 0, "A port's and a resume's loading loop: res/loading/zyper-00.png to -11.png, "
	  "12 frames a second" },
	{ "About", ZG_PHOTO, 0, "About, The Name: the photo of Zyper himself (res/zyper.png)" },
};
#define ZG_N ((int)(sizeof ZYPERS / sizeof ZYPERS[0]))
#define ZG_FRAMES 12
/* A cell no narrower than this: three across a 4:3 screen's page */
#define ZG_CELL_W (34 * DS_GRID)

static struct {
	int      sec, sel, top;
	unsigned played_at;      /* A's start of the motion chosen; 0 none */
	/* the gallery: each head's own rig (its blinks its own), when it
	 * opened, the hop's next, its first row in sight and its glide there */
	zr_rig   rig[ZG_N];
	unsigned t0, hop_at;
	int      row;
	float    from;           /* where the glide began, units down */
	unsigned moved_at;
	int      rows, vis;      /* its rows, and those a body shows */
	float    pitch;
	SDL_Texture *loop[ZG_FRAMES], *photo;
	bool     loaded;
} g_ds;

/* The theme's roles, in DESIGN.md's order */
static int roles(const ds_theme *t, const char **name, ds_rgb *rgb)
{
	int n = 0;

#define ROLE(f) do { name[n] = #f; rgb[n] = t->f; n++; } while (0)
	ROLE(ground); ROLE(surface); ROLE(raised); ROLE(edge); ROLE(track); ROLE(text); ROLE(text_soft);
	ROLE(text_dim); ROLE(accent); ROLE(on_accent); ROLE(accent_ink); ROLE(light); ROLE(favorite);
	ROLE(warning); ROLE(ink);
#undef ROLE
	return n;
}

static unsigned hex(ds_rgb c) { return (unsigned)c.r << 16 | (unsigned)c.g << 8 | c.b; }

static void colors_draw(app *a, const SDL_Rect *box)
{
	const ds_theme *t = theme();
	const char *name[20];
	ds_rgb rgb[20];
	dt_row rows[20];
	char v[20][40];
	const int n = roles(t, name, rgb), sw = 4 * DS_GRID;
	SDL_Rect list = { box->x + sw + 2 * DS_GRID, box->y, box->w - sw - 2 * DS_GRID, box->h };
	int i, top;

	for (i = 0; i < n; i++) {
		const int c = devtools_contrast(hex(rgb[i]), hex(t->ground));

		snprintf(v[i], sizeof v[i], "#%06X \xc2\xb7 %d.%d:1", hex(rgb[i]), c / 100, c % 100 / 10);
		rows[i] = (dt_row){ name[i], v[i], false };
	}
	top = dt_list(a, &list, rows, n, g_ds.sel, g_ds.top);
	g_ds.top = top;
	for (i = top; i < n && (i - top + 1) * DT_ROW_H <= list.h; i++) {
		const int y = list.y + (i - top) * DT_ROW_H + (DT_ROW_H - sw) / 2;

		ui_round_rect(a->r, &(SDL_Rect){ box->x, y, sw, sw }, DS_RADIUS_ROW, dt_col(t->edge));
		ui_round_rect(a->r, &(SDL_Rect){ box->x + 2, y + 2, sw - 4, sw - 4 }, DS_RADIUS_ROW, dt_col(rgb[i]));
	}
}

static void type_draw(app *a, const SDL_Rect *box)
{
	static const struct { ui_font_role role; const char *name; int size; } TYPE[] = {
		{ UI_F_TITLE, "title", DS_TYPE_TITLE }, { UI_F_LABEL, "label", DS_TYPE_LABEL },
		{ UI_F_MENU, "menu", DS_TYPE_MENU }, { UI_F_META, "meta", DS_TYPE_META },
	};
	const ds_theme *t = theme();
	int y = box->y, i;

	for (i = 0; i < (int)(sizeof TYPE / sizeof TYPE[0]); i++) {
		char line[48];
		const int h = ui_font_line(TYPE[i].role);

		if (y + h > box->y + box->h) break;
		snprintf(line, sizeof line, "%s \xc2\xb7 %d", TYPE[i].name, TYPE[i].size);
		ui_text(a->r, ui_font(TYPE[i].role), "Zyper 0123", box->x + DT_ROW_IN, ui_line_y(TYPE[i].role, y), -1,
		        dt_col(i == g_ds.sel ? t->text : t->text_soft));
		dt_line_draw(a, box->x + box->w - DT_ROW_IN, y + (h - ui_font_line(UI_F_META)) / 2, line, t->text_dim, 1);
		y += h + DS_GRID;
	}
}

static void motion_draw(app *a, const SDL_Rect *box, unsigned now)
{
	const ds_theme *t = theme();
	dt_row rows[DS_MOTIONS];
	char v[DS_MOTIONS][24];
	SDL_Rect list = *box;
	int i;

	list.h -= 5 * DS_GRID;
	for (i = 0; i < DS_MOTIONS; i++) {
		snprintf(v[i], sizeof v[i], "%d ms", MOTION[i].ms);
		rows[i] = (dt_row){ MOTION[i].name, v[i], false };
	}
	g_ds.top = dt_list(a, &list, rows, DS_MOTIONS, g_ds.sel, g_ds.top);
	/* the motion chosen, a dot across the track in its time, eased out */
	{
		const int y = box->y + box->h - 3 * DS_GRID, w = box->w - 2 * DT_ROW_IN, d = 3 * DS_GRID;
		float k = 0.0f;

		if (g_ds.played_at) {
			k = (float)(now - g_ds.played_at) / (float)MOTION[g_ds.sel].ms;
			if (k > 1.0f) k = 1.0f;
			k = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k);
		}
		ui_round_rect(a->r, &(SDL_Rect){ box->x + DT_ROW_IN, y + d / 2 - 2, w, 4 }, 2, dt_col(t->track));
		ui_round_rect(a->r, &(SDL_Rect){ box->x + DT_ROW_IN + (int)(k * (w - d)), y, d, d }, d / 2,
		              dt_col(t->accent_ink));
	}
}

/* A picture of the card's, else the repository's (a computer's shots) */
static SDL_Texture *picture(app *a, const char *rel)
{
	char path[1024];
	SDL_Texture *t;

	snprintf(path, sizeof path, "%s/%s", P_ROOT, rel);
	if (!(t = IMG_LoadTexture(a->r, path))) {
		snprintf(path, sizeof path, "res/%s", rel);
		t = IMG_LoadTexture(a->r, path);
	}
	if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
	return t;
}

static void pictures_load(app *a)
{
	int i;

	if (g_ds.loaded) return;
	g_ds.loaded = true;
	for (i = 0; i < ZG_FRAMES; i++) {
		char rel[64];

		snprintf(rel, sizeof rel, "loading/zyper-%02d.png", i);
		g_ds.loop[i] = picture(a, rel);
	}
	g_ds.photo = picture(a, "zyper.png");
}

static void pictures_free(void)
{
	int i;

	for (i = 0; i < ZG_FRAMES; i++) {
		if (g_ds.loop[i]) SDL_DestroyTexture(g_ds.loop[i]);
		g_ds.loop[i] = NULL;
	}
	if (g_ds.photo) SDL_DestroyTexture(g_ds.photo);
	g_ds.photo = NULL;
	g_ds.loaded = false;
}

/* A head's pose at `t` ms into the gallery, as its place poses him */
static zr_pose head_pose(int i, int pose, unsigned now, unsigned t)
{
	zr_pose p = zr_pose_at(&g_ds.rig[i], now);

	switch (pose) {
	case ZH_LOWBATT: p.tilt = 18.0f; p.tongue = 0.0f; break;
	case ZH_PIN: p.blink = 1.0f; break;
	case ZH_WRONG: p.tilt = -8.0f; p.tongue = 0.0f; break;
	case ZH_OFF: p.tilt = 0.0f; p.tongue = 0.0f; break;
	case ZH_CHARGE: {
		const float ph = (float)(t % DS_MS_ZYPER_SLEEP) / (float)DS_MS_ZYPER_SLEEP;

		p = (zr_pose){ ZYPER_TILT_DEG, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f };
		p.dy = -3.0f * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * ph));
		break;
	}
	case ZH_BOOT: {
		/* the loop's pant: the tongue a cell lower half of each beat,
		 * three beats a second */
		const float k = (float)(t % 333u) / 333.0f;

		p.pant = k < 0.5f ? 2.0f * k : 2.0f - 2.0f * k;
		break;
	}
	case ZH_HELLO: {
		/* the hello's ears, each tip out and back in zyper-ears, every
		 * two seconds */
		const float k = (float)(t % 2000u) / (float)DS_MS_ZYPER_EARS;

		p.ears = k < 1.0f ? 14.0f * sinf((float)M_PI * k) : 0.0f;
		break;
	}
	default: break;
	}
	return p;
}

/* Try It's hero at `t` ms into the gallery, in a pose of his */
static zy_body_pose body_pose(int pose, unsigned t)
{
	zy_body_pose p;

	memset(&p, 0, sizeof p);
	p.squash = 1.0f;
	switch (pose) {
	case ZB_STAND: p.wag = 1.0f; p.pant = 1.0f; break;
	case ZB_WALK: p.gait = ZY_BODY_WALK; p.phase = (float)t * 0.0045f; p.wag = 0.4f; break;
	case ZB_RUN: p.gait = ZY_BODY_RUN; p.phase = (float)t * 0.012f; p.pant = 1.0f; break;
	case ZB_JUMP: {
		/* a whole jump in a hop's time, then a breath on the ground */
		const unsigned k = t % 1200u;

		if (k < DS_MS_ZYPER_HOP) {
			const float u = (float)k / (float)DS_MS_ZYPER_HOP;

			p.air = true;
			p.jump_t = u;
			p.jy = 42.0f * 4.0f * u * (1.0f - u);
		} else if (k < DS_MS_ZYPER_HOP + DS_MS_PRESS) {
			p.squash = 0.94f;
		}
		p.wag = 1.0f;
		break;
	}
	case ZB_CRAWL: p.gait = ZY_BODY_WALK; p.duck = 1.0f; p.phase = (float)t * 0.006f; p.wag = 1.0f; break;
	case ZB_DOZE:
	case ZB_SLEEP: p.duck = 1.0f; break;
	case ZB_WAKE: p.pitch = 0.25f; p.ear = 0.4f; p.wag = 0.4f; break;
	case ZB_CAPE:
	case ZB_FLY: p.pitch = 0.35f; p.ear = 0.3f; p.wag = 1.0f; break;
	}
	return p;
}

/* A picture fitted whole in `w` x `h` about (cx, its foot at `foot`) */
static void picture_draw(app *a, SDL_Texture *t, float cx, float foot, float w, float h)
{
	int tw = 0, th = 0;
	float k;

	if (!t || SDL_QueryTexture(t, NULL, NULL, &tw, &th) || tw <= 0 || th <= 0) return;
	k = w / (float)tw < h / (float)th ? w / (float)tw : h / (float)th;
	SDL_RenderCopyF(a->r, t, NULL, &(SDL_FRect){ cx - tw * k / 2.0f, foot - th * k, tw * k, th * k });
}

/* The grid in the body: as many cells across as fit (three on a 4:3
 * screen), two rows in sight, a cell's picture over its line */
static void zg_grid(const SDL_Rect *box, int *cols, int *cw, int *ch)
{
	const int gx = 3 * DS_GRID, gy = 2 * DS_GRID;

	*cols = (box->w + gx) / (ZG_CELL_W + gx);
	if (*cols < 3) *cols = 3;
	*cw = (box->w - (*cols - 1) * gx) / *cols;
	g_ds.vis = 2;
	*ch = (box->h - (g_ds.vis - 1) * gy) / g_ds.vis;
	g_ds.rows = (ZG_N + *cols - 1) / *cols;
	g_ds.pitch = (float)(*ch + gy);
	if (g_ds.row > g_ds.rows - g_ds.vis) g_ds.row = g_ds.rows - g_ds.vis > 0 ? g_ds.rows - g_ds.vis : 0;
}

/* How far down the rows are now: on their way to the row asked for, in
 * **move**, eased **out** (the grid's window of rows, 11.47) */
static float zg_scroll(unsigned now)
{
	const float to = (float)g_ds.row * g_ds.pitch;
	float k;

	if (!g_ds.moved_at) return to;
	k = (float)(now - g_ds.moved_at) / (float)DS_MS_MOVE;
	if (k >= 1.0f) return to;
	return g_ds.from + (to - g_ds.from) * ds_out(k);
}

static void zyper_draw(app *a, const SDL_Rect *box, unsigned now)
{
	const ds_theme *t = theme();
	const unsigned since = now - g_ds.t0;
	const int line = ui_font_line(UI_F_META);
	int cols, cw, ch, i;
	float off;
	SDL_Rect clip, was;
	SDL_bool had;

	pictures_load(a);
	zg_grid(box, &cols, &cw, &ch);
	off = zg_scroll(now);
	/* the rows in sight, and a hop's room over the first: the gap a row
	 * has over it */
	clip = (SDL_Rect){ box->x - DS_GRID, box->y - 2 * DS_GRID, box->w + 2 * DS_GRID,
	                   g_ds.vis * ch + g_ds.vis * 2 * DS_GRID };
	had = SDL_RenderIsClipEnabled(a->r);
	if (had) {
		SDL_RenderGetClipRect(a->r, &was);
		SDL_IntersectRect(&clip, &was, &clip);
	}
	SDL_RenderSetClipRect(a->r, &clip);
	for (i = 0; i < ZG_N; i++) {
		const int col = i % cols, row = i / cols;
		const float x = (float)(box->x + col * (cw + 3 * DS_GRID)), y = (float)box->y + row * g_ds.pitch - off;
		/* his picture over his line, a grid step between: his feet (his
		 * chin) on the picture's foot */
		const float cx = x + cw / 2.0f, art = (float)(ch - line - DS_GRID), foot = y + art;

		if (y + ch < (float)clip.y || y > (float)(clip.y + clip.h)) continue;
		switch (ZYPERS[i].kind) {
		case ZG_HEAD: {
			/* as tall as a hop's room above him lets (the hop rises into
			 * the gap over his cell, never past it), and on the Pixel 2's
			 * finest cells (zy_grid: 2 pixels up to 80 units) */
			const float h = art - 2.0f * DS_GRID > 80.0f ? 80.0f : art - 2.0f * DS_GRID, cy = foot - h / 2.0f;
			const zr_pose p = head_pose(i, ZYPERS[i].pose, now, since);

			zyper_shadow_draw(a->r, cx, cy, h, p.tilt, 1.0f);
			draw_zyper_pose(a->r, cx, cy, h, &p, 0.0f, 255);
			break;
		}
		case ZG_BODY: {
			zy_body_pose p = body_pose(ZYPERS[i].pose, since);

			draw_zyper_body(a->r, &p, 1, cx, foot, 1.0f, now);
			break;
		}
		case ZG_LOOP:
			picture_draw(a, g_ds.loop[since * 12u / 1000u % ZG_FRAMES], cx, foot, cw - 2.0f * DS_GRID, art);
			break;
		case ZG_PHOTO:
			picture_draw(a, g_ds.photo, cx, foot, cw - 2.0f * DS_GRID, art);
			break;
		}
		dt_fits(ui_font(UI_F_META), ZYPERS[i].label, cw - 2 * DS_GRID);
		dt_line_room(a, (int)cx, (int)(y + art + DS_GRID), ZYPERS[i].label, t->text_soft, 0, cw - 2 * DS_GRID);
	}
	SDL_RenderSetClipRect(a->r, had ? &was : NULL);
	/* more above or below, as every list of a page marks it */
	if (off > 0.5f) ds_more(a->r, (float)(box->x + box->w / 2), (float)(box->y - DS_MORE_H - 2), true, dt_col(t->text_dim));
	if (g_ds.row + g_ds.vis < g_ds.rows)
		ds_more(a->r, (float)(box->x + box->w / 2), (float)(clip.y + clip.h + 2), false, dt_col(t->text_dim));
}

static int count(void)
{
	const char *name[20];
	ds_rgb rgb[20];

	switch (g_ds.sec) {
	case 0: return roles(theme(), name, rgb);
	case 1: return 4;
	case 2: return DS_MOTIONS;
	default: return ZG_N;
	}
}

static void body(app *a, const SDL_Rect *r)
{
	SDL_Rect box = { r->x, r->y + DT_ROW_H + DS_GRID, r->w, 0 };
	const unsigned now = plat_now_ms();

	box.h = dt_content_bottom(r) - box.y;
	dt_tabs(a, r->x + DT_ROW_IN, r->y, SECTION, DS_SECTIONS, g_ds.sec);
	switch (g_ds.sec) {
	case 0: colors_draw(a, &box); break;
	case 1: type_draw(a, &box); break;
	case 2: motion_draw(a, &box, now); break;
	default: zyper_draw(a, &box, now); break;
	}
	{
		/* A only where it does something: the motion's play */
		const key_hint all[] = { { "A", "Play" }, { KEYHINT_LEFT_RIGHT, "Section" }, { "Y", "Snapshot" },
		                         { "L1/R1", "Page" }, { "B", "Back" } };
		const int skip = g_ds.sec == 2 ? 0 : 1;

		dt_foot(a, r, all + skip, 5 - skip);
	}
}

static void enter(void)
{
	const unsigned now = plat_now_ms();
	int i;

	g_ds.sel = g_ds.top = 0;
	g_ds.played_at = 0;
	g_ds.row = 0;
	g_ds.moved_at = 0;
	g_ds.t0 = g_ds.hop_at = now;
	/* each head blinks on its own dice */
	for (i = 0; i < ZG_N; i++) zr_init(&g_ds.rig[i], now, 7u + (unsigned)i * 131u);
}

/* The pictures go with the page */
static void leave(void) { pictures_free(); }

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (dir) {
		g_ds.sec = (g_ds.sec + dir + DS_SECTIONS) % DS_SECTIONS;
		g_ds.sel = g_ds.top = 0;
		g_ds.played_at = 0;
		g_ds.row = 0;
		g_ds.moved_at = 0;
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
	}
	if (g_ds.sec == 3) {
		/* the gallery: a row at a time, gliding from where it is */
		const int dir = in_repeat(&a->in, IN_UP) ? -1 : in_repeat(&a->in, IN_DOWN) ? 1 : 0;
		const int most = g_ds.rows - g_ds.vis > 0 ? g_ds.rows - g_ds.vis : 0;

		if (dir) {
			const unsigned now = plat_now_ms();

			if (g_ds.row + dir < 0 || g_ds.row + dir > most) {
				uisound_play(DS_SOUND_EDGE);
			} else {
				g_ds.from = zg_scroll(now);
				g_ds.row += dir;
				g_ds.moved_at = now;
				uisound_play(DS_SOUND_MOVE);
			}
		}
	} else {
		if (in_repeat(&a->in, IN_UP)) g_ds.sel = list_step_heard(a, IN_UP, count(), g_ds.sel);
		if (in_repeat(&a->in, IN_DOWN)) g_ds.sel = list_step_heard(a, IN_DOWN, count(), g_ds.sel);
	}
	if (a->in.pressed[IN_ACCEPT]) {
		if (g_ds.sec == 2) {
			g_ds.played_at = plat_now_ms();
			uisound_play(DS_SOUND_ACCEPT);
		} else {
			uisound_play(DS_SOUND_DENY);
		}
	}
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	const ds_theme *t = theme();
	const char *name[20];
	ds_rgb rgb[20];
	const int n = roles(t, name, rgb);
	int i;

	fprintf(f, "Theme: %s\n", t->name);
	for (i = 0; i < n; i++) {
		const int c = devtools_contrast(hex(rgb[i]), hex(t->ground));

		fprintf(f, "%s\t#%06X\t%d.%02d:1 on ground\n", name[i], hex(rgb[i]), c / 100, c % 100);
	}
	fprintf(f, "\nType: title %d, label %d, menu %d, meta %d\n", DS_TYPE_TITLE, DS_TYPE_LABEL, DS_TYPE_MENU,
	        DS_TYPE_META);
	for (i = 0; i < DS_MOTIONS; i++) fprintf(f, "%s\t%d ms\n", MOTION[i].name, MOTION[i].ms);
	fprintf(f, "\nZyper, %d in the gallery:\n", ZG_N);
	for (i = 0; i < ZG_N; i++) fprintf(f, "%s\t%s\n", ZYPERS[i].label, ZYPERS[i].where);
}

static void line(char *out, size_t n)
{
	snprintf(out, n, "%s", theme()->name);
}

static unsigned tick(unsigned now)
{
	int i;

	if (g_ds.sec == 3) {
		for (i = 0; i < ZG_N; i++) zr_tick(&g_ds.rig[i], now);
		/* the new song's hop and pant, every two and a half seconds */
		if (now - g_ds.hop_at >= 2500u) {
			for (i = 0; i < ZG_N; i++)
				if (ZYPERS[i].kind == ZG_HEAD && ZYPERS[i].pose == ZH_SONG) zr_works(&g_ds.rig[i], now);
			g_ds.hop_at = now;
		}
	}
	if (g_ds.sec == 3 || (g_ds.played_at && now - g_ds.played_at < (unsigned)MOTION[g_ds.sel].ms + 50))
		redraw_at(now + 16);
	return (unsigned)(g_ds.sec * 64 + g_ds.sel) * 131u + (unsigned)g_ds.top + (unsigned)g_ds.row * 7u +
	       (g_ds.sec == 3 || g_ds.played_at ? now / 16 : 0);
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	int sec;

	/* the gallery at its last rows: the body poses and the pictures */
	if (!strcmp(what, "design-zyper-end")) {
		enter();
		g_ds.sec = 3;
		g_ds.row = ZG_N;
		dt_page_draw(a);
		return true;
	}

	for (sec = 0; sec < DS_SECTIONS; sec++) {
		char id[32];

		snprintf(id, sizeof id, sec ? "design-%s" : "design", sec ? SECTION[sec] : "");
		for (char *p = id; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p - 'A' + 'a');
		if (strcmp(what, id)) continue;
		enter();
		g_ds.sec = sec;
		dt_page_draw(a);
		return true;
	}
	return false;
}

const dt_page_ops devtools_design_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
