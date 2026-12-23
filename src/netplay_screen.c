/* SPDX-License-Identifier: GPL-3.0-only */
#include "netplay_screen.h"

#include "aout_route.h"
#include "app.h"
#include "fileio.h"
#include "hotspot.h"
#include "ingame_screen.h"
#include "keyhints.h"
#include "levels.h"
#include "linknet.h"
#include "linkpanel.h"
#include "notice.h"
#include "panel.h"
#include "platform.h"
#include "sshlink.h"
#include "uisound.h"
#include "wifi.h"
#include "zyperdraw.h"
#ifdef ZYPEROS_DESK
#include "device/desk.h"
#endif

#include <SDL.h>
#include <stdio.h>
#include <string.h>

#define WLAN_ADDRESS "/sys/class/net/wlan0/address"
static const char *const SERIALS[] = {
	"/sys/firmware/devicetree/base/serial-number",
	"/sys/block/mmcblk0/device/serial",
};

static bool g_radio_known, g_radio_was_off;

static bool nop_lan_ip(char *out, unsigned n)
{
	char ip[NETPLAY_ADDR_MAX] = "";

	if (out && n) out[0] = '\0';
	if (!sshlink_if_addr("wlan0", ip, sizeof ip) || !ip[0]) return false;
	if (netplay_is_hotspot_ip(ip)) return false;
	if (out && n) snprintf(out, n, "%s", ip);
	return true;
}

static bool nop_hs_start(const char *ssid, const char *pass)
{
	return hotspot_start_named(ssid, pass);
}

static int  nop_hs_poll(void) { return (int)hotspot_poll(); }
static void nop_hs_stop(void) { hotspot_stop(); }

static bool nop_scan_start(void)
{
	if (!g_radio_known) {
		g_radio_was_off = wifi_status(NULL, 0, NULL, 0) == WIFI_OFF;
		g_radio_known = true;
	}
	return wifi_up() && wifi_scan_start();
}

static int nop_scan_poll(void) { return wifi_scan_poll(); }

static int nop_scan_take(char ssids[][NETPLAY_SSID_MAX], int max)
{
	wifi_net nets[WIFI_MAX_NETS];
	int n = wifi_scan_take(nets, WIFI_MAX_NETS), i;

	for (i = 0; i < n && i < max; i++) {
		size_t sl = strnlen(nets[i].ssid, NETPLAY_SSID_MAX - 1);

		memcpy(ssids[i], nets[i].ssid, sl);
		ssids[i][sl] = '\0';
	}
	return i;
}

static bool nop_join_start(const char *ssid, const char *pass)
{
	return wifi_join_temp(ssid, pass);
}

static int nop_join_poll(char *addr, unsigned n)
{
	static unsigned at;
	unsigned now = plat_now_ms();

	if (at && now - at < 500u) return 0;
	at = now ? now : 1;
	return wifi_join_temp_poll(addr, (int)n);
}

static void nop_join_end(void)
{
	wifi_join_temp_end();
	if (g_radio_known && g_radio_was_off) wifi_down();
	g_radio_known = g_radio_was_off = false;
}

static void nop_notice(netplay_news what, int player, const char *peer)
{
	char body[96];

	(void)peer;
	if (what == NETPLAY_NEWS_LINKED)
		snprintf(body, sizeof body, T(S_NETPLAY_NOTICE_LINKED), player == 2 ? 2 : 1);
	else
		snprintf(body, sizeof body, "%s", T(S_NETPLAY_NOTICE_LOST));
	notice_queue(NQ_SET, 0, 3000, T(S_NETPLAY_ROW), body, NULL, 0, 0);
}

static bool nop_resident(const char *line)
{
	return plat_resident_line("%s", line);
}

