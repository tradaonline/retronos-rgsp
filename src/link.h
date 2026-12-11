/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_LINK_H
#define ZYPEROS_LINK_H

/* The Link Cable: a Game Boy or Game Boy Color game on two handhelds (two
 * Pixel 2s, two Bricks, or one of each), linked as by the cable, over the
 * handhelds' own Wi-Fi (DESIGN.md 11.72).
 *
 *   Gambatte    the link itself: its network Game Link, one handheld the
 *               server and the other its client, two bytes each way a
 *               transfer (mk/patches/gambatte-link.patch makes it safe to
 *               lose). Turned on by its core options, which Diatom takes
 *               while the game is paused (SETOPT) and the core reads as the
 *               game goes on.
 *   the host    makes its own network, as Player 2 does (src/hotspot.h), a
 *               name of its own (Retronos-Link-, its model and its radio's
 *               last two bytes) and a code of four digits made new from the
 *               kernel's random each time it hosts ("4821"), which its page
 *               shows; the network's WPA2 password is the code behind a
 *               fixed prefix (link_passphrase), as WPA2 wants eight
 *               characters at least
 *   the joiner  finds that name in a Wi-Fi scan, the player types the four
 *               digits the host shows, and it joins for the game's time
 *               (nothing saved); its Wi-Fi comes back as it was
 *
 * Four digits are quick to type, and I chose them knowing what they
 * cost: someone near who captures the handshake tries the ten thousand
 * codes offline in seconds. So the link's network carries nothing else of
 * the launcher's: the beat binds the link's own address alone, and while
 * the link holds the radio (link_holds_radio) Developer Mode's SSH over
 * Wi-Fi and its retronosflip.local stop (src/sshlink.h's `link` fact). File
 * Transfer's server and Player 2's p2d never run with it (no File Transfer
 * in a game, no Player 2 on a Game Boy), and the kernel has no netfilter
 * for a firewall (plastron's linux.config: CONFIG_NETFILTER is not set).
 *   this file   the two launchers' own word to each other, a datagram on
 *               LINK_BEAT_PORT: hello and welcome, a beat every half second
 *               while linked, and bye. The beat is how a lost link is told:
 *               no beat for LINK_LOST_MS is the other one gone (out of
 *               range, off), said once over the game and its socket cut
 *               (link_ops's cut), so a core waiting on the other in its
 *               read is let go at once. The core's link stays on: the core
 *               holds its game as it reads the link's end (PAUSED
 *               for=linklost), and the player chooses Link Again, Keep
 *               Playing or Quit (link_lost_ask, src/link_screen.h); Keep
 *               Playing ends the link (link_stop). The launchers keep
 *               beating while their game is paused, so a menu is never a
 *               lost link. On the cable, the cable out is the link lost at
 *               once (link_ops's cable_out).
 *
 * A menu on one pauses both games (DESIGN.md 11.72): Gambatte's link waits
 * for the other's answer inside the game's frame, so a game whose other one
 * paused stood still in that wait, and ten seconds later the patch's timeout
 * read the cable as pulled and the game reset itself (Double Dragon II on an
 * R36S, the Pixel 2's menu open). Now the paused one's core says HOLD in the
 * link's own stream and GO when it goes on (mk/patches/gambatte-link.patch),
 * the other's Diatom pauses in that wait (PAUSED for=link) until GO, and its
 * launcher says the other one paused. Only when both speak it: each hello
 * and welcome says "pause" (LINK_FEATURE_PAUSE), and the core's option for
 * it (gambatte_gb_link_pause) is on only when the other one's said it. A
 * handheld on an older ZyperOS says nothing, and is sent no HOLD.
 *
 * Or over one USB-C cable between two Pixel 2s, with no code and no Wi-Fi
 * adapter (LINK_CABLE, since 2026-11-22; plat_link_cable: the
 * Brick's port has no USB host, so its link is the Wi-Fi's alone). The Pixel 2's port has
 * no Type-C controller its software can talk to: its CC lines take either
 * side by themselves (a Mac's port met them on either, 2026-11-10), so on
 * a cable between two Pixel 2s each plug makes one of them the side that
 * gives power (plastron's usbrole: a plug that wants power) and the other
 * the side that waits for it, which sees nothing on its port at all until
 * it is fed. Which one is which is the plug's, not the player's. So the one
 * that gives power joins, first (link_cable_side, LINK_SIDE_GIVES): Join
 * makes its port the USB host for that plug (the USB Accessory answer,
 * through usbrole's safety rules, which never let both ends give power)
 * and it powers the other; fed, the other sees a computer's port on its
 * cable (LINK_SIDE_TAKES), and Host there binds the cable's network gadget
 * (NCM, at the host's own address, cableid.h), as USB File Transfer does.
 * Host first can never work: the side that gives power has no gadget the
 * other could feed, and the other has no cable to host on yet. The joiner
 * meets that network as it meets a phone's (cdc_ncm, src/phonelink.h),
 * takes the one address the host's udhcpd gives, and says hello to the
 * other end of that address's /30, the host's, until the host answers, for
 * as long as the port gives power: the other player may still be on the way
 * to Host. Each handheld's address is its own, so the joiner never knows the
 * host's before its lease says it. The rest is the Wi-Fi's: the same hello, beat and options. The
 * cable is a closed link: nobody else is on it.
 *
 * Started from the in-game menu's Link Cable row over the paused game, on
 * for the rest of the game; every end of the game ends it (link_stop).
 *
 * No SDL and no system calls of its own: every process, network and
 * protocol action goes through link_ops, which src/link_screen.c fills with
 * the real ones and tools/link-check.c with fakes. */

