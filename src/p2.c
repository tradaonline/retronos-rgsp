/* SPDX-License-Identifier: GPL-3.0-only */
/* Player 2 in a game, the launcher's side. See p2.h. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hotspot.h"
#include "p2.h"
#include "p2share.h"
#include "webtheme.h"
#include "p2d/door.h"

/* The systems Player 2 is offered on (p2.h says how one is added). The NES
 * alone for now: the page's pad is the NES's, and the codec sends a picture
 * of 256 colours at most (src/p2d/codec.h), which is the NES's palette. */
static const p2_system SYSTEMS[] = {
	{ "fceumm", 0x01FDu, 2 },
};

/* The systems Same Buttons is offered on (p2.h), by their tags in
 * config/systems.cfg: every console here whose controller 2 a game in turns
 * reads, as listed in the Take Turns lab (2026-12-10). Not the Nintendo 64 or
 * the Dreamcast yet (each after a test of its own), and none with one
 * controller: the Game Boy, the Game Boy Color and the Game Boy Advance play
 * two players over the Link Cable, and the Game Gear, the Lynx, the Neo Geo
 * Pocket, the WonderSwan, the Virtual Boy and the handhelds after them had
 * one controller each. */
static const char *const SAME_SYSTEMS[] = {
	"A2600", "COLECO", "A5200", "VECTREX", "SG1000", "NES", "MSX2", "A7800", "SMS", "MD",
	"PCE", "NEOGEO", "SFC", "SEGACD", "3DO", "32X", "SATURN", "PS1", "NEOCD", "TIC80",
	"ARCADE", "MAME",
};

bool p2_same_offered(const char *tag)
{
	size_t i;

	for (i = 0; tag && i < sizeof SAME_SYSTEMS / sizeof SAME_SYSTEMS[0]; i++)
		if (!strcmp(tag, SAME_SYSTEMS[i])) return true;
	return false;
}

const p2_system *p2_system_of(const char *core)
{
	size_t i;

	for (i = 0; core && i < sizeof SYSTEMS / sizeof SYSTEMS[0]; i++)
		if (!strcmp(core, SYSTEMS[i].core)) return &SYSTEMS[i];
	return NULL;
}

bool p2_offered(const char *core, bool device)
{
	return device && p2_system_of(core) != NULL;
}

p2_link p2_link_now(bool adapter_in, bool computer_on_cable, bool net_joined)
{
	if (computer_on_cable) return P2_CABLE;
	if (net_joined) return P2_NETWORK;
	return adapter_in ? P2_HOTSPOT : P2_NO_LINK;
}

p2_link p2_link_choose(p2_link now, p2_link way, bool adapter_in)
{
	return now == P2_NETWORK && way == P2_HOTSPOT && adapter_in ? P2_HOTSPOT : now;
}

/* The line for `net` in `list`: where it starts, NULL for none. A line is
 * its way's letter, the name and a line break (the last one may have none). */
static const char *way_line(const char *list, const char *net, size_t nl)
{
	const char *p = list;

	while (p && *p) {
		size_t len = strcspn(p, "\n");

		if (len == nl + 1 && !memcmp(p + 1, net, nl)) return p;
		p += len;
		if (*p) p++;
	}
	return NULL;
}

p2_link p2_way_of(const char *list, const char *net)
{
	const char *l;

	if (!net || !*net || strchr(net, '\n')) return P2_NETWORK;
	l = way_line(list, net, strlen(net));
	return l && *l == 'h' ? P2_HOTSPOT : P2_NETWORK;
}

bool p2_way_put(const char *list, const char *net, p2_link way, char *out, size_t n)
{
	const char *p = list;
	size_t nl, at;
	int kept = 1;

	if (!net || !*net || strchr(net, '\n') || !out) return false;
	nl = strlen(net);
	if (nl + 3 > n) return false;
	out[0] = way == P2_HOTSPOT ? 'h' : 'n';
	memcpy(out + 1, net, nl);
	out[nl + 1] = '\n';
	at = nl + 2;
	/* The others as they were, but this network's old line, newest first,
	 * up to P2_WAYS_MAX in all and as many as fit */
	while (p && *p && kept < P2_WAYS_MAX) {
		size_t len = strcspn(p, "\n");

		if (len > 1 && (p[0] == 'h' || p[0] == 'n') && !(len == nl + 1 && !memcmp(p + 1, net, nl))) {
			if (at + len + 2 > n) break;
			memcpy(out + at, p, len);
			out[at + len] = '\n';
			at += len + 1;
			kept++;
		}
		p += len;
		if (*p) p++;
	}
	out[at] = '\0';
	return true;
}

