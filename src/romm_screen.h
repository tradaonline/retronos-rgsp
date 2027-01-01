/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMM_SCREEN_H
#define ZYPEROS_ROMM_SCREEN_H

/* RomM on the handheld (src/romm.h): MENU > Downloads > Settings > RomM,
 * and a RomM game's save around its play. The code is src/romm_screen.c. */
#include "app.h"

/* The page: the server, the pairing, the library, the downloads */
void romm_screen(app *a);

/* Downloads' two rows (src/dl_screen.c): the library, and Save Sync; and
 * what each row says at its right */
void romm_library(app *a);
void romm_sync_page(app *a);
#include <stddef.h>
void romm_row_values(char *lib, size_t ln, char *sync, size_t sn);
/* Save Sync's row has its tick: paired, nothing waits, and it synced */
bool romm_sync_ok(void);
/* The hub has room for the server's panel at its right, and is paired */
bool romm_hub_side(void);
/* That panel, at (px, top), colw by h */
void romm_hub_panel(app *a, int px, int top, int colw, int h);

/* --romm SCREEN: one of the pages on a made-up catalog (src/shots.c) */
extern const char *shot_romm;
void romm_shot(app *a);

/* Every frame from the shelf's loop: a save sent behind it settled, and
 * what waited for the network started once it is back */
void romm_tick(void);
/* Mark queued RomM sync/download work pending so romm_tick wakes on the shelf */
void romm_queue_wake(void);

/* Drop the cached view of which RomM games are on the card (after a game
 * is deleted or the shelves are rescanned) so the next draw re-stats disk. */
void romm_card_invalidate(void);

/* Before a game of shelf `s` starts: its save fetched from RomM when the
 * server's is newer, behind a panel, and the player asked when both
 * changed; then its resume point, the auto state at `state_path`, fetched
 * when RomM's is the newer (src/rommstate.h). Nothing for a game that did
 * not come from RomM. Returns true when a newer battery save was fetched
 * from RomM without a matching newer auto state (so caller skips older
 * local auto state). */
bool romm_before_game(app *a, const system_cfg *s, const char *file, const char *saves_dir,
                      const char *state_path);
/* After it ended: its save sent behind the shelf when it changed, and its
 * state marked to go from the shelf after it */
void romm_after_game(const system_cfg *s, const char *file, const char *saves_dir,
                     const char *state_path);

#endif