#include <stdbool.h>

/* ---- what is fixed ------------------------------------------------------- */

/* The core the link is on (Gambatte's network Game Link; mGBA has none) */
#define LINK_CORE        "gambatte"
/* The host's address on its own network: the hotspot's (src/captive.h).
 * On the USB-C cable the host is the cable's network gadget, at its own
 * address (link_use_cable_self), and the joiner learns it from its lease. */
#define LINK_HOST_ADDR   "10.42.1.1"
/* Gambatte's port (its first, gambatte_gb_link_network_port), and the
 * launchers' beside it */
#define LINK_GAME_PORT   "56400"
#define LINK_BEAT_PORT   56399
/* The network's name: this, then the host's own name ("Retronos-Link-Pixel
 * 2 7F2A"), so a joiner lists a Brick as a Brick */
#define LINK_SSID_PREFIX "Retronos-Link-"
/* How a handheld is named to the other one: its model, as the profile's
 * short_name says it (link_use_model: "Pixel 2", "Brick"), a space and the
 * last two bytes of its address ("Pixel 2 7F2A"). The model at most
 * LINK_MODEL_MAX bytes, so the network's name fits WPA2's 32: the prefix's
 * 14, the model's 13, a space and 4. */
#define LINK_MODEL_MAX   13

#define LINK_SSID_MAX    33
#define LINK_NAME_MAX    24
#define LINK_PASS_MAX    16
#define LINK_GAME_MAX    96
#define LINK_LINE_MAX    96
#define LINK_HOSTS_MAX   6
#define LINK_ADDR_MAX    16
/* A hello's or welcome's fifth field, what its link knows */
#define LINK_WORDS_MAX   32

/* A beat every LINK_BEAT_MS; none for LINK_LOST_MS is a lost link. Six
 * seconds: a launcher blocked as long as a hotspot's start or a state's save
 * is not a lost link. The core has no wait of its own any more: a core
 * waiting on the other in its read is let go when the link is lost (its
 * socket cut, link_ops's cut), and a paused other one says HOLD. */
#define LINK_BEAT_MS     500
#define LINK_LOST_MS     6000

/* Offered for a game of a system whose cores (`cores`, systems.cfg's comma
 * list: the Game Boy's and the Game Boy Color's "mgba,gambatte") have
 * Gambatte, whichever of them the game runs on, on a device with the
 * hotspot it is built on (`device`: plat_link_wifi, the Pixel 2 and the
 * Brick). My
 * decision of 2026-11-27: the row on mGBA too, which asks to restart the
 * game on Gambatte (CQ_LINK_GAMBATTE) before the page. */
