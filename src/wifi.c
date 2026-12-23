/* SPDX-License-Identifier: GPL-3.0-only */
/* WiFi over the stock wpa_supplicant. See wifi.h for the position: none of
 * this is ZyperOS's own networking, it is a client of firmware that already
 * works.
 *
 * Everything runs through fork/execv rather than popen, and that is not
 * fastidiousness. An SSID is 32 arbitrary octets chosen by whoever owns the
 * access point, it arrives here from the air, and this process is root. A
 * network named `"; rm -rf / #` handed to a shell is a remote command
 * execution from anyone standing near the device. execv passes arguments as
 * a vector and never parses them, which removes the whole class rather than
 * escaping around it -- and it fixes the ordinary bugs too, since SSIDs with
 * spaces and quotes in them are common and legal.
 *
 * The passphrase still reaches wpa_cli as an argument, so it is briefly
 * visible in /proc/<pid>/cmdline. Closing that means speaking the control
 * protocol over its unix socket directly instead of shelling out at all.
 * Worth doing if this device ever runs anything untrusted; today the only
 * processes on it are the launcher, the emulator and plastron's own services,
 * and anything that could read that cmdline is already root.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "spawn.h"
#include "wifi.h"

#ifdef __linux__

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define WPA_CLI       "/usr/sbin/wpa_cli"
#define WPA_SOCK      "/var/run/wpa_supplicant"   /* wpa_supplicant's own default */
#define WPA_SCAN_SOCK "/tmp/zyperos-wifi-scan"
#define WLAN          "wlan0"

static int    g_scan_fd = -1;
static char   g_scan[16384];
static bool   g_scanning;
static time_t g_scan_deadline;

static void scan_ctrl_close(void);

/* wpa_cli with the socket and interface always supplied, because forgetting
 * either makes it talk to a default path that does not exist here and fail in
 * a way that looks like "no wifi" rather than "wrong arguments". */
static int wpa(char *out, size_t cap, const char *a, const char *b,
               const char *c, const char *d)
{
	char *argv[10];
	int n = 0;

	argv[n++] = (char *)WPA_CLI;
	argv[n++] = (char *)"-p";
	argv[n++] = (char *)WPA_SOCK;
	argv[n++] = (char *)"-i";
	argv[n++] = (char *)WLAN;
	if (a) argv[n++] = (char *)a;
	if (b) argv[n++] = (char *)b;
	if (c) argv[n++] = (char *)c;
	if (d) argv[n++] = (char *)d;
	argv[n] = NULL;
	return spawn_capture(argv, out, cap, 0);
}

static bool wpa_ok(const char *a, const char *b, const char *c, const char *d)
{
	char out[128];
	return wpa(out, sizeof out, a, b, c, d) == 0 && strncmp(out, "OK", 2) == 0;
}

/* One value out of `key=value` output. */
static bool kv(const char *text, const char *key, char *out, int cap)
{
	size_t klen = strlen(key);
	const char *p = text;

	while (p && *p) {
		if (!strncmp(p, key, klen) && p[klen] == '=') {
			const char *v = p + klen + 1;
			const char *e = strchr(v, '\n');
			int n = e ? (int)(e - v) : (int)strlen(v);
			if (n >= cap) n = cap - 1;
			memcpy(out, v, (size_t)n);
			out[n] = '\0';
			return true;
		}
		p = strchr(p, '\n');
		if (p) p++;
	}
	return false;
}

bool wifi_up(void)
{
	char out[128];
	int i;

	if (wpa(out, sizeof out, "ping", NULL, NULL, NULL) == 0 &&
	    strstr(out, "PONG")) return true;

	{
		char *argv[] = { (char *)"/etc/init.d/wpa_supplicant",
		                 (char *)"start", NULL };
		fprintf(stderr, "wifi: on\n");
		spawn_capture(argv, NULL, 0, 0);
	}
	/* The stock start_service retries `ifconfig wlan0 up` five times with
	 * usleep 500000 between, so the socket is not there the instant this
	 * returns. Wait for the socket rather than for a guessed duration. */
	for (i = 0; i < 20; i++) {
		sleep(1);
		if (wpa(out, sizeof out, "ping", NULL, NULL, NULL) == 0 &&
		    strstr(out, "PONG")) return true;
	}
	return false;
}

