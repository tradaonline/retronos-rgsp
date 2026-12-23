/* SPDX-License-Identifier: GPL-3.0-only */
/* Rollback Netplay (2-player peer-to-peer), the launcher's side.
 * See src/netplay.h. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hotspot.h"
#include "netplay.h"

#define BEACON_MS      1000u
#define HOST_EXPIRE_MS 4500u
#define RESCAN_MS      3000u
#define JOIN_WIFI_MS   30000u
#define CONNECT_MS     10000u
#define BEACON_DRAIN   32

static const char *const PHASE1_CORES[] = {
	"fceumm",
	"snes9x2010",
	"snes9x",
	"genesis_plus_gx",
	"picodrive",
	"mednafen_pce_fast",
	"mednafen_supergrafx",
	"fbneo",
};

bool netplay_offered(const char *core, bool device)
{
	unsigned i;

	if (!device || !core || !*core) return false;
	for (i = 0; i < sizeof PHASE1_CORES / sizeof PHASE1_CORES[0]; i++)
		if (!strcmp(core, PHASE1_CORES[i])) return true;
	return false;
}

static bool ip_octets(const char *addr, unsigned char out[4])
{
	const char *p = addr;
	int i;

	if (!p) return false;
	for (i = 0; i < 4; i++) {
		char *end;
		long v;

		if (!isdigit((unsigned char)*p)) return false;
		v = strtol(p, &end, 10);
		if (end == p || end - p > 3 || v < 0 || v > 255) return false;
		out[i] = (unsigned char)v;
		p = end;
		if (i < 3) {
			if (*p != '.') return false;
			p++;
		}
	}
	return *p == '\0';
}

static bool same_net(const char *a, const char *b)
{
	unsigned char oa[4], ob[4];

	return ip_octets(a, oa) && ip_octets(b, ob) && oa[0] == ob[0] && oa[1] == ob[1] && oa[2] == ob[2];
}

bool netplay_is_hotspot_ip(const char *ip)
{
	return same_net(ip, NETPLAY_HOST_ADDR);
}

static void mac_tail(const char *mac, char out[5])
{
	if (mac && strlen(mac) >= 17 && mac[14] == ':') {
		const char *p[4] = { mac + 12, mac + 13, mac + 15, mac + 16 };
		int k;

		for (k = 0; k < 4 && isxdigit((unsigned char)*p[k]); k++)
			out[k] = (char)toupper((unsigned char)*p[k]);
		if (k == 4) {
			out[4] = '\0';
			return;
		}
	}
	snprintf(out, 5, "0000");
}

static bool model_char_ok(unsigned char c)
{
	return c >= 0x20 && c <= 0x7e;
}

void netplay_name(const char *model, const char *tail, char *out, unsigned n)
{
	char clean[NETPLAY_MODEL_MAX + 1];
	unsigned len = 0, i;

	if (!n) return;
	if (model) {
		for (i = 0; model[i] && len < NETPLAY_MODEL_MAX; i++) {
			if (model_char_ok((unsigned char)model[i]))
				clean[len++] = model[i];
		}
	}
	while (len > 0 && clean[len - 1] == ' ') len--;
	clean[len] = '\0';
	snprintf(out, n, "%s %s", len ? clean : "Retronos", tail ? tail : "");
}

void netplay_ssid(const char *name, char *out, unsigned n)
{
	if (!n) return;
	snprintf(out, n, "%s%.20s", NETPLAY_SSID_PREFIX, name ? name : "");
}

bool netplay_name_of_ssid(const char *ssid, char *out, unsigned n)
{
	const size_t pre = strlen(NETPLAY_SSID_PREFIX);
	const char *name;
	size_t len, k;

	if (!ssid || strncmp(ssid, NETPLAY_SSID_PREFIX, pre)) return false;
	name = ssid + pre;
	len = strlen(name);
	if (len < 6 || name[len - 5] != ' ') return false;
	if (len - 5 > NETPLAY_MODEL_MAX) return false;
	for (k = 0; k < len - 5; k++)
		if (!model_char_ok((unsigned char)name[k])) return false;
	for (k = len - 4; k < len; k++)
		if (!isxdigit((unsigned char)name[k]) || islower((unsigned char)name[k])) return false;
	if (n <= len) return false;
	snprintf(out, n, "%s", name);
	return true;
}

bool netplay_code_typed(const char *typed, char *out, unsigned n)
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

void netplay_passphrase(const char *code, char *out, unsigned n)
{
	if (!n) return;
	snprintf(out, n, "rnetplay%s", code ? code : "");
}

static void flat(const char *s, char *out, unsigned n)
{
	unsigned i;

	if (!n) return;
	snprintf(out, n, "%s", s ? s : "");
	for (i = 0; out[i]; i++)
		if (out[i] == '\t' || out[i] == '\n' || out[i] == '\r') out[i] = ' ';
}

unsigned netplay_beacon_write(const char *name, const char *core, const char *game, int port,
                              char *out, unsigned n)
{
	char fn[NETPLAY_NAME_MAX], fc[NETPLAY_CORE_MAX], fg[NETPLAY_GAME_MAX];
	int len;

	if (!out || !n) return 0;
	flat(name, fn, sizeof fn);
	flat(core, fc, sizeof fc);
	flat(game, fg, sizeof fg);
	len = snprintf(out, n, "RNTP1\t%s\t%s\t%s\t%d", fn, fc, fg, port);
	return len > 0 && (unsigned)len < n ? (unsigned)len : 0;
}

bool netplay_beacon_read(const char *buf, unsigned len, char *name, unsigned namen,
                         char *core, unsigned coren, char *game, unsigned gamen, int *port)
{
	char line[256], *f[5], *p, *end;
	int nf = 0;
	long pv;

	if (!buf || len < 9 || len >= sizeof line) return false;
	memcpy(line, buf, len);
	line[len] = '\0';
	if (strlen(line) != len) return false;
	for (p = line; nf < 5; ) {
		f[nf++] = p;
		p = strchr(p, '\t');
		if (!p) break;
		*p++ = '\0';
	}
	if (nf != 5 || strchr(f[4], '\t') != NULL) return false;
	if (strcmp(f[0], "RNTP1") || !f[1][0] || !f[2][0]) return false;
	if (!isdigit((unsigned char)f[4][0])) return false;
	pv = strtol(f[4], &end, 10);
	if (*end != '\0' || pv < 1024 || pv > 65535) return false;
	if (name && namen) snprintf(name, namen, "%s", f[1]);
	if (core && coren) snprintf(core, coren, "%s", f[2]);
	if (game && gamen) snprintf(game, gamen, "%s", f[3]);
	if (port) *port = (int)pv;
	return true;
}

/* ---- state machine -------------------------------------------------------- */

