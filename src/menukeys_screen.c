/* SPDX-License-Identifier: GPL-3.0-only */
/* See menukeys_screen.h, and src/menukeys.h for the rules. */
#include "menukeys_screen.h"

#include "aout_route.h"
#include "blur.h"     /* the still under the lock, blurred */
#include "canvas.h"
#include "db.h"
#include "design.h"
#include "i18n.h"
#include "ingame_screen.h"   /* paused_backdrop: the frame a program stopped on */
#include "levels.h"
#include "boost.h"
#include "mp4c.h"
#include "mp4lock.h"
#include "notice.h"
#include "nowplaying_screen.h"
#include "panel.h"
#include "platform.h"
#include "shotname.h"
#include "shots_screen.h"
#include "ui.h"
#include "uisound.h"
#include "zyperdraw.h"

#include <SDL_image.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MK_DB_KEY  "menukeys"
/* The folder of the launcher's own shots, under Screenshots/ beside the
 * systems' (src/shotname.h), and the "game" its names begin with */
#define MK_SHOT_FOLDER SHOT_LAUNCHER_DIR
/* The notice, as long as a game's screenshot notice is up (main.c, on_hotkey) */
#define MK_NOTICE_MS 1500

static mk_table g_mk;
static app *g_app;
static bool g_cap, g_locked, g_tour;
static int g_caught = -1;
static unsigned g_unlocks, g_tour_locks, g_tour_shots;

/* src/hotkeys.h's keys as the handheld's buttons, its one table */
int mk_key_of(in_button b) { return hk_key_of(b); }
in_button mk_in_of(int key) { return hk_button(key); }

const mk_table *mk_now(void) { return &g_mk; }

void mk_put(const mk_table *t)
{
	char s[96];

	g_mk = *t;
	mk_store(t, s, sizeof s);
	if (s[0]) db_set_str(db_dev(), MK_DB_KEY, s);
	else db_del(db_dev(), MK_DB_KEY);
}

void mk_capture(bool on)
{
	g_cap = on;
	g_caught = -1;
}

int mk_caught(void) { return g_caught; }

unsigned mk_unlocks(void) { return g_unlocks; }

void mk_tour(bool on) { g_tour = on; }

unsigned mk_tour_locks(void) { return g_tour_locks; }

unsigned mk_tour_shots(void) { return g_tour_shots; }

/* ---- the screenshot -------------------------------------------------------- */

/* What the writer thread says: 0 nothing, 1 written, 2 failed */
static SDL_atomic_t g_saved;
static char g_saved_path[600];
static bool g_writing;
/* The notice up: its texture, made from the file notice_render_ex writes */
static SDL_Texture *g_note;
static SDL_Renderer *g_note_r;
static int g_note_w, g_note_h;
static Uint32 g_note_until;

typedef struct {
	SDL_Surface *s;
	char path[600];
} shot_job;

static int mkdirs(const char *dir)
{
	char p[600], *s;

	snprintf(p, sizeof p, "%s", dir);
	for (s = p + 1; *s; s++) {
		if (*s != '/') continue;
		*s = 0;
		if (mkdir(p, 0755) && errno != EEXIST) return -1;
		*s = '/';
	}
	return mkdir(p, 0755) && errno != EEXIST ? -1 : 0;
}

/* Off the frame's thread: a PNG of 1024 x 768 takes a few hundred ms on the
 * Pixel 2. Written beside its name and renamed into place, so the
 * Screenshots shelf never reads half of one. */
static int shot_write(void *arg)
{
	shot_job *j = arg;
	char tmp[620];
	bool ok;

	snprintf(tmp, sizeof tmp, "%s.part", j->path);
	ok = IMG_SavePNG(j->s, tmp) == 0 && rename(tmp, j->path) == 0;
	if (!ok) {
		fprintf(stderr, "screenshot: %s not written: %s\n", j->path, SDL_GetError());
		unlink(tmp);
	} else {
		fprintf(stderr, "screenshot: %s\n", j->path);
	}
	SDL_FreeSurface(j->s);
	SDL_free(j);
	SDL_AtomicSet(&g_saved, ok ? 1 : 2);
	return 0;
}

/* The frame, read back as it was presented (plat_grab_next): its file named
 * as the hotkey names a game's, "ZyperOS 2026-11-22 10.04.31.png", in
 * Screenshots/Retronos, and the shutter heard at once */
