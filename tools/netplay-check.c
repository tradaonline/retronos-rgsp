/* SPDX-License-Identifier: GPL-3.0-only */
/* Host unit tests for src/netplay.c and src/linknet.c's broadcast socket. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../src/hotspot.h"
#include "../src/linknet.h"
#include "../src/netplay.h"

static int g_fails;
#define CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
		g_fails++; \
	} \
} while (0)

/* ---- fake ops ------------------------------------------------------------- */

static unsigned g_clock;
static char     g_last_cmd[256];
static int      g_cmd_count;
static int      g_poll_count;
static char     g_lan_ip[NETPLAY_ADDR_MAX];
static int      g_hs_state;
static bool     g_hs_start_ok = true;
static int      g_hs_stops;
static char     g_hs_ssid[NETPLAY_SSID_MAX];
static char     g_hs_pass[32];
static char     g_scan_ssids[8][NETPLAY_SSID_MAX];
static int      g_scan_n;
static int      g_scan_poll_rc;
static bool     g_join_ok = true;
static int      g_join_poll_rc;
static char     g_join_ip[NETPLAY_ADDR_MAX];
static int      g_join_ends;
static char     g_join_ssid[NETPLAY_SSID_MAX];
static char     g_join_pass[32];
static int      g_udp_open_rc = 42;
static int      g_udp_closed;
static char     g_sent_buf[256];
static unsigned g_sent_len;
static char     g_sent_addr[32];
static int      g_sent_port;
static int      g_send_count;
static char     g_rx_buf[4][256];
static unsigned g_rx_len[4];
static char     g_rx_from[4][32];
static int      g_rx_head, g_rx_tail;
static int      g_notices;
static netplay_news g_last_news;
static int      g_last_player;

static void reset_fakes(void)
{
	g_clock = 1000;
	g_last_cmd[0] = '\0';
	g_cmd_count = 0;
	g_poll_count = 0;
	g_lan_ip[0] = '\0';
	g_hs_state = HOTSPOT_STARTING;
	g_hs_start_ok = true;
	g_hs_stops = 0;
	g_hs_ssid[0] = g_hs_pass[0] = '\0';
	g_scan_n = 0;
	g_scan_poll_rc = 0;
	g_join_ok = true;
	g_join_poll_rc = 0;
	g_join_ip[0] = '\0';
	g_join_ends = 0;
	g_join_ssid[0] = g_join_pass[0] = '\0';
	g_udp_open_rc = 42;
	g_udp_closed = 0;
	g_sent_buf[0] = g_sent_addr[0] = '\0';
	g_sent_len = 0;
	g_sent_port = 0;
	g_send_count = 0;
	g_rx_head = g_rx_tail = 0;
	g_notices = 0;
	g_last_news = NETPLAY_NEWS_LINKED;
	g_last_player = 0;
}

static bool f_resident(const char *line)
{
	snprintf(g_last_cmd, sizeof g_last_cmd, "%s", line);
	g_cmd_count++;
	return true;
}
static void f_poll_diatom(void) { g_poll_count++; }
static bool f_code(char *out, unsigned n)
{
	if (n < 5) return false;
	snprintf(out, n, "4821");
	return true;
}
static bool f_lan_ip(char *out, unsigned n)
{
	if (!g_lan_ip[0]) return false;
	snprintf(out, n, "%s", g_lan_ip);
	return true;
}
static bool f_hs_start(const char *ssid, const char *pass)
{
	if (!g_hs_start_ok) return false;
	snprintf(g_hs_ssid, sizeof g_hs_ssid, "%s", ssid);
	snprintf(g_hs_pass, sizeof g_hs_pass, "%s", pass);
	return true;
}
static int  f_hs_poll(void) { return g_hs_state; }
static void f_hs_stop(void) { g_hs_stops++; }
static bool f_scan_start(void) { return true; }
static int  f_scan_poll(void) { return g_scan_poll_rc; }
static int  f_scan_take(char ssids[][NETPLAY_SSID_MAX], int max)
{
	int i;

	for (i = 0; i < g_scan_n && i < max; i++) {
		size_t sl = strnlen(g_scan_ssids[i], NETPLAY_SSID_MAX - 1);

		memcpy(ssids[i], g_scan_ssids[i], sl);
		ssids[i][sl] = '\0';
	}
	return i;
}
static bool f_join_start(const char *ssid, const char *pass)
{
	if (!g_join_ok) return false;
	snprintf(g_join_ssid, sizeof g_join_ssid, "%s", ssid);
	snprintf(g_join_pass, sizeof g_join_pass, "%s", pass);
	return true;
}
static int f_join_poll(char *addr, unsigned n)
{
	if (g_join_poll_rc > 0) snprintf(addr, n, "%s", g_join_ip);
	return g_join_poll_rc;
}
static void f_join_end(void) { g_join_ends++; }
static int  f_udp_open_bcast(int port) { (void)port; return g_udp_open_rc; }
static bool f_udp_send(int sock, const char *addr, int port, const char *buf, unsigned len)
{
	(void)sock;
	snprintf(g_sent_addr, sizeof g_sent_addr, "%s", addr);
	g_sent_port = port;
	if (len >= sizeof g_sent_buf) len = sizeof g_sent_buf - 1;
	memcpy(g_sent_buf, buf, len);
	g_sent_buf[len] = '\0';
	g_sent_len = len;
	g_send_count++;
	return true;
}
static int f_udp_recv(int sock, char *buf, unsigned n, char *from, unsigned fromn)
{
	unsigned len;

	(void)sock;
	if (g_rx_head == g_rx_tail) return 0;
	len = g_rx_len[g_rx_head];
	if (len > n) len = n;
	memcpy(buf, g_rx_buf[g_rx_head], len);
	if (from && fromn) snprintf(from, fromn, "%s", g_rx_from[g_rx_head]);
	g_rx_head = (g_rx_head + 1) % 4;
	return (int)len;
}
static void     f_udp_close(int sock) { (void)sock; g_udp_closed++; }
static unsigned f_now(void) { return g_clock; }
static void     f_notice(netplay_news what, int player, const char *peer)
{
	(void)peer;
	g_notices++;
	g_last_news = what;
	g_last_player = player;
}

