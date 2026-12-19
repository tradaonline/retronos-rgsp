/* What the two MENU-button menus contain. See src/sys_menu.h for why this is
 * a file of its own.
 *
 * No SDL, no device reads, no forks. Everything this needs arrives in sys_ui. */
#include <stdio.h>
#include <string.h>

#include "design.h"
#include "sys_menu.h"
#include "controls.h"
#include "homesys.h"
#include "i18n.h"
#include "uisound.h"

void sys_menu_auto_off_label(int seconds, char *out, size_t n)
{
	if (seconds <= 0)      snprintf(out, n, "%s", T(S_SYSMENU_AUTO_OFF_NEVER));
	else if (seconds < 60) snprintf(out, n, T(S_SYSMENU_AUTO_OFF_SECS), seconds);
	else                   snprintf(out, n, T(S_SYSMENU_AUTO_OFF_MINS), seconds / 60);
}

void sys_menu_saver_label(int seconds, char *out, size_t n)
{
	if (seconds <= 0) snprintf(out, n, "%s", T(S_MENU_OFF));
	else              sys_menu_auto_off_label(seconds, out, n);
}

const char *sys_menu_order_name(bool release)
{
	return T(release ? S_SYSMENU_ORDER_RELEASE : S_SYSMENU_ORDER_AZ);
}

const char *sys_menu_battery_name(int mode)
{
	return T(mode == 2 ? S_SYSMENU_BATTERY_TIME : mode == 1 ? S_SYSMENU_BATTERY_PERCENT
	                                                       : S_SYSMENU_BATTERY_BARS);
}

/* Three rows say the same thing when the radio is down, and they say it in
 * the value column rather than by vanishing: a row that disappears when it
 * cannot be used teaches nobody why. */
#define NEEDS_WIFI(on) ((on) ? NULL : T(S_MENU_NEEDS_WIFI))

int sys_menu_zyperos_rows(const sys_ui *u, pm_row *out)
{
	int n = 0, r;

	for (r = 0; r < PM_ROWS; r++) {
		/* Everything that needs the network, including both sign-ins: an
		 * account nobody can reach is a row that can only fail. Audio Output
		 * stays, since a cable and the speaker are still two places. */
		if (u->no_wifi && r == PM_WIFI) continue;
		/* Unless the files go over a cable, which needs no radio. */
		if (u->no_wifi && !u->cable_xfer && r == PM_XFER) continue;
		if (u->no_bt && r == PM_BT) continue;
		if (u->no_developer && r == PM_DEVELOPER) continue;
		if (u->no_devtools && r == PM_DEVTOOLS) continue;
		if (!u->update && (r == PM_UPDATE || r == PM_CHANNEL)) continue;
		if (u->no_lights && r == PM_LIGHTS) continue;
		if (u->no_charge_limit && r == PM_CHARGE) continue;
		if (u->no_usb_power && r == PM_USB) continue;
		if ((u->no_usb_power || u->no_usb_wait) && r == PM_USB_WAIT) continue;
		/* The screens' Shader where the device draws an old screen, and
		 * Strength only while they are one */
		if (u->no_shader && (r == PM_SHADER || r == PM_STRENGTH)) continue;
		if (u->no_strength && r == PM_STRENGTH) continue;
		if (u->no_screen_colors && r == PM_SCREEN) continue;
		/* Night Mode where the display has a table for it */
		if (u->no_night && r == PM_NIGHT) continue;
		/* Rumble where there is a motor ZyperOS runs */
		if (u->no_rumble && r == PM_RUMBLE) continue;
		/* Sticks where the driver can scale them */
		if (u->no_sticks && r == PM_STICKS) continue;
		/* Configurable FN toggle switch (hidden on devices without one) */
		if (!u->has_fn_switch && r == PM_FN_SWITCH) continue;
		out[n++] = (pm_row)r;
	}
	return n;
}

pm_tab sys_menu_tab_of(pm_row r)
{
	/* No default: -Wswitch names a row that has no tab */
	switch (r) {
	case PM_SEARCH: case PM_STATS: case PM_RANDOM: case PM_SCRAPER:
		return PT_GAMES;
	case PM_APPEARANCE: case PM_THEME: case PM_HOME:
	case PM_ORDER: case PM_HOMESYS: case PM_NAMES: case PM_BATTERY: case PM_SAVER: case PM_SHADER:
	case PM_STRENGTH: case PM_SCREEN: case PM_NIGHT:
		return PT_DISPLAY;
	case PM_AUDIO: case PM_CHANNELS: case PM_EQ: case PM_SOUNDS: case PM_MUSIC: case PM_RUMBLE:
		return PT_SOUND;
	case PM_USB_WAIT: case PM_WIFI: case PM_BT: case PM_XFER: case PM_USB:
	case PM_DEVELOPER:
		return PT_CONNECTIONS;
	case PM_CLOCK: case PM_HOURS: case PM_LANGUAGE: case PM_HOTKEYS: case PM_STICKS:
	case PM_FN_SWITCH: case PM_POWER: case PM_SLEEP:
	case PM_CHARGE: case PM_LIGHTS: case PM_STORAGE: case PM_UPDATE: case PM_CHANNEL:
		return PT_SYSTEM;
	case PM_ABOUT: case PM_CONTROLS: case PM_TOUR: case PM_DEVTOOLS:
		return PT_ABOUT;
	case PM_ROWS:
		break;
	}
	return PT_TABS;
}

const char *sys_menu_tab_name(pm_tab t)
{
	switch (t) {
	case PT_GAMES:       return T(S_SYSMENU_TAB_GAMES);
	case PT_DISPLAY:     return T(S_SYSMENU_TAB_DISPLAY);
	case PT_SOUND:       return T(S_SYSMENU_TAB_SOUND);
	case PT_CONNECTIONS: return T(S_SYSMENU_TAB_CONNECTIONS);
	case PT_SYSTEM:      return T(S_SYSMENU_TAB_SYSTEM);
	case PT_ABOUT:       return T(S_SYSMENU_TAB_ABOUT);
	case PT_TABS:        break;
	}
	return "Retronos";
}

