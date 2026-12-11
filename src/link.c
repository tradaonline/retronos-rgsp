/* SPDX-License-Identifier: GPL-3.0-only */
/* The Link Cable, the launcher's side. See link.h. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hotspot.h"
#include "link.h"

/* A hello again while the host has not answered, and how long it has */
#define HELLO_MS   500
#define ANSWER_MS  10000
/* Joining the host's network and taking an address: the supplicant's own
 * wait is twenty seconds (wifi_connect), and the address comes after */
#define JOIN_MS    30000
/* The list is scanned again this often while it is looked at: a host
 * started after the Join page opened shows without a key */
#define RESCAN_MS  3000
/* The cable's host: its address comes on the gadget's usb0 a moment after
 * the bind (the bind and the address are the platform's, in the
 * background), and on a handheld whose gadget was never bound since its
 * start there is no usb0 at all before it. So the beat's socket is tried
 * again this often, for this long, before the cable is said to have failed. */
#define CABLE_TRY_MS   250
#define CABLE_ADDR_MS  10000
/* The cable's joiner waits for the host for as long as its port gives power
 * (the other player may still be on the way to Host, and a development
 * image's Developer Mode gives the address before Host is chosen), and says
 * in the log this often that it still waits */
#define CABLE_SAY_MS   10000

link_medium link_medium_of(bool adapter_in, bool cable_peer)
{
	if (adapter_in) return LINK_WIFI;
	return cable_peer ? LINK_CABLE : LINK_NONE;
}

link_side link_cable_side(bool wants_power, bool host_now, bool fed_by_data)
{
	/* The port a host or wanting to be one gives the power, whatever else
	 * it reads (once host, its own 5 V is what the power reading says) */
	if (wants_power || host_now) return LINK_SIDE_GIVES;
	return fed_by_data ? LINK_SIDE_TAKES : LINK_SIDE_NONE;
}

bool link_cable_choice_ok(link_side side, bool host)
{
	return host ? side == LINK_SIDE_TAKES : side == LINK_SIDE_GIVES;
}

bool link_offered(const char *cores, bool device)
{
	const char *p = cores;
	size_t n = strlen(LINK_CORE);

	if (!device || !cores) return false;
	/* LINK_CORE as one of the comma list's names, spaces around it allowed */
	while (*p) {
		while (*p == ' ' || *p == ',') p++;
		if (!strncmp(p, LINK_CORE, n) && (p[n] == '\0' || p[n] == ',' || p[n] == ' ')) return true;
		while (*p && *p != ',') p++;
	}
	return false;
}

bool link_on_core(const char *core)
{
	return core && !strcmp(core, LINK_CORE);
}

/* ---- the pure parts ------------------------------------------------------- */

/* An adapter's address: "aa:bb:cc:dd:ee:ff", the last two bytes hex */
static bool mac_ok(const char *mac)
{
	static const int at[4] = { 12, 13, 15, 16 };
	int k;

	if (!mac || strlen(mac) < 17 || mac[14] != ':') return false;
	for (k = 0; k < 4; k++)
		if (!isxdigit((unsigned char)mac[at[k]])) return false;
	return true;
}

bool link_mac_or_serial(const char *mac, const char *serial, char *out, unsigned n)
{
	const char *p, *end;
	unsigned len;

	if (n) out[0] = '\0';
	if (mac_ok(mac)) {
		snprintf(out, n, "%.17s", mac);
		return n > 17;
	}
	if (!serial) return false;
	/* The serial's last run of hex digits, a "0x" before it and a line
	 * end or spaces after it left out: its last four */
	if (serial[0] == '0' && (serial[1] == 'x' || serial[1] == 'X')) serial += 2;
	for (end = serial + strlen(serial); end > serial && !isxdigit((unsigned char)end[-1]); end--) { }
	for (p = end; p > serial && isxdigit((unsigned char)p[-1]); p--) { }
	len = (unsigned)(end - p);
	if (len < 4) return false;
	p = end - 4;
	snprintf(out, n, "00:00:00:00:%c%c:%c%c", tolower((unsigned char)p[0]), tolower((unsigned char)p[1]),
	         tolower((unsigned char)p[2]), tolower((unsigned char)p[3]));
	return n > 17;
}

void link_tail(const char *mac, char out[5])
{
	/* "aa:bb:cc:dd:ee:ff": the last two bytes are at 12 and 15 */
	if (mac && strlen(mac) >= 17 && mac[14] == ':') {
		const char *p[4] = { mac + 12, mac + 13, mac + 15, mac + 16 };
		int k;

		for (k = 0; k < 4 && isxdigit((unsigned char)*p[k]); k++)
			out[k] = (char)toupper((unsigned char)*p[k]);
		if (k == 4) { out[4] = '\0'; return; }
	}
	snprintf(out, 5, "0000");
}

