/* SPDX-License-Identifier: GPL-3.0-only */
/* Each handheld's own place on its USB cable's network: its address, the
 * computer's, the two MAC addresses of the cable's network adapter (usb0's
 * own and the computer's side, NCM's dev_addr and host_addr), and its own
 * .local name. All of it is made here, from one value that is the unit's:
 * the SoC's serial, as the boot loader puts it in the device tree. None of
 * it carries the serial: each comes from a SHA-256 of a fixed prefix and the
 * serial (CABLEID_SALT), so the serial cannot be read back from the address,
 * the MACs or the name, and nothing made here matches any other id the
 * serial is used for.
 *
 * Why: every Pixel 2 and R36S was 10.42.0.1 and gave the computer 10.42.0.2
 * on the same two fixed MAC addresses, every Brick and Smart Pro 10.55.0.2.
 * Two handhelds of one kind on one computer were two interfaces with one
 * subnet, one local address and one peer MAC: the computer routed the
 * handheld's address down one of them only, and both answered retronosflip.local.
 * Now each one is a network of its own, and has a name of its own beside
 * retronosflip.local (mdns.h), which every handheld keeps answering.
 *
 * The address: a /30 inside 10.42.0.0/16, the handheld at its first address
 * (.1 of the block) and the computer at its second (.2, udhcpd's one lease).
 * Third octets 0 and 1 are left out: 10.42.0.0/24 is NetworkManager's shared
 * connection and the old fixed address, and 10.42.1.0/24 is the hotspot's
 * (captive.h), which the Brick can run beside its cable. That leaves 254 x
 * 64 = 16,256 blocks, so two given handhelds meet on one block about once
 * in 16,256 pairs; the four models share the one range, as the old split
 * (10.42 for the Pixel 2, 10.55 for the Brick) only kept one of each apart.
 *
 * The MACs: locally administered (02), four more bytes of the hash, and 01
 * for usb0's own, 02 for the computer's side, as the old fixed ones ended.
 * The name: the device's id, a dash, and four hex digits of the hash
 * ("pixel2-4f2a"). It is answered on the cable alone (mdns.h): only the
 * computer at the cable's other end hears it, never a shared Wi-Fi network,
 * where a name that stays the same from network to network would let others
 * follow the handheld.
 *
 * With no serial (none in the device tree, or one of zeros), a random value
 * is made once and kept on the card (.userdata/<device>/cable-id) and in
 * /run, so the same card on the same handheld keeps one address from start
 * to start, and everything that asks in one start gets the same.
 *
 * Who takes it from here: plastron's gadget scripts at boot (the MACs on
 * the gadget before anything can bind it, Developer Mode's address and the
 * udhcpd file) through tools/cableid.c, and the launcher through
 * plat_cable_id (platform.h), whose plat_cable_addr every server for the
 * computer binds. The other end of a cable (the Link Cable's joiner) never
 * knows the host's address beforehand: it takes it from its own lease
 * (cableid_if_peer). tools/cableid-check.c holds all of it on the host. */
#ifndef ZYPEROS_CABLEID_H
#define ZYPEROS_CABLEID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Where the serial is: U-Boot's serial# (Rockchip's from the OTP's CPU id,
 * sunxi's from the SID), which its fdt_root writes into the device tree */
#define CABLEID_DT_SERIAL "/sys/firmware/devicetree/base/serial-number"
/* The made one, when there is no serial: in the device's card folder, and
 * in /run for the rest of this start whatever the card allows */
#define CABLEID_KEEP_NAME "cable-id"
#define CABLEID_RUN_KEEP  "/run/zyperos-cable-id"
/* The cable's DHCP server's file, written at each start: the root is read
 * only, and its lease is the unit's own */
#define CABLEID_UDHCPD_CONF   "/run/udhcpd-cable.conf"
#define CABLEID_UDHCPD_LEASES "/tmp/udhcpd-cable.leases"
/* The network's prefix and mask: two ends, nothing else */
#define CABLEID_PREFIX "30"
#define CABLEID_MASK   "255.255.255.252"
/* A device id is at most this long: lower case letters and digits */
#define CABLEID_DEVICE_MAX 16
/* What desk mode, the shots and the checks take for a serial
 * (ZYPEROS_DESK_SERIAL says another): 10.42.99.45 and "pixel2-4f2a" on a
 * Pixel 2 */
#define CABLEID_TEST_SERIAL "c0ffee0123001422"
/* Hashed before the serial: what is made here is this scheme's alone. A new
 * scheme takes a new prefix. */
#define CABLEID_SALT "zyperos-cable-v1:"

typedef struct {
	char addr[16];        /* the handheld's, usb0's: "10.42.37.1" */
	char peer[16];        /* the computer's, udhcpd's lease: "10.42.37.2" */
	char dev_mac[18];     /* usb0's own (NCM's dev_addr) */
	char host_mac[18];    /* the computer's side of the link (host_addr) */
	char name[CABLEID_DEVICE_MAX + 8];   /* "pixel2-4f2a", without ".local" */
} cable_id;

/* Everything from `device` ("pixel2") and `serial` (its text, any line end
 * or spaces around it left out). False, and `out` empty, for a device id
 * that is not one or an empty serial. The same two always give the same. */
bool cableid_make(const char *device, const char *serial, cable_id *out);

/* The other end of `addr` on a /30 (`mask` "255.255.255.252"): the block's
 * second address for its first, the first for its second. False for any
 * other mask, or an address that is the block's own or its broadcast. */
bool cableid_other_end(const char *addr, const char *mask, char *out, size_t n);

/* `ifname`'s IPv4 address into `own` and the other end of its /30 into
 * `peer`: the Link Cable's joiner, whose address came from the other
 * handheld's udhcpd. NULL takes the first interface on a /30 (desk mode, a
 * computer on one handheld's cable). False with no address there, or not on
 * a /30. */
bool cableid_if_peer(const char *ifname, char *own, size_t on, char *peer, size_t pn);

/* udhcpd's file for `id`: usb0, the computer's one address, the /30, the
 * lease file `leases`. Its length, 0 when `n` is too small. */
size_t cableid_udhcpd_conf(const cable_id *id, const char *leases, char *out, size_t n);

/* The unit's value into `out`: the serial at `dt`, else the first of
 * `keeps` (files) that has a made one, else a new random one, kept in each
 * of `keeps` that can take it. Two processes making one at once keep the
 * one written first (a link, which never replaces a file) and both return
 * it. False only when nothing at all could be had. */
bool cableid_serial(const char *dt, const char *const *keeps, int nkeeps, char *out, size_t n);

/* `text` written to `path` whole: a file beside it, then a rename */
bool cableid_write(const char *path, const char *text);

/* SHA-256 (FIPS 180-4) of `n` bytes, for cableid_make and its check */
void cableid_sha256(const void *data, size_t n, uint8_t out[32]);

#endif
