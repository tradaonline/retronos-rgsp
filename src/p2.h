/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_P2_H
#define ZYPEROS_P2_H

/* Player 2 in a game, the launcher's side: a friend on the Wi-Fi network the
 * handheld has joined, on the handheld's own Wi-Fi (its radio makes it,
 * src/hotspot.h) or on a computer on the USB cable opens a page and plays the
 * game as player 2 in the browser.
 *
 *   Diatom      shares the game's frames and reads the guests' buttons
 *               (SETPLAYER2, src/p2share.h)
 *   p2d         serves the page and its WebSocket (src/p2d/main.c), and on
 *               the hotspot the DNS that sends a phone's internet check there
 *   this file   the in-game menu's Player 2 row and page start and stop the
 *               two, on the network, with the hotspot or with the cable's
 *               link, and say when a player joins or leaves
 *
 * On the joined network anyone on it could open the page, so p2d asks for
 * the game's PIN there (p2_pin), four digits made at the first start in a
 * game and the same until the game is over, so a friend's page that comes
 * back after a stop and a start plays again by itself, as on the cable.
 * p2d's count of wrong PINs for it lasts as long (src/p2d/door.h), and a
 * PIN that had P2_WRONG_MAX gets a new one at the next start. The radio
 * stays as it is: no hotspot, and the internet stays up.
 *
 * Started from the page over the paused game, on for the rest of the game:
 * Continue goes back to the game with it on. Every end of the game ends it
 * (p2_stop), and so does the page's A.
 *
 * No SDL and no system calls of its own: every process and protocol action
 * goes through p2_ops, which src/main.c fills with the real ones and
 * tools/p2-check.c with fakes that write down the order they were asked in. */

#include <stdbool.h>
#include <stddef.h>

/* ---- the systems ---------------------------------------------------------
 *
 * Which systems Player 2 is offered on, by the core that runs the game, with
 * the RetroPad buttons a guest gets (libretro's bit ids, within
 * P2S_PAD_CEILING) and how many play at once, the handheld's own player
 * included. Diatom and p2d take both from SETPLAYER2, and the page builds its
 * pad from the buttons, so a system is added here: one row, and its pad's
 * layout on the page (res/web/play/play.js) if its buttons are not the NES's.
 * The NES's: B SELECT START and the d-pad and A (0x01FD), two players. */
typedef struct {
	const char *core;
	unsigned    buttons;
	int         players;
} p2_system;

/* ---- Same Buttons --------------------------------------------------------
 *
 * Player 2 on the handheld's own buttons, for a game played in turns on one
 * handheld: Diatom answers port 1 as port 0 (SETSAME, diatom.h's
 * diatom_input_set_same), so both controllers are the same pad *(my picks in
 * the Take Turns lab, 2026-12-10: both at once, on the Player 2 row, no
 * hotkey, a pop-up at each change, this play only, the phone wins, a list of
 * systems, the name Same Buttons)*. It needs no radio, so every handheld has
 * it, on a game of a system in the list (src/p2.c's SAME_SYSTEMS): a system
 * whose console had a second controller, each one tried. By the system, not
 * the core: Genesis Plus GX runs the Game Gear too, which had one. A
 * system's core may say nothing of its ports before a game loads, so the
 * list is data, not a count read from the core. */

/* Offered for a game of the system tagged `tag` (its shelf's own system,
 * on Favorites too) */
bool p2_same_offered(const char *tag);

/* The row for `core`, NULL when Player 2 is not offered on it */
const p2_system *p2_system_of(const char *core);
/* Offered for a game on `core` on a device that has Player 2 (`device`:
 * plat_player2, the Pixel 2's hotspot and cable link being the ones it was
 * built and tested on) */
bool p2_offered(const char *core, bool device);

typedef enum { P2_OFF, P2_WAITING, P2_CONNECTED, P2_FAILED } p2_state;

/* Who plays player 2 now, as the in-game menu's Player 2 row and its page
 * say it: nobody, the handheld's own buttons, or a friend's phone (or
 * computer on the cable) while it is on, waiting or connected */
typedef enum { P2_CHOICE_OFF, P2_CHOICE_SAME, P2_CHOICE_PHONE } p2_choice;
typedef enum { P2_HOTSPOT, P2_CABLE, P2_NETWORK, P2_NO_LINK } p2_link;
/* What a notice over the game says: a player joined or left, or Player 2
 * stopped by itself (p2d, the hotspot or the network went away) */