bool link_offered(const char *cores, bool device);
/* The game runs on the link's core already: the page opens at once */
bool link_on_core(const char *core);

/* ---- the pure parts, for the check --------------------------------------- */

/* The last two bytes of an adapter's address ("aa:bb:cc:dd:7f:2a") as four
 * capitals, "7F2A"; "0000" for an address that is not one */
void link_tail(const char *mac, char out[5]);
/* With no adapter in (the USB-C cable), the handheld's own serial names it:
 * `mac` when it is an adapter's address, else one made from the last four
 * hex digits of `serial` ("0x8a6f1c2d" or "b0e3...1c2d": "00:00:00:00:1c:2d"),
 * so link_tail reads "1C2D" and the cable's host is no "Pixel 2 0000".
 * False, and `out` empty, when neither is one. */
bool link_mac_or_serial(const char *mac, const char *serial, char *out, unsigned n);
/* The network's name for a handheld's name, "Retronos-Link-Pixel 2 7F2A" */
void link_ssid(const char *name, char *out, unsigned n);
/* A handheld's name for its model and tail, "Pixel 2 7F2A", "Brick 0C11";
 * a model of none, or longer than LINK_MODEL_MAX or with a tab or a byte
 * that is no printable ASCII, is "Retronos" */
void link_name(const char *model, const char *tail, char *out, unsigned n);
/* The name of the handheld whose network `ssid` is, "Pixel 2 7F2A": the
 * prefix, a model (printable ASCII, LINK_MODEL_MAX at most), a space and
 * four capital hex digits. False for a network that is no link's. */
bool link_name_of_ssid(const char *ssid, char *out, unsigned n);
/* A code as the player typed it, as the host made it: four digits, spaces
 * and dashes dropped ("48 21" is "4821"). False, and `out` empty, for
 * anything else: no code the host makes. A security review of this
 * feature found its first password made from the network's name, which
 * anybody near could make too; the code is random now, and only the person
 * holding the other handheld sees it. */
bool link_code_typed(const char *typed, char *out, unsigned n);
/* The network's WPA2 password for a code: "zyperlink" and the four digits,
 * thirteen characters, as WPA2 wants eight at least. Both handhelds make
 * the same from the code; nothing of it comes from the network's name. */
void link_passphrase(const char *code, char *out, unsigned n);

/* An IPv4 address as the twelve digits Gambatte's server address options
 * take, three an octet ("10.42.1.1": 0 1 0, 0 4 2, 0 0 1, 0 0 1); false for
 * anything that is not four octets of 0 to 255 */
bool link_ip_digits(const char *addr, char digits[12]);

/* Both addresses in one /24 (the host's network's) */
bool link_same_net(const char *a, const char *b);

typedef enum { LINK_ROLE_OFF, LINK_ROLE_SERVER, LINK_ROLE_CLIENT } link_role;

/* What the two meet on: the host's Wi-Fi network (an adapter in each), or
 * one USB-C cable between them; none with neither */
typedef enum { LINK_NONE, LINK_WIFI, LINK_CABLE } link_medium;
/* Which a start takes now: an adapter in is the Wi-Fi (the port holds it,
 * so there is no cable); else the cable when another device is on the port
 * (`cable_peer`: a plug that wants power, the port a host for one, or a
 * port that powers this one with data) */
link_medium link_medium_of(bool adapter_in, bool cable_peer);

/* This end of the USB-C cable, as the port tells it (see the top): the side
 * that gives power (`wants_power`, usbrole's plug that may be asked about,
 * or `host_now`, the port a host already), which joins; the side fed with
 * data (`fed_by_data`, a computer's port, SDP or CDP), which hosts; or
 * nothing seen (a Pixel 2 waiting to be fed looks like no cable). */
typedef enum { LINK_SIDE_NONE, LINK_SIDE_GIVES, LINK_SIDE_TAKES } link_side;
link_side link_cable_side(bool wants_power, bool host_now, bool fed_by_data);
/* Whether `side` may start Host (`host`) or Join on the cable: Join on the
 * side that gives power, Host on the side fed; the other choice can never
 * meet a Pixel 2 and is refused before it starts */
