/* SPDX-License-Identifier: GPL-3.0-only */
/* src/p2.c: Player 2's start and stop, on fakes. Every process and protocol
 * action p2.c takes is one of p2_ops, so the fakes below write each down as
 * it is asked, and the checks read the order back: what goes to Diatom, the
 * hotspot and the cable, p2d's command line and its end, and the notices as
 * the share's guests change. No SDL, no Diatom, no network. */
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../src/hotspot.h"
#include "../src/p2.h"
#include "../src/p2d/door.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- the fakes ---------------------------------------------------------- */

#define LOG_MAX 64
static char     g_log[LOG_MAX][320];
static int      g_nlog;
static unsigned g_clock = 1000;
static int      g_hs = HOTSPOT_STARTING;     /* what hotspot_poll says */
static int      g_guests;                    /* the share's bits, -1 for no share */
static const char *g_answer = "PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2";
/* Diatom's answers not read yet, oldest first, as its socket holds them: each
 * SETPLAYER2 it is sent puts its answer behind the others. On=1's is
 * g_answer (NULL: a Diatom that answers no SETPLAYER2 at all), on=0's
 * "PLAYER2\ton=0". g_diatom_on is whether Diatom shares the game now. */
#define QUEUE_MAX 8
static const char *g_queue[QUEUE_MAX];
static int      g_queued;
static bool     g_diatom_on;
/* SETSAME's answer: 1 a Diatom that takes it while no guest has port 1,
 * 0 one that refuses it, -1 one that never answers (from before it) */
static int      g_same_ans = 1;
static bool     g_resident_ok = true;
static bool     g_hotspot_ok = true;
static bool     g_mdns_ok = true;
/* The cable's address on its interface, up (cable_ready says so), and how
 * many times it was asked: each ask is a look at the cable, which moves the
 * link's work on (gadget.h) */
static bool     g_cable_ready = true;
static int      g_ready_asks;
static bool     g_spawn_fails;
static bool     g_alive;                     /* p2d is running */
static bool     g_ignores_term;              /* ...and a TERM does not end it */
static int      g_exit = 1;                  /* its status when it ends by itself */
static unsigned g_kill_at, g_term_at;
/* The Wi-Fi network the handheld has joined: its address there ("" while it
 * has none), how many times it was looked at, and the PINs the kernel's
 * randomness gives, one after another (none at all with g_pin_ok false) */
#define NET_ADDR "192.168.1.73"
static char     g_net[48] = NET_ADDR;
static int      g_net_looks;
static bool     g_pin_ok = true;
static int      g_pins;
/* p2d's count of wrong PINs for the game's PIN (P2_WRONG_FILE), how many
 * times it was taken away and at which line of the log the last time, and
 * whether it can be */
static int      g_wrong;
static int      g_wrong_clears, g_wrong_clear_at = -1;
static bool     g_wrong_clear_ok = true;

static void say(const char *fmt, ...)
{
	va_list ap;

	if (g_nlog >= LOG_MAX) return;
	va_start(ap, fmt);
	vsnprintf(g_log[g_nlog++], sizeof g_log[0], fmt, ap);
	va_end(ap);
}

static bool f_resident(const char *line)
{
	say("resident %s", line);
	if (!g_resident_ok) return false;
	if (!strncmp(line, "SETPLAYER2\t", 11)) {
		bool on = strstr(line, "\ton=1") != NULL;
		const char *a = !g_answer ? NULL : on ? g_answer : "PLAYER2\ton=0";

		if (g_answer) g_diatom_on = on && strstr(g_answer, "\ton=1") != NULL;
		if (a && g_queued < QUEUE_MAX) g_queue[g_queued++] = a;
	}
	if (!strncmp(line, "SETSAME\t", 8) && g_same_ans >= 0 && g_queued < QUEUE_MAX) {
		bool on = strstr(line, "\ton=1") != NULL && g_same_ans == 1 && !g_diatom_on;

		g_queue[g_queued++] = on ? "SAME\ton=1" : "SAME\ton=0";
	}
	return true;
}

/* The oldest answer waiting. With ms 0 (only what is waiting already) it is
 * written down only when there was one, as the line it took. */
static bool f_answer(const char *prefix, char *out, unsigned n, unsigned ms)
{
	int k;

	if (ms) say("answer %s", prefix);
	/* The oldest that starts with `prefix`, as plat_resident_sync_line
	 * takes only such a line */
	for (k = 0; k < g_queued && strncmp(g_queue[k], prefix, strlen(prefix)); k++) ;
	if (k == g_queued) return false;
	if (!ms) say("waiting %s", g_queue[k]);
	snprintf(out, n, "%s", g_queue[k]);
	memmove(g_queue + k, g_queue + k + 1, (size_t)(--g_queued - k) * sizeof g_queue[0]);
	return true;
}

static bool f_theme(void)          { say("theme"); return true; }
static bool f_hotspot_start(void)  { say("hotspot_start"); return g_hotspot_ok; }
static int  f_hotspot_poll(void)   { return g_hs; }
static void f_hotspot_stop(void)   { say("hotspot_stop"); }
static void f_cable_up(void)       { say("cable_up"); }
static void f_cable_down(void)     { say("cable_down"); }
static bool f_cable_ready(void)    { g_ready_asks++; return g_cable_ready; }
static bool f_mdns_start(void)     { say("mdns_start"); return g_mdns_ok; }
static void f_mdns_poll(unsigned now) { (void)now; }
static void f_mdns_stop(void)      { say("mdns_stop"); }

static long f_spawn(char *const argv[])
{
	char line[300] = "spawn";
	int i;

	for (i = 0; argv[i]; i++) {
		strncat(line, " ", sizeof line - strlen(line) - 1);
		strncat(line, argv[i], sizeof line - strlen(line) - 1);
	}
	say("%s", line);
	if (g_spawn_fails) return -1;
	g_alive = true;
	return 4242;
}

static void f_signal(long pid, int sig)
{
	say("signal %ld %s", pid, sig == SIGTERM ? "TERM" : sig == SIGKILL ? "KILL" : "?");
	if (sig == SIGTERM) g_term_at = g_clock;
	if (sig == SIGKILL) g_kill_at = g_clock;
	if (sig == SIGKILL || !g_ignores_term) g_alive = false;
	g_exit = sig == SIGTERM ? 0 : -1;
}

static bool f_ended(long pid, int *status)
{
	(void)pid;
	if (status) *status = g_exit;
	return !g_alive;
}

static unsigned f_now(void)          { return g_clock; }
static void     f_sleep(unsigned ms) { g_clock += ms; }
static int      f_guests(void)       { return g_guests; }
static void     f_unshare(void)      { say("unshare"); }
static void     f_notice(p2_news what, int player)
{
	if (what == P2_STOPPED) say("notice stopped");
	else say("notice %d %s", player, what == P2_JOINED ? "joined" : "left");
}
static const char *f_lang(void)      { return "pt-BR"; }
static bool f_net_addr(char *addr, unsigned n)
{
	g_net_looks++;
	snprintf(addr, n, "%s", g_net);
	return g_net[0] != '\0';
}
static bool f_net_mdns_start(const char *addr) { say("net_mdns %s", addr); return g_mdns_ok; }
static bool f_pin(char *out, unsigned n)
{
	static const char *const pins[] = { "4071", "5182", "6293" };

	if (!g_pin_ok) return false;
	snprintf(out, n, "%s", pins[g_pins++ % 3]);
	return true;
}
static int  f_pin_wrong(void) { return g_wrong; }
static bool f_pin_wrong_clear(void)
{
	if (!g_wrong_clear_ok) return false;
	g_wrong = 0;
	g_wrong_clears++;
	g_wrong_clear_at = g_nlog;
	return true;
}

static const p2_ops FAKE = {
	f_resident, f_answer, f_theme,
	f_hotspot_start, f_hotspot_poll, f_hotspot_stop,
	f_cable_up, f_cable_down, f_cable_ready,
	f_mdns_start, f_mdns_poll, f_mdns_stop,
	f_spawn, f_signal, f_ended,
	f_now, f_sleep, f_guests, f_unshare, f_notice, f_lang,
	f_net_addr, f_net_mdns_start, f_pin, f_pin_wrong, f_pin_wrong_clear,
	"/card/ZyperOS/p2d", "/card/ZyperOS/res/web", "10.42.0.1",
};

