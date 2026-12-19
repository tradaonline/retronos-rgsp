/* SPDX-License-Identifier: GPL-3.0-only */
/* See ctltab_screen.h. */
#include "ctltab_screen.h"
#include "hotkeys_screen.h"

#include "rumble.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "clamp.h"
#include "controls.h"
#include "ds/hover.h"
#include "design.h"
#include "game_menu.h"
#include "home.h"
#include "i18n.h"
#include "keyhints.h"
#include "lstick.h"
#include "platform.h"
#include "remapstore.h"
#include "shots.h"
#include "stickcal_screen.h"
#include "uisound.h"
#include "tourdevice.h"
#include "tween.h"
#include "ui.h"

/* ---- the handheld's place and motion (the mock, 2026-11-13) ----------------
 *
 * Centered ctl-device-x (99) units in from the content's left edge, at
 * ctl-device-y (458) of the 1024 x 768 screen, as big and turned as its
 * model's tab pose says (td_model.h):
 * the Pixel 2's 3.15 units a millimetre, turned 10 degrees (the tutorial's
 * front pose), its left edge on the heading rule's left end and its halos
 * and rings ending at x 302 of the 335 where the focus fill starts; the
 * Brick as tall, so narrower. The panel is as tall as the screen allows on
 * every tab and page that has it (menu_style's side), so it stands at the
 * same place on all of them. */
/* Turned this far as the tab comes in, to the tab pose's turn in **turn** */
#define DEV_DEG_IN 40.0f
/* How far a tab's move takes it, the tab row's own (menu_tabs_draw's): in
 * with the rows, tab-move-in the press's way; out with the old tab's name,
 * tab-move-name the press's way */

/* Which screen sets the handheld's lights: the tab, a button's choices, or
 * Rumble's levels (which light no key, and buzz as the cursor moves) */
typedef enum { CS_TAB, CS_PICK, CS_RUMBLE } cs_mode;

/* The handheld's lean toward the keys the focused row lights (ct_lean):
 * degrees off the front pose, turned (off its tab pose's) and tilted back */
typedef struct { float yaw, pitch; } cs_lean;

static struct {
	/* The card as the tab shows it, read again when it changed */
	bool        stale;
	char        key[CFG_STR + LIB_PATH + 8];   /* tag, file and scope it was read for */
	ct_model    m;
	char        ext[16], label[64], core[CFG_STR];
	/* The rows last built, and whether since the tab was turned to; the
	 * lines of a quiet row too long for the column */
	ct_bufs     b;
	ct_row      ids[CT_MAX_ROWS];
	int         n;
	bool        fresh;
	char        lines[16][96];
	/* The row the cursor came onto (-1 none yet) and the table then: steps
	 * work from it (rm_set), and what differs from it lights */
	int         base_row;
	rm_table    base;
	/* Each key's light, and its press: from where it was, and when */
	tween       on[TD_KEYS];
	/* The lean: from where it was, to where it goes, and when, the turn
	 * and the tilt together, retargeted at each new row, never queued */
	cs_lean     lean_from, lean_to;
	unsigned    lean_t0;
	/* Keys on the back ledge and off it: lean_to's lean turns round to
	 * this, the back, and back again, from when the lean got there */
	bool        spin;
	cs_lean     lean_back;
	bool        snap;
	float       press_from[TD_KEYS];
	unsigned    press_t0[TD_KEYS];
	cs_mode     mode;
	int         pick_button;
	/* Rumble's levels: the one last felt (-1 none yet: the list opening
	 * is no step) and the system's share it is felt at */
	int         rumble_felt;
	int         rumble_share;
	/* A button's choices open or close over the tab: the handheld holds
	 * still over the panels' motion (MENU_SIDE_OVER) until a panel with it
	 * is at rest */
	bool        steady;
	td_keep     keep;
} g_cs = { .stale = true, .base_row = -1, .snap = true };

/* ---- the card ---------------------------------------------------------------- */

/* The rows' column: the in-game menu's content, less the handheld's */
static int column_w(const ctlscr_game *g)
{
	return (g->over && g->over->fixed_w > 0 ? g->over->fixed_w : menu_most_w()) - CTLSCR_SIDE_W;
}

/* Applies To's value for every game of the system: its name, or its home
 * label where the name does not fit beside Applies To in the rows' column
 * (measured with a gap wider than the panel's own, so it is never tight) */
static void label_of(const ctlscr_game *g, char *out, size_t n)
{
	TTF_Font *f = ui_font(UI_F_MENU);
	const int width = column_w(g);

	if (ui_text_width(f, T(S_GAMEMENU_APPLIES_TO)) + ui_font_line(UI_F_MENU) +
	    ui_text_width(f, g->s->name) <= width)
		snprintf(out, n, "%s", g->s->name);
	else
		snprintf(out, n, "%s", home_label(g->s->tag, g->s->name));
}

static bool scope_all(const ctlscr_game *g)
{
	return g->scope_all && *g->scope_all && !g->fixed_game;
}