typedef enum { P2_JOINED, P2_LEFT, P2_STOPPED } p2_news;

/* How a friend can reach the handheld now: the cable when a computer is on
 * it, else the Wi-Fi network the handheld has joined (`net_joined`: it has
 * an address there), else the hotspot when an adapter is in, else none. The
 * Pixel 2 has one port, so the cable and the radio are never both, and a
 * computer that is there is the one the player means. */
p2_link p2_link_now(bool adapter_in, bool computer_on_cable, bool net_joined);

/* On a joined network, the way the player chose there (`way`, the page's
 * Y or the way last started there): the handheld's own Wi-Fi when that is
 * the way and an adapter can make it, for a network that keeps phones
 * apart; else `now`, p2_link_now's */
p2_link p2_link_choose(p2_link now, p2_link way, bool adapter_in);

/* The way last started on each network, db_dev's p2.way: a line for each,
 * newest first, "n" (the network) or "h" (the handheld's own Wi-Fi) and the
 * network's name as the supplicant says it (no line breaks in it), at most
 * P2_WAYS_MAX, the oldest out first */
#define P2_WAYS_MAX 8
/* The way last started on `net` by `list`: P2_HOTSPOT or P2_NETWORK, the
 * network for one it does not have */
p2_link p2_way_of(const char *list, const char *net);
/* `list` with `net`'s way `way`, first, into `out`: false (and `out` left
 * alone) for a name that cannot be kept (none, a line break in it) */
bool p2_way_put(const char *list, const char *net, p2_link way, char *out, size_t n);

/* Diatom's answer to SETPLAYER2, "PLAYER2\ton=1\tbuttons=0x01FD\tplayers=2"
 * or "PLAYER2\ton=0", read as its key=value pairs in any order: false for a
 * line that is no PLAYER2 answer. `buttons` and `players` may be NULL, and
 * are left alone when the line does not say them. */
bool p2_answer(const char *line, bool *on, unsigned *buttons, int *players);

/* p2d's address and port on the hotspot (src/captive.h), port 80 so the
 * address needs no colon. On the cable it is the device's own address there
 * (p2_ops' cable_addr: plat_cable_addr), and on the network the handheld's
 * address on it (p2_ops' net_addr), on port 80 too. */
#define P2_HOTSPOT_ADDR "10.42.1.1"
#define P2_PORT         "80"

/* ---- what it is done with ----------------------------------------------- */

