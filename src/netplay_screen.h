/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_NETPLAY_SCREEN_H
#define ZYPEROS_NETPLAY_SCREEN_H

/* Rollback Netplay page and overlays over the paused game (src/netplay.h). */
#include "app.h"
#include "netplay.h"

typedef enum {
	NETPLAY_PAGE_BACK,
	NETPLAY_PAGE_LINKED,
	NETPLAY_PAGE_QUIT
} netplay_page_end;

typedef enum {
	NETPLAY_HELD_ON,
	NETPLAY_HELD_QUIT,
	NETPLAY_HELD_STOPPED
} netplay_held_end;

typedef enum {
	NETPLAY_LOST_ALONE,
	NETPLAY_LOST_QUIT,
	NETPLAY_LOST_STOPPED
} netplay_lost_end;

netplay_page_end netplay_page(app *a, SDL_Texture *bg, const char *core, const char *game);
netplay_held_end netplay_held(app *a, SDL_Texture *bg);
netplay_lost_end netplay_lost_ask(app *a, SDL_Texture *bg);
bool             netplay_row_has_wifi(void);
void             netplay_game_end(app *a);
void             netplay_setup(void);

#endif
