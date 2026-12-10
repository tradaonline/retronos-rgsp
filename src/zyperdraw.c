/* SPDX-License-Identifier: GPL-3.0-only */
#include "zyperdraw.h"
#include "zyper.h"
#include "link_screen.h"

#include "battery_eta.h"
#include "battempty.h"
#include "charging.h"
#include "artscrape.h"
#include "radl.h"
#include "cheatsdl.h"
#include "battery_poll.h"
#include "design.h"
#include "mp4c.h"
#include "status.h"
#include "taskhold.h"
#include "theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- drawing (Retronos pixel emblem & runner) --------------------- */

#define RETRO_W 16
#define RETRO_H 20

static SDL_Texture *g_badge_tex;
static SDL_Texture *g_badge_mask;
static SDL_Texture *g_runner_tex;

static float render_scale(SDL_Renderer *r)
{
	float sx = 1.0f, sy = 1.0f;

	SDL_RenderGetScale(r, &sx, &sy);
	return sx > 0.0f ? sx : 1.0f;
}

static uint32_t badge_color(char ch, bool asleep, bool blink)
{
	switch (ch) {
	case 'O': return 0xFF282C38u;                                 /* outline */
	case 'C': return 0xFFECE7DCu;                                 /* classic shell */
	case 'S': return 0xFFC4BDB0u;                                 /* bevel shade */
	case 'B': return 0xFF2C3240u;                                 /* dark bezel */
	case 'L': return asleep ? 0xFF5A5F6Eu : 0xFFE85D4Au;          /* power LED */
	case 'G': return asleep ? 0xFF1A2630u : 0xFF18343Eu;          /* LCD bg */
	case 'U': return asleep ? 0xFF2B4148u : (blink ? 0xFF4FB3A5u : 0xFFF4A259u); /* sun/visor */
	case 'T': return asleep ? 0xFF233940u : 0xFF4FB3A5u;          /* teal horizon */
	case 'D': return 0xFF30343Cu;                                 /* d-pad */
	case 'A': return 0xFFCC3E4Eu;                                 /* A/B buttons */
	case 'P': return 0xFF74706Cu;                                 /* start/select */
	default:  return 0u;
	}
}

static bool ensure_badge_textures(SDL_Renderer *r)
{
	/* 16x20 classic pocket handheld pixel sprite */
	static const char *const art[RETRO_H] = {
		".OOOOOOOOOOOOOO.",
		"OCCCCCCCCCCCCCCO",
		"OCBBBBBBBBBBBBCO",
		"OCBGGGGGGGGGGGBO",
		"OCBGTTTTTTTTGGBO",
		"OCLGGUUUUUUGGGBO",
		"OCBGGUUUUUUGGGBO",
		"OCBGGGGGGGGGGGBO",
		"OCBTTTTTTTTTTGBO",
		"OCBBBBBBBBBBBBCO",
		"OCCCCCCCCCCCCCCO",
		"OCCDDCCCCCCCCCPO",
		"OCDDDDCCCCCCAACO",
		"OCCDDCCCCCCAACCO",
		"OCCCCCCCCCCCCCCO",
		"OCCCCCPOOPCCCCCO",
		"OCCCCCCCCCCCCSSO",
		"OCCCCCCCCCCCSSSO",
		"OSSSSSSSSSSSSSSO",
		".OOOOOOOOOOOOOO.",
	};
	static uint32_t col_px[RETRO_W * RETRO_H];
	static uint32_t mask_px[RETRO_W * RETRO_H];

	if (g_badge_tex && g_badge_mask) return true;
	for (int y = 0; y < RETRO_H; y++) {
		for (int x = 0; x < RETRO_W; x++) {
			uint32_t c = badge_color(art[y][x], false, false);
			col_px[y * RETRO_W + x] = c;
			mask_px[y * RETRO_W + x] = c ? 0xFFFFFFFFu : 0u;
		}
	}
	if (!g_badge_tex && (g_badge_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
	                                                     SDL_TEXTUREACCESS_STATIC, RETRO_W, RETRO_H))) {
		SDL_UpdateTexture(g_badge_tex, NULL, col_px, RETRO_W * (int)sizeof col_px[0]);
		SDL_SetTextureBlendMode(g_badge_tex, SDL_BLENDMODE_BLEND);
		SDL_SetTextureScaleMode(g_badge_tex, SDL_ScaleModeNearest);
	}
	if (!g_badge_mask && (g_badge_mask = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888,
	                                                       SDL_TEXTUREACCESS_STATIC, RETRO_W, RETRO_H))) {
		SDL_UpdateTexture(g_badge_mask, NULL, mask_px, RETRO_W * (int)sizeof mask_px[0]);
		SDL_SetTextureBlendMode(g_badge_mask, SDL_BLENDMODE_BLEND);
		SDL_SetTextureScaleMode(g_badge_mask, SDL_ScaleModeNearest);
	}
	return g_badge_tex != NULL;
}