/* The model for `g`, read from the card when it changed */
static void refresh(const ctlscr_game *g)
{
	ct_model *m = &g_cs.m;
	const char *file = g->file ? g->file : "";
	const char *dot = strrchr(file, '.');
	char key[sizeof g_cs.key];
	rm_table own;

	snprintf(key, sizeof key, "%s\t%s\t%d\t%d", g->s->tag, file, scope_all(g), g->fixed_game);
	if (!g_cs.stale && !strcmp(key, g_cs.key)) return;
	if (strcmp(key, g_cs.key)) g_cs.base_row = -1;
	snprintf(g_cs.key, sizeof g_cs.key, "%s", key);
	memset(m, 0, sizeof *m);
	snprintf(g_cs.ext, sizeof g_cs.ext, "%s", dot ? dot + 1 : "");
	label_of(g, g_cs.label, sizeof g_cs.label);
	m->tag = g->s->tag;
	m->ext = g_cs.ext;
	/* The core it runs on, its own or the shelf's: a button can be one
	 * core's work alone (the GBA's L2 and R2, mGBA's turbo) */
	if (!file[0] || !core_game_get(g->s, file, g_cs.core, sizeof g_cs.core))
		snprintf(g_cs.core, sizeof g_cs.core, "%s", g->s->core);
	m->core = g_cs.core;
	m->sys_label = g_cs.label;
	m->sys_name = g->s->name;
	m->map = g->s->map;
	m->scope_all = scope_all(g);
	m->fixed_game = g->fixed_game;
	/* A key of the game's that the system's table has come to equal is no
	 * buttons of its own any more: it goes, as a change that left it so
	 * would have taken it (rms_put) */
	if (file[0] && rms_game_tidy(g->s, file))
		fprintf(stderr, "controls: map.%s.%s equals the system's, deleted\n", g->s->tag, file);
	m->game_has_own = rms_game(g->s, file, &own);
	/* This Game's default is the system's table; All <System>'s ZyperOS's */
	if (m->scope_all) {
		rms_system(g->s, &m->cur);
		rms_default(g->s, &m->def);
	} else {
		m->cur = own;
		rms_system(g->s, &m->def);
	}
	rms_default(g->s, &m->zdef);
	m->held = ct_held_of(g->s->tag);
	m->stick_offered = rms_stick_offered(g->s);
	m->stick_on = rms_stick_get(g->s, file);
	m->stick_default = rms_stick_default(g->s);
	/* Left Stick as D-pad for the scope shown, on a system whose
	 * controllers had no stick and a handheld with a left stick: the
	 * system's under Applies To's system, else the game's; each falls back
	 * as src/lstick.h says */
	m->lstick_offered = lstick_offered(g->s, plat_profile());
	if (m->lstick_offered) {
		const char *lf = m->scope_all ? NULL : file;
		bool own;

		m->lstick_on = lstick_scope(g->s->tag, lf);
		m->lstick_own = lstick_own(g->s->tag, lf, &own);
	}
	m->pak = g->pak;
	/* The scope's level: the system's under Applies To's system, else the
	 * game's; each falls back as src/rumble.h says */
	if (g->rumble) {
		const char *rf = m->scope_all ? NULL : file;
		rumble_level own_level;

		m->rumble = rumble_level_name(rumble_scope(g->s->tag, rf));
		m->rumble_own = rumble_own(g->s->tag, rf, &own_level);
	}
	m->face_offered = ctl_letter_layout(g->s->tag, &m->letters);
	m->sticks = g->sticks ? stickcal_row_value() : NULL;
	m->sticks_calibrated = g->sticks && stickcal_row_calibrated();
	/* The N64's SELECT layer is its C buttons; the Dreamcast's stick rule
	 * (mode dpad) takes SELECT for its own d-pad while it is on */
	m->select_held_c = ct_select_held_c(&m->cur);
	m->select_held_dpad = !m->select_held_c && m->stick_on && !strcmp(g->s->stick, "dpad");
	if (g_cs.base_row < 0) g_cs.base = m->cur;
	m->base = g_cs.base;
	g_cs.stale = false;
}

/* The cursor on row `id`: a row it came onto starts from the table as it is */
static void track(int id)
{
	if (id == g_cs.base_row) return;
	g_cs.base_row = id;
	g_cs.base = g_cs.m.cur;
	g_cs.m.base = g_cs.base;
}

/* What the game is sent: the whole table, at once, while it is paused; it
 * plays with it from Continue */
static void send_map(const ctlscr_game *g)
{
	rm_table sent;
	char map[320];

	if (!g->running) return;
	rms_sent(g->s, g->file, rms_stick_get(g->s, g->file), &sent);
	rm_format(&sent, map, sizeof map);
	fprintf(stderr, "controls: map %s %s\n", g->s->tag, map);
	plat_resident_line("SETMAP\tmap=%s", map);
}

/* The motor's share for the game running, at once: its own level over its
 * system's over MENU's, times the system's share (src/rumble.h). No answer
 * to wait for. */
static void send_rumble(const ctlscr_game *g)
{
	const int pct = rumble_run_pct(g->s->rumble, rumble_scope(g->s->tag, g->file));

	if (!g->running) return;
	fprintf(stderr, "controls: rumble %s %d%%\n", g->s->tag, pct);
	plat_resident_line("SETRUMBLE\trumble=%d", pct);
}

/* A level for the scope shown: kept, sent, and felt once at what the game
 * will run at (its system's share too) */
static void put_rumble(const ctlscr_game *g, rumble_level l)
{
	rumble_put(g->s->tag, g_cs.m.scope_all ? NULL : g->file, l);
	send_rumble(g);
	plat_rumble_buzz((float)rumble_run_pct(g->s->rumble, l) / 100.0f, RUMBLE_BUZZ_MS);
	g_cs.stale = true;
}

/* The left stick as the d-pad for the game running, at once: its own over
 * its system's over the old MENU row's (src/lstick.h). No answer to wait
 * for, as SETRUMBLE has none. */
static void send_lstick(const ctlscr_game *g)
{
	const bool on = lstick_scope(g->s->tag, g->file);

	if (!g->running) return;
	fprintf(stderr, "controls: lstick %s %s\n", g->s->tag, on ? "dpad" : "off");
	plat_resident_line("SETLSTICK\tlstick=%s", on ? "dpad" : "off");
}

/* The map and, on a system with a stick, the stick after it: a button
 * given the stick, or taken from it, changes what an off stick is sent as
 * (rms_run_stick's keys) */
static void send_stick(const ctlscr_game *g, bool on);
static void send_all(const ctlscr_game *g)
{
	send_map(g);
	if (rms_stick_offered(g->s)) send_stick(g, rms_stick_get(g->s, g->file));
}

/* The stick as RUN would start it (rms_run_stick), at once; Diatom's STICK
 * answer is not waited for, and shows no pop-up (the row says it already:
 * plat_resident_set_stick) */
static void send_stick(const ctlscr_game *g, bool on)
{
	rm_table sent;
	char run[24];

	if (!g->running) return;
	rms_sent(g->s, g->file, on, &sent);
	rms_run_stick(g->s, on, rm_has_stick(&sent), run, sizeof run);
	fprintf(stderr, "controls: stick %s %s\n", g->s->tag, run[0] ? run : "off");
	plat_resident_set_stick(!strncmp(run, "stick=", 6) ? run + 6 : "off");
}

/* A table for the scope shown, kept and sent */
static void put(const ctlscr_game *g, const rm_table *t)
{
	rms_put(g->s, g_cs.m.scope_all ? NULL : g->file, t);
	send_all(g);
	g_cs.stale = true;
}

/* ---- the lights and presses ------------------------------------------------------ */

/* A key pressing: in over **press**, out over the next (DESIGN.md 8), from
 * wherever it was when a new press came */
static float press_at(int k, unsigned now)
{
	const unsigned el = now - g_cs.press_t0[k];

	if (!g_cs.press_t0[k]) return 0.0f;
	if (el < DS_MS_PRESS)
		return g_cs.press_from[k] + (1.0f - g_cs.press_from[k]) * ds_out((float)el / DS_MS_PRESS);
	if (el < 2 * DS_MS_PRESS) return 1.0f - ds_out((float)(el - DS_MS_PRESS) / DS_MS_PRESS);
	return 0.0f;
}

static void press(int k)
{
	const unsigned now = anim_now();

	if (k < 0 || k >= TD_KEYS) return;
	g_cs.press_from[k] = press_at(k, now);
	g_cs.press_t0[k] = now ? now : 1;
}