int sys_menu_tab_rows(const sys_ui *u, pm_tab t, pm_row *out)
{
	pm_row all[PM_ROWS];
	int n = sys_menu_zyperos_rows(u, all), k, m = 0;

	for (k = 0; k < n; k++)
		if (sys_menu_tab_of(all[k]) == t) out[m++] = all[k];
	return m;
}

int sys_menu_system_rows(const sys_ui *u, sm_row *out)
{
	int n = 0, r;

	for (r = 0; r < SM_ROWS; r++) {
		if (!u->dslang && r == SM_DSLANG) continue;
		if (!u->sgb && r == SM_SGB) continue;
		if (!u->pace && r == SM_PACE) continue;
		if (u->no_strength && r == SM_STRENGTH) continue;
		if (!u->border && r == SM_BORDER) continue;
		if ((!u->border || !u->border_color) && r == SM_BORDER_COLOR) continue;
		out[n++] = (sm_row)r;
	}
	return n;
}

int sys_menu_ss_rows(bool have, const char *user, const char *status,
                     menu_row *out, ssp_row *ids)
{
	int n = 0;

	ids[n] = SSP_ACCOUNT;
	out[n++] = (menu_row){ T(S_SYSMENU_SS_ACCOUNT), !have ? T(S_SYSMENU_NOT_IN_BUILD)
	                       : user ? user : T(S_SYSMENU_SS_ACCOUNT_NONE), have };
	if (have && user) {
		ids[n] = SSP_STATUS;
		out[n++] = (menu_row){ T(S_SYSMENU_STATUS), status ? status : T(S_SYSMENU_SS_LINKED), false };
		ids[n] = SSP_UNLINK;
		out[n++] = (menu_row){ T(S_SYSMENU_UNLINK), NULL, true };
	}
	ids[n] = SSP_NONE;
	out[n++] = MENU_RULE;
	ids[n] = SSP_NONE;
	out[n++] = MENU_NOTE(T(S_SYSMENU_SS_NOTE_BRINGS));
	ids[n] = SSP_NONE;
	out[n++] = MENU_NOTE(have ? T(S_SYSMENU_SS_NOTE_FREE) : T(S_SYSMENU_SS_NOTE_KEY));
	return n;
}

const char *const SNAP_SOUND_NAME[3] = { "muted", "quiet", "full" };
/* What the Sound row says for each: the words above are the database's */
static const str_id SNAP_SOUND_TEXT[3] = { S_SYSMENU_SN_MUTED, S_SYSMENU_SN_QUIET, S_SYSMENU_SN_FULL };

void sys_menu_bytes(unsigned long long v, char *out, size_t n)
{
	char num[32], *dot;

	if (v < 1000ull * 1000)            snprintf(out, n, T(S_SYSMENU_SIZE_KB), (v + 999) / 1000);
	else if (v < 1000ull * 1000 * 1000) snprintf(out, n, T(S_SYSMENU_SIZE_MB), (v + 500000) / 1000000);
	else {
		/* %.1f writes a point; the language may write a comma */
		snprintf(num, sizeof num, "%.1f", (double)v / 1e9);
		if ((dot = strchr(num, '.')) && T(S_MENU_DECIMAL_POINT)[0] == ',') *dot = ',';
		snprintf(out, n, T(S_SYSMENU_SIZE_GB), num);
	}
}

int sys_menu_snaps_rows(const snaps_ui *u, snaps_bufs *b, menu_row *out,
                        sn_row *ids, int *console)
{
	int n = 0, i;

	/* Which systems GET videos is MENU > Scraper's Systems grid (2026-11-13);
	 * this page is how the shelf plays the ones on the card, and their room */
	ids[n] = SN_PLAY; console[n] = -1;
	out[n++] = (menu_row){ T(S_SYSMENU_SN_PLAY), u->play ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE), true };
	ids[n] = SN_SOUND; console[n] = -1;
	out[n++] = (menu_row){ T(S_SYSMENU_SN_SOUND),
	                       T(SNAP_SOUND_TEXT[u->sound >= 0 && u->sound < 3 ? u->sound : 0]), true };
	ids[n] = SN_NONE; console[n] = -1;
	out[n++] = MENU_HR;
	for (i = 0; i < u->nc && i < CFG_MAX_SYSTEMS; i++) {
		char sz[24];

		sys_menu_bytes(u->c[i].bytes, sz, sizeof sz);
		snprintf(b->size[i], sizeof b->size[i], "%s · %s", u->c[i].on ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE), sz);
		ids[n] = SN_CONSOLE; console[n] = i;
		out[n++] = (menu_row){ u->c[i].name, b->size[i], true };
	}
	sys_menu_bytes(u->total, b->total, sizeof b->total);
	ids[n] = SN_DELETE; console[n] = -1;
	out[n++] = (menu_row){ T(S_SYSMENU_SN_DELETE), b->total, u->total > 0 };
	return n;
}

int sys_menu_lights_rows(side_lights on, side_lights parts, menu_row *out, side_light_part *ids)
{
	/* The battery's three together: the cable, off it, and low */
	static const side_light_part ORDER[LP_COUNT] = { LP_BAR, LP_LOW, LP_BATTERY, LP_LEVEL, LP_DONE, LP_CHEER };
	int i, n = 0;

	for (i = 0; i < LP_COUNT; i++) {
		/* A part the lights cannot show has no row (the R36S's one light:
		 * no Battery Level, no Volume and Brightness) */
		if (!side_lights_has(parts, ORDER[i])) continue;
		ids[n] = ORDER[i];
		out[n++] = (menu_row){ side_lights_part_name(ORDER[i]),
		                       side_lights_has(on, ORDER[i]) ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE), true };
	}
	return n;
}

