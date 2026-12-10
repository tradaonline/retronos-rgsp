/* SPDX-License-Identifier: GPL-3.0-only */
#include "player2_screen.h"

#include "aout_route.h"
#include "app.h"
#include "hare.h"
#include "ingame_screen.h"
#include "keyhints.h"
#include "look.h"
#include "mdns.h"
#include "p2.h"
#include "p2panel.h"
#include "p2share.h"
#include "panel.h"
#include "spawn.h"
#include "sshlink.h"
#include "uisound.h"
#include "usblink.h"
#include "usbport.h"
#include "webtheme.h"
#include "zyperdraw.h"
#include "levels.h"
#include "linebreak.h"
#include "p2d/door.h"
#ifdef ZYPEROS_DESK
#include "device/desk.h"
#endif

#include <SDL.h>
#include <SDL_image.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* ---------- NES Player 2 ---------------------------------------------------
 *
 * The in-game menu's Player 2 row on an NES game opens this page over the
 * paused game (src/p2.h, src/p2panel.h): A starts it, for a computer on the
 * cable, on the Wi-Fi network the handheld has joined, or on the handheld's
 * own Wi-Fi when an adapter is in and no network is joined, and stops it; Y
 * takes the other of the two Wi-Fi ways where both are there (a network that
 * keeps phones apart needs the handheld's own), and the page opens on the
 * way last started on that network. B closes the page, and Continue goes
 * back to the game with it on. The page says how a friend joins and who is
 * playing; a notice over the game says when one joins or leaves. Every end
 * of the game stops it (launch). */

typedef struct {
	char how[192];
	char addr[96];
	char who[P2PANEL_STATUS][32];
	char way[64];
} p2_bufs;

/* The way last started on each network (p2.h's p2_way_of), on this handheld */
#define P2_WAY_KEY  "p2.way"
#define P2_WAYS_BUF 512                 /* 8 lines of a letter, 32 bytes and a break */
/* Y's word on the handheld's own Wi-Fi is the network's name, cut past this
 * many letters so the legend keeps its three hints on one line */
#define P2_WAY_NAME 14

/* --player2 KIND: the page as a shot draws it, and the row's value with
 * --gamemenu (shot_draw_player2) */
bool    g_shot_p2;
p2_view g_shot_p2_view;

/* The state the in-game menu's row says */
p2_state p2_row_state(void)
{
	return g_shot_p2 ? g_shot_p2_view.st : p2_state_now();
}

/* The page's rows, from the view: the code's text (none while it is not
 * shown), the network and its password beside it with the address under
 * them, the line that says what to do, a line per player and the key
 * legend. What src/p2panel.c draws and what the panel's copy keeps
 * (snap_record), so a shot of it is the page. */
/* Letters, for lb_fit: a network's name is cut by how many it has */
static int p2_letters(void *ctx, const char *s)
{
	int n = 0;

	(void)ctx;
	for (; *s; s++)
		if (((unsigned char)*s & 0xC0) != 0x80) n++;
	return n;
}

static int p2_rows(const p2_view *v, menu_row *rows, p2_bufs *b)
{
	const bool on = v->st == P2_WAITING || v->st == P2_CONNECTED;
	const bool net = v->link == P2_NETWORK;
	const bool code = on && (v->link == P2_HOTSPOT || net) && !v->starting && !v->joining &&
	                  !v->closing && v->qr && v->qr[0];
	const char *legend;
	key_hint h[3];
	int n = 0, k, nh = 0;

	/* The stop's moment: the hotspot's says the Wi-Fi is coming back */
	if (v->closing && v->link == P2_HOTSPOT) snprintf(b->how, sizeof b->how, "%s", T(S_XFER_CLOSING_HOTSPOT));
	else if (v->closing) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_STOPPING));
	else if (v->starting) snprintf(b->how, sizeof b->how, "%s", T(S_XFER_STARTING_HOTSPOT));
	else if (v->joining) snprintf(b->how, sizeof b->how, T(S_PLAYER2_JOINING), v->net ? v->net : "");
	else if (v->st == P2_FAILED) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_FAILED));
	else if (code) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_SCAN));
	/* The name, which is what a person types: retronosflip.local/play */
	else if (on && v->link == P2_CABLE) snprintf(b->how, sizeof b->how, T(S_PLAYER2_CABLE), v->url);
	else if (v->link == P2_HOTSPOT) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_INTRO_WIFI));
	else if (net) snprintf(b->how, sizeof b->how, T(S_PLAYER2_INTRO_NETWORK), v->net ? v->net : "");
	else if (v->link == P2_CABLE) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_INTRO_CABLE));
	else snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_NO_LINK));
	/* On the cable, the port's word about which cable, where it has one
	 * (usbport.h: a host by default, whose USB-C to USB-C cable makes the
	 * computer wait), as File Transfer's way in says it */
	if (!v->closing && !v->starting && v->st != P2_FAILED && v->link == P2_CABLE &&
	    plat_usb_port()->cable_hint) {
		size_t at = strlen(b->how);

		snprintf(b->how + at, sizeof b->how - at, " %s", T(plat_usb_port()->cable_hint));
	}

	/* On the network the code opens the page with the PIN in it, and beside
	 * it the network's name and the PIN where the hotspot's network and
	 * password are (`live` says the value is the PIN, drawn at title size) */
	rows[n++] = (menu_row){ code ? v->qr : "", NULL, false };
	rows[n++] = (menu_row){ T(S_HOTPANEL_NETWORK), code ? (net ? v->net : v->ssid) : NULL, false };
	if (net) rows[n++] = (menu_row){ "PIN", code ? v->pin : NULL, true };
	else rows[n++] = (menu_row){ T(S_PANEL_PASSWORD), code ? v->pass : NULL, false };
	/* The address too: on the hotspot for a phone whose sign-in page does
	 * not open by itself once it joined, on the network for a computer or a
	 * phone that types it (the PIN then asked on the page); the page's own,
	 * which p2d lets in */
	b->addr[0] = '\0';
	if (code) snprintf(b->addr, sizeof b->addr, T(S_PLAYER2_OR_OPEN), v->url);
	rows[n++] = (menu_row){ b->addr, NULL, false };
	rows[n++] = (menu_row){ b->how, NULL, false };
	/* A line for each player a friend can be: player 2 on the NES, and on
	 * a system with more, 3 and 4 the same way */
	for (k = 0; k + 2 <= v->players && k < P2PANEL_STATUS; k++) {
		const char *st = v->starting || v->joining ? T(S_HOTPANEL_STARTING)
		               : !on ? T(S_MENU_OFF)
		               : v->guests & (1u << k) ? T(S_PLAYER2_CONNECTED) : T(S_PLAYER2_WAITING);

		snprintf(b->who[k], sizeof b->who[k], T(S_PLAYER2_PLAYER), k + 2);
		rows[n++] = (menu_row){ b->who[k], st, false };
	}
	/* A starts or stops it ("stop", since "turn off" and "close" are one
	 * word in Chinese); Y the other Wi-Fi way, "Own Wi-Fi" on the network
	 * and the network's name on the handheld's own; with nothing to start it
	 * over, only B */
	if (on) h[nh++] = (key_hint){ "A", T(S_KEYHINT_STOP) };
	else if (v->link != P2_NO_LINK) h[nh++] = (key_hint){ "A", T(S_KEYHINT_TURN_ON) };
	if (v->other == P2_HOTSPOT) {
		h[nh++] = (key_hint){ "Y", T(S_KEYHINT_OWN_WIFI) };
	} else if (v->other == P2_NETWORK && v->net && v->net[0]) {
		lb_fit(v->net, b->way, sizeof b->way, P2_WAY_NAME, p2_letters, NULL);
		h[nh++] = (key_hint){ "Y", b->way };
	}
	h[nh++] = (key_hint){ "B", T(S_KEYHINT_CLOSE) };
	legend = nh > 1 ? keyhints_legend(h, nh) : b_legend(S_KEYHINT_CLOSE);
	rows[n++] = MENU_NOTE(legend);
	return n;
}