bool p2_answer(const char *line, bool *on, unsigned *buttons, int *players)
{
	const char *p;
	bool said = false;

	if (!line || strncmp(line, "PLAYER2\t", 8)) return false;
	for (p = line + 8; *p; ) {
		size_t len = strcspn(p, "\t");

		if (len > 3 && !strncmp(p, "on=", 3)) {
			if (on) *on = p[3] == '1';
			said = true;
		} else if (len > 8 && !strncmp(p, "buttons=", 8)) {
			if (buttons) *buttons = (unsigned)strtoul(p + 8, NULL, 0);
		} else if (len > 8 && !strncmp(p, "players=", 8)) {
			if (players) *players = atoi(p + 8);
		}
		p += len;
		if (*p) p++;
	}
	return said;
}

/* ---- on and off --------------------------------------------------------- */

/* How often the share's guests are read: a join is said within a tenth of
 * a second (a leave after LEAVE_GRACE_MS), and a game's tick is ten a
 * second anyway */
#define GUESTS_MS 100
/* retronosflip.local asked again while it would not start: the cable's link comes
 * up a moment after it is bound */
#define MDNS_RETRY_MS 1000
/* p2d's time to go on SIGTERM, then SIGKILL, and as long again for that */
#define P2D_GRACE_MS 1000
/* Diatom answers SETPLAYER2 from its pause in a frame */
#define ANSWER_MS 500
/* Old answers read away before a start, at most: a stop's and a failure's
 * are one each, so this is only a bound on a loop that reads the socket */
#define STALE_MAX 16
/* The network's address, looked at (getifaddrs, no fork) four times a
 * second while the Wi-Fi joins again and once a second once p2d is on it */
#define JOIN_LOOK_MS 250
#define NET_LOOK_MS  1000
/* The Wi-Fi's join after the handheld's own, at most: the supplicant
 * finds the network again and DHCP answers, which takes a few seconds; as
 * long as a Link Cable game gives its own network (src/link.c) */
#define JOIN_MS 30000
/* A guest's link can drop for a moment and come back by itself: the page
 * tries again every 2 s, and p2d frees a silent page's place after 5 s. On
 * the first test with an iPhone (2026-11-13) the handheld said "Player 2
 * left" and "Player 2 joined" one after the other, over a game nobody had
 * left; such a drop, most likely as the iPhone set up its sign-in sheet, is
 * what reads so (the log's "back after" line says how long one lasted). So
 * a guest is said to have left only when it has been gone this long, and
 * one back sooner was never said to go. */
#define LEAVE_GRACE_MS 5000

static const p2_ops *g_ops;
/* Same Buttons, on for this play of the game (p2_same_set) */
static bool g_same;

static struct {
	p2_state st;
	p2_link  link;
	const p2_system *sys;
	int      players;     /* as Diatom answered */
	bool     said_on;     /* Diatom took SETPLAYER2 on=1, and was not told off */
	bool     hot;         /* hotspot_start was asked: hotspot_stop is owed */
	bool     cable;       /* the cable's link was bound for this */
	bool     cable_wait;  /* p2d owed once the cable's address is there */
	bool     mdns;        /* retronosflip.local is up */
	bool     starting;    /* the hotspot is coming up; p2d after it */
	bool     net;         /* on the network the handheld has joined */
	bool     joining;     /* ...which has no address yet; p2d after it */
	bool     over;        /* the game is over (p2_game_over) */
	long     pid;         /* p2d, -1 for none */
	unsigned term_at;     /* when p2d was sent SIGTERM, 0 for not */
	unsigned guests;      /* the guests as said: a bit goes LEAVE_GRACE_MS after p2d's */
	unsigned gone_at[P2S_GUESTS];   /* when p2d's bit went, 0 while it is there */
	unsigned guests_at, mdns_at;
	unsigned join_at, net_at;       /* the join's start, the address's last look */
	char     addr[48];              /* the network's address p2d is on */
} g = { .link = P2_NO_LINK, .pid = -1 };

/* The game's PIN on the network, kept from one start to the next in a game
 * (p2.h), "" before its first start there and after the game */