/* A fresh start for each case: everything off, the fakes as they begin */
static void fresh(void)
{
	p2_stop();
	g_nlog = 0;
	g_hs = HOTSPOT_STARTING;
	g_guests = 0;
	g_answer = "PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2";
	g_queued = 0;
	g_diatom_on = false;
	g_same_ans = 1;
	g_resident_ok = g_hotspot_ok = g_mdns_ok = g_cable_ready = true;
	g_ready_asks = 0;
	g_spawn_fails = g_alive = g_ignores_term = false;
	g_exit = 1;
	g_kill_at = g_term_at = 0;
	/* ...and a new game: no PIN made yet */
	p2_game_over();
	snprintf(g_net, sizeof g_net, "%s", NET_ADDR);
	g_net_looks = g_pins = 0;
	g_pin_ok = true;
	g_wrong = g_wrong_clears = 0;
	g_wrong_clear_at = -1;
	g_wrong_clear_ok = true;
}

/* The log from line `from` is exactly `want`, NULL ended */
static bool log_is(int from, const char *const *want)
{
	int i;

	for (i = 0; want[i]; i++)
		if (from + i >= g_nlog || strcmp(g_log[from + i], want[i])) {
			printf("  expected line %d \"%s\", got \"%s\"\n", from + i, want[i],
			       from + i < g_nlog ? g_log[from + i] : "(nothing)");
			return false;
		}
	if (from + i != g_nlog) {
		printf("  expected %d lines, got %d; the next: \"%s\"\n", from + i, g_nlog, g_log[from + i]);
		return false;
	}
	return true;
}

/* The ticks of `ms` milliseconds, 100 apart, as a game's are */
static void ticks(unsigned ms)
{
	unsigned t;

	for (t = 0; t < ms; t += 100) {
		g_clock += 100;
		p2_tick(g_clock);
	}
}

#define SET_ON  "resident SETPLAYER2\ton=1\tbuttons=0x01FD\tplayers=2"
#define SET_OFF "resident SETPLAYER2\ton=0"
#define P2D_HOT "spawn /card/ZyperOS/p2d --root /card/ZyperOS/res/web --share /tmp/zyperos-p2" \
                " --addr 10.42.1.1 --port 80 --dns --lang pt-BR --theme /tmp/zyperos-webtheme.css"
#define P2D_USB "spawn /card/ZyperOS/p2d --root /card/ZyperOS/res/web --share /tmp/zyperos-p2" \
                " --addr 10.42.0.1 --port 80 --lang pt-BR --theme /tmp/zyperos-webtheme.css"
#define P2D_NET "spawn /card/ZyperOS/p2d --root /card/ZyperOS/res/web --share /tmp/zyperos-p2" \
                " --addr " NET_ADDR " --port 80 --lang pt-BR --theme /tmp/zyperos-webtheme.css --pin 4071" \
                " --wrong /tmp/zyperos-p2-wrong"

/* ---- the checks --------------------------------------------------------- */

/* The system table: the NES's core alone, with its buttons and two players */
static void offered_only_on_nes(void)
{
	const p2_system *s = p2_system_of("fceumm");

	CHECK(p2_offered("fceumm", true));
	CHECK(!p2_offered("snes9x2010", true) && !p2_offered("mgba", true) &&
	      !p2_offered("genesis_plus_gx", true));
	CHECK(!p2_offered("", true) && !p2_offered(NULL, true) && !p2_offered("fceumm2", true));
	/* ...and on a device that has it: not the Brick, which never ran it */
	CHECK(!p2_offered("fceumm", false));
	CHECK(s && s->buttons == 0x01FDu && s->players == 2);
	CHECK(!p2_system_of("snes9x2010"));
	/* Nothing starts on a core it is not offered on, or with no link */
	fresh();
	CHECK(!p2_start("snes9x2010", P2_HOTSPOT) && p2_state_now() == P2_OFF && g_nlog == 0);
	CHECK(!p2_start("fceumm", P2_NO_LINK) && p2_state_now() == P2_OFF && g_nlog == 0);
}

/* Same Buttons' systems (p2.h): exactly the lab's list, by the system's
 * tag, and every system in config/systems.cfg is one of the two, so a
 * system added later is decided, not left out by a count */
static void same_systems(void)
{
	static const char *const yes[] = {
		"NES", "SFC", "MD", "SMS", "SG1000", "PCE", "A2600", "A7800", "COLECO", "NEOGEO",
		"ARCADE", "MAME", "PS1", "SATURN", "SEGACD", "32X", "3DO", "NEOCD", "MSX2", "VECTREX",
		"A5200", "TIC80", NULL,
	};
	/* One controller (two players over the Link Cable, or none), the N64
	 * and the Dreamcast's three (later, after a test each), and programs of
	 * their own */
	static const char *const no[] = {
		"GB", "GBC", "GBA", "GG", "LYNX", "NGP", "NGPC", "WS", "WSC", "VB", "PKMINI", "NDS",
		"PSP", "3DS", "GW", "N64", "DC", "NAOMI", "AW", "J2ME", "DOOM", "SCUMMVM", "PICO8", "OPENBOR",
		"PRT", NULL,
	};
	char line[512];
	FILE *f;
	int i, seen = 0;

	for (i = 0; yes[i]; i++) {
		if (!p2_same_offered(yes[i])) printf("  Same Buttons not offered on %s\n", yes[i]);
		CHECK(p2_same_offered(yes[i]));
	}
	for (i = 0; no[i]; i++) {
		if (p2_same_offered(no[i])) printf("  Same Buttons offered on %s\n", no[i]);
		CHECK(!p2_same_offered(no[i]));
	}
	CHECK(!p2_same_offered("") && !p2_same_offered(NULL) && !p2_same_offered("nes"));
	/* Every system the shelf has is one or the other */
	f = fopen("config/systems.cfg", "r");
	CHECK(f != NULL);
	while (f && fgets(line, sizeof line, f)) {
		char *p = line, *tag;
		int field, k;
		bool listed = false;

		if (strncmp(line, "sys|", 4)) continue;
		for (field = 0; field < 4 && p; field++) p = strchr(p, '|') ? strchr(p, '|') + 1 : NULL;
		if (!p) continue;
		tag = p;
		tag[strcspn(tag, "|\n")] = '\0';
		for (k = 0; yes[k]; k++) listed |= !strcmp(yes[k], tag);
		for (k = 0; no[k]; k++) listed |= !strcmp(no[k], tag);
		if (!listed) printf("  system %s is in neither list: decide Same Buttons for it\n", tag);
		CHECK(listed);
		seen++;
	}
	if (f) fclose(f);
	CHECK(seen >= 40);
}

/* Same Buttons on and off: SETSAME and its SAME answer, an old answer read
 * away first, refused or unanswered said, the phone winning, this play only */
