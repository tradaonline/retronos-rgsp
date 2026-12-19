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

/* ---------- Player 2 ---------------------------------------------------------
 *
 * The in-game menu's Player 2 row opens this page over the paused game
 * (src/p2.h, src/p2panel.h). Its top is the choice of who plays player 2,
 * Off, Same Buttons and, on an NES game on a handheld with Player 2's
 * radio and cable, a friend's phone (Computer with a computer on the cable)
 * *(my pick in the Player 2 Row lab, 2026-12-10: one page, the heading is
 * the choice)*. Left and Right move along them, the body shows the one under
 * the cursor, and A takes it: Same Buttons at once, Off (which stops the
 * phone's Player 2 too), or the phone, started at once, on a computer on
 * the cable, on the Wi-Fi network the handheld has joined, or on the
 * handheld's own Wi-Fi when an adapter is in and no network is joined, with
 * no Turn On after it; A on the phone while it is on stops it. Under the
 * phone the page is the phone's: Y takes the other of the two Wi-Fi ways
 * where both are there (a network that keeps phones apart needs the
 * handheld's own), and the page opens on the way last started on that
 * network; it says how a friend joins and who is playing. B closes the page,
 * and Continue goes back to the game with it as chosen; a notice over the
 * game says when a friend joins or leaves. The phone wins: Same Buttons
 * cannot be taken while the phone's Player 2 is on, and starting the phone
 * turns it off. Every end of the game ends both (launch). */

typedef struct {
	char how[192];
	char addr[96];
	char who[P2PANEL_STATUS][32];
	char col_small[192];
} p2_bufs;

/* The page's rows (p2_rows), in this order, which p2_panel reads back: the
 * code's text, the network and its password (or the game's PIN) with what
 * each is, the address, the line, the three choices at the top (a name, ""
 * for none; a value for the one in force; live while it can be taken), the
 * picture (its name, the column's sentence beside it; live unless dimmed),
 * the small line under the sentence, a line per player, and the legend */
enum { P2R_QR, P2R_NET, P2R_PASS, P2R_ADDR, P2R_HOW, P2R_CHOICE, P2R_PIC = P2R_CHOICE + P2PANEL_CHOICES,
       P2R_SMALL, P2R_WHO };
#define P2_ROWS (P2R_WHO + P2PANEL_STATUS + 1)
static const char *const P2_PICS[] = { "", "off", "same", "phone", "computer" };

/* The way last started on each network (p2.h's p2_way_of), on this handheld */
#define P2_WAY_KEY  "p2.way"
#define P2_WAYS_BUF 512                 /* 8 lines of a letter, 32 bytes and a break */

/* --player2 KIND: the page as a shot draws it, and the row's value with
 * --gamemenu (shot_draw_player2) */
bool    g_shot_p2;
p2_view g_shot_p2_view;

p2_choice p2_view_chosen(const p2_view *v)
{
	if (v->st == P2_WAITING || v->st == P2_CONNECTED) return P2_CHOICE_PHONE;
	return v->same ? P2_CHOICE_SAME : P2_CHOICE_OFF;
}

/* What the in-game menu's row says */
p2_state p2_row_state(void)
{
	return g_shot_p2 ? g_shot_p2_view.st : p2_state_now();
}

p2_choice p2_row_choice(void)
{
	return g_shot_p2 ? p2_view_chosen(&g_shot_p2_view) : p2_choice_now();
}

p2_link p2_row_link(void)
{
	return g_shot_p2 ? g_shot_p2_view.link : p2_link_on();
}

void player2_row_step(void)
{
	if (p2_choice_now() == P2_CHOICE_PHONE) {
		uisound_play(DS_SOUND_DENY);
		return;
	}
	uisound_play(p2_same_set(!p2_same_on()) ? DS_SOUND_MOVE : DS_SOUND_DENY);
}

/* The page's rows, from the view: the code's text (none while it is not
 * shown), the network and its password beside it with the address under
 * them, the line that says what to do, a line per player and the key
 * legend. What src/p2panel.c draws and what the panel's copy keeps
 * (snap_record), so a shot of it is the page. */