static char g_pin[P2_PIN_LEN + 1];

void p2_use(const p2_ops *ops)
{
	g_ops = ops;
}

/* The guests' bits that are a player of this system's: port k+1 is bit k,
 * for the players - 1 guests */
static unsigned guest_mask(void)
{
	return g.players > 1 ? (1u << (g.players - 1)) - 1u : 0u;
}

/* No guests, and none on their way out: said by nobody */
static void guests_clear(void)
{
	g.guests = 0;
	memset(g.gone_at, 0, sizeof g.gone_at);
}

/* A notice for every guest who came, at once, and for every one who went
 * once they have been gone LEAVE_GRACE_MS; one back before that was never
 * gone */
static void guests_now(unsigned bits, unsigned now_ms)
{
	unsigned k;

	bits &= guest_mask();
	for (k = 0; k < P2S_GUESTS; k++) {
		unsigned b = 1u << k;

		if (bits & b) {
			/* Back: in the log, so a test can see how long a link that
			 * came back was gone, and whether the grace is long enough */
			if (g.gone_at[k])
				fprintf(stderr, "player 2: player %u back after %u ms\n", k + 2, now_ms - g.gone_at[k]);
			g.gone_at[k] = 0;
			if (!(g.guests & b)) {
				g.guests |= b;
				if (g_ops->notice) g_ops->notice(P2_JOINED, (int)k + 2);
			}
		} else if (g.guests & b) {
			if (!g.gone_at[k]) {
				g.gone_at[k] = now_ms ? now_ms : 1;
			} else if (now_ms - g.gone_at[k] >= LEAVE_GRACE_MS) {
				g.gone_at[k] = 0;
				g.guests &= ~b;
				if (g_ops->notice) g_ops->notice(P2_LEFT, (int)k + 2);
			}
		}
	}
}

/* p2d for the link: the page from the card's res/web, the share Diatom
 * made, the handheld's language and theme. On the hotspot it is the DNS too
 * (--dns), every name the handheld, so a phone's internet check is sent to
 * the page and its sign-in sheet opens it. On the network it asks for the
 * game's PIN (--pin), as anyone on it could open the page, and counts the
 * wrong ones for it in P2_WRONG_FILE (--wrong), which lasts as long as the
 * PIN does (src/p2d/door.h). */
static bool spawn_p2d(const char *addr, bool dns)
{
	char *argv[20];
	const char *lang = g_ops->lang ? g_ops->lang() : "en";
	int n = 0;

	argv[n++] = (char *)g_ops->p2d;
	argv[n++] = (char *)"--root";  argv[n++] = (char *)g_ops->root;
	argv[n++] = (char *)"--share"; argv[n++] = (char *)P2S_PATH;
	argv[n++] = (char *)"--addr";  argv[n++] = (char *)addr;
	argv[n++] = (char *)"--port";  argv[n++] = (char *)P2_PORT;
	if (dns) argv[n++] = (char *)"--dns";
	argv[n++] = (char *)"--lang";  argv[n++] = (char *)(lang && *lang ? lang : "en");
	argv[n++] = (char *)"--theme"; argv[n++] = (char *)WEBTHEME_FILE;
	if (g.net) {
		argv[n++] = (char *)"--pin";   argv[n++] = g_pin;
		argv[n++] = (char *)"--wrong"; argv[n++] = (char *)P2_WRONG_FILE;
	}
	argv[n] = NULL;
	g.pid = g_ops->spawn(argv);
	g.term_at = 0;
	if (g.pid < 0) {
		fprintf(stderr, "player 2: p2d did not start\n");
		return false;
	}
	fprintf(stderr, "player 2: p2d on %s\n", addr);
	return true;
}

/* What stops at once, from the tick or a start that failed: the guests are
 * gone, p2d is told to go (not waited for), and Diatom stops sharing the
 * game. The hotspot and the cable stay for p2_stop, whose wait for the Wi-Fi
 * to come back is no tick's to take. From the tick, during the game, one
 * notice says Player 2 stopped (its guests with it); a start that failed is
 * said by the page it was started from. */
static void fail_now(const char *why, bool tell)
{
	fprintf(stderr, "player 2: %s\n", why);
	guests_clear();
	if (tell && g_ops->notice) g_ops->notice(P2_STOPPED, 0);
	if (g.pid > 0 && !g.term_at) {
		g_ops->signal(g.pid, SIGTERM);
		g.term_at = g_ops->now();
		if (!g.term_at) g.term_at = 1;
	}
	if (g.said_on) {
		g_ops->resident("SETPLAYER2\ton=0");
		g.said_on = false;
	}
	g.starting = g.joining = false;
	g.st = P2_FAILED;
}