static const netplay_ops *g_ops;
static char g_model[NETPLAY_MODEL_MAX + 1];

static struct {
	netplay_state   st;
	netplay_failure why;
	netplay_mode    mode;
	int             delay;
	int             player;
	int             rollbacks;
	char            tail[5];
	char            self[NETPLAY_NAME_MAX];
	char            ssid[NETPLAY_SSID_MAX];
	char            pass[NETPLAY_PASS_MAX];
	char            lan_ip[NETPLAY_ADDR_MAX];
	char            core[NETPLAY_CORE_MAX];
	char            game[NETPLAY_GAME_MAX];
	char            peer[NETPLAY_NAME_MAX];
	char            peer_addr[NETPLAY_ADDR_MAX];
	int             peer_port;
	netplay_host_info hosts[NETPLAY_HOSTS_MAX];
	int             nhosts;
	bool            scanned;
	bool            scanning;
	bool            hot;
	bool            joined;
	bool            looked;
	bool            diatom_on;
	bool            diatom_confirmed;
	bool            over;
	int             sock;
	unsigned        t0;
	unsigned        beacon_at;
	unsigned        scan_at;
} g = { .delay = NETPLAY_DEFAULT_DELAY, .sock = -1 };

static unsigned now(void)
{
	unsigned t = g_ops->now();

	return t ? t : 1;
}