static const netplay_ops g_netplay_ops = {
	nop_resident,
	plat_resident_poll_netplay,
	linknet_code,
	nop_lan_ip,
	nop_hs_start,
	nop_hs_poll,
	nop_hs_stop,
	nop_scan_start,
	nop_scan_poll,
	nop_scan_take,
	nop_join_start,
	nop_join_poll,
	nop_join_end,
	linknet_open_bcast,
	linknet_send,
	linknet_recv,
	linknet_close,
	plat_now_ms,
	nop_notice,
};

static void self_address(char *mac, unsigned n)
{
	char got[32] = "", serial[64];
	unsigned i;

	file_head(WLAN_ADDRESS, got, sizeof got);
	if (link_mac_or_serial(got, NULL, mac, n)) return;
	for (i = 0; i < sizeof SERIALS / sizeof SERIALS[0]; i++) {
		serial[0] = '\0';
		file_head(SERIALS[i], serial, sizeof serial);
		if (link_mac_or_serial(NULL, serial, mac, n)) return;
	}
	if (n) mac[0] = '\0';
}

void netplay_setup(void)
{
	char mac[32] = "";

	self_address(mac, sizeof mac);
	netplay_use_model(plat_profile()->short_name);
	netplay_use(&g_netplay_ops, mac);
	plat_resident_on_netplay(netplay_on_diatom);
}

bool netplay_row_has_wifi(void)
{
	return hotspot_available() || netplay_lan_available(NULL, 0);
}

/* ---- drawing helpers ------------------------------------------------------ */

typedef struct {
	char big[128];
	char line[3][160];
	char hosts[LINKPANEL_HOSTS][128];
	char legend[256];
} np_bufs;

static bool state_is_tiles(netplay_state st)
{
	return st == NETPLAY_OFF || st == NETPLAY_FAILED || st == NETPLAY_LOST;
}

static const char *tiles_status_line(netplay_state st, netplay_failure why,
                                     netplay_mode mode, const char *lan_ip, np_bufs *b)
{
	if (st == NETPLAY_LOST) return T(S_LINK_LOST_LINE);
	if (st == NETPLAY_FAILED) {
		switch (why) {
		case NETPLAY_FAIL_NETWORK: return T(S_NETPLAY_FAIL_NETWORK);
		case NETPLAY_FAIL_JOIN:    return T(S_NETPLAY_FAIL_JOIN);
		case NETPLAY_FAIL_CODE:    return T(S_NETPLAY_FAIL_CODE);
		case NETPLAY_FAIL_ROM:     return T(S_NETPLAY_FAIL_ROM);
		case NETPLAY_FAIL_CORE:    return T(S_NETPLAY_FAIL_CORE);
		case NETPLAY_FAIL_VER:     return T(S_NETPLAY_FAIL_VER);
		case NETPLAY_FAIL_STATE:   return T(S_NETPLAY_FAIL_STATE);
		default:                   return T(S_NETPLAY_FAIL_CONNECT);
		}
	}
	if (mode == NETPLAY_MODE_LAN && lan_ip && lan_ip[0])
		snprintf(b->line[0], sizeof b->line[0], T(S_NETPLAY_MODE_LAN), lan_ip, netplay_delay());
	else
		snprintf(b->line[0], sizeof b->line[0], T(S_NETPLAY_MODE_HOTSPOT), netplay_delay());
	return b->line[0];
}

static const int MARKS[2] = { UI_GLYPH_BEACON, UI_GLYPH_SEARCH };