/* The network's address is there: retronosflip.local on it, probed for first
 * (another ZyperOS may be on the network), and p2d on it, which binds it
 * once, at its start */
static bool net_on(const char *addr, bool tell)
{
	snprintf(g.addr, sizeof g.addr, "%s", addr);
	g.joining = false;
	g.net_at = g_ops->now();
	g.mdns = g_ops->net_mdns_start(g.addr);
	if (!g.mdns) fprintf(stderr, "player 2: no retronosflip.local on the network\n");
	if (!spawn_p2d(g.addr, false)) {
		fail_now("p2d did not start on the network", tell);
		return false;
	}
	return true;
}

bool p2_start(const char *core, p2_link l)
{
	const p2_system *s = p2_system_of(core);
	char line[96], ans[128];
	bool on = false, answered;
	unsigned buttons;
	int players, i;

	if (!g_ops || !s || l == P2_NO_LINK) return false;
	if (g.st == P2_WAITING || g.st == P2_CONNECTED) return true;
	p2_stop();                         /* what a failure left */
	/* Diatom answers every SETPLAYER2, the on=0 of a stop or a failure too,
	 * and nothing reads its lines while the game is paused under the page
	 * or the in-game menu. Such an answer is still waiting, ahead of the one
	 * to this start's on=1, and read as this one's it said the game did not
	 * take it, while Diatom went on to share every frame with nobody. So
	 * whatever is waiting already goes first, as hotspot.c's ctrl_ask drops
	 * hostapd's late answers. */
	for (i = 0; i < STALE_MAX && g_ops->answer("PLAYER2\t", ans, sizeof ans, 0); i++)
		fprintf(stderr, "player 2: an old answer read away: %s\n", ans + 8);
	/* The phone wins: Same Buttons goes before the phone's guest takes
	 * port 1, so the guest is player 2 alone and Same Buttons does not come
	 * back when the phone stops (Diatom turns it off at SETPLAYER2 on=1
	 * too, the one owner of port 1 kept at both ends) */
	if (g_same && !p2_same_set(false)) {
		g_same = false;
		fprintf(stderr, "player 2: same buttons not said off; the phone's on=1 turns it off\n");
	}
	/* On the network the game's PIN first, made once in a game, so a page
	 * that comes back after a stop and a start still has the right one.
	 * p2d's count of wrong PINs for it lasts as long (P2_WRONG_FILE), so a
	 * stop and a start gives a guesser no new count; one that reached
	 * P2_WRONG_MAX takes no PIN, and gets a new PIN here, which the page
	 * shows in its code. A new PIN starts its count at none. With no PIN
	 * to be had, or an old count that stays, nothing starts, not even
	 * Diatom's share. */
	if (l == P2_NETWORK && g_pin[0] && g_ops->pin_wrong() >= P2_WRONG_MAX) {
		memset(g_pin, 0, sizeof g_pin);
		fprintf(stderr, "player 2: %d wrong PINs for the game's PIN: a new one\n", P2_WRONG_MAX);
	}
	if (l == P2_NETWORK && !g_pin[0]) {
		if (!g_ops->pin(g_pin, sizeof g_pin)) {
			memset(g_pin, 0, sizeof g_pin);
			fprintf(stderr, "player 2: no PIN could be made\n");
			g.st = P2_FAILED;
			return false;
		}
		if (!g_ops->pin_wrong_clear()) {
			memset(g_pin, 0, sizeof g_pin);
			fprintf(stderr, "player 2: the last PIN's count of wrong ones stays\n");
			g.st = P2_FAILED;
			return false;
		}
	}

	g.sys = s;
	g.link = l;
	buttons = s->buttons;
	players = s->players;
	snprintf(line, sizeof line, "SETPLAYER2\ton=1\tbuttons=0x%04X\tplayers=%d", s->buttons,
	         s->players);
	/* Refused outside a game, and said so: Diatom answers PLAYER2 at once */
	if (!g_ops->resident(line)) {
		fprintf(stderr, "player 2: no game to ask\n");
		g.st = P2_FAILED;
		g.link = P2_NO_LINK;
		return false;
	}
	answered = g_ops->answer("PLAYER2\t", ans, sizeof ans, ANSWER_MS) &&
	           p2_answer(ans, &on, &buttons, &players);
	if (!answered || !on) {
		/* No answer in time is no answer: a Diatom that takes it late
		 * would share the game's frames with nobody until the game ended,
		 * so it is told off as well */
		if (answered) {
			fprintf(stderr, "player 2: the game did not take it\n");
		} else {
			fprintf(stderr, "player 2: the game did not answer\n");
			g_ops->resident("SETPLAYER2\ton=0");
		}
		g.st = P2_FAILED;
		g.link = P2_NO_LINK;
		return false;
	}
	g.said_on = true;
	/* What Diatom made of it: its players size the guests' bits */
	g.players = players >= 2 && players <= P2S_PLAYERS_MAX ? players : s->players;
	/* Before p2d, which serves it; a page with none keeps its own look */
	if (!g_ops->theme()) fprintf(stderr, "player 2: no theme file; the page keeps its own\n");
	guests_clear();
	g.guests_at = g.mdns_at = g_ops->now();
	if (l == P2_HOTSPOT) {
		g.hot = true;
		if (!g_ops->hotspot_start()) {
			fail_now("the hotspot did not start", false);
			return false;
		}
		g.starting = true;
		g.st = P2_WAITING;
		return true;
	}
	if (l == P2_NETWORK) {
		char ip[sizeof g.addr];

		/* The radio as it is: no hotspot and no cable's link, the
		 * internet up */
		g.net = true;
		g.st = P2_WAITING;
		g.join_at = g.net_at = g_ops->now();
		/* Back from the handheld's own Wi-Fi, the supplicant joins the
		 * network again: p2d once it has its address (p2_tick) */
		if (!g_ops->net_addr(ip, sizeof ip)) {
			g.joining = true;
			return true;
		}
		return net_on(ip, false);
	}
	g_ops->cable_up();
	g.cable = true;
	g.mdns = g_ops->mdns_start();
	if (!g_ops->cable_addr || !*g_ops->cable_addr) {
		fail_now("p2d did not start on the cable", false);
		return false;
	}
	g.st = P2_WAITING;
	/* p2d binds the cable's address once, at its start, and the link only
	 * asked for its bind just now: its network (usb0 up, the address) comes
	 * once the bind has ended, off the main thread (gadget.h). Started then,
	 * p2d could not bind it ("Cannot assign requested address") and Player 2
	 * stopped at once, a computer on the cable or not (my R36S on
	 * 1.1.1-rc.10). So p2d comes once the address is there, at once when it
	 * is already, as the hotspot's comes once the hotspot is up (p2_tick) */
	if (!g_ops->cable_ready()) {
		g.cable_wait = true;
		return true;
	}
	if (!spawn_p2d(g_ops->cable_addr, false)) {
		fail_now("p2d did not start on the cable", false);
		return false;
	}
	return true;
}

