/* The game info screen's rows. See src/game_menu.h. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "game_menu.h"
#include "i18n.h"

int gi_rows(menu_row *out, const game_info *gi, bool net)
{
	int n = 0;

	/* THE GAME FIRST, THEN WHAT YOU CAN DO ABOUT IT. Eric's order, 2026-09-17,
	 * and it reverses the one this screen shipped with a day earlier.
	 *
	 * That first order led with what the cursor could act on, which is the
	 * right rule for a menu of actions and the wrong one here: this screen is
	 * opened to find out what a game IS. So the three that describe it come
	 * first - what it is about, when it came out, what kind of thing it is -
	 * and the two that do something follow.
	 *
	 * Synopsis leads and is still selectable, because the prose does not fit
	 * on a row and the row is how you get to it.
	 *
	 * Cheevos stays, below them, for the reason it is worth opening BEFORE a
	 * game rather than during one: seeing what there is to shoot for is part
	 * of deciding whether to start. Its count is also the one thing here that
	 * changes while you play.
	 *
	 * All three scraped rows are absent until a scrape has spoken for this
	 * game. Before that they would say "unknown" on every game on the card,
	 * which is a row asking to be ignored rather than a fact. A scrape that
	 * came back without a year or a genre simply says nothing; one that came
	 * back without prose says "none", the way the in-game Cheevos row does,
	 * because the difference between "not looked up" and "looked up, nothing
	 * there" is worth a word. */
	if (gi->scraped)
		out[n++] = (menu_row){ T(S_GAMEMENU_SYNOPSIS),
		                       gi->has_synopsis ? NULL : T(S_GAMEMENU_SYNOPSIS_NONE),
		                       gi->has_synopsis };
	if (gi->scraped && gi->year[0])
		out[n++] = (menu_row){ T(S_GAMEMENU_YEAR),  gi->year,  false };
	if (gi->scraped && gi->genre[0])
		out[n++] = (menu_row){ T(S_GAMEMENU_GENRE), gi->genre, false };
	/* The core, where the shelf offers more than one (1.0.7): the game's
	 * own, or the shelf's said as the shelf's, stepped here since
	 * 2026-11-27 (Left, Right or A: the shelf's, then each core) */
	if (gi->core[0])
		out[n++] = (menu_row){ T(S_SYSMENU_CORE), gi->core, gi->core_live };
	/* The file, brackets and all, the last fact (DESIGN.md 11.69): the
	 * shelf's title stops at the first bracket, and the brackets are how
	 * one copy is told from another - "(USA)" from "(Europe)", "(Rev 1)",
	 * "(Disc 2)", a hack's "(v1.1)". A fact, so too long for the row it
	 * slides as the page's other facts do (menu_row_moves), never cut. A
	 * set of discs says how many under it. */
	if (gi->file[0])
		out[n++] = (menu_row){ T(S_GAMEMENU_FILE), gi->file, false };
	if (gi->file[0] && gi->discs[0])
		out[n++] = (menu_row){ T(S_GAMEMENU_DISCS), gi->discs, false };
	/* The count opens the same list the in-game menu opens - which is where it
	 * comes from. Reading "4/54" and having nowhere to go with it is the
	 * question half-answered: which four, and what are the other fifty. A game
	 * with no set has nothing to open and says so. */
	out[n++] = (menu_row){ T(S_SYSMENU_CHEEVOS), gi->cheevos,
	                       gi->has_cheevos || gi->cheevos_unchecked };
	/* Favorite is back here, on 2026-11-08: Y on the shelf now starts a game
	 * fresh, so marking one moved to this page, Y on it or A on the row */
	if (gi->can_favorite)
		out[n++] = (menu_row){ T(S_CONTROLS_FAVORITE), gi->favorite ? MENU_KEY_Y_ON : MENU_KEY_Y_OFF, true };
	/* Add to Collection (DESIGN.md 11.56) beside it, the other list of the
	 * player's own: A opens the collections, a tick on each it is in, and
	 * New Collection under them (src/collect_screen.c) */
	if (gi->can_collect)
		out[n++] = (menu_row){ T(S_COLLECT_ADD), gi->collected[0] ? gi->collected : NULL, true };
	/* A game with a key of its own on the card (rms_game) shows its buttons
	 * here, after Favorite: A opens the Controls list for it alone, so a
	 * game kept apart from its system can be found and put right from the
	 * shelf, with no game running. Absent for every other game. */
	if (gi->own_buttons)
		out[n++] = (menu_row){ T(S_GAMEMENU_BUTTONS), T(S_GAMEMENU_THIS_GAME), true };
	/* WHAT THIS SCREEN NO LONGER SAYS, and why, because each was removed on a
	 * reason rather than to make the list shorter:
	 *
	 * (File was here once, and went as the game's name a second time with
	 * a region tag and an extension. It came back on 2026-11-21 for those
	 * tags: with them cut from every title, this page is the one place
	 * left to tell two copies of a game apart. See the File row above.)
	 *
	 * Size. The size of a cartridge ROM has no consequence on a card with room
	 * for a thousand of them, and it is not a number anybody acts on.
	 *
	 * Box Art, as a count of bytes. The cover is on the shelf behind this
	 * panel, so whether there is one is already answered by looking; Cover
	 * and Video below says what is missing, and its page shows the rest.
	 *
	 * Favorite. Y does it from the shelf, on both screens that have a cursor,
	 * and a second way to do the same thing is a second thing to keep working.
	 * The row also had to rebuild the Favorites shelf under its own cursor and
	 * decide whether the game it was describing had moved out from under it.
	 *
	 * Saves. The save carousel shows them when you load, which is the moment
	 * anyone cares, and it shows the actual frames rather than a count. This
	 * row was the only one here about your copy rather than the game, and it
	 * cost a stat of the whole slot set every time the screen opened.
	 *
	 * Players, and the rest of the scrape. The card carries publisher,
	 * developer, players, genres, ESRB and their score out of 20, and only
	 * genre is here. Measured over the 1,705 rows on 2026-09-17: ESRB is empty
	 * on 53% of them, which makes it a row that is blank half the time;
	 * players is 1-player on 1,008 of them and moot on a handheld nobody else
	 * is holding; publisher and developer run to 214 and 417 distinct values
	 * of pure trivia. They stay stored - re-scraping to add a column is an
	 * hour - and stay off this screen. */
	/* Cover and Video (DESIGN.md 11.34), the page that shows the cover and
	 * the video snap there are beside what the sources offer. Live with no
	 * network too: what is on the card is still shown there, a video still
	 * plays, and Before is still put back. Its value is what is missing. It
	 * was Get or Replace Box Art, which fetched one cover nobody saw first
	 * (2026-11-09: it did not say what it changed to, nor let one pick). */
	(void)net;
	if (!gi->own_art)
		out[n++] = (menu_row){ T(S_MEDIA_ROW),
		                       !gi->has_art ? T(S_MEDIA_VALUE_NO_COVER)
		                       : !gi->has_snap ? T(S_MEDIA_VALUE_NO_VIDEO) : NULL, true };
	/* PortMaster's own page in its place, to put a fresh copy over the one
	 * on the card (DESIGN.md 11.33): the way back from a PortMaster that
	 * will not start, its ports and their saves kept */
	else if (gi->can_reinstall)
		out[n++] = (menu_row){ T(S_PORTMASTER_REINSTALL_TITLE), NULL, true };
	/* Rename (DESIGN.md 11.41), a name typed on the keyboard for the game's
	 * file and all that goes by it, for a name no scrape can find: above
	 * Delete Game, which stays last. No value: the heading is the name. */
	if (gi->can_rename)
		out[n++] = (menu_row){ T(S_GAMEMENU_RENAME), NULL, true };
	/* DELETE GAME LAST (DESIGN.md 11.31): the game, its saves and states, its
	 * cover and video. Never where the screen opens, and never the end of a
	 * stray press: A on it only asks, and the question opens on Cancel. No
	 * value: what it takes is said by the question, where it can be read
	 * whole. */
	if (gi->can_delete)
		out[n++] = (menu_row){ T(S_GAMEMENU_DELETE), NULL, true };
	return n;
}