static void refresh_names(void)
{
	netplay_name(g_model, g.tail, g.self, sizeof g.self);
	netplay_ssid(g.self, g.ssid, sizeof g.ssid);
}

void netplay_use(const netplay_ops *ops, const char *mac)
{
	if (ops) g_ops = ops;
	mac_tail(mac, g.tail);
	refresh_names();
}

void netplay_use_model(const char *model)
{
	snprintf(g_model, sizeof g_model, "%s", model ? model : "");
	if (g.tail[0]) refresh_names();
}

int netplay_delay(void)
{
	return g.delay;
}

void netplay_delay_step(int delta)
{
	int span = NETPLAY_MAX_DELAY + 1;

	if (g.st != NETPLAY_OFF && g.st != NETPLAY_FAILED && g.st != NETPLAY_LOST) return;
	g.delay = ((g.delay + delta) % span + span) % span;
}

bool netplay_lan_available(char *ip_out, unsigned n)
{
	char ip[NETPLAY_ADDR_MAX] = "";

	if (ip_out && n) ip_out[0] = '\0';
	if (!g_ops || !g_ops->lan_ip) return false;
	if (!g_ops->lan_ip(ip, sizeof ip) || !ip[0]) return false;
	if (netplay_is_hotspot_ip(ip)) return false;
	if (ip_out && n) snprintf(ip_out, n, "%s", ip);
	return true;
}

netplay_mode netplay_mode_now(void)
{
	return g.mode;
}

void netplay_mode_set(netplay_mode m)
{
	if (g.st == NETPLAY_OFF || g.st == NETPLAY_FAILED || g.st == NETPLAY_LOST)
		g.mode = m;
}

static void close_sock(void)
{
	if (g.sock >= 0 && g_ops && g_ops->udp_close) {
		g_ops->udp_close(g.sock);
		g.sock = -1;
	}
}

static void release_radio(void)
{
	if (!g_ops) return;
	close_sock();
	if (g.hot && g_ops->hotspot_stop) {
		g_ops->hotspot_stop();
		g.hot = false;
	}
	if ((g.joined || g.looked) && g_ops->join_end) {
		g_ops->join_end();
		g.joined = false;
		g.looked = false;
	}
	g.scanning = false;
}

static void fail(netplay_failure why, const char *what)
{
	fprintf(stderr, "netplay: %s\n", what);
	if (g.diatom_on && !g.over && g_ops && g_ops->resident) {
		g_ops->resident("SETNETPLAY\ton=0");
		g.diatom_on = false;
	}
	g.diatom_confirmed = false;
	release_radio();
	memset(g.pass, 0, sizeof g.pass);
	g.why = why;
	g.st = NETPLAY_FAILED;
}

static void send_beacon(unsigned t)
{
	char buf[256];
	unsigned len;

	if (g.sock < 0 || !g_ops || !g_ops->udp_send) return;
	len = netplay_beacon_write(g.self, g.core, g.game, NETPLAY_GAME_PORT, buf, sizeof buf);
	if (len) g_ops->udp_send(g.sock, "255.255.255.255", NETPLAY_DISC_PORT, buf, len);
	g.beacon_at = t;
}

static bool send_host_cmd(void)
{
	char line[128];

	if (g_ops->poll_diatom) g_ops->poll_diatom();
	g.diatom_confirmed = false;
	snprintf(line, sizeof line, "SETNETPLAY\ton=1\trole=host\tport=%d\tdelay=%d",
	         NETPLAY_GAME_PORT, g.delay);
	return g_ops->resident && g_ops->resident(line);
}