void link_ssid(const char *name, char *out, unsigned n)
{
	snprintf(out, n, "%s%s", LINK_SSID_PREFIX, name ? name : "");
}

/* A model that can go in a network's name: 1 to LINK_MODEL_MAX bytes of
 * printable ASCII, `len` of them (no tab, no line end) */
static bool model_ok(const char *m, size_t len)
{
	size_t k;

	if (!m || !len || len > LINK_MODEL_MAX) return false;
	for (k = 0; k < len; k++)
		if ((unsigned char)m[k] < 0x20 || (unsigned char)m[k] > 0x7e) return false;
	return true;
}

void link_name(const char *model, const char *tail, char *out, unsigned n)
{
	if (!model_ok(model, model ? strlen(model) : 0)) model = "Retronos";
	snprintf(out, n, "%s %s", model, tail ? tail : "");
}

bool link_name_of_ssid(const char *ssid, char *out, unsigned n)
{
	const size_t pre = strlen(LINK_SSID_PREFIX);
	size_t len, k;
	const char *name;

	if (!ssid || strncmp(ssid, LINK_SSID_PREFIX, pre)) return false;
	name = ssid + pre;
	len = strlen(name);
	/* "<model> 7F2A": the tail's four capitals after a space */
	if (len < 6 || name[len - 5] != ' ' || !model_ok(name, len - 5)) return false;
	for (k = len - 4; k < len; k++)
		if (!isxdigit((unsigned char)name[k]) || islower((unsigned char)name[k])) return false;
	if (n <= len) return false;
	snprintf(out, n, "%s", name);
	return true;
}

bool link_code_typed(const char *typed, char *out, unsigned n)
{
	char c[5];
	int k = 0;

	if (n) out[0] = '\0';
	for (; typed && *typed; typed++) {
		unsigned char ch = (unsigned char)*typed;

		if (ch == ' ' || ch == '-') continue;
		if (!isdigit(ch) || k == 4) return false;
		c[k++] = (char)ch;
	}
	if (k != 4 || n < 5) return false;
	c[4] = '\0';
	snprintf(out, n, "%s", c);
	return true;
}

void link_passphrase(const char *code, char *out, unsigned n)
{
	snprintf(out, n, "zyperlink%s", code ? code : "");
}

bool link_ip_digits(const char *addr, char digits[12])
{
	const char *p = addr;
	int o;

	if (!p) return false;
	for (o = 0; o < 4; o++) {
		char *end;
		long v;

		if (!isdigit((unsigned char)*p)) return false;
		v = strtol(p, &end, 10);
		if (end - p > 3 || v < 0 || v > 255) return false;
		digits[o * 3]     = (char)('0' + v / 100);
		digits[o * 3 + 1] = (char)('0' + v / 10 % 10);
		digits[o * 3 + 2] = (char)('0' + v % 10);
		p = end;
		if (o < 3) {
			if (*p != '.') return false;
			p++;
		}
	}
	return *p == '\0';
}

bool link_same_net(const char *a, const char *b)
{
	char da[12], db[12];

	return link_ip_digits(a, da) && link_ip_digits(b, db) && !memcmp(da, db, 9);
}

int link_opt_lines(link_role role, const char *addr, bool pause, bool numbers,
                   char lines[][LINK_LINE_MAX], int max)
{
	static const char *const MODE[] = { "Not Connected", "Network Server", "Network Client" };
	char d[12];
	int n = 0, k;

	if (max < 1) return 0;
	if (role != LINK_ROLE_OFF && (max < 16 || !link_ip_digits(addr, d))) return 0;
	/* The port and the address first and the mode last: the core reads
	 * them all at once on its next frame (check_variables), so the order
	 * is only for a person reading the log */
	if (role != LINK_ROLE_OFF) {
		snprintf(lines[n++], LINK_LINE_MAX, "SETOPT\tkey=gambatte_gb_link_network_port\tvalue=%s",
		         LINK_GAME_PORT);
		for (k = 0; k < 12; k++)
			snprintf(lines[n++], LINK_LINE_MAX,
			         "SETOPT\tkey=gambatte_gb_link_network_server_ip_%d\tvalue=%c", k + 1, d[k]);
		/* HOLD and GO only to a core that knows them: the other one said
		 * so (LINK_FEATURE_PAUSE), else this one's core sends none */
		snprintf(lines[n++], LINK_LINE_MAX, "SETOPT\tkey=gambatte_gb_link_pause\tvalue=%s",
		         pause ? "enabled" : "disabled");
		/* Numbered transfers only to a core that reads them
		 * (LINK_FEATURE_NUMBERS), else plain ones, as before */
		snprintf(lines[n++], LINK_LINE_MAX, "SETOPT\tkey=gambatte_gb_link_numbers\tvalue=%s",
		         numbers ? "enabled" : "disabled");
	}
	snprintf(lines[n++], LINK_LINE_MAX, "SETOPT\tkey=gambatte_gb_link_mode\tvalue=%s", MODE[role]);
	return n;
}