/* The in-game rows, carrying the display mode's current label. */
const char *const gm_layout_names[GM_LAYOUTS]  = { "stacked", "focus", "single" };
/* "Top Focus" rather than "Focus": the row has to say which screen is the big
 * one, and swapped it is the bottom - which Swap Screens says right under it. */
const char *const gm_layout_labels[GM_LAYOUTS] = { "Stacked", "Top Focus", "Single" };
static const str_id GM_LAYOUT_TEXT[GM_LAYOUTS] = {
	S_GAMEMENU_LAYOUT_STACKED, S_GAMEMENU_LAYOUT_FOCUS, S_GAMEMENU_LAYOUT_SINGLE
};

const char *gm_layout_label(int layout)
{
	return T(GM_LAYOUT_TEXT[layout >= 0 && layout < GM_LAYOUTS ? layout : 0]);
}

int gm_layout_index(const char *name)
{
	int i;

	for (i = 0; name && i < GM_LAYOUTS; i++)
		if (!strcmp(name, gm_layout_names[i])) return i;
	return 0;
}

void gm_quick_key(const char *tag, char *out, size_t n)
{
	snprintf(out, n, "quickslot.%s", tag ? tag : "");
}

int gm_quick_slot(const char *stored)
{
	int v = 0;

	if (!stored || sscanf(stored, "%d", &v) != 1 || v < 1 || v > GM_SLOTS)
		return GM_QUICK_DEFAULT;
	return v;
}