static bool send_guest_cmd(const char *peer, int port)
{
	char line[160];

	if (g_ops->poll_diatom) g_ops->poll_diatom();
	g.diatom_confirmed = false;
	snprintf(line, sizeof line, "SETNETPLAY\ton=1\trole=guest\tpeer=%s\tport=%d\tdelay=%d",
	         peer, port, g.delay);
	return g_ops->resident && g_ops->resident(line);
}

bool netplay_host(netplay_mode mode, const char *core, const char *game)
{
	char psk[32];
	unsigned t;

	if (!g_ops) return false;
	if (g.st != NETPLAY_OFF) netplay_stop();
	g.over = false;
	g.why = NETPLAY_FAIL_NONE;
	g.mode = mode;
	g.player = 1;
	g.rollbacks = 0;
	snprintf(g.core, sizeof g.core, "%s", core ? core : "");
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	t = now();
	g.t0 = t;

	if (mode == NETPLAY_MODE_LAN) {
		if (!netplay_lan_available(g.lan_ip, sizeof g.lan_ip)) {
			fail(NETPLAY_FAIL_NETWORK, "no LAN IPv4 address for hosting");
			return false;
		}
		if (!send_host_cmd()) {
			fail(NETPLAY_FAIL_CONNECT, "Diatom refused SETNETPLAY host");
			return false;
		}
		g.diatom_on = true;
		if (g_ops->udp_open_bcast) {
			g.sock = g_ops->udp_open_bcast(NETPLAY_DISC_PORT);
			if (g.sock >= 0) send_beacon(t);
			else fprintf(stderr, "netplay: broadcast socket unavailable; hosting by IP %s\n", g.lan_ip);
		}
		g.st = NETPLAY_HOST_WAITING;
		fprintf(stderr, "netplay: hosting LAN at %s:%d (delay %d)\n", g.lan_ip, NETPLAY_GAME_PORT, g.delay);
		return true;
	}

	if (!g_ops->code || !g_ops->code(g.pass, sizeof g.pass)) {
		fail(NETPLAY_FAIL_NETWORK, "could not generate hotspot code");
		return false;
	}
	netplay_passphrase(g.pass, psk, sizeof psk);
	if (!g_ops->hotspot_start || !g_ops->hotspot_start(g.ssid, psk)) {
		memset(psk, 0, sizeof psk);
		fail(NETPLAY_FAIL_NETWORK, "could not start netplay hotspot");
		return false;
	}
	memset(psk, 0, sizeof psk);
	g.hot = true;
	g.st = NETPLAY_HOST_STARTING;
	fprintf(stderr, "netplay: starting hotspot %s\n", g.ssid);
	return true;
}

bool netplay_join_look(netplay_mode mode, const char *core, const char *game)
{
	unsigned t;

	if (!g_ops) return false;
	if (g.st != NETPLAY_OFF) netplay_stop();
	g.over = false;
	g.why = NETPLAY_FAIL_NONE;
	g.mode = mode;
	g.player = 2;
	g.rollbacks = 0;
	g.nhosts = 0;
	g.scanned = false;
	g.scanning = false;
	snprintf(g.core, sizeof g.core, "%s", core ? core : "");
	snprintf(g.game, sizeof g.game, "%s", game ? game : "");
	t = now();
	g.t0 = t;

	if (mode == NETPLAY_MODE_LAN) {
		g.lan_ip[0] = '\0';
		(void)netplay_lan_available(g.lan_ip, sizeof g.lan_ip);
		if (!g_ops->udp_open_bcast || (g.sock = g_ops->udp_open_bcast(NETPLAY_DISC_PORT)) < 0) {
			fail(NETPLAY_FAIL_NETWORK, "could not open LAN discovery socket");
			return false;
		}
		g.st = NETPLAY_JOIN_LOOKING;
		g.scanned = true;
		fprintf(stderr, "netplay: listening for LAN hosts on UDP %d\n", NETPLAY_DISC_PORT);
		return true;
	}

	g.looked = true;
	g.scan_at = t;
	if (!g_ops->scan_start || !g_ops->scan_start()) {
		fail(NETPLAY_FAIL_NETWORK, "could not start Wi-Fi scan for netplay");
		return false;
	}
	g.scanning = true;
	g.st = NETPLAY_JOIN_LOOKING;
	fprintf(stderr, "netplay: scanning for netplay hotspots\n");
	return true;
}