/* The game ended under it: nothing more is said, the guests go quietly,
 * and the launcher's p2_stop at the game's end does the rest */
static void game_ended(const char *why)
{
	if (why) fprintf(stderr, "player 2: %s\n", why);
	g.over = true;
	guests_clear();
	g.starting = g.joining = false;
}

/* On the network: its address while it joins, then p2d on it; once on, the
 * address once a second, and retronosflip.local. An address gone, or another
 * one, ends it: p2d is bound to the old one, and a friend's page cannot
 * follow it to a new one. False when it failed. A name that would not start
 * is not asked again: wlan0 had its address, so nothing later would mend
 * it, and the page shows the address, which is what a friend types. */
static bool net_tick(unsigned now_ms)
{
	char ip[sizeof g.addr];

	if (g.joining) {
		if (now_ms - g.net_at < JOIN_LOOK_MS) return false;
		g.net_at = now_ms;
		if (g_ops->net_addr(ip, sizeof ip)) return net_on(ip, true);
		if (now_ms - g.join_at >= JOIN_MS) fail_now("the network did not come back", true);
		return false;
	}
	if (now_ms - g.net_at >= NET_LOOK_MS) {
		g.net_at = now_ms;
		if (!g_ops->net_addr(ip, sizeof ip)) { fail_now("the network went away", true); return false; }
		if (strcmp(ip, g.addr)) { fail_now("the network gave another address", true); return false; }
	}
	if (g.mdns) g_ops->mdns_poll(now_ms);
	return true;
}