int gm_quick_step(int slot, int d)
{
	if (slot < 1 || slot > GM_SLOTS) slot = GM_QUICK_DEFAULT;
	return ((slot - 1 + d) % GM_SLOTS + GM_SLOTS) % GM_SLOTS + 1;
}

const char *gm_pak_option(const char *core)
{
	if (!core) return NULL;
	if (!strcmp(core, "parallel_n64")) return "parallel-n64-pak1";
	if (!strcmp(core, "mupen64plus_next")) return "mupen64plus-pak1";
	return NULL;
}

const char *gm_pak_value(const char *stored)
{
	return stored && !strcmp(stored, "memory") ? "memory" : "rumble";
}

const char *gm_pak_other(const char *value)
{
	return !strcmp(gm_pak_value(value), "memory") ? "rumble" : "memory";
}

const char *gm_pak_name(const char *value)
{
	return !strcmp(gm_pak_value(value), "memory") ? "Controller Pak" : "Rumble Pak";
}

/* In the library's database, beside the system's core options: pak.<TAG>.<the
 * game's file, as its shelf names it> */
void gm_pak_key(const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, "pak.%s.%s", tag ? tag : "", file ? file : "");
}

const char *gm_tab_name(int t)
{
	switch (t) {
	case GT_DISPLAY:  return T(S_GAMEMENU_TAB_DISPLAY);
	case GT_CONTROLS: return T(S_GAMEMENU_TAB_CONTROLS);
	/* The row's own word, the glossary's Achievements, in every language */
	case GT_ACHIEVEMENTS: return T(S_SYSMENU_CHEEVOS);
	default:          return T(S_GAMEMENU_TAB_GAME);
	}
}

int gm_tab_count(const gm_ui *u)
{
	return u->port ? GT_ACHIEVEMENTS : GT_TABS;
}

bool gm_ctltab(const gm_ui *u)
{
	return !u->port || u->port_buttons;
}