static int p2_rows(const p2_view *v, menu_row *rows, p2_bufs *b)
{
	const bool on = v->st == P2_WAITING || v->st == P2_CONNECTED;
	const bool net = v->link == P2_NETWORK, cable = v->link == P2_CABLE;
	const bool busy = v->starting || v->joining || v->closing;
	const int chosen = (int)p2_view_chosen(v);
	const int nchoice = v->phone ? P2PANEL_CHOICES : 2;
	const int cur = v->cur >= 0 && v->cur < nchoice ? v->cur : 0;
	/* Under the phone: its own page while it is on, on its way, or after a
	 * failure; before it starts, what it is */
	const bool phone_page = cur == P2_CHOICE_PHONE && (on || busy || v->st == P2_FAILED);
	const bool code = phone_page && on && (v->link == P2_HOTSPOT || net) && !busy && v->qr && v->qr[0];
	const char *col_big = NULL;
	p2pic pic = P2PIC_NONE;
	bool pic_dim = false;
	const char *legend;
	key_hint h[3];
	int n = 0, k, nh = 0;

	b->col_small[0] = '\0';
	/* The line under the top. The stop's moment says so whatever is under
	 * the cursor (A on Off stops it too), the hotspot's that the Wi-Fi is
	 * coming back */
	if (v->closing && v->link == P2_HOTSPOT) snprintf(b->how, sizeof b->how, "%s", T(S_XFER_CLOSING_HOTSPOT));
	else if (v->closing) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_STOPPING));
	else if (cur == P2_CHOICE_OFF) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_OFF_HOW));
	else if (cur == P2_CHOICE_SAME) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_SAME_HOW));
	else if (v->starting) snprintf(b->how, sizeof b->how, "%s", T(S_XFER_STARTING_HOTSPOT));
	else if (v->joining) snprintf(b->how, sizeof b->how, T(S_PLAYER2_JOINING), v->net ? v->net : "");
	else if (v->st == P2_FAILED) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_FAILED));
	else if (code) snprintf(b->how, sizeof b->how, "%s", T(S_PLAYER2_SCAN));
	/* The name, which is what a person types: zyperos.local/play */
	else if (on && cable) snprintf(b->how, sizeof b->how, T(S_PLAYER2_CABLE), v->url);
	else snprintf(b->how, sizeof b->how, "%s", T(cable ? S_PLAYER2_COMPUTER_HOW : S_PLAYER2_PHONE_HOW));
	/* On the cable, the port's word about which cable, where it has one
	 * (usbport.h: a host by default, whose USB-C to USB-C cable makes the
	 * computer wait), as File Transfer's way in says it: after the address
	 * while it is on, under the sentence before */
	if (cur == P2_CHOICE_PHONE && on && cable && !v->closing && plat_usb_port()->cable_hint) {
		size_t at = strlen(b->how);

		snprintf(b->how + at, sizeof b->how - at, " %s", T(plat_usb_port()->cable_hint));
	}

	/* The body beside the picture, for a choice that is not the phone's own
	 * page *(the lab's words, 2026-12-10)* */
	if (cur == P2_CHOICE_OFF) {
		pic = P2PIC_OFF;
		col_big = T(S_PLAYER2_OFF_BODY);
		if (on) snprintf(b->col_small, sizeof b->col_small, "%s", T(S_PLAYER2_OFF_STOPS));
	} else if (cur == P2_CHOICE_SAME) {
		pic = P2PIC_SAME;
		col_big = T(S_PLAYER2_SAME_BODY);
		snprintf(b->col_small, sizeof b->col_small, "%s", T(on ? S_PLAYER2_SAME_TAKEN : S_PLAYER2_SAME_PASS));
	} else if (!phone_page) {
		/* The phone before it starts: what it is, and what A does; with
		 * nothing to start it over (no adapter, no computer, no network)
		 * the picture dimmed and what to plug in */
		pic = cable ? P2PIC_COMPUTER : P2PIC_PHONE;
		if (v->link == P2_NO_LINK) {
			pic_dim = true;
			col_big = T(S_PLAYER2_NO_LINK);
		} else {
			col_big = cable ? T(S_PLAYER2_INTRO_CABLE) : net ? NULL : T(S_PLAYER2_INTRO_WIFI);
			if (net) {
				static char intro[192];

				snprintf(intro, sizeof intro, T(S_PLAYER2_INTRO_NETWORK), v->net ? v->net : "");
				col_big = intro;
			}
			snprintf(b->col_small, sizeof b->col_small, "%s", T(cable ? S_PLAYER2_START_CABLE : S_PLAYER2_START_CODE));
			if (cable && plat_usb_port()->cable_hint) {
				size_t at = strlen(b->col_small);

				snprintf(b->col_small + at, sizeof b->col_small - at, " %s", T(plat_usb_port()->cable_hint));
			}
		}
	} else if (!code) {
		/* The phone's page with no code to show (its start, its stop, the
		 * cable, a failure): its picture keeps the code's place */
		pic = cable ? P2PIC_COMPUTER : P2PIC_PHONE;
	}

	/* On the network the code opens the page with the PIN in it, and beside
	 * it the network's name and the game's PIN where the hotspot's network
	 * and password are, the PIN named as the game's own so it never reads as
	 * the network's password (`live` says the value is the PIN, drawn at
	 * title size) */
	rows[n++] = (menu_row){ code ? v->qr : "", NULL, false };
	rows[n++] = (menu_row){ T(S_HOTPANEL_NETWORK), code ? (net ? v->net : v->ssid) : NULL, false };
	if (net) rows[n++] = (menu_row){ T(S_PLAYER2_PIN), code ? v->pin : NULL, true };
	else rows[n++] = (menu_row){ T(S_PANEL_PASSWORD), code ? v->pass : NULL, false };
	/* The address too: on the hotspot for a phone whose sign-in page does
	 * not open by itself once it joined, on the network for a computer or a
	 * phone that types it (the PIN then asked on the page); the page's own,
	 * which p2d lets in */
	b->addr[0] = '\0';
	if (code) snprintf(b->addr, sizeof b->addr, T(S_PLAYER2_OR_OPEN), v->url);
	rows[n++] = (menu_row){ b->addr, NULL, false };
	rows[n++] = (menu_row){ b->how, NULL, false };
	/* The choices: Off, Same Buttons, and the phone where it is offered,
	 * named Computer on the cable. Same Buttons cannot be taken while the
	 * phone's Player 2 is on (the phone wins), nor the phone with nothing
	 * to start it over */
	for (k = 0; k < P2PANEL_CHOICES; k++) {
		const char *name = k >= nchoice ? ""
		                 : k == P2_CHOICE_OFF ? T(S_MENU_OFF_TITLE)
		                 : k == P2_CHOICE_SAME ? T(S_PLAYER2_SAME)
		                 : T(cable ? S_PLAYER2_COMPUTER : S_PLAYER2_PHONE);
		const bool dead = (k == P2_CHOICE_SAME && on) ||
		                  (k == P2_CHOICE_PHONE && !on && v->link == P2_NO_LINK);

		rows[n++] = (menu_row){ name, k == chosen ? MENU_TICK : NULL, !dead };
	}
	rows[n++] = (menu_row){ P2_PICS[pic], col_big, !pic_dim };
	rows[n++] = (menu_row){ b->col_small, NULL, false };
	/* A line for each player a friend can be, under the phone while it is
	 * on or on its way: player 2 on the NES, and on a system with more, 3
	 * and 4 the same way */
	for (k = 0; phone_page && v->st != P2_FAILED && k + 2 <= v->players && k < P2PANEL_STATUS; k++) {
		const char *st = v->starting || v->joining ? T(S_HOTPANEL_STARTING)
		               : !on ? T(S_MENU_OFF)
		               : v->guests & (1u << k) ? T(S_PLAYER2_CONNECTED) : T(S_PLAYER2_WAITING);

		snprintf(b->who[k], sizeof b->who[k], T(S_PLAYER2_PLAYER), k + 2);
		rows[n++] = (menu_row){ b->who[k], st, false };
	}
	/* A: under the phone while it is on, Stop ("stop", since "turn off" and
	 * "close" are one word in Chinese); on another choice that can be taken,
	 * Choose, or Start for the phone, which starts at once. Y the other
	 * Wi-Fi way under the phone, the same word both ways (the page says
	 * which one is on). B closes. */
	if (cur == P2_CHOICE_PHONE && on) h[nh++] = (key_hint){ "A", T(S_KEYHINT_STOP) };
	else if (cur != chosen && rows[P2R_CHOICE + cur].live)
		h[nh++] = (key_hint){ "A", T(cur == P2_CHOICE_PHONE ? S_KEYHINT_START : S_KEYHINT_CHOOSE) };
	if (cur == P2_CHOICE_PHONE && v->other != P2_NO_LINK)
		h[nh++] = (key_hint){ "Y", T(S_KEYHINT_SWITCH_WIFI) };
	h[nh++] = (key_hint){ "B", T(S_KEYHINT_CLOSE) };
	legend = nh > 1 ? keyhints_legend(h, nh) : b_legend(S_KEYHINT_CLOSE);
	rows[n++] = MENU_NOTE(legend);
	return n;
}