int sys_menu_homesys_rows(const homesys_ui *u, menu_row *out, const char **ids)
{
	static const char *const groups[HS_GROUPS] = { HOMESYS_FAV, HOMESYS_RECENT, HOMESYS_COLL, HOMESYS_SHOT };
	static const str_id names[HS_GROUPS] = { S_LIBRARY_FAVORITES, S_LIBRARY_RECENTS, S_LIBRARY_COLLECTIONS,
	                                         S_LIBRARY_SCREENSHOTS };
	int n = 0, i, on = 0;

	for (i = 0; i < HS_GROUPS; i++) {
		if (!u->coll && !strcmp(groups[i], HOMESYS_COLL)) continue;
		if (!u->shots && !strcmp(groups[i], HOMESYS_SHOT)) continue;
		ids[n] = groups[i];
		out[n++] = (menu_row){ T(names[i]),
		                       homesys_shown(groups[i]) ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE),
		                       true };
	}
	for (i = 0; i < u->n; i++) on += homesys_shown(u->tags[i]);
	if (u->n > 0) {
		ids[n] = NULL;
		out[n++] = MENU_RULE;
	}
	for (i = 0; i < u->n && n < HS_ROWS - 4; i++) {
		bool shown = homesys_shown(u->tags[i]);

		ids[n] = u->tags[i];
		/* The last one on stays on: a home with no system is the empty
		 * home's, which says the card has no games */
		out[n++] = (menu_row){ u->names[i], shown ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE),
		                       !(shown && on == 1) };
	}
	ids[n] = NULL;
	out[n++] = MENU_RULE;
	ids[n] = NULL;
	out[n++] = MENU_NOTE(T(S_SYSMENU_HOME_SYSTEMS_NOTE));
	if (on == 1) {
		ids[n] = NULL;
		out[n++] = MENU_NOTE(T(S_SYSMENU_HOME_SYSTEMS_LAST));
	}
	return n;
}

int sys_menu_sgdb_rows(const char *masked, const char *state, menu_row *out,
                       sg_row *ids)
{
	int n = 0;

	/* A on Key types one, with a key there or not; the two notes say where
	 * one comes from, and that pasting beats typing 32 characters. */
	ids[n] = SG_KEY;
	out[n++] = (menu_row){ T(S_SYSMENU_SG_KEY), masked ? masked : T(S_SYSMENU_SG_KEY_NONE), true };
	if (masked) {
		ids[n] = SG_STATUS;
		out[n++] = (menu_row){ T(S_SYSMENU_STATUS), state ? state : T(S_SYSMENU_SG_NOT_CHECKED), false };
		ids[n] = SG_REMOVE;
		out[n++] = (menu_row){ T(S_SYSMENU_UNLINK), NULL, true };
	}
	ids[n] = SG_NONE;
	out[n++] = MENU_RULE;
	ids[n] = SG_NONE;
	out[n++] = MENU_NOTE(T(S_SYSMENU_SG_NOTE_GET));
	ids[n] = SG_NONE;
	out[n++] = MENU_NOTE(T(S_SYSMENU_SG_NOTE_PASTE));
	return n;
}

int sys_menu_mp4_rows(int kind, bool both, bool no_wifi, sm_mp4_row *out)
{
	int n = 0;

	out[n++] = SMM_COUNT;
	if (both) out[n++] = SMM_SHOW;
	out[n++] = SMM_SORT;
	out[n++] = SMM_VIEW;
	if (kind == 0 || kind == 3) out[n++] = SMM_SHUFFLE;
	if (kind == 0 || kind == 3) out[n++] = SMM_LOOK;
	if (kind == 0 || kind == 3) out[n++] = SMM_TAPE;
	if (kind == 2 || kind == 3) out[n++] = SMM_REPEAT;
	out[n++] = SMM_EQ;
	out[n++] = SMM_LOCK;
	if ((kind == 0 || kind == 3) && !no_wifi) out[n++] = SMM_ART;
	out[n++] = SMM_RESCAN;
	out[n++] = SMM_QUIT;
	return n;
}

/* Each row's sound class, by its id (menu.h; DESIGN.md 9). A value that
 * steps round is heard on the press; Auto Off stops at its ends and is heard
 * after, by whether it moved; A on a row that does nothing with it is deny;
 * UI Sounds plays its own, in the voice it comes to. */
static const unsigned char PM_SOUND[PM_ROWS] = {
	[PM_AUDIO]      = MENU_SND_RING,
	[PM_CHANNELS]   = MENU_SND_RING,
	/* Its presets round, as Audio Channels' choices are; A opens the page */
	[PM_EQ]         = MENU_SND_RING,
	[PM_SOUNDS]     = MENU_SND_OWN,
	[PM_SLEEP]      = MENU_SND_NO_A,
	[PM_POWER]      = MENU_SND_RING,
	[PM_FN_SWITCH]  = MENU_SND_RING,
	[PM_CHARGE]     = MENU_SND_RING,
	[PM_SAVER]      = MENU_SND_NO_A,
	[PM_APPEARANCE] = MENU_SND_RING,
	[PM_SHADER]     = MENU_SND_RING,
	/* Stops at 10% and 100%, heard after by whether it moved, as Auto Off */
	[PM_STRENGTH]   = MENU_SND_NO_A,
	[PM_HOME]       = MENU_SND_RING,
	[PM_ORDER]      = MENU_SND_RING,
	[PM_NAMES]      = MENU_SND_RING,
	[PM_BATTERY]    = MENU_SND_RING,
	[PM_HOURS]      = MENU_SND_RING,
	[PM_DEVELOPER]  = MENU_SND_RING,
	[PM_USB]        = MENU_SND_RING,
	[PM_CHANNEL]    = MENU_SND_RING,
	/* A pick is heard as reward, or deny with nothing to pick */
	[PM_RANDOM]     = MENU_SND_OWN,
};
/* Core, Game Language, Super Game Boy, Timing, Favorites First, View and Shader step on A as well; Sort By,
 * Display Mode and Strength do nothing with it. */