bool link_cable_choice_ok(link_side side, bool host);

/* The SETOPT lines to Diatom for `role`, into `lines`: the mode, and for the
 * server and the client the port, the twelve digits of `addr` (the
 * server's own, the client's host's), whether the core says HOLD and GO
 * (`pause`: the other one's hello or welcome said LINK_FEATURE_PAUSE) and
 * whether it numbers its transfers (`numbers`: it said
 * LINK_FEATURE_NUMBERS), sixteen in all; off is the mode alone ("Not
 * Connected"). Their count, or 0 when `addr` is no address or `max` is too
 * few. */
int link_opt_lines(link_role role, const char *addr, bool pause, bool numbers,
                   char lines[][LINK_LINE_MAX], int max);

/* The launchers' datagrams, one line of tab-separated words:
 * "ZLINK1\t<kind>\t<name>\t<game>", and a hello and a welcome from
 * 1.1.1-rc.10 on a fifth, what this one's link knows, words with a space
 * between ("pause numbers"). The game is the title the other one plays
 * (the host's in its welcome, the joiner's in its hello), for the log; tabs
 * and line ends in it and in the words become spaces. An older launcher
 * reads the fourth field up to its tab and never sees the fifth, and sends
 * none, so a link with one has no words: the old behavior, never a HOLD
 * and never a numbered transfer; one that says "pause" alone gets HOLD and
 * GO and plain transfers. */
typedef enum { LINK_MSG_NONE, LINK_MSG_HELLO, LINK_MSG_WELCOME, LINK_MSG_BUSY,
               LINK_MSG_BEAT, LINK_MSG_BYE } link_msg;
/* What this one's link knows, in its hello and welcome: its Gambatte says
 * HOLD when its game pauses and GO when it goes on, and waits on the
 * other's (mk/patches/gambatte-link.patch) */
#define LINK_FEATURE_PAUSE "pause"
/* ...and its Gambatte numbers a transfer, and reads the other's numbers: a
 * transfer made again on a link made again (Link Again) is never taken
 * twice (mk/patches/gambatte-link.patch). The core of one that does not
 * say it (an older ZyperOS) is sent plain transfers, as before. */
#define LINK_FEATURE_NUMBERS "numbers"
/* All of them, as a hello and a welcome say them */
#define LINK_FEATURES LINK_FEATURE_PAUSE " " LINK_FEATURE_NUMBERS
/* The datagram into `out`, `words` its fifth field (NULL for none); its
 * length, 0 when it does not fit */
unsigned link_wire(link_msg kind, const char *name, const char *game, const char *words,
                   char *out, unsigned n);
/* `buf` (`len` bytes, not terminated) read: LINK_MSG_NONE for anything that
 * is not one. `name`, `game` and `words` (the fifth field, "" for none)
 * may be NULL. */
link_msg link_wire_read(const char *buf, unsigned len, char *name, unsigned namen,
                        char *game, unsigned gamen, char *words, unsigned wordsn);
/* `word` is one of `words` ("pause" in "pause x"), whole */
bool link_word(const char *words, const char *word);

/* ---- what it is done with ------------------------------------------------ */

typedef enum {
	LINK_OFF,
	LINK_HOST_STARTING,   /* the host's network is coming up */
	LINK_HOST_WAITING,    /* it is up; waiting for the other's hello */
	LINK_JOIN_LOOKING,    /* scanning for hosts, the list as it is found */
	LINK_JOIN_JOINING,    /* on a host's network, an address on its way */
	LINK_JOIN_ASKING,     /* saying hello to the host */
	LINK_LINKED,
	LINK_LOST,            /* the other one went; what is up stays for link_stop */
	LINK_FAILED           /* a start that did not work: link_failure says why */
} link_state;