static void shot_grabbed(SDL_Surface *frame)
{
	char dir[512], name[128];
	time_t now = time(NULL);
	struct tm tm;
	shot_job *j;
	SDL_Thread *th;
	long when;

	if (!frame) {
		uisound_play(DS_SOUND_DENY);
		g_writing = false;
		return;
	}
	localtime_r(&now, &tm);
	when = shot_secs(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
	snprintf(dir, sizeof dir, "%s/%s/%s", P_CARD, SHOT_DIR, MK_SHOT_FOLDER);
	if (when < 0 || !shot_file_name(MK_SHOT_FOLDER, when, name, sizeof name) || mkdirs(dir) ||
	    !(j = SDL_malloc(sizeof *j))) {
		fprintf(stderr, "screenshot: no file for it in %s\n", dir);
		SDL_FreeSurface(frame);
		uisound_play(DS_SOUND_DENY);
		g_writing = false;
		return;
	}
	j->s = frame;
	snprintf(j->path, sizeof j->path, "%s/%s", dir, name);
	snprintf(g_saved_path, sizeof g_saved_path, "%s", j->path);
	{
		const uis_cue c = uisound_shot(uisound_setting());

		if (c.level > 0.0f) uisound_cue(c);
	}
	SDL_AtomicSet(&g_saved, 0);
	if (!(th = SDL_CreateThread(shot_write, "screenshot", j))) shot_write(j);
	else SDL_DetachThread(th);
	/* A screen that draws only when something changes draws to say it */
	redraw_at(plat_now_ms() + 100);
}

/* The next frame presented, read back (plat_grab_next, one at a time):
 * the screenshot's, the lock's (lock_ask), or both when their chords come
 * in the same frame, each with a copy of its own */
static bool g_grab_shot, g_grab_lock;
static SDL_Surface *g_lock_frame;        /* the lock's, until it locks */
static bool g_lock_framed;               /* ...read back (NULL: it could not be) */

static void grabbed(SDL_Surface *frame)
{
	const bool shot = g_grab_shot, lock = g_grab_lock;

	g_grab_shot = g_grab_lock = false;
	if (lock) {
		g_lock_frame = frame && shot ? SDL_DuplicateSurface(frame) : frame;
		g_lock_framed = true;
	}
	if (shot) shot_grabbed(frame);
	else if (!lock && frame) SDL_FreeSurface(frame);
}

static void grab(bool *who)
{
	*who = true;
	plat_grab_next(grabbed);
	/* The frame it reads is the next one presented */
	redraw_now();
}

static void shoot(void)
{
	if (g_writing) return;           /* one at a time */
	g_writing = true;
	grab(&g_grab_shot);
}

/* The notice made from its file: "Screenshot saved" over Screenshots/Retronos,
 * the picture small beside them, as a game's (DESIGN.md 11.7) */
static void note_make(SDL_Renderer *r)
{
	char dt[300], body[64];
	unsigned char hd[8];
	FILE *f;

	snprintf(dt, sizeof dt, "/tmp/zyperos-mk-notice-%ld.dtov", (long)getpid());
	snprintf(body, sizeof body, "%s/%s", SHOT_DIR, MK_SHOT_FOLDER);
	if (g_note) SDL_DestroyTexture(g_note);
	g_note = NULL;
	if (!notice_render_ex(T(S_HOTKEYS_SHOT_SAVED), body, g_saved_path, NOTICE_PICTURE, 0, 0, dt, theme_index()))
		return;
	if ((f = fopen(dt, "rb"))) {
		if (fread(hd, 1, 8, f) == 8 && !memcmp(hd, "DTOV", 4)) {
			int w = hd[4] | hd[5] << 8, h = hd[6] | hd[7] << 8;
			SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);

			if (s && fread(s->pixels, 4, (size_t)w * h, f) == (size_t)w * h &&
			    (g_note = SDL_CreateTextureFromSurface(r, s))) {
				SDL_SetTextureBlendMode(g_note, SDL_BLENDMODE_BLEND);
				g_note_w = w;
				g_note_h = h;
				g_note_r = r;
			}
			if (s) SDL_FreeSurface(s);
		}
		fclose(f);
	}
	unlink(dt);
}

/* Where a notice stands over a screen: centered at the foot, as the shots
 * place a game's (src/shots.c) */