/* Where the lean rests at `now`: lean_to, or for keys on the back ledge
 * and off it, lean_to turning to the back and back again (td_swing) */
static cs_lean lean_rest(unsigned now)
{
	float k;

	if (!g_cs.spin) return g_cs.lean_to;
	k = td_swing((int)(now - g_cs.lean_t0) - DS_MS_TURN);
	return (cs_lean){ g_cs.lean_to.yaw + (g_cs.lean_back.yaw - g_cs.lean_to.yaw) * k,
	                  g_cs.lean_to.pitch + (g_cs.lean_back.pitch - g_cs.lean_to.pitch) * k };
}

/* The lean at `now`: the turn and the tilt eased together in **turn** */
static cs_lean lean_at(unsigned now)
{
	const unsigned el = now - g_cs.lean_t0;
	const cs_lean a = g_cs.lean_from, b = lean_rest(now);
	float k;

	if (!g_cs.lean_t0 || el >= DS_MS_TURN) return b;
	k = ds_turn((float)el / DS_MS_TURN);
	return (cs_lean){ a.yaw + (b.yaw - a.yaw) * k, a.pitch + (b.pitch - a.pitch) * k };
}

/* The lean heads for the pose `target`'s keys ask for, from where it is;
 * there at once, the first time */
static void lean_toward(unsigned target, unsigned now)
{
	const td_model *m = plat_profile()->model;
	cs_lean to, back;
	bool spin;

	ct_lean(m, target, &to.yaw, &to.pitch);
	spin = ct_spin(m, target, &back.yaw, &back.pitch);
	if (g_cs.snap) {
		g_cs.lean_from = g_cs.lean_to = to;
		g_cs.spin = spin;
		g_cs.lean_back = back;
		/* A spin counts its turns from here; still, nothing to turn */
		g_cs.lean_t0 = spin ? (now ? now : 1) : 0;
	} else if (to.yaw != g_cs.lean_to.yaw || to.pitch != g_cs.lean_to.pitch || spin != g_cs.spin) {
		g_cs.lean_from = lean_at(now);
		g_cs.lean_to = to;
		g_cs.spin = spin;
		g_cs.lean_back = back;
		g_cs.lean_t0 = now ? now : 1;
	}
}

/* The keys lit move to `target`, each in **quick** from where it is, the
 * old going out as the new come in; or there at once, the first time */
static void lights_to(unsigned target, unsigned now)
{
	int k;

	lean_toward(target, now);
	for (k = 0; k < TD_KEYS; k++) {
		const float to = target >> k & 1u ? 1.0f : 0.0f;

		if (g_cs.snap) tween_snap(&g_cs.on[k], to);
		else tween_to(&g_cs.on[k], to, DS_MS_QUICK, now);
	}
	g_cs.snap = false;
}

/* The tab's buttons as the launcher reads them, in its order (RM_*) */
static const in_button RM_IN[RM_BUTTONS] = {
	IN_ACCEPT, IN_BACK, IN_X, IN_Y, IN_L1, IN_R1, IN_L2, IN_R2, IN_START, IN_SELECT
};

/* The handheld's buttons held now, as keys of the drawing, each one that went
 * down this frame pressed on it: a button pressed on the tab lights itself,
 * so the drawing answers the hand (the Smart Pro kit's notes, 2026-11-24) */
static unsigned held_keys(const in_state *in)
{
	unsigned held = 0;
	int i;

	for (i = 0; i < RM_BUTTONS; i++) {
		const td_key k = ct_key_of(i);

		if (k >= TD_KEYS) continue;
		if (in->pressed[RM_IN[i]]) press(k);
		if (in->down[RM_IN[i]]) held |= 1u << k;
	}
	return held;
}

/* The keys the live screen's rows are about, false when they say nothing
 * now (another tab, or the tab before its rows were built): the buttons
 * held, while one is, and else the row under the cursor's */
static bool lights_of(const menu_side *at, const in_state *in, unsigned *target)
{
	unsigned held;

	switch (g_cs.mode) {
	case CS_PICK:
		*target = ct_lit(&g_cs.m, (ct_row)(CT_BUTTON + g_cs.pick_button));
		return true;
	case CS_RUMBLE:
		/* No key is the motor's; the level under the cursor is felt, once
		 * a move (the live screen's frame is the list's) */
		if (at->sel >= 0 && at->sel < RUMBLE_LEVELS && at->sel != g_cs.rumble_felt) {
			if (g_cs.rumble_felt >= 0)
				plat_rumble_buzz((float)rumble_run_pct(g_cs.rumble_share, (rumble_level)at->sel) / 100.0f,
				                 RUMBLE_BUZZ_MS);
			g_cs.rumble_felt = at->sel;
		}
		*target = 0;
		return true;
	default:
		if (at->tab_at >= 0 && at->tab_at != GT_CONTROLS) return false;
		if (!g_cs.fresh) return false;
		if ((held = held_keys(in)) != 0) {
			*target = held;
			return true;
		}
		if (at->sel < 0 || at->sel >= g_cs.n) {
			*target = 0;
			return true;
		}
		track(g_cs.ids[at->sel]);
		*target = ct_lit(&g_cs.m, g_cs.ids[at->sel]);
		return true;
	}
}

/* The handheld's pose for a frame of `at`, false for none (another tab, or
 * gone); whether it moves, in *moving */
static bool pose_of(const menu_side *at, td_pose *p, bool *moving)
{
	const td_model *m = plat_profile()->model;
	float dx = 0.0f, op = 1.0f, deg;
	cs_lean ln;
	int k;

	*moving = false;
	if (!m) return false;
	deg = m->tab.deg;
	if (g_cs.mode == CS_TAB && at->tab_at >= 0) {
		const unsigned el = at->now - at->tab_t0;
		const float mv = at->tab_t0 && el < DS_MS_MOVE ? ds_out((float)el / DS_MS_MOVE) : 1.0f;

		if (at->tab_at == GT_CONTROLS) {
			/* In with the rows, faded up, and turning to face front */
			dx = at->tab_dir * (float)DS_TAB_MOVE_IN * (1.0f - mv);
			op = mv;
			if (at->tab_t0 && at->tab_from != GT_CONTROLS && el < DS_MS_TURN) {
				deg = DEV_DEG_IN + (m->tab.deg - DEV_DEG_IN) * ds_turn((float)el / DS_MS_TURN);
				*moving = true;
			}
		} else if (at->tab_from == GT_CONTROLS && mv < 1.0f) {
			/* Out with the old tab's name, gone in two fifths of the move */
			dx = -at->tab_dir * (float)DS_TAB_MOVE_NAME * mv;
			op = fmaxf(0.0f, 1.0f - 2.5f * mv);
		} else {
			return false;
		}
		if (mv < 1.0f) *moving = true;
	}
	if (op <= 0.004f) return false;
	ln = lean_at(at->now);
	deg += ln.yaw;
	/* A spin turns on its own, held or not: drawn each frame, where a held
	 * pose is the kept texture again */
	if ((g_cs.lean_t0 && at->now - g_cs.lean_t0 < DS_MS_TURN) || g_cs.spin) *moving = true;
	/* Cleared whole, padding too, so two poses compare as bytes */
	memset(p, 0, sizeof *p);
	p->model = m;
	p->cx = (float)(at->content_x + DS_CTL_DEVICE_X) + dx;
	p->cy = (float)DS_CTL_DEVICE_Y;
	p->scale = m->tab.s;
	p->deg = deg;
	p->pitch = ln.pitch;
	p->op = op;
	for (k = 0; k < TD_KEYS; k++) {
		p->on[k] = tween_at(&g_cs.on[k], at->now);
		p->press[k] = press_at(k, at->now);
		if (tween_moving(&g_cs.on[k], at->now) || p->press[k] > 0.0f ||
		    (g_cs.press_t0[k] && at->now - g_cs.press_t0[k] < 2 * DS_MS_PRESS))
			*moving = true;
	}
	return true;
}