static const char *const KIND[] = { "", "hello", "welcome", "busy", "beat", "bye" };

/* `s` with its tabs and line ends as spaces, into `out` */
static void flat(const char *s, char *out, unsigned n)
{
	unsigned i;

	snprintf(out, n, "%s", s ? s : "");
	for (i = 0; out[i]; i++)
		if (out[i] == '\t' || out[i] == '\n' || out[i] == '\r') out[i] = ' ';
}

unsigned link_wire(link_msg kind, const char *name, const char *game, const char *words,
                   char *out, unsigned n)
{
	char fn[LINK_NAME_MAX], fg[LINK_GAME_MAX], fw[LINK_WORDS_MAX];
	int len;

	if (kind <= LINK_MSG_NONE || kind > LINK_MSG_BYE) return 0;
	flat(name, fn, sizeof fn);
	flat(game, fg, sizeof fg);
	flat(words, fw, sizeof fw);
	if (words)
		len = snprintf(out, n, "ZLINK1\t%s\t%s\t%s\t%s", KIND[kind], fn, fg, fw);
	else
		len = snprintf(out, n, "ZLINK1\t%s\t%s\t%s", KIND[kind], fn, fg);
	return len > 0 && (unsigned)len < n ? (unsigned)len : 0;
}

link_msg link_wire_read(const char *buf, unsigned len, char *name, unsigned namen,
                        char *game, unsigned gamen, char *words, unsigned wordsn)
{
	char line[256], *f[5], *p;
	int nf = 0, k;

	if (!buf || len < 7 || len >= sizeof line) return LINK_MSG_NONE;
	memcpy(line, buf, len);
	line[len] = '\0';
	if (strlen(line) != len) return LINK_MSG_NONE;    /* a NUL inside: not ours */
	/* The fifth field to its own tab: a later one's sixth is not read */
	for (p = line; nf < 5; ) {
		f[nf++] = p;
		p = strchr(p, '\t');
		if (!p) break;
		*p++ = '\0';
	}
	if (nf < 3 || strcmp(f[0], "ZLINK1")) return LINK_MSG_NONE;
	for (k = LINK_MSG_HELLO; k <= LINK_MSG_BYE; k++)
		if (!strcmp(f[1], KIND[k])) break;
	if (k > LINK_MSG_BYE) return LINK_MSG_NONE;
	if (name) snprintf(name, namen, "%s", f[2]);
	if (game) snprintf(game, gamen, "%s", nf > 3 ? f[3] : "");
	if (words) snprintf(words, wordsn, "%s", nf > 4 ? f[4] : "");
	return (link_msg)k;
}

bool link_word(const char *words, const char *word)
{
	size_t n = word ? strlen(word) : 0;
	const char *p = words;

	if (!p || !n) return false;
	while (*p) {
		while (*p == ' ') p++;
		if (!strncmp(p, word, n) && (p[n] == ' ' || p[n] == '\0')) return true;
		while (*p && *p != ' ') p++;
	}
	return false;
}

/* ---- on and off ----------------------------------------------------------- */

static const link_ops *g_ops;

static struct {
	link_state   st;
	link_failure why;
	link_role    role;
	char tail[5], self[LINK_NAME_MAX], ssid[LINK_SSID_MAX], pass[LINK_PASS_MAX];   /* pass: the code */
	char game[LINK_GAME_MAX];
	char peer[LINK_NAME_MAX], peer_addr[LINK_ADDR_MAX];
	char hosts[LINK_HOSTS_MAX][LINK_NAME_MAX], host_ssid[LINK_HOSTS_MAX][LINK_SSID_MAX];
	int  nhosts;
	bool scanned, scanning;
	char joining[LINK_NAME_MAX];
	bool hot;        /* the hotspot was asked: hotspot_stop is owed */
	bool joined;     /* a network was joined: join_end is owed */
	bool looked;     /* the radio scanned for hosts: join_end is owed too */
	bool opts;       /* the core's link was turned on: off is owed */
	bool pause;      /* the other one's hello or welcome said "pause" */
	bool numbers;    /* ...and "numbers" */
	bool over;       /* the game is over (link_game_over) */
	bool cable_host; /* the gadget was bound: cable_host_down is owed */
	bool cable_join; /* the port was asked to be the host: cable_join_end is owed */
	const char *host_addr;   /* LINK_HOST_ADDR, or the cable's host (its own, or the lease's) */
	int  sock;
	unsigned t0, sent_at, heard_at, scan_at;
	unsigned tried_at, said_at;  /* the cable: the socket's last try, the last "still" */
} g = { .sock = -1, .host_addr = LINK_HOST_ADDR };

