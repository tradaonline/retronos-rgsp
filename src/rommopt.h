/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMOPT_H
#define ZYPEROS_ROMMOPT_H

#include <stdbool.h>

/* How RomM's save sync goes: the six choices on Save Sync (MENU > Games >
 * Downloads > Save Sync), each changed there with left and right and kept
 * in the device database under "romm.opt.<name>". Read where the sync
 * decides (src/rommsave.c, src/rommstate.c, src/romm_screen.c); none of
 * them starts anything, so a change costs nothing until the next game or
 * the next waiting save.
 *
 *   before   Get the Newest | Don't Ask RomM: before a game, RomM's save
 *            fetched when it is the newer, or the card's played as it is
 *   after    Send It | Don't Send: after a game, the save sent (or kept
 *            waiting for Wi-Fi), or left on the card. Saves that already
 *            wait stay waiting, and go once it is Send It again.
 *   both     Ask Me | Keep This One | Use RomM's: both sides changed since
 *            the last sync; the loser is kept in Saves/.romm-backup either
 *            way
 *   backups  1 | 3 | 5 | 10 older saves (and resume points) kept aside
 *   states   On | Off: resume points (src/rommstate.h) synced at all
 *   phone    Saves Only | Saves and States | Nothing: on a phone's USB
 *            tethering (net_via_phone), which is the owner's mobile data
 *
 * The defaults are the choices Save Sync showed when they could not be
 * changed, and Saves Only on a phone. */

typedef enum { ROMMOPT_BEFORE, ROMMOPT_AFTER, ROMMOPT_BOTH, ROMMOPT_BACKUPS,
               ROMMOPT_STATES, ROMMOPT_PHONE, ROMMOPT_COUNT } rommopt;

enum { ROMMOPT_BOTH_ASK, ROMMOPT_BOTH_HERE, ROMMOPT_BOTH_ROMM };
enum { ROMMOPT_PHONE_SAVES, ROMMOPT_PHONE_ALL, ROMMOPT_PHONE_NONE };

/* An option's choice: 0 .. rommopt_choices(o) - 1 */
int  rommopt_get(rommopt o);
int  rommopt_choices(rommopt o);
/* The next (+1) or the last (-1) choice, wrapping, kept */
void rommopt_step(rommopt o, int d);

/* What they mean where the sync asks */
bool rommopt_pull_saves(void);     /* before a game */
bool rommopt_push_saves(void);     /* after one, and those that wait */
int  rommopt_keep(void);           /* backups of a game */
/* Over the network there is now: saves at all, resume points at all */
bool rommopt_saves_now(void);
bool rommopt_states_now(void);

/* Pure, for the checks: the option `o` set to `v` as the database keeps it,
 * read back (an unknown or out of range one is the default) */
int  rommopt_read(rommopt o, int stored);

#endif