int gm_tab_rows(const gm_ui *u, gm_tab t, gm_row *ids)
{
	int n = 0;

	/* Over a program of its own (u->port), a game's tabs and places, with
	 * only what the stopped program can do: no states, discs, Player 2,
	 * cheats or achievements; Reset over your PICO-8 once it has drawn
	 * (CTRL-R, src/portmenu.h) */
	if (t == GT_GAME) {
		ids[n++] = GM_CONTINUE;
		if (!u->port) {
			ids[n++] = GM_SAVE;
			ids[n++] = GM_LOAD;
			if (u->undo) ids[n++] = GM_UNDO;
			if (u->quick) ids[n++] = GM_QUICK;
			if (u->discs > 1) ids[n++] = GM_DISC;
			if (u->player2) ids[n++] = GM_PLAYER2;
			if (u->link) ids[n++] = GM_LINK;
			if (u->netplay) ids[n++] = GM_NETPLAY;
			ids[n++] = GM_COREOPTS;
			if (u->cheats) ids[n++] = GM_CHEATS;
			ids[n++] = GM_CHEEVOS;
		}
		if (!u->port || u->port_reset) ids[n++] = GM_RESET;
		ids[n++] = GM_QUIT;
	} else if (t == GT_DISPLAY) {
		/* The picture's own rows: a game's, and your PICO-8's, whose script
		 * and shim draw them (u->port_display); no other program's picture
		 * is ZyperOS's to change */
		if (!u->port || u->port_display) {
			ids[n++] = GM_DISPLAY;
			/* What fills the room the mode leaves, under it (src/border.h) */
			if (u->border) ids[n++] = GM_BORDER;
			if (u->border && u->border_color) ids[n++] = GM_BORDER_COLOR;
			ids[n++] = GM_SHADER;
			/* Under its shader, and only while that is an old screen */
			if (u->strength) ids[n++] = GM_STRENGTH;
		}
		/* A DS game's three belong with the picture */
		if (u->screens && !u->port) {
			ids[n++] = GM_SCREENS;
			ids[n++] = GM_SWAP;
			ids[n++] = GM_STYLUS;
		}
		/* The whole screen's colors (DESIGN.md 11.42): after the game's
		 * own picture rows, the last of the picture, since they are the
		 * panel's and not this game's; a page, as On-Screen Stats under
		 * it has one. The panel's over any program too */
		if (u->screen_colors) ids[n++] = GM_SCREEN_COLORS;
		/* How fast it runs, over the game: last, as it is about the
		 * game's speed and not its picture; over your PICO-8 where
		 * portkeys draws it (u->port_hud) */
		if (!u->port || u->port_hud) ids[n++] = GM_HUD;
	} else if (t == GT_CONTROLS && !gm_ctltab(u)) {
		/* Over a program whose buttons are its own: its read-only pages
		 * (src/controls.c, src/portdoc.h), which a game's All Controls
		 * opens and the program's Controls row opened before its tabs */
		ids[n++] = GM_CONTROLS;
	}
	return n;
}

const char *gm_player2_value(p2_choice c, p2_state st, p2_link l)
{
	static char v[96];

	if (c == P2_CHOICE_PHONE && (st == P2_WAITING || st == P2_CONNECTED)) {
		snprintf(v, sizeof v, T(l == P2_CABLE ? S_PLAYER2_COMPUTER_STATE : S_PLAYER2_PHONE_STATE),
		         T(st == P2_CONNECTED ? S_PLAYER2_CONNECTED : S_PLAYER2_WAITING));
		return v;
	}
	if (c == P2_CHOICE_SAME) return T(S_PLAYER2_SAME);
	return T(S_MENU_OFF_TITLE);
}

const char *gm_link_value(link_state st)
{
	if (st == LINK_HOST_STARTING || st == LINK_HOST_WAITING) return T(S_LINK_VALUE_WAITING);
	if (st == LINK_LINKED) return T(S_LINK_VALUE_LINKED);
	if (st == LINK_LOST) return T(S_LINK_VALUE_LOST);
	return T(S_MENU_OFF);
}

const char *gm_netplay_value(netplay_state st, int player)
{
	if (st == NETPLAY_HOST_STARTING || st == NETPLAY_HOST_WAITING) return T(S_LINK_VALUE_WAITING);
	if (st == NETPLAY_LINKED) return T(player == 2 ? S_NETPLAY_VALUE_P2 : S_NETPLAY_VALUE_P1);
	if (st == NETPLAY_LOST) return T(S_LINK_VALUE_LOST);
	return T(S_MENU_OFF);
}

