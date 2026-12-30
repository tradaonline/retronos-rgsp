/* SPDX-License-Identifier: GPL-3.0-only */
/* retronosflip.local: a small multicast DNS responder (RFC 6762) for File
 * Transfer's link, so a browser can open http://retronosflip.local rather than an
 * address typed by hand.
 *
 * It answers one name, retronosflip.local, with one IPv4 address, on one
 * interface: the USB cable's (usb0) while USB File Transfer or Developer
 * Mode's SSH is on, and Wi-Fi's (wlan0) while Wi-Fi File Transfer is open.
 * On the cable it answers the handheld's own name beside it (mdns_use_own:
 * "pixel2-4f2a.local", cableid.h): with two handhelds on one computer each
 * answers retronosflip.local on its own cable, and the computer asks one of
 * them; the own name is the one that reaches a given handheld, and the
 * screen shows it. Never on Wi-Fi: the own name is the same on every
 * network, so on a shared one it would let others follow the handheld
 * from network to network.
 * Nothing else: no services, no browsing, no IPv6, no daemon. It lives in the
 * launcher and runs from the transfer screen's loop, so it exists exactly as
 * long as the thing the name is for. avahi would bring D-Bus and a daemon to a
 * read-only image for the sake of one A record.
 *
 * What it does, from RFC 6762:
 *
 *   - Answers a query for <name>.local's A record (or ANY) with the address,
 *     and a query for any other type of that name (AAAA above all, which
 *     every computer asks beside A) with an NSEC saying there is only A, so
 *     the computer does not wait for an IPv6 answer that will not come.
 *   - Answers by multicast, or by unicast when the question asks for it (the
 *     QU bit), and a one-shot resolver (a query from a port other than 5353)
 *     with its own ID and question back, as section 6.7 says.
 *   - Says nothing when the query already lists the answer (known-answer
 *     suppression).
 *   - On Wi-Fi, where another ZyperOS may be on the same network, it first
 *     probes for the name three times, 250 ms apart. If something answers for
 *     it with another address, it takes the next name, retronosflip-2.local, then
 *     -3, and so on; two handhelds probing at once settle it by comparing
 *     addresses (8.2), and the loser probes again a second later. Then it
 *     announces the name twice, a second apart. A handheld that already has
 *     the name defends it by answering the other's probe.
 *   - On the cable only the computer is on the link, so it takes both names
 *     at once and announces them.
 *   - Only the link (11): a packet to the group must come to 224.0.0.251,
 *     which no router passes on; a packet to the handheld's own address,
 *     and every one-shot query, must come from its own subnet. Anything
 *     else is dropped unanswered. A question is answered whatever its IP
 *     TTL: the RFC asks 255 of answers, not of queries, and a one-shot
 *     resolver asks with the system's default for multicast, 1 (dig on a
 *     Mac does). Holding questions to 255 left the name answering no
 *     one-shot query, and no computer whose queries go out that way.
 *     What can take the name from it (another's answer for it, or a probe
 *     for it that wins) counts only with TTL 255, which no packet that
 *     crossed a router still has: nothing from off the link renames it.
 *     And only from port 5353 (6): an answer from any other port is
 *     ignored, while a query from one is a one-shot, and answered.
 *   - A name taken from it on Wi-Fi is given up after MDNS_MAX_RENAMES
 *     renames in a session: somebody on the network who claims every name
 *     it tries gets no more, and the screen shows the address alone. Over
 *     Wi-Fi the screen shows the address first anyway, the name beside it,
 *     so what a person types comes from the handheld's own screen; on the
 *     cable only the computer can answer, and the name goes first.
 *
 * Linux and macOS (the host check and the desktop build); SO_BINDTODEVICE
 * keeps it to the one interface on Linux. */
#ifndef MDNS_H
#define MDNS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MDNS_BASE      "retronosflip"
#define MDNS_DOMAIN    MDNS_BASE ".local"
#define MDNS_HOST_MAX  32       /* "retronosflip-99" and room to spare */
#define MDNS_PORT      5353
#define MDNS_TTL       120      /* seconds, RFC 6762's for an A record */
#define MDNS_LEGACY_TTL 10      /* to a one-shot resolver (6.7) */
#define MDNS_MAX_RENAMES 3      /* names taken in a session before it gives up */

/* Answer on `ifname` ("usb0", "wlan0") with `addr` ("10.42.37.1"). `probe`:
 * make sure the name is free first (Wi-Fi); else take it at once (the
 * cable). Running already on the same interface and address, it goes on as
 * it is; on another, it starts again there. False when the socket could not
 * be had (the interface is not there, or has no multicast), and it is off. */
bool mdns_start(const char *ifname, const char *addr, bool probe);

/* Off, and the socket closed. Says goodbye (a TTL of 0) where it had the
 * name, so a computer forgets it at once. */
void mdns_stop(void);

/* Bounded: the packets that came (a few at most), the answers, and the
 * probes and announcements due. Call it from the screen's loop. */
void mdns_poll(unsigned now_ms);