static void show_tiles(app *a, netplay_state st, netplay_failure why,
                       netplay_mode mode, bool can_switch, const char *lan_ip, int sel)
{
	menu_row rows[5];
	key_hint hh[5];
	np_bufs b;
	int nh = 0;

	hh[nh++] = (key_hint){ KEYHINT_LEFT_RIGHT, T(S_KEYHINT_MOVE) };
	hh[nh++] = (key_hint){ "A", T(S_KEYHINT_CHOOSE) };
	if (can_switch) hh[nh++] = (key_hint){ "Y", T(S_NETPLAY_HINT_MODE) };
	hh[nh++] = (key_hint){ "L1/R1", T(S_NETPLAY_HINT_DELAY) };
	hh[nh++] = (key_hint){ "B", T(S_KEYHINT_CLOSE_TILES) };
	keyhints_pack(hh, nh, b.legend, sizeof b.legend);

	rows[0] = (menu_row){ T(S_LINK_HOST), T(S_LINK_HOST_LINE), true };
	rows[1] = (menu_row){ T(S_LINK_JOIN), T(S_LINK_JOIN_LINE), true };
	rows[2] = MENU_NOTE(NULL);
	rows[3] = MENU_NOTE(tiles_status_line(st, why, mode, lan_ip, &b));
	rows[4] = MENU_NOTE(b.legend);
	tiles_show(a, PANEL_TILES, T(S_NETPLAY_ROW), rows, 5, MARKS, 2, sel);
}

static void show_panel(app *a, netplay_state st, bool stopping, int host_sel)
{
	menu_row rows[6 + LINKPANEL_HOSTS + 1];
	const char *lines[3] = { NULL, NULL, NULL };
	const char *code = NULL;
	bool dots = false;
	np_bufs b;
	int n = 0, i, nhosts = 0;
	netplay_mode mode = netplay_mode_now();

	memset(&b, 0, sizeof b);
	if (stopping) {
		snprintf(b.big, sizeof b.big, "%s", T(S_LINK_STOPPING));
		dots = true;
	} else if (st == NETPLAY_HOST_STARTING) {
		snprintf(b.big, sizeof b.big, "%s", T(S_LINK_STARTING));
		dots = true;
		snprintf(b.legend, sizeof b.legend, "%s", b_legend(S_KEYHINT_STOP));
	} else if (st == NETPLAY_HOST_WAITING) {
		snprintf(b.big, sizeof b.big, "%s", T(S_NETPLAY_WAITING));
		if (mode == NETPLAY_MODE_LAN) {
			snprintf(b.line[0], sizeof b.line[0], T(S_NETPLAY_THIS_LAN),
			         netplay_self_name(), netplay_lan_ip());
			lines[0] = b.line[0];
			lines[1] = T(S_NETPLAY_THEN_JOIN_LAN);
		} else {
			snprintf(b.line[0], sizeof b.line[0], T(S_NETPLAY_THIS_HOTSPOT),
			         netplay_self_name());
			lines[0] = b.line[0];
			lines[1] = T(S_NETPLAY_THEN_JOIN_CODE);
			if (netplay_code()[0]) code = netplay_code();
		}
		dots = true;
		snprintf(b.legend, sizeof b.legend, "%s", b_legend(S_KEYHINT_STOP));
	} else if (st == NETPLAY_JOIN_LOOKING) {
		nhosts = netplay_host_count();
		if (nhosts > LINKPANEL_HOSTS) nhosts = LINKPANEL_HOSTS;
		if (nhosts > 0) {
			key_hint hh[3] = {
				{ "^ v", T(S_KEYHINT_MOVE) },
				{ "A", T(S_KEYHINT_CHOOSE) },
				{ "B", T(S_KEYHINT_STOP) },
			};

			snprintf(b.big, sizeof b.big, "%s", T(S_LINK_PICK));
			keyhints_pack(hh, 3, b.legend, sizeof b.legend);
		} else {
			snprintf(b.big, sizeof b.big, "%s",
			         T(mode == NETPLAY_MODE_LAN ? S_NETPLAY_LOOKING_LAN : S_NETPLAY_LOOKING_HOTSPOT));
			lines[0] = T(S_NETPLAY_THEN_HOST);
			dots = true;
			snprintf(b.legend, sizeof b.legend, "%s", b_legend(S_KEYHINT_STOP));
		}
	} else if (st == NETPLAY_JOIN_WIFI || st == NETPLAY_JOIN_CONNECTING) {
		const char *peer = netplay_peer_name();

		snprintf(b.big, sizeof b.big, T(S_NETPLAY_CONNECTING), peer[0] ? peer : "...");
		dots = true;
		snprintf(b.legend, sizeof b.legend, "%s", b_legend(S_KEYHINT_STOP));
	} else if (st == NETPLAY_SYNCING) {
		snprintf(b.big, sizeof b.big, "%s", T(S_NETPLAY_SYNCING));
		dots = true;
		snprintf(b.legend, sizeof b.legend, "%s", b_legend(S_KEYHINT_STOP));
	} else if (st == NETPLAY_LINKED) {
		key_hint hh[2] = {
			{ "A", T(S_KEYHINT_DISCONNECT) },
			{ "B", T(S_KEYHINT_CLOSE) },
		};

		snprintf(b.big, sizeof b.big, T(S_NETPLAY_CONNECTED_AS), netplay_player() == 2 ? 2 : 1);
		snprintf(b.line[0], sizeof b.line[0], T(S_NETPLAY_STATS),
		         netplay_delay(), netplay_rollbacks());
		lines[0] = b.line[0];
		keyhints_pack(hh, 2, b.legend, sizeof b.legend);
	}

	rows[n++] = (menu_row){ b.big, NULL, false };
	for (i = 0; i < 3; i++) rows[n++] = (menu_row){ lines[i], NULL, false };
	rows[n++] = (menu_row){ dots ? "..." : NULL, NULL, false };
	rows[n++] = (menu_row){ code, NULL, false };
	if (st == NETPLAY_JOIN_LOOKING && !stopping) {
		for (i = 0; i < nhosts; i++) {
			const netplay_host_info *h = netplay_host_at(i);

			if (!h) continue;
			if (mode == NETPLAY_MODE_LAN && h->game[0])
				snprintf(b.hosts[i], sizeof b.hosts[i], "%s · %s", h->name, h->game);
			else
				snprintf(b.hosts[i], sizeof b.hosts[i], "%s", h->name);
			rows[n++] = (menu_row){ b.hosts[i], NULL, true };
		}
	}
	rows[n++] = MENU_NOTE(b.legend);
	panel_show(a, PANEL_LINK, T(S_NETPLAY_ROW), rows, n, host_sel, 0, a->tint, NULL, false, 0, NULL);
}