/* This handheld's own address on the cable, which its Host binds
 * (link_use_cable_self); the cable's host as the joiner meets it, the one
 * its lease names (g_cable_lease), but for desk mode's stand-in
 * (link_use_cable_host) */
static char g_cable_self[LINK_ADDR_MAX];
static char g_cable_host[LINK_ADDR_MAX];
static char g_cable_lease[LINK_ADDR_MAX];

void link_use_cable_self(const char *addr)
{
	char d[12];

	snprintf(g_cable_self, sizeof g_cable_self, "%s", addr && link_ip_digits(addr, d) ? addr : "");
}

void link_use_cable_host(const char *addr)
{
	char d[12];

	snprintf(g_cable_host, sizeof g_cable_host, "%s", addr && link_ip_digits(addr, d) ? addr : "");
}

/* This handheld's model (link_use_model); none until it is said */
static char g_model[LINK_MODEL_MAX + 1];

void link_use(const link_ops *ops, const char *mac)
{
	if (ops) g_ops = ops;
	link_tail(mac, g.tail);
	link_name(g_model, g.tail, g.self, sizeof g.self);
	link_ssid(g.self, g.ssid, sizeof g.ssid);
}

void link_use_model(const char *model)
{
	snprintf(g_model, sizeof g_model, "%s", model ? model : "");
	if (g.tail[0]) {
		link_name(g_model, g.tail, g.self, sizeof g.self);
		link_ssid(g.self, g.ssid, sizeof g.ssid);
	}
}

static unsigned now(void)
{
	unsigned t = g_ops->now();

	return t ? t : 1;
}

static void fail(link_failure why, const char *what)
{
	fprintf(stderr, "link: %s\n", what);
	g.why = why;
	g.st = LINK_FAILED;
}

/* The core's link for `role` (the host's address either way: the server
 * listens on every address, the client connects to it) */
static bool core_link(link_role role)
{
	char lines[16][LINK_LINE_MAX];
	int n = link_opt_lines(role, g.host_addr, g.pause, g.numbers, lines, 16), i;

	if (!n) return false;
	for (i = 0; i < n; i++)
		if (!g_ops->resident(lines[i])) {
			fprintf(stderr, "link: Diatom did not take %s\n", lines[i] + 7);
			return false;
		}
	fprintf(stderr, "link: the core's link is %s\n",
	        role == LINK_ROLE_SERVER ? "the server" : role == LINK_ROLE_CLIENT ? "the client" : "off");
	return true;
}

static void say(link_msg kind, const char *addr, int port)
{
	char buf[192];
	/* What this one knows, in the two that start a link */
	bool words = kind == LINK_MSG_HELLO || kind == LINK_MSG_WELCOME;
	unsigned len = link_wire(kind, g.self, g.game, words ? LINK_FEATURES : NULL, buf, sizeof buf);

	if (len && g.sock >= 0) g_ops->udp_send(g.sock, addr, port, buf, len);
}

/* The other one went: its socket cut so a core waiting in its read on the
 * other one is let go now (it has no wait of its own: it would stand still
 * until the next frame that never comes), said once, and the rest for
 * link_stop. The core's link stays on: off, the game read 0xFF from the
 * other one gone, as from a pulled cable, and read it as the other's bytes
 * (a box of garbage and one tone on a Pixel 2 whose R36S quit Sargon Chess,
 * 2026-12-04). On, the core holds its game as it reads the link's end
 * (mk/patches/gambatte-link.patch), and the player chooses what next
 * (link_lost_ask); Keep Playing turns it off (link_stop). */
static void lost(link_news why)
{
	fprintf(stderr, "link: %s %s\n", g.peer, why == LINK_NEWS_LEFT ? "left" : "lost");
	if (g.opts && !g.over) {
		int cut = g_ops->cut ? g_ops->cut(g.role == LINK_ROLE_SERVER, g.peer_addr) : -1;

		if (cut >= 0) fprintf(stderr, "link: the game's link cut (%d connection%s)\n", cut, cut == 1 ? "" : "s");
	}
	if (g.sock >= 0) {
		g_ops->udp_close(g.sock);
		g.sock = -1;
	}
	g.st = LINK_LOST;
	if (!g.over && g_ops->notice) g_ops->notice(why, g.peer);
}

static void linked(void)
{
	g.st = LINK_LINKED;
	g.heard_at = g.sent_at = now();
	fprintf(stderr, "link: linked with %s at %s as the %s\n", g.peer, g.peer_addr,
	        g.role == LINK_ROLE_SERVER ? "server" : "client");
	if (g_ops->notice) g_ops->notice(LINK_NEWS_LINKED, g.peer);
}