/* The page's panel from its rows, as panel_show and the panel's copy draw
 * it (PANEL_P2), at `pose`: its lift on the screen at the panel's size, the
 * panel into the pass, as menu_panel moves its own */
void p2_panel(app *a, const char *heading, const menu_row *rows, int n,
              unsigned accent, mm_pose pose)
{
	bool posed = pose.scale != 1.0f || pose.alpha != 1.0f, lifted = false;
	p2panel p;
	SDL_Rect q;
	int i;

	if (n < 6) return;
	memset(&p, 0, sizeof p);
	p.heading = heading;
	p.accent = accent;
	p.qr = rows[0].label;
	p.ssid = rows[1].value;
	p.pass = rows[2].value;
	p.ssid_what = rows[1].label;
	p.pass_what = rows[2].label;
	p.pass_big = rows[2].live;
	p.addr = rows[3].label;
	p.how = rows[4].label;
	for (i = 5; i < n - 1 && p.nwho < P2PANEL_STATUS; i++, p.nwho++) {
		p.who[p.nwho] = rows[i].label;
		p.state[p.nwho] = rows[i].value;
	}
	p.legend = rows[n - 1].label;
	q = p2panel_rect(&p);
	if (posed) {
		SDL_FRect f = panel_scaled(&q, pose.scale);
		SDL_Rect fq = { (int)(f.x + 0.5f), (int)(f.y + 0.5f), (int)(f.w + 0.5f), (int)(f.h + 0.5f) };

		ui_lift_k(a->r, &fq, accent, UI_LIFT_PANEL, pose.alpha);
		lifted = true;
		posed = panel_pass_begin(a);
	}
	p2panel_draw(a->r, &p, !lifted);
	if (posed) panel_pass_end(a, &q, pose);
}