static void note_draw(SDL_Renderer *r, Uint8 alpha)
{
	SDL_Rect at = { (ZYPEROS_SCREEN_W - g_note_w) / 2, ZYPEROS_SCREEN_H - g_note_h - ZYPEROS_SCREEN_H / 24,
	                g_note_w, g_note_h };

	SDL_SetTextureAlphaMod(g_note, alpha);
	SDL_RenderCopy(r, g_note, NULL, &at);
}

void mk_overlay(SDL_Renderer *r)
{
	Uint32 now = plat_now_ms();
	int said = g_writing ? SDL_AtomicGet(&g_saved) : 0;

	if (g_writing) {
		if (said == 1) {
			/* ...and on the Screenshots group, read again on the shelf's
			 * next pass (main.c) */
			shots_taken();
			note_make(r);
			g_note_until = now + MK_NOTICE_MS;
			g_writing = false;
		} else if (said == 2) {
			uisound_play(DS_SOUND_DENY);
			g_writing = false;
		} else {
			redraw_at(now + 100);    /* looked at again until it is written */
		}
	}
	if (!g_note || g_note_r != r) return;
	if ((Sint32)(now - g_note_until) >= 0) {
		SDL_DestroyTexture(g_note);
		g_note = NULL;
		return;
	}
	{
		Uint32 left = g_note_until - now;
		float k = left < DS_MS_FADE_OUT ? (float)left / DS_MS_FADE_OUT : 1.0f;

		note_draw(r, (Uint8)(255 * k));
		redraw_at(left < DS_MS_FADE_OUT ? now + 16 : g_note_until - DS_MS_FADE_OUT);
	}
}

/* ---- the lock -------------------------------------------------------------- */

/* One lock all across the system (src/menukeys_screen.h). Who locked it and
 * over what, which the log says and which decides Auto Off: MENU+L2 on a
 * screen of the launcher's (the handheld off), over a game Diatom paused or
 * a program of its own portkeys stopped (the caller's, which stops it
 * first), or MP4's own keys; over a live picture, its own rule (mk_live) */
typedef enum { LOCK_SCREEN, LOCK_GAME, LOCK_PORT, LOCK_MP4 } lock_over;

static const char *const LOCK_BY[] = {
	[LOCK_SCREEN] = "MENU's chord",
	[LOCK_GAME]   = "MENU's chord, over a game",
	[LOCK_PORT]   = "MENU's chord, over a port",
	[LOCK_MP4]    = "MP4's keys",
};
static const char *const LOCK_BY_POWER[] = {
	[LOCK_SCREEN] = "POWER with music playing",
	[LOCK_GAME]   = "POWER with music playing, over a game",
	[LOCK_PORT]   = "POWER with music playing, over a port",
	[LOCK_MP4]    = "POWER with music playing",
};
static bool g_by_power;

void mk_lock_by_power(void) { g_by_power = true; }

static bool music_plays(void)
{
	return mp4c_playing();
}

/* The still under the lock, blurred as the port's loading backdrop blurs its
 * cover (src/portload.c's back_read, the lab's CSS blur(40px)): drawn into a
 * target at STILL_SS samples a texel, averaged to a texel STILL_TEXEL units,
 * blurred by src/blur.c's three box passes (three of STILL_RAD texels, a
 * Gaussian of about 39 units) and drawn back over the screen by the
 * texture's linear filtering, which leaves nothing a blur this wide has in
 * it. Past the picture's edges the grid holds its edge, as far as the three
 * boxes reach, so an edge is blurred from the picture and not darkened by
 * nothing. Made once, as it locks; NULL when the picture cannot be read. */
#define STILL_TEXEL 16
#define STILL_SS    4
#define STILL_RAD   2
#define STILL_PAD   (3 * STILL_RAD)
#define STILL_W_MAX (CANVAS_W_MAX / STILL_TEXEL)
#define STILL_H     (ZYPEROS_SCREEN_H / STILL_TEXEL)
#define STILL_GW_MAX (STILL_W_MAX + 2 * STILL_PAD)
#define STILL_GH    (STILL_H + 2 * STILL_PAD)