/* The kept texture's box for pose `p`: its model's keep_tab about the
 * handheld's middle, what a lit shoulder's halo, the d-pad's ring and the
 * faces' halos reach in every pose here and every frame between (the Pixel
 * 2's: x -124 to 124, y -174 to 154, the tab coming in on R2 at 52 degrees
 * the lowest). --handheld-box measures it (ctlscr_box_check). */
static SDL_Rect keep_box(const td_pose *p)
{
	const td_box b = p->model->keep_tab;

	return (SDL_Rect){ (int)floorf(p->cx) - b.l, (int)p->cy - b.t, b.w, b.h };
}

void ctlscr_side(app *a, const menu_side *at)
{
	const bool draw = at->stage == MENU_SIDE_REST ||
	                  (at->stage == MENU_SIDE_OVER) == g_cs.steady;
	unsigned target;
	bool moving;
	td_pose p;

	/* The live screen sets the lights, once a frame */
	if (at->live && at->stage != MENU_SIDE_OVER && lights_of(at, &a->in, &target))
		lights_to(target, at->now);
	/* ...and a panel with the handheld at rest ends a page's hold */
	if (at->live && at->stage == MENU_SIDE_REST) g_cs.steady = false;
	/* A device with no drawing of its own shows none: never another
	 * device's (the column stays empty until its own is drawn) */
	if (!plat_profile()->model) return;
	if (!draw || !pose_of(at, &p, &moving)) return;
	if (moving) redraw_now();
	g_cs.keep.box = keep_box(&p);
	/* Into its texture first, where the renderer keeps one, so the copy is
	 * clipped to the panel: a slide in from the left would show past it */
	td_make(a->r, &g_cs.keep, &p);
	SDL_RenderSetClipRect(a->r, &(SDL_Rect){ at->panel.x + UI_PANEL_BORDER, at->panel.y,
	                                         at->panel.w - 2 * UI_PANEL_BORDER, at->panel.h });
	td_draw(a->r, &g_cs.keep, &p);
	SDL_RenderSetClipRect(a->r, NULL);
}

int ctlscr_box_check(int *measured)
{
	/* What a row can light: each key alone, a side's shoulders together, the
	 * four faces, a face with a right shoulder, the d-pad with SELECT, a
	 * shoulder with a centre key, keys on both sides, nothing */
#define K(k) (1u << (k))
	static const unsigned LIT[] = {
		K(TD_DPAD), K(TD_A), K(TD_B), K(TD_X), K(TD_Y), K(TD_SELECT), K(TD_START),
		K(TD_L1), K(TD_R1), K(TD_L2), K(TD_R2), K(TD_L1) | K(TD_L2), K(TD_R1) | K(TD_R2),
		K(TD_A) | K(TD_B) | K(TD_X) | K(TD_Y), K(TD_A) | K(TD_R2), K(TD_B) | K(TD_R1),
		K(TD_DPAD) | K(TD_SELECT), K(TD_L1) | K(TD_SELECT), K(TD_R2) | K(TD_START),
		K(TD_L1) | K(TD_R1), K(TD_A) | K(TD_L1), 0 };
#undef K
	const int n = (int)(sizeof LIT / sizeof LIT[0]);
	const td_model *m = plat_profile()->model;
	SDL_FRect reach = { 0.0f, 0.0f, -1.0f, -1.0f };
	/* Where a spinning row can be as the next is focused: still, half way
	 * round, on its back, half way back */
	static const int PHASE[4] = { 0, DS_MS_HOLD_SPIN + DS_MS_SPIN / 2,
	                              DS_MS_HOLD_SPIN + DS_MS_SPIN + DS_MS_HOLD_SPIN / 2,
	                              2 * DS_MS_HOLD_SPIN + DS_MS_SPIN + DS_MS_SPIN / 2 };
	menu_side at;
	td_pose p;
	bool moving;
	char what[112];
	float yaw, pitch;
	int a, b, ph, ms, dir, bad = 0;

	*measured = 0;
	if (!m) return 0;
	memset(&at, 0, sizeof at);
	at.tab_at = GT_CONTROLS;
	at.content_x = 80;
	/* From each row's pose to each other's, every frame of the turn, the
	 * old keys going out and the new coming in as they do; from a row
	 * whose keys spin (ct_spin), from wherever it was in its turns */
	for (a = 0; a < n; a++)
		for (b = 0; b < n; b++)
			for (ph = 0; ph < (ct_spin(m, LIT[a], &yaw, &pitch) ? 4 : 1); ph++) {
				const unsigned t1 = 1000u + DS_MS_TURN + (unsigned)PHASE[ph];

				ctlscr_open();
				lights_to(LIT[a], 1000);
				lights_to(LIT[b], t1);
				for (ms = 0; ms <= DS_MS_TURN; ms += 10) {
					at.now = t1 + (unsigned)ms;
					if (!pose_of(&at, &p, &moving)) continue;
					snprintf(what, sizeof what, "the Controls tab, keys %#x (phase %d) to %#x at %d ms",
					         LIT[a], ph, LIT[b], ms);
					bad += !td_box_holds(what, &p, keep_box(&p), &reach);
					(*measured)++;
				}
			}
	/* A whole round of each row's spin */
	for (a = 0; a < n; a++) {
		if (!ct_spin(m, LIT[a], &yaw, &pitch)) continue;
		ctlscr_open();
		lights_to(LIT[a], 1000);
		for (ms = 0; ms <= DS_MS_TURN + 2 * (DS_MS_HOLD_SPIN + DS_MS_SPIN); ms += 20) {
			at.now = 1000u + (unsigned)ms;
			if (!pose_of(&at, &p, &moving)) continue;
			snprintf(what, sizeof what, "the Controls tab, keys %#x spinning at %d ms", LIT[a], ms);
			bad += !td_box_holds(what, &p, keep_box(&p), &reach);
			(*measured)++;
		}
	}
	/* Coming in with the rows, either way, on each */
	for (a = 0; a < n; a++)
		for (dir = -1; dir <= 1; dir += 2) {
			ctlscr_open();
			lights_to(LIT[a], 1000);
			at.tab_t0 = 1000;
			at.tab_from = GT_DISPLAY;
			at.tab_dir = dir;
			for (ms = 0; ms <= DS_MS_TURN; ms += 10) {
				at.now = 1000u + (unsigned)ms;
				if (!pose_of(&at, &p, &moving)) continue;
				snprintf(what, sizeof what, "the Controls tab coming in on keys %#x at %d ms", LIT[a], ms);
				bad += !td_box_holds(what, &p, keep_box(&p), &reach);
				(*measured)++;
			}
		}
	ctlscr_open();
	fprintf(stderr, "handheld-box: the Controls tab's reaches x %.1f to %.1f, y %.1f to %.1f of its %d x %d box\n",
	        reach.x, reach.x + reach.w, reach.y, reach.y + reach.h, m->keep_tab.w, m->keep_tab.h);
	return bad;
}