/* The Wi-Fi network the handheld has joined, as the page read it (its name
 * by wifi_status, a fork: at the page's open and when a new address comes,
 * never while Player 2 is on, so it stays for Y's way back from the
 * handheld's own Wi-Fi, whose start took the network away); its address
 * then; the way to start there (Y, or the way last started there, p2.way);
 * and an adapter that can make the hotspot, and an address on the network,
 * at the last look */
static char    g_p2_net[WIFI_SSID_MAX];
static char    g_p2_net_addr[48];
static p2_link g_p2_way = P2_NETWORK;
static bool    g_p2_adapter, g_p2_joined;

static bool p2op_net_addr(char *addr, unsigned n);

/* The network's name now, and the way last started on it */
static void p2_net_read(void)
{
	char ssid[WIFI_SSID_MAX], ip[48], list[P2_WAYS_BUF];

	g_p2_net[0] = '\0';
	if (wifi_status(ssid, sizeof ssid, ip, sizeof ip) == WIFI_CONNECTED && ssid[0])
		snprintf(g_p2_net, sizeof g_p2_net, "%s", ssid);
	if (!db_dev() || !db_get_str(db_dev(), P2_WAY_KEY, list, sizeof list, "")) list[0] = '\0';
	g_p2_way = p2_way_of(list, g_p2_net);
}

/* The way just started on the network, first in p2.way, for the next page
 * on it; written only when that changes it */
static void p2_way_keep(p2_link way)
{
	char list[P2_WAYS_BUF], out[P2_WAYS_BUF];

	if (!g_p2_net[0] || !db_dev() || (way != P2_NETWORK && way != P2_HOTSPOT)) return;
	if (!db_get_str(db_dev(), P2_WAY_KEY, list, sizeof list, "")) list[0] = '\0';
	if (p2_way_put(list, g_p2_net, way, out, sizeof out) && strcmp(out, list))
		db_set_str(db_dev(), P2_WAY_KEY, out);
}

/* Which link a start would take now: the cable, the network (or the
 * handheld's own Wi-Fi when that is the way there), the hotspot, or none */
static bool p2_cable_ready(void);
static p2_link p2_look(void)
{
	char ip[48];
	bool addr = p2op_net_addr(ip, sizeof ip);

	g_p2_adapter = hotspot_available();
	if (p2_link_on() == P2_NO_LINK) {
		/* A new address is a network joined, or another one */
		if (addr && strcmp(ip, g_p2_net_addr)) p2_net_read();
		if (!addr) g_p2_net[0] = '\0';
		snprintf(g_p2_net_addr, sizeof g_p2_net_addr, "%s", addr ? ip : "");
	}
	g_p2_joined = addr && g_p2_net[0];
	return p2_link_choose(p2_link_now(g_p2_adapter, p2_cable_ready(), g_p2_joined), g_p2_way, g_p2_adapter);
}