static const unsigned char SM_SOUND[SM_ROWS] = {
	[SM_CORE]    = MENU_SND_RING,
	[SM_DSLANG]  = MENU_SND_RING,
	[SM_SGB]     = MENU_SND_RING,
	[SM_PACE]    = MENU_SND_RING,
	[SM_SORT]    = MENU_SND_RING | MENU_SND_NO_A,
	[SM_FAVFIRST] = MENU_SND_RING,
	[SM_VIEW]    = MENU_SND_RING,
	[SM_DISPLAY] = MENU_SND_RING | MENU_SND_NO_A,
	[SM_BORDER]  = MENU_SND_RING,
	[SM_BORDER_COLOR] = MENU_SND_RING,
	[SM_SHADER]  = MENU_SND_RING,
	[SM_STRENGTH] = MENU_SND_NO_A,
	[SM_RANDOM]  = MENU_SND_OWN,
};
static unsigned char smm_sound(sm_mp4_row r)
{
	return r == SMM_SHOW || r == SMM_VIEW || r == SMM_LOOK || r == SMM_TAPE || r == SMM_REPEAT || r == SMM_EQ
	       ? MENU_SND_RING
	     : r == SMM_SORT ? MENU_SND_RING | MENU_SND_NO_A : 0;
}

int sys_menu_coll_rows(bool inside, sm_coll_row *out)
{
	int n = 0;

	if (inside) {
		out[n++] = SMC_GAMES;
		out[n++] = SMC_RANDOM;
	}
	out[n++] = SMC_SORT;
	out[n++] = SMC_VIEW;
	out[n++] = SMC_RENAME;
	if (inside) out[n++] = SMC_REMOVE;
	out[n++] = SMC_DELETE;
	return n;
}