bool link_host(const char *game)
{
	if (!g_ops) return false;
	link_stop();
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	g.role = LINK_ROLE_SERVER;
	/* A new code each time it hosts, never one made from the name */
	{
		char made[LINK_PASS_MAX] = "";

		/* Four digits, or no network: the op's word is not taken on trust */
		if (!g_ops->code(made, sizeof made) || !link_code_typed(made, g.pass, sizeof g.pass))
			g.pass[0] = '\0';
		memset(made, 0, sizeof made);
	}
	if (!g.pass[0]) {
		fail(LINK_FAIL_NETWORK, "no code: no randomness");
		return false;
	}
	g.t0 = now();
	g.hot = true;
	{
		char wpa[LINK_PASS_MAX + 16];
		bool ok;

		link_passphrase(g.pass, wpa, sizeof wpa);
		ok = g_ops->hotspot_start(g.ssid, wpa);
		memset(wpa, 0, sizeof wpa);
		if (!ok) {
			fail(LINK_FAIL_NETWORK, "the hotspot did not start");
			return false;
		}
	}
	g.st = LINK_HOST_STARTING;
	fprintf(stderr, "link: hosting as %s\n", g.ssid);
	return true;
}

bool link_host_cable(const char *game)
{
	if (!g_ops) return false;
	link_stop();
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	g.role = LINK_ROLE_SERVER;
	g.host_addr = g_cable_self;
	g.cable_host = true;
	if (!g_cable_self[0]) {
		fail(LINK_FAIL_CABLE, "this handheld has no address of its own on the cable");
		return false;
	}
	if (!g_ops->cable_host_up()) {
		fail(LINK_FAIL_CABLE, "the cable's network did not come up");
		return false;
	}
	/* The beat on the cable's address alone: no code, the cable is closed.
	 * The address may not be on the gadget yet (CABLE_ADDR_MS): tried again
	 * while it waits */
	g.t0 = g.tried_at = now();
	g.sock = g_ops->udp_open(g_cable_self, LINK_BEAT_PORT);
	g.st = LINK_HOST_WAITING;
	if (g.sock < 0)
		fprintf(stderr, "link: hosting on the cable, %s not on the gadget yet: the beat waits for it\n",
		        g_cable_self);
	else
		fprintf(stderr, "link: hosting on the cable at %s\n", g_cable_self);
	return true;
}

bool link_join_cable(const char *game)
{
	if (!g_ops) return false;
	link_stop();
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	g.role = LINK_ROLE_CLIENT;
	/* The host is known once the lease is (LINK_JOIN_JOINING) */
	g_cable_lease[0] = '\0';
	g.host_addr = g_cable_host[0] ? g_cable_host : g_cable_lease;
	g.joining[0] = '\0';
	g.cable_join = true;
	if (!g_ops->cable_join_start()) {
		fail(LINK_FAIL_CABLE, "the port may not be the host");
		return false;
	}
	fprintf(stderr, "link: joining on the cable, this port the host\n");
	g.t0 = g.said_at = now();
	g.st = LINK_JOIN_JOINING;
	return true;
}

bool link_join_look(const char *game)
{
	if (!g_ops) return false;
	link_stop();
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	g.role = LINK_ROLE_CLIENT;
	g.nhosts = 0;
	g.scanned = false;
	if (!g_ops->scan_start()) {
		fail(LINK_FAIL_NETWORK, "no scan would start");
		return false;
	}
	g.scanning = true;
	g.looked = true;
	g.scan_at = now();
	g.st = LINK_JOIN_LOOKING;
	return true;
}

bool link_join_pick(int i, const char *typed)
{
	char code[LINK_PASS_MAX], pass[LINK_PASS_MAX + 16];

	if (!g_ops || g.st != LINK_JOIN_LOOKING || i < 0 || i >= g.nhosts) return false;
	if (!link_code_typed(typed, code, sizeof code)) {
		fail(LINK_FAIL_CODE, "what was typed is no code");
		return false;
	}
	link_passphrase(code, pass, sizeof pass);
	memset(code, 0, sizeof code);
	snprintf(g.joining, sizeof g.joining, "%s", g.hosts[i]);
	snprintf(g.peer, sizeof g.peer, "%s", g.hosts[i]);
	g.scanning = false;
	g.joined = true;
	if (!g_ops->join_start(g.host_ssid[i], pass)) {
		memset(pass, 0, sizeof pass);
		fail(LINK_FAIL_JOIN, "the host's network would not join");
		return false;
	}
	memset(pass, 0, sizeof pass);
	fprintf(stderr, "link: joining %s\n", g.host_ssid[i]);
	g.t0 = now();
	g.st = LINK_JOIN_JOINING;
	return true;
}