static void same_buttons(void)
{
	static const char *const on[] = { "resident SETSAME\ton=1", "answer SAME\t", NULL };
	static const char *const off[] = { "resident SETSAME\ton=0", "answer SAME\t", NULL };
	static const char *const stale[] = { "waiting SAME\ton=0", "resident SETSAME\ton=1",
	                                     "answer SAME\t", NULL };
	static const char *const silent[] = { "resident SETSAME\ton=1", "answer SAME\t",
	                                      "resident SETSAME\ton=0", NULL };
	static const char *const phone[] = { "resident SETSAME\ton=0", "answer SAME\t", SET_ON,
	                                     "answer PLAYER2\t", "theme", "hotspot_start", NULL };
	bool v = true;
	int n;

	CHECK(p2_same_answer("SAME\ton=1", &v) && v);
	CHECK(p2_same_answer("SAME\ton=0", &v) && !v);
	CHECK(!p2_same_answer("SETSAME\ton=1", &v) && !p2_same_answer("SAME", &v));
	CHECK(!p2_same_answer("SAMEX\ton=1", &v) && !p2_same_answer(NULL, &v));

	fresh();
	CHECK(!p2_same_on() && p2_choice_now() == P2_CHOICE_OFF);
	CHECK(p2_same_set(true) && log_is(0, on));
	CHECK(p2_same_on() && p2_choice_now() == P2_CHOICE_SAME);
	n = g_nlog;
	CHECK(p2_same_set(false) && log_is(n, off));
	CHECK(!p2_same_on() && p2_choice_now() == P2_CHOICE_OFF);

	/* An answer nothing read is read away, not taken for this one's */
	fresh();
	g_queue[g_queued++] = "SAME\ton=0";
	CHECK(p2_same_set(true) && log_is(0, stale) && p2_same_on());

	/* A Diatom that refuses it, and one that never answers (told off) */
	fresh();
	g_same_ans = 0;
	CHECK(!p2_same_set(true) && !p2_same_on() && log_is(0, on));
	fresh();
	g_same_ans = -1;
	CHECK(!p2_same_set(true) && !p2_same_on() && log_is(0, silent));

	/* The phone wins: Same Buttons said off before Diatom shares the game */
	fresh();
	CHECK(p2_same_set(true));
	n = g_nlog;
	CHECK(p2_start("fceumm", P2_HOTSPOT) && log_is(n, phone));
	CHECK(!p2_same_on() && p2_choice_now() == P2_CHOICE_PHONE);
	/* ...and while a phone can join, Same Buttons is refused, nothing sent */
	n = g_nlog;
	CHECK(!p2_same_set(true) && g_nlog == n && !p2_same_on());
	g_hs = HOTSPOT_UP;
	ticks(200);
	CHECK(!p2_same_set(true) && !p2_same_on());
	/* The phone stopped: off, and Same Buttons does not come back */
	p2_stop();
	CHECK(p2_choice_now() == P2_CHOICE_OFF && !p2_same_on());
	/* ...and it can be turned on again */
	CHECK(p2_same_set(true) && p2_same_on());

	/* This play only: the game's end takes it */
	p2_game_over();
	CHECK(!p2_same_on() && p2_choice_now() == P2_CHOICE_OFF);
}

/* What is said over the game as it goes on after the menu: the pop-up at
 * each change of Same Buttons, Same Buttons Off when the phone took it, and
 * the notice while the phone waits for a friend */
static void same_said(void)
{
	const p2_choice OFF = P2_CHOICE_OFF, SAME = P2_CHOICE_SAME, PHONE = P2_CHOICE_PHONE;

	CHECK(p2_said(OFF, OFF) == P2_SAY_NOTHING && p2_said(SAME, SAME) == P2_SAY_NOTHING);
	CHECK(p2_said(PHONE, PHONE) == P2_SAY_NOTHING);
	CHECK(p2_said(OFF, SAME) == P2_SAY_ROW && p2_said(SAME, OFF) == P2_SAY_ROW);
	CHECK(p2_said(PHONE, OFF) == P2_SAY_ROW && p2_said(PHONE, SAME) == P2_SAY_ROW);
	CHECK(p2_said(SAME, PHONE) == P2_SAY_SAME_OFF);
	CHECK(p2_said(OFF, PHONE) == P2_SAY_NOTHING);
	CHECK(p2_waiting_said(PHONE, P2_WAITING));
	CHECK(!p2_waiting_said(PHONE, P2_CONNECTED) && !p2_waiting_said(SAME, P2_OFF));
	CHECK(!p2_waiting_said(OFF, P2_FAILED));
}

/* The cable when a computer is on it, then the Wi-Fi network the handheld
 * has joined, then the hotspot when only an adapter is; on a network, the
 * handheld's own Wi-Fi when that is the way chosen there and an adapter can
 * make it */
static void link_choice(void)
{
	CHECK(p2_link_now(true, false, false) == P2_HOTSPOT);
	CHECK(p2_link_now(false, true, false) == P2_CABLE);
	CHECK(p2_link_now(true, true, false) == P2_CABLE);
	CHECK(p2_link_now(false, false, false) == P2_NO_LINK);
	CHECK(p2_link_now(true, false, true) == P2_NETWORK);
	CHECK(p2_link_now(false, false, true) == P2_NETWORK);
	CHECK(p2_link_now(true, true, true) == P2_CABLE);
	CHECK(p2_link_now(false, true, true) == P2_CABLE);

	CHECK(p2_link_choose(P2_NETWORK, P2_HOTSPOT, true) == P2_HOTSPOT);
	CHECK(p2_link_choose(P2_NETWORK, P2_HOTSPOT, false) == P2_NETWORK);
	CHECK(p2_link_choose(P2_NETWORK, P2_NETWORK, true) == P2_NETWORK);
	CHECK(p2_link_choose(P2_CABLE, P2_HOTSPOT, true) == P2_CABLE);
	CHECK(p2_link_choose(P2_HOTSPOT, P2_NETWORK, true) == P2_HOTSPOT);
	CHECK(p2_link_choose(P2_NO_LINK, P2_HOTSPOT, true) == P2_NO_LINK);
}

/* The way last started on each network (db_dev's p2.way): newest first, its
 * old line gone, at most 8, a name that is another's start its own, and a
 * name it cannot keep left out */
static void ways_kept(void)
{
	char a[512], b[512];
	int i, lines;

	CHECK(p2_way_of("", "MyHome") == P2_NETWORK && p2_way_of(NULL, "MyHome") == P2_NETWORK);
	CHECK(p2_way_of("hMyHome\n", "") == P2_NETWORK && p2_way_of("hMyHome\n", NULL) == P2_NETWORK);
	CHECK(p2_way_put("", "MyHome", P2_HOTSPOT, a, sizeof a) && !strcmp(a, "hMyHome\n"));
	CHECK(p2_way_of(a, "MyHome") == P2_HOTSPOT);
	CHECK(p2_way_of(a, "MyHom") == P2_NETWORK && p2_way_of(a, "MyHome2") == P2_NETWORK);
	CHECK(p2_way_put(a, "Cafe", P2_NETWORK, b, sizeof b) && !strcmp(b, "nCafe\nhMyHome\n"));
	CHECK(p2_way_put(b, "MyHome", P2_NETWORK, a, sizeof a) && !strcmp(a, "nMyHome\nnCafe\n"));
	CHECK(p2_way_of(a, "MyHome") == P2_NETWORK && p2_way_of(a, "Cafe") == P2_NETWORK);
	/* "My" and "hMyHome" are names of their own, not MyHome's line */
	CHECK(p2_way_put(a, "My", P2_HOTSPOT, b, sizeof b) && p2_way_of(b, "My") == P2_HOTSPOT);
	CHECK(p2_way_of(b, "MyHome") == P2_NETWORK);
	CHECK(p2_way_put(b, "hMyHome", P2_HOTSPOT, a, sizeof a) && p2_way_of(a, "MyHome") == P2_NETWORK);
	CHECK(p2_way_of(a, "hMyHome") == P2_HOTSPOT);
	/* Ten networks: the eight newest kept */
	a[0] = '\0';
	for (i = 0; i < 10; i++) {
		char net[16];

		snprintf(net, sizeof net, "Net%d", i);
		CHECK(p2_way_put(a, net, P2_HOTSPOT, b, sizeof b));
		memcpy(a, b, sizeof a);
	}
	for (i = 0, lines = 0; a[i]; i++) lines += a[i] == '\n';
	CHECK(lines == P2_WAYS_MAX);
	CHECK(p2_way_of(a, "Net9") == P2_HOTSPOT && p2_way_of(a, "Net2") == P2_HOTSPOT);
	CHECK(p2_way_of(a, "Net1") == P2_NETWORK && p2_way_of(a, "Net0") == P2_NETWORK);
	/* No name, or a line break in it: false, `out` as it was */
	strcpy(b, "x");
	CHECK(!p2_way_put(a, "", P2_HOTSPOT, b, sizeof b) && !p2_way_put(a, NULL, P2_HOTSPOT, b, sizeof b));
	CHECK(!p2_way_put(a, "A\nB", P2_HOTSPOT, b, sizeof b) && !strcmp(b, "x"));
	CHECK(p2_way_of("hA\nB\n", "A\nB") == P2_NETWORK);
	/* Short of room: the new line, and as many others as fit whole */
	CHECK(p2_way_put(a, "MyHome", P2_HOTSPOT, b, 12) && !strcmp(b, "hMyHome\n"));
	CHECK(!p2_way_put(a, "MyHome", P2_HOTSPOT, b, 8));
	/* Eight names of 32 bytes, the most a network's name has, fit 512 */
	a[0] = '\0';
	for (i = 0; i < 9; i++) {
		char net[33];

		snprintf(net, sizeof net, "%d-network-name-of-32-bytes-xxxxx", i);
		CHECK(strlen(net) == 32 && p2_way_put(a, net, P2_HOTSPOT, b, sizeof b));
		memcpy(a, b, sizeof a);
	}
	for (i = 0, lines = 0; a[i]; i++) lines += a[i] == '\n';
	CHECK(lines == P2_WAYS_MAX && p2_way_of(a, "1-network-name-of-32-bytes-xxxxx") == P2_HOTSPOT);
	CHECK(p2_way_of(a, "0-network-name-of-32-bytes-xxxxx") == P2_NETWORK);
}