typedef enum {
	LINK_FAIL_NONE,
	LINK_FAIL_NETWORK,    /* the hotspot or a scan would not start */
	LINK_FAIL_JOIN,       /* the host's network could not be joined: most
	                       * likely a wrong code */
	LINK_FAIL_CODE,       /* what was typed is no code */
	LINK_FAIL_CABLE,      /* the cable's port would not be the host, or
	                       * stopped giving power (the cable out); or the
	                       * host's address never came on its gadget */
	LINK_FAIL_ANSWER,     /* on its network, and the host did not answer */
	LINK_FAIL_BUSY,       /* the host is linked with another */
	LINK_FAIL_GAME        /* Diatom would not take the options */
} link_failure;

/* What a notice over the game says: linked with the other one, the link
 * lost (no beat), or the other one left it (its bye: it stopped, or its
 * game ended) */
typedef enum { LINK_NEWS_LINKED, LINK_NEWS_LOST, LINK_NEWS_LEFT } link_news;

typedef struct {
	/* One protocol line to Diatom, as plat_resident_line sends it */
	bool (*resident)(const char *line);
	/* A new code, four digits from the kernel's random, each of the ten
	 * thousand as likely ("0093" too); false when there was no randomness */
	bool (*code)(char *out, unsigned n);
	/* The hotspot under a name and password of this file's, without its own
	 * DNS; its poll (a hotspot_state); its stop, which brings the Wi-Fi back
	 * (a second or two: only link_stop asks it) */
	bool (*hotspot_start)(const char *ssid, const char *pass);
	int  (*hotspot_poll)(void);
	void (*hotspot_stop)(void);
	/* A Wi-Fi scan not waited for, as wifi_scan_start, _poll and _take:
	 * the networks' names into `ssids`, their count */
	bool (*scan_start)(void);
	int  (*scan_poll)(void);
	int  (*scan_take)(char ssids[][LINK_SSID_MAX], int max);
	/* The host's network joined for the game's time, nothing saved: the
	 * start (false when it could not even ask), its poll (1 once an address
	 * is in hand, into `addr`; 0 not yet; -1 failed) and its end, the Wi-Fi
	 * as it was before the scan (blocking: only link_stop asks it, after a
	 * join or a scan alone) */
	bool (*join_start)(const char *ssid, const char *pass);
	int  (*join_poll)(char *addr, unsigned n);
	void (*join_end)(void);
	/* A datagram socket on `addr` (NULL for any) and `port` (0 for any),
	 * never blocking: its handle, or -1. A send to `addr`:`port`; a receive,
	 * its length or 0 for none waiting, the sender's address into `from`. */
	int  (*udp_open)(const char *addr, int port);
	bool (*udp_send)(int s, const char *addr, int port, const char *buf, unsigned len);
	int  (*udp_recv)(int s, char *buf, unsigned n, char *from, unsigned fromn);
	void (*udp_close)(int s);
	/* The cable. The host's end: the network gadget bound (true when it
	 * is) and let go after. The joiner's end: the port asked to be the host
	 * for the plug on it (false when usbrole may not: something gives power
	 * already, or nothing wants it), the network on it polled (1 once an
	 * address is in hand, into `addr`, with the other end of its /30, the
	 * host's, into `host`; 0 not yet; -1 none can come: the port no longer
	 * gives power, the cable out), and the end */
	bool (*cable_host_up)(void);
	void (*cable_host_down)(void);
	bool (*cable_join_start)(void);
	int  (*cable_join_poll)(char *addr, unsigned n, char *host, unsigned hn);
	void (*cable_join_end)(void);
	unsigned (*now)(void);
	/* A notice over the game; `peer` the other one's name */
	void (*notice)(link_news what, const char *peer);
	/* While linked on the cable: the cable out, read at once. The host's
	 * end (`host`): no power comes in any more, so its gadget has nobody;
	 * the joiner's: the port gives no power, or the other's network on it
	 * went (an R36S's port stays a host with nothing on it) */
	bool (*cable_out)(bool host);
	/* The game's own link socket cut in the kernel (src/linknet.h's
	 * linknet_cut on Gambatte's port), so a core waiting in its read on the
	 * other one is let go at once: that connection alone, the core the
	 * server (`server`, else the client) and `peer` the other handheld's
	 * address. How many, or -1 when it could not */
	int  (*cut)(bool server, const char *peer);
} link_ops;