/* The scan's names that are a link's, as the list */
static void take_hosts(void)
{
	char ssids[24][LINK_SSID_MAX];
	int n = g_ops->scan_take(ssids, 24), i, k;

	g.nhosts = 0;
	for (i = 0; i < n && g.nhosts < LINK_HOSTS_MAX; i++) {
		char name[LINK_NAME_MAX];

		/* Our own name is no host to join */
		if (!link_name_of_ssid(ssids[i], name, sizeof name) || !strcmp(ssids[i], g.ssid)) continue;
		for (k = 0; k < g.nhosts && strcmp(g.hosts[k], name); k++) { }
		if (k < g.nhosts) continue;
		snprintf(g.hosts[g.nhosts], sizeof g.hosts[0], "%s", name);
		memcpy(g.host_ssid[g.nhosts], ssids[i], LINK_SSID_MAX);
		g.host_ssid[g.nhosts][LINK_SSID_MAX - 1] = '\0';
		g.nhosts++;
	}
	g.scanned = true;
}

/* What the other one's hello or welcome says its link knows: a menu on one
 * pauses both only when both cores say HOLD and GO, and a core numbers its
 * transfers only to one that reads them */
static void take_words(const char *words)
{
	g.pause = link_word(words, LINK_FEATURE_PAUSE);
	if (!g.pause)
		fprintf(stderr, "link: %s says no \"%s\" (an older ZyperOS): a menu on one does not pause the other, "
		        "and its core is sent no HOLD\n", g.peer, LINK_FEATURE_PAUSE);
	g.numbers = link_word(words, LINK_FEATURE_NUMBERS);
	if (!g.numbers)
		fprintf(stderr, "link: %s says no \"%s\" (an older ZyperOS): its core is sent plain transfers\n",
		        g.peer, LINK_FEATURE_NUMBERS);
}

/* Every datagram waiting, at most a handful a tick */
static void hear(unsigned t)
{
	char buf[256], from[LINK_ADDR_MAX], name[LINK_NAME_MAX], game[LINK_GAME_MAX], words[LINK_WORDS_MAX];
	int k, len;

	for (k = 0; k < 16 && g.sock >= 0; k++) {
		link_msg m;

		len = g_ops->udp_recv(g.sock, buf, sizeof buf, from, sizeof from);
		if (len <= 0) break;
		m = link_wire_read(buf, (unsigned)len, name, sizeof name, game, sizeof game, words, sizeof words);
		if (m == LINK_MSG_NONE) continue;
		if (g.st == LINK_HOST_WAITING && m == LINK_MSG_HELLO) {
			snprintf(g.peer, sizeof g.peer, "%s", name);
			snprintf(g.peer_addr, sizeof g.peer_addr, "%s", from);
			fprintf(stderr, "link: %s says hello from %s, playing %s\n", name, from, game);
			take_words(words);
			if (!core_link(LINK_ROLE_SERVER)) {
				fail(LINK_FAIL_GAME, "the game did not take the link");
				return;
			}
			g.opts = true;
			say(LINK_MSG_WELCOME, from, LINK_BEAT_PORT);
			linked();
			continue;
		}
		if (g.st == LINK_LINKED && g.role == LINK_ROLE_SERVER && m == LINK_MSG_HELLO) {
			/* The one linked, again (its welcome was lost): welcome again.
			 * Anyone else: this host is taken. */
			if (!strcmp(from, g.peer_addr)) {
				say(LINK_MSG_WELCOME, from, LINK_BEAT_PORT);
				g.heard_at = t;
			} else {
				say(LINK_MSG_BUSY, from, LINK_BEAT_PORT);
			}
			continue;
		}
		/* The answer from the host asked alone: anyone else on its
		 * network could answer for it and take the link */
		if (g.st == LINK_JOIN_ASKING && (m == LINK_MSG_WELCOME || m == LINK_MSG_BUSY) &&
		    !strcmp(from, g.host_addr)) {
			if (m == LINK_MSG_BUSY) {
				fail(LINK_FAIL_BUSY, "the host is linked with another");
				return;
			}
			snprintf(g.peer, sizeof g.peer, "%s", name);
			snprintf(g.peer_addr, sizeof g.peer_addr, "%s", from);
			fprintf(stderr, "link: %s welcomes us, playing %s\n", name, game);
			take_words(words);
			if (!core_link(LINK_ROLE_CLIENT)) {
				fail(LINK_FAIL_GAME, "the game did not take the link");
				return;
			}
			g.opts = true;
			linked();
			continue;
		}
		if (g.st == LINK_LINKED && !strcmp(from, g.peer_addr)) {
			if (m == LINK_MSG_BYE) { lost(LINK_NEWS_LEFT); return; }
			g.heard_at = t;
		}
	}
}