static void push_rx(const char *from, const char *msg, unsigned len)
{
	if (len > sizeof g_rx_buf[0]) len = sizeof g_rx_buf[0];
	memcpy(g_rx_buf[g_rx_tail], msg, len);
	g_rx_len[g_rx_tail] = len;
	snprintf(g_rx_from[g_rx_tail], sizeof g_rx_from[0], "%s", from);
	g_rx_tail = (g_rx_tail + 1) % 4;
}

static const netplay_ops FAKES = {
	f_resident, f_poll_diatom, f_code, f_lan_ip,
	f_hs_start, f_hs_poll, f_hs_stop,
	f_scan_start, f_scan_poll, f_scan_take,
	f_join_start, f_join_poll, f_join_end,
	f_udp_open_bcast, f_udp_send, f_udp_recv, f_udp_close,
	f_now, f_notice,
};

/* ---- tests ---------------------------------------------------------------- */

static void test_pure_helpers(void)
{
	char buf[256], name[NETPLAY_NAME_MAX], core[NETPLAY_CORE_MAX], game[NETPLAY_GAME_MAX];
	char code[8], ssid[NETPLAY_SSID_MAX], pass[32];
	int port = 0;
	unsigned len;

	CHECK(netplay_offered("fceumm", true));
	CHECK(netplay_offered("snes9x2010", true));
	CHECK(netplay_offered("snes9x", true));
	CHECK(netplay_offered("genesis_plus_gx", true));
	CHECK(netplay_offered("picodrive", true));
	CHECK(netplay_offered("mednafen_pce_fast", true));
	CHECK(netplay_offered("mednafen_supergrafx", true));
	CHECK(netplay_offered("fbneo", true));
	CHECK(!netplay_offered("fceumm", false));
	CHECK(!netplay_offered("mgba", true));
	CHECK(!netplay_offered("gambatte", true));
	CHECK(!netplay_offered("ppsspp", true));
	CHECK(!netplay_offered("pcsx_rearmed", true));
	CHECK(!netplay_offered(NULL, true));
	CHECK(!netplay_offered("", true));

	netplay_name("Smart Pro S", "7F2A", name, sizeof name);
	CHECK(!strcmp(name, "Smart Pro S 7F2A"));
	netplay_name("VeryLongHandheldModelName", "ABCD", name, sizeof name);
	netplay_ssid(name, ssid, sizeof ssid);
	CHECK(strlen(ssid) <= 32);

	netplay_name("Smart Pro", "0C11", name, sizeof name);
	netplay_ssid(name, ssid, sizeof ssid);
	CHECK(!strcmp(ssid, "Retronos-NP-Smart Pro 0C11"));
	CHECK(netplay_name_of_ssid(ssid, name, sizeof name));
	CHECK(!strcmp(name, "Smart Pro 0C11"));
	CHECK(!netplay_name_of_ssid("Retronos-Link-Smart Pro 0C11", name, sizeof name));
	CHECK(!netplay_name_of_ssid("Retronos-NP-Smart Pro 0c11", name, sizeof name));
	CHECK(!netplay_name_of_ssid("Retronos-NP-1234", name, sizeof name));

	CHECK(netplay_code_typed("48 21", code, sizeof code) && !strcmp(code, "4821"));
	CHECK(netplay_code_typed("48-21", code, sizeof code) && !strcmp(code, "4821"));
	CHECK(!netplay_code_typed("482", code, sizeof code));
	CHECK(!netplay_code_typed("48a1", code, sizeof code));
	CHECK(!netplay_code_typed("48215", code, sizeof code));

	netplay_passphrase("4821", pass, sizeof pass);
	CHECK(strlen(pass) == 12 && !strcmp(pass, "rnetplay4821"));

	CHECK(netplay_is_hotspot_ip("10.42.1.1"));
	CHECK(netplay_is_hotspot_ip("10.42.1.55"));
	CHECK(!netplay_is_hotspot_ip("192.168.1.26"));
	CHECK(!netplay_is_hotspot_ip("bad"));

	len = netplay_beacon_write("Smart Pro\t1", "fceumm", "Contra\nNES", 56410, buf, sizeof buf);
	CHECK(len > 0);
	CHECK(netplay_beacon_read(buf, len, name, sizeof name, core, sizeof core, game, sizeof game, &port));
	CHECK(!strcmp(name, "Smart Pro 1"));
	CHECK(!strcmp(core, "fceumm"));
	CHECK(!strcmp(game, "Contra NES"));
	CHECK(port == 56410);
	CHECK(!netplay_beacon_read("BAD\ta\tb\tc\t56410", 15, name, sizeof name, core, sizeof core, game, sizeof game, &port));
	CHECK(!netplay_beacon_read("RNTP1\ta\tb\tc\t80", 14, name, sizeof name, core, sizeof core, game, sizeof game, &port));
	buf[2] = '\0';
	CHECK(!netplay_beacon_read(buf, len, name, sizeof name, core, sizeof core, game, sizeof game, &port));
}