static SDL_Texture *still_blur(app *a, SDL_Texture *pic)
{
	const int gw = ZYPEROS_SCREEN_W / STILL_TEXEL, gh = STILL_H;
	const int pw = gw + 2 * STILL_PAD, sw = gw * STILL_SS, sh = gh * STILL_SS;
	static float g[3][STILL_GW_MAX * STILL_GH];
	float line[STILL_GW_MAX > STILL_GH ? STILL_GW_MAX : STILL_GH];
	Uint8 *px = malloc((size_t)sw * sh * 4);
	Uint32 *out = malloc((size_t)gw * gh * 4);
	SDL_Texture *t = NULL, *tex = NULL;
	SDL_BlendMode mode = SDL_BLENDMODE_NONE;
	const ds_rgb ink = theme()->ink;
	bool ok = false;
	int x, y, c;

	if (!px || !out || !pic) goto out;
	t = SDL_CreateTexture(a->r, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET, sw, sh);
	if (!t || SDL_SetRenderTarget(a->r, t) != 0) goto out;
	SDL_SetRenderDrawColor(a->r, ink.r, ink.g, ink.b, 255);
	SDL_RenderClear(a->r);
	/* Its colors as they are, whatever its alpha (a frame read back from a
	 * window may say 0 there); and its blend mode back after, as it is the
	 * caller's */
	SDL_GetTextureBlendMode(pic, &mode);
	SDL_SetTextureBlendMode(pic, SDL_BLENDMODE_NONE);
	SDL_RenderCopy(a->r, pic, NULL, NULL);
	SDL_SetTextureBlendMode(pic, mode);
	if (SDL_RenderReadPixels(a->r, NULL, SDL_PIXELFORMAT_RGBA32, px, sw * 4) != 0) goto out;
	for (y = 0; y < STILL_GH; y++)
		for (x = 0; x < pw; x++) {
			int sx = x - STILL_PAD, sy = y - STILL_PAD, i, j;

			sx = sx < 0 ? 0 : sx >= gw ? gw - 1 : sx;
			sy = sy < 0 ? 0 : sy >= gh ? gh - 1 : sy;
			for (c = 0; c < 3; c++) {
				unsigned sum = 0;

				for (j = 0; j < STILL_SS; j++)
					for (i = 0; i < STILL_SS; i++)
						sum += px[((size_t)(sy * STILL_SS + j) * sw + sx * STILL_SS + i) * 4 + c];
				g[c][y * pw + x] = (float)sum / (STILL_SS * STILL_SS);
			}
		}
	for (c = 0; c < 3; c++) blur_box3(g[c], pw, STILL_GH, STILL_RAD, line);
	for (y = 0; y < gh; y++)
		for (x = 0; x < gw; x++) {
			Uint32 v = 255u << 24;

			for (c = 0; c < 3; c++) {
				int q = (int)(g[c][(y + STILL_PAD) * pw + x + STILL_PAD] + 0.5f);

				v |= (Uint32)(q < 0 ? 0 : q > 255 ? 255 : q) << (16 - 8 * c);
			}
			out[y * gw + x] = v;
		}
	ok = true;
out:
	/* Back to the screen whichever way this ends, and before `t` goes
	 * (back_read's rule: SDL destroying the target sets NULL, which on the
	 * Pixel 2 is the panel and not the screen texture) */
	plat_draw_to_screen();
	if (t) SDL_DestroyTexture(t);
	if (ok && (tex = SDL_CreateTexture(a->r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, gw, gh))) {
		SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
		SDL_UpdateTexture(tex, NULL, out, gw * 4);
	}
	if (pic && !tex) fprintf(stderr, "lock: no still: %s\n", SDL_GetError());
	free(px);
	free(out);
	return tex;
}

/* Under the panel: the live picture, the still, or the ground; and the
 * panel over the menu's scrim, or over a game's frame, which has scrim.game
 * already, as every screen over a paused game (paused_backdrop) */
static void lock_draw(app *a, lock_over over, const mk_live *live, SDL_Texture *still,
                      const mp4lock *l, bool panel)
{
	const bool game = still && (over == LOCK_GAME || over == LOCK_PORT);

	if (live) live->draw(a);
	else if (game) paused_backdrop(a, still, 1.0f);
	else if (still) SDL_RenderCopy(a->r, still, NULL, NULL);
	else draw_background(a);
	if (!panel) return;
	if (!game) ui_scrim(a->r, 0);
	lock_panel(a, l);
}