/* The way Y takes: from the network to the handheld's own Wi-Fi, which an
 * adapter makes, and back to the network it was on; P2_NO_LINK for none */
static p2_link p2_other(p2_link can)
{
	switch (p2_link_on()) {
	case P2_NETWORK: return g_p2_adapter ? P2_HOTSPOT : P2_NO_LINK;
	case P2_HOTSPOT: return g_p2_net[0] ? P2_NETWORK : P2_NO_LINK;
	case P2_NO_LINK: break;
	default:         return P2_NO_LINK;
	}
	if (can == P2_NETWORK) return g_p2_adapter ? P2_HOTSPOT : P2_NO_LINK;
	if (can == P2_HOTSPOT && g_p2_joined) return P2_NETWORK;
	return P2_NO_LINK;
}

/* The page as it is now, the address shown without its http:// and slash */
static void p2_view_now(p2_view *v, const system_cfg *q, p2_link can, bool starting, bool closing)
{
	static char url[64];
	const p2_system *sys = p2_system_of(q->core);
	const char *u = p2_join_url();
	size_t un;

	memset(v, 0, sizeof *v);
	v->st = p2_state_now();
	/* The link it started on; while off, or after a start that never got
	 * one, the one A would start */
	v->link = p2_link_on();
	if (v->link == P2_NO_LINK) v->link = can;
	v->starting = starting || p2_starting();
	v->joining = p2_joining();
	v->closing = closing;
	v->guests = p2_guests();
	v->players = p2_players() ? p2_players() : sys ? sys->players : 2;
	v->ssid = hotspot_ssid();
	v->pass = hotspot_password();
	v->qr = v->link == P2_NETWORK ? p2_join_code() : hotspot_qr_text();
	v->net = g_p2_net;
	v->pin = p2_pin();
	v->other = p2_other(can);
	if (!strncmp(u, "http://", 7)) u += 7;
	snprintf(url, sizeof url, "%s", u);
	un = strlen(url);
	if (un && url[un - 1] == '/') url[un - 1] = '\0';
	v->url = url;
}

void p2_show(app *a, const p2_view *v)
{
	menu_row rows[5 + P2PANEL_STATUS + 1];
	p2_bufs b;
	int n = p2_rows(v, rows, &b);

	panel_show(a, PANEL_P2, T(S_PLAYER2_ROW), rows, n, -1, 0, a->tint, NULL, false, 0, NULL);
}

/* Whether a computer can play over the cable now. Where the port tells a
 * computer itself (the Pixel 2's PHY: plat_usb_peer), one that is there. A
 * port that is a host by default sees no computer until it is held for one
 * (usbport.h: the R36S's), so there it is whenever nothing is plugged into
 * it, as File Transfer's cable is then (plat_cable_link), or while it is
 * held: A holds it, and the computer's browser opens the page. */
static bool p2_cable_ready(void)
{
	if (plat_usb_port()->host_default) return usbport_held() || usbport_free();
	return plat_usb_peer() == USB_PEER_COMPUTER;
}

/* One frame of the page, shown before something that blocks: the hotspot's
 * start, which waits for the supplicant to stop, and its stop, which waits
 * for the Wi-Fi to come back (as File Transfer's say it, wait_panel) */
static void p2_page_frame(app *a, SDL_Texture *bg, const system_cfg *q, p2_link can,
                          bool starting, bool closing)
{
	p2_view v;

	p2_view_now(&v, q, can, starting, closing);
	paused_backdrop(a, bg, 1.0f);
	p2_show(a, &v);
	plat_present();
}

/* The page, from the in-game menu's row, over the paused game `bg`: true
 * when X closed it (panel.h) */