static void test_lan_flow(void)
{
	char b[256];
	unsigned blen;

	reset_fakes();
	netplay_use_model("TG5050");
	netplay_use(&FAKES, "aa:bb:cc:dd:7f:2a");
	snprintf(g_lan_ip, sizeof g_lan_ip, "192.168.1.20");

	CHECK(netplay_lan_available(NULL, 0));
	CHECK(netplay_host(NETPLAY_MODE_LAN, "fceumm", "Contra"));
	CHECK(netplay_state_now() == NETPLAY_HOST_WAITING);
	CHECK(!netplay_holds_radio());
	CHECK(!strcmp(g_last_cmd, "SETNETPLAY\ton=1\trole=host\tport=56410\tdelay=1"));
	CHECK(g_send_count == 1 && g_sent_port == NETPLAY_DISC_PORT);
	CHECK(!strcmp(g_sent_addr, "255.255.255.255"));

	g_clock += 1000;
	netplay_tick(g_clock);
	CHECK(g_send_count == 2 && g_poll_count == 2);
	netplay_stop();
	CHECK(netplay_state_now() == NETPLAY_OFF);
	CHECK(!strcmp(g_last_cmd, "SETNETPLAY\ton=0"));
	CHECK(g_udp_closed == 1);

	/* Join side: ignores self, expires stale, picks host, links */
	reset_fakes();
	snprintf(g_lan_ip, sizeof g_lan_ip, "192.168.1.30");
	CHECK(netplay_join_look(NETPLAY_MODE_LAN, "fceumm", "Contra"));
	CHECK(netplay_state_now() == NETPLAY_JOIN_LOOKING);

	blen = netplay_beacon_write("Self 7F2A", "fceumm", "Contra", 56410, b, sizeof b);
	push_rx("192.168.1.30", b, blen);
	blen = netplay_beacon_write("Peer 0C11", "fceumm", "Contra", 56410, b, sizeof b);
	push_rx("192.168.1.20", b, blen);
	netplay_tick(g_clock);
	CHECK(netplay_host_count() == 1);
	if (netplay_host_count() == 1) CHECK(!strcmp(netplay_host_at(0)->name, "Peer 0C11"));

	/* Expire after 4500 ms */
	g_clock += 4500;
	netplay_tick(g_clock);
	CHECK(netplay_host_count() == 0);

	/* Re-announce and pick */
	push_rx("192.168.1.20", b, blen);
	netplay_tick(g_clock);
	CHECK(netplay_host_count() == 1);
	CHECK(netplay_join_pick_lan(0));
	CHECK(netplay_state_now() == NETPLAY_JOIN_CONNECTING);
	CHECK(!strcmp(g_last_cmd, "SETNETPLAY\ton=1\trole=guest\tpeer=192.168.1.20\tport=56410\tdelay=1"));

	netplay_on_diatom("NETPLAY\tstate=syncing\tplayer=2");
	CHECK(netplay_state_now() == NETPLAY_SYNCING);
	netplay_on_diatom("NETPLAY\tstate=linked\tplayer=2\tdelay=1\trollbacks=3");
	CHECK(netplay_state_now() == NETPLAY_LINKED);
	CHECK(netplay_player() == 2 && netplay_rollbacks() == 3);
	CHECK(g_notices == 1 && g_last_news == NETPLAY_NEWS_LINKED && g_last_player == 2);

	netplay_on_diatom("NETPLAY\tstate=lost");
	CHECK(netplay_state_now() == NETPLAY_LOST);
	CHECK(g_notices == 2 && g_last_news == NETPLAY_NEWS_LOST);
	netplay_stop();
}