void link_tick(unsigned now_ms)
{
	unsigned t = now_ms ? now_ms : 1;
	char addr[LINK_ADDR_MAX], host[LINK_ADDR_MAX];
	int r;

	if (!g_ops || g.over) return;
	switch (g.st) {
	case LINK_HOST_STARTING:
		r = g_ops->hotspot_poll();
		if (r == HOTSPOT_STARTING) break;
		if (r != HOTSPOT_UP) { fail(LINK_FAIL_NETWORK, "the hotspot did not come up"); break; }
		g.sock = g_ops->udp_open(g.host_addr, LINK_BEAT_PORT);
		if (g.sock < 0) { fail(LINK_FAIL_NETWORK, "no socket for the beat"); break; }
		fprintf(stderr, "link: %s is up, waiting\n", g.ssid);
		g.st = LINK_HOST_WAITING;
		break;
	case LINK_HOST_WAITING:
		if (!g.cable_host && g_ops->hotspot_poll() != HOTSPOT_UP) {
			fail(LINK_FAIL_NETWORK, "the hotspot went away");
			break;
		}
		if (g.cable_host && g.sock < 0) {
			if (t - g.tried_at < CABLE_TRY_MS) break;
			g.tried_at = t;
			g.sock = g_ops->udp_open(g_cable_self, LINK_BEAT_PORT);
			if (g.sock >= 0)
				fprintf(stderr, "link: hosting on the cable at %s, %u ms after the gadget was asked\n",
				        g_cable_self, t - g.t0);
			else if (t - g.t0 >= CABLE_ADDR_MS)
				fail(LINK_FAIL_CABLE, "the cable's address never came on the gadget (usb0)");
			break;
		}
		hear(t);
		break;
	case LINK_JOIN_LOOKING:
		if (g.scanning) {
			r = g_ops->scan_poll();
			if (r == 1) { take_hosts(); g.scanning = false; g.scan_at = t; }
			else if (r < 0) { g.scanning = false; g.scan_at = t; g.scanned = true; }
		} else if (t - g.scan_at >= RESCAN_MS) {
			g.scanning = g_ops->scan_start();
			g.scan_at = t;
		}
		break;
	case LINK_JOIN_JOINING:
		host[0] = '\0';
		r = g.cable_join ? g_ops->cable_join_poll(addr, sizeof addr, host, sizeof host)
		                 : g_ops->join_poll(addr, sizeof addr);
		/* On the cable the host is the other end of this end's lease, but
		 * for desk mode's stand-in */
		if (r > 0 && g.cable_join && !g_cable_host[0])
			snprintf(g_cable_lease, sizeof g_cable_lease, "%s", host);
		/* An address on the host's network only (none while no host is
		 * known): the one the last network gave can still be on the
		 * adapter while the new lease comes */
		if (r > 0 && !link_same_net(addr, g.host_addr)) r = 0;
		if (r > 0) {
			/* On the port the host answers to (it says welcome and beat
			 * to the hello's address on LINK_BEAT_PORT), and on this
			 * end's address alone, as the host's is */
			g.sock = g_ops->udp_open(addr, LINK_BEAT_PORT);
			if (g.sock < 0) { fail(LINK_FAIL_NETWORK, "no socket for the beat"); break; }
			if (g.cable_join) fprintf(stderr, "link: on the cable's network as %s\n", addr);
			else fprintf(stderr, "link: on %s's network as %s\n", g.joining, addr);
			g.t0 = g.said_at = t;
			g.st = LINK_JOIN_ASKING;
			/* The first hello at once */
			say(LINK_MSG_HELLO, g.host_addr, LINK_BEAT_PORT);
			g.sent_at = t;
		} else if (g.cable_join && r < 0) {
			fail(LINK_FAIL_CABLE, "the port no longer gives power: no network can come on the cable");
		} else if (g.cable_join) {
			/* No limit: the other one may still be on its way to Host */
			if (t - g.said_at >= CABLE_SAY_MS) {
				fprintf(stderr, "link: no network on the cable after %u s: waiting for Host on the other one\n",
				        (t - g.t0) / 1000);
				g.said_at = t;
			}
		} else if (r < 0 || t - g.t0 >= JOIN_MS) {
			fail(LINK_FAIL_JOIN, "the host's network did not join");
		}
		break;
	case LINK_JOIN_ASKING:
		/* The cable out ends it; the address alone is no answer yet */
		if (g.cable_join && g_ops->cable_join_poll(addr, sizeof addr, host, sizeof host) < 0) {
			fail(LINK_FAIL_CABLE, "the port no longer gives power: the cable is out");
			break;
		}
		if (t - g.sent_at >= HELLO_MS) {
			say(LINK_MSG_HELLO, g.host_addr, LINK_BEAT_PORT);
			g.sent_at = t;
		}
		hear(t);
		if (g.st != LINK_JOIN_ASKING) break;
		if (!g.cable_join && t - g.t0 >= ANSWER_MS) {
			fail(LINK_FAIL_ANSWER, "the host did not answer");
		} else if (g.cable_join && t - g.said_at >= CABLE_SAY_MS) {
			/* On the cable the host's network can come before its Host (a
			 * development image's Developer Mode binds the gadget as soon
			 * as it is fed): hello until it answers */
			fprintf(stderr, "link: %s has not answered for %u s (a hello every %u ms): waiting for Host on the other one\n",
			        g.host_addr, (t - g.t0) / 1000, HELLO_MS);
			g.said_at = t;
		}
		break;
	case LINK_LINKED:
		if (g.role == LINK_ROLE_SERVER && g.hot && g_ops->hotspot_poll() != HOTSPOT_UP) {
			lost(LINK_NEWS_LOST);
			break;
		}
		/* The cable out is the link lost now, not six seconds of no beat
		 * later: each end reads it at once, and a core waiting on the
		 * other in its read is let go with it */
		if ((g.cable_host || g.cable_join) && g_ops->cable_out && g_ops->cable_out(g.cable_host)) {
			fprintf(stderr, "link: the cable is out\n");
			lost(LINK_NEWS_LOST);
			break;
		}
		hear(t);
		if (g.st != LINK_LINKED) break;
		if (t - g.sent_at >= LINK_BEAT_MS) {
			say(LINK_MSG_BEAT, g.peer_addr, LINK_BEAT_PORT);
			g.sent_at = t;
		}
		if (t - g.heard_at >= LINK_LOST_MS) lost(LINK_NEWS_LOST);
		break;
	default:
		break;
	}
}