/* The handheld's own name, without ".local" ("pixel2-4f2a"), answered
 * beside zyperos on the cable (a start with `probe` false) from the next
 * mdns_start on, never on Wi-Fi; NULL or "" for none */
void mdns_use_own(const char *host);

/* The name the screen shows: on the cable the own one
 * ("pixel2-4f2a.local"), else the one it answers to or is probing for:
 * "retronosflip.local", "retronosflip-2.local". NULL while off, and once it gave the
 * name up. */
const char *mdns_name(void);

/* The name is its own (probing is over): it answers queries. */
bool mdns_ready(void);

/* ---- the parts a host check can reach (tools/mdns-check.c) ------------ */

typedef struct {
	char     host[MDNS_HOST_MAX];    /* "retronosflip", "retronosflip-2": no ".local" */
	uint8_t  addr[4];                /* 10.42.37.1 as 10, 42, 37, 1 */
	char     own[MDNS_HOST_MAX];     /* "pixel2-4f2a", the cable's alone; "" for none */
} mdns_self;

typedef struct {
	size_t len;          /* 0: say nothing */
	bool   unicast;      /* to the sender's address and port, not the group */
} mdns_reply;

/* The answer to packet `p` (n bytes) that came from port `src_port`, into
 * `out`, for each of me's names it asks about. A response, a malformed
 * packet, or a query about anything else is answered with nothing. */
mdns_reply mdns_respond(const mdns_self *me, const uint8_t *p, size_t n,
                        uint16_t src_port, uint8_t *out, size_t on);

/* A probe for me's zyperos name (a query for ANY with the QU bit, and the
 * record it means to own in the authority section), an announcement (an
 * unsolicited response: each name's A record and NSEC), and a goodbye (the
 * same with a TTL of 0). Their lengths, 0 when `on` is too small or there
 * is no name to say. */
size_t mdns_probe_packet(const mdns_self *me, uint8_t *out, size_t on);
size_t mdns_announce_packet(const mdns_self *me, uint8_t *out, size_t on, bool goodbye);

/* What a packet another host sent means for me's zyperos name:
 *   MDNS_CLASH     it answers for the name with another address: the name
 *                  is taken (while probing, take the next one)
 *   MDNS_TIE_LOST  it probes for the same name at the same time and its
 *                  record wins the tie-break (8.2): probe again in a second
 *   MDNS_NO_CLASH  anything else, our own packets included */
enum { MDNS_NO_CLASH, MDNS_CLASH, MDNS_TIE_LOST };
int mdns_clash(const mdns_self *me, const uint8_t *p, size_t n);

/* The name after a clash: "retronosflip" -> "retronosflip-2" -> "retronosflip-3". */
void mdns_next_host(char *host, size_t n);

/* Where a packet came from, as the socket tells it (IP_PKTINFO or
 * IP_RECVDSTADDR, and IP_RECVTTL) */
typedef struct {
	uint8_t  src[4], dst[4];
	uint16_t port;
	int      ttl;            /* -1 when the socket did not say */
	bool     to_group;       /* sent to a multicast address */
} mdns_from;

/* On the link only (RFC 6762 11): MDNS_DROP, MDNS_ON_LINK (to the group,
 * from another subnet on the same link: answered to the group only), or
 * MDNS_ON_SUBNET (from the interface's own subnet: may be answered by
 * unicast, and a one-shot query is answered at all). */
enum { MDNS_DROP, MDNS_ON_LINK, MDNS_ON_SUBNET };
int mdns_accept(const mdns_self *me, const uint8_t mask[4], const mdns_from *f);

/* The responder without its socket: what it sends, and when, for the
 * packets it is given and the clock. `send` gets a packet for the group, or
 * (unicast) for the sender of the packet being answered. The socket in
 * mdns.c runs one; the check runs several on a pretend network. */
typedef void (*mdns_send_fn)(void *ctx, const uint8_t *b, size_t len, bool unicast);
typedef struct {
	mdns_self    me;
	uint8_t      mask[4];        /* the interface's netmask */
	int          state, sent, clashes;
	unsigned     next_at, last_multi;
	bool         timed, probe, gave_up;
	mdns_send_fn send;
	void        *ctx;
} mdns_engine;

void mdns_engine_init(mdns_engine *e, const uint8_t addr[4], const uint8_t mask[4],
                      bool probe, mdns_send_fn send, void *ctx);
void mdns_engine_packet(mdns_engine *e, const uint8_t *p, size_t n, const mdns_from *f,
                        unsigned now_ms);
void mdns_engine_tick(mdns_engine *e, unsigned now_ms);
bool mdns_engine_ready(const mdns_engine *e);
/* The own name beside zyperos, on an engine that does not probe (the cable,
 * where only the computer is); an engine that probes (Wi-Fi) keeps none */
void mdns_engine_own(mdns_engine *e, const char *own);

/* A name from a packet at `*off`, compression followed, as dotted lowercase
 * text into `out` ("retronosflip.local"), and `*off` moved past it. False when it
 * is malformed (a pointer loop, a label past the end, longer than 255). */
bool mdns_read_name(const uint8_t *p, size_t n, size_t *off, char *out, size_t on);

#endif