static void show_held(app *a)
{
	menu_row rows[7];
	key_hint hh[1] = { { "X", T(S_GAMEMENU_QUIT) } };
	char legend[128];

	keyhints_pack(hh, 1, legend, sizeof legend);
	rows[0] = (menu_row){ T(S_NETPLAY_HELD), NULL, false };
	rows[1] = (menu_row){ T(S_NETPLAY_HELD_LINE), NULL, false };
	rows[2] = (menu_row){ NULL, NULL, false };
	rows[3] = (menu_row){ NULL, NULL, false };
	rows[4] = (menu_row){ "...", NULL, false };
	rows[5] = (menu_row){ NULL, NULL, false };
	rows[6] = MENU_NOTE(legend);
	panel_show(a, PANEL_LINK, T(S_NETPLAY_ROW), rows, 7, 0, 0, a->tint, NULL, false, 0, NULL);
}

static void page_frame_panel(app *a, SDL_Texture *bg, netplay_state st, bool stopping)
{
	paused_backdrop(a, bg, 1.0f);
	show_panel(a, st, stopping, 0);
	plat_present();
}

static void stop_shown(app *a, SDL_Texture *bg)
{
	if (netplay_owes_wifi())
		page_frame_panel(a, bg, netplay_state_now(), true);
	netplay_stop();
}

/* ---- public screens ------------------------------------------------------- */