/* The same address for every player, by the link it is on */
static void join_urls(void)
{
	fresh();
	CHECK(!strcmp(p2_join_url(), ""));
	CHECK(p2_link_on() == P2_NO_LINK);
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	CHECK(!strcmp(p2_join_url(), "http://10.42.1.1/play/") && p2_link_on() == P2_HOTSPOT);
	p2_stop();
	CHECK(!strcmp(p2_join_url(), ""));
	CHECK(p2_start("fceumm", P2_CABLE));
	CHECK(!strcmp(p2_join_url(), "http://retronosflip.local/play/") && p2_link_on() == P2_CABLE);
	p2_stop();
	CHECK(!strcmp(p2_join_url(), "") && p2_players() == 0);
}

/* Diatom's answer, by its pairs */
static void answers(void)
{
	bool on = false;
	unsigned b = 0;
	int n = 0;

	CHECK(p2_answer("PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2", &on, &b, &n));
	CHECK(on && b == 0x01FDu && n == 2);
	CHECK(p2_answer("PLAYER2\tplayers=3\ton=1\tbuttons=0x0FFF", &on, &b, &n));
	CHECK(on && b == 0x0FFFu && n == 3);
	b = 7; n = 7;
	CHECK(p2_answer("PLAYER2\ton=0", &on, &b, &n) && !on && b == 7 && n == 7);
	CHECK(p2_answer("PLAYER2\ton=1", &on, NULL, NULL) && on);
	CHECK(!p2_answer("SETPLAYER2\ton=1", &on, NULL, NULL));
	CHECK(!p2_answer("PLAYER23\ton=1", &on, NULL, NULL));
	CHECK(!p2_answer("PLAYER2", &on, NULL, NULL));
	CHECK(!p2_answer("PLAYER2\tbuttons=0x01FD", &on, NULL, NULL));
	CHECK(!p2_answer(NULL, &on, NULL, NULL));
}

/* On the hotspot: Diatom first, with the row's buttons and players, then the
 * theme, then the hotspot; p2d only once the hotspot is up, with --dns */
static void start_order_hotspot(void)
{
	static const char *const want[] = { SET_ON, "answer PLAYER2\t", "theme", "hotspot_start", NULL };
	static const char *const then[] = { P2D_HOT, NULL };

	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	CHECK(log_is(0, want));
	CHECK(p2_state_now() == P2_WAITING && p2_starting() && p2_players() == 2);
	ticks(500);                               /* hostapd still coming up */
	CHECK(g_nlog == 4 && p2_starting());
	g_hs = HOTSPOT_UP;
	ticks(100);
	CHECK(log_is(4, then));
	CHECK(!p2_starting() && p2_state_now() == P2_WAITING);
	ticks(1000);                              /* and only once */
	CHECK(g_nlog == 5);
	/* A start while on does nothing */
	CHECK(p2_start("fceumm", P2_HOTSPOT) && g_nlog == 5);
}

/* On the cable: Diatom, the theme, the link, retronosflip.local and p2d at once
 * when the cable's address is there already, with it and no DNS */
static void start_order_cable(void)
{
	static const char *const want[] = { SET_ON, "answer PLAYER2\t", "theme", "cable_up",
	                                    "mdns_start", P2D_USB, NULL };

	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	CHECK(log_is(0, want));
	CHECK(!p2_starting() && p2_state_now() == P2_WAITING);
	/* p2d on the device's own cable address: the Brick's is 10.55.0.2
	 * (plat_cable_addr), never the Pixel 2's */
	{
		static const char *const brick[] = { SET_ON, "answer PLAYER2\t", "theme", "cable_up", "mdns_start",
		                                     "spawn /card/ZyperOS/p2d --root /card/ZyperOS/res/web --share "
		                                     "/tmp/zyperos-p2 --addr 10.55.0.2 --port 80 --lang pt-BR "
		                                     "--theme /tmp/zyperos-webtheme.css", NULL };
		p2_ops ops = FAKE;

		ops.cable_addr = "10.55.0.2";
		p2_use(&ops);
		fresh();
		CHECK(p2_start("fceumm", P2_CABLE));
		CHECK(log_is(0, brick));
		/* and no address at all is no p2d: a failed start, nothing bound */
		ops.cable_addr = NULL;
		fresh();
		CHECK(!p2_start("fceumm", P2_CABLE) && p2_state_now() == P2_FAILED);
		CHECK(g_nlog == 0 || strncmp(g_log[g_nlog - 1], "spawn", 5));
		p2_stop();
		p2_use(&FAKE);
	}
	/* retronosflip.local that did not start yet (the link not up) is asked again
	 * a second later, and not every tick */
	fresh();
	g_mdns_ok = false;
	CHECK(p2_start("fceumm", P2_CABLE));
	ticks(500);
	CHECK(g_nlog == 6);
	g_mdns_ok = true;
	ticks(600);
	CHECK(g_nlog == 7 && !strcmp(g_log[6], "mdns_start"));
	ticks(2000);
	CHECK(g_nlog == 7);
}

/* On the cable before its address is there. The link's network comes up a
 * moment after its bind, off the main thread, and only once something looks
 * at the cable (gadget.h: the bind's end is seen at a look, which hands usb0
 * to its bring-up). p2d binds the address once, at its start: started at
 * once, it failed with "Cannot assign requested address" and Player 2 said
 * it stopped, a computer on the cable or not (my R36S, 1.1.1-rc.10). So it
 * waits, waiting with the cable's line (not the hotspot's "starting"), a
 * look at the cable at every tick, and comes once the address is there. */
static void cable_waits_for_its_address(void)
{
	static const char *const want[] = { SET_ON, "answer PLAYER2\t", "theme", "cable_up", "mdns_start", NULL };
	static const char *const then[] = { P2D_USB, NULL };
	int asks;

	fresh();
	g_cable_ready = false;
	CHECK(p2_start("fceumm", P2_CABLE));
	CHECK(log_is(0, want));
	CHECK(p2_state_now() == P2_WAITING && p2_link_on() == P2_CABLE && !p2_starting());
	CHECK(!strcmp(p2_join_url(), "http://retronosflip.local/play/"));
	/* Not there for half a second: no p2d, and the cable looked at in
	 * every tick, so the link's work goes on during the game too */
	asks = g_ready_asks;
	ticks(500);
	CHECK(g_nlog == 5 && p2_state_now() == P2_WAITING);
	CHECK(g_ready_asks - asks == 5);
	/* There: p2d on it at the next tick, and only once, no more looks */
	g_cable_ready = true;
	ticks(100);
	CHECK(log_is(5, then) && p2_state_now() == P2_WAITING);
	asks = g_ready_asks;
	ticks(1000);
	CHECK(g_nlog == 6 && g_ready_asks == asks);
	/* A guest in on it, and the stop ends that p2d */
	g_guests = 1;
	ticks(200);
	CHECK(p2_state_now() == P2_CONNECTED && !strcmp(g_log[g_nlog - 1], "notice 2 joined"));
	{
		static const char *const w[] = { "signal 4242 TERM", SET_OFF, "mdns_stop", "cable_down", NULL };
		int at = g_nlog;

		p2_stop();
		CHECK(log_is(at, w));
	}

	/* Stopped before the address came: no p2d to end, none after it, and
	 * the next start's p2d is its own, once */
	fresh();
	g_cable_ready = false;
	CHECK(p2_start("fceumm", P2_CABLE));
	ticks(300);
	p2_stop();
	{
		static const char *const w[] = { SET_OFF, "mdns_stop", "cable_down", NULL };
		CHECK(log_is(5, w) && p2_state_now() == P2_OFF);
	}
	g_cable_ready = true;
	ticks(500);
	CHECK(g_nlog == 8);
	CHECK(p2_start("fceumm", P2_CABLE));
	ticks(500);
	{
		static const char *const w[] = { "waiting PLAYER2\ton=0", SET_ON, "answer PLAYER2\t", "theme",
		                                 "cable_up", "mdns_start", P2D_USB, NULL };
		CHECK(log_is(8, w));
	}

	/* The game over before the address came: no p2d after it */
	fresh();
	g_cable_ready = false;
	CHECK(p2_start("fceumm", P2_CABLE));
	ticks(200);
	p2_game_over();
	g_cable_ready = true;
	ticks(500);
	CHECK(g_nlog == 5);
	p2_stop();
	{
		static const char *const w[] = { "unshare", SET_OFF, "mdns_stop", "cable_down", NULL };
		CHECK(log_is(5, w));
	}

	/* p2d that will not start once the address is there: the tick's
	 * failure, said once over the game (the page may be closed by then) */
	fresh();
	g_cable_ready = false;
	g_spawn_fails = true;
	CHECK(p2_start("fceumm", P2_CABLE));
	ticks(200);
	g_cable_ready = true;
	ticks(100);
	{
		static const char *const w[] = { P2D_USB, "notice stopped", SET_OFF, NULL };
		CHECK(log_is(5, w) && p2_state_now() == P2_FAILED);
	}
	ticks(500);
	CHECK(g_nlog == 8);
	p2_stop();
	{
		static const char *const w[] = { "mdns_stop", "cable_down", NULL };
		CHECK(log_is(8, w) && p2_state_now() == P2_OFF);
	}
}