bool player2_page(app *a, SDL_Texture *bg)
{
	const system_cfg *q = &a->sys.systems[shelf_owner(a, a->sys_cursor,
	                                      a->view[a->sys_cursor].cursor)];
	p2_link can = P2_NO_LINK;
	unsigned looked = 0;
	int lv, done = 0;
	bool quit = false;
	float k;

	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	/* Off, the network is read afresh at the first look; on, it is the one
	 * it was started from */
	if (p2_link_on() == P2_NO_LINK) g_p2_net_addr[0] = '\0';
	lv = panel_open();
	while (!done && !want_quit) {
		unsigned now = plat_now_ms();
		bool on = p2_state_now() == P2_WAITING || p2_state_now() == P2_CONNECTED;

		plat_input_poll(&a->in);
		ui_sounds_follow();
		if (menu_leaving(a)) done = 1;
		levels_keys(&a->in, BOOST_HIDE);
		/* Power stops the game from here, as from the in-game menu's
		 * other pages; the game's end stops Player 2 */
		if (a->in.pressed[IN_POWER] || idle_due(a)) {
			plat_note_power_pressed();
			plat_resident_line("STOP");
			done = 1;
		}
		/* Which link a start would take, looked at five times a second, so
		 * an adapter or a computer plugged in with the page open shows */
		if (!looked || now - looked >= 200u) {
			looked = now ? now : 1;
			can = p2_look();
		}
		/* X is Quit here too, as from any row of the in-game menu this
		 * page opened from (DESIGN.md 11.28, gm_x_row): heard as A is, and
		 * done by the menu's own Quit once the page has closed; the game's
		 * end stops Player 2 */
		if (!done && a->in.pressed[IN_X]) {
			uisound_play(DS_SOUND_ACCEPT);
			quit = true;
			done = 1;
			break;
		}
		if (!done && a->in.pressed[IN_ACCEPT]) {
			if (on) {
				uisound_play(DS_SOUND_BACK);
				p2_page_frame(a, bg, q, can, false, true);
				p2_stop();
			} else if (can == P2_NO_LINK) {
				uisound_play(DS_SOUND_DENY);
			} else {
				uisound_play(DS_SOUND_ACCEPT);
				p2_page_frame(a, bg, q, can, can == P2_HOTSPOT, false);
				if (g_p2_joined) p2_way_keep(can);
				if (!p2_start(q->core, can)) uisound_play(DS_SOUND_DENY);
			}
			plat_input_flush();
			memset(&a->in, 0, sizeof a->in);
		}
		/* Y: the other Wi-Fi way. Off, the page shows it and A starts it;
		 * on, one stops and the other starts: the hotspot's start waits for
		 * the supplicant to stop, and its stop for the Wi-Fi to come back,
		 * whose network p2_tick then waits for */
		if (!done && a->in.pressed[IN_Y]) {
			p2_link other = p2_other(can);

			if (other == P2_NO_LINK) {
				uisound_play(DS_SOUND_DENY);
			} else if (p2_link_on() == P2_NO_LINK) {
				uisound_play(DS_SOUND_MOVE);
				g_p2_way = other;
				can = p2_look();
			} else {
				uisound_play(DS_SOUND_ACCEPT);
				p2_page_frame(a, bg, q, can, false, true);
				p2_stop();
				g_p2_way = other;
				p2_page_frame(a, bg, q, other, other == P2_HOTSPOT, false);
				p2_way_keep(other);
				if (!p2_start(q->core, other)) uisound_play(DS_SOUND_DENY);
				can = other;
			}
			plat_input_flush();
			memset(&a->in, 0, sizeof a->in);
		}
		if (!panel_frame(a, lv, &k)) continue;
		/* Player 2's tick (p2_tick) is in it, as in every screen's loop */
		tick_theme(a);
		paused_backdrop(a, bg, k);
		{
			p2_view v;

			p2_view_now(&v, q, can, false, false);
			p2_show(a, &v);
		}
#ifdef ZYPEROS_DESK
		/* tools/desk's `state`: the page's heading, as a menu says its own */
		desk_note_focus(T(S_PLAYER2_ROW), -1, "");
#endif
		plat_present();
		ui_frame_rest(8);
	}
	/* Closed after a failure: what it left goes too, so the row says off and
	 * the Wi-Fi the player had is back */
	if (p2_state_now() == P2_FAILED) {
		p2_page_frame(a, bg, q, can, false, true);
		p2_stop();
	}
	panel_close(a, lv, false);
	plat_input_flush();
	memset(&a->in, 0, sizeof a->in);
	if (quit) fprintf(stderr, "player 2: X on the page, Quit\n");
	return quit;
}

