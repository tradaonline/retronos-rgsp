/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_P2PANEL_H
#define ZYPEROS_P2PANEL_H

#include <SDL.h>
#include <stdbool.h>

/* NES Player 2's page (src/p2.h), a panel over the paused game in the
 * in-game menu's style: its heading over a rule, and how a friend joins.
 *
 * On the handheld's own Wi-Fi, laid out as Wi-Fi File Transfer's screen
 * lays out its code (src/hotpanel.c): the QR code a phone's camera joins
 * by, large, at the left, the line over it that says the game opens, and
 * beside it the network's name, its password and the page's address for a
 * phone whose sign-in page does not open by itself. On the Wi-Fi network
 * the handheld has joined, the same: the code opens the page with the PIN,
 * and beside it the network's name, the PIN at title size as the hot
 * panel's, and the address to type with it. Otherwise one column:
 * the line that
 * says what to do (open retronosflip.local/play on the computer, what A will
 * start, what to plug in). Under either, a line for each player a friend can
 * be, and the key legend at the foot. src/main.c builds what it says, opens
 * and closes it as every panel; this draws it. */

#define P2PANEL_STATUS 3          /* players 2 to 4 */

typedef struct {
	const char *heading;
	unsigned    accent;     /* whose menu: the system's color, as the in-game menu's */
	const char *qr;         /* the code's text (captive_wifi_qr); NULL or "": none */
	const char *ssid;       /* beside the code */
	const char *pass;
	const char *ssid_what;  /* what each is: "Network", "Password" or "PIN" */
	const char *pass_what;
	bool        pass_big;   /* the second at title size: the PIN */
	const char *addr;       /* under them: "Or open 10.42.1.1/play" */
	const char *how;        /* the line that says what to do */
	/* A line per player: "Player 2" and "waiting" */
	const char *who[P2PANEL_STATUS], *state[P2PANEL_STATUS];
	int         nwho;
	const char *legend;     /* the key legend (src/keyhints.h) */
} p2panel;

/* Where the panel is, at rest, in the launcher's 1024x768 */
SDL_Rect p2panel_rect(const p2panel *p);

/* The panel at rest, its lift included: the caller's pass moves it */
void p2panel_draw(SDL_Renderer *r, const p2panel *p, bool lift);

#endif