/* Refused by Diatom (it is no game), or not answered: nothing else starts,
 * it says it failed, its link is none (nothing to close), and a Diatom that
 * did not answer in time is told off, in case it takes it late */
static void refused(void)
{
	static const char *const want[] = { SET_ON, "answer PLAYER2\t", NULL };
	static const char *const late[] = { SET_ON, "answer PLAYER2\t", SET_OFF, NULL };

	fresh();
	g_answer = "PLAYER2\ton=0";
	CHECK(!p2_start("fceumm", P2_HOTSPOT));
	CHECK(log_is(0, want) && p2_state_now() == P2_FAILED);
	CHECK(p2_link_on() == P2_NO_LINK && !strcmp(p2_join_url(), ""));
	p2_stop();
	CHECK(g_nlog == 2 && p2_state_now() == P2_OFF);
	/* No answer in time */
	fresh();
	g_answer = NULL;
	CHECK(!p2_start("fceumm", P2_CABLE) && p2_state_now() == P2_FAILED);
	CHECK(log_is(0, late) && p2_link_on() == P2_NO_LINK);
	p2_stop();
	CHECK(g_nlog == 3);
	/* An answer that is no PLAYER2 answer is none either */
	fresh();
	g_answer = "PLAYER2\tbuttons=0x01FD";
	CHECK(!p2_start("fceumm", P2_HOTSPOT));
	CHECK(log_is(0, late));
	/* No Diatom to send it to: nothing else is asked */
	fresh();
	g_resident_ok = false;
	CHECK(!p2_start("fceumm", P2_HOTSPOT) && p2_state_now() == P2_FAILED);
	CHECK(g_nlog == 1 && !strcmp(g_log[0], SET_ON) && p2_link_on() == P2_NO_LINK);
	/* The hotspot that will not start: Diatom turned off again at once, and
	 * the hotspot is still the link to close (hotspot_stop cleans up) */
	fresh();
	g_hotspot_ok = false;
	CHECK(!p2_start("fceumm", P2_HOTSPOT) && p2_state_now() == P2_FAILED);
	CHECK(p2_link_on() == P2_HOTSPOT);
	p2_stop();
	{
		static const char *const w[] = { SET_ON, "answer PLAYER2\t", "theme", "hotspot_start",
		                                 SET_OFF, "hotspot_stop", NULL };
		CHECK(log_is(0, w));
	}
	/* p2d that will not start on the cable: said by the page, no notice */
	fresh();
	g_spawn_fails = true;
	CHECK(!p2_start("fceumm", P2_CABLE) && p2_state_now() == P2_FAILED);
	CHECK(p2_link_on() == P2_CABLE);
	p2_stop();
	{
		static const char *const w[] = { SET_ON, "answer PLAYER2\t", "theme", "cable_up",
		                                 "mdns_start", P2D_USB, SET_OFF, "mdns_stop",
		                                 "cable_down", NULL };
		CHECK(log_is(0, w));
	}
}

/* However the game ends - Quit, a crash or Diatom gone, the power button,
 * the battery, a new game - the launcher says the game is over and calls
 * p2_stop, which removes the share's file first (a Diatom killed before it
 * could leaves it, and p2d tells its guests the game ended by the share
 * gone), then undoes the start in the reverse order; a second stop does
 * nothing. The page's stop, with the game going on, leaves the share to
 * Diatom. */
static void p2_stop_after_any_end(void)
{
	/* Up on the hotspot with p2d */
	{
		static const char *const want[] = { "unshare", "signal 4242 TERM", SET_OFF,
		                                    "hotspot_stop", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_HOTSPOT));
		g_hs = HOTSPOT_UP;
		ticks(100);
		at = g_nlog;
		p2_game_over();
		p2_stop();
		CHECK(log_is(at, want));
		CHECK(p2_state_now() == P2_OFF && p2_link_on() == P2_NO_LINK && !p2_starting());
		at = g_nlog;
		p2_game_over();
		p2_stop();
		CHECK(g_nlog == at);
	}
	/* Stopped from the page, the game going on */
	{
		static const char *const want[] = { "signal 4242 TERM", SET_OFF, "hotspot_stop", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_HOTSPOT));
		g_hs = HOTSPOT_UP;
		ticks(100);
		at = g_nlog;
		p2_stop();
		CHECK(log_is(at, want));
	}
	/* Ended while the hotspot was still coming up: no p2d to stop */
	{
		static const char *const want[] = { "unshare", SET_OFF, "hotspot_stop", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_HOTSPOT));
		ticks(300);
		at = g_nlog;
		p2_game_over();
		p2_stop();
		CHECK(log_is(at, want));
	}
	/* p2d ended by itself with 0 first (Diatom dropped the share as the game
	 * ended): the game's end, so the tick says nothing and sends nothing */
	{
		static const char *const want[] = { "unshare", SET_OFF, "hotspot_stop", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_HOTSPOT));
		g_hs = HOTSPOT_UP;
		g_guests = 1;
		ticks(200);
		at = g_nlog;
		g_alive = false;
		g_exit = 0;
		ticks(1000);
		CHECK(g_nlog == at);
		p2_game_over();
		p2_stop();
		CHECK(log_is(at, want) && p2_state_now() == P2_OFF);
	}
	/* p2d that does not go on SIGTERM gets SIGKILL a second later */
	{
		static const char *const want[] = { "unshare", "signal 4242 TERM", "signal 4242 KILL",
		                                    SET_OFF, "mdns_stop", "cable_down", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_CABLE));
		g_ignores_term = true;
		at = g_nlog;
		p2_game_over();
		p2_stop();
		CHECK(log_is(at, want));
		CHECK(g_kill_at - g_term_at >= 1000 && g_kill_at - g_term_at < 1100);
	}
	/* On the cable, a guest in */
	{
		static const char *const want[] = { "unshare", "signal 4242 TERM", SET_OFF, "mdns_stop",
		                                    "cable_down", NULL };
		int at;

		fresh();
		CHECK(p2_start("fceumm", P2_CABLE));
		g_guests = 1;
		ticks(200);
		at = g_nlog;
		p2_game_over();
		p2_stop();
		CHECK(log_is(at, want));
		at = g_nlog;
		p2_stop();
		CHECK(g_nlog == at);
	}
	/* Nothing on: nothing, the share's file included */
	fresh();
	p2_game_over();
	p2_stop();
	CHECK(g_nlog == 0);
}

/* The game's end says nothing: once the launcher says the game is over, the
 * ticks that still come (a wait panel's on the way to the shelf) neither
 * tell a guest's leaving nor touch Diatom; and the share gone during the
 * game (Diatom ending it) is the same */