netplay_page_end netplay_page(app *a, SDL_Texture *bg, const char *core, const char *game)
{
	char lan_ip[NETPLAY_ADDR_MAX] = "";
	bool lan_avail = netplay_lan_available(lan_ip, sizeof lan_ip);
	bool hs_avail = hotspot_available();
	bool can_switch = lan_avail && hs_avail;
	netplay_mode mode;
	netplay_state was = netplay_state_now();
	int lv, sel = 0, host_sel = 0;
	bool done = false, linked = false, quit = false;
	float k;

	if (was == NETPLAY_OFF) {
		mode = lan_avail ? NETPLAY_MODE_LAN : NETPLAY_MODE_HOTSPOT;
		netplay_mode_set(mode);
	} else {
		mode = netplay_mode_now();
	}

	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	lv = panel_open();
	while (!done && !want_quit) {
		netplay_state st;

		plat_input_poll(&a->in);
		ui_sounds_follow();
		if (a->in.pressed[IN_MENU] || menu_closing()) {
			if (a->in.pressed[IN_MENU]) menu_leaving(a);
			done = true;
		}
		levels_keys(&a->in, BOOST_HIDE);
		if (a->in.pressed[IN_POWER] || idle_due(a)) {
			plat_note_power_pressed();
			plat_resident_line("STOP");
			done = true;
		}
		st = netplay_state_now();
		if (st == NETPLAY_LINKED && was != NETPLAY_LINKED) {
			uisound_play(DS_SOUND_ACCEPT);
			linked = done = true;
			break;
		}
		was = st;
		if (!done && a->in.pressed[IN_X]) {
			uisound_play(DS_SOUND_ACCEPT);
			quit = done = true;
			break;
		}
		if (!done && state_is_tiles(st)) {
			bool left = in_repeat(&a->in, IN_LEFT);
			bool right = in_repeat(&a->in, IN_RIGHT);

			if (left || right) {
				moved_sound(a, left ? IN_LEFT : IN_RIGHT);
				sel = !sel;
			}
			if (a->in.pressed[IN_Y] && can_switch) {
				uisound_play(DS_SOUND_MOVE);
				mode = (mode == NETPLAY_MODE_LAN) ? NETPLAY_MODE_HOTSPOT : NETPLAY_MODE_LAN;
				netplay_mode_set(mode);
			}
			if (a->in.pressed[IN_L1]) {
				uisound_play(DS_SOUND_MOVE);
				netplay_delay_step(-1);
			} else if (a->in.pressed[IN_R1]) {
				uisound_play(DS_SOUND_MOVE);
				netplay_delay_step(+1);
			}
			if (a->in.pressed[IN_ACCEPT]) {
				uisound_play(DS_SOUND_ACCEPT);
				if (st != NETPLAY_OFF) stop_shown(a, bg);
				if (mode == NETPLAY_MODE_LAN && !lan_avail) {
					uisound_play(DS_SOUND_DENY);
				} else if (mode == NETPLAY_MODE_HOTSPOT && !hs_avail) {
					uisound_play(DS_SOUND_DENY);
				} else if (sel == 0) {
					if (mode == NETPLAY_MODE_HOTSPOT)
						page_frame_panel(a, bg, NETPLAY_HOST_STARTING, false);
					if (!netplay_host(mode, core, game))
						uisound_play(DS_SOUND_DENY);
				} else {
					if (!netplay_join_look(mode, core, game))
						uisound_play(DS_SOUND_DENY);
				}
				host_sel = 0;
			} else if (a->in.pressed[IN_BACK]) {
				uisound_play(DS_SOUND_BACK);
				done = true;
			}
		} else if (!done) {
			int nhosts = netplay_host_count();

			if (nhosts > LINKPANEL_HOSTS) nhosts = LINKPANEL_HOSTS;
			if (st == NETPLAY_JOIN_LOOKING && nhosts > 0) {
				bool up = in_repeat(&a->in, IN_UP);
				bool down = in_repeat(&a->in, IN_DOWN);

				if (host_sel >= nhosts) host_sel = nhosts - 1;
				if (up || down) {
					moved_sound(a, up ? IN_UP : IN_DOWN);
					host_sel = (host_sel + (up ? -1 : 1) + nhosts) % nhosts;
				}
				if (a->in.pressed[IN_ACCEPT]) {
					const netplay_host_info *h = netplay_host_at(host_sel);

					uisound_play(DS_SOUND_ACCEPT);
					if (h && mode == NETPLAY_MODE_LAN) {
						if (!netplay_join_pick_lan(host_sel))
							uisound_play(DS_SOUND_DENY);
					} else if (h) {
						char title[128], typed[24] = "";

						snprintf(title, sizeof title, T(S_LINK_CODE_ASK), h->name);
						if (keyboard_prompt(a, title, typed, (int)sizeof typed) == KB_ACCEPT &&
						    a->running && !netplay_join_pick_hotspot(host_sel, typed))
							uisound_play(DS_SOUND_DENY);
						memset(typed, 0, sizeof typed);
					}
					plat_input_flush();
					memset(&a->in, 0, sizeof a->in);
					continue;
				}
			} else if (st == NETPLAY_LINKED && a->in.pressed[IN_ACCEPT]) {
				uisound_play(DS_SOUND_BACK);
				stop_shown(a, bg);
			} else if (a->in.pressed[IN_ACCEPT]) {
				uisound_play(DS_SOUND_DENY);
			}
			if (a->in.pressed[IN_BACK]) {
				uisound_play(DS_SOUND_BACK);
				if (st == NETPLAY_LINKED) {
					done = true;
				} else {
					stop_shown(a, bg);
				}
			}
		}
		if (a->in.pressed[IN_ACCEPT] || a->in.pressed[IN_BACK] ||
		    a->in.pressed[IN_Y] || a->in.pressed[IN_L1] || a->in.pressed[IN_R1]) {
			plat_input_flush();
			memset(&a->in, 0, sizeof a->in);
		}
		if (!panel_frame(a, lv, &k)) continue;
		tick_theme(a);
		paused_backdrop(a, bg, k);
		st = netplay_state_now();
		if (state_is_tiles(st)) {
			lan_avail = netplay_lan_available(lan_ip, sizeof lan_ip);
			can_switch = lan_avail && hs_avail;
			show_tiles(a, st, netplay_failure_now(), mode, can_switch, lan_ip, sel);
		} else {
			show_panel(a, st, false, host_sel);
		}
#ifdef ZYPEROS_DESK
		desk_note_focus(T(S_NETPLAY_ROW), state_is_tiles(st) ? sel : host_sel, "");
#endif
		plat_present();
		ui_frame_rest(8);
	}
	if (!linked && !quit && netplay_state_now() != NETPLAY_OFF &&
	    netplay_state_now() != NETPLAY_LINKED)
		stop_shown(a, bg);
	panel_close(a, lv, false);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	return quit ? NETPLAY_PAGE_QUIT : linked ? NETPLAY_PAGE_LINKED : NETPLAY_PAGE_BACK;
}