static void draw_badge_pose(SDL_Renderer *r, float cx, float cy, float h,
                            const zr_pose *p, float scale, float dim, Uint8 alpha)
{
	if (alpha == 0 || scale <= 0.05f || h < 6.0f || !ensure_badge_textures(r)) return;
	const float sc = render_scale(r);
	float bh = h * scale * (p->squash > 0.0f ? p->squash : 1.0f);
	float bw = bh * ((float)RETRO_W / (float)RETRO_H);
	float y_off = p->dy;
	SDL_FRect d = {
		roundf((cx - bw * 0.5f) * sc) / sc,
		roundf((cy - bh * 0.5f + y_off) * sc) / sc,
		bw,
		bh,
	};

	SDL_SetTextureAlphaMod(g_badge_tex, alpha);
	SDL_RenderCopyExF(r, g_badge_tex, NULL, &d, (double)p->tilt, NULL, SDL_FLIP_NONE);
	if (dim > 0.0f && g_badge_mask) {
		const ds_rgb g = theme()->ground;

		SDL_SetTextureColorMod(g_badge_mask, g.r, g.g, g.b);
		SDL_SetTextureAlphaMod(g_badge_mask, (Uint8)(alpha * (dim > 1.0f ? 1.0f : dim)));
		SDL_RenderCopyExF(r, g_badge_mask, NULL, &d, (double)p->tilt, NULL, SDL_FLIP_NONE);
	}
}

void draw_zyper_pose(SDL_Renderer *r, float cx, float cy, float h,
                     const zr_pose *p, float dim, Uint8 alpha)
{
	zr_pose idle = { 0 };
	draw_badge_pose(r, cx, cy, h, p ? p : &idle, 1.0f, dim, alpha);
}

void draw_zyper_scaled(SDL_Renderer *r, float cx, float cy, float h, const zr_pose *p,
                       float scale, float dim, Uint8 alpha)
{
	zr_pose idle = { 0 };
	draw_badge_pose(r, cx, cy, h, p ? p : &idle, scale, dim, alpha);
}

void draw_zyper(SDL_Renderer *r, float cx, float cy, float h,
                float tilt, float tongue, float dim, Uint8 alpha)
{
	const zr_pose p = { tilt, tongue, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };

	draw_badge_pose(r, cx, cy, h, &p, 1.0f, dim, alpha);
}

void zyper_shadow_draw(SDL_Renderer *r, float cx, float cy, float h,
                       float tilt, float k)
{
	if (theme_index() != DS_LIGHT || !(k > 0.0f) || !ensure_badge_textures(r) || !g_badge_mask)
		return;
	if (k > 1.0f) k = 1.0f;
	const ds_rgb ink = theme()->ink;
	float bw = h * ((float)RETRO_W / (float)RETRO_H);
	SDL_FRect d = { cx - bw * 0.5f, cy - h * 0.5f + DS_SHADOW_FOCUS_SMALL_Y, bw, h };

	SDL_SetTextureColorMod(g_badge_mask, ink.r, ink.g, ink.b);
	SDL_SetTextureAlphaMod(g_badge_mask, (Uint8)(DS_SHADOW_FOCUS_SMALL_A * k + 0.5f));
	SDL_RenderCopyExF(r, g_badge_mask, NULL, &d, (double)tilt, NULL, SDL_FLIP_NONE);
}

/* Crisp retro pixel runner sprite for Stick Calibration minigame. */
#define RUNNER_W 16
#define RUNNER_H 20