static void game_end_is_quiet(void)
{
	int at;

	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	g_guests = 1;
	ticks(200);
	CHECK(p2_state_now() == P2_CONNECTED);
	at = g_nlog;
	p2_game_over();
	g_guests = -1;
	g_alive = false;
	ticks(1000);
	CHECK(g_nlog == at && p2_guests() == 0);
	p2_theme_changed();
	CHECK(g_nlog == at);
	/* The share gone before the launcher heard the game end */
	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	g_guests = 1;
	ticks(200);
	at = g_nlog;
	g_guests = -1;
	ticks(1000);
	CHECK(g_nlog == at && p2_guests() == 0);
	p2_stop();
	{
		static const char *const want[] = { "unshare", "signal 4242 TERM", SET_OFF, "mdns_stop",
		                                    "cable_down", NULL };
		CHECK(log_is(at, want));
	}
}

/* A notice when a guest's bit comes and when it goes, by player; bits past
 * the system's players are no player's */
static void guest_notices(void)
{
	static const char *const joined[] = { "notice 2 joined", NULL };
	static const char *const left[] = { "notice 2 left", NULL };
	int at;

	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	at = g_nlog;
	ticks(300);
	CHECK(g_nlog == at && p2_state_now() == P2_WAITING && p2_guests() == 0);
	g_guests = 1;
	ticks(200);
	CHECK(log_is(at, joined) && p2_state_now() == P2_CONNECTED && p2_guests() == 1);
	at = g_nlog;
	ticks(1000);
	CHECK(g_nlog == at);
	g_guests = 1 | 2;                         /* player 3: not on the NES */
	ticks(200);
	CHECK(g_nlog == at && p2_guests() == 1);
	/* Gone: said after 5 s of it, and the row says connected until then */
	g_guests = 0;
	ticks(200);
	CHECK(g_nlog == at && p2_state_now() == P2_CONNECTED && p2_guests() == 1);
	ticks(4600);
	CHECK(g_nlog == at && p2_guests() == 1);
	ticks(300);
	CHECK(log_is(at, left) && p2_state_now() == P2_WAITING && p2_guests() == 0);
	/* p2d crashed with a guest in: one notice that Player 2 stopped (its
	 * guest with it), Diatom off, and it failed */
	g_guests = 1;
	ticks(200);
	at = g_nlog;
	g_alive = false;
	g_exit = -1;
	ticks(100);
	{
		static const char *const want[] = { "notice stopped", SET_OFF, NULL };
		CHECK(log_is(at, want) && p2_state_now() == P2_FAILED && p2_guests() == 0);
	}
	at = g_nlog;
	ticks(1000);                              /* and nothing more from the tick */
	CHECK(g_nlog == at);
	p2_stop();
}

/* A guest's link that drops and comes back by itself (the page tries again
 * every 2 s): nothing said, the row connected throughout. An iPhone's did
 * right after it joined, and the handheld said "left" and "joined" over a
 * game nobody had left. A guest on the way out when Player 2 stops, or the
 * game ends, is not said to go either. */
static void blip_says_nothing(void)
{
	static const char *const joined[] = { "notice 2 joined", NULL };
	int at;

	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	at = g_nlog;
	g_guests = 1;
	ticks(200);
	CHECK(log_is(at, joined));
	at = g_nlog;
	g_guests = 0;                             /* the link drops */
	ticks(2300);
	CHECK(g_nlog == at && p2_guests() == 1 && p2_state_now() == P2_CONNECTED);
	g_guests = 1;                             /* and the page is back */
	ticks(200);
	CHECK(g_nlog == at && p2_guests() == 1);
	ticks(6000);                              /* and stays: still nothing */
	CHECK(g_nlog == at);
	g_guests = 0;                             /* gone again, then stopped */
	ticks(1000);
	p2_stop();
	{
		int i;
		bool said_left = false;

		for (i = at; i < g_nlog; i++)
			if (!strcmp(g_log[i], "notice 2 left")) said_left = true;
		CHECK(!said_left);
	}
	/* On the way out, then stopped and started again: the new start owes
	 * nobody a "left", and its first guest is said to join */
	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	g_guests = 1;
	ticks(200);
	g_guests = 0;
	ticks(1000);
	p2_stop();
	CHECK(p2_start("fceumm", P2_CABLE));
	at = g_nlog;
	ticks(6000);
	CHECK(g_nlog == at && p2_guests() == 0 && p2_state_now() == P2_WAITING);
	g_guests = 1;
	ticks(200);
	CHECK(log_is(at, joined) && p2_guests() == 1);
	p2_stop();
	/* Across the clock's wrap (a uint of milliseconds, 49 days): gone just
	 * before it, said gone 5 s later, just after it */
	fresh();
	g_clock = 0xFFFFF000u;                    /* 4 s before the wrap */
	CHECK(p2_start("fceumm", P2_CABLE));
	g_guests = 1;
	ticks(200);
	at = g_nlog;
	g_guests = 0;
	ticks(4500);                              /* past the wrap, 4.5 s gone */
	CHECK(g_nlog == at && p2_guests() == 1 && g_clock < 0x1000u);
	ticks(800);
	{
		static const char *const left[] = { "notice 2 left", NULL };
		CHECK(log_is(at, left) && p2_guests() == 0);
	}
	p2_stop();
	/* The game ends while a guest is on the way out: nothing said */
	fresh();
	CHECK(p2_start("fceumm", P2_CABLE));
	g_guests = 1;
	ticks(200);
	at = g_nlog;
	g_guests = 0;
	ticks(1000);
	p2_game_over();
	ticks(6000);
	{
		int i;
		bool said_left = false;

		for (i = at; i < g_nlog; i++)
			if (!strcmp(g_log[i], "notice 2 left")) said_left = true;
		CHECK(!said_left);
	}
	p2_stop();
}

/* The hotspot that failed to come up, or went: P2_FAILED, a notice that it
 * stopped, Diatom off at once, p2d stopped without waiting, and the hotspot
 * left to p2_stop, which blocks while the Wi-Fi comes back */
static void hotspot_failures(void)
{
	int at;

	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	at = g_nlog;
	g_hs = HOTSPOT_FAILED;
	ticks(100);
	{
		static const char *const want[] = { "notice stopped", SET_OFF, NULL };
		CHECK(log_is(at, want) && p2_state_now() == P2_FAILED && !p2_starting());
		CHECK(p2_link_on() == P2_HOTSPOT);
	}
	at = g_nlog;
	p2_stop();
	{
		static const char *const want[] = { "hotspot_stop", NULL };
		CHECK(log_is(at, want));
	}
	/* Up with p2d, then hostapd gone */
	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	g_hs = HOTSPOT_UP;
	ticks(100);
	at = g_nlog;
	g_hs = HOTSPOT_FAILED;
	ticks(100);
	{
		static const char *const want[] = { "notice stopped", "signal 4242 TERM", SET_OFF, NULL };
		CHECK(log_is(at, want) && p2_state_now() == P2_FAILED);
	}
	at = g_nlog;
	p2_stop();
	{
		static const char *const want[] = { "hotspot_stop", NULL };
		CHECK(log_is(at, want));
	}
	/* A start after a failure stops what was left first, and reads away
	 * Diatom's answer to the failure's on=0 */
	fresh();
	g_hotspot_ok = false;
	CHECK(!p2_start("fceumm", P2_HOTSPOT));
	g_hotspot_ok = true;
	at = g_nlog;
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	{
		static const char *const want[] = { "hotspot_stop", "waiting PLAYER2\ton=0", SET_ON,
		                                    "answer PLAYER2\t", "theme", "hotspot_start", NULL };
		CHECK(log_is(at, want));
	}
	p2_stop();
}

/* A start after a stop or a failure takes Diatom's answer to its own on=1.
 * The stop's or the failure's on=0 was answered while nothing read Diatom's
 * lines (the game paused under the page, or the in-game menu), so that
 * PLAYER2 on=0 waits ahead of the new one: read as this start's answer, the
 * start failed and played the deny sound while Diatom went on sharing every
 * frame with nobody. */