/* Locked until opened: false then, true when Auto Off came instead, which
 * on a screen of the launcher's turns the handheld off here, over a live
 * picture is its own rule (MP4's), and over a game or a program of its own
 * is the caller's, which stops it first. Over `live`, a screen drawing itself
 * under it, or over `frame` blurred (still_blur), the picture the lock is
 * over; neither, the theme's ground. The rules are MP4's lock's
 * (src/mp4lock.h), whatever is under it: the panel as it locks, at every
 * press of a blocked button and while the pair is held, the volume bar over
 * it; dark between, but under a video playing, which stays in sight with the
 * panel over it only as it locks and while the pair is held. */
/* How long the lock screen shows, lit, after the lid opens, before it
 * unlocks: about a second, Jack's pick (2026-12-10) */
#define LID_UNLOCK_SHOW_MS 1000u

static bool lock_run(app *a, lock_over over, const mk_live *live, SDL_Texture *frame)
{
	mp4lock l = { 0 };
	SDL_Texture *still = NULL;
	bool idle = false, dark = false, panel_was = false, first = true;
	/* Shut over this lock (by the lid, or after the chord): opening it
	 * unlocks, with no chord */
	bool lid_shut = plat_lid_state() == 1;
	unsigned lid_open_at = 0;   /* when it opened over this lock; 0 shut */
	int drawn_k = -1;
	Uint32 osd_due = UINT32_MAX;

	g_locked = true;
	fprintf(stderr, "lock: locked (%s)\n", g_by_power ? LOCK_BY_POWER[over] : LOCK_BY[over]);
	g_by_power = false;
	if (live) {
		fprintf(stderr, "lock: over MP4, drawn live\n");
		live->hold(true);
	} else if (frame && (still = still_blur(a, frame))) {
		fprintf(stderr, over == LOCK_GAME || over == LOCK_PORT
		        ? "lock: over the frame the program stopped on, blurred\n"
		        : "lock: over the screen as it was, blurred\n");
	}
	/* No picture of MP4's is drawn under a still: the daemon decodes none
	 * (MP4's screens say again what they show as they come back) */
	if (!live) mp4c_video_show(false);
	l.hold_ms = g_mk.hold_ms;
	mp4lock_engage(&l, plat_now_ms(), a->in.down[MP4_UNLOCK_A] && a->in.down[MP4_UNLOCK_B]);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	while (!want_quit && a->running) {
		bool lit, awake, panel, moving = false, changed = false, vol = false;

		plat_input_poll(&a->in);
		if (live) {
			moving = live->poll();
		} else {
			mp4_poll();
			aout_apply(false);
		}
		if (a->in.quit_requested) { a->running = false; break; }
		/* Auto Off as on MP4's lock: no button, so the lock is not in its
		 * way; and POWER held with music playing, the press music's as it
		 * went down (src/powerhold.h), which gets through it as Auto Off
		 * does. The light first, so the power-off animation is seen. */
		if (a->in.pressed[IN_POWER] && plat_power_by_music())
			fprintf(stderr, "lock: POWER held with music playing: turning off\n");
		if (idle_due(a) || (a->in.pressed[IN_POWER] && plat_power_by_music())) {
			plat_backlight_dim(false);
			plat_backlight(true, "lock auto off");
			idle = true;
			if (live) live->power(a);
			else if (over == LOCK_SCREEN) power_off(a);
			break;
		}
		/* The lid opened: the lock screen lit for LID_UNLOCK_SHOW_MS first,
		 * then unlocked, so it is seen to unlock rather than opening on an
		 * unlocked screen (Jack, 2026-12-10). A pause asked for, not a wait
		 * for anything. Shut again inside it: locked, as before. */
		if (plat_lid_state() == 1) {
			lid_shut = true;
			lid_open_at = 0;
		} else if (lid_shut && plat_lid_state() == 0) {
			unsigned now = plat_now_ms();

			if (!lid_open_at) {
				fprintf(stderr, "lock: the lid opened\n");
				lid_open_at = now ? now : 1;
				l.lit_until = now + LID_UNLOCK_SHOW_MS + 100u;
			} else if (now - lid_open_at >= LID_UNLOCK_SHOW_MS) {
				break;
			}
		}
		/* POWER with music lights it and says how to turn off (mp4lock.h):
		 * music as POWER's rule reads it in this process (MP4's state, or
		 * over your PICO-8 the shared file's cut) */
		l.music = plat_music_plays();
		if (mp4lock_step(&l, plat_now_ms(), a->in.down, a->in.pressed)) break;
		/* The volume keys get through, with their bar (mp4lock_passes) */
		if (levels_keys(&a->in, BOOST_FILL)) vol = true;
		lit = mp4lock_lit(&l);
		awake = mp4lock_awake(&l);
		panel = moving ? lit : awake;
		if (live) changed = live->changed(a, moving || awake);
		if (!moving && !awake) {
			/* Dark: nothing drawn, a present would be work for nobody */
			if (!dark) { plat_backlight(false, "lock dark"); dark = true; }
			panel_was = false;
			osd_due = UINT32_MAX;
			SDL_Delay(30);
			continue;
		}
		/* Drawn for a new picture or a new second under it, the light
		 * coming on, a volume step or the bar moving, the hold's bar - not
		 * every pass of a lit screen */
		if (first || changed || vol || panel != panel_was ||
		    (osd_due != UINT32_MAX && (int)(plat_now_ms() - osd_due) >= 0) ||
		    (int)(mp4lock_progress(&l) * 100) != drawn_k) {
			tick_theme(a);
			lock_draw(a, over, live, still, &l, panel);
			/* Asked after the draw, which retires a bar whose time is up */
			plat_draw_osd(a->r);
			osd_due = plat_osd_until();
			plat_present();
			first = false;
			drawn_k = (int)(mp4lock_progress(&l) * 100);
			/* The light after the frame, so it comes on to the lock
			 * screen rather than to whatever the panel held last; and at
			 * the lowest rung, since a press in a pocket or in the dark is
			 * what wakes it (2026-11-09). Unlocking puts the level back. */
			if (dark) { plat_backlight_dim(true); plat_backlight(true, "lock wake"); dark = false; }
		}
		panel_was = panel;
		SDL_Delay(8);
	}
	if (live) live->hold(false);
	if (still) SDL_DestroyTexture(still);
	plat_backlight_dim(false);
	plat_backlight(true, "unlock");
	fprintf(stderr, "lock: unlocked\n");
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	g_locked = false;
	g_unlocks++;
	redraw_now();
	return idle;
}