void wifi_down(void)
{
	char *argv[] = { (char *)"/etc/init.d/wpa_supplicant",
	                 (char *)"stop", NULL };
	scan_ctrl_close();
	g_scanning = false;
	fprintf(stderr, "wifi: off\n");
	spawn_capture(argv, NULL, 0, 0);
}

long wifi_down_begin(void)
{
	char *argv[] = { (char *)"/etc/init.d/wpa_supplicant",
	                 (char *)"stop", NULL };
	scan_ctrl_close();
	g_scanning = false;
	fprintf(stderr, "wifi: off, for the hotspot\n");
	return spawn_child(argv);
}

/* Saved networks, so the list can say which ones are already known. */
static int known_ssids(char list[][WIFI_SSID_MAX], int max)
{
	char out[4096];
	char *line, *save;
	int n = 0;

	if (wpa(out, sizeof out, "list_networks", NULL, NULL, NULL) != 0) return 0;
	for (line = strtok_r(out, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *tab = strchr(line, '\t');
		char *end;
		if (!tab) continue;                       /* the header has no tabs */
		if (!strncmp(line, "network id", 10)) continue;
		end = strchr(++tab, '\t');
		if (end) *end = '\0';
		if (n < max) snprintf(list[n++], WIFI_SSID_MAX, "%s", tab);
	}
	return n;
}

/* Parse a scan_results block. Split out so the blocking and non-blocking
 * entry points share one parser rather than drifting apart. Destroys `buf`. */
static int parse_results(char *buf, wifi_net *out, int max)
{
	char known[WIFI_MAX_NETS][WIFI_SSID_MAX];
	char *line, *save;
	int n = 0, nknown, i;

	nknown = known_ssids(known, WIFI_MAX_NETS);

	for (line = strtok_r(buf, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *f[5], *p = line;
		int col = 0, sig;
		wifi_net e;

		if (!strncmp(line, "bssid", 5)) continue; /* header */
		/* bssid \t freq \t signal \t flags \t ssid, and the ssid is last
		 * because it may itself contain anything except a tab. */
		while (col < 5) {
			f[col++] = p;
			p = strchr(p, '\t');
			if (!p) break;
			*p++ = '\0';
		}
		if (col < 5) continue;                    /* hidden: no ssid column */
		if (!f[4][0]) continue;

		memset(&e, 0, sizeof e);
		snprintf(e.ssid, sizeof e.ssid, "%s", f[4]);
		sig = atoi(f[2]);
		e.signal = sig;
		e.secured = strstr(f[3], "WPA") || strstr(f[3], "WEP");
		for (i = 0; i < nknown; i++)
			if (!strcmp(known[i], e.ssid)) { e.known = true; break; }

		/* One row per SSID. An access point with two radios answers twice and
		 * a mesh answers once per node; showing the same name three times
		 * would be a list of hardware, not a list of networks. Strongest
		 * wins, because that is the one it will actually associate with. */
		for (i = 0; i < n; i++)
			if (!strcmp(out[i].ssid, e.ssid)) break;
		if (i < n) {
			if (e.signal > out[i].signal) out[i].signal = e.signal;
			continue;
		}
		if (n < max) {
			out[n++] = e;
		} else if (max > 0) {
			int weak = 0;
			for (i = 1; i < max; i++)
				if (out[i].signal < out[weak].signal) weak = i;
			if (e.signal > out[weak].signal) out[weak] = e;
		}
	}

	/* Strongest first. n is at most WIFI_MAX_NETS, so an insertion sort is
	 * the right amount of machinery. */
	for (i = 1; i < n; i++) {
		wifi_net t = out[i];
		int j = i - 1;
		while (j >= 0 && out[j].signal < t.signal) { out[j + 1] = out[j]; j--; }
		out[j + 1] = t;
	}
	return n;
}

/* The networks the supplicant already holds, with no scan and no radio time.
 * Instant, so a screen has something to show while a scan runs. Signal is 0 and
 * meaningless until the scan lands - a saved network is not necessarily in
 * range, and this deliberately does not pretend to know. */
int wifi_known(wifi_net *out, int max)
{
	char list[WIFI_MAX_NETS][WIFI_SSID_MAX];
	int n, i, k = 0;

	n = known_ssids(list, WIFI_MAX_NETS);
	for (i = 0; i < n && k < max; i++) {
		memset(&out[k], 0, sizeof out[k]);
		/* Bounded read, not just a bounded write. known_ssids terminates
		 * every row, but the compiler cannot see that and assumes the copy
		 * could run the whole 24 x 33 array. */
		snprintf(out[k].ssid, sizeof out[k].ssid, "%.*s",
		         (int)(WIFI_SSID_MAX - 1), list[i]);
		out[k].known = true;
		out[k].secured = true;    /* a saved network needed a key, or did not */
		k++;
	}
	return k;
}

/* A scan that does not block the caller.
 *
 * The settling rule is the same one wifi_scan has always used and it is not
 * negotiable: results fill in over several seconds and the WEAK entries arrive
 * last. Measured 2026-08-29, a flat 3-second wait returned one network where
 * the radio could see two, and the one it dropped was the weaker of the pair -
 * exactly the network somebody is squinting at the list for. Two identical
 * counts in a row means it has finished; a cap stops a radio that never settles
 * from scanning forever.
 *
 * What changed is only WHO waits. This holds the same state across calls and
 * does at most one scan_results per second, so a screen can poll it from the
 * frame it is already drawing instead of standing still for nine. */
static void scan_ctrl_close(void)
{
	if (g_scan_fd >= 0) {
		(void)send(g_scan_fd, "DETACH", 6, MSG_DONTWAIT);
		close(g_scan_fd);
		g_scan_fd = -1;
	}
	unlink(WPA_SCAN_SOCK);
}

static bool scan_ctrl_attach(void)
{
	struct sockaddr_un me = { .sun_family = AF_UNIX };
	struct sockaddr_un it = { .sun_family = AF_UNIX };
	struct pollfd p;
	char rep[64];
	ssize_t got;

	scan_ctrl_close();
	g_scan_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (g_scan_fd < 0) return false;
	snprintf(me.sun_path, sizeof me.sun_path, "%s", WPA_SCAN_SOCK);
	snprintf(it.sun_path, sizeof it.sun_path, "%s/%s", WPA_SOCK, WLAN);
	unlink(WPA_SCAN_SOCK);
	if (bind(g_scan_fd, (struct sockaddr *)&me, sizeof me) < 0 ||
	    connect(g_scan_fd, (struct sockaddr *)&it, sizeof it) < 0) {
		scan_ctrl_close();
		return false;
	}
	if (send(g_scan_fd, "ATTACH", 6, 0) < 0) {
		scan_ctrl_close();
		return false;
	}
	p.fd = g_scan_fd;
	p.events = POLLIN;
	if (poll(&p, 1, 200) <= 0) {
		scan_ctrl_close();
		return false;
	}
	got = recv(g_scan_fd, rep, sizeof rep - 1, MSG_DONTWAIT);
	if (got <= 0) {
		scan_ctrl_close();
		return false;
	}
	rep[got] = '\0';
	if (strncmp(rep, "OK", 2) != 0) {
		scan_ctrl_close();
		return false;
	}
	return true;
}

bool wifi_scan_start(void)
{
	char buf[512];

	if (!scan_ctrl_attach()) return false;
	if (wpa(buf, sizeof buf, "scan", NULL, NULL, NULL) != 0 ||
	    (!strstr(buf, "OK") && !strstr(buf, "FAIL-BUSY"))) {
		scan_ctrl_close();
		g_scanning = false;
		return false;
	}
	g_scan[0] = '\0';
	g_scan_deadline = time(NULL) + 12;
	g_scanning = true;
	return true;
}

/* 0 while running, 1 when results are ready to take, -1 if no scan is running.
 * Subscribes to wpa_supplicant's control socket for CTRL-EVENT-SCAN-RESULTS
 * instead of guessing settle time from line counts. */
int wifi_scan_poll(void)
{
	char ev[512];
	ssize_t got;
	bool ready = false;

	if (!g_scanning) return -1;
	while (g_scan_fd >= 0 &&
	       (got = recv(g_scan_fd, ev, sizeof ev - 1, MSG_DONTWAIT)) > 0) {
		ev[got] = '\0';
		if (strstr(ev, "CTRL-EVENT-SCAN-RESULTS") ||
		    strstr(ev, "CTRL-EVENT-SCAN-FAILED")) {
			ready = true;
			break;
		}
		if (strstr(ev, "CTRL-EVENT-TERMINATING")) {
			scan_ctrl_close();
			g_scanning = false;
			return -1;
		}
	}
	if (!ready && time(NULL) < g_scan_deadline) return 0;
	scan_ctrl_close();
	g_scanning = false;
	if (wpa(g_scan, sizeof g_scan, "scan_results", NULL, NULL, NULL) != 0)
		g_scan[0] = '\0';
	return 1;
}

int wifi_scan_take(wifi_net *out, int max)
{
	if (!g_scan[0]) return 0;                 /* radio up, nothing heard */
	return parse_results(g_scan, out, max);
}

/* The blocking form, kept for the --wifi diagnostic where standing still is
 * exactly what is wanted. Built on the same three calls so there is one scan
 * implementation rather than two that can disagree. */
int wifi_scan(wifi_net *out, int max)
{
	if (!wifi_scan_start()) return -1;
	while (wifi_scan_poll() == 0) sleep(1);
	return wifi_scan_take(out, max);
}

/* The address. ZyperOS starts no DHCP client of its own: the system's
 * wpa_cli in action mode owns wlan0's (plastron's /usr/lib/zyperos/wifi-dhcp,
 * which /etc/init.d/wpa_supplicant starts with the supplicant). It asks for a
 * lease on each join, the supplicant's own CONNECTED, and lets it go on each
 * drop, so a join here, a rejoin by the supplicant itself or the Link
 * Cable's join all get an address with nothing asked from this file. It used
 * to be asked from here and from launch.sh as each saw a join, and at a
 * Smart Pro's start (2026-11-30) both saw the same one in the same
 * millisecond: two clients on wlan0, each with a lease. */

/* The supplicant's control socket for wlan0. It is there while wpa_supplicant
 * runs and goes with it: wifi_down stops the service, and the socket is
 * removed. Asking for it is one stat, where asking wpa_cli is a fork out of
 * a 119 MB process that then fails - which, with the radio off on the Brick
 * (plat_has_wifi is always true there), the shelf's status corner did every
 * two seconds. */
static bool wpa_running(void)
{
	return access(WPA_SOCK "/" WLAN, F_OK) == 0;
}

wifi_state wifi_status(char *ssid, int ssid_cap, char *ip, int ip_cap)
{
	char out[2048], state[64];

	if (ssid && ssid_cap) ssid[0] = '\0';
	if (ip && ip_cap) ip[0] = '\0';

	if (!wpa_running()) return WIFI_OFF;
	if (wpa(out, sizeof out, "status", NULL, NULL, NULL) != 0) return WIFI_OFF;
	if (!kv(out, "wpa_state", state, sizeof state)) return WIFI_OFF;

	if (ssid && ssid_cap) kv(out, "ssid", ssid, ssid_cap);
	if (ip && ip_cap) kv(out, "ip_address", ip, ip_cap);

	/* COMPLETED is associated, which is not the same as usable.
	 *
	 * wpa_supplicant rejoins a saved network on its own at startup, so the
	 * state reaches COMPLETED before the DHCP client has a lease - and
	 * reporting that as CONNECTED put the SSID in the menu and lit up every
	 * row that needs the network. Over The Hare then opened and said "Wi-Fi
	 * went away", which is the one thing that had not happened. An
	 * association with no address is still connecting. */
	if (!strcmp(state, "COMPLETED")) {
		char addr[64];

		if (kv(out, "ip_address", addr, sizeof addr) && addr[0])
			return WIFI_CONNECTED;
		return WIFI_CONNECTING;
	}
	if (!strcmp(state, "SCANNING") || !strcmp(state, "DISCONNECTED") ||
	    !strcmp(state, "INACTIVE"))   return WIFI_IDLE;
	return WIFI_CONNECTING;
}

bool wifi_signal_poll(char *out, int cap)
{
	if (!out || cap <= 0) return false;
	out[0] = '\0';
	return wpa_running() &&
	       wpa(out, (size_t)cap, "signal_poll", NULL, NULL, NULL) == 0;
}

/* The id wpa_supplicant already has for this SSID, or -1. */
static int saved_id(const char *ssid, char *out_id, size_t cap)
{
	char out[4096];
	char *line, *save;

	if (wpa(out, sizeof out, "list_networks", NULL, NULL, NULL) != 0) return -1;
	for (line = strtok_r(out, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *tab = strchr(line, '\t'), *end;
		if (!tab || !strncmp(line, "network id", 10)) continue;
		*tab = '\0';
		end = strchr(++tab, '\t');
		if (end) *end = '\0';
		if (strcmp(tab, ssid)) continue;
		snprintf(out_id, cap, "%.15s", line);
		return 0;
	}
	return -1;
}

bool wifi_connect(const char *ssid, const char *psk)
{
	char out[256], id[16], quoted[WIFI_SSID_MAX + 4], qpsk[80];
	bool reused = false;
	int i;

	if (!ssid || !*ssid) return false;
	if (!wifi_up()) return false;

	/* An already-saved network is joined by its id. Creating a second entry
	 * for it and handing that entry no passphrase produced a key_mgmt=NONE
	 * config - an OPEN network - pointed at a WPA2 access point, which cannot
	 * associate. That is what "connect to a saved network" did until
	 * 2026-08-29, and it failed every time. */
	if (psk && *psk) {
		/* A new passphrase for a known SSID replaces the old entry rather
		 * than sitting beside it, or the stale one competes to associate. */
		if (saved_id(ssid, id, sizeof id) == 0)
			wpa(out, sizeof out, "remove_network", id, NULL, NULL);
	} else if (saved_id(ssid, id, sizeof id) == 0) {
		reused = true;
	}

	if (!reused && wpa(out, sizeof out, "add_network", NULL, NULL, NULL) != 0)
		return false;
	if (!reused)
	{	/* the id is the last line, and there may be a status line above it */
		char *nl = strrchr(out, '\n');
		char *v = out;
		while (nl && (nl == out || nl[1] == '\0')) { *nl = '\0'; nl = strrchr(out, '\n'); }
		if (nl) v = nl + 1;
		snprintf(id, sizeof id, "%.15s", v);
	}
	if (!id[0] || id[0] < '0' || id[0] > '9') return false;

	/* wpa_supplicant wants the value quoted INSIDE the argument: the quotes
	 * are part of the config syntax, not shell quoting, and execv would never
	 * have stripped them anyway. */
	if (!reused) {
		snprintf(quoted, sizeof quoted, "\"%s\"", ssid);
		if (!wpa_ok("set_network", id, "ssid", quoted)) goto fail;

		if (psk && *psk) {
			snprintf(qpsk, sizeof qpsk, "\"%s\"", psk);
			if (!wpa_ok("set_network", id, "psk", qpsk)) goto fail;
		} else {
			/* Genuinely open, and only because the scan said so. */
			if (!wpa_ok("set_network", id, "key_mgmt", "NONE")) goto fail;
		}
	}

	if (!wpa_ok("enable_network", id, NULL, NULL)) goto fail;
	if (!wpa_ok("select_network", id, NULL, NULL)) goto fail;

	/* Association is not instant and a wrong passphrase looks exactly like a
	 * slow one until the supplicant gives up, so this waits rather than
	 * reporting a success the moment the command was accepted. CONNECTED is
	 * with the address the join's DHCP client got (see wifi_status). */
	for (i = 0; i < 20; i++) {
		sleep(1);
		if (wifi_status(NULL, 0, NULL, 0) == WIFI_CONNECTED) break;
	}
	if (wifi_status(NULL, 0, NULL, 0) != WIFI_CONNECTED) goto fail;

	/* Only now is the credential worth keeping. Saving before association
	 * would fill the config with passwords that never worked. */
	wpa(out, sizeof out, "save_config", NULL, NULL, NULL);
	return true;

fail:
	/* select_network disables every OTHER network, so a failed attempt used
	 * to leave the whole saved list switched off - one bad try and the device
	 * never rejoined anything again, silently, with wpa_state sitting at
	 * INACTIVE and the saved entry marked [DISABLED]. Put them back. */
	if (!reused) wpa(out, sizeof out, "remove_network", id, NULL, NULL);
	wpa(out, sizeof out, "enable_network", "all", NULL, NULL);
	return false;
}

bool wifi_forget(const char *ssid)
{
	char out[4096];
	char *line, *save;
	bool hit = false;

	if (wpa(out, sizeof out, "list_networks", NULL, NULL, NULL) != 0) return false;
	for (line = strtok_r(out, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *tab = strchr(line, '\t');
		char *end, id[16];
		if (!tab || !strncmp(line, "network id", 10)) continue;
		*tab = '\0';
		snprintf(id, sizeof id, "%.15s", line);
		end = strchr(++tab, '\t');
		if (end) *end = '\0';
		if (strcmp(tab, ssid)) continue;
		if (wpa_ok("remove_network", id, NULL, NULL)) hit = true;
	}
	if (hit) {
		char tmp[128];
		wpa(tmp, sizeof tmp, "save_config", NULL, NULL, NULL);
	}
	return hit;
}

/* ---- a network for a while (the Link Cable) -------------------------------- */

static char g_temp_id[16];
static bool g_temp_was_off;

bool wifi_join_temp(const char *ssid, const char *psk)
{
	char out[256], quoted[WIFI_SSID_MAX + 4], qpsk[80];
	char *nl, *v;

	if (!ssid || !*ssid || g_temp_id[0]) return false;
	g_temp_was_off = !wpa_running();
	if (!wifi_up()) return false;
	if (wpa(out, sizeof out, "add_network", NULL, NULL, NULL) != 0) return false;
	/* the id is the last line, and there may be a status line above it */
	nl = strrchr(out, '\n');
	while (nl && (nl == out || nl[1] == '\0')) { *nl = '\0'; nl = strrchr(out, '\n'); }
	v = nl ? nl + 1 : out;
	if (*v < '0' || *v > '9') return false;
	snprintf(g_temp_id, sizeof g_temp_id, "%.15s", v);
	snprintf(quoted, sizeof quoted, "\"%s\"", ssid);
	if (!wpa_ok("set_network", g_temp_id, "ssid", quoted)) goto fail;
	if (psk && *psk) {
		snprintf(qpsk, sizeof qpsk, "\"%s\"", psk);
		if (!wpa_ok("set_network", g_temp_id, "psk", qpsk)) goto fail;
	} else if (!wpa_ok("set_network", g_temp_id, "key_mgmt", "NONE")) {
		goto fail;
	}
	/* select_network disables every other network in the running
	 * supplicant (not in its file, which is never saved here):
	 * wifi_join_temp_end enables them again */
	if (!wpa_ok("select_network", g_temp_id, NULL, NULL)) goto fail;
	return true;

fail:
	wpa(out, sizeof out, "remove_network", g_temp_id, NULL, NULL);
	wpa(out, sizeof out, "enable_network", "all", NULL, NULL);
	g_temp_id[0] = '\0';
	return false;
}

int wifi_join_temp_poll(char *ip, int n)
{
	char addr[32] = "";

	if (!g_temp_id[0]) return -1;
	/* Joined, with the address its DHCP server gave: the system's client
	 * let the last network's go at the drop select_network made, and asked
	 * this one's at the join (wifi_status) */
	if (wifi_status(NULL, 0, addr, sizeof addr) != WIFI_CONNECTED) return 0;
	if (!addr[0] || !strncmp(addr, "169.254.", 8)) return 0;
	if (ip && n > 0) snprintf(ip, (size_t)n, "%s", addr);
	return 1;
}

void wifi_join_temp_end(void)
{
	char out[256];

	if (!g_temp_id[0]) return;
	wpa(out, sizeof out, "remove_network", g_temp_id, NULL, NULL);
	wpa(out, sizeof out, "enable_network", "all", NULL, NULL);
	g_temp_id[0] = '\0';
	if (g_temp_was_off) {
		wifi_down();
		return;
	}
	/* Back to a saved network, as the supplicant picks one; the system's
	 * DHCP client asks it for a lease as it joins */
	wpa(out, sizeof out, "reassociate", NULL, NULL, NULL);
}

#else  /* host build: no radio, and the shelf still has to run */

bool wifi_up(void) { return false; }
void wifi_down(void) { }
long wifi_down_begin(void) { return -1; }
int wifi_scan(wifi_net *out, int max) { (void)out; (void)max; return -1; }
int wifi_known(wifi_net *out, int max) { (void)out; (void)max; return 0; }
bool wifi_scan_start(void) { return false; }
int wifi_scan_poll(void) { return -1; }
int wifi_scan_take(wifi_net *out, int max) { (void)out; (void)max; return 0; }
bool wifi_connect(const char *ssid, const char *psk)
{
	(void)ssid; (void)psk; return false;
}
wifi_state wifi_status(char *ssid, int ssid_cap, char *ip, int ip_cap)
{
	if (ssid && ssid_cap) ssid[0] = '\0';
	if (ip && ip_cap) ip[0] = '\0';
	return WIFI_OFF;
}
bool wifi_forget(const char *ssid) { (void)ssid; return false; }
bool wifi_join_temp(const char *ssid, const char *psk) { (void)ssid; (void)psk; return false; }
int  wifi_join_temp_poll(char *ip, int n) { (void)ip; (void)n; return -1; }
void wifi_join_temp_end(void) { }
bool wifi_signal_poll(char *out, int cap)
{
	if (out && cap > 0) out[0] = '\0';
	return false;
}

#endif
