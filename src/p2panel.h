/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_P2PANEL_H
#define ZYPEROS_P2PANEL_H

#include <SDL.h>
#include <stdbool.h>

/* The Player 2 page (src/p2.h), a panel over the paused game in the in-game
 * menu's style *(my pick in the Player 2 Row lab, 2026-12-10: one page, the
 * heading is the choice)*. Its top is the choice of who plays player 2 where
 * a heading would be: Off, Same Buttons and a friend's phone (Computer on the
 * cable), raised slabs in **menu** type, the cursor's filled with **accent**
 * and gliding there in **quick**, the one in force with the option list's
 * tick, one that cannot be taken now in **text-dim**; a rule under them.
 *
 * Under it the body of the choice under the cursor, always at the size of
 * the phone's page with its code (944 wide, the code's square at the left),
 * so the panel never changes size as the cursor moves: a line of two in
 * **meta** **text-dim** that says what it is; at the left the code, or in its
 * place a tile with a picture of the choice; beside it the column. With the
 * code, laid out as Wi-Fi File Transfer's screen lays out its code
 * (src/hotpanel.c): the network's name, its password or the game's PIN (the
 * PIN at title size, as the hot panel's), and the page's address under
 * them. Without, a sentence in **menu** **text** and a smaller one in
 * **meta** **text-dim**. Under either, a line for each player a friend can
 * be, at the column's foot, and the key legend at the panel's foot.
 * src/player2_screen.c builds what it says, opens and closes it as every
 * panel; this draws it. */

#define P2PANEL_STATUS 3          /* players 2 to 4 */
#define P2PANEL_CHOICES 3         /* Off, Same Buttons, the phone */

/* The picture in the code's place */
typedef enum { P2PIC_NONE, P2PIC_OFF, P2PIC_SAME, P2PIC_PHONE, P2PIC_COMPUTER } p2pic;

typedef struct {
	const char *heading;    /* drawn only where there are no choices */
	/* The choices at the top, the one under the cursor (`cur`), the one in
	 * force (`chosen`, its tick; -1 none) and those that cannot be taken */
	const char *choice[P2PANEL_CHOICES];
	int         nchoice, cur, chosen;
	bool        dead[P2PANEL_CHOICES];
	/* With no code: the picture in its place (dimmed: nothing to start it
	 * over), and the column's sentence and the small one under it */
	p2pic       pic;
	bool        pic_dim;
	const char *col_big, *col_small;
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
