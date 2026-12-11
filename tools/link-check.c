/* SPDX-License-Identifier: GPL-3.0-only */
/* src/link.c: the Link Cable's names, its core options and its word between
 * the two launchers, and its start and stop on each side, on fakes. Every
 * process, network and protocol action link.c takes is one of link_ops, so
 * the fakes write each down and the checks read them back: what goes to
 * Diatom, the hotspot, the scan and the join, and the datagrams. Then
 * src/linknet.c's real socket, on the loopback. No SDL, no Diatom. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../src/hotspot.h"
#include "../src/link.h"
#include "../src/linknet.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- the fakes ------------------------------------------------------------ */

#define LOG_MAX 96
static char     g_log[LOG_MAX][320];
static int      g_nlog;
static unsigned g_clock = 1000;
static int      g_hs = HOTSPOT_STARTING;
static bool     g_resident_ok = true, g_hotspot_ok = true, g_scan_ok = true;
static int      g_scan_state;                 /* what scan_poll says */
static const char *g_scan[8];                 /* what scan_take gives */
static int      g_nscan;
static int      g_join;                       /* what join_poll says */
static int      g_sock_next = 3;
/* The datagrams waiting for link.c, oldest first */
static struct { char buf[256], from[16]; } g_in[8];
static int      g_nin;
/* The last one link.c sent, and to whom */
static char     g_out[256], g_out_to[32];
static int      g_nout;

static void say(const char *fmt, ...)
{
	va_list ap;

	if (g_nlog >= LOG_MAX) return;
	va_start(ap, fmt);
	vsnprintf(g_log[g_nlog++], sizeof g_log[0], fmt, ap);
	va_end(ap);
}

static void reset_log(void) { g_nlog = 0; g_nout = 0; g_out[0] = '\0'; }

/* How many lines of the log start with `prefix` */
static int logged(const char *prefix)
{
	int i, n = 0;

	for (i = 0; i < g_nlog; i++)
		if (!strncmp(g_log[i], prefix, strlen(prefix))) n++;
	return n;
}

/* The index of the first line that is `line`, -1 for none */
static int at(const char *line)
{
	int i;

	for (i = 0; i < g_nlog; i++)
		if (!strcmp(g_log[i], line)) return i;
	return -1;
}

static bool f_resident(const char *line) { say("resident %s", line); return g_resident_ok; }
/* The kernel's random, as the device's op takes it: a new code each time */
static int  g_codes;
static bool g_code_ok = true;
static bool f_code(char *out, unsigned n)
{
	static const char *const CODES[] = { "4821", "0093", "7310" };

	if (!g_code_ok) return false;
	snprintf(out, n, "%s", CODES[g_codes++ % 3]);
	return true;
}
static bool f_hs_start(const char *ssid, const char *pass) { say("hotspot %s %s", ssid, pass); return g_hotspot_ok; }
static int  f_hs_poll(void) { return g_hs; }
static void f_hs_stop(void) { say("hotspot stop"); }
static bool f_scan_start(void) { say("scan"); return g_scan_ok; }
static int  f_scan_poll(void) { return g_scan_state; }
static int  f_scan_take(char ssids[][LINK_SSID_MAX], int max)
{
	int i;

	for (i = 0; i < g_nscan && i < max; i++) snprintf(ssids[i], LINK_SSID_MAX, "%s", g_scan[i]);
	return i;
}
/* The host's network's password: a join with another never associates, as
 * hostapd turns it down */
static const char *g_host_wpa = "zyperlink7310";
static bool g_wrong_pass;
static bool f_join_start(const char *ssid, const char *pass)
{
	say("join %s %s", ssid, pass);
	g_wrong_pass = strcmp(pass, g_host_wpa) != 0;
	return true;
}
static const char *g_join_addr = "10.42.1.23";
static int  f_join_poll(char *addr, unsigned n)
{
	if (g_wrong_pass) return 0;
	if (g_join > 0) snprintf(addr, n, "%s", g_join_addr);
	return g_join;
}
static void f_join_end(void) { say("join end"); }
/* The next g_udp_fails opens fail, as a bind to an address not on the
 * machine yet does (the cable's gadget before its address) */
static int  g_udp_fails;
static int  f_udp_open(const char *addr, int port)
{
	if (g_udp_fails > 0) {
		g_udp_fails--;
		say("no udp %s %d", addr ? addr : "*", port);
		return -1;
	}
	say("udp %s %d", addr ? addr : "*", port);
	return g_sock_next;
}
static bool f_udp_send(int s, const char *addr, int port, const char *buf, unsigned len)
{
	(void)s;
	snprintf(g_out, sizeof g_out, "%.*s", (int)len, buf);
	snprintf(g_out_to, sizeof g_out_to, "%s:%d", addr, port);
	g_nout++;
	say("send %s %s", g_out_to, g_out);
	return true;
}
static int f_udp_recv(int s, char *buf, unsigned n, char *from, unsigned fromn)
{
	int len;

	(void)s;
	if (!g_nin) return 0;
	len = snprintf(buf, n, "%s", g_in[0].buf);
	snprintf(from, fromn, "%s", g_in[0].from);
	memmove(&g_in[0], &g_in[1], sizeof g_in[0] * (size_t)(--g_nin));
	return len;
}
static void f_udp_close(int s) { say("udp close %d", s); }
/* The cable: the gadget, and the port asked to be the host */
static bool g_cable_up_ok = true, g_cable_host_ok = true;
/* Each handheld's own block on its cable (src/cableid.h): the test serial's
 * host at its first address, its udhcpd's lease (the joiner's) at the
 * second; and another unit's, for a host that is not that one */
#define HOST_A  "10.42.99.45"
#define LEASE_A "10.42.99.46"
#define HOST_B  "10.42.68.77"
#define LEASE_B "10.42.68.78"
static int  g_cable_net;                     /* what cable_join_poll says */
static const char *g_cable_addr = LEASE_A;   /* the joiner's lease */
static const char *g_cable_host = HOST_A;    /* its other end, as the interface says */
static bool f_cable_host_up(void) { say("cable gadget"); return g_cable_up_ok; }
static void f_cable_host_down(void) { say("cable gadget off"); }
static bool f_cable_join_start(void) { say("cable port host"); return g_cable_host_ok; }
static int  f_cable_join_poll(char *addr, unsigned n, char *host, unsigned hn)
{
	if (g_cable_net > 0) {
		snprintf(addr, n, "%s", g_cable_addr);
		snprintf(host, hn, "%s", g_cable_host);
	}
	return g_cable_net;
}
static void f_cable_join_end(void) { say("cable port end"); }
static unsigned f_now(void) { return g_clock; }
static void f_notice(link_news what, const char *peer)
{
	say("notice %s %s", what == LINK_NEWS_LINKED ? "linked" : what == LINK_NEWS_LOST ? "lost" : "left", peer);
}
/* The cable out (what cable_out says), and which end asked; the game's
 * link cut, which end of it and with whom, its count (-1: the kernel would
 * not) */
