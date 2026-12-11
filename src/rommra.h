/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMRA_H
#define ZYPEROS_ROMMRA_H

#include <stdbool.h>

/* RomM told to bring the account's RetroAchievements progress again after
 * the launcher earned something, so RomM's library (here and on the web)
 * shows it without waiting for RomM's own schedule. RomM only shows
 * progress; the unlocks themselves go to RetroAchievements from the
 * launcher (src/raqueue.h), and RomM asks RetroAchievements.
 *
 * An unlock marks it due ("romm.ra.due" in the device database, so a power
 * off keeps it). On the shelf (romm_tick), with Wi-Fi, once RetroAchievements
 * has every unlock (none owed, none being sent) and nothing else of RomM's
 * is going, one POST /api/users/<id>/ra/refresh on a thread of its own;
 * never in a game. RomM answering (202), or refusing (no RetroAchievements
 * name, 404; a pairing without me.write, 401 or 403), ends it until the next
 * unlock; no answer keeps it due for the next look, a minute later at the
 * soonest (romm_tick). */

void rommra_due(void);
bool rommra_is_due(void);
/* Started when due and nothing stands in the way the caller knows of; the
 * caller checks RomM's own lanes. False when it did not start. */
bool rommra_step(void);
/* Settled once the thread ended; every pass of the shelf. True while one
 * runs. */
bool rommra_busy(void);
void rommra_poll(void);

#endif
