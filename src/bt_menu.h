/* SPDX-License-Identifier: GPL-3.0-only */
/* The Bluetooth screen, minus the screen.
 *
 * State and row building only. This file must never include SDL: a build
 * function has to be callable with no renderer and no device, and
 * tools/menu-check.c links it directly to prove it. The first version of this
 * screen built its rows inside main.c, which meant nothing could check them.
 *
 * The half that needs a screen - bt_screen - stays in main.c, the same split
 * wifi_menu.h describes.
 */
#ifndef ZYPEROS_BT_MENU_H
#define ZYPEROS_BT_MENU_H

#include "bt.h"
#include "menu.h"

#define BT_CURSOR_TOGGLE (-1)
#define BT_CURSOR_PORT   (-2)
#define BT_CURSOR_LAYOUT (-3)

typedef struct {
	bt_device dev[BT_MAX];
	int       n;
	int       cursor;      /* index into dev, or BT_CURSOR_* */
	int       top;         /* first device shown, for a list that scrolls */
	bt_state  state;
	bool      scanning;
	bool      pad_shown;
	int       pad_port;    /* 1 = Player 1, 2 = Player 2 */
	int       pad_layout;  /* 0 = Nintendo, 1 = Xbox */
	char      note[96];    /* what just happened; empty for the key legend */
	char      vals[BT_MAX][32];
} bt_ui;

/* Rows are: the on/off toggle, the devices, a rule, then a footer. `max` is
 * the size of `out`; the device list is truncated rather than overrunning it. */
int bt_menu_build(const bt_ui *u, menu_row *out, int max, int visible);

/* The footer text for the current cursor: what just happened if anything did,
 * otherwise what the buttons do HERE. A pairs a device that is only in range
 * and connects one already bonded, and X has nothing to forget until it is -
 * so a fixed legend would be wrong two rows out of three. */
const char *bt_menu_footer(const bt_ui *u);

#endif