/* ---- the tab's rows and keys ------------------------------------------------------ */

void ctlscr_open(void)
{
	int k;

	g_cs.stale = true;
	g_cs.snap = true;
	g_cs.fresh = false;
	g_cs.base_row = -1;
	g_cs.mode = CS_TAB;
	g_cs.steady = false;
	g_cs.lean_from = g_cs.lean_to = (cs_lean){ 0.0f, 0.0f };
	g_cs.lean_t0 = 0;
	g_cs.spin = false;
	for (k = 0; k < TD_KEYS; k++) g_cs.press_t0[k] = 0;
}

void ctlscr_enter(void)
{
	g_cs.stale = true;
	g_cs.snap = true;
	g_cs.fresh = false;
}

void ctlscr_close(void)
{
	td_keep_free(&g_cs.keep);
}

void ctlscr_changed(void)
{
	g_cs.stale = true;
}

/* `src` on lines no wider than `w` in the menu's font, broken at a space,
 * or between two characters where a word is wider than the line (Chinese
 * and Japanese have no spaces); what is left after `max` - 1 on the last.
 * The count. */
static int wrap_lines(const char *src, int w, char (*out)[96], int max)
{
	TTF_Font *f = ui_font(UI_F_MENU);
	int n = 0;

	while (*src && n < max) {
		char buf[96];
		int i, take = 0, fit = 0;

		while (*src == ' ') src++;
		if (!*src) break;
		for (i = 1; src[i - 1] && i < (int)sizeof buf; i++) {
			if (((unsigned char)src[i] & 0xC0) == 0x80) continue;
			memcpy(buf, src, (size_t)i);
			buf[i] = '\0';
			if (ui_text_width(f, buf) > w) break;
			fit = i;
			if (src[i] == ' ' || src[i] == '\0') take = i;
		}
		if (!take) take = fit;
		if (n == max - 1 || !take) take = (int)strlen(src);
		if (take >= (int)sizeof out[n]) take = (int)sizeof out[n] - 1;
		memcpy(out[n], src, (size_t)take);
		out[n][take] = '\0';
		n++;
		src += take;
	}
	return n;
}

int ctlscr_rows(app *a, const ctlscr_game *g, menu_row *rows, unsigned *vcol,
                unsigned char *sound, int *ids)
{
	menu_row made[CT_MAX_ROWS];
	ct_row id0[CT_MAX_ROWS];
	unsigned vc0[CT_MAX_ROWS];
	TTF_Font *f = ui_font(UI_F_MENU);
	const int col = column_w(g);
	int n0, n = 0, used = 0, i, k;

	(void)a;
	refresh(g);
	n0 = ct_rows(&g_cs.m, id0, made, vc0, &g_cs.b);
	/* A quiet row too long for the column - the note, a warning - on lines
	 * of its own, left as a paragraph's are, rather than sliding */
	for (i = 0; i < n0; i++) {
		const bool quiet = id0[i] == CT_OWN_NOTE || (id0[i] >= CT_WARN && id0[i] < CT_RESET);

		if (quiet && used < 15 && n0 - i + n + 2 <= CT_MAX_ROWS &&
		    ui_text_width(f, made[i].label) > col) {
			const int lines = wrap_lines(made[i].label, col, &g_cs.lines[used],
			                             16 - used < 3 ? 16 - used : 3);

			for (k = 0; k < lines; k++, n++) {
				rows[n] = MENU_BODY(g_cs.lines[used + k]);
				g_cs.ids[n] = id0[i];
				vcol[n] = 0;
			}
			used += lines;
			continue;
		}
		rows[n] = made[i];
		g_cs.ids[n] = id0[i];
		vcol[n] = vc0[i];
		n++;
	}
	for (i = 0; i < n; i++) {
		const ct_row id = g_cs.ids[i];

		/* Left and right step a value round on every row that has one */
		if (sound) sound[i] = rows[i].live && (id == CT_SCOPE || id == CT_STICK || id == CT_LSTICK ||
		                                       id == CT_PAK || id == CT_FACE || ct_button_of(id) >= 0)
		                      ? MENU_SND_RING : 0;
		if (ids) ids[i] = id;
	}
	g_cs.n = n;
	g_cs.fresh = true;
	return n;
}

/* The pages this tab opens are drawn over the in-game menu's backdrop with
 * its power rule: their own context carries the menu's */
typedef struct {
	const ctlscr_game *g;
	int                button;
	ct_pick_bufs       b;
	/* the button's choices (ct_choices), as its list shows them */
	rm_choice          ch[32];
	int                nch;
	/* the cursor in the list (menu_style.sel_out), and its foot's lines */
	int                sel;
	char               line[2][192];
	ds_hover_run       run;     /* a button's choices: what the cursor shows */
} cs_ctx;

/* A button's choices: the handheld beside the list lights the button and
 * the one whose job it would swap with (ct_lit: what differs from the table
 * as it was), as the choice under the cursor would make it (src/ds/
 * hover.h); in memory, put and sent to the game only as A takes one. The
 * list's tick stays on the job kept. */
static rm_table g_pick_kept;

/* The model with the table kept: what the list, its foot and Y read,
 * whatever the cursor shows */
static ct_model pick_kept_model(void)
{
	ct_model km = g_cs.m;

	km.cur = g_pick_kept;
	return km;
}