static bool g_cable_gone;
static int  g_cut_result = 1;
static bool f_cable_out(bool host)
{
	if (g_cable_gone) say("cable out %s", host ? "host" : "joiner");
	return g_cable_gone;
}
static int  f_cut(bool server, const char *peer)
{
	say("cut %s %s", server ? "server" : "client", peer ? peer : "(none)");
	return g_cut_result;
}

static const link_ops FAKE = {
	f_resident, f_code, f_hs_start, f_hs_poll, f_hs_stop,
	f_scan_start, f_scan_poll, f_scan_take,
	f_join_start, f_join_poll, f_join_end,
	f_udp_open, f_udp_send, f_udp_recv, f_udp_close,
	f_cable_host_up, f_cable_host_down, f_cable_join_start, f_cable_join_poll, f_cable_join_end,
	f_now, f_notice, f_cable_out, f_cut,
};

/* A datagram from `from` for link.c's next tick, `words` its fifth field
 * (NULL for none, as an older ZyperOS's) */
static void arrive_w(link_msg kind, const char *name, const char *game, const char *words, const char *from)
{
	link_wire(kind, name, game, words, g_in[g_nin].buf, sizeof g_in[0].buf);
	snprintf(g_in[g_nin].from, sizeof g_in[0].from, "%s", from);
	g_nin++;
}

/* ...from a ZyperOS whose hello and welcome say what this one's do */
static void arrive(link_msg kind, const char *name, const char *game, const char *from)
{
	arrive_w(kind, name, game, kind == LINK_MSG_HELLO || kind == LINK_MSG_WELCOME ? LINK_FEATURES : NULL, from);
}

/* Time on, `ms` in ticks of 100 */
static void run(unsigned ms)
{
	unsigned t;

	for (t = 0; t < ms; t += 100) {
		g_clock += 100;
		link_tick(g_clock);
	}
}

/* ---- the pure parts -------------------------------------------------------- */

static void offered(void)
{
	CHECK(link_offered("gambatte", true));
	CHECK(!link_offered("gambatte", false));
	CHECK(!link_offered("mgba", true));
	CHECK(!link_offered(NULL, true));
	/* The Game Boy's and the Game Boy Color's shelves offer it whichever
	 * core the game runs on (2026-11-27); a shelf without Gambatte never */
	CHECK(link_offered("mgba,gambatte", true));
	CHECK(link_offered("gambatte, mgba", true));
	CHECK(!link_offered("mgba,gambatte_x", true) && !link_offered("mgba,sameboy", true));
	CHECK(!link_offered("mgba,gambatte", false));
	CHECK(link_on_core("gambatte") && !link_on_core("mgba") && !link_on_core(NULL));
}

static void names(void)
{
	char tail[5], s[40], name[32], p1[16], p2[16];

	link_tail("00:c0:ca:b1:7f:2a", tail);
	CHECK(!strcmp(tail, "7F2A"));
	link_tail("00:c0:ca:b1:7f", tail);
	CHECK(!strcmp(tail, "0000"));
	link_tail(NULL, tail);
	CHECK(!strcmp(tail, "0000"));
	link_tail("00:c0:ca:b1:zz:2a", tail);
	CHECK(!strcmp(tail, "0000"));
	/* No adapter (the cable): the serial names it, never "Pixel 2 0000" */
	{
		char m[24];

		CHECK(link_mac_or_serial("00:c0:ca:b1:7f:2a\n", "0x1234abcd", m, sizeof m) &&
		      !strcmp(m, "00:c0:ca:b1:7f:2a"));
		CHECK(link_mac_or_serial("", "0x8a6f1C2D\n", m, sizeof m) && !strcmp(m, "00:00:00:00:1c:2d"));
		link_tail(m, tail);
		CHECK(!strcmp(tail, "1C2D"));
		CHECK(link_mac_or_serial(NULL, "b0e3f00d9c41a7e2", m, sizeof m) && !strcmp(m, "00:00:00:00:a7:e2"));
		CHECK(!link_mac_or_serial(NULL, "0x1c2", m, sizeof m) && !m[0]);
		CHECK(!link_mac_or_serial(NULL, "", m, sizeof m) && !link_mac_or_serial(NULL, NULL, m, sizeof m));
		link_use(NULL, "00:00:00:00:1c:2d");
		CHECK(!strcmp(link_self_name(), "Pixel 2 1C2D"));
		link_use(NULL, "00:c0:ca:b1:7f:2a");
	}
	/* The model in the name and in the network's, so a joiner lists a
	 * Brick as a Brick (1.1.1): "Pixel 2 7F2A" on Retronos-Link-Pixel 2 7F2A */
	link_name("Pixel 2", "7F2A", name, sizeof name);
	CHECK(!strcmp(name, "Pixel 2 7F2A"));
	link_ssid(name, s, sizeof s);
	CHECK(!strcmp(s, "Retronos-Link-Pixel 2 7F2A"));
	CHECK(link_name_of_ssid("Retronos-Link-Pixel 2 7F2A", name, sizeof name) && !strcmp(name, "Pixel 2 7F2A"));
	link_name("Brick", "0C11", name, sizeof name);
	CHECK(!strcmp(name, "Brick 0C11"));
	CHECK(link_name_of_ssid("Retronos-Link-Brick 0C11", name, sizeof name) && !strcmp(name, "Brick 0C11"));
	/* The longest model there is still fits WPA2's 32 */
	link_name("Smart Pro", "7F2A", name, sizeof name);
	link_ssid(name, s, sizeof s);
	CHECK(!strcmp(s, "Retronos-Link-Smart Pro 7F2A") && strlen(s) <= 32);
	CHECK(link_name_of_ssid(s, name, sizeof name) && !strcmp(name, "Smart Pro 7F2A"));
	{
		char m15[LINK_MODEL_MAX + 2];

		memset(m15, 'M', sizeof m15 - 1);
		m15[sizeof m15 - 1] = '\0';
		link_name("ABCDEFGHIJKLM", "7F2A", name, sizeof name);
		link_ssid(name, s, sizeof s);
		CHECK(strlen(s) <= 32 && link_name_of_ssid(s, name, sizeof name));
		/* A model of none, too long or with a tab: "Retronos" */
		link_name(m15, "7F2A", name, sizeof name);
		CHECK(!strcmp(name, "Retronos 7F2A"));
		link_name(NULL, "7F2A", name, sizeof name);
		CHECK(!strcmp(name, "Retronos 7F2A"));
		link_name("Pix\tel", "7F2A", name, sizeof name);
		CHECK(!strcmp(name, "Retronos 7F2A"));
	}
	/* File Transfer's network, a home's, one with no model, a longer tail,
	 * a lower-case one, no space, a tab: no host */
	CHECK(!link_name_of_ssid("Retronos-7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link- 7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-Pixel 2 7F2A9", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-Pixel 2 7f2a", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-Brick7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-Bri\tck 7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Retronos-Link-ABCDEFGHIJKLMN 7F2A", name, sizeof name));
	CHECK(!link_name_of_ssid("Home", name, sizeof name));
	CHECK(!link_name_of_ssid(NULL, name, sizeof name));
	/* This handheld's model, said by its profile: a Brick names itself
	 * and its network so, and the Pixel 2 again after */
	link_use_model("Brick");
	CHECK(!strcmp(link_self_name(), "Brick 7F2A"));
	link_use_model("Pixel 2");
	CHECK(!strcmp(link_self_name(), "Pixel 2 7F2A"));
	/* A code as typed, as the host made it: four digits */
	CHECK(link_code_typed("4821", p1, sizeof p1) && !strcmp(p1, "4821"));
	CHECK(link_code_typed("48 21", p1, sizeof p1) && !strcmp(p1, "4821"));
	CHECK(link_code_typed("0093", p1, sizeof p1) && !strcmp(p1, "0093"));
	CHECK(!link_code_typed("482", p1, sizeof p1) && !p1[0]);
	CHECK(!link_code_typed("48210", p1, sizeof p1));
	CHECK(!link_code_typed("48a1", p1, sizeof p1));
	CHECK(!link_code_typed("", p1, sizeof p1));
	CHECK(!link_code_typed(NULL, p1, sizeof p1));
	CHECK(!link_code_typed("4821", p2, 4));
	/* The network's password from the code alone, eight characters at least
	 * as WPA2 wants, and another for every code */
	link_passphrase("4821", p1, sizeof p1);
	link_passphrase("4822", p2, sizeof p2);
	CHECK(!strcmp(p1, "zyperlink4821") && strlen(p1) >= 8 && strcmp(p1, p2));
}