/* ---- what Player 2 is done with (p2_ops) ---------------------------------- */

static bool p2op_resident(const char *line) { return plat_resident_line("%s", line); }

static bool p2op_answer(const char *prefix, char *out, unsigned n, unsigned ms)
{
	return plat_resident_sync_line(prefix, out, n, (int)ms);
}

/* The theme the handheld shows now (src/webtheme.h), its look with it */
static bool p2op_theme(void)
{
	return webtheme_write(WEBTHEME_FILE, theme(), theme_index() == DS_DARK, look_square());
}

static bool p2op_hotspot_start(void) { return hotspot_start_dns(false); }
static int  p2op_hotspot_poll(void)  { return (int)hotspot_poll(); }
static void p2op_hotspot_stop(void)  { hotspot_stop(); }
static void p2op_cable_up(void)      { usblink_for_transfer(); }
static void p2op_cable_down(void)    { usblink_after_transfer(db_dev()); }

/* The cable's address for p2d (p2.h's cable_ready). The link's bind ends in
 * hwput's child, and only a look at the cable sees that end and hands usb0
 * to its bring-up (gadget.h's gadget_pump, then after_bind): the Pixel 2's
 * page looks five times a second (p2_cable_ready), but a port that is a host
 * by default is looked at by nothing while this page or the game is up, so
 * my R36S brought usb0 up only at the next look, Player 2's stop, and took
 * it down again at once. So the look is made here, at each tick until the
 * address is there; then usb0's address, up, which p2d binds (as USB File
 * Transfer waits for it before its SSH, xs_tick) */
static bool p2op_cable_ready(void)
{
	char ip[64];

	(void)plat_usb_peer();
	return sshlink_if_addr("usb0", ip, sizeof ip) && !strcmp(ip, plat_cable_addr());
}

static bool p2op_mdns_start(void)    { return mdns_start("usb0", plat_cable_addr(), false); }
static void p2op_mdns_poll(unsigned now) { mdns_poll(now); }

/* Developer Mode's SSH has the name on the cable too (dev_ssh_tick), and
 * keeps it for as long as the cable is in; on Wi-Fi as long as it is on */
static void p2op_mdns_stop(void)     { if (!g_dv.run) mdns_stop(); }

static long p2op_spawn(char *const argv[])     { return spawn_child(argv); }
static void p2op_signal(long pid, int sig)     { kill((pid_t)pid, sig); }
static bool p2op_ended(long pid, int *status)  { return spawn_ended(pid, status); }
static unsigned p2op_now(void)                 { return plat_now_ms(); }
static void p2op_sleep(unsigned ms)            { SDL_Delay(ms); }

/* The share's guests, read from the file rather than mapped: a hundred
 * bytes ten times a second, and nothing held from one game to the next,
 * whose share is a new file. No file, or its magic cleared, is no share. */
static int p2op_guests(void)
{
	p2s_head h;
	int fd = open(P2S_PATH, O_RDONLY | O_CLOEXEC);
	ssize_t got;

	if (fd < 0) return -1;
	got = pread(fd, &h, sizeof h, 0);
	close(fd);
	if (got != (ssize_t)sizeof h || h.magic != P2S_MAGIC) return -1;
	return (int)(h.guests & 0x7FFFFFFFu);
}

static void p2op_unshare(void) { unlink(P2S_PATH); }

/* "Player 2 joined" over the game, in the queue with the other pop-ups */
static void p2op_notice(p2_news what, int player)
{
	char body[96];

	if (what == P2_STOPPED) {
		snprintf(body, sizeof body, "%s", T(S_PLAYER2_STOPPED));
		fprintf(stderr, "player 2: said it stopped\n");
	} else {
		snprintf(body, sizeof body, T(what == P2_JOINED ? S_PLAYER2_JOINED : S_PLAYER2_LEFT), player);
		fprintf(stderr, "player 2: player %d %s\n", player, what == P2_JOINED ? "joined" : "left");
	}
	notice_queue(NQ_SET, 0, 3000, T(S_PLAYER2_NOTICE), body, NULL, 0, 0);
}

