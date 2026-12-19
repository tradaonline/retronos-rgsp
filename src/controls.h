/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_CONTROLS_H
#define ZYPEROS_CONTROLS_H

#include <stdbool.h>
#include <stddef.h>

#include "menu.h"
#include "portdoc.h"
#include "remap.h"
#include "hotkeys.h"
#include "device/profile.h"   /* dev_chords */

/* Every button, and what it does where: the one place ON THE DEVICE that says
 * so. Eric's, 2026-09-18.
 *
 * The controls that need it most are the ones no screen announces. SELECT
 * opens MP4 from anywhere, the volume keys and F1/F2 work everywhere, and Y
 * sets the play mode on one MP4 screen of four. Each of those is learned, or
 * read in a README that is not on the Brick. This page is where a player who
 * has only the handheld can look them up.
 *
 * The device is the source. The README's Controls section is a summary and
 * docs/guide.md is the long version, but this is what the hardware in the
 * player's hands says, and it is the copy that cannot be out of date by being
 * on a different device.
 *
 * Split out of main.c, the way sys_menu.c is: no SDL here, so
 * tools/controls-check.c can link it and read what these pages contain
 * without a renderer. */

/* Six pages, because six rows is what a panel holds under its heading and
 * the shelf's seven buttons do not fit on one: the pad and the shoulders move
 * you, the face buttons act on what you moved to. In a game has two, the
 * game's own keys and the hotkeys (SELECT and a shoulder, 2026-11-07). Which
 * page of the six is said at the heading's right, "2 / 6", as every panel of
 * pages says it (DESIGN.md 11.3); there is no footer. */
typedef enum {
	CTL_MOVING, CTL_SHELF, CTL_GAME, CTL_HOTKEYS, CTL_MP4, CTL_ANYWHERE, CTL_PAGES
} ctl_page;

/* Room for the longest page and its footer, with a little spare. */
#define CTL_MAX_ROWS 10

/* What a page is called, under the heading, in the language that is on
 * (src/i18n.h); S_CONTROLS_HEADING is the heading's "Controls: %s". */
const char *ctl_page_name(ctl_page p);

/* One page's rows, any note included, and how many there are.
 * Every button the Brick has is named on some page, and no page names one
 * twice - what tools/controls-check.c holds this to. A button can appear on
 * two pages when it does two things: A opens a game on the shelf and pauses a
 * track in MP4. */
int ctl_rows(ctl_page p, menu_row *out);

/* The device's chords (its profile's, src/device/profile.h): brightness as
 * FUNCTION with the volume keys on a device with no brightness keys of its
 * own (the Pixel 2), where the Brick's pages say F1/F2 and MP4's lock is
 * FUNCTION with both; MENU+START for Home where zyhome runs; and L2+R2
 * flashing the battery on lights of the device's own, which the shelf's
 * page then says. The Brick's until it is set. */
void ctl_set_chords(const dev_chords *c);

/* ---------- in a game: the in-game menu's Controls row ---------------------
 *
 * Every control that works in the game being played, on its system and its
 * core (2026-11-06, picked in docs/design/mock/controls-lab.html): the
 * system's buttons first, a page of its own for what a system adds (the
 * Nintendo 64's C buttons, the DS's stylus), then In a game, the hotkeys.
 * Nothing that does not work right now. By button, as the home's pages are:
 * the handheld's button at the left, what it does at the right.
 *
 * The buttons are the core's own names for the RetroPad's, measured from
 * the pinned cores on 2026-11-06, put through the system's map| line and its
 * turbo exactly as Diatom is (src/resident.c): the map first, then the
 * turbo, a later pair winning. So the page cannot say what the pad does
 * not: a Neo Geo Pocket's X is a turbo B, because its core reads the A cap
 * as its B.
 *
 * Built when the page opens, never in a game. */

/* the system's two at most, its own, Hotkeys, In a game */
#define CTL_GAME_PAGES 5