typedef struct {
	/* One protocol line to Diatom, as plat_resident_line sends it */
	bool (*resident)(const char *line);
	/* The next line from Diatom that starts with `prefix`, within `ms`, into
	 * `out`: false when none came. With `ms` 0, only among the lines waiting
	 * already, never waiting for one. Only asked while the game is paused. */
	bool (*answer)(const char *prefix, char *out, unsigned n, unsigned ms);
	/* The handheld's theme now, into WEBTHEME_FILE (src/webtheme.h) */
	bool (*theme)(void);
	/* The hotspot without its own DNS (hotspot_start_dns(false)), its poll
	 * (a hotspot_state), and its stop, which brings the Wi-Fi back */
	bool (*hotspot_start)(void);
	int  (*hotspot_poll)(void);
	void (*hotspot_stop)(void);
	/* The cable's link for this plug (usblink_for_transfer), and as it was
	 * after (usblink_after_transfer) */
	void (*cable_up)(void);
	void (*cable_down)(void);
	/* Whether p2d can bind cable_addr now: a look at the cable, which moves
	 * the link's work on (gadget.h: a bind that ended hands usb0 to its
	 * bring-up, off the main thread), then the address on its interface,
	 * up, as USB File Transfer's SSH waits for it (xs_tick). Asked at every
	 * tick until it says yes. */
	bool (*cable_ready)(void);
	/* retronosflip.local on the cable (src/mdns.h): false when it could not start */
	bool (*mdns_start)(void);
	void (*mdns_poll)(unsigned now_ms);
	void (*mdns_stop)(void);
	/* p2d: started with `argv` and left running, its pid or -1; a signal to
	 * it; and whether it has ended, reaped then, never waiting */
	long (*spawn)(char *const argv[]);
	void (*signal)(long pid, int sig);
	bool (*ended)(long pid, int *status);
	/* The clock, and a short sleep while p2d goes */
	unsigned (*now)(void);
	void (*sleep)(unsigned ms);
	/* The share's guests (p2share.h): bit k while a browser plays port k+1;
	 * -1 when there is no share, which Diatom takes away only as the game
	 * ends; and the share's file removed, for a Diatom killed before it could
	 * (SIGKILL: the STOP's last step, or the kernel short of memory) */
	int  (*guests)(void);
	void (*unshare)(void);
	/* A notice over the game: `player` (2 is the first guest) joined or
	 * left, or Player 2 stopped (`player` 0) */
	void (*notice)(p2_news what, int player);
	/* The launcher's language now, as p2d's --lang takes it ("pt-BR") */
	const char *(*lang)(void);
	/* On the Wi-Fi network the handheld has joined: its address there
	 * (wlan0's, never the hotspot's own), false while it has none, no fork
	 * (asked a few times a second at most); the handheld's name there by
	 * mDNS, probed for first, as File Transfer's (another ZyperOS may have
	 * it): false when it could not start; and a new PIN of P2_PIN_LEN digits
	 * from the kernel's randomness, false when there is none to be had */
	bool (*net_addr)(char *addr, unsigned n);
	bool (*net_mdns_start)(const char *addr);
	bool (*pin)(char *out, unsigned n);
	/* The wrong PINs p2d counted for the game's PIN, in P2_WRONG_FILE
	 * (src/p2d/door.h's p2_wrong_read: P2_WRONG_MAX for a file it cannot
	 * read), and that count taken away for a new PIN, false when it stays */
	int  (*pin_wrong)(void);
	bool (*pin_wrong_clear)(void);
	const char *p2d;      /* the binary */
	const char *root;     /* the folder p2d serves play/ and i18n/ from */
	/* The handheld's own address on the cable, which p2d binds there: each
	 * unit's own (plat_cable_addr, src/cableid.h) */
	const char *cable_addr;
} p2_ops;

/* The game's PIN on the network: four digits, as File Transfer's */
#define P2_PIN_LEN 4

void p2_use(const p2_ops *ops);

/* ---- on and off --------------------------------------------------------- */

/* Player 2 on for the game running `core`, over `l`: SETPLAYER2 on=1 with the
 * system's buttons and players, taken or refused by Diatom's answer; the
 * theme file; then on the hotspot its start (p2d follows in p2_tick once it
 * is up: p2d's DNS binds the hotspot's address once, at its start), on the
 * cable the link and retronosflip.local, and p2d once the cable's address is there
 * (cable_ready): at once when it is already, else from p2_tick, as the
 * link's network comes up a moment after its bind, a computer on the cable
 * or not (p2d binds the address once, at its start, there too); the page
 * says the cable's line meanwhile. False when it did not start, and the
 * state says P2_FAILED (or P2_OFF for a core or link it cannot be on). A
 * start while on does nothing; one after a failure stops what was left
 * first. Diatom's answers that are still waiting (a stop's or a failure's
 * on=0, which nothing read) are read away before its on=1, so the answer it
 * takes is its own. Takes as long as the hotspot's start takes, up to two
 * seconds. On the network: the game's PIN (p2_pin, made at its first start
 * in a game, and again once p2d's count of wrong ones for it reached
 * P2_WRONG_MAX, the old count taken away with each new one), retronosflip.local
 * probed for there, and p2d with the PIN and that count's file on the
 * network's address, at once when the handheld has one, else from p2_tick
 * once it has (p2_joining: the Wi-Fi joining again after the handheld's own,
 * for 30 seconds at most); the radio stays as it is. */
bool p2_start(const char *core, p2_link l);

/* From every tick while it is on, in a game and in the screens over its
 * pause: the hotspot coming up and p2d after it, the cable's address and p2d
 * after it (a look at the cable each tick until then), the guests coming and going
 * (a notice for each; a guest gone for less than 5 s, a link that dropped
 * and came back, was never gone), retronosflip.local, and p2d or the hotspot
 * going away, which is P2_FAILED and a notice that it stopped. The share gone, or p2d
 * ending by itself with 0 (which it does when the share goes), is the game
 * ending, which says nothing. Bounded: never waits, and a failure stops only
 * what stops at once; p2_stop does the rest. On the network: its address
 * while it joins, p2d once it is there, and the failure after 30 seconds;
 * once on, the address once a second, one lost or changed a failure (p2d
 * bound the old one, and a friend's page cannot follow it to a new one). */
