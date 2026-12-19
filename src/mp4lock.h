/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_MP4LOCK_H
#define ZYPEROS_MP4LOCK_H

#include <stdbool.h>

#include "design.h"
#include "inbutton.h"

/* MP4's lock screen, the rules alone: what a press does while locked.
 *
 * mine, 2026-11-05: while locked every button is blocked, POWER included,
 * and one clear gesture unlocks - SELECT and START held together for
 * hold-unlock (MP4_UNLOCK_MS). MP4's pocket lock before it let power and
 * volume through (Eric's call, 2026-09-30: powering off is far more common
 * than pocketing a handheld). A pocket presses power as easily as anything
 * else, so now it does not get through; what cannot be stopped is the power
 * chip's own cut-off, about ten seconds of holding POWER, which no software
 * sees.
 *
 * THE VOLUME KEYS GET THROUGH, mine, 2026-11-06: the volume changes
 * while locked. The same steps and the same bar as on every other screen
 * (src/osdbar.h). A volume key in a pocket changes how loud it is and
 * nothing else, which is the one press a locked player is worth answering:
 * turning it down without unlocking. With music the screen is dark, so a
 * volume press lights it for as long as the bar shows - hold-bar after the
 * last press and the bar's fade-out after that (MP4_VOLUME_LIT_MS) - and a
 * key held keeps it lit; then it goes dark again. What it lights is the lock
 * screen, with the bar over it: nothing else gets through. Over a video the
 * picture is on anyway, so a volume press brings no lock panel over it,
 * only the bar (mp4lock_lit says the panel, mp4lock_awake the light).
 *
 * Two keys held together for two whole seconds, which a pocket or a bag
 * almost never does - it presses one key at a time. I picked the pair
 * (SELECT + START over L1 + R1), 2026-11-05. The pair has to be
 * let go once after locking before it counts, so a hold that runs on past
 * the lock does not unlock it again.
 *
 * DARK UNTIL UNLOCKED, also my pick, but for the way out: the lock screen
 * shows for a moment when it locks (MP4_SHOW_MS), so locking is seen to
 * happen and the way out is read, and again for the same moment at every
 * press of a blocked button - mine, 2026-11-09: that pop-up at every press
 * of any button while the screen is locked, not only once. A press
 * that does nothing says why and how to open it, rather than nothing; a key
 * held lights it once, as it goes down, so a pocket leaning on one does not
 * keep the screen on. Then it shows while the pair is held, with the bar
 * filling, and while the volume bar shows. Pure: no clock and no input of
 * its own, so tools/mp4lock-check.c can walk it.
 *
 * THE SAME PAIR LOCKS, mine, 2026-11-09: SELECT + START pressed together on
 * an MP4 screen locks it, as X does, so one gesture locks and unlocks. SELECT
 * alone still closes MP4, which it did on its press: it now does it as it is
 * let go, since a SELECT pressed a moment before START is the start of the
 * pair (mp4chord below).
 *
 * POWER WITH MUSIC PLAYING (1.1.2, src/powerhold.h): a click of POWER is
 * what locks it then, and a hold of it turns the handheld off, for every
 * player. So under the lock, music playing, POWER is no blocked button: as it
 * goes down the lock screen lights, with a line saying how to turn it off
 * ("Hold POWER to turn off", for a player on Press who clicked as for a
 * power-off), and stays lit while it is held and for the pill's life after,
 * as a volume key keeps it lit for its bar; the hold done turns the handheld
 * off through the lock, as Auto Off does (the caller's, src/menukeys_screen.c,
 * since the platform says which press was music's). With no music POWER is
 * blocked, as before.
 *
 * START ALONE TURNS, since 2026-11-19 (START changes it, as on the
 * launcher): MP4's shelf's View, and Now Playing's Player
 * Look (DESIGN.md 11.67). As SELECT does, as it is let go and only when
 * SELECT never joined it: a START pressed a moment before SELECT is the
 * start of the pair, and locks without turning anything first. */

#define MP4_UNLOCK_MS     ((unsigned)DS_MS_HOLD_UNLOCK)
#define MP4_SHOW_MS       ((unsigned)DS_MS_HOLD_LOCK_LIT)
#define MP4_VOLUME_LIT_MS ((unsigned)(DS_MS_HOLD_BAR + DS_MS_FADE_OUT))
#define MP4_UNLOCK_A      IN_SELECT
#define MP4_UNLOCK_B      IN_START

typedef struct {
	bool     locked;
	/* How long the pair is held to unlock, ms: MENU > System > Hotkeys'
	 * Hold to Unlock (src/menukeys.h); 0 for MP4_UNLOCK_MS */
	unsigned hold_ms;
	bool     armed;        /* the pair has been let go since locking */
	unsigned held_from;    /* both down together since then; 0 not */
	unsigned lit_until;    /* the lock screen is lit until then */
	unsigned vol_until;    /* the screen is on for the volume bar until then */
	unsigned now;
	/* Music plays: POWER lights the lock screen with how to turn off, and
	 * its hold turns the handheld off (above). The caller's, each pass */
	bool     music;
} mp4lock;

/* The buttons that get through the lock: the volume keys, and only them.
 * The caller acts on these as it would unlocked, and on nothing else (and on
 * POWER's hold with music playing, above). */
bool mp4lock_passes(in_button b);

/* Lock, at `now`. `pair_down` is whether SELECT and START are both down right
 * now, which makes the pair count only after it is let go. */
void mp4lock_engage(mp4lock *l, unsigned now, bool pair_down);

/* One pass while locked: what is down and what was pressed this pass, all
 * buttons, as the input layer reports them. True when this pass unlocked. */
bool mp4lock_step(mp4lock *l, unsigned now, const bool down[IN_COUNT],
                  const bool pressed[IN_COUNT]);

/* How far the unlock hold has got, 0 to 1; 0 with no hold. */
float mp4lock_progress(const mp4lock *l);

/* Whether the lock panel should show now: as it locks, and while the pair is
 * held. */
bool mp4lock_lit(const mp4lock *l);

/* Whether the screen should be on now, with no video to keep it on: the lock
 * panel showing, or the volume bar. */
bool mp4lock_awake(const mp4lock *l);

/* How long until mp4lock_lit or mp4lock_awake changes by itself, in ms, or
 * (unsigned)-1 when neither will - for the caller's next wake. */
unsigned mp4lock_next(const mp4lock *l);

/* SELECT on an MP4 screen, unlocked: alone, or the first of the pair. */
typedef struct {
	bool select;           /* SELECT pressed alone and still down */
	bool start;            /* START pressed alone and still down */
} mp4chord;

typedef enum {
	MP4C_NONE,
	MP4C_SELECT,           /* SELECT let go with START never down: close MP4 */
	MP4C_LOCK,             /* SELECT and START down together: lock */
	MP4C_START,            /* START let go with SELECT never down: turn */
} mp4c_said;

/* One pass, with what is down and what was pressed in it. The pair counts
 * when either goes down while the other is down, whichever came first, and
 * once: the SELECT or START under it then does nothing as it is let go. A
 * SELECT or START that was down before the screen's first pass (the one that
 * opened MP4) is not this screen's, and is nothing. */
mp4c_said mp4chord_step(mp4chord *c, const bool down[IN_COUNT],
                        const bool pressed[IN_COUNT]);

#endif