typedef struct {
	const char *tag;          /* the system's, e.g. "MD" */
	const char *name;         /* its name, for the heading */
	const char *short_name;   /* the home's short label, for a long name */
	const char *map;          /* its map| spec, "" for none */
	const char *turbo;        /* its turbo map, NULL or "" for none */
	const char *ext;          /* the game file's extension, without the dot */
	/* Whether a heading fits beside the page count, measured with the font
	 * by the launcher; NULL counts characters instead (19 at most) */
	bool      (*fits)(void *ctx, const char *head);
	void       *ctx;
	/* A program of its own, not a game Diatom runs (OpenBOR,
	 * src/portmenu.h): its In a game page has no hotkeys, and POWER ends it */
	bool        port;
	/* What a Nintendo 64 game's controller holds, "Rumble Pak" or
	 * "Controller Pak", as the in-game menu's Pak row says it: the C
	 * buttons page says which, and where to change it. NULL is the Rumble
	 * Pak, ZyperOS's default. */
	const char *accessory;
	/* A port from the Ports shelf, PortMaster's own app among them: what its
	 * files say (src/portdoc.h). Its pages are then the port's and not a
	 * system's (below); NULL for anything else. The caller's, held for as
	 * long as the pages are. */
	const port_doc *doc;
	/* The pages the in-game menu's Controls tab opens from its Hotkeys row:
	 * none of the system's buttons, which the tab shows; the rest as ever */
	bool        no_buttons;
	/* What the d-pad is in this game, on a system whose D-pad as Stick is
	 * one switch per game (src/remapstore.h: the N64, the Dreamcast, the
	 * PlayStation; not the PSP, whose R2 turns it in the game, and its
	 * page says so). CTL_STICK_TABLE (0) says what the table says;
	 * CTL_STICK_OFF the d-pad is the d-pad, which goes without saying, and
	 * the N64's C buttons page has no SELECT then the d-pad; CTL_STICK_ON
	 * the d-pad row says the stick (the N64's Control Stick, the others'
	 * analog stick). */
	int         stick;
	/* The core the game runs on, its own or its shelf's (core_game_get):
	 * a system whose two cores give a button different work says the
	 * running one's (the GBA's L2 and R2, mGBA's own turbo, nothing on
	 * gpSP). NULL says the system's first table, its default core's. */
	const char *core;
} ctl_game;

enum { CTL_STICK_TABLE, CTL_STICK_OFF, CTL_STICK_ON };

/* What a page's rows point into: its heading and the values a pair of rows
 * became ("Turbo A/B"), in the language that is on. The caller's, as
 * menu_row holds pointers. */
typedef struct {
	char head[48];
	char key[CTL_MAX_ROWS][16];
	char val[CTL_MAX_ROWS][64];
	char note[96];
} ctl_buf;

/* The hotkeys the Hotkeys pages say, the player's (src/hotkeys.h): Every
 * Game's on the home's page, the game's in force on a game's. NULL is
 * ZyperOS's own, as before it is set. */
void ctl_set_hotkeys(const hk_table *t);

/* ---------- the pages in glyphs (DESIGN.md 11.9) ----------------------------
 *
 * A page's button column is drawn as the handheld's own glyphs, each
 * handheld's (src/ds/button.h: the Pixel 2's SE and ST faces and MENU's
 * dots, the Brick's square and play keys and its MENU word), "+" for held
 * together and "," for one press after the other. The rows above stay words
 * ("SELECT+R1", "MENU, X", "Left/Right"), what the checks read; the screens
 * that draw a page turn each row whose label is buttons into a key label
 * (menu.h's MENU_KEYS_MARK) as they draw it. */

/* Room for one row's key label: the mark and the longest chord */
#define CTL_KEYS_MAX 32

/* `label` as buttons, MENU_KEYS_MARK and their names, into out (n bytes):
 * the d-pad's words its glyphs ("Left/Right" the d-pad's left and right
 * arms, "Up/Down" its up and down, "D-pad" the whole cross, "SELECT+D-pad"
 * SELECT with it), the volume rocker's word the rocker, and a chord of the
 * handheld's buttons by name as it is. False, out untouched, for words that
 * are no button (a port README's "Start", a note). Pure. */
bool ctl_keys_of(const char *label, char *out, size_t n);

/* ctl_keys_of on every row of a page that is buttons, in place: its label
 * points into keys[i] then. Notes, rules and words stay as they are. */
void ctl_glyph_rows(menu_row *rows, int n, char keys[][CTL_KEYS_MAX]);