bool netplay_join_pick_lan(int index)
{
	netplay_host_info h;

	if (g.st != NETPLAY_JOIN_LOOKING || g.mode != NETPLAY_MODE_LAN) return false;
	if (index < 0 || index >= g.nhosts) return false;
	h = g.hosts[index];
	snprintf(g.peer, sizeof g.peer, "%s", h.name);
	snprintf(g.peer_addr, sizeof g.peer_addr, "%s", h.addr);
	g.peer_port = h.port;
	close_sock();
	if (!send_guest_cmd(g.peer_addr, g.peer_port)) {
		fail(NETPLAY_FAIL_CONNECT, "Diatom refused SETNETPLAY guest");
		return false;
	}
	g.diatom_on = true;
	g.t0 = now();
	g.st = NETPLAY_JOIN_CONNECTING;
	fprintf(stderr, "netplay: connecting to LAN host %s (%s:%d)\n", g.peer, g.peer_addr, g.peer_port);
	return true;
}

bool netplay_join_pick_hotspot(int index, const char *typed_code)
{
	netplay_host_info h;
	char code[5], psk[32];

	if (g.st != NETPLAY_JOIN_LOOKING || g.mode != NETPLAY_MODE_HOTSPOT) return false;
	if (index < 0 || index >= g.nhosts) return false;
	if (!netplay_code_typed(typed_code, code, sizeof code)) {
		fail(NETPLAY_FAIL_CODE, "invalid 4-digit hotspot code");
		return false;
	}
	h = g.hosts[index];
	snprintf(g.peer, sizeof g.peer, "%s", h.name);
	snprintf(g.peer_addr, sizeof g.peer_addr, "%s", NETPLAY_HOST_ADDR);
	g.peer_port = NETPLAY_GAME_PORT;
	netplay_passphrase(code, psk, sizeof psk);
	memset(code, 0, sizeof code);
	if (!g_ops->join_start || !g_ops->join_start(h.ssid, psk)) {
		memset(psk, 0, sizeof psk);
		fail(NETPLAY_FAIL_JOIN, "could not join netplay hotspot");
		return false;
	}
	memset(psk, 0, sizeof psk);
	g.joined = true;
	g.scanning = false;
	g.t0 = now();
	g.st = NETPLAY_JOIN_WIFI;
	fprintf(stderr, "netplay: joining hotspot %s\n", h.ssid);
	return true;
}

static bool line_field(const char *line, const char *key, char *out, unsigned n)
{
	size_t kl = strlen(key);
	const char *p = line;

	while (p && *p) {
		const char *tab = strchr(p, '\t');
		size_t fl = tab ? (size_t)(tab - p) : strlen(p);

		if (fl > kl && !strncmp(p, key, kl) && p[kl] == '=') {
			size_t vl = fl - kl - 1;

			if (vl >= n) vl = n - 1;
			memcpy(out, p + kl + 1, vl);
			out[vl] = '\0';
			return true;
		}
		p = tab ? tab + 1 : NULL;
	}
	return false;
}