static void restart_reads_its_own_answer(void)
{
	static const char *const again_hot[] = { "waiting PLAYER2\ton=0", SET_ON, "answer PLAYER2\t",
	                                         "theme", "hotspot_start", NULL };
	int at;

	/* The page's A, A again: start, stop, start */
	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	g_hs = HOTSPOT_UP;
	ticks(100);
	p2_stop();
	CHECK(!g_diatom_on && g_queued == 1);
	at = g_nlog;
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	CHECK(log_is(at, again_hot));
	CHECK(p2_state_now() == P2_WAITING && g_diatom_on && g_queued == 0);
	p2_stop();
	CHECK(!g_diatom_on);
	/* The hotspot that did not come up (the tick's failure), then A */
	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	g_hs = HOTSPOT_FAILED;
	ticks(100);
	CHECK(p2_state_now() == P2_FAILED && !g_diatom_on && g_queued == 1);
	g_hs = HOTSPOT_STARTING;
	at = g_nlog;
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	{
		static const char *const want[] = { "hotspot_stop", "waiting PLAYER2\ton=0", SET_ON,
		                                    "answer PLAYER2\t", "theme", "hotspot_start", NULL };
		CHECK(log_is(at, want));
	}
	CHECK(p2_state_now() == P2_WAITING && g_diatom_on);
	/* p2d that did not start on the cable, then A */
	fresh();
	g_spawn_fails = true;
	CHECK(!p2_start("fceumm", P2_CABLE) && !g_diatom_on && g_queued == 1);
	g_spawn_fails = false;
	at = g_nlog;
	CHECK(p2_start("fceumm", P2_CABLE));
	{
		static const char *const want[] = { "mdns_stop", "cable_down", "waiting PLAYER2\ton=0", SET_ON,
		                                    "answer PLAYER2\t", "theme", "cable_up", "mdns_start",
		                                    P2D_USB, NULL };
		CHECK(log_is(at, want));
	}
	CHECK(p2_state_now() == P2_WAITING && g_diatom_on);
	/* More than one waiting: a Diatom that answered a start's on=1 only
	 * after its time, and then the on=0 that start sent it. Every one is
	 * read away, and the next start is what Diatom says to it. */
	fresh();
	g_answer = NULL;
	CHECK(!p2_start("fceumm", P2_CABLE));
	g_answer = "PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2";
	g_queue[g_queued++] = g_answer;
	g_queue[g_queued++] = "PLAYER2\ton=0";
	at = g_nlog;
	CHECK(p2_start("fceumm", P2_CABLE) && g_diatom_on && g_queued == 0);
	CHECK(at + 2 < g_nlog && !strcmp(g_log[at], "waiting PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2") &&
	      !strcmp(g_log[at + 1], "waiting PLAYER2\ton=0") && !strcmp(g_log[at + 2], SET_ON));
	p2_stop();
	/* Nothing waiting: nothing read, the start as it always was */
	fresh();
	CHECK(p2_start("fceumm", P2_HOTSPOT) && g_nlog == 4 && !strcmp(g_log[0], SET_ON));
	p2_stop();
}

/* ---- on the Wi-Fi network the handheld has joined ---------------------- */

/* Diatom, the theme, then the name on the network's address and p2d there
 * with the game's PIN, at once when the handheld has the address: no
 * hotspot, no cable's link, no DNS, and the radio left as it is by the stop */
static void start_order_network(void)
{
	static const char *const want[] = { SET_ON, "answer PLAYER2\t", "theme", "net_mdns " NET_ADDR,
	                                    P2D_NET, NULL };
	static const char *const joined[] = { "notice 2 joined", NULL };
	static const char *const stop[] = { "signal 4242 TERM", SET_OFF, "mdns_stop", NULL };

	int looks;

	fresh();
	CHECK(p2_start("fceumm", P2_NETWORK));
	CHECK(log_is(0, want));
	CHECK(p2_state_now() == P2_WAITING && p2_link_on() == P2_NETWORK);
	CHECK(!p2_starting() && !p2_joining());
	CHECK(!strcmp(p2_pin(), "4071") && g_pins == 1);
	CHECK(!strcmp(p2_join_url(), "http://" NET_ADDR "/play/"));
	CHECK(!strcmp(p2_join_code(), "http://" NET_ADDR "/play/#4071"));
	/* A guest comes; the address looked at once a second, the same each
	 * time, says nothing */
	looks = g_net_looks;
	g_guests = 1;
	ticks(3000);
	CHECK(log_is(5, joined) && p2_state_now() == P2_CONNECTED);
	CHECK(g_net_looks - looks == 3);
	p2_stop();
	CHECK(log_is(6, stop));
	CHECK(p2_state_now() == P2_OFF && p2_link_on() == P2_NO_LINK);
	CHECK(!strcmp(p2_join_url(), "") && !strcmp(p2_join_code(), ""));
	/* p2d that will not start: a failed start, the share told off */
	fresh();
	g_spawn_fails = true;
	CHECK(!p2_start("fceumm", P2_NETWORK) && p2_state_now() == P2_FAILED);
	{
		static const char *const w[] = { SET_ON, "answer PLAYER2\t", "theme", "net_mdns " NET_ADDR,
		                                 P2D_NET, SET_OFF, NULL };
		CHECK(log_is(0, w));
	}
	p2_stop();
	CHECK(g_nlog == 7 && !strcmp(g_log[6], "mdns_stop"));
	/* A name that would not start: p2d all the same, the name not asked
	 * again (wlan0 had its address: nothing later mends it), and nothing
	 * to take away at the stop */
	fresh();
	g_mdns_ok = false;
	CHECK(p2_start("fceumm", P2_NETWORK) && log_is(0, want));
	ticks(3000);
	CHECK(g_nlog == 5 && p2_state_now() == P2_WAITING);
	p2_stop();
	{
		static const char *const w[] = { "signal 4242 TERM", SET_OFF, NULL };
		CHECK(log_is(5, w));
	}
}

/* The PIN is the game's: made at the first start on the network, the same
 * after a stop and a start (a friend's page that comes back plays again by
 * itself), never on the hotspot's p2d or code, gone with the game, Player 2
 * on or not, and a new one in the next game. With no randomness to make
 * one, nothing starts, Diatom not even asked. */
static void pin_is_the_games(void)
{
	static const char *const none[] = { NULL };

	fresh();
	CHECK(!strcmp(p2_pin(), "") && !strcmp(p2_join_code(), ""));
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "4071"));
	p2_stop();
	CHECK(!strcmp(p2_pin(), "4071") && !strcmp(p2_join_code(), ""));
	CHECK(p2_start("fceumm", P2_NETWORK));
	CHECK(!strcmp(g_log[g_nlog - 1], P2D_NET) && g_pins == 1);
	p2_stop();
	/* The hotspot in the same game: its p2d asks for nothing */
	CHECK(p2_start("fceumm", P2_HOTSPOT));
	g_hs = HOTSPOT_UP;
	ticks(100);
	CHECK(!strcmp(g_log[g_nlog - 1], P2D_HOT) && !strcmp(p2_join_code(), ""));
	p2_stop();
	/* Over with Player 2 off: gone, and the next game's is another */
	p2_game_over();
	CHECK(!strcmp(p2_pin(), ""));
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "5182") && g_pins == 2);
	CHECK(strstr(g_log[g_nlog - 1], "--pin 5182") != NULL);
	/* Over with it on: gone at once, before the stop */
	p2_game_over();
	CHECK(!strcmp(p2_pin(), "") && !strcmp(p2_join_code(), ""));
	p2_stop();
	/* No randomness: no start, nothing asked of anything */
	fresh();
	g_pin_ok = false;
	CHECK(!p2_start("fceumm", P2_NETWORK) && p2_state_now() == P2_FAILED);
	CHECK(log_is(0, none) && !strcmp(p2_pin(), "") && p2_link_on() == P2_NO_LINK);
	p2_stop();
	CHECK(g_nlog == 0 && p2_state_now() == P2_OFF);
	g_pin_ok = true;
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "4071"));
	p2_stop();
}

/* p2d's count of wrong PINs lasts as long as the PIN: a new PIN takes the
 * old count away before anything is asked, a stop and a start after wrong
 * ones keeps the PIN and its count (p2d goes on from it), and one that
 * reached P2_WRONG_MAX gets a new PIN at the next start, in the code too. A
 * restart with none keeps the PIN, so a friend's page comes back by itself.
 * A count that cannot be taken away starts nothing. */
