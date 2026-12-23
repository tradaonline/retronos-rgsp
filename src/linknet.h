/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_LINKNET_H
#define ZYPEROS_LINKNET_H

#include <stdbool.h>

/* The Link Cable's datagram socket, as link_ops's udp_* (src/link.h): bound
 * to `addr` (NULL for every address) and `port` (0 for any), never blocking;
 * a send; a receive (0 for nothing waiting, the sender's address into
 * `from`); and the close. */
int  linknet_open(const char *addr, int port);
int  linknet_open_bcast(int port);
bool linknet_send(int s, const char *addr, int port, const char *buf, unsigned len);
int  linknet_recv(int s, char *buf, unsigned n, char *from, unsigned fromn);
void linknet_close(int s);
/* The host's code (link_ops's code): four digits from the kernel's random,
 * 0000 to 9999 each as likely, into `out` (5 bytes at least); false when
 * there was no randomness */
bool linknet_code(char *out, unsigned n);
/* The game's own link ended at once (link_ops's cut): the core's TCP
 * connection with the other handheld, destroyed in the kernel (SOCK_DESTROY
 * on NETLINK_SOCK_DIAG, as Android's netd and `ss -K` do), so a core
 * blocked in its read on it is let go with ECONNABORTED and not after its
 * own wait. That connection alone: the server's core (`server`) has `port`
 * (Gambatte's, LINK_GAME_PORT) at its own end, the client's at the other's,
 * and either way the other end is `peer`, the other handheld's IPv4
 * address. The port alone is not enough: it is inside Linux's ephemeral
 * range, so any other connection can have it at its own end, and another
 * machine can listen on it too. The listening socket stays, for the core's
 * own stop. Linux with CONFIG_INET_DIAG_DESTROY and CAP_NET_ADMIN (the
 * launcher's, root). How many it destroyed, 0 for none, or -1 when it could
 * not (errno says why: EINVAL for no port or no address, EOPNOTSUPP without
 * the option, EPERM without the right, ENOSYS where there is no such call,
 * as on a Mac). */
int  linknet_cut(int port, bool server, const char *peer);

#endif