/* The hover's ctx is the list's (cs_ctx) */
static void pick_show(void *ctx, int k)
{
	cs_ctx *c = ctx;

	if (k < 0 || k >= c->nch) return;
	g_cs.m.cur = g_pick_kept;
	ct_pick(&g_cs.m, c->button, c->ch[k]);
}

static void pick_undo(void *ctx, int kept)
{
	(void)ctx; (void)kept;
	g_cs.m.cur = g_pick_kept;
}

static const ds_hover PICK_HOVER = { .show = pick_show, .undo = pick_undo };

/* The choices and their rows, the tick on the job kept whatever the cursor
 * shows */
static int pick_rows_kept(cs_ctx *c, menu_row *rows, int *sel)
{
	ct_model km = pick_kept_model();

	c->nch = ct_choices(&km, c->button, c->ch, 32);
	return ct_pick_rows(&km, c->button, c->ch, c->nch, rows, &c->b, sel);
}

static void cs_backdrop(app *a, void *ctx, float k)
{
	const ctlscr_game *g = ((cs_ctx *)ctx)->g;

	if (g->over && g->over->backdrop) g->over->backdrop(a, g->ctx, k);
}

static menu_result cs_power(app *a, void *ctx)
{
	const ctlscr_game *g = ((cs_ctx *)ctx)->g;

	return g->over && g->over->on_power ? g->over->on_power(a, g->ctx) : MENU_DONE;
}

/* The in-game menu's look for a page this tab opens, with the handheld */
static menu_style cs_style(const ctlscr_game *g, bool side)
{
	menu_style st;

	memset(&st, 0, sizeof st);
	if (g->over) {
		st.fixed_w = g->over->fixed_w;
		st.accent = g->over->accent;
		st.follow_tint = g->over->follow_tint;
	}
	st.backdrop = cs_backdrop;
	st.on_power = cs_power;
	if (side) {
		st.side = ctlscr_side;
		st.side_w = CTLSCR_SIDE_W;
	}
	return st;
}

/* After a button's choices: the handheld holds still while they leave,
 * unless MENU is closing every screen */
static void back_to_tab(void)
{
	g_cs.mode = CS_TAB;
	g_cs.steady = !menu_closing();
	g_cs.stale = true;
}

/* The list's foot, under a rule: what the choice under the cursor does in
 * two lines, and its keys - "A Swap" and "Y Both" on a choice another button
 * gives, "A Take" on any other (issue #305; my pick in the Controls lab,
 * 2026-11-19) - kept still under the choices (pin_foot) */
static int pick_foot(cs_ctx *c, menu_row *rows, int n, int max, int sel)
{
	const ct_model km = pick_kept_model();
	const rm_choice ch = sel >= 0 && sel < c->nch ? c->ch[sel] : km.cur.b[c->button];
	const bool both = ct_can_share(&km, c->button, ch);

	if (n + 4 > max) return n;
	ct_pick_lines(&km, c->button, ch, c->line[0], sizeof c->line[0], c->line[1], sizeof c->line[1]);
	rows[n++] = MENU_RULE;
	rows[n++] = MENU_NOTE(c->line[0]);
	rows[n++] = MENU_NOTE(c->line[1]);
	rows[n++] = MENU_NOTE(both ? keyhints_legend((key_hint[]){ { "A", T(S_CONTROLS_KEY_SWAP) },
	                                                           { "Y", T(S_CONTROLS_KEY_BOTH) } }, 2)
	                           : keyhints_legend((key_hint[]){ { "A", T(S_CONTROLS_KEY_TAKE) } }, 1));
	return n;
}

static int pick_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	cs_ctx *c = ctx;
	int sel, n;

	refresh(c->g);
	n = pick_rows_kept(c, rows, &sel);
	if (n > max) n = max;
	*heading = c->b.head;
	return pick_foot(c, rows, n, max, c->sel >= 0 ? c->sel : sel);
}

/* A on a choice takes it and goes back: one swap, from the table as it was
 * when the cursor came onto the button's row; Y on a choice another button
 * gives takes it as well, no swap, so both give it */
static menu_result pick_key(app *a, void *ctx, in_button key, int sel)
{
	cs_ctx *c = ctx;
	rm_table t;

	(void)a;
	if ((key != IN_ACCEPT && key != IN_Y) || sel < 0 || sel >= c->nch) return MENU_STAY;
	if (key == IN_Y) {
		const ct_model km = pick_kept_model();

		if (!ct_can_share(&km, c->button, c->ch[sel])) {
			uisound_play(DS_SOUND_DENY);
			return MENU_STAY;
		}
	}
	/* The kept table back first: the one swap is made from it */
	ds_hover_end(&c->run);
	if (key == IN_Y) {
		uisound_play(DS_SOUND_ACCEPT);
		ct_share(&g_cs.m, c->button, c->ch[sel]);
	} else {
		ct_pick(&g_cs.m, c->button, c->ch[sel]);
	}
	t = g_cs.m.cur;
	put(c->g, &t);
	return MENU_DONE;
}

static void pick_at(app *a, void *ctx, int sel)
{
	cs_ctx *c = ctx;

	(void)a;
	ds_hover_at(&c->run, sel, plat_now_ms());
}

/* The Rumble row's list: the four levels, a tick on the scope's and
 * Default on what it falls back to (MENU's, or the system's for a game that
 * has one); A takes one and goes back. The cursor's level is felt as it
 * comes onto it. */
typedef struct {
	const ctlscr_game *g;
	char               head[96];
} cs_rumble_ctx;

static int rumble_pick_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	cs_rumble_ctx *c = ctx;
	const char *rf = g_cs.m.scope_all ? NULL : c->g->file;
	const rumble_level now = rumble_scope(c->g->s->tag, rf), def = rumble_fallback(c->g->s->tag, rf);
	int i;

	for (i = 0; i < RUMBLE_LEVELS && i < max; i++)
		rows[i] = (menu_row){ rumble_level_name((rumble_level)i),
		                      (rumble_level)i == now ? MENU_TICK
		                      : (rumble_level)i == def ? T(S_CONTROLS_DEFAULT) : NULL, true };
	*heading = c->head;
	return i;
}

static menu_result rumble_pick_key(app *a, void *ctx, in_button key, int sel)
{
	cs_rumble_ctx *c = ctx;

	(void)a;
	if (key != IN_ACCEPT || sel < 0 || sel >= RUMBLE_LEVELS) return MENU_STAY;
	put_rumble(c->g, (rumble_level)sel);
	return MENU_DONE;
}