void draw_zyper_body(SDL_Renderer *r, const zy_body_pose *p, int face, float cx, float ground,
                     float shadow, uint32_t now)
{
	static const char *const pose_a[RUNNER_H] = {
		"................",
		"....OOOOOOOO....",
		"...OCCCCCCCCO...",
		"..OCBBBBBBBBCO..",
		"..OCBTTTTTTBCO..",
		"..OCBTUUUUUTCO..",
		"..OCBBBBBBBBCO..",
		"...OCCCCCCCCO...",
		"....OCCCCCCOO...",
		"...OCCCCCCCCO...",
		"..OOCDDDDDDCCO..",
		".OC.OCDDDDCCO...",
		"....OCCCCCCCO...",
		"....OCCCCCCCO...",
		"....OCC..CCO....",
		"...OCC....CCO...",
		"...OO......OO...",
		"................",
		"................",
		"................",
	};
	static const char *const pose_b[RUNNER_H] = {
		"................",
		"................",
		"....OOOOOOOO....",
		"...OCCCCCCCCO...",
		"..OCBBBBBBBBCO..",
		"..OCBTTTTTTBCO..",
		"..OCBTUUUUUTCO..",
		"..OCBBBBBBBBCO..",
		"...OCCCCCCCCO...",
		"....OCCCCCCOO...",
		"...OCCCCCCCCO...",
		"..OOCDDDDDDCCO..",
		"....OCDDDDCCCO..",
		"....OCCCCCCCO...",
		".....OCC.CCO....",
		".....OCC.CCO....",
		".....OO...OO....",
		"................",
		"................",
		"................",
	};
	const float sc = render_scale(r);
	bool step_b = p && p->gait != ZY_BODY_STAND && sinf(p->phase) < 0.0f;
	bool blink = ((now / 1500u) % 4u) == 0u;
	const char *const *art = (p && (p->air || step_b)) ? pose_b : pose_a;
	uint32_t px[RUNNER_W * RUNNER_H];
	float cell, sw;
	SDL_FRect d;

	if (!g_runner_tex) {
		g_runner_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
		                                 RUNNER_W, RUNNER_H);
		if (!g_runner_tex) return;
		SDL_SetTextureScaleMode(g_runner_tex, SDL_ScaleModeNearest);
		SDL_SetTextureBlendMode(g_runner_tex, SDL_BLENDMODE_BLEND);
	}
	for (int y = 0; y < RUNNER_H; y++)
		for (int x = 0; x < RUNNER_W; x++)
			px[y * RUNNER_W + x] = badge_color(art[y][x], false, blink);
	SDL_UpdateTexture(g_runner_tex, NULL, px, RUNNER_W * (int)sizeof px[0]);

	cell = roundf(ZY_BODY_CELL * 1.4f * sc);
	if (cell < 1.0f) cell = 1.0f;
	cell /= sc;
	d.w = RUNNER_W * cell;
	d.h = RUNNER_H * cell * (p && p->squash > 0.0f ? p->squash : 1.0f);
	d.x = roundf((cx - d.w * 0.5f) * sc) / sc;
	d.y = roundf((ground - d.h + cell * 2.0f) * sc) / sc;
	sw = roundf(shadow * 7.0f) * cell;
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
	SDL_SetRenderDrawColor(r, 0, 0, 0, 61);
	SDL_RenderFillRectF(r, &(SDL_FRect){ cx - sw, ground - cell * 0.5f, 2 * sw, cell });
	SDL_RenderCopyExF(r, g_runner_tex, NULL, &d, 0.0, NULL, face < 0 ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
}

void zyper_textures_free(void)
{
	if (g_badge_tex) SDL_DestroyTexture(g_badge_tex);
	if (g_badge_mask) SDL_DestroyTexture(g_badge_mask);
	if (g_runner_tex) SDL_DestroyTexture(g_runner_tex);
	g_badge_tex = NULL;
	g_badge_mask = NULL;
	g_runner_tex = NULL;
}

/* The corner, Diatom's warning and Auto Off share one reading. Capacity stays
 * at five seconds; the cable is read every 200 ms, including while no frame
 * is drawn (idle_due -> on_charger). Only a changed reading asks for a frame.
 * redraw_now also holds the status corner's radio forks back for that frame. */
static battery_poll g_battery;
static batt_eta     g_eta;

bool battery_now(int *pct, bool *charging)
{
	static bool was;
	uint32_t now = plat_now_ms();

	if (battery_poll_update(&g_battery, now, plat_battery)) redraw_now();
	/* A full charge asked for ends with the cable out, or full */
	if (was && !g_battery.charging) charge_full_end();
	if (g_battery.valid && g_battery.pct >= 100) charge_full_end();
	was = g_battery.charging;
	/* Every reading goes to the time-left estimate, whatever draws or does
	 * not: the falls it learns from happen with the screen as it is. It
	 * compares one int and returns, until the percent changes. */
	batt_eta_note(&g_eta, now, g_battery.valid ? g_battery.pct : -1, g_battery.charging);
	if (pct) *pct = g_battery.pct;
	if (charging) *charging = g_battery.charging;
	return g_battery.valid;
}

int battery_minutes_left(void)
{
	return battery_minutes_left_with(-1);
}

int battery_minutes_left_with(int gauge_min)
{
	uint32_t now = plat_now_ms();

	battery_now(NULL, NULL);
	return batt_eta_blend(gauge_min, batt_eta_minutes(&g_eta, now, BATT_EMPTY_PCT),
	                      batt_eta_weight(&g_eta, now));
}

/* Too low to go on, cached as battery_level is. Asked by every screen through
 * idle_due, and by the game's wait loop (plat_resident_on_battery_empty), so
 * an empty battery ends things the way the power button does: a game saves
 * on its way out, and power_off follows. A reading every five seconds, and
 * the rule is src/battempty.h's: the level at BATT_EMPTY_PCT or under twice
 * in a row, or the voltage under the device's empty voltage three times in a
 * row whatever the level says, so one stray reading never powers the device
 * off. The voltage is read only off the charger, and only where the device
 * has an empty voltage: the charging screen's reading (plat_charge_read),
 * the gauge's voltage_avg under the load of the moment. */
