/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_MENUKEYS_SCREEN_H
#define ZYPEROS_MENUKEYS_SCREEN_H

/* MENU's chords on every screen, the launcher's half (src/menukeys.h has the
 * rules): the table kept on the card, the screenshot of the screen and its
 * notice, and the lock. */
#include "app.h"
#include "menukeys.h"

#include <SDL.h>
#include <stdbool.h>

/* Read the table from the device's database and give the platform the two
 * hooks (plat_set_menu_keys); `a` is the app the lock draws with */
void mk_init(app *a);

/* The table in force; and a new one, kept */
const mk_table *mk_now(void);
void mk_put(const mk_table *t);

/* Over every screen, under the bar (plat_set_overlay's, beside the replug
 * message): "Screenshot saved" once the picture is on the card */
void mk_overlay(SDL_Renderer *r);

/* The capture screen of MENU > System > Hotkeys: while it is open, every
 * button pressed with MENU held is taken, and none is carried out. The
 * button taken since the last mk_capture(true), as src/hotkeys.h's key
 * (HK_*), or -1 */
void mk_capture(bool on);
int mk_caught(void);

/* The button as src/hotkeys.h's key, -1 for one that is none; and back */
int mk_key_of(in_button b);
in_button mk_in_of(int key);

/* THE LOCK, ONE FOR THE WHOLE SYSTEM: MENU+L2 on any screen, MP4's own keys
 * (X, SELECT with START, its MENU's Lock Screen), over a game Diatom paused
 * for it and over a program of its own. Locked until SELECT and START are
 * held for Hold to Unlock: MP4's lock's rules (src/mp4lock.h) and its panel,
 * every button blocked but the volume keys, a press showing how to open it,
 * the screen dark between. Only what is under the panel is chosen, as it
 * locks:
 *   - live, where the screen goes on drawing itself under it: MP4, with
 *     something loaded, Now Playing or its video, the picture moving and the
 *     screen kept lit while a video plays (mk_live)
 *   - else a still of what was on the screen, blurred: the frame the chord
 *     was pressed on, read back as it is presented (plat_grab_next, the
 *     screenshot's way, on every handheld), or the frame a game or a program
 *     stopped on
 *   - with no still, the theme's ground. */

/* A screen that goes on drawing itself under the lock: MP4's
 * (src/nowplaying_screen.c, mp4_live). The lock's loop calls these. */
typedef struct {
	/* As it locks (true) and as it opens (false) */
	void (*hold)(bool locked);
	/* Each pass: its own work (MP4's poll). True while its picture keeps
	 * the screen lit, a video playing: no going dark, and the panel only as
	 * it locks and while the pair is held, as over a video before */
	bool (*poll)(void);
	/* Whether it wants drawing again (a new picture, a new second);
	 * `shown` false while the screen is dark, when nothing of it is drawn */
	bool (*changed)(app *a, bool shown);
	/* Its frame, under the lock's scrim and panel */
	void (*draw)(app *a);
	/* Auto Off while it is locked, whoever locked it: its own power rule
	 * (MP4's mp4_power, which over a game stops the game first) */
	void (*power)(app *a);
} mk_live;

/* MP4's own keys' lock: over `live` */
void mk_lock_live(app *a, const mk_live *live);
/* Over a game Diatom paused for it (PAUSED for=lock), over `frame`, the
 * paused frame as the in-game menu has it (Diatom's preview), blurred, under
 * scrim.game as the screens over a paused game have it (paused_backdrop);
 * NULL for none, the theme's ground then. `frame` is the caller's still,
 * unchanged. True when Auto Off came while it was locked, for the caller to
 * stop the game and turn the handheld off as its menu does; false once it is
 * opened */
bool mk_lock_game(app *a, SDL_Texture *frame);
/* The same over a program of its own (OpenBOR, a port, your PICO-8), in
 * the launcher portkeys started for it alone with the program stopped
 * (--port-menu TAG GAME --lock, src/portmenu.h): Hold to Unlock read from
 * the database first, as mk_init reads it, the chords' hooks left alone
 * (MENU's chords there are portkeys's). Over `frame`, the program's last
 * frame as the in-game menu over it has it (src/portmenu.h's
 * PORT_MENU_STILL), blurred, as over a game; NULL for none, the theme's
 * ground then. True when Auto Off came while it was locked, for the caller
 * to say POWER; false once it is opened */
bool mk_lock_port(app *a, SDL_Texture *frame);
/* POWER clicked with music playing (src/powerhold.h) locks the same way: on
 * a screen of the launcher's through plat_power_on_music's hook (mk_init),
 * over a game as Diatom paused for it (PAUSED, "power"). The next lock is
 * that one's, for the log */
void mk_lock_by_power(void);
/* How many times the lock has been opened again since the start */
unsigned mk_unlocks(void);
/* While the tutorial runs: the lock's chord locks nothing, and is counted
 * for its lock lesson instead (mk_tour_locks), which locks a stand-in on its
 * stage (the Pixel 2 test of 1.1.1-test.3: the lesson locked the launcher).
 * The screenshot's chord is as on any screen, and counted too
 * (mk_tour_shots): it is MENU pressed, which Settings asks for, and a chord
 * leaves no MENU press of its own (the Brick test of 1.1.1-rc.3). */
void mk_tour(bool on);
unsigned mk_tour_locks(void);
unsigned mk_tour_shots(void);

/* For a host shot: the lock's panel over the screen drawn so far, blurred
 * as MENU+L2 has it (`k`, 0 to 1, the unlock's hold), and the notice as the
 * screenshot leaves it */
void mk_lock_shot(app *a, float k);
void mk_notice_shot(app *a);

#endif