static void digits(void)
{
	char d[13] = { 0 };

	CHECK(link_ip_digits("10.42.1.1", d) && !memcmp(d, "010042001001", 12));
	CHECK(link_ip_digits("192.168.0.255", d) && !memcmp(d, "192168000255", 12));
	CHECK(link_ip_digits("0.0.0.0", d) && !memcmp(d, "000000000000", 12));
	CHECK(!link_ip_digits("256.1.1.1", d));
	CHECK(!link_ip_digits("10.42.1", d));
	CHECK(!link_ip_digits("10.42.1.1.5", d));
	CHECK(!link_ip_digits("10.42.1.1 ", d));
	CHECK(!link_ip_digits("10.42.-1.1", d));
	CHECK(!link_ip_digits("1000.1.1.1", d));
	CHECK(!link_ip_digits("", d));
	CHECK(!link_ip_digits(NULL, d));
	CHECK(link_same_net("10.42.1.23", "10.42.1.1"));
	CHECK(!link_same_net("192.168.1.23", "10.42.1.1"));
	CHECK(!link_same_net("10.42.2.23", "10.42.1.1"));
	CHECK(!link_same_net("", "10.42.1.1"));
}

static void options(void)
{
	char l[16][LINK_LINE_MAX];
	int n;

	n = link_opt_lines(LINK_ROLE_CLIENT, "10.42.1.1", true, true, l, 16);
	CHECK(n == 16);
	CHECK(!strcmp(l[0], "SETOPT\tkey=gambatte_gb_link_network_port\tvalue=56400"));
	CHECK(!strcmp(l[1], "SETOPT\tkey=gambatte_gb_link_network_server_ip_1\tvalue=0"));
	CHECK(!strcmp(l[2], "SETOPT\tkey=gambatte_gb_link_network_server_ip_2\tvalue=1"));
	CHECK(!strcmp(l[5], "SETOPT\tkey=gambatte_gb_link_network_server_ip_5\tvalue=4"));
	CHECK(!strcmp(l[6], "SETOPT\tkey=gambatte_gb_link_network_server_ip_6\tvalue=2"));
	CHECK(!strcmp(l[12], "SETOPT\tkey=gambatte_gb_link_network_server_ip_12\tvalue=1"));
	/* HOLD and GO on, as the other one said it knows them, before the mode */
	CHECK(!strcmp(l[13], "SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled"));
	/* Numbered transfers too, as it reads them */
	CHECK(!strcmp(l[14], "SETOPT\tkey=gambatte_gb_link_numbers\tvalue=enabled"));
	CHECK(!strcmp(l[15], "SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Client"));
	n = link_opt_lines(LINK_ROLE_SERVER, "10.42.1.1", true, true, l, 16);
	CHECK(n == 16 && !strcmp(l[15], "SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Server"));
	/* ...and off for one that did not: its core is never sent HOLD, nor a
	 * numbered transfer */
	n = link_opt_lines(LINK_ROLE_SERVER, "10.42.1.1", false, false, l, 16);
	CHECK(n == 16 && !strcmp(l[13], "SETOPT\tkey=gambatte_gb_link_pause\tvalue=disabled") &&
	      !strcmp(l[14], "SETOPT\tkey=gambatte_gb_link_numbers\tvalue=disabled"));
	n = link_opt_lines(LINK_ROLE_SERVER, "10.42.1.1", true, false, l, 16);
	CHECK(n == 16 && !strcmp(l[13], "SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") &&
	      !strcmp(l[14], "SETOPT\tkey=gambatte_gb_link_numbers\tvalue=disabled"));
	n = link_opt_lines(LINK_ROLE_OFF, NULL, true, true, l, 16);
	CHECK(n == 1 && !strcmp(l[0], "SETOPT\tkey=gambatte_gb_link_mode\tvalue=Not Connected"));
	CHECK(link_opt_lines(LINK_ROLE_CLIENT, "10.42.1", true, true, l, 16) == 0);
	CHECK(link_opt_lines(LINK_ROLE_CLIENT, "10.42.1.1", true, true, l, 15) == 0);
}