void netplay_on_diatom(const char *line)
{
	char state[32] = "", val[32] = "";

	if (!line || strncmp(line, "NETPLAY\t", 8)) return;
	if (!line_field(line + 8, "state", state, sizeof state)) return;
	if (line_field(line + 8, "player", val, sizeof val)) g.player = atoi(val);
	if (line_field(line + 8, "rollbacks", val, sizeof val)) g.rollbacks = atoi(val);

	if (!strcmp(state, "waiting") || !strcmp(state, "connecting")) {
		g.diatom_confirmed = true;
	} else if (!strcmp(state, "syncing")) {
		g.diatom_confirmed = true;
		if (g.st == NETPLAY_HOST_WAITING || g.st == NETPLAY_JOIN_CONNECTING)
			g.st = NETPLAY_SYNCING;
	} else if (!strcmp(state, "linked")) {
		g.diatom_confirmed = true;
		if (g.st != NETPLAY_OFF && g.st != NETPLAY_FAILED) {
			bool was_linked = (g.st == NETPLAY_LINKED);

			close_sock();
			g.st = NETPLAY_LINKED;
			if (!was_linked && g_ops && g_ops->notice)
				g_ops->notice(NETPLAY_NEWS_LINKED, g.player, g.peer);
		}
	} else if (!strcmp(state, "lost")) {
		if (g.st == NETPLAY_LINKED || g.st == NETPLAY_SYNCING) {
			g.st = NETPLAY_LOST;
			if (g_ops && g_ops->notice)
				g_ops->notice(NETPLAY_NEWS_LOST, g.player, g.peer);
		}
	} else if (!strcmp(state, "error")) {
		netplay_failure why = NETPLAY_FAIL_CONNECT;
		char code[32] = "";

		if (!g.diatom_on) return;
		if (line_field(line + 8, "code", code, sizeof code)) {
			if (!strcmp(code, "rom_mismatch")) why = NETPLAY_FAIL_ROM;
			else if (!strcmp(code, "core_mismatch")) why = NETPLAY_FAIL_CORE;
			else if (!strcmp(code, "ver_mismatch")) why = NETPLAY_FAIL_VER;
			else if (!strcmp(code, "no_state")) why = NETPLAY_FAIL_STATE;
		}
		g.diatom_on = false;
		g.diatom_confirmed = false;
		fail(why, code[0] ? code : "netplay error");
	} else if (!strcmp(state, "off")) {
		if (!g.diatom_confirmed && g.st != NETPLAY_LINKED) {
			fprintf(stderr, "netplay: ignored stale state=off\n");
			return;
		}
		g.diatom_on = false;
		g.diatom_confirmed = false;
		if (g.st != NETPLAY_FAILED && g.st != NETPLAY_LOST)
			g.st = NETPLAY_OFF;
	}
}

static void sort_hosts_by_core(void)
{
	int i, j;

	if (!g.core[0]) return;
	for (i = 0; i < g.nhosts; i++) {
		if (strcmp(g.hosts[i].core, g.core) == 0) continue;
		for (j = i + 1; j < g.nhosts; j++) {
			if (strcmp(g.hosts[j].core, g.core) == 0) {
				netplay_host_info tmp = g.hosts[i];

				g.hosts[i] = g.hosts[j];
				g.hosts[j] = tmp;
				break;
			}
		}
	}
}

static void drain_lan_beacons(unsigned t)
{
	char buf[256], from[NETPLAY_ADDR_MAX];
	char name[NETPLAY_NAME_MAX], core[NETPLAY_CORE_MAX], game[NETPLAY_GAME_MAX];
	int i, n, port, found;

	if (g.sock < 0 || !g_ops->udp_recv) return;
	for (i = 0; i < BEACON_DRAIN; i++) {
		from[0] = '\0';
		n = g_ops->udp_recv(g.sock, buf, sizeof buf, from, sizeof from);
		if (n <= 0) break;
		if (g.lan_ip[0] && !strcmp(from, g.lan_ip)) continue;
		if (!netplay_beacon_read(buf, (unsigned)n, name, sizeof name, core, sizeof core,
		                         game, sizeof game, &port))
			continue;
		found = -1;
		for (int k = 0; k < g.nhosts; k++) {
			if (!strcmp(g.hosts[k].addr, from)) {
				found = k;
				break;
			}
		}
		if (found < 0 && g.nhosts < NETPLAY_HOSTS_MAX) found = g.nhosts++;
		if (found >= 0) {
			netplay_host_info *h = &g.hosts[found];

			memset(h, 0, sizeof *h);
			snprintf(h->name, sizeof h->name, "%s", name);
			snprintf(h->addr, sizeof h->addr, "%s", from);
			snprintf(h->core, sizeof h->core, "%s", core);
			snprintf(h->game, sizeof h->game, "%s", game);
			h->port = port;
			h->seen_at = t;
		}
	}
	/* Expire stale hosts */
	for (i = 0; i < g.nhosts; ) {
		if (t - g.hosts[i].seen_at >= HOST_EXPIRE_MS) {
			memmove(&g.hosts[i], &g.hosts[i + 1], (size_t)(g.nhosts - i - 1) * sizeof g.hosts[0]);
			g.nhosts--;
		} else {
			i++;
		}
	}
	sort_hosts_by_core();
}