/* The page's panel from its rows (p2_rows' order), as panel_show and the
 * panel's copy draw it (PANEL_P2), the cursor at `sel`, at `pose`: its lift
 * on the screen at the panel's size, the panel into the pass, as menu_panel
 * moves its own */
void p2_panel(app *a, const char *heading, const menu_row *rows, int n, int sel,
              unsigned accent, mm_pose pose)
{
	bool posed = pose.scale != 1.0f || pose.alpha != 1.0f, lifted = false;
	p2panel p;
	SDL_Rect q;
	int i;

	if (n < P2R_WHO + 1) return;
	memset(&p, 0, sizeof p);
	p.heading = heading;
	p.accent = accent;
	p.qr = rows[P2R_QR].label;
	p.ssid = rows[P2R_NET].value;
	p.pass = rows[P2R_PASS].value;
	p.ssid_what = rows[P2R_NET].label;
	p.pass_what = rows[P2R_PASS].label;
	p.pass_big = rows[P2R_PASS].live;
	p.addr = rows[P2R_ADDR].label;
	p.how = rows[P2R_HOW].label;
	p.chosen = -1;
	for (i = 0; i < P2PANEL_CHOICES; i++) {
		const menu_row *c = &rows[P2R_CHOICE + i];

		if (!c->label || !c->label[0]) break;
		p.choice[i] = c->label;
		p.dead[i] = !c->live;
		if (c->value) p.chosen = i;
	}
	p.nchoice = i;
	p.cur = sel >= 0 && sel < p.nchoice ? sel : 0;
	for (i = 0; i < (int)(sizeof P2_PICS / sizeof P2_PICS[0]); i++)
		if (rows[P2R_PIC].label && !strcmp(rows[P2R_PIC].label, P2_PICS[i])) p.pic = (p2pic)i;
	p.pic_dim = !rows[P2R_PIC].live;
	p.col_big = rows[P2R_PIC].value;
	p.col_small = rows[P2R_SMALL].label;
	for (i = P2R_WHO; i < n - 1 && p.nwho < P2PANEL_STATUS; i++, p.nwho++) {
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

/* The page as it is now, the address shown without its http:// and slash,
 * the cursor on `cur` */
static void p2_view_now(p2_view *v, const system_cfg *q, p2_link can, bool starting, bool closing,
                        int cur)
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
	v->phone = p2_offered(q->core, plat_player2());
	v->same = p2_same_on();
	v->cur = cur;
	if (!strncmp(u, "http://", 7)) u += 7;
	snprintf(url, sizeof url, "%s", u);
	un = strlen(url);
	if (un && url[un - 1] == '/') url[un - 1] = '\0';
	v->url = url;
}

void p2_show(app *a, const p2_view *v)
{
	menu_row rows[P2_ROWS];
	p2_bufs b;
	int n = p2_rows(v, rows, &b);

	panel_show(a, PANEL_P2, T(S_PLAYER2_ROW), rows, n, v->cur, 0, a->tint, NULL, false, 0, NULL);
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
                          bool starting, bool closing, int cur)
{
	p2_view v;

	p2_view_now(&v, q, can, starting, closing, cur);
	paused_backdrop(a, bg, 1.0f);
	p2_show(a, &v);
	plat_present();
}

/* The phone's Player 2 stopped from the page, its stop's moment shown first */
static void p2_page_stop(app *a, SDL_Texture *bg, const system_cfg *q, p2_link can, int cur)
{
	p2_page_frame(a, bg, q, can, false, true, cur);
	p2_stop();
}

/* The page, from the in-game menu's row, over the paused game `bg`: true
 * when X closed it (panel.h) */
bool player2_page(app *a, SDL_Texture *bg)
{
	const system_cfg *q = &a->sys.systems[shelf_owner(a, a->sys_cursor,
	                                      a->view[a->sys_cursor].cursor)];
	const int nchoice = p2_offered(q->core, plat_player2()) ? P2PANEL_CHOICES : 2;
	/* The cursor starts on the one in force */
	int cur = (int)p2_choice_now() < nchoice ? (int)p2_choice_now() : 0;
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
		if (nchoice == P2PANEL_CHOICES && (!looked || now - looked >= 200u)) {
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
		/* Left and Right along the choices at the top: round at the ends on
		 * a press, the edge heard on a held one */
		if (!done) {
			int d = in_repeat(&a->in, IN_RIGHT) ? 1 : in_repeat(&a->in, IN_LEFT) ? -1 : 0;

			if (d) {
				int to = cur + d;

				if (to < 0 || to >= nchoice) {
					if (a->in.pressed[d > 0 ? IN_RIGHT : IN_LEFT]) {
						cur = (to + nchoice) % nchoice;
						uisound_play(DS_SOUND_MOVE);
					} else {
						uisound_play(DS_SOUND_EDGE);
					}
				} else {
					cur = to;
					uisound_play(DS_SOUND_MOVE);
				}
			}
		}
		/* A takes the choice under the cursor */
		if (!done && a->in.pressed[IN_ACCEPT]) {
			if (cur == P2_CHOICE_PHONE) {
				/* The phone: on, A stops it; off, it starts at once (no
				 * Turn On after it), which turns Same Buttons off: the
				 * phone wins (p2_start) */
				if (on) {
					uisound_play(DS_SOUND_BACK);
					p2_page_stop(a, bg, q, can, cur);
				} else if (can == P2_NO_LINK) {
					uisound_play(DS_SOUND_DENY);
				} else {
					uisound_play(DS_SOUND_ACCEPT);
					p2_page_frame(a, bg, q, can, can == P2_HOTSPOT, false, cur);
					if (g_p2_joined) p2_way_keep(can);
					if (!p2_start(q->core, can)) uisound_play(DS_SOUND_DENY);
				}
			} else if (cur == P2_CHOICE_SAME) {
				/* Same Buttons, refused while the phone has player 2 */
				if (on) uisound_play(DS_SOUND_DENY);
				else if (!p2_same_on())
					uisound_play(p2_same_set(true) ? DS_SOUND_ACCEPT : DS_SOUND_DENY);
			} else if (on) {
				/* Off: the phone's Player 2 stopped */
				uisound_play(DS_SOUND_BACK);
				p2_page_stop(a, bg, q, can, cur);
			} else if (p2_same_on()) {
				uisound_play(p2_same_set(false) ? DS_SOUND_ACCEPT : DS_SOUND_DENY);
			}
			plat_input_flush();
			memset(&a->in, 0, sizeof a->in);
		}
		/* Y, under the phone: the other Wi-Fi way. Off, the page shows it
		 * and A starts it; on, one stops and the other starts: the
		 * hotspot's start waits for the supplicant to stop, and its stop for
		 * the Wi-Fi to come back, whose network p2_tick then waits for */
		if (!done && a->in.pressed[IN_Y] && cur == P2_CHOICE_PHONE) {
			p2_link other = p2_other(can);

			if (other == P2_NO_LINK) {
				uisound_play(DS_SOUND_DENY);
			} else if (p2_link_on() == P2_NO_LINK) {
				uisound_play(DS_SOUND_MOVE);
				g_p2_way = other;
				can = p2_look();
			} else {
				uisound_play(DS_SOUND_ACCEPT);
				p2_page_stop(a, bg, q, can, cur);
				g_p2_way = other;
				p2_page_frame(a, bg, q, other, other == P2_HOTSPOT, false, cur);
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

			p2_view_now(&v, q, can, false, false, cur);
			p2_show(a, &v);
		}
#ifdef ZYPEROS_DESK
		/* tools/desk's `state`: the page's name and the choice under the
		 * cursor, as a menu says its own */
		{
			p2_view v;
			menu_row rows[P2_ROWS];
			p2_bufs b;

			p2_view_now(&v, q, can, false, false, cur);
			p2_rows(&v, rows, &b);
			desk_note_focus(T(S_PLAYER2_ROW), cur, rows[P2R_CHOICE + cur].label);
		}
#endif
		plat_present();
		ui_frame_rest(8);
	}
	/* Closed after a failure: what it left goes too, so the row says off and
	 * the Wi-Fi the player had is back */
	if (p2_state_now() == P2_FAILED) p2_page_stop(a, bg, q, can, cur);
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

/* "Player 2" over "Joined the game" over the game, in the queue with the
 * other pop-ups: the player's own name over what happened, the one name the
 * row and the friend's page use too, never Multiplayer *(the confusing
 * points of the Player 2 Row lab, 2026-12-10)* */
static void p2op_notice(p2_news what, int player)
{
	char head[48];

	if (what == P2_STOPPED) {
		snprintf(head, sizeof head, "%s", T(S_PLAYER2_ROW));
		fprintf(stderr, "player 2: said it stopped\n");
	} else {
		snprintf(head, sizeof head, T(S_PLAYER2_PLAYER), player);
		fprintf(stderr, "player 2: player %d %s\n", player, what == P2_JOINED ? "joined" : "left");
	}
	notice_queue(NQ_SET, 0, 3000, head,
	             T(what == P2_STOPPED ? S_PLAYER2_STOPPED : what == P2_JOINED ? S_PLAYER2_JOINED
	                                                                        : S_PLAYER2_LEFT),
	             NULL, 0, 0);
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

/* zyperos.local on the network, probed for first as Wi-Fi File Transfer's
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