bool battery_empty(void)
{
	static unsigned     last;
	static bool         primed;
	static batt_empty   run;
	static batt_verdict verdict;
	unsigned now = plat_now_ms();

	if (!primed || now - last >= 5000) {
		int  pct = -1, mv = 0, empty_mv = plat_profile()->batt_empty_mv;
		bool charging = false, ok;
		batt_verdict was = verdict;
		ch_reading r;

		primed = true;
		last = now;
		ok = plat_battery(&pct, &charging);
		if (ok && !charging && empty_mv > 0 && plat_charge_read(&r)) mv = r.mv;
		verdict = batt_empty_note(&run, ok, pct, charging, mv, empty_mv);
		if (verdict != BATT_FINE && was == BATT_FINE) {
			if (verdict == BATT_EMPTY_VOLTAGE)
				fprintf(stderr, "battery: %d mV, under %d mV on %d readings in a row, at %d%%; empty, powering off\n",
				        mv, empty_mv, BATT_EMPTY_MV_READINGS, pct);
			else
				fprintf(stderr, "battery: %d%%, empty; powering off\n", pct);
		}
	}
	return verdict != BATT_FINE;
}

/* A long task is running, and Auto Off waits for it (src/taskhold.h).
 *
 * THE ONE PLACE. The jobs the device was asked to do - the scraper's art and
 * video downloads, System Update's download, PortMaster's install, Storage's
 * walk, File Transfer's copies, MP4's covers - hold Auto Off the way the
 * charger does, and this is the whole list. A new long job is a line here (or
 * a task_note from its loop), never a clock reset of its own: three of them
 * held the clock each their own way and the rest did not hold it at all.
 *
 * Asked by idle_due for every screen, and by the game's SETIDLE, which hands
 * Diatom the same answer. The reason is said once in the log when it changes,
 * so "why did it not turn off" has an answer on a card read afterwards. */
bool long_task_busy(void)
{
	static const char *said;
	const char *what = NULL;
	task_id which = TASK_COUNT;
	unsigned now = plat_now_ms();

	if (up_working())            what = "System Update";
	else if (art_running())      what = "Scraper";
	else if (radl_running())     what = "Achievements download";
	else if (cheats_running())   what = "Cheats download";
	else if (pm_installing())    what = "PortMaster install";
	else if (task_noted(now, &which)) what = task_name(which);
	if (what != said && (!what || !said || strcmp(what, said))) {
		if (what) fprintf(stderr, "idle: Auto Off waits, %s is running\n", what);
		else      fprintf(stderr, "idle: Auto Off is back, nothing long is running\n");
		said = what;
	}
	return what != NULL;
}

/* What keeps the countdown from running: the charger or a long task. The
 * music is the screens' own, and is added by idle_due. */
bool idle_held(void)
{
	/* Desk mode as the Link Cable's joiner (ZYPEROS_DESK_LINK_CABLE): a
	 * test with a Pixel 2 that hosts, nobody at this keyboard for minutes */
	return on_charger() || long_task_busy() || link_desk_holds_idle();
}

/* Has the player been away long enough to power the device off?
 *
 * The gathering half; the policy is idle_check, in src/idle.c, where a check
 * can reach it. This part is the three things only the launcher knows: the
 * setting, whether any button is down, and whether the charger is in.
 *
 * Every screen the launcher draws polls input in its own loop, and Auto Off
 * lived in exactly one of them: the shelf. The other seven simply held the
 * device on - both menus, Wi-Fi, About, Cheevos, the slot strip and the
 * keyboard. A menu left open is not evidence that somebody is there, it is
 * evidence somebody WAS; pausing because something else came up is the most
 * ordinary way there is to walk away from a device still switched on.
 *
 * Called beside each loop's existing power-button check, because that is what
 * the answer means. A device left alone does what the power button does -
 * already the rule for Diatom's IDLE during a game. `grep -n idle_due` is the
 * list of screens that honor it, and it should have no gaps. */
bool idle_due(app *a)
{
	int b;

	/* Every screen's loop comes through here, so the heat is read on all of
	 * them, and a warning that comes due over a menu waits for the home */
	heat_tick();
	if (battery_empty()) return true;
	a->idle.seconds = a->auto_off;
	for (b = 0; b < IN_COUNT; b++)
		if (a->in.pressed[b] || a->in.down[b]) break;

	/* Music playing HOLDS the clock the way the charger does, rather than
	 * counting as input: an album is somebody using the device with nobody
	 * touching it, and when it stops the countdown starts fresh. */
	return idle_check(&a->idle, plat_now_ms(), b < IN_COUNT,
	                  idle_held() || mp4c_playing());
}