void p2_tick(unsigned now_ms)
{
	int status = 0, bits;

	if (!g_ops || g.over || (g.st != P2_WAITING && g.st != P2_CONNECTED)) return;
	if (g.link == P2_HOTSPOT) {
		int hs = g_ops->hotspot_poll();

		if (g.starting) {
			if (hs == HOTSPOT_STARTING) return;
			if (hs != HOTSPOT_UP) { fail_now("the hotspot did not come up", true); return; }
			/* Up: its address is there, which p2d's DNS binds once */
			g.starting = false;
			if (!spawn_p2d(P2_HOTSPOT_ADDR, true)) {
				fail_now("p2d did not start on the hotspot", true);
				return;
			}
		} else if (hs != HOTSPOT_UP) {
			fail_now("the hotspot went away", true);
			return;
		}
	} else if (g.link == P2_NETWORK) {
		if (!net_tick(now_ms)) return;
	} else if (g.link == P2_CABLE) {
		if (g.mdns) g_ops->mdns_poll(now_ms);
		else if (now_ms - g.mdns_at >= MDNS_RETRY_MS) {
			g.mdns_at = now_ms;
			g.mdns = g_ops->mdns_start();
		}
		/* The cable's address there: p2d on it (p2_start) */
		if (g.cable_wait) {
			if (!g_ops->cable_ready()) return;
			g.cable_wait = false;
			if (!spawn_p2d(g_ops->cable_addr, false)) {
				fail_now("p2d did not start on the cable", true);
				return;
			}
		}
	}
	/* p2d gone. With 0 it saw the share go, which is the game ending (Diatom
	 * takes the share away only then): nothing to say. Otherwise it crashed,
	 * or its port was taken, or (1) no share came in five seconds, which a
	 * restart would not mend either: it fails, and says so */
	if (g.pid > 0 && g_ops->ended(g.pid, &status)) {
		g.pid = -1;
		if (status == 0) { game_ended("p2d ended with the game"); return; }
		fail_now("p2d ended with an error", true);
		return;
	}
	if (now_ms - g.guests_at >= GUESTS_MS) {
		g.guests_at = now_ms;
		bits = g_ops->guests();
		if (bits < 0) { game_ended("the game's share went"); return; }
		guests_now((unsigned)bits, now_ms);
		g.st = g.guests ? P2_CONNECTED : P2_WAITING;
	}
}

void p2_game_over(void)
{
	memset(g_pin, 0, sizeof g_pin);
	/* Same Buttons is this play's alone, and Diatom's ends with the game */
	g_same = false;
	if (g.st != P2_OFF) game_ended(NULL);
}

void p2_stop(void)
{
	int status;

	if (!g_ops) return;
	/* Diatom removes it as the game ends, unless it was killed first. Before
	 * p2d's SIGTERM: p2d tells its guests the game ended when the share is
	 * gone, and only that Player 2 was turned off while it is there. */
	if (g.over) g_ops->unshare();
	if (g.pid > 0) {
		unsigned t0, waited;
		bool killed = false;

		if (!g.term_at) {
			g_ops->signal(g.pid, SIGTERM);
			g.term_at = g_ops->now();
		}
		t0 = g.term_at;
		while (!g_ops->ended(g.pid, &status)) {
			waited = g_ops->now() - t0;
			if (!killed && waited >= P2D_GRACE_MS) {
				fprintf(stderr, "player 2: p2d did not go on SIGTERM\n");
				g_ops->signal(g.pid, SIGKILL);
				killed = true;
				t0 = g_ops->now();
			} else if (killed && waited >= P2D_GRACE_MS) {
				fprintf(stderr, "player 2: p2d did not go on SIGKILL either\n");
				break;
			}
			g_ops->sleep(10);
		}
		g.pid = -1;
	}
	if (g.said_on) g_ops->resident("SETPLAYER2\ton=0");
	if (g.hot) g_ops->hotspot_stop();
	if (g.mdns) g_ops->mdns_stop();
	if (g.cable) g_ops->cable_down();
	if (g.st != P2_OFF) fprintf(stderr, "player 2: off\n");
	g.st = P2_OFF;
	g.link = P2_NO_LINK;
	g.sys = NULL;
	g.players = 0;
	g.said_on = g.hot = g.cable = g.cable_wait = g.mdns = g.starting = g.over = false;
	g.term_at = 0;
	g.net = g.joining = false;
	g.addr[0] = '\0';
	guests_clear();
}