static void take_hotspot_hosts(unsigned t)
{
	char ssids[24][NETPLAY_SSID_MAX];
	int n, i;

	g.nhosts = 0;
	if (g_ops->scan_take) {
		n = g_ops->scan_take(ssids, 24);
		for (i = 0; i < n && g.nhosts < NETPLAY_HOSTS_MAX; i++) {
			char name[NETPLAY_NAME_MAX];

			if (!netplay_name_of_ssid(ssids[i], name, sizeof name)) continue;
			netplay_host_info *h = &g.hosts[g.nhosts++];

			memset(h, 0, sizeof *h);
			snprintf(h->name, sizeof h->name, "%s", name);
			{
				size_t sl = strnlen(ssids[i], sizeof h->ssid - 1);

				memcpy(h->ssid, ssids[i], sl);
				h->ssid[sl] = '\0';
			}
			snprintf(h->addr, sizeof h->addr, "%s", NETPLAY_HOST_ADDR);
			h->port = NETPLAY_GAME_PORT;
			h->seen_at = t;
		}
	}
	g.scanned = true;
}

void netplay_tick(unsigned now_ms)
{
	unsigned t = now_ms ? now_ms : 1;
	char addr[NETPLAY_ADDR_MAX];
	int r;

	if (!g_ops || g.over) return;
	if (g.diatom_on && g_ops->poll_diatom) g_ops->poll_diatom();

	switch (g.st) {
	case NETPLAY_HOST_STARTING:
		r = g_ops->hotspot_poll ? g_ops->hotspot_poll() : HOTSPOT_FAILED;
		if (r == HOTSPOT_STARTING) break;
		if (r != HOTSPOT_UP) {
			fail(NETPLAY_FAIL_NETWORK, "hotspot failed to start");
			break;
		}
		if (!send_host_cmd()) {
			fail(NETPLAY_FAIL_CONNECT, "Diatom refused SETNETPLAY host");
			break;
		}
		g.diatom_on = true;
		g.st = NETPLAY_HOST_WAITING;
		fprintf(stderr, "netplay: hotspot %s up, waiting for player 2\n", g.ssid);
		break;

	case NETPLAY_HOST_WAITING:
		if (g.mode == NETPLAY_MODE_HOTSPOT) {
			if (!g_ops->hotspot_poll || g_ops->hotspot_poll() != HOTSPOT_UP)
				fail(NETPLAY_FAIL_NETWORK, "hotspot went away");
		} else if (g.sock >= 0 && t - g.beacon_at >= BEACON_MS) {
			send_beacon(t);
		}
		break;

	case NETPLAY_JOIN_LOOKING:
		if (g.mode == NETPLAY_MODE_LAN) {
			drain_lan_beacons(t);
		} else if (g.scanning) {
			r = g_ops->scan_poll ? g_ops->scan_poll() : -1;
			if (r == 1) {
				take_hotspot_hosts(t);
				g.scanning = false;
				g.scan_at = t;
			} else if (r < 0) {
				g.scanning = false;
				g.scan_at = t;
				g.scanned = true;
			}
		} else if (t - g.scan_at >= RESCAN_MS) {
			g.scanning = g_ops->scan_start && g_ops->scan_start();
			g.scan_at = t;
		}
		break;

	case NETPLAY_JOIN_WIFI:
		addr[0] = '\0';
		r = g_ops->join_poll ? g_ops->join_poll(addr, sizeof addr) : -1;
		if (r > 0 && !same_net(addr, NETPLAY_HOST_ADDR)) r = 0;
		if (r > 0) {
			if (!send_guest_cmd(NETPLAY_HOST_ADDR, NETPLAY_GAME_PORT)) {
				fail(NETPLAY_FAIL_CONNECT, "Diatom refused SETNETPLAY guest");
				break;
			}
			g.diatom_on = true;
			g.t0 = t;
			g.st = NETPLAY_JOIN_CONNECTING;
			fprintf(stderr, "netplay: joined hotspot as %s, connecting to host\n", addr);
		} else if (r < 0 || t - g.t0 >= JOIN_WIFI_MS) {
			fail(NETPLAY_FAIL_JOIN, "could not join host hotspot");
		}
		break;

	case NETPLAY_JOIN_CONNECTING:
		if (t - g.t0 >= CONNECT_MS)
			fail(NETPLAY_FAIL_CONNECT, "timed out connecting to host");
		break;

	case NETPLAY_LINKED:
		if (g.hot && (!g_ops->hotspot_poll || g_ops->hotspot_poll() != HOTSPOT_UP)) {
			g.st = NETPLAY_LOST;
			if (g_ops->notice) g_ops->notice(NETPLAY_NEWS_LOST, g.player, g.peer);
		}
		break;

	default:
		break;
	}
}