netplay_held_end netplay_held(app *a, SDL_Texture *bg)
{
	netplay_held_end end = NETPLAY_HELD_ON;
	bool done = false;
	char said[32];
	int lv;
	float k;

	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	lv = panel_open();
	while (!done && !want_quit) {
		plat_input_poll(&a->in);
		ui_sounds_follow();
		levels_keys(&a->in, BOOST_HIDE);
		if (plat_resident_sync_line("NETPLAYBACK", said, sizeof said, 0)) {
			done = true;
			break;
		}
		if (a->in.pressed[IN_POWER] || idle_due(a)) {
			plat_note_power_pressed();
			plat_resident_line("STOP");
			end = NETPLAY_HELD_STOPPED;
			done = true;
			break;
		}
		if (a->in.pressed[IN_X]) {
			uisound_play(DS_SOUND_ACCEPT);
			end = NETPLAY_HELD_QUIT;
			done = true;
			break;
		}
		if (!panel_frame(a, lv, &k)) continue;
		tick_theme(a);
		paused_backdrop(a, bg, k);
		show_held(a);
#ifdef ZYPEROS_DESK
		desk_note_focus(T(S_NETPLAY_ROW), 0, "");
#endif
		plat_present();
		ui_frame_rest(8);
	}
	panel_close(a, lv, false);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	return end;
}