static void test_hotspot_and_errors(void)
{
	reset_fakes();
	netplay_use_model("TG5050");
	netplay_use(&FAKES, "aa:bb:cc:dd:7f:2a");

	CHECK(netplay_host(NETPLAY_MODE_HOTSPOT, "snes9x2010", "Super Mario World"));
	CHECK(netplay_state_now() == NETPLAY_HOST_STARTING);
	CHECK(netplay_holds_radio());
	CHECK(!strcmp(netplay_code(), "4821"));
	CHECK(g_cmd_count == 0);

	g_hs_state = HOTSPOT_UP;
	netplay_tick(g_clock);
	CHECK(netplay_state_now() == NETPLAY_HOST_WAITING);
	CHECK(!strcmp(g_last_cmd, "SETNETPLAY\ton=1\trole=host\tport=56410\tdelay=1"));
	netplay_stop();
	CHECK(!netplay_holds_radio() && g_hs_stops == 1);

	/* Join hotspot: invalid code fails, valid code waits for 10.42.1.x lease */
	reset_fakes();
	snprintf(g_scan_ssids[0], NETPLAY_SSID_MAX, "HomeWiFi");
	snprintf(g_scan_ssids[1], NETPLAY_SSID_MAX, "Retronos-NP-TG5050 0C11");
	g_scan_n = 2;
	CHECK(netplay_join_look(NETPLAY_MODE_HOTSPOT, "snes9x2010", "SMW"));
	CHECK(netplay_holds_radio());
	g_scan_poll_rc = 1;
	netplay_tick(g_clock);
	CHECK(netplay_host_count() == 1);
	CHECK(!netplay_join_pick_hotspot(0, "12"));
	CHECK(netplay_state_now() == NETPLAY_FAILED && netplay_failure_now() == NETPLAY_FAIL_CODE);
	CHECK(!netplay_holds_radio());
	netplay_stop();

	reset_fakes();
	snprintf(g_scan_ssids[0], NETPLAY_SSID_MAX, "Retronos-NP-TG5050 0C11");
	g_scan_n = 1;
	CHECK(netplay_join_look(NETPLAY_MODE_HOTSPOT, "snes9x2010", "SMW"));
	g_scan_poll_rc = 1;
	netplay_tick(g_clock);
	CHECK(netplay_join_pick_hotspot(0, "4821"));
	CHECK(netplay_state_now() == NETPLAY_JOIN_WIFI);
	CHECK(!strcmp(g_join_pass, "rnetplay4821"));

	/* Non-hotspot IP ignored */
	g_join_poll_rc = 1;
	snprintf(g_join_ip, sizeof g_join_ip, "192.168.1.50");
	netplay_tick(g_clock);
	CHECK(netplay_state_now() == NETPLAY_JOIN_WIFI);

	/* Hotspot IP triggers guest connect */
	snprintf(g_join_ip, sizeof g_join_ip, "10.42.1.50");
	netplay_tick(g_clock);
	CHECK(netplay_state_now() == NETPLAY_JOIN_CONNECTING);
	CHECK(!strcmp(g_last_cmd, "SETNETPLAY\ton=1\trole=guest\tpeer=10.42.1.1\tport=56410\tdelay=1"));

	/* Error mapping + cleanup (requires active diatom_on session) */
	netplay_on_diatom("NETPLAY\tstate=error\tcode=rom_mismatch");
	CHECK(netplay_state_now() == NETPLAY_FAILED && netplay_failure_now() == NETPLAY_FAIL_ROM);
	CHECK(!netplay_holds_radio() && g_join_ends == 1);
	snprintf(g_lan_ip, sizeof g_lan_ip, "192.168.1.20");
	CHECK(netplay_host(NETPLAY_MODE_LAN, "fceumm", "Contra"));
	netplay_on_diatom("NETPLAY\tstate=error\tcode=core_mismatch");
	CHECK(netplay_failure_now() == NETPLAY_FAIL_CORE);
	netplay_host(NETPLAY_MODE_LAN, "fceumm", "Contra");
	netplay_on_diatom("NETPLAY\tstate=error\tcode=ver_mismatch");
	CHECK(netplay_failure_now() == NETPLAY_FAIL_VER);
	netplay_host(NETPLAY_MODE_LAN, "fceumm", "Contra");
	netplay_on_diatom("NETPLAY\tstate=error\tcode=no_state");
	CHECK(netplay_failure_now() == NETPLAY_FAIL_STATE);
	netplay_stop();

	/* Stale state=off immediately after host/join start must be ignored */
	reset_fakes();
	snprintf(g_lan_ip, sizeof g_lan_ip, "192.168.1.20");
	CHECK(netplay_host(NETPLAY_MODE_LAN, "fbneo", "dino"));
	netplay_on_diatom("NETPLAY\tstate=off");
	CHECK(netplay_state_now() == NETPLAY_HOST_WAITING);
	netplay_on_diatom("NETPLAY\tstate=waiting\tport=56410");
	netplay_on_diatom("NETPLAY\tstate=syncing\tplayer=1");
	CHECK(netplay_state_now() == NETPLAY_SYNCING);
	netplay_on_diatom("NETPLAY\tstate=linked\tplayer=1\tdelay=1\trollbacks=0");
	CHECK(netplay_state_now() == NETPLAY_LINKED);
	netplay_on_diatom("NETPLAY\tstate=off");
	CHECK(netplay_state_now() == NETPLAY_OFF);

	{
		char b[256];
		unsigned blen;

		reset_fakes();
		snprintf(g_lan_ip, sizeof g_lan_ip, "192.168.1.30");
		CHECK(netplay_join_look(NETPLAY_MODE_LAN, "fbneo", "dino"));
		blen = netplay_beacon_write("Peer 0C11", "fbneo", "dino", 56410, b, sizeof b);
		push_rx("192.168.1.20", b, blen);
		netplay_tick(g_clock);
		CHECK(netplay_join_pick_lan(0));
		netplay_on_diatom("NETPLAY\tstate=off");
		CHECK(netplay_state_now() == NETPLAY_JOIN_CONNECTING);
		netplay_on_diatom("NETPLAY\tstate=connecting\tpeer=192.168.1.20\tport=56410");
		netplay_on_diatom("NETPLAY\tstate=syncing\tplayer=2");
		CHECK(netplay_state_now() == NETPLAY_SYNCING);
		netplay_on_diatom("NETPLAY\tstate=linked\tplayer=2\tdelay=1\trollbacks=0");
		CHECK(netplay_state_now() == NETPLAY_LINKED);
		netplay_stop();
	}
}