static void wire(void)
{
	char buf[256], name[24], game[96], words[32];
	unsigned len;

	len = link_wire(LINK_MSG_HELLO, "Pixel 2 7F2A", "Pokemon\tRed\n", NULL, buf, sizeof buf);
	CHECK(len && !strcmp(buf, "ZLINK1\thello\tPixel 2 7F2A\tPokemon Red "));
	CHECK(link_wire_read(buf, len, name, sizeof name, game, sizeof game, words, sizeof words) == LINK_MSG_HELLO);
	CHECK(!strcmp(name, "Pixel 2 7F2A") && !strcmp(game, "Pokemon Red ") && !strcmp(words, ""));
	len = link_wire(LINK_MSG_BEAT, "Pixel 2 7F2A", NULL, NULL, buf, sizeof buf);
	CHECK(link_wire_read(buf, len, name, sizeof name, NULL, 0, NULL, 0) == LINK_MSG_BEAT);
	CHECK(link_wire_read("ZLINK1\tbye\tX", 12, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_BYE);
	CHECK(link_wire_read("ZLINK2\tbye\tX\t", 13, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_NONE);
	CHECK(link_wire_read("ZLINK1\tjump\tX\t", 14, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_NONE);
	CHECK(link_wire_read("ZLINK1\tbeat", 11, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_NONE);
	CHECK(link_wire_read("ZLINK1\tbe\0t\tX", 13, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_NONE);
	CHECK(link_wire_read("hello", 5, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_NONE);
	CHECK(link_wire(LINK_MSG_NONE, "a", "b", NULL, buf, sizeof buf) == 0);
	CHECK(link_wire(LINK_MSG_BEAT, "a", "b", NULL, buf, 8) == 0);

	/* What a link knows, the fifth field of a hello and a welcome, its tabs
	 * flattened as the game's are */
	len = link_wire(LINK_MSG_WELCOME, "R36S 9B4F", "Double Dragon II", "pause", buf, sizeof buf);
	CHECK(len && !strcmp(buf, "ZLINK1\twelcome\tR36S 9B4F\tDouble Dragon II\tpause"));
	CHECK(link_wire_read(buf, len, name, sizeof name, game, sizeof game, words, sizeof words) == LINK_MSG_WELCOME);
	CHECK(!strcmp(game, "Double Dragon II") && !strcmp(words, "pause"));
	CHECK(link_wire(LINK_MSG_HELLO, "a", "b", "pause\tx", buf, sizeof buf) &&
	      !strcmp(buf, "ZLINK1\thello\ta\tb\tpause x"));
	/* An older launcher's reader (four fields: the game up to its tab, the
	 * rest never looked at) reads a new hello's game whole */
	{
		char old[256], *f[4], *p;
		int nf = 0;

		len = link_wire(LINK_MSG_HELLO, "Pixel 2 7F2A", "Tetris", "pause", old, sizeof old);
		for (p = old; nf < 4; ) {
			f[nf++] = p;
			p = strchr(p, '\t');
			if (!p) break;
			*p++ = '\0';
		}
		CHECK(nf == 4 && !strcmp(f[1], "hello") && !strcmp(f[3], "Tetris"));
	}
	/* A sixth field one day is not read into the fifth */
	CHECK(link_wire_read("ZLINK1\thello\tX\tY\tpause\tmore", 27, NULL, 0, NULL, 0, words, sizeof words) ==
	      LINK_MSG_HELLO && !strcmp(words, "pause"));
	CHECK(link_word("pause", "pause") && link_word("x pause", "pause") && link_word("pause x", "pause"));
	CHECK(!link_word("", "pause") && !link_word(NULL, "pause") && !link_word("pauses", "pause") &&
	      !link_word("xpause", "pause") && !link_word("pause", ""));
	/* This one's words, each read whole */
	CHECK(!strcmp(LINK_FEATURES, "pause numbers"));
	CHECK(link_word(LINK_FEATURES, LINK_FEATURE_PAUSE) && link_word(LINK_FEATURES, LINK_FEATURE_NUMBERS));
	CHECK(!link_word("pause", LINK_FEATURE_NUMBERS));
}

/* ---- each side ------------------------------------------------------------- */

static void host_side(void)
{
	char pass[16];

	link_stop();
	reset_log();
	g_hs = HOTSPOT_STARTING;
	/* The code is the kernel's random, new each time it hosts under the
	 * same name, never one the name makes (the security review's finding:
	 * the first one was made from the name, so anyone could) */
	g_codes = 0;
	CHECK(link_host("Tetris"));
	CHECK(at("hotspot Retronos-Link-Pixel 2 7F2A zyperlink4821") == 0);
	CHECK(!strcmp(link_code(), "4821"));
	link_stop();
	CHECK(!strcmp(link_code(), ""));
	reset_log();
	CHECK(link_host("Tetris"));
	CHECK(at("hotspot Retronos-Link-Pixel 2 7F2A zyperlink0093") == 0);
	snprintf(pass, sizeof pass, "%s", link_code());
	CHECK(!strcmp(pass, "0093"));
	/* The radio is the link's while it hosts: nothing else listens there */
	CHECK(link_holds_radio());
	CHECK(link_state_now() == LINK_HOST_STARTING);
	/* Nothing listens before the network is up */
	run(500);
	CHECK(logged("udp ") == 0);
	g_hs = HOTSPOT_UP;
	run(100);
	/* The beat's socket on the link's own address and port alone, never on
	 * every address of the handheld */
	CHECK(at("udp 10.42.1.1 56399") >= 0);
	CHECK(logged("udp * ") == 0);
	CHECK(link_state_now() == LINK_HOST_WAITING);
	/* Nothing to Diatom until the other one says hello */
	run(2000);
	CHECK(logged("resident") == 0);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", "10.42.1.23");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(logged("resident SETOPT") == 16);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Server") >= 0);
	/* Its hello said "pause": this core says HOLD and GO, and the welcome
	 * says this one knows them too */
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") >= 0);
	CHECK(link_pauses_both());
	/* ...and "numbers": its transfers numbered */
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=enabled") >= 0);
	CHECK(at("send 10.42.1.23:56399 ZLINK1\twelcome\tPixel 2 7F2A\tTetris\tpause numbers") >= 0);
	CHECK(at("notice linked Pixel 2 0C11") >= 0);
	CHECK(!strcmp(link_peer_name(), "Pixel 2 0C11"));
	/* A beat every half second to the joiner, and beats keep it linked */
	reset_log();
	run(5000);
	arrive(LINK_MSG_BEAT, "Pixel 2 0C11", "", "10.42.1.23");
	run(5000);
	CHECK(logged("send 10.42.1.23:56399 ZLINK1\tbeat") >= 18);
	CHECK(link_state_now() == LINK_LINKED);
	/* A third handheld's hello: taken. The joiner's again: welcome again */
	reset_log();
	arrive(LINK_MSG_HELLO, "Pixel 2 9999", "", "10.42.1.40");
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "", "10.42.1.23");
	run(100);
	CHECK(at("send 10.42.1.40:56399 ZLINK1\tbusy\tPixel 2 7F2A\tTetris") >= 0);
	CHECK(at("send 10.42.1.23:56399 ZLINK1\twelcome\tPixel 2 7F2A\tTetris\tpause numbers") >= 0);
	CHECK(logged("resident") == 0 && logged("cut") == 0);
	/* A beat from a stranger keeps nothing alive: six seconds with no
	 * beat from the joiner is a lost link, said once, and its socket cut:
	 * a core waiting in its read on the joiner is let go now, as it has no
	 * wait of its own. The core's link stays on: off, the game read 0xFF
	 * from the joiner gone; on, the core holds its game at the link's end
	 * and the player chooses what next (link_lost_ask) */
	reset_log();
	run(3000);
	arrive(LINK_MSG_BEAT, "Pixel 2 9999", "", "10.42.1.40");
	run(3100);
	CHECK(link_state_now() == LINK_LOST);
	CHECK(logged("resident") == 0);
	CHECK(logged("notice lost Pixel 2 0C11") == 1);
	CHECK(logged("cut") == 1 && at("cut server 10.42.1.23") >= 0);
	CHECK(!link_pauses_both());
	run(3000);
	CHECK(logged("notice") == 1 && logged("cut") == 1);
	CHECK(logged("resident") == 0);
	/* The stop (Keep Playing, or the game's end): the hotspot down, and
	 * the core's link off now, a Game Boy with no cable */
	reset_log();
	link_stop();
	CHECK(at("hotspot stop") >= 0);
	CHECK(logged("resident") == 1 && at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Not Connected") >= 0);
	CHECK(link_state_now() == LINK_OFF);
	/* A second stop does nothing */
	reset_log();
	link_stop();
	CHECK(g_nlog == 0);
}

static void host_failures(void)
{
	/* No randomness, no code: no network made */
	link_stop();
	reset_log();
	g_code_ok = false;
	CHECK(!link_host("Tetris"));
	CHECK(link_failure_now() == LINK_FAIL_NETWORK && logged("hotspot ") == 0);
	g_code_ok = true;
	link_stop();
	reset_log();
	g_hotspot_ok = false;
	CHECK(!link_host("Tetris"));
	CHECK(link_state_now() == LINK_FAILED && link_failure_now() == LINK_FAIL_NETWORK);
	link_stop();
	CHECK(at("hotspot stop") >= 0);
	g_hotspot_ok = true;

	g_hs = HOTSPOT_STARTING;
	link_host("Tetris");
	g_hs = HOTSPOT_FAILED;
	run(100);
	CHECK(link_failure_now() == LINK_FAIL_NETWORK);
	link_stop();

	/* Diatom refusing the options: failed, and nothing linked said */
	g_hs = HOTSPOT_UP;
	link_host("Tetris");
	run(100);
	g_resident_ok = false;
	reset_log();
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "", "10.42.1.23");
	run(100);
	CHECK(link_failure_now() == LINK_FAIL_GAME);
	CHECK(logged("notice") == 0 && logged("send") == 0);
	g_resident_ok = true;
	link_stop();

	/* The hotspot going away while linked is a lost link */
	link_host("Tetris");
	run(100);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "", "10.42.1.23");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	g_hs = HOTSPOT_FAILED;
	run(100);
	CHECK(link_state_now() == LINK_LOST);
	link_stop();
	g_hs = HOTSPOT_UP;
}

static void join_side(void)
{
	/* A Pixel 2 and a Brick hosting, File Transfer's, a home's, this
	 * handheld's own network */
	static const char *seen[] = { "Home", "Retronos-Link-Pixel 2 0C11", "Retronos-7F2A", "Retronos-Link-Pixel 2 0C11",
	                              "Retronos-Link-Pixel 2 7F2A", "Retronos-Link-Brick BEEF" };
	char want[96], pass[16];
	int i;

	link_stop();
	reset_log();
	for (i = 0; i < 6; i++) g_scan[i] = seen[i];
	g_nscan = 6;
	g_scan_state = 0;
	CHECK(link_join_look("Tetris DX"));
	CHECK(link_state_now() == LINK_JOIN_LOOKING && !link_scanned());
	run(300);
	CHECK(link_host_count() == 0);
	g_scan_state = 1;
	run(100);
	/* The links' networks once each, not File Transfer's, not a home's,
	 * not this handheld's own */
	CHECK(link_scanned());
	CHECK(link_host_count() == 2);
	CHECK(!strcmp(link_host_name(0), "Pixel 2 0C11"));
	CHECK(!strcmp(link_host_name(1), "Brick BEEF"));
	/* Scanned again while it is looked at */
	reset_log();
	run(3100);
	CHECK(logged("scan") >= 1);
	CHECK(!link_join_pick(5, "7310"));
	CHECK(link_holds_radio());
	/* The code as the player typed it, as the host made it */
	CHECK(link_join_pick(0, "73 10"));
	snprintf(pass, sizeof pass, "%s", "zyperlink7310");
	snprintf(want, sizeof want, "join Retronos-Link-Pixel 2 0C11 %s", pass);
	CHECK(at(want) >= 0);
	CHECK(link_state_now() == LINK_JOIN_JOINING && !strcmp(link_joining_name(), "Pixel 2 0C11"));
	/* No hello before an address, nor with the last network's still on */
	g_join = 0;
	reset_log();
	run(2000);
	g_join = 1;
	g_join_addr = "192.168.1.40";
	run(500);
	CHECK(logged("send") == 0);
	CHECK(link_state_now() == LINK_JOIN_JOINING);
	g_join_addr = "10.42.1.23";
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	/* The joiner's socket where the host's welcome and beats go: the
	 * hello's address, on 56399 (an ephemeral port heard nothing) */
	CHECK(at("udp 10.42.1.23 56399") >= 0 && logged("udp * ") == 0);
	CHECK(at("send 10.42.1.1:56399 ZLINK1\thello\tPixel 2 7F2A\tTetris DX\tpause numbers") >= 0);
	/* Hello again every half second until the host answers */
	run(1000);
	CHECK(logged("send 10.42.1.1:56399 ZLINK1\thello") >= 3);
	CHECK(logged("resident") == 0);
	/* An answer from anyone but the host asked is not the host's: another
	 * device on its network cannot take the link, nor turn it away */
	arrive(LINK_MSG_WELCOME, "Pixel 2 6666", "Tetris DX", "10.42.1.66");
	arrive(LINK_MSG_BUSY, "Pixel 2 6666", "Tetris DX", "10.42.1.66");
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING && logged("resident") == 0);
	CHECK(!strcmp(link_peer_name(), "Pixel 2 0C11"));
	arrive(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris DX", "10.42.1.1");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(!strcmp(link_peer_name(), "Pixel 2 0C11"));
	/* Linked, a bye from a third address ends nothing */
	arrive(LINK_MSG_BYE, "Pixel 2 6666", "", "10.42.1.66");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(logged("resident SETOPT") == 16);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_network_server_ip_2\tvalue=1") >= 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") >= 0 && link_pauses_both());
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Client") >= 0);
	CHECK(logged("notice linked Pixel 2 0C11") == 1);
	/* Beats carry no words */
	reset_log();
	run(1000);
	CHECK(logged("send 10.42.1.1:56399 ZLINK1\tbeat") >= 2 && logged("send 10.42.1.1:56399 ZLINK1\tbeat\tPixel 2 7F2A\tTetris DX\t") == 0);
	/* The host's bye: it left, said once, and cut, the core's link on
	 * (the core holds its game) until the stop turns it off */
	reset_log();
	arrive(LINK_MSG_BYE, "Pixel 2 0C11", "", "10.42.1.1");
	run(100);
	CHECK(link_state_now() == LINK_LOST);
	CHECK(logged("notice left Pixel 2 0C11") == 1);
	CHECK(logged("resident") == 0);
	CHECK(logged("cut") == 1 && at("cut client 10.42.1.1") >= 0);
	reset_log();
	link_stop();
	CHECK(at("join end") >= 0 && logged("hotspot") == 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Not Connected") >= 0);
}

static void join_failures(void)
{
	link_stop();
	g_scan_ok = false;
	CHECK(!link_join_look("Tetris"));
	CHECK(link_failure_now() == LINK_FAIL_NETWORK);
	link_stop();
	g_scan_ok = true;

	/* A scan alone owes the radio back as it was too */
	g_scan_state = 1;
	link_join_look("Tetris");
	run(100);
	reset_log();
	link_stop();
	CHECK(at("join end") >= 0);

	/* What was typed is no code: nothing joined */
	g_scan_state = 1;
	link_join_look("Tetris");
	run(100);
	reset_log();
	CHECK(!link_join_pick(0, "731"));
	CHECK(link_failure_now() == LINK_FAIL_CODE);
	CHECK(logged("join ") == 0);
	link_stop();

	/* A wrong code joins nothing: the host's network turns it down, no
	 * hello goes out, nothing goes to Diatom, and it fails as a join */
	link_join_look("Tetris");
	run(100);
	reset_log();
	link_join_pick(0, "1234");
	g_join = 1;
	run(30000);
	CHECK(link_failure_now() == LINK_FAIL_JOIN);
	CHECK(logged("send") == 0 && logged("resident") == 0 && logged("udp ") == 0);
	reset_log();
	link_stop();
	CHECK(at("join end") >= 0);

	/* The network never joins */
	link_join_look("Tetris");
	run(100);
	link_join_pick(0, "7310");
	g_join = 0;
	run(30000);
	CHECK(link_failure_now() == LINK_FAIL_JOIN);
	reset_log();
	link_stop();
	CHECK(at("join end") >= 0);

	/* On it, and nobody answers in ten seconds */
	link_join_look("Tetris");
	run(100);
	link_join_pick(0, "7310");
	g_join = 1;
	run(9500);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	run(700);
	CHECK(link_failure_now() == LINK_FAIL_ANSWER);
	link_stop();

	/* The host is linked with another */
	link_join_look("Tetris");
	run(100);
	link_join_pick(0, "7310");
	run(100);
	reset_log();
	arrive(LINK_MSG_BUSY, "Pixel 2 0C11", "", "10.42.1.1");
	run(100);
	CHECK(link_failure_now() == LINK_FAIL_BUSY);
	CHECK(logged("resident") == 0);
	link_stop();
}

/* The game's end: quiet, and nothing to Diatom, whose game is gone; the
 * stop still says bye and takes the network down */
static void game_end_is_quiet(void)
{
	link_stop();
	g_hs = HOTSPOT_UP;
	link_host("Tetris");
	run(100);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "", "10.42.1.23");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	reset_log();
	link_game_over();
	run(10000);
	CHECK(g_nlog == 0);
	link_stop();
	CHECK(logged("send 10.42.1.23:56399 ZLINK1\tbye") == 2);
	CHECK(logged("resident") == 0);
	CHECK(at("hotspot stop") >= 0);
	/* And the radio is the launcher's again */
	CHECK(!link_holds_radio());
}