const char *gm_disc_value(const gm_ui *u, char *out, size_t n, bool (*fits)(const char *))
{
	if (u->disc_label && *u->disc_label && (!fits || fits(u->disc_label)))
		snprintf(out, n, "%s", u->disc_label);
	else
		snprintf(out, n, T(S_GAMEMENU_DISC_VALUE), u->disc + 1, u->discs);
	return out;
}

int gm_disc_step(int disc, int discs, int d)
{
	if (discs < 1) return 0;
	return ((disc + d) % discs + discs) % discs;
}

gm_row gm_x_row(void)
{
	return GM_QUIT;
}

int gm_row_at(const gm_ui *u, gm_tab t, gm_row id)
{
	gm_row ids[GM_MAX_ROWS];
	int n = gm_tab_rows(u, t, ids), i;

	for (i = 0; i < n; i++)
		if (ids[i] == id) return i;
	return -1;
}

int gm_rows(const gm_ui *u, gm_tab t, menu_row *out, gm_bufs *b)
{
	static const str_id label[GM_MAX_ROWS] = {
		S_GAMEMENU_CONTINUE, S_GAMEMENU_SAVE, S_GAMEMENU_LOAD, S_GAMEMENU_QUICK,
		S_GAMEMENU_DISPLAY, S_GAMEMENU_SHADER, S_HOTKEYS_ALL_CONTROLS, S_SYSMENU_CHEEVOS,
		S_GAMEMENU_RESET,
		S_GAMEMENU_QUIT, S_GAMEMENU_SCREENS, S_GAMEMENU_SWAP, S_GAMEMENU_STYLUS,
		S_GAMEMENU_PAK, S_PLAYER2_ROW, S_GAMEMENU_DISC, S_GAMEMENU_STRENGTH,
		S_GAMEMENU_UNDO, S_GAMEMENU_HUD, S_SYSMENU_CORE_SETTINGS,
		S_GAMEMENU_BORDER, S_GAMEMENU_BORDER_COLOR, S_CHEATS_ROW,
		S_SCREEN_TITLE, S_LINK_ROW, S_NETPLAY_ROW,
	};

	menu_row full[GM_MAX_ROWS];
	gm_row ids[GM_MAX_ROWS];
	int i, n;

	for (i = 0; i < GM_MAX_ROWS; i++) full[i] = (menu_row){ T(label[i]), NULL, true };
	full[GM_DISPLAY].value = u->dmode;
	full[GM_SHADER].value  = u->shader ? u->shader : T(S_MENU_OFF_TITLE);
	full[GM_STRENGTH].value = u->strength;
	full[GM_BORDER].value = u->border;
	full[GM_BORDER_COLOR].value = u->border_color;
	full[GM_HUD].value = T(u->hud ? S_MENU_ON_TITLE : S_MENU_OFF_TITLE);
	/* The look, as MENU > Display's row says it; A opens the page, and
	 * Left and Right do nothing, as there */
	full[GM_SCREEN_COLORS].value = u->screen_colors;
	/* A caption, left-aligned under its row as a paragraph's lines are */
	/* The slot's number alone: the row says what it is */
	snprintf(b->quick, sizeof b->quick, "%d", u->quick);
	full[GM_QUICK].value = b->quick;
	/* Over a program still starting, Continue goes on waiting for it */
	if (u->port && u->waiting) full[GM_CONTINUE].label = T(S_PORTLOAD_KEEP_WAITING);

	/* Most of a library has no set, and a row that says so plainly is better
	 * than one that is missing: "none" answers the question the player opened
	 * the menu to ask. Live whatever it says: A on it turns to the
	 * Achievements tab (1.0.5), which says in a sentence why there is no
	 * list, where it used to be quiet and do nothing. */
	if (u->total > 0)
		snprintf(b->cheevos, sizeof b->cheevos, "%d / %d", u->earned, u->total);
	/* Never played with a network, so nobody has asked whether it has any:
	 * said, and A on it says how it gets them (cheevos_unchecked_message) */
	else if (u->unchecked)
		snprintf(b->cheevos, sizeof b->cheevos, "%s", T(S_CHEEVOS_UNCHECKED));
	/* A file or a system the launcher has no hash for: said, quiet like
	 * "none", since no network will change it (ra_hash_support) */
	else if (u->no_hash != RA_HASH_OK) {
		snprintf(b->cheevos, sizeof b->cheevos, "%s",
		         T(u->no_hash == RA_HASH_NO_SYSTEM ? S_CHEEVOS_NOT_SYSTEM
		                                           : S_CHEEVOS_NOT_FILE));
	} else {
		snprintf(b->cheevos, sizeof b->cheevos, "%s", T(S_GAMEMENU_CHEEVOS_NONE));
	}
	/* While a cheat has been on in this game, its achievements wait for
	 * the next start with none, and the row says so over its count */
	if (u->cheats_paused)
		snprintf(b->cheevos, sizeof b->cheevos, "%s", T(S_CHEATS_ACH_PAUSED));
	full[GM_CHEEVOS].value = b->cheevos;
	/* How many cheats are on, or None */
	if (u->cheats_on > 0)
		snprintf(b->cheats, sizeof b->cheats, TN(S_CHEATS_ROW_ON, u->cheats_on), u->cheats_on);
	else
		snprintf(b->cheats, sizeof b->cheats, "%s", T(S_CHEATS_NONE));
	full[GM_CHEATS].value = b->cheats;
	full[GM_SCREENS].value = gm_layout_label(u->layout);
	full[GM_SWAP].value    = u->swap ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE);
	full[GM_STYLUS].value  = u->stylus ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE);
	full[GM_PAK].value     = u->pak;
	full[GM_PLAYER2].value = u->player2_value;
	/* Quiet with no adapter in, and saying why (DESIGN.md 12) */
	full[GM_LINK].value = u->link_quiet ? T(S_MENU_NEEDS_WIFI) : u->link_value;
	full[GM_LINK].live = !u->link_quiet;
	full[GM_NETPLAY].value = u->netplay_quiet ? T(S_MENU_NEEDS_WIFI) : u->netplay_value;
	full[GM_NETPLAY].live = !u->netplay_quiet;
	if (u->discs > 1)
		full[GM_DISC].value = gm_disc_value(u, b->disc, sizeof b->disc, u->disc_fits);
	/* X quits from anywhere on the page (gm_x_row), and Quit says so */
	full[GM_QUIT].value    = MENU_KEY_X;

	n = gm_tab_rows(u, t, ids);
	memset(b->choice, 0, sizeof b->choice);
	for (i = 0; i < n; i++) {
		out[i] = full[ids[i]];
		if (u->choice) b->choice[i] = u->choice[ids[i]];
		/* Display steps round on left and right and on A; so do Shader,
		 * the quick slot and the three for two screens. Strength steps
		 * on left and right alone. Every other row is plain. */
		/* Over a program (your PICO-8) Display only opens its list:
		 * Left and Right step nothing, as a step would start it again */
		b->sound[i] = (ids[i] == GM_DISPLAY && !u->port) || ids[i] == GM_SHADER || ids[i] == GM_QUICK ||
		              ids[i] == GM_SCREENS || ids[i] == GM_DISC ||
		              ids[i] == GM_SWAP || ids[i] == GM_STYLUS || ids[i] == GM_PAK ||
		              ids[i] == GM_HUD || ids[i] == GM_BORDER || ids[i] == GM_BORDER_COLOR
		              ? MENU_SND_RING
		              /* Strength stops at 10% and 100%, heard by whether it
		               * moved, and A does nothing on it */
		              : ids[i] == GM_STRENGTH ? MENU_SND_NO_A
		              /* Player 2's Left and Right turn Same Buttons, or deny
		               * while a friend's phone has player 2; A opens its page:
		               * each heard from its handler */
		              : ids[i] == GM_PLAYER2 ? MENU_SND_OWN : 0;
	}
	return n;
}