/* MENU+L2 on a screen of the launcher's: over MP4's picture, live, on a
 * screen of MP4's with something loaded; else over the screen as it was,
 * which is the next frame presented, read back (grab), so the lock comes
 * at the first poll after it (lock_waiting). The screenshot's way, on every
 * handheld: the frame as it was drawn, under the volume bar and the
 * notices, whatever keeps it or not. */
static bool g_lock_waits;

static void lock_ask(in_state *st)
{
	const mk_live *live = mp4_live();

	if (live) {
		(void)lock_run(g_app, LOCK_SCREEN, live, NULL);
		if (st != &g_app->in) memset(st, 0, sizeof *st);
		return;
	}
	if (g_lock_waits) return;
	g_lock_waits = true;
	g_lock_framed = false;
	grab(&g_grab_lock);
	plat_menu_again();
}

static bool lock_waiting(in_state *st)
{
	SDL_Texture *frame;

	/* Not presented yet: the screen is drawing it */
	if (!g_lock_framed) { plat_menu_again(); return false; }
	g_lock_waits = false;
	frame = g_lock_frame ? SDL_CreateTextureFromSurface(g_app->r, g_lock_frame) : NULL;
	if (g_lock_frame) SDL_FreeSurface(g_lock_frame);
	g_lock_frame = NULL;
	(void)lock_run(g_app, LOCK_SCREEN, NULL, frame);
	if (frame) SDL_DestroyTexture(frame);
	if (st != &g_app->in) memset(st, 0, sizeof *st);
	return true;
}

void mk_lock_live(app *a, const mk_live *live)
{
	(void)lock_run(a, LOCK_MP4, live, NULL);
}

bool mk_lock_game(app *a, SDL_Texture *frame)
{
	return lock_run(a, LOCK_GAME, NULL, frame);
}

bool mk_lock_port(app *a, SDL_Texture *frame)
{
	char s[96] = "";

	db_get_str(db_dev(), MK_DB_KEY, s, sizeof s, "");
	if (!mk_load(s, &g_mk)) fprintf(stderr, "menukeys: '%s' not read, ZyperOS's own\n", s);
	return lock_run(a, LOCK_PORT, NULL, frame);
}