/* A handheld on an older ZyperOS (1.1.0, 1.1.1-rc.9): its hello and its
 * welcome say no words, and it reads only four fields. It is linked as
 * before, with this one's core told to send no HOLD and no numbered
 * transfer (its own would read either as a game's), said in the log: the
 * old behavior, no refusal. */
static void old_peer(void)
{
	/* Hosting for one */
	link_stop();
	g_hs = HOTSPOT_UP;
	link_host("Tetris");
	run(100);
	reset_log();
	arrive_w(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", NULL, "10.42.1.23");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(logged("resident SETOPT") == 16);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=disabled") >= 0);
	CHECK(logged("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") == 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=disabled") >= 0);
	CHECK(logged("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=enabled") == 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Server") >= 0);
	CHECK(!link_pauses_both());
	CHECK(logged("notice linked Pixel 2 0C11") == 1);
	link_stop();
	/* Joining one: its welcome says nothing */
	g_join = 1;
	g_scan_state = 1;
	g_scan[0] = "Retronos-Link-Pixel 2 0C11";
	g_nscan = 1;
	link_join_look("Tetris");
	run(100);
	CHECK(link_join_pick(0, "7310"));
	run(100);
	reset_log();
	arrive_w(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris", NULL, "10.42.1.1");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=disabled") >= 0);
	CHECK(logged("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") == 0);
	CHECK(!link_pauses_both());
	link_stop();
	g_join = 0;
	g_scan_state = 0;
	g_nscan = 0;
	/* A new one after an old one: the words are each link's own */
	link_host("Tetris");
	run(100);
	reset_log();
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", "10.42.1.23");
	run(100);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") >= 0 && link_pauses_both());
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=enabled") >= 0);
	link_stop();
	/* One whose words are "pause" alone (its core says HOLD and GO, and
	 * reads no numbers): paused both, its transfers plain */
	link_host("Tetris");
	run(100);
	reset_log();
	arrive_w(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", LINK_FEATURE_PAUSE, "10.42.1.23");
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_pause\tvalue=enabled") >= 0 && link_pauses_both());
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=disabled") >= 0);
	CHECK(logged("resident SETOPT\tkey=gambatte_gb_link_numbers\tvalue=enabled") == 0);
	link_stop();
}

/* The USB-C cable: no code, no hotspot, no scan; the host's gadget and the
 * beat on its own cable address alone (link_use_cable_self: each unit's,
 * src/cableid.h), the joiner's port the host, its lease on the host's
 * network and the host as the other end of it, then the same hello and
 * options as over Wi-Fi */
static void cable(void)
{
	/* Which a start takes: the adapter holds the port, so it is the Wi-Fi */
	CHECK(link_medium_of(true, true) == LINK_WIFI);
	CHECK(link_medium_of(true, false) == LINK_WIFI);
	CHECK(link_medium_of(false, true) == LINK_CABLE);
	CHECK(link_medium_of(false, false) == LINK_NONE);

	/* Which end of the cable this is: the port that wants to give power, or
	 * gives it, joins; the one fed by the other's port hosts; a Pixel 2 that
	 * waits for power sees nothing (2026-11-29: two Pixel 2s, one cable) */
	CHECK(link_cable_side(true, false, false) == LINK_SIDE_GIVES);
	CHECK(link_cable_side(false, true, false) == LINK_SIDE_GIVES);
	CHECK(link_cable_side(true, true, true) == LINK_SIDE_GIVES);
	CHECK(link_cable_side(false, false, true) == LINK_SIDE_TAKES);
	CHECK(link_cable_side(false, false, false) == LINK_SIDE_NONE);
	CHECK(link_cable_choice_ok(LINK_SIDE_GIVES, false) && !link_cable_choice_ok(LINK_SIDE_GIVES, true));
	CHECK(link_cable_choice_ok(LINK_SIDE_TAKES, true) && !link_cable_choice_ok(LINK_SIDE_TAKES, false));
	CHECK(!link_cable_choice_ok(LINK_SIDE_NONE, true) && !link_cable_choice_ok(LINK_SIDE_NONE, false));

	/* Host */
	link_stop();
	reset_log();
	g_codes = 0;
	CHECK(link_host_cable("Tetris"));
	CHECK(at("cable gadget") == 0);
	CHECK(at("udp " HOST_A " 56399") >= 0 && logged("udp * ") == 0);
	CHECK(logged("hotspot") == 0 && g_codes == 0 && !strcmp(link_code(), ""));
	CHECK(link_state_now() == LINK_HOST_WAITING && link_medium_now() == LINK_CABLE);
	CHECK(!link_holds_radio());
	run(2000);
	CHECK(logged("resident") == 0);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", LEASE_A);
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Server") >= 0);
	CHECK(at("send " LEASE_A ":56399 ZLINK1\twelcome\tPixel 2 7F2A\tTetris\tpause numbers") >= 0);
	/* No hotspot to lose on the cable: only the beat says it is lost */
	g_hs = HOTSPOT_FAILED;
	run(1000);
	CHECK(link_state_now() == LINK_LINKED);
	g_hs = HOTSPOT_UP;
	run(6000);
	CHECK(link_state_now() == LINK_LOST);
	reset_log();
	link_stop();
	CHECK(at("cable gadget off") >= 0 && logged("hotspot") == 0 && logged("join end") == 0);
	CHECK(link_medium_now() == LINK_NONE);

	/* The cable out, read on the host's end: the link lost on the next
	 * tick, not six seconds of no beat later, its socket cut and the
	 * core's link left on (the core holds its game), one notice
	 * (2026-12-03: two cables pulled, each core held in its read for ten
	 * seconds) */
	reset_log();
	CHECK(link_host_cable("Tetris"));
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", LEASE_A);
	run(100);
	CHECK(link_state_now() == LINK_LINKED && logged("cable out") == 0);
	reset_log();
	g_cable_gone = true;
	run(100);
	CHECK(link_state_now() == LINK_LOST);
	CHECK(at("cable out host") == 0);
	CHECK(logged("resident") == 0);
	CHECK(at("cut server " LEASE_A) > 0);
	CHECK(logged("notice lost Pixel 2 0C11") == 1);
	run(1000);
	CHECK(logged("notice") == 1 && logged("cut") == 1);
	g_cable_gone = false;
	link_stop();
	/* ...and a cut the kernel would not make is the link lost all the same */
	CHECK(link_host_cable("Tetris"));
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", LEASE_A);
	run(100);
	reset_log();
	g_cut_result = -1;
	g_cable_gone = true;
	run(100);
	CHECK(link_state_now() == LINK_LOST && logged("cut") == 1 && logged("notice lost") == 1);
	g_cut_result = 1;
	g_cable_gone = false;
	link_stop();
	/* The cable is never asked about over Wi-Fi, nor before a link */
	reset_log();
	g_cable_gone = true;
	link_host("Tetris");
	run(100);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", "10.42.1.23");
	run(1000);
	CHECK(link_state_now() == LINK_LINKED && logged("cable out") == 0);
	link_stop();
	CHECK(link_host_cable("Tetris"));
	run(1000);
	CHECK(link_state_now() == LINK_HOST_WAITING && logged("cable out") == 0);
	link_stop();
	g_cable_gone = false;

	/* Host on a gadget whose address comes after the bind (a release image
	 * that never bound it since its start has no usb0 before): the beat's
	 * socket tried again while it waits, and the hello heard once it is */
	reset_log();
	g_udp_fails = 3;
	CHECK(link_host_cable("Tetris"));
	CHECK(at("no udp " HOST_A " 56399") >= 0);
	CHECK(link_state_now() == LINK_HOST_WAITING && link_failure_now() == LINK_FAIL_NONE);
	run(2000);
	CHECK(logged("no udp " HOST_A " 56399") == 3 && at("udp " HOST_A " 56399") >= 0);
	CHECK(logged("udp ") == 1);
	arrive(LINK_MSG_HELLO, "Pixel 2 0C11", "Tetris", LEASE_A);
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	link_stop();
	/* ...and the cable said to have failed when it never comes */
	reset_log();
	g_udp_fails = 1000;
	CHECK(link_host_cable("Tetris"));
	run(9000);
	CHECK(link_state_now() == LINK_HOST_WAITING);
	run(1500);
	CHECK(link_failure_now() == LINK_FAIL_CABLE);
	g_udp_fails = 0;
	link_stop();
	/* Another unit hosts on its own address, never one fixed for all; and
	 * a handheld with none of its own cannot host on the cable */
	link_use_cable_self(HOST_B);
	reset_log();
	CHECK(link_host_cable("Tetris"));
	CHECK(at("udp " HOST_B " 56399") >= 0 && logged("udp * ") == 0 && logged("udp " HOST_A) == 0);
	link_stop();
	link_use_cable_self(NULL);
	reset_log();
	CHECK(!link_host_cable("Tetris") && link_failure_now() == LINK_FAIL_CABLE);
	CHECK(logged("cable gadget") == 0 && logged("udp ") == 0);
	link_stop();
	link_use_cable_self(HOST_A);

	/* Join */
	reset_log();
	g_cable_net = 0;
	CHECK(link_join_cable("Tetris DX"));
	CHECK(at("cable port host") == 0 && logged("scan") == 0 && logged("join ") == 0);
	CHECK(link_state_now() == LINK_JOIN_JOINING && link_medium_now() == LINK_CABLE);
	run(2000);
	CHECK(logged("send") == 0);
	/* An address with no other end on the cable (no /30: the interface
	 * names no host), or not on the host's network, is none yet */
	g_cable_net = 1;
	g_cable_addr = "192.168.1.9";
	g_cable_host = "";
	run(500);
	CHECK(logged("send") == 0 && link_state_now() == LINK_JOIN_JOINING);
	g_cable_host = HOST_A;
	run(500);
	CHECK(logged("send") == 0 && link_state_now() == LINK_JOIN_JOINING);
	g_cable_addr = LEASE_A;
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	CHECK(at("send " HOST_A ":56399 ZLINK1\thello\tPixel 2 7F2A\tTetris DX\tpause numbers") >= 0);
	CHECK(at("udp " LEASE_A " 56399") >= 0 && logged("udp * ") == 0);
	arrive(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris", HOST_A);
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	/* The client's address is the cable host's, 10.42.99.45 as Gambatte's
	 * twelve digits (010 042 099 045) */
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_network_server_ip_6\tvalue=2") >= 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_network_server_ip_8\tvalue=9") >= 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_network_server_ip_11\tvalue=4") >= 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_network_server_ip_12\tvalue=5") >= 0);
	CHECK(at("resident SETOPT\tkey=gambatte_gb_link_mode\tvalue=Network Client") >= 0);
	/* The cable out on the joiner's end: lost at once, and cut, the
	 * core's link left on */
	reset_log();
	g_cable_gone = true;
	run(100);
	CHECK(link_state_now() == LINK_LOST && at("cable out joiner") == 0 && logged("cut") == 1 &&
	      at("cut client " HOST_A) >= 0 && logged("resident") == 0);
	CHECK(logged("notice lost Pixel 2 0C11") == 1);
	g_cable_gone = false;
	reset_log();
	link_stop();
	CHECK(at("cable port end") >= 0 && logged("cable gadget off") == 0);

	/* Another unit's cable: the host its lease names, learned again at each
	 * join, never the last one's nor one fixed for all */
	g_cable_addr = LEASE_B;
	g_cable_host = HOST_B;
	reset_log();
	CHECK(link_join_cable("Tetris DX"));
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	CHECK(at("send " HOST_B ":56399 ZLINK1\thello\tPixel 2 7F2A\tTetris DX\tpause numbers") >= 0);
	CHECK(logged("send " HOST_A) == 0);
	arrive(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris", HOST_A);
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	arrive(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris", HOST_B);
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	link_stop();
	/* Desk mode's stand-in host (link_use_cable_host) over the lease's, and
	 * NULL the lease's again */
	link_use_cable_host("127.0.0.1");
	g_cable_addr = "127.0.0.1";
	reset_log();
	CHECK(link_join_cable("Tetris DX"));
	run(100);
	CHECK(logged("send 127.0.0.1:56399 ZLINK1\thello\t") >= 1 && logged("send " HOST_B) == 0);
	link_stop();
	link_use_cable_host(NULL);
	g_cable_addr = LEASE_A;
	g_cable_host = HOST_A;

	/* Join first, as it must be on two Pixel 2s: no limit on the wait for
	 * the other one's Host while the port gives power, and on the cable the
	 * address can come before the Host (Developer Mode binds the gadget once
	 * fed): hellos until the welcome, past the Wi-Fi's ten seconds */
	g_cable_net = 0;
	CHECK(link_join_cable("Tetris DX"));
	run(60000);
	CHECK(link_state_now() == LINK_JOIN_JOINING && link_failure_now() == LINK_FAIL_NONE);
	g_cable_net = 1;
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	g_nout = 0;
	run(30000);
	CHECK(link_state_now() == LINK_JOIN_ASKING && g_nout >= 55);
	CHECK(!strcmp(g_out_to, HOST_A ":56399") && !strncmp(g_out, "ZLINK1\thello\t", 13));
	arrive(LINK_MSG_WELCOME, "Pixel 2 0C11", "Tetris", HOST_A);
	run(100);
	CHECK(link_state_now() == LINK_LINKED);
	link_stop();
	/* The cable out (the port gives no power any more) ends either wait */
	g_cable_net = 0;
	link_join_cable("Tetris");
	run(1000);
	g_cable_net = -1;
	run(100);
	CHECK(link_failure_now() == LINK_FAIL_CABLE);
	link_stop();
	g_cable_net = 1;
	link_join_cable("Tetris");
	run(100);
	CHECK(link_state_now() == LINK_JOIN_ASKING);
	g_cable_net = -1;
	run(100);
	CHECK(link_failure_now() == LINK_FAIL_CABLE);
	link_stop();

	/* Failures: the port may not be the host (the other end gives power:
	 * both chose Join), the gadget will not bind, no network on the cable */
	g_cable_host_ok = false;
	CHECK(!link_join_cable("Tetris"));
	CHECK(link_failure_now() == LINK_FAIL_CABLE);
	reset_log();
	link_stop();
	CHECK(at("cable port end") >= 0);
	g_cable_host_ok = true;
	g_cable_up_ok = false;
	CHECK(!link_host_cable("Tetris"));
	CHECK(link_failure_now() == LINK_FAIL_CABLE);
	link_stop();
	g_cable_up_ok = true;
	g_cable_net = 0;
	/* (Over Wi-Fi the join keeps its limit and the host its ten seconds
	 * to answer: join_failures) */
	/* And the Wi-Fi's addresses again after the cable */
	g_hs = HOTSPOT_UP;
	reset_log();
	link_host("Tetris");
	run(100);
	CHECK(at("udp 10.42.1.1 56399") >= 0);
	link_stop();
}

/* src/linknet.c's socket on the loopback: one sends, the other hears it and
 * whom from, and nothing waiting is 0, at once */
static void real_socket(void)
{
	int a = linknet_open("127.0.0.1", 0), b = linknet_open("127.0.0.1", 56398), i, got = 0;
	char buf[64], from[16];

	CHECK(a >= 0 && b >= 0);
	CHECK(linknet_recv(b, buf, sizeof buf, from, sizeof from) == 0);
	CHECK(linknet_send(a, "127.0.0.1", 56398, "ZLINK1\tbeat\tX\t", 14));
	CHECK(!linknet_send(a, "not an address", 56398, "x", 1));
	for (i = 0; i < 100 && !got; i++) {
		got = linknet_recv(b, buf, sizeof buf, from, sizeof from);
		if (!got) { struct timespec ts = { 0, 1000000 }; nanosleep(&ts, NULL); }
	}
	CHECK(got == 14 && !memcmp(buf, "ZLINK1\tbeat\tX\t", 14) && !strcmp(from, "127.0.0.1"));
	CHECK(link_wire_read(buf, (unsigned)got, NULL, 0, NULL, 0, NULL, 0) == LINK_MSG_BEAT);
	CHECK(linknet_open("10.42.1.999", 0) < 0);
	/* The real codes: four digits each, and every first digit about as
	 * often as the others (each 10% of 20000 draws, within 1.5%) */
	{
		int first[10] = { 0 }, k, d, same = 0;
		char c[8], last[8] = "";

		for (k = 0; k < 20000; k++) {
			CHECK(linknet_code(c, sizeof c));
			CHECK(strlen(c) == 4 && strspn(c, "0123456789") == 4);
			first[c[0] - '0']++;
			if (!strcmp(c, last)) same++;
			snprintf(last, sizeof last, "%s", c);
		}
		for (d = 0; d < 10; d++) CHECK(first[d] > 1700 && first[d] < 2300);
		CHECK(same < 20);
		CHECK(!linknet_code(c, 4));
	}
	linknet_close(a);
	linknet_close(b);
}

int main(void)
{
	/* link.c's lines are the launcher's log; the check says only what failed */
	if (!freopen("/dev/null", "w", stderr)) return 1;
	link_use_model("Pixel 2");
	link_use(&FAKE, "00:c0:ca:b1:7f:2a");
	link_use_cable_self(HOST_A);
	CHECK(!strcmp(link_self_name(), "Pixel 2 7F2A"));
	offered();
	names();
	digits();
	options();
	wire();
	host_side();
	host_failures();
	join_side();
	join_failures();
	game_end_is_quiet();
	old_peer();
	cable();
	real_socket();
	if (fails) { printf("link: %d failed\n", fails); return 1; }
	printf("link: ok\n");
	return 0;
}