void p2_tick(unsigned now_ms);

/* The game is over, however it ended: from here the tick does nothing and
 * no notice is said (the share is gone, and a guest's "left" over no game
 * is noise), and p2_stop removes the share's file too. The launcher says it
 * the moment its wait for the game ends, before anything that ticks. The
 * game's PIN goes with it, Player 2 on or not: the next game has its own. */
void p2_game_over(void);

/* Everything off, in the reverse order: the share's file first once the game
 * is over (so p2d tells its guests the game ended, not that Player 2 was
 * turned off), p2d (SIGTERM, SIGKILL after a second), SETPLAYER2 on=0, then
 * the hotspot (which brings the Wi-Fi back, a second or two) or
 * retronosflip.local and the cable's link; on the network retronosflip.local, the
 * Wi-Fi left as it is. At every end of a game and from the page; nothing at
 * all when nothing is on. */
void p2_stop(void);

/* The theme changed while it is on: the file again, once, for the page's
 * next load (p2d reads it at each request) */
void p2_theme_changed(void);

/* Diatom's answer to SETSAME, "SAME\ton=1" or "SAME\ton=0": false for a line
 * that is no SAME answer */
bool p2_same_answer(const char *line, bool *on);

/* Same Buttons on or off for this play of the game: SETSAME, its answer
 * read (any SAME answer still waiting read away first, as p2_start reads
 * PLAYER2's). True when it is now as asked. An on is refused while the
 * phone's Player 2 is on (the phone wins), and by a Diatom that does not
 * take it or does not answer in time, which is told off too. Over the
 * paused game only, as p2_start. */
bool p2_same_set(bool on);
/* Whether it is on: off at every start (p2_game_over), and off once the
 * phone's Player 2 starts (p2_start turns it off before SETPLAYER2) */
bool p2_same_on(void);

/* Who plays player 2 now (p2_choice) */
p2_choice p2_choice_now(void);

/* What the pop-up over the game says (popup_say, as the FDS disk's and the
 * Speed's), as the game goes on after the in-game menu, from who played
 * player 2 as it opened (`was`) to now (`now`): nothing when it is the same,
 * or when a phone was started from Off (the notice says it waits, below);
 * the row's words, Player 2 over its new value, for Same Buttons on and for
 * Off; and Same Buttons over Off when the phone took player 2 from it */
typedef enum { P2_SAY_NOTHING, P2_SAY_ROW, P2_SAY_SAME_OFF } p2_say;
p2_say p2_said(p2_choice was, p2_choice now);
/* And the notice under it (11.7's, as a player's join): the phone's Player 2
 * is on and nobody has joined, so a game played on after B never hides
 * that the handheld waits for one (on its own Wi-Fi, with the internet off) */
bool p2_waiting_said(p2_choice now, p2_state st);

/* ---- what the row and the page say -------------------------------------- */

p2_state p2_state_now(void);
/* The link it started (the hotspot asked for, the cable bound, or the
 * network), P2_NO_LINK while off and after a start Diatom refused */
p2_link  p2_link_on(void);
/* On the hotspot, which is not up yet (p2d not started) */
bool     p2_starting(void);
/* On the network, which has no address yet: the Wi-Fi joining again after
 * the handheld's own (p2d not started) */
bool     p2_joining(void);
/* The game's PIN on the network, "" before its first start there in a game */
const char *p2_pin(void);
/* The guests as last read, bit k for player k+2 */
unsigned p2_guests(void);
/* How many play at once, the handheld's player too: 2 on the NES; 0 off */
int      p2_players(void);
/* The page's address on the link it is on, the same for every player:
 * http://10.42.1.1/play/ on the hotspot, http://retronosflip.local/play/ on the
 * cable, http://<its address>/play/ on the network; "" while off and while
 * the network joins */
const char *p2_join_url(void);
/* On the network, what the page's code says: the page's address with the
 * game's PIN after "#" (http://192.168.1.73/play/#4071), which the play
 * page reads and sends on its socket, so a scan plays at once and the PIN
 * is in no request; "" elsewhere (the hotspot's code is its Wi-Fi's) */
const char *p2_join_code(void);

#endif