/* The screen drawn so far, read back as plat_grab_frame reads a frame */
static SDL_Texture *drawn_so_far(SDL_Renderer *r)
{
	SDL_Texture *t = SDL_GetRenderTarget(r), *out = NULL;
	SDL_Surface *s;
	int w = 0, h = 0;

	if (t) SDL_QueryTexture(t, NULL, NULL, &w, &h);
	else SDL_GetRendererOutputSize(r, &w, &h);
	if (w <= 0 || h <= 0 || !(s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888)))
		return NULL;
	if (SDL_RenderReadPixels(r, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0)
		out = SDL_CreateTextureFromSurface(r, s);
	SDL_FreeSurface(s);
	return out;
}

void mk_lock_shot(app *a, float k)
{
	mp4lock l = { 0 };
	SDL_Texture *drawn = drawn_so_far(a->r), *still = still_blur(a, drawn);

	mp4lock_engage(&l, 1000, false);
	if (k > 0) {
		l.armed = true;
		l.held_from = 1000;
		l.hold_ms = 1000;
		l.now = 1000 + (unsigned)(k * 1000);
	}
	lock_draw(a, LOCK_SCREEN, NULL, still, &l, true);
	if (still) SDL_DestroyTexture(still);
	if (drawn) SDL_DestroyTexture(drawn);
}

void mk_notice_shot(app *a)
{
	snprintf(g_saved_path, sizeof g_saved_path, "%s", "tools/fixtures/screenshot.png");
	note_make(a->r);
	if (g_note) {
		note_draw(a->r, 255);
		SDL_DestroyTexture(g_note);
		g_note = NULL;
	}
}

/* ---- the hooks ------------------------------------------------------------- */

static bool take(in_button b)
{
	int k = mk_key_of(b);

	if (g_cap) {
		if (!mk_key_ok(k)) return false;
		g_caught = k;
		return true;
	}
	return mk_act_on(&g_mk, k) >= 0;
}

static void run(in_state *st, in_button b)
{
	int act;

	if (g_locked || !g_app) return;
	/* The lock waiting for the frame it is over (lock_ask); a chord due
	 * with it is the locked screen's, and is nothing */
	if (g_lock_waits && lock_waiting(st)) return;
	if (b == IN_NONE || g_cap) return;
	act = mk_act_on(&g_mk, mk_key_of(b));
	if (act == MK_SHOT) {
		shoot();
		/* and for the tutorial, MENU pressed with it (mk_tour_shots) */
		if (g_tour) g_tour_shots++;
	} else if (act == MK_LOCK && g_tour) {
		/* the tutorial's: its lesson locks a stand-in, never the handheld */
		g_tour_locks++;
	} else if (act == MK_LOCK) {
		lock_ask(st);
	}
}

static void power_click(in_state *st)
{
	if (g_locked || !g_app) return;
	mk_lock_by_power();
	lock_ask(st);
}

/* The one Screenshot, once (mk_merge_shot): Every Game's Screenshot of
 * before, SELECT and a key, made MENU's where it can be. A system's or a
 * game's own were the same action, which hk_load now passes over. */
#define MK_MERGED_KEY "menukeys.shot_merged"

static void merge_shot(void)
{
	char hk[256] = "", why[200];
	mk_table t = g_mk;

	if (db_get_int(db_dev(), MK_MERGED_KEY, 0)) return;
	db_get_str(db_lib(), "hotkeys", hk, sizeof hk, "");
	if (mk_merge_shot(&t, hk_stored_shot(hk), why, sizeof why)) mk_put(&t);
	if (why[0]) fprintf(stderr, "menukeys: %s\n", why);
	db_set_int(db_dev(), MK_MERGED_KEY, 1);
}

/* The lid shut (plat_lid_set): the lock, as the chord's on this screen;
 * nothing more under a lock already up */
static void lid_lock(in_state *st)
{
	if (g_locked || !g_app) return;
	fprintf(stderr, "lock: the lid closed\n");
	lock_ask(st);
}

void mk_init(app *a)
{
	char s[96] = "";

	g_app = a;
	db_get_str(db_dev(), MK_DB_KEY, s, sizeof s, "");
	if (!mk_load(s, &g_mk)) fprintf(stderr, "menukeys: '%s' not read, ZyperOS's own\n", s);
	merge_shot();
	plat_set_menu_keys(take, run);
	plat_set_lid_lock(lid_lock);
	plat_power_on_music(music_plays, power_click);
}