static void rumble_pick(app *a, const ctlscr_game *g)
{
	cs_rumble_ctx c;
	menu_style st = cs_style(g, true);

	memset(&c, 0, sizeof c);
	c.g = g;
	snprintf(c.head, sizeof c.head, T(S_RUMBLE_PICK_HEADING),
	         g_cs.m.scope_all ? g->s->name : T(S_GAMEMENU_THIS_GAME));
	st.start_sel = (int)rumble_scope(g->s->tag, g_cs.m.scope_all ? NULL : g->file);
	g_cs.mode = CS_RUMBLE;
	g_cs.rumble_felt = -1;
	g_cs.rumble_share = g->s->rumble;
	g_cs.steady = true;
	menu_run(a, &st, rumble_pick_build, rumble_pick_key, &c);
	back_to_tab();
}

static void pick(app *a, const ctlscr_game *g, int button)
{
	cs_ctx c;
	menu_row rows[40];
	menu_style st = cs_style(g, true);

	memset(&c, 0, sizeof c);
	c.g = g;
	c.button = button;
	c.sel = -1;
	st.sel_out = &c.sel;
	st.pin_foot = true;
	g_pick_kept = g_cs.m.cur;
	pick_rows_kept(&c, rows, &st.start_sel);
	g_cs.mode = CS_PICK;
	g_cs.pick_button = button;
	g_cs.steady = true;
	ds_hover_begin(&c.run, &PICK_HOVER, &c, st.start_sel, st.start_sel, plat_now_ms());
	st.at = pick_at;
	menu_run(a, &st, pick_build, pick_key, &c);
	/* B, MENU or POWER: the kept table back */
	ds_hover_end(&c.run);
	back_to_tab();
}

/* The Hotkeys row: the hotkeys of this game, its system or every game
 * (src/hotkeys_screen.h), at their own width and with no handheld; its last
 * row, All Controls, the read-only pages the row opened before, less the
 * system's buttons the tab shows */
static void pages(app *a, const ctlscr_game *g)
{
	cs_ctx c;
	menu_style st = cs_style(g, false);

	memset(&c, 0, sizeof c);
	c.g = g;
	hotkeys_ingame(a, &st, &c, g->s, g->file, g->title, g->running);
	g_cs.stale = true;
}

/* The Sticks row: Calibrate Sticks over the paused game, at the tab's
 * width (src/stickcal_screen.h); its value read again after */
static void sticks(app *a, const ctlscr_game *g)
{
	cs_ctx c;
	menu_style st = cs_style(g, false);

	memset(&c, 0, sizeof c);
	c.g = g;
	stickcal_screen(a, &st, &c);
	g_cs.stale = true;
}

cq_id ctlscr_question_id(const ctlscr_game *g)
{
	return scope_all(g) ? CQ_BUTTONS_RESET_ALL : CQ_BUTTONS_RESET_GAME;
}

void ctlscr_question(const ctlscr_game *g, char *q, size_t n)
{
	cq_text(ctlscr_question_id(g), q, n, g->s->name, g->title ? g->title : "");
}

/* Reset Buttons: asked first, on Cancel. This Game goes back to the
 * system's buttons and its stick to the system's default; All <System> to
 * ZyperOS's. */
static void reset(app *a, const ctlscr_game *g)
{
	cs_ctx c;
	menu_style st = cs_style(g, false);
	char q[LIB_NAME + 256];

	memset(&c, 0, sizeof c);
	c.g = g;
	ctlscr_question(g, q, sizeof q);
	if (!confirm_ask_over(a, ctlscr_question_id(g), q, &st, &c)) return;
	rms_reset(g->s, scope_all(g) ? NULL : g->file);
	if (!scope_all(g) && rms_stick_offered(g->s) && rms_stick_get(g->s, g->file) != rms_stick_default(g->s)) {
		rms_stick_put(g->s, g->file, rms_stick_default(g->s));
	}
	send_all(g);
	g_cs.stale = true;
	g_cs.base_row = -1;
}

/* After a key on row `id`: the cursor stays on that row, found again by its
 * id in the rows as they are now. A change can put a warning row above it
 * or take one away, and the runner keeps its cursor by place. Not when the
 * screen is going (POWER, MENU in a screen it opened). */
static void keep_cursor(app *a, const ctlscr_game *g, int id)
{
	menu_row rows[CT_MAX_ROWS];
	unsigned vcol[CT_MAX_ROWS];
	int n, k;

	if (!a->running || menu_closing()) return;
	n = ctlscr_rows(a, g, rows, vcol, NULL, NULL);
	for (k = 0; k < n && (int)g_cs.ids[k] != id; k++) ;
	if (k < n) menu_cursor_to(k);
}

menu_result ctlscr_key(app *a, const ctlscr_game *g, in_button key, int id)
{
	const bool side = key == IN_LEFT || key == IN_RIGHT;
	ct_model *m = &g_cs.m;
	int bt;

	if (id < 0 || (!side && key != IN_ACCEPT)) return MENU_STAY;
	refresh(g);
	track(id);
	switch (id) {
	case CT_SCOPE:
		if (m->fixed_game || !g->scope_all) break;
		*g->scope_all = !*g->scope_all;
		g_cs.stale = true;
		break;
	case CT_STICK: {
		const bool on = !m->stick_on;

		rms_stick_put(g->s, g->file, on);
		/* The Dreamcast's SELECT follows the stick (rms_sent) */
		send_all(g);
		g_cs.stale = true;
		break;
	}
	case CT_LSTICK:
		/* On or Off for the scope shown, kept and sent at once; over your
		 * PICO-8, for its next start (port_buttons_kept) */
		if (!m->lstick_offered) break;
		lstick_put(g->s->tag, m->scope_all ? NULL : g->file, !m->lstick_on);
		send_lstick(g);
		g_cs.stale = true;
		break;
	case CT_RUMBLE:
		if (!m->rumble) break;
		if (side) {
			const char *rf = m->scope_all ? NULL : g->file;
			const rumble_level was = rumble_scope(g->s->tag, rf);
			const rumble_level l = rumble_level_step(was, key == IN_LEFT ? -1 : 1);

			if (l != was) put_rumble(g, l);
		} else {
			rumble_pick(a, g);
		}
		break;
	case CT_FACE: {
		rm_table t = m->cur;
		int i;

		ct_faces_set(m, &t, ct_faces_next(ct_faces(m, &m->cur)));
		put(g, &t);
		for (i = RM_A; i <= RM_Y; i++)
			if (t.b[i].to != m->cur.b[i].to || t.b[i].turbo != m->cur.b[i].turbo) press(ct_key_of(i));
		break;
	}
	case CT_RESET:
		if (key == IN_ACCEPT && ct_reset_live(m)) reset(a, g);
		break;
	case CT_HOTKEYS:
		if (key == IN_ACCEPT) pages(a, g);
		break;
	case CT_STICKS:
		if (key == IN_ACCEPT && m->sticks) sticks(a, g);
		break;
	default:
		bt = ct_button_of((ct_row)id);
		if (bt < 0 || ct_dead(m, bt)) break;
		if (side) {
			rm_table t;

			if (ct_step(m, (ct_row)id, key == IN_LEFT ? -1 : 1)) {
				t = m->cur;
				put(g, &t);
				press(ct_key_of(bt));
			}
		} else {
			pick(a, g, bt);
		}
		break;
	}
	keep_cursor(a, g, id);
	redraw_now();
	return MENU_STAY;
}