int sys_menu_build(const sys_ui *u, menu_row *out, menu_bufs *b,
                   const char **heading)
{
	/* Wi-Fi joined (its own rows), and a way out to fetch over: Wi-Fi or a
	 * phone's USB tethering */
	bool net = u->wifi == WIFI_CONNECTED, fetch = net || u->online;

	memset(b->sound, 0, sizeof b->sound);
	memset(b->choice, 0, sizeof b->choice);

	if (u->games) {
		snprintf(b->a, sizeof b->a, "%d", u->game_count);
		snprintf(b->b, sizeof b->b, "%s", u->sys_core ? u->sys_core : "");
		*heading = u->sys_name;
		/* Screenshots' two (SM_SHOT_ROWS): its Sort By, Recently Added as
		 * it ships, and View */
		if (u->shots) {
			out[0] = (menu_row){ T(S_SYSMENU_SORT_BY), u->sort ? u->sort : T(S_SORT_RECENTLY_ADDED), true };
			out[1] = (menu_row){ T(S_SYSMENU_VIEW),
			                     T(u->listed ? S_SYSMENU_VIEW_LIST : u->grid ? S_SYSMENU_VIEW_GRID
			                       : u->video ? S_SYSMENU_VIEW_VIDEO : S_SYSMENU_VIEW_COVERS), true };
			b->sound[0] = SM_SOUND[SM_SORT];
			b->sound[1] = SM_SOUND[SM_VIEW];
			if (u->sm_choice) b->choice[0] = u->sm_choice[SM_SORT];
			if (u->sm_choice) b->choice[1] = u->sm_choice[SM_VIEW];
			return SM_SHOT_ROWS;
		}
		/* A shelf of favorites gets the two rows that are true of it and
		 * nothing else - not even the enum's order, since Core sits between
		 * them and it has none. See SM_FAV_ROWS. */
		if (u->fav) {
			out[0] = (menu_row){ T(S_SYSMENU_GAMES), b->a,               false };
			out[1] = (menu_row){ T(S_SYSMENU_RANDOM_GAME), NULL, u->game_count > 0 };
			out[2] = (menu_row){ T(S_SYSMENU_SORT_BY), u->sort ? u->sort : T(S_SORT_NAME), true };
			out[3] = (menu_row){ T(S_SYSMENU_VIEW),
			                     T(u->listed ? S_SYSMENU_VIEW_LIST : u->grid ? S_SYSMENU_VIEW_GRID : u->video ? S_SYSMENU_VIEW_VIDEO : S_SYSMENU_VIEW_COVERS), true };
			b->sound[1] = SM_SOUND[SM_RANDOM];
			b->sound[2] = SM_SOUND[SM_SORT];
			b->sound[3] = SM_SOUND[SM_VIEW];
			if (u->sm_choice) b->choice[2] = u->sm_choice[SM_SORT];
			if (u->sm_choice) b->choice[3] = u->sm_choice[SM_VIEW];
			if (u->recents) {
				out[4] = (menu_row){ T(S_SYSMENU_CARD_PICTURE),
				                     T(u->recents_screen ? S_SYSMENU_CARD_PICTURE_SCREEN
				                                         : S_SYSMENU_CARD_PICTURE_COVER), true };
				b->sound[4] = MENU_SND_RING;
				if (u->pic_choice) b->choice[4] = *u->pic_choice;
				return SM_RECENTS_ROWS;
			}
			return SM_FAV_ROWS;
		}
		/* Collections' own rows, under the collection's name: a game's
		 * system decides its core and its display, as on Favorites */
		if (u->coll) {
			sm_coll_row ids[SM_COLL_ROWS];
			int k, n = sys_menu_coll_rows(u->coll_inside, ids);

			*heading = u->coll_name && u->coll_name[0] ? u->coll_name : u->sys_name;
			for (k = 0; k < n; k++)
				switch (ids[k]) {
				case SMC_GAMES:
					out[k] = (menu_row){ T(S_SYSMENU_GAMES), b->a, false };
					break;
				case SMC_RANDOM:
					out[k] = (menu_row){ T(S_SYSMENU_RANDOM_GAME), NULL, u->game_count > 0 };
					b->sound[k] = SM_SOUND[SM_RANDOM];
					break;
				case SMC_SORT:
					out[k] = (menu_row){ T(S_SYSMENU_SORT_BY), u->sort ? u->sort : T(S_SORT_ADDED), true };
					b->sound[k] = SM_SOUND[SM_SORT];
					if (u->sm_choice) b->choice[k] = u->sm_choice[SM_SORT];
					break;
				case SMC_VIEW:
					out[k] = (menu_row){ T(S_SYSMENU_VIEW),
					                     T(u->listed ? S_SYSMENU_VIEW_LIST : u->grid ? S_SYSMENU_VIEW_GRID
					                       : u->video ? S_SYSMENU_VIEW_VIDEO : S_SYSMENU_VIEW_COVERS), true };
					b->sound[k] = SM_SOUND[SM_VIEW];
					if (u->sm_choice) b->choice[k] = u->sm_choice[SM_VIEW];
					break;
				case SMC_RENAME:
					out[k] = (menu_row){ T(S_GAMEMENU_RENAME), NULL, true };
					break;
				case SMC_REMOVE:
					out[k] = (menu_row){ T(S_COLLECT_REMOVE), NULL, u->game_count > 0 };
					break;
				case SMC_DELETE:
					out[k] = (menu_row){ T(S_COLLECT_DELETE), NULL, true };
					break;
				}
			return n;
		}
		if (u->mp4) {
			sm_mp4_row ids[SM_MP4_ROWS];
			int k, n = sys_menu_mp4_rows(u->mp4_books ? 1 : u->mp4_videos ? 2
			                              : u->mp4_all ? (u->mp4_songs ? 3 : 2) : 0,
			                              u->mp4_both, u->no_wifi && !u->online, ids);

			for (k = 0; k < n; k++) b->sound[k] = smm_sound(ids[k]);
			if (u->smm_choice)
				for (k = 0; k < n; k++) b->choice[k] = u->smm_choice[ids[k]];
			for (k = 0; k < n; k++)
				switch (ids[k]) {
				case SMM_COUNT:
					out[k] = (menu_row){ u->mp4_books ? T(S_SYSMENU_MP4_BOOKS)
					                     : u->mp4_videos ? T(S_SYSMENU_MP4_VIDEOS)
					                     : u->mp4_all ? T(S_SYSMENU_MP4_TOTAL)
					                     : T(S_SYSMENU_MP4_ALBUMS),
					                     b->a, false };
					break;
				case SMM_SHOW:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_SHOW), u->mp4_books ? T(S_SYSMENU_MP4_AUDIOBOOKS)
					                     : u->mp4_videos ? T(S_SYSMENU_MP4_VIDEOS)
					                     : u->mp4_all ? T(S_SYSMENU_MP4_ALL)
					                     : T(S_SYSMENU_MP4_MUSIC), true };
					break;
				case SMM_SORT:
					out[k] = (menu_row){ T(S_SYSMENU_SORT_BY), u->sort ? u->sort
					                     : u->mp4_books ? T(S_SYSMENU_MP4_AUTHOR)
					                     : u->mp4_videos || u->mp4_all ? T(S_SYSMENU_MP4_FOLDER)
					                     : T(S_SYSMENU_MP4_ARTIST), true };
					break;
				case SMM_VIEW:
					out[k] = (menu_row){ T(S_SYSMENU_VIEW), T(u->listed ? S_SYSMENU_VIEW_LIST
					                     : u->grid ? S_SYSMENU_VIEW_GRID : S_SYSMENU_VIEW_COVERS), true };
					break;
				case SMM_SHUFFLE:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_SHUFFLE), NULL, true };
					break;
				case SMM_LOOK:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_LOOK), u->mp4_look ? u->mp4_look
					                     : T(S_SYSMENU_LOOK_COVER), true };
					break;
				case SMM_TAPE:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_TAPE), u->mp4_tape ? u->mp4_tape
					                     : T(S_SYSMENU_TAPE_PINSTRIPE), u->mp4_tape_live };
					break;
				case SMM_REPEAT:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_REPEAT),
					                     u->mp4_repeat ? u->mp4_repeat : T(S_MENU_OFF_TITLE), true };
					break;
				case SMM_EQ:
					out[k] = (menu_row){ T(S_SYSMENU_EQUALIZER), u->eq ? u->eq : T(S_MENU_OFF_TITLE), true };
					break;
				case SMM_LOCK:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_LOCK),
					                     u->mp4_playing ? NULL : T(S_SYSMENU_MP4_LOCK_WHEN),
					                     u->mp4_playing };
					break;
				case SMM_ART:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_ART), NEEDS_WIFI(fetch), fetch };
					break;
				case SMM_RESCAN:
					out[k] = (menu_row){ T(S_SYSMENU_RESCAN), NULL, true };
					break;
				/* X does it from any row, and its glyph says so */
				case SMM_QUIT:
					out[k] = (menu_row){ T(S_SYSMENU_MP4_QUIT), MENU_KEY_X, true };
					break;
				}
			return n;
		}
		menu_row full[SM_ROWS];

		full[SM_GAMES]   = (menu_row){ T(S_SYSMENU_GAMES),        b->a, false };
		/* One of them, picked and started: src/randgame.h */
		full[SM_RANDOM]  = (menu_row){ T(S_SYSMENU_RANDOM_GAME),  NULL, u->game_count > 0 };
		full[SM_CORE]    = (menu_row){ T(S_SYSMENU_CORE),         b->b, u->core_choice };
		/* The Nintendo DS's game language, a choice stepped like the core */
		full[SM_DSLANG]  = (menu_row){ T(S_SYSMENU_DSLANG), u->dslang, u->dslang != NULL };
		/* Off or Its Games, the Game Boys' on mGBA (src/sgbmode.h) */
		full[SM_SGB]     = (menu_row){ T(S_SYSMENU_SGB), u->sgb, u->sgb != NULL };
		/* Smooth or Exact, how its games meet the screen (src/pacing.h) */
		full[SM_PACE]    = (menu_row){ T(S_SYSMENU_PACE), u->pace, u->pace != NULL };
		full[SM_SORT]    = (menu_row){ T(S_SYSMENU_SORT_BY),
		                              u->sort ? u->sort : T(S_SORT_NAME), true  };
		/* Its favorites ahead of its other games, each part in Sort By's
		 * order (DESIGN.md 11.70) */
		full[SM_FAVFIRST] = (menu_row){ T(S_SYSMENU_FAVORITES_FIRST),
		                               T(u->fav_first ? S_MENU_ON_TITLE : S_MENU_OFF_TITLE), true };
		/* The covers in a row, or a list of names (DESIGN.md 11.39) */
		full[SM_VIEW]    = (menu_row){ T(S_SYSMENU_VIEW),
		                              T(u->listed ? S_SYSMENU_VIEW_LIST : u->grid ? S_SYSMENU_VIEW_GRID : u->video ? S_SYSMENU_VIEW_VIDEO : S_SYSMENU_VIEW_COVERS), true };
		/* "Display", as the in-game menu's row: "Display Mode" beside the
		 * longest of the modes' names fitted the panel in no language with
		 * Latin letters (1.0.6) */
		full[SM_DISPLAY] = (menu_row){ T(S_GAMEMENU_DISPLAY), u->dmode, true  };
		/* What fills the room the mode leaves around its games, under it
		 * (src/border.h) */
		full[SM_BORDER]  = (menu_row){ T(S_GAMEMENU_BORDER), u->border, u->border != NULL };
		/* Its frame's color, under it, where the handheld came in several */
		full[SM_BORDER_COLOR] = (menu_row){ T(S_GAMEMENU_BORDER_COLOR), u->border_color, u->border_color != NULL };
		/* How the picture is drawn at its last step, Off or a shader: this
		 * system's, as Display Mode is (src/app.h SHADERS) */
		full[SM_SHADER]  = (menu_row){ T(S_GAMEMENU_SHADER),
		                              u->shader ? u->shader : T(S_MENU_OFF_TITLE), true };
		/* How strongly, when it is an old screen (src/strength.h) */
		full[SM_STRENGTH] = (menu_row){ T(S_GAMEMENU_STRENGTH),
		                               u->strength ? u->strength : "100%", true };
		/* Button Mapping is out until there is something behind it. Diatom
		 * supplies core button labels, so the hook is real - but a dead row
		 * in a menu of live ones is a promise the launcher is not keeping,
		 * and it has sat there unwired longer than it was ever going to be
		 * worth. Put the enum entry back with it when it is built.
		 *
		 * Show went with it on 2026-09-17, and it was the weaker of the two:
		 * Button Mapping at least named something the emulator can do, where
		 * Show read "All games" because that string was written here and
		 * nothing could ever change it. Games and Core are dead rows too and
		 * they stay, because what they report is true - the shelf's count and
		 * the core that will run it. The filter Show promised is on the shelf
		 * already: Y marks a favorite and Favorites is its own shelf. */
		/* full[SM_BUTTONS] = (menu_row){ "Button Mapping", NULL,    false }; */
		/* Just this system: Downloads, the same page for this console (my
		 * pick in the downloads lab: Box Art becomes Downloads). Live with no
		 * network too, as MENU's row: its counts, Systems and deletes need
		 * none, and its Download says what it needs. */
		full[SM_BOXART]  = (menu_row){ T(S_DOWNLOADS_HEADING), u->sys_downloads, true };
		/* Live now that there is something behind it. It rescans the whole
		 * card rather than this one folder - the work is three directory reads
		 * and the shared parts (hiding a system that emptied, rebuilding
		 * Favorites) have to run anyway - but the folder you are standing in
		 * is the one you came here to refresh, so the name still describes
		 * what you asked for. */
		full[SM_RESCAN]  = (menu_row){ T(S_SYSMENU_RESCAN), NULL, true  };
		{
			sm_row ids[SM_ROWS];
			int k, n = sys_menu_system_rows(u, ids);

			for (k = 0; k < n; k++) {
				out[k] = full[ids[k]];
				b->sound[k] = SM_SOUND[ids[k]];
				if (u->sm_choice) b->choice[k] = u->sm_choice[ids[k]];
			}
			return n;
		}
	}

	menu_row full[PM_ROWS];

	/* The tab's name: drawn as MENU's tab row (main.c, menu_tabs_draw),
	 * and the heading anything else that draws these rows reads. A `tab`
	 * that is none (PT_TABS) is every row, in the enum's order, under the
	 * old heading: for measuring the panel and for tools/menu-check.c. */
	bool all = u->tab < 0 || u->tab >= PT_TABS;

	*heading = all ? "Retronos" : sys_menu_tab_name((pm_tab)u->tab);
	/* The network's name, not its address. A settings row should say what the
	 * setting IS; the address is a fact about the machine and lives on the
	 * About page with the other ones. */
	if (net && u->ssid && u->ssid[0])
		snprintf(b->b, sizeof b->b, "%s", u->ssid);
	else
		snprintf(b->b, sizeof b->b, "%s",
		         u->wifi == WIFI_CONNECTING ? T(S_SYSMENU_WIFI_CONNECTING) :
		         u->wifi == WIFI_IDLE       ? T(S_MENU_NOT_CONNECTED) : T(S_MENU_OFF_TITLE));
	full[PM_WIFI]         = (menu_row){ T(S_MENU_WIFI), b->b, true };
	full[PM_BT]           = (menu_row){ "Bluetooth",
	                                   u->bt_name ? u->bt_name : T(S_MENU_NOT_CONNECTED),
	                                   true  };
	/* Where the system's sound goes - not Diatom's, which is why the label says
	 * neither "game" nor "emulator": the audiobook and music player will read
	 * the same setting. See src/audioout.c for the rule.
	 *
	 * Auto names what it resolved to, because a row that reads only "Auto"
	 * makes the player guess which of three places they are about to hear. */
	if (u->audio_policy == AOUT_AUTO)
		snprintf(b->d, sizeof b->d, T(S_SYSMENU_AUDIO_AUTO), aout_dest_label(u->audio_dest));
	else
		snprintf(b->d, sizeof b->d, "%s", aout_dest_label(u->audio_dest));
	full[PM_AUDIO]        = (menu_row){ T(S_SYSMENU_AUDIO_OUTPUT), b->d, true };
	/* Stereo, mono, or mono on one side, for a player who hears with one ear,
	 * or Auto, mono on a handheld's one speaker. On every device and with
	 * every output: the speaker makes plain mono of a side (src/audioout.h),
	 * and the row still says what was chosen - and, on Auto, what it makes. */
	aout_channels_label(u->audio_channels, u->audio_mix, b->ch, sizeof b->ch);
	full[PM_CHANNELS]     = (menu_row){ T(S_SYSMENU_AUDIO_CHANNELS), b->ch, true };
	/* The shape of the sound, for the output in use: its preset, Off on a
	 * new card; A opens the page (src/eq.h) */
	full[PM_EQ]           = (menu_row){ T(S_SYSMENU_EQUALIZER), u->eq ? u->eq : T(S_MENU_OFF_TITLE), true };
	/* The launcher's own sounds: which of the three voices, or Off. Live on
	 * every device and with every output; on a Bluetooth headset the sounds
	 * are not played at all (src/uisound.h), and the row still says which
	 * voice comes back with the speaker. */
	full[PM_SOUNDS]       = (menu_row){ T(S_SYSMENU_UI_SOUNDS),
	                                   u->ui_sounds ? u->ui_sounds
	                                                : uisound_voice_name(DS_VOICE_DEFAULT),
	                                   true };
	/* Menu music, which opens its own screen: on or off, how loud, which
	 * track (src/bgm_menu.h). */
	full[PM_MUSIC]        = (menu_row){ T(S_SYSMENU_MENU_MUSIC),
	                                   u->menu_music ? u->menu_music : T(S_MENU_OFF_TITLE), true };
	/* How hard the motor runs in every game, the Sound tab's last row: a
	 * game or its system may have its own (the in-game Controls tab's) */
	full[PM_RUMBLE]       = (menu_row){ T(S_SYSMENU_RUMBLE),
	                                   u->rumble ? u->rumble : T(S_RUMBLE_FULL), true };
	/* Files onto and off the device over Wi-Fi: a small web server on the LAN
	 * that a phone or a laptop opens. Named for OTA, which is what everyone
	 * already calls this, and for the other half of the fable - the tortoise
	 * runs the system, the hare carries the files.
	 *
	 * Directly under Wi-Fi because it is useless without it, and reads as an
	 * answer to the row above rather than a separate idea.
	 *
	 * Over the USB cable, where a device does it that way, it is Down to the
	 * Wire, and the cable is always there to try. */
	full[PM_XFER]         = u->cable_xfer
	                      ? (menu_row){ XFER_NAME_CABLE, NULL, true }
	                      : (menu_row){ XFER_NAME_WIFI, NEEDS_WIFI(net), net };
	/* On no network with an adapter that can host one, the screen makes its
	 * own (src/hotspot.h), and the row says that is what will happen. */
	if (!u->cable_xfer && !net && u->hotspot)
		full[PM_XFER] = (menu_row){ XFER_NAME_WIFI, T(S_SYSMENU_HOTSPOT), true };
	/* On behind the shelf: the row opens it again, and says what it does */
	if (u->xfer)
		full[PM_XFER] = (menu_row){ u->xfer_cable ? XFER_NAME_CABLE : XFER_NAME_WIFI, u->xfer, true };
	full[PM_STATS]        = (menu_row){ T(S_SYSMENU_PLAY_TIME),   NULL, true  };
	/* A game from any system, picked and started (src/randgame.h) */
	full[PM_RANDOM]       = (menu_row){ T(S_SYSMENU_RANDOM_GAME), NULL, true  };
	/* On every device: the Brick takes its time from Wi-Fi, but the time zone
	 * is chosen here on both. */
	full[PM_CLOCK]        = (menu_row){ T(S_SYSMENU_DATE_TIME), u->clock, true  };
	/* How the time is written, on the shelf and in the row above. On every
	 * device, like Date & Time. */
	full[PM_HOURS]        = (menu_row){ T(S_SYSMENU_CLOCK),
	                                   u->clock_24h ? T(S_SYSMENU_CLOCK_24H) : T(S_SYSMENU_CLOCK_12H), true };
	/* The language that is on, in its own words: a player who chose one they
	 * cannot read finds their own name here (src/i18n.h) */
	full[PM_LANGUAGE]     = (menu_row){ T(S_MENU_LANGUAGE), lang_name(i18n_lang()), true };
	/* SELECT held and a button, for every game here (src/hotkeys.h): A
	 * opens the list, its keys drawn as the buttons */
	full[PM_HOTKEYS]      = (menu_row){ ctl_page_name(CTL_HOTKEYS), NULL, true };
	/* The sticks' calibration, the Controls tab's row (src/stickcal_screen.h):
	 * A opens it */
	full[PM_STICKS]       = (menu_row){ T(S_STICKS_ROW), u->sticks ? u->sticks : T(S_CONTROLS_DEFAULT), true };
	full[PM_FN_SWITCH]    = (menu_row){ "FN Switch", u->fn_switch ? u->fn_switch : "Mute", true };
	/* Press or Hold: what turns the handheld off (src/powerhold.h) */
	full[PM_POWER]        = (menu_row){ T(S_SYSMENU_POWER_BUTTON),
	                                   u->power_hold ? T(S_SYSMENU_POWER_HOLD)
	                                                 : T(S_SYSMENU_POWER_PRESS), true };
	full[PM_SLEEP]        = (menu_row){ T(S_SYSMENU_AUTO_OFF), b->c, true  };
	/* Off, 80%, 85%, 90%, stepped round like Side Lights */
	if (u->charge_limit > 0) snprintf(b->e, sizeof b->e, "%d%%", u->charge_limit);
	full[PM_CHARGE]       = (menu_row){ T(S_SYSMENU_CHARGE_LIMIT),
	                                   u->charge_limit > 0 ? b->e : T(S_MENU_OFF_TITLE), true  };
	/* How many parts of what the side lights show are on; A opens the page
	 * of switches (sys_menu_lights_rows). L2+R2 shows the level in every
	 * setting. */
	full[PM_LIGHTS]       = (menu_row){ T(S_SYSMENU_SIDE_LIGHTS),
	                                   u->lights ? u->lights : T(S_LIGHTS_ALL_ON), true };
	/* The screensaver's delay, or off (src/saver.h) */
	sys_menu_saver_label(u->saver, b->sv, sizeof b->sv);
	full[PM_SAVER]        = (menu_row){ T(S_SYSMENU_SCREENSAVER), b->sv, true };
	full[PM_HOME] = (menu_row){ T(S_SYSMENU_HOME_SCREEN), u->home ? u->home : T(S_HOME_SPOTLIGHT), true };
	/* The systems' order on the home, A to Z or by release date, stepped
	 * round like Home Screen (docs/design/mock/controls-lab.html) */
	full[PM_ORDER] = (menu_row){ T(S_SYSMENU_SYSTEM_ORDER), u->order ? u->order : sys_menu_order_name(false), true };
	/* Which shelves the home shows (src/homesys.h); A opens the switches */
	full[PM_HOMESYS] = (menu_row){ T(S_SYSMENU_HOME_SYSTEMS),
	                               u->homesys ? u->homesys : T(S_SYSMENU_HOME_SYSTEMS_ALL), true };
	/* How every shelf names its games, Short or File Name, stepped round
	 * like System Order; A opens the two with a note under each */
	full[PM_NAMES] = (menu_row){ T(S_SYSMENU_GAME_NAMES), u->names ? u->names : T(S_SYSMENU_NAMES_SHORT), true };
	/* The status corner's battery: the mark alone, or its charge written
	 * beside it (2026-11-05). On every device: both have a battery. */
	full[PM_BATTERY] = (menu_row){ T(S_SYSMENU_BATTERY_ICON), u->battery ? u->battery : sys_menu_battery_name(0), true };
	/* Appearance applies on every device. */
	full[PM_APPEARANCE]   = (menu_row){ T(S_SYSMENU_APPEARANCE),
	                                   u->appearance ? u->appearance : T(S_THEME_LIGHT), true };
	/* Not "Sleep". The device has no suspend and is not getting one. This
	 * powers off, and resume-into-game brings you back where you were, which
	 * is what sleep would have been for. */
	sys_menu_auto_off_label(u->auto_off, b->c, sizeof b->c);
	/* Box Art, its sources and Video Snaps, behind one row (DESIGN.md
	 * 11.19). Live with no network too: its fetch says it needs Wi-Fi, and
	 * the rest of it does not. */
	full[PM_SCRAPER]      = (menu_row){ T(S_DOWNLOADS_HEADING), u->scraper, true };
	/* ZyperOS's own screens' shader (src/screenfx.h); each system's own
	 * menu and the in-game menu choose one for that system's games */
	full[PM_SHADER]       = (menu_row){ T(S_GAMEMENU_SHADER),
	                                   u->shader_screens ? u->shader_screens : T(S_MENU_OFF_TITLE), true };
	/* And how strongly, while it is an old screen (src/strength.h) */
	full[PM_STRENGTH]     = (menu_row){ T(S_GAMEMENU_STRENGTH),
	                                   u->strength_screens ? u->strength_screens : "100%", true };
	/* What every button does, per screen. Needs nothing of the device, which
	 * is the point: it is the page you reach when the thing you have forgotten
	 * is which button opens MP4. See src/controls.h. */
	full[PM_CONTROLS]     = (menu_row){ T(S_SYSMENU_CONTROLS), NULL, true  };
	/* The first-launch tutorial again, as often as anyone likes. Needs
	 * nothing either: it is drawn from shapes, not from the library. */
	full[PM_TOUR]         = (menu_row){ T(S_SYSMENU_TUTORIAL), NULL, true  };
	full[PM_DEVTOOLS]     = (menu_row){ T(S_SYSMENU_DEVTOOLS), NULL, true  };
	full[PM_DEVELOPER]    = (menu_row){ T(S_SYSMENU_DEVELOPER),
	                                   u->developer ? T(S_MENU_ON_TITLE) : T(S_MENU_OFF_TITLE), true };
	/* Ask or Automatic, stepped round; Automatic says its one risk once,
	 * as it is chosen (main.c) */
	full[PM_USB]          = (menu_row){ T(S_SYSMENU_USB_ACCESSORIES),
	                                   u->usb_auto ? T(S_SYSMENU_USB_AUTO) : T(S_SYSMENU_USB_ASK), true };
	/* A plug waiting: the question again for it */
	full[PM_USB_WAIT]     = (menu_row){ T(S_SYSMENU_USB_DEVICE), T(S_SYSMENU_USB_CHOOSE), true };
	/* How the card is used (src/storage.h): its value the room left */
	full[PM_STORAGE]      = (menu_row){ T(S_STORAGE_TITLE), u->storage, true };
	full[PM_UPDATE]       = (menu_row){ T(S_SYSMENU_UPDATE), u->update, true };
	/* Stable or Test, turned over by left, right and A; Test asks first */
	full[PM_CHANNEL]      = (menu_row){ T(S_UPDATE_CHANNEL),
	                                   u->update_test ? T(S_UPDATE_CHANNEL_TEST) : T(S_UPDATE_CHANNEL_STABLE), true };
	full[PM_ABOUT]        = (menu_row){ T(S_SYSMENU_ABOUT), NULL, true  };
	/* Any game by its name, typed (src/search.h) */
	full[PM_SEARCH]       = (menu_row){ T(S_SYSMENU_SEARCH), NULL, true  };
	/* Warmer colors for the night (src/panelgamma.h): its value the mode;
	 * A opens its page, how much and when */
	full[PM_NIGHT]        = (menu_row){ T(S_SYSMENU_NIGHT_MODE), u->night ? u->night : T(S_MENU_OFF_TITLE), true };
	/* The look: its value the accent's name, both themes' chips before it
	 * (main.c draws them); A opens the page */
	/* The whole screen's colors (src/panelgamma.h): its value the look;
	 * A opens the page */
	full[PM_SCREEN]       = (menu_row){ T(S_SCREEN_TITLE),
	                                   u->screen_colors ? u->screen_colors : T(S_SCREEN_STANDARD), true };
	full[PM_THEME]        = (menu_row){ T(S_SYSMENU_THEME),
	                                   u->theme ? u->theme : T(S_LOOK_ACCENT_LIME), true };
	{
		pm_row ids[PM_ROWS];
		int k, n = all ? sys_menu_zyperos_rows(u, ids)
		               : sys_menu_tab_rows(u, (pm_tab)u->tab, ids);

		for (k = 0; k < n; k++) {
			out[k] = full[ids[k]];
			b->sound[k] = PM_SOUND[ids[k]];
			if (u->pm_choice) b->choice[k] = u->pm_choice[ids[k]];
		}
		return n;
	}
}