void link_game_over(void)
{
	if (g.st != LINK_OFF) g.over = true;
}

void link_stop(void)
{
	if (!g_ops) return;
	/* Twice: a datagram can be lost, and the other one would wait
	 * LINK_LOST_MS for a beat to say what this says at once */
	if (g.st == LINK_LINKED && g.sock >= 0) {
		say(LINK_MSG_BYE, g.peer_addr, LINK_BEAT_PORT);
		say(LINK_MSG_BYE, g.peer_addr, LINK_BEAT_PORT);
	}
	if (g.opts && !g.over) core_link(LINK_ROLE_OFF);
	if (g.sock >= 0) g_ops->udp_close(g.sock);
	if (g.hot) g_ops->hotspot_stop();
	if (g.cable_host) g_ops->cable_host_down();
	if (g.cable_join) g_ops->cable_join_end();
	if (g.joined || g.looked) g_ops->join_end();
	if (g.st != LINK_OFF) fprintf(stderr, "link: off\n");
	g.st = LINK_OFF;
	g.why = LINK_FAIL_NONE;
	g.role = LINK_ROLE_OFF;
	g.sock = -1;
	g.hot = g.joined = g.looked = g.opts = g.over = g.scanning = g.scanned = g.pause = g.numbers = false;
	g.cable_host = g.cable_join = false;
	g.host_addr = LINK_HOST_ADDR;
	g.nhosts = 0;
	g.peer[0] = g.peer_addr[0] = g.joining[0] = '\0';
	memset(g.pass, 0, sizeof g.pass);
}

link_state   link_state_now(void)   { return g.st; }
link_failure link_failure_now(void) { return g.st == LINK_FAILED ? g.why : LINK_FAIL_NONE; }
link_role    link_role_now(void)    { return g.role; }
const char  *link_self_name(void)   { return g.self; }
const char  *link_peer_name(void)   { return g.peer; }
bool         link_pauses_both(void) { return g.st == LINK_LINKED && g.pause; }
int          link_host_count(void)  { return g.nhosts; }
const char  *link_host_name(int i)  { return i >= 0 && i < g.nhosts ? g.hosts[i] : ""; }
bool         link_scanned(void)     { return g.scanned; }
const char  *link_joining_name(void) { return g.joining; }
bool         link_owes_wifi(void)   { return g.hot || g.joined; }
bool         link_holds_radio(void) { return g.hot || g.joined || g.looked; }
link_medium  link_medium_now(void)
{
	if (g.st == LINK_OFF) return LINK_NONE;
	return g.cable_host || g.cable_join ? LINK_CABLE : LINK_WIFI;
}
const char  *link_code(void)
{
	return g.st == LINK_HOST_STARTING || g.st == LINK_HOST_WAITING ? g.pass : "";
}