/* How many pages this game has: always In a game, after the system's.
 *
 * A port (ctl_game.doc) has its own, in this order, each only when its
 * files say it: what its README says the buttons do ("Controls: Wordle"),
 * the keys its gptokeyb keymap types for them ("Keys: Wordle"), then In a
 * game - MENU, SELECT+START when gptokeyb runs (PortMaster's quit chord),
 * the volume, the brightness, POWER - and last About, what port.json says
 * to copy where (inst) and what the port is (desc), as prose. PortMaster's
 * own app has its buttons ("Controls: PortMaster") and Anywhere's. */
int ctl_game_pages(const ctl_game *g);

/* Whether page `page` is prose (a port's About): its rows are MENU_BODY
 * rows of whole paragraphs, which the launcher wraps to the panel and lets
 * scroll, as a synopsis does, where every other page is a table that must
 * sit still */
bool ctl_game_prose(const ctl_game *g, int page);

/* Page `page`'s rows and its heading in b->head ("Controls: Genesis"); the
 * caller says which page of how many at the heading's right ("1 / 3", as
 * every panel of pages does, DESIGN.md 11.3). Out of range is the first
 * page. */
int ctl_game_rows(const ctl_game *g, int page, menu_row *out, ctl_buf *b);

/* Whether a system has a page of its buttons here: false for one this table
 * does not know, and for a system run by an emulator of its own ("run:") with
 * no in-game menu over it - every one but OpenBOR, which has the menu
 * (src/portmenu.h). */
bool ctl_game_known(const char *tag);

/* Whether a system's core keeps save states, so its in-game menu has a quick
 * slot and SELECT+R1 and SELECT+L1 save and load it: every system Diatom
 * runs but ScummVM and J2ME, whose cores keep none (FreeJ2ME-Plus's
 * retro_serialize_size is 0, read 2026-11-07). Diatom asks the core too, and
 * under SELECT gives a core with none its R1 and L1 (diatom/src/chord.h). */
bool ctl_has_states(const char *tag);

/* Whether a system's games can hear the Microphone hotkey (src/hotkeys.h):
 * the DS's, whose core opens libretro's microphone as a game reads its own.
 * Its pages list the hotkey; every other system's leave it out, as Diatom
 * leaves SELECT+Y the game's there. */
bool ctl_has_mic(const char *tag);

/* Two values said as one, the way the pages pair buttons: "Turbo A" and
 * "Turbo B" are "Turbo A/B", "L trigger" and "R trigger" "L/R trigger", the
 * same twice is itself, and anything else "C/B". Into out (cap bytes);
 * false when it does not fit. Pure, for the check. */
bool ctl_pair_value(const char *a, const char *b, char *out, int cap);


/* ---------- remapping: what a system offers (src/remap.h) --------------------
 *
 * The choices a button can be given on a system, from the same table the
 * pages are: the system's labelled targets, faces first (ordered by the
 * handheld cap that gives each under `map`, the system's map| spec, NULL or
 * "" for none, so the Dreamcast reads A, B, X, Y and the PlayStation circle,
 * cross, triangle, square), then the shoulders, Start and Select in the
 * order of the table, then Turbo of each face in the same order, then
 * Nothing. A slot that says what Diatom does with the handheld's button
 * (the PSP's R2, the d-pad as the stick) is no button of the core's and no
 * choice. `core` is the game's (ctl_game's), NULL for the system's default.
 * Into out, at most max; the count. 0 for a system this does not know. */
int ctl_remap_choices(const char *tag, const char *ext, const char *core, const char *map,
                      rm_choice *out, int max);

/* A choice as the core names it, in the language that is on: its name (shapes
 * for the PlayStation and the PSP), "Turbo %s", or the Nothing string; ""
 * for a target the core names nothing (an NES game's L1, the PSP's R2). */
void ctl_remap_say(const char *tag, const char *ext, const char *core, rm_choice c,
                   char *out, size_t n);

/* The layout where each face cap gives the button it names, in letters, for
 * a system whose faces are lettered A, B, X, Y in the table and carry at
 * least two of them out of place: the Dreamcast, the Saturn, the Neo Geo
 * Pocket and its Color. letters is the identity with the faces written.
 * False for the rest (shapes, numbers, letters already in place). */
bool ctl_letter_layout(const char *tag, rm_table *letters);

#endif