void p2_theme_changed(void)
{
	if (g_ops && !g.over && (g.st == P2_WAITING || g.st == P2_CONNECTED)) g_ops->theme();
}

p2_state p2_state_now(void) { return g.st; }
p2_link  p2_link_on(void)
{
	if (g.st == P2_OFF) return P2_NO_LINK;
	return g.hot ? P2_HOTSPOT : g.cable ? P2_CABLE : g.net ? P2_NETWORK : P2_NO_LINK;
}
bool     p2_starting(void)  { return g.starting; }
bool     p2_joining(void)   { return g.joining; }
const char *p2_pin(void)    { return g_pin; }
unsigned p2_guests(void)    { return g.guests; }
int      p2_players(void)   { return g.players; }

const char *p2_join_url(void)
{
	static char url[sizeof g.addr + 16];

	switch (p2_link_on()) {
	case P2_HOTSPOT: return "http://" P2_HOTSPOT_ADDR "/play/";
	case P2_CABLE:   return "http://retronosflip.local/play/";
	case P2_NETWORK:
		if (g.joining || !g.addr[0]) return "";
		snprintf(url, sizeof url, "http://%s/play/", g.addr);
		return url;
	default:         return "";
	}
}

const char *p2_join_code(void)
{
	static char code[sizeof g.addr + 16 + P2_PIN_LEN + 1];
	const char *u;

	if (p2_link_on() != P2_NETWORK || !g_pin[0]) return "";
	u = p2_join_url();
	if (!*u) return "";
	snprintf(code, sizeof code, "%s#%s", u, g_pin);
	return code;
}

/* ---- Same Buttons -------------------------------------------------------- */

bool p2_same_answer(const char *line, bool *on)
{
	const char *p;

	if (!line || strncmp(line, "SAME\t", 5)) return false;
	for (p = line + 5; *p; ) {
		size_t len = strcspn(p, "\t");

		if (len > 3 && !strncmp(p, "on=", 3)) {
			if (on) *on = p[3] == '1';
			return true;
		}
		p += len;
		if (*p) p++;
	}
	return false;
}

bool p2_same_set(bool on)
{
	char ans[64];
	bool now = false;
	int i;

	if (!g_ops) return false;
	/* The phone wins: while a friend's phone can join, Same Buttons is not
	 * offered, and the page and the row say deny */
	if (on && (g.st == P2_WAITING || g.st == P2_CONNECTED)) return false;
	/* As p2_start's PLAYER2: an answer nothing read is not this one's */
	for (i = 0; i < STALE_MAX && g_ops->answer("SAME\t", ans, sizeof ans, 0); i++)
		fprintf(stderr, "player 2: an old same buttons answer read away: %s\n", ans);
	if (!g_ops->resident(on ? "SETSAME\ton=1" : "SETSAME\ton=0")) {
		fprintf(stderr, "player 2: no game to ask for same buttons\n");
		return false;
	}
	if (!g_ops->answer("SAME\t", ans, sizeof ans, ANSWER_MS) || !p2_same_answer(ans, &now)) {
		/* No answer in time is no answer: one that comes late would turn
		 * the buttons into player 2's with nothing saying so */
		fprintf(stderr, "player 2: the game did not answer same buttons\n");
		if (on) g_ops->resident("SETSAME\ton=0");
		g_same = false;
		return !on;
	}
	g_same = now;
	fprintf(stderr, "player 2: same buttons %s\n", now ? "on" : "off");
	return now == on;
}

bool p2_same_on(void)
{
	return g_same;
}

p2_choice p2_choice_now(void)
{
	if (g.st == P2_WAITING || g.st == P2_CONNECTED) return P2_CHOICE_PHONE;
	return g_same ? P2_CHOICE_SAME : P2_CHOICE_OFF;
}

p2_say p2_said(p2_choice was, p2_choice now)
{
	if (was == now) return P2_SAY_NOTHING;
	if (now == P2_CHOICE_PHONE) return was == P2_CHOICE_SAME ? P2_SAY_SAME_OFF : P2_SAY_NOTHING;
	return P2_SAY_ROW;
}

bool p2_waiting_said(p2_choice now, p2_state st)
{
	return now == P2_CHOICE_PHONE && st == P2_WAITING;
}