enum { NP_LOST_ALONE, NP_LOST_QUIT, NP_LOST_ROWS };
static const int NP_LOST_MARKS[NP_LOST_ROWS] = { UI_GLYPH_PLAY, UI_GLYPH_CANCEL };

static void show_lost(app *a, int sel)
{
	menu_row rows[NP_LOST_ROWS + 1];

	rows[NP_LOST_ALONE] = (menu_row){ T(S_LINK_ALONE), T(S_LINK_ALONE_LINE), true };
	rows[NP_LOST_QUIT] = (menu_row){ T(S_GAMEMENU_QUIT), T(S_LINK_QUIT_LINE), true };
	rows[NP_LOST_ROWS] = MENU_NOTE(list_hints(T(S_LINK_ALONE)));
	tiles_show(a, PANEL_LIST, T(S_LINK_LOST_HEADING), rows, NP_LOST_ROWS + 1,
	           NP_LOST_MARKS, NP_LOST_ROWS, sel);
}

netplay_lost_end netplay_lost_ask(app *a, SDL_Texture *bg)
{
	usbpower_guard guard;
	int choice = -1, sel = NP_LOST_ALONE, lv;
	float k;

	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	lv = panel_open();
	ask_guard_start(a, &guard);
	while (choice < 0) {
		int v, h;

		plat_input_poll(&a->in);
		ask_settle(a, &guard);
		ui_sounds_follow();
		levels_keys(&a->in, BOOST_HIDE);
		if (a->in.pressed[IN_POWER] || idle_due(a)) {
			plat_note_power_pressed();
			choice = NP_LOST_ROWS;
			break;
		}
		if (want_quit) {
			choice = NP_LOST_ROWS;
			break;
		}
		v = in_repeat_axis(&a->in, IN_UP, IN_DOWN);
		h = in_repeat_axis(&a->in, IN_LEFT, IN_RIGHT);
		if (v || h) {
			in_button b = v < 0 ? IN_UP : v > 0 ? IN_DOWN : h < 0 ? IN_LEFT : IN_RIGHT;

			moved_sound(a, b);
			sel = (sel + (b == IN_UP || b == IN_LEFT ? -1 : 1) + NP_LOST_ROWS) % NP_LOST_ROWS;
		}
		if (a->in.pressed[IN_ACCEPT]) {
			uisound_play(DS_SOUND_ACCEPT);
			choice = sel;
		} else if (a->in.pressed[IN_BACK]) {
			uisound_play(DS_SOUND_BACK);
			choice = NP_LOST_ALONE;
		} else if (a->in.pressed[IN_X]) {
			uisound_play(DS_SOUND_ACCEPT);
			choice = NP_LOST_QUIT;
		}
		if (choice >= 0 || !panel_frame(a, lv, &k)) continue;
		tick_theme(a);
		paused_backdrop(a, bg, k);
		show_lost(a, sel);
#ifdef ZYPEROS_DESK
		desk_note_focus(T(S_LINK_LOST_HEADING), sel, "");
#endif
		plat_present();
		ui_frame_rest(8);
	}
	g_tiles_hints = true;
	panel_close(a, lv, false);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	if (choice == NP_LOST_ROWS) {
		plat_resident_line("STOP");
		return NETPLAY_LOST_STOPPED;
	}
	if (choice == NP_LOST_QUIT) return NETPLAY_LOST_QUIT;
	stop_shown(a, bg);
	return NETPLAY_LOST_ALONE;
}

void netplay_game_end(app *a)
{
	netplay_game_over();
	if (netplay_owes_wifi()) wait_panel(a, T(S_NETPLAY_ROW), T(S_LINK_STOPPING));
	netplay_stop();
}