void netplay_game_over(void)
{
	if (g.st != NETPLAY_OFF) g.over = true;
}

void netplay_stop(void)
{
	if (!g_ops) return;
	if (g.diatom_on && !g.over && g_ops->resident) {
		g_ops->resident("SETNETPLAY\ton=0");
		g.diatom_on = false;
	}
	g.diatom_confirmed = false;
	release_radio();
	if (g.st != NETPLAY_OFF) fprintf(stderr, "netplay: off\n");
	g.st = NETPLAY_OFF;
	g.why = NETPLAY_FAIL_NONE;
	g.player = 0;
	g.rollbacks = 0;
	g.nhosts = 0;
	g.scanned = false;
	g.over = false;
	g.peer[0] = g.peer_addr[0] = g.lan_ip[0] = '\0';
	g.peer_port = 0;
	memset(g.pass, 0, sizeof g.pass);
}

netplay_state       netplay_state_now(void)   { return g.st; }
netplay_failure     netplay_failure_now(void) { return g.st == NETPLAY_FAILED ? g.why : NETPLAY_FAIL_NONE; }
int                 netplay_player(void)      { return g.player; }
int                 netplay_rollbacks(void)   { return g.rollbacks; }
const char         *netplay_self_name(void)   { return g.self; }
const char         *netplay_peer_name(void)   { return g.peer; }
const char         *netplay_lan_ip(void)      { return g.lan_ip; }
const char         *netplay_code(void)
{
	return (g.mode == NETPLAY_MODE_HOTSPOT &&
	        (g.st == NETPLAY_HOST_STARTING || g.st == NETPLAY_HOST_WAITING))
	       ? g.pass : "";
}
int                 netplay_host_count(void)  { return g.nhosts; }
const netplay_host_info *netplay_host_at(int i) { return i >= 0 && i < g.nhosts ? &g.hosts[i] : NULL; }
bool                netplay_scanned(void)     { return g.scanned; }
bool                netplay_owes_wifi(void)   { return g.hot || g.joined; }
bool                netplay_holds_radio(void) { return g.hot || g.joined || g.looked; }