void ctlscr_shot_pick(app *a, const ctlscr_game *g, int id)
{
	cs_ctx c;
	menu_row rows[40];
	menu_style st = cs_style(g, true);
	int bt = ct_button_of((ct_row)id), sel, n;

	memset(&c, 0, sizeof c);
	c.g = g;
	refresh(g);
	/* Rumble's levels, as A on its row opens them */
	if (id == CT_RUMBLE && g_cs.m.rumble) {
		cs_rumble_ctx rc;
		const char *heading;

		memset(&rc, 0, sizeof rc);
		rc.g = g;
		snprintf(rc.head, sizeof rc.head, T(S_RUMBLE_PICK_HEADING),
		         g_cs.m.scope_all ? g->s->name : T(S_GAMEMENU_THIS_GAME));
		n = rumble_pick_build(&rc, rows, 32, &heading);
		sel = (int)rumble_scope(g->s->tag, g_cs.m.scope_all ? NULL : g->file);
		g_cs.mode = CS_RUMBLE;
		g_cs.rumble_felt = sel;
		st.backdrop(a, &c, 1.0f);
		menu_draw_styled(a, &st, heading, rows, n, sel);
		g_cs.mode = CS_TAB;
		return;
	}
	if (bt < 0) bt = RM_A;
	track(id);
	c.button = bt;
	g_pick_kept = g_cs.m.cur;
	n = pick_rows_kept(&c, rows, &sel);
	/* --gm-pick-at K: the cursor on choice K, as a press would leave it,
	 * the handheld showing it */
	if (shot_pick_at >= 0 && shot_pick_at < c.nch && shot_pick_at != sel) {
		pick_show(&c, shot_pick_at);
		sel = shot_pick_at;
	}
	n = pick_foot(&c, rows, n, 40, sel);
	st.pin_foot = true;
	g_cs.mode = CS_PICK;
	g_cs.pick_button = bt;
	/* Over the backdrop the choices' runner draws them over (the screen's
	 * own; a shot of the tab has drawn its paused game already) */
	st.backdrop(a, &c, 1.0f);
	menu_draw_styled(a, &st, c.b.head, rows, n, sel);
	pick_undo(a, 0);
	g_cs.mode = CS_TAB;
}

/* ---- the page of its own ------------------------------------------------------ */

/* What the page's runner carries: the game it is about, its rows' value
 * colors and sounds (read every frame through the style), and the style the
 * pages it opens take their width and accent from */
typedef struct {
	app          *a;
	ctlscr_game   g;
	menu_style    over;
	const char   *title;
	unsigned      vcol[CT_MAX_ROWS];
	unsigned char sound[CT_MAX_ROWS];
} cs_page;

/* What the page's own screens (a button's choices, Reset Buttons' question,
 * the Hotkeys pages) are drawn over and keep: the shelf under the scrim, as
 * the runner draws it under the page itself, which has no backdrop of its
 * own; and POWER powering off, as everywhere on the shelf, not only closing
 * the screen it was pressed on */
static void page_backdrop(app *a, void *ctx, float k)
{
	(void)ctx;
	draw_shelf(a);
	ui_scrim_k(a->r, 0, k);
}

static menu_result page_power(app *a, void *ctx)
{
	(void)ctx;
	power_off(a);
	return MENU_DONE;
}

static void page_game(cs_page *p, const system_cfg *owner, const char *file,
                      const char *title, unsigned accent)
{
	memset(p, 0, sizeof *p);
	p->title = title;
	p->over.fixed_w = menu_most_w();
	p->over.accent = accent;
	p->over.backdrop = page_backdrop;
	p->over.on_power = page_power;
	p->g.s = owner;
	p->g.file = file;
	p->g.title = title;
	/* Applies To is fixed on This Game, and nothing is paused under it */
	p->g.fixed_game = true;
	p->g.running = false;
	p->g.over = &p->over;
}

static int page_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	cs_page *p = ctx;
	int n = ctlscr_rows(p->a, &p->g, rows, p->vcol, p->sound, NULL);

	*heading = p->title;
	return n < max ? n : max;
}

static menu_result page_key(app *a, void *ctx, in_button key, int sel)
{
	cs_page *p = ctx;

	/* X does nothing here: it quits from the in-game menu, and there is no
	 * game to quit */
	if (key == IN_X) return MENU_STAY;
	ctlscr_key(a, &p->g, key, sel >= 0 && sel < g_cs.n ? (int)g_cs.ids[sel] : -1);
	return MENU_STAY;
}

void ctlscr_page(app *a, const system_cfg *owner, const char *file,
                 const char *title, unsigned accent)
{
	cs_page p;
	menu_style st;

	page_game(&p, owner, file, title, accent);
	p.a = a;
	memset(&st, 0, sizeof st);
	st.fixed_w = menu_most_w();
	st.accent = accent;
	st.sound = p.sound;
	st.vcolors = p.vcol;
	st.side = ctlscr_side;
	st.side_w = CTLSCR_SIDE_W;
	ctlscr_open();
	menu_run(a, &st, page_build, page_key, &p);
	ctlscr_close();
}

void ctlscr_page_shot_pick(app *a, const system_cfg *owner, const char *file,
                           const char *title, unsigned accent, int id)
{
	cs_page p;

	page_game(&p, owner, file, title, accent);
	p.a = a;
	ctlscr_open();
	ctlscr_shot_pick(a, &p.g, id);
}

void ctlscr_page_shot(app *a, const system_cfg *owner, const char *file,
                      const char *title, unsigned accent, int sel)
{
	static menu_row rows[CT_MAX_ROWS];
	cs_page p;
	menu_style st;
	int n;

	page_game(&p, owner, file, title, accent);
	p.a = a;
	memset(&st, 0, sizeof st);
	st.fixed_w = menu_most_w();
	st.accent = accent;
	st.side = ctlscr_side;
	st.side_w = CTLSCR_SIDE_W;
	st.vcolors = p.vcol;
	ctlscr_open();
	n = ctlscr_rows(a, &p.g, rows, p.vcol, p.sound, NULL);
	if (sel >= n) sel = n - 1;
	if (sel < 0 || !rows[sel].live) {
		sel = menu_step_sel(rows, n, sel < 0 ? 0 : sel, +1);
		if (!rows[sel].live) sel = menu_step_sel(rows, n, sel, -1);
	}
	menu_draw_styled(a, &st, title, rows, n, sel);
}
