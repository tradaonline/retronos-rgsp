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

/* Every frame from the shelf's loop: a save sent behind it settled, and
 * what waited for the network started once it is back */
void romm_tick(void);

/* Before a game of shelf `s` starts: its save fetched from RomM when the
 * server's is newer, behind a panel, and the player asked when both
 * changed. Nothing for a game that did not come from RomM. */
void romm_before_game(app *a, const system_cfg *s, const char *file, const char *saves_dir);
/* After it ended: its save sent behind the shelf when it changed */
void romm_after_game(const system_cfg *s, const char *file, const char *saves_dir);

#endif