static void test_loopback_bcast(void)
{
	int s = linknet_open_bcast(0);
	struct sockaddr_in a;
	socklen_t al = sizeof a;
	char rx[64], from[32];
	int port, n, i;

	CHECK(s >= 0);
	if (s < 0) return;
	CHECK(getsockname(s, (struct sockaddr *)&a, &al) == 0);
	port = ntohs(a.sin_port);
	const char *msg = "RNTP1\tT\tc\tg\t56410";
	unsigned mlen = (unsigned)strlen(msg);
	CHECK(linknet_send(s, "127.0.0.1", port, msg, mlen));
	for (n = 0, i = 0; i < 20 && n == 0; i++) {
		n = linknet_recv(s, rx, sizeof rx, from, sizeof from);
		if (n == 0) usleep(1000);
	}
	CHECK(n == (int)mlen && !memcmp(rx, msg, mlen));
	CHECK(!strcmp(from, "127.0.0.1"));
	linknet_close(s);
}

int main(void)
{
	test_pure_helpers();
	test_lan_flow();
	test_hotspot_and_errors();
	test_loopback_bcast();
	if (g_fails) {
		fprintf(stderr, "netplay-check: %d failed\n", g_fails);
		return 1;
	}
	printf("netplay-check: ok\n");
	return 0;
}