/* The ops (NULL keeps the ones in use), and this handheld's adapter address
 * ("aa:bb:...", NULL or "" for none known yet), which names it and its
 * network */
void link_use(const link_ops *ops, const char *mac);
/* This handheld's model in its name and its network's ("Pixel 2", "Brick":
 * the profile's short_name), before link_use or between two; the names are
 * made again with it */
void link_use_model(const char *model);

/* This handheld's own address on the cable (plat_cable_addr), which its
 * Host binds the beat on */
void link_use_cable_self(const char *addr);
/* The address the cable's joiner says hello to and links with: the host's,
 * as its lease says (cable_join_poll's `host`), or another for desk mode's
 * test against a stand-in host (ZYPEROS_DESK_LINK_HOST); NULL or no address
 * is the lease's again */
void link_use_cable_host(const char *addr);

/* Host: the network up (link_tick goes on), then waiting for the other's
 * hello. `game` is the title playing, for the other one's log. False, and
 * LINK_FAILED, when it could not start. Anything still up (a lost link, a
 * failure) is stopped first. Takes as long as the hotspot's start takes. */
bool link_host(const char *game);
/* The cable's Host: the network gadget bound, and waiting for the other's
 * hello on its own address (link_use_cable_self); no code. And its Join:
 * the port made the host for the plug, the cable's network and an address
 * on it, then the hello to the host its lease names. False,
 * and LINK_FAILED, when it could not start. */
bool link_host_cable(const char *game);
bool link_join_cable(const char *game);
/* Join: a scan, and its list as link_hosts says it, scanned again every
 * few seconds while it is looked at. False, and LINK_FAILED, when no scan
 * would start. */
bool link_join_look(const char *game);
/* The `i`th host of the list, with the code its page shows as the player
 * typed it (link_code_typed): its network joined, then its hello. False for
 * no such host, a code that is none, or a join that would not start; a
 * code that is none fails with LINK_FAIL_CODE. */
bool link_join_pick(int i, const char *typed);

/* From every tick while it is on, in a game and in the screens over its
 * pause: the network coming up, the hellos, the beats, a lost link. Bounded:
 * never waits. */
void link_tick(unsigned now_ms);

/* The game is over, however it ended: no notice and nothing to Diatom from
 * here (its game is gone, and an option sent now would stand for the next),
 * and link_stop says bye and takes the network down. */
void link_game_over(void);

/* Everything off: bye to the other one, the core's link off (unless the
 * game is over), the socket, then the hotspot or the joined network, which
 * brings the Wi-Fi back. At every end of a game and from the page; nothing
 * when nothing is on. */
void link_stop(void);

/* ---- what the row and the pages say ------------------------------------- */

link_state   link_state_now(void);
link_failure link_failure_now(void);
link_role    link_role_now(void);
/* This handheld's name ("Pixel 2 7F2A") and the other one's ("" until
 * known) */
const char  *link_self_name(void);
const char  *link_peer_name(void);
/* Both cores say HOLD and GO: the other one's hello or welcome said
 * LINK_FEATURE_PAUSE (false until linked, and with an older ZyperOS) */
bool         link_pauses_both(void);
/* The hosts the scan found, by name, and how many; whether a scan has
 * answered yet */
int          link_host_count(void);
const char  *link_host_name(int i);
bool         link_scanned(void);
/* The link has the radio: hosting, joined, or scanning for a host. While
 * it does, nothing else of the launcher's listens on Wi-Fi (Developer
 * Mode's SSH and retronosflip.local stop: src/devmode_screen.c) */
bool         link_holds_radio(void);
/* What the link is on, LINK_NONE while off */
link_medium  link_medium_now(void);
/* A network is up for the link (the hotspot, or the host's joined): its
 * stop brings the Wi-Fi back, a second or two, said on a panel first */
bool         link_owes_wifi(void);
/* The code this handheld's network takes while it hosts, "" otherwise:
 * its page shows it */
const char  *link_code(void);
/* The host being joined or asked (LINK_JOIN_JOINING, LINK_JOIN_ASKING) */
const char  *link_joining_name(void);

#endif