static void pin_count_lasts(void)
{
	static const char *const none[] = { NULL };

	fresh();
	g_wrong = 4;                       /* a file the last game left */
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "4071"));
	CHECK(g_wrong_clears == 1 && g_wrong == 0);
	CHECK(g_wrong_clear_at >= 0 && !strcmp(g_log[g_wrong_clear_at], SET_ON));
	CHECK(!strcmp(g_log[g_nlog - 1], P2D_NET));
	p2_stop();
	/* Wrong ones, then a stop and a start: the same PIN, the count kept */
	g_wrong = 7;
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "4071"));
	CHECK(g_wrong_clears == 1 && g_wrong == 7 && g_pins == 1);
	CHECK(!strcmp(g_log[g_nlog - 1], P2D_NET));
	p2_stop();
	/* P2_WRONG_MAX: a new PIN, its count none, before Diatom is asked */
	g_wrong = P2_WRONG_MAX;
	g_nlog = 0;
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "5182") && g_pins == 2);
	CHECK(g_wrong_clears == 2 && g_wrong == 0);
	CHECK(g_wrong_clear_at >= 0 && !strcmp(g_log[g_wrong_clear_at], SET_ON));
	CHECK(strstr(g_log[g_nlog - 1], "--pin 5182 --wrong /tmp/zyperos-p2-wrong") != NULL);
	CHECK(!strcmp(p2_join_code(), "http://" NET_ADDR "/play/#5182"));
	p2_stop();
	/* A clean stop and start: the new PIN kept */
	CHECK(p2_start("fceumm", P2_NETWORK) && !strcmp(p2_pin(), "5182") && g_wrong_clears == 2);
	p2_stop();
	/* The hotspot never reads it, nor makes a PIN */
	g_wrong = P2_WRONG_MAX;
	CHECK(p2_start("fceumm", P2_HOTSPOT) && !strcmp(p2_pin(), "5182") && g_wrong_clears == 2);
	p2_stop();
	/* A count that stays: nothing starts, no PIN kept */
	fresh();
	g_wrong = P2_WRONG_MAX;
	g_wrong_clear_ok = false;
	CHECK(!p2_start("fceumm", P2_NETWORK) && p2_state_now() == P2_FAILED);
	CHECK(log_is(0, none) && !strcmp(p2_pin(), "") && p2_link_on() == P2_NO_LINK);
	p2_stop();
	g_wrong_clear_ok = true;
	CHECK(p2_start("fceumm", P2_NETWORK) && g_wrong == 0 && g_wrong_clears == 1);
	p2_stop();
}

/* Back from the handheld's own Wi-Fi the network has no address yet: p2d
 * once it has, the address looked at four times a second, not every tick,
 * and "Starting" meanwhile (p2_joining); the failure after 30 s, said once
 * over the game; a stop or the game's end first, and no p2d after them */
static void network_joins(void)
{
	static const char *const begun[] = { SET_ON, "answer PLAYER2\t", "theme", NULL };
	static const char *const there[] = { "net_mdns " NET_ADDR, P2D_NET, NULL };
	static const char *const gone[] = { "notice stopped", SET_OFF, NULL };
	int looks;

	fresh();
	g_net[0] = '\0';
	CHECK(p2_start("fceumm", P2_NETWORK));
	CHECK(log_is(0, begun));
	CHECK(p2_joining() && !p2_starting() && p2_state_now() == P2_WAITING && p2_link_on() == P2_NETWORK);
	CHECK(!strcmp(p2_join_url(), "") && !strcmp(p2_join_code(), "") && !strcmp(p2_pin(), "4071"));
	looks = g_net_looks;
	ticks(3000);
	CHECK(g_nlog == 3 && p2_joining() && g_net_looks - looks == 10);
	snprintf(g_net, sizeof g_net, "%s", NET_ADDR);
	ticks(300);
	CHECK(log_is(3, there) && !p2_joining() && p2_state_now() == P2_WAITING);
	CHECK(!strcmp(p2_join_code(), "http://" NET_ADDR "/play/#4071"));
	p2_stop();

	/* Never back */
	fresh();
	g_net[0] = '\0';
	CHECK(p2_start("fceumm", P2_NETWORK));
	ticks(29700);
	CHECK(g_nlog == 3 && p2_state_now() == P2_WAITING && p2_joining());
	ticks(600);
	CHECK(log_is(3, gone) && p2_state_now() == P2_FAILED && !p2_joining());
	CHECK(p2_link_on() == P2_NETWORK);
	ticks(5000);
	CHECK(g_nlog == 5);
	p2_stop();
	CHECK(g_nlog == 5 && p2_state_now() == P2_OFF);

	/* Stopped while it joins, then the address: nothing after the stop */
	fresh();
	g_net[0] = '\0';
	CHECK(p2_start("fceumm", P2_NETWORK));
	ticks(500);
	p2_stop();
	CHECK(g_nlog == 4 && !strcmp(g_log[3], SET_OFF) && !p2_joining());
	snprintf(g_net, sizeof g_net, "%s", NET_ADDR);
	ticks(1000);
	CHECK(g_nlog == 4);

	/* The game over while it joins: no p2d after it */
	fresh();
	g_net[0] = '\0';
	CHECK(p2_start("fceumm", P2_NETWORK));
	ticks(500);
	p2_game_over();
	snprintf(g_net, sizeof g_net, "%s", NET_ADDR);
	ticks(1000);
	CHECK(g_nlog == 3 && !p2_joining());
	p2_stop();
	{
		static const char *const w[] = { "unshare", SET_OFF, NULL };
		CHECK(log_is(3, w));
	}
}

/* The network's address gone, or another one (DHCP gave a new lease): p2d
 * is bound to the old one and a friend's page cannot follow, so it fails,
 * said once over the game, p2d told to go and Diatom off at once; the
 * stop takes the name away and leaves the Wi-Fi as it is */
static void network_failures(void)
{
	static const char *const want[] = { "notice stopped", "signal 4242 TERM", SET_OFF, NULL };
	static const char *const stop[] = { "mdns_stop", NULL };
	int at;

	fresh();
	CHECK(p2_start("fceumm", P2_NETWORK));
	g_guests = 1;
	ticks(200);
	at = g_nlog;
	g_net[0] = '\0';
	ticks(1000);
	CHECK(log_is(at, want) && p2_state_now() == P2_FAILED && p2_guests() == 0);
	ticks(3000);
	CHECK(g_nlog == at + 3);
	at = g_nlog;
	p2_stop();
	CHECK(log_is(at, stop) && p2_state_now() == P2_OFF);

	fresh();
	CHECK(p2_start("fceumm", P2_NETWORK));
	ticks(200);
	at = g_nlog;
	snprintf(g_net, sizeof g_net, "%s", "192.168.1.80");
	ticks(1000);
	CHECK(log_is(at, want) && p2_state_now() == P2_FAILED);
	at = g_nlog;
	p2_stop();
	CHECK(log_is(at, stop));
}

/* The theme file once more when the theme changes, only while it is on */
static void theme_follows(void)
{
	fresh();
	p2_theme_changed();
	CHECK(g_nlog == 0);
	CHECK(p2_start("fceumm", P2_CABLE));
	g_nlog = 0;
	p2_theme_changed();
	CHECK(g_nlog == 1 && !strcmp(g_log[0], "theme"));
	p2_stop();
	g_nlog = 0;
	p2_theme_changed();
	CHECK(g_nlog == 0);
}

int main(void)
{
	/* p2.c's lines are the launcher's log; the check says only what failed */
	if (!freopen("/dev/null", "w", stderr)) return 1;
	p2_use(&FAKE);
	offered_only_on_nes();
	link_choice();
	join_urls();
	answers();
	start_order_hotspot();
	start_order_cable();
	cable_waits_for_its_address();
	refused();
	p2_stop_after_any_end();
	game_end_is_quiet();
	guest_notices();
	blip_says_nothing();
	hotspot_failures();
	restart_reads_its_own_answer();
	theme_follows();
	ways_kept();
	start_order_network();
	pin_is_the_games();
	pin_count_lasts();
	network_joins();
	network_failures();
	same_systems();
	same_buttons();
	same_said();
	if (fails) { printf("p2: %d failed\n", fails); return 1; }
	printf("p2: ok\n");
	return 0;
}