/* The page's words in the language the handheld is in, as hare's /i18n.js */
static const char *p2op_lang(void) { return lang_code(i18n_lang()); }

/* The Wi-Fi network's address: wlan0's, up (getifaddrs, no fork), as
 * Developer Mode's SSH over Wi-Fi reads it; never the hotspot's own, which
 * is wlan0's while the hotspot is up, and none while hotspot_stop has left
 * it empty and DHCP has not answered yet */
static bool p2op_net_addr(char *addr, unsigned n)
{
	char ip[48];

	if (!n) return false;
	addr[0] = '\0';
	if (!sshlink_if_addr("wlan0", ip, sizeof ip) || !ip[0] || !strcmp(ip, "0.0.0.0") ||
	    !strcmp(ip, hotspot_addr()))
		return false;
	snprintf(addr, n, "%s", ip);
	return true;
}

/* retronosflip.local on the network, probed for first as Wi-Fi File Transfer's
 * is (another ZyperOS may be on it); Developer Mode's SSH over Wi-Fi has the
 * same name on the same address, which goes on as it is (mdns.h), and keeps
 * it after (p2op_mdns_stop) */
static bool p2op_net_mdns_start(const char *addr) { return mdns_start("wlan0", addr, true); }

/* The game's PIN from the kernel's randomness, as File Transfer's
 * (hare.c's make_pin, its note on the modulo's bias included); none when
 * that cannot be read: a lock that is sometimes not a lock is worse than
 * Player 2 not starting */
static bool p2op_pin(char *out, unsigned n)
{
	unsigned char b[P2_PIN_LEN];
	FILE *f;
	size_t got;
	int i;

	if (n < P2_PIN_LEN + 1) return false;
	f = fopen("/dev/urandom", "rb");
	if (!f) return false;
	got = fread(b, 1, sizeof b, f);
	fclose(f);
	if (got != sizeof b) return false;
	for (i = 0; i < P2_PIN_LEN; i++) out[i] = (char)('0' + b[i] % 10);
	out[P2_PIN_LEN] = '\0';
	memset(b, 0, sizeof b);
	return true;
}

/* p2d's count of wrong PINs for the game's PIN (src/p2d/door.h), and that
 * count gone with the PIN it was for */
static int p2op_pin_wrong(void) { return p2_wrong_read(P2_WRONG_FILE); }
static bool p2op_pin_wrong_clear(void)
{
	if (unlink(P2_WRONG_FILE) == 0 || errno == ENOENT) return true;
	fprintf(stderr, "player 2: %s stays: %s\n", P2_WRONG_FILE, strerror(errno));
	return false;
}

static char   g_p2_bin[CFG_STR * 2];
static p2_ops g_p2_ops = {
	p2op_resident, p2op_answer, p2op_theme,
	p2op_hotspot_start, p2op_hotspot_poll, p2op_hotspot_stop,
	p2op_cable_up, p2op_cable_down, p2op_cable_ready,
	p2op_mdns_start, p2op_mdns_poll, p2op_mdns_stop,
	p2op_spawn, p2op_signal, p2op_ended,
	p2op_now, p2op_sleep, p2op_guests, p2op_unshare, p2op_notice, p2op_lang,
	p2op_net_addr, p2op_net_mdns_start, p2op_pin, p2op_pin_wrong, p2op_pin_wrong_clear,
	NULL, NULL, NULL,
};

/* Once, as the launcher starts: p2d beside it on the card, the page in its
 * res/web (mk/payload.sh lays both out) */
void p2_setup(void)
{
	snprintf(g_p2_bin, sizeof g_p2_bin, "%s/p2d", P_ROOT);
	g_p2_ops.p2d = g_p2_bin;
	g_p2_ops.root = P_WEB;
	g_p2_ops.cable_addr = plat_cable_addr();
	p2_use(&g_p2_ops);
}
