/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_PLAYER2_SCREEN_H
#define ZYPEROS_PLAYER2_SCREEN_H

/* The Player 2 page (DESIGN.md 11.43, src/p2.h): one page over the paused
 * game whose top is the choice of who plays player 2, Off, Same Buttons or a
 * friend's phone (Computer on the cable), with the body of the choice under
 * the cursor; its rows and its view, and p2_ops, what Player 2 is done with
 * on the device. The code is src/player2_screen.c. */
#include "app.h"
#include "panel.h"

/* What the page shows, gathered: from src/p2.c and the hotspot, or made up
 * by a shot (--player2). `link` is the one it is on, or while off the one A
 * would start. */
typedef struct {
	p2_state    st;
	p2_link     link;
	bool        starting;   /* the hotspot coming up, or about to (A's wait) */
	bool        joining;    /* back from the hotspot, the Wi-Fi joining its network */
	bool        closing;    /* the stop's wait */
	unsigned    guests;
	int         players;
	const char *ssid, *pass, *qr, *url;
	/* The Wi-Fi network the handheld has joined (its name, "" for none),
	 * the game's PIN there, and the way Y takes (P2_NO_LINK: no Y) */
	const char *net, *pin;
	p2_link     other;
	/* The choices at the top: the phone among them where it is offered
	 * (plat_player2 and the game's core, p2_offered), Same Buttons on
	 * (`same`), and the one under the cursor (`cur`, a p2_choice) */
	bool        phone;
	bool        same;
	int         cur;
} p2_view;

/* Who plays player 2 as the view says it (p2_choice): a friend's phone while
 * its Player 2 is on, else Same Buttons when it is on, else nobody */
p2_choice p2_view_chosen(const p2_view *v);

/* What main.c uses of it; each is described where it is defined */
extern p2_view g_shot_p2_view;
void p2_panel(app *a, const char *heading, const menu_row *rows, int n, int sel,
              unsigned accent, mm_pose pose);
void p2_show(app *a, const p2_view *v);
void p2_setup(void);

#endif
