/* SPDX-License-Identifier: GPL-3.0-only */
/* The Link Cable's datagrams (src/link.h's udp_* ops): one socket that never
 * blocks; and the host's code from the kernel's random. POSIX alone, no
 * SDL, so tools/link-check.c sends through it on the loopback and draws
 * codes from it. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "linknet.h"

#ifdef __linux__
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#endif

int linknet_open(const char *addr, int port)
{
	struct sockaddr_in a;
	int s = socket(AF_INET, SOCK_DGRAM, 0), one = 1;

	if (s < 0) return -1;
	/* Not into a program the launcher starts, and never waiting */
	fcntl(s, F_SETFD, FD_CLOEXEC);
	fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if (addr && inet_pton(AF_INET, addr, &a.sin_addr) != 1) {
		close(s);
		return -1;
	}
	if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
		fprintf(stderr, "link: bind %s:%d: %s\n", addr ? addr : "*", port, strerror(errno));
		close(s);
		return -1;
	}
	return s;
}

int linknet_open_bcast(int port)
{
	struct sockaddr_in a;
	int s = socket(AF_INET, SOCK_DGRAM, 0), one = 1;

	if (s < 0) return -1;
	fcntl(s, F_SETFD, FD_CLOEXEC);
	fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	if (setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) < 0) {
		fprintf(stderr, "link: SO_BROADCAST: %s\n", strerror(errno));
		close(s);
		return -1;
	}
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
		fprintf(stderr, "link: bind *:%d: %s\n", port, strerror(errno));
		close(s);
		return -1;
	}
	return s;
}

bool linknet_send(int s, const char *addr, int port, const char *buf, unsigned len)
{
	struct sockaddr_in a;

	if (s < 0 || !addr) return false;
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)port);
	if (inet_pton(AF_INET, addr, &a.sin_addr) != 1) return false;
	return sendto(s, buf, len, 0, (struct sockaddr *)&a, sizeof a) == (ssize_t)len;
}

int linknet_recv(int s, char *buf, unsigned n, char *from, unsigned fromn)
{
	struct sockaddr_in a;
	socklen_t al = sizeof a;
	ssize_t got;

	if (s < 0) return 0;
	got = recvfrom(s, buf, n, 0, (struct sockaddr *)&a, &al);
	if (got <= 0) return 0;
	if (from && fromn && !inet_ntop(AF_INET, &a.sin_addr, from, fromn)) from[0] = '\0';
	return (int)got;
}

void linknet_close(int s)
{
	if (s >= 0) close(s);
}

/* A new code, four digits from the kernel's random, each of the ten
 * thousand as likely: two bytes at a time, and a pair of 60000 or more read
 * again, so 0000 to 9999 come equally often. (The security review: the
 * first password was made from the network's name. Four digits are
 * my choice for typing them, src/link.h says what they cost.) */
bool linknet_code(char *out, unsigned n)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC), k;
	bool ok = false;

	if (fd < 0 || n < 5) {
		if (fd >= 0) close(fd);
		return false;
	}
	for (k = 0; k < 16 && !ok; k++) {
		uint8_t b[2];
		unsigned v;

		if (read(fd, b, sizeof b) != (ssize_t)sizeof b) break;
		v = (unsigned)b[0] << 8 | b[1];
		if (v >= 60000u) continue;
		snprintf(out, n, "%04u", v % 10000u);
		ok = true;
	}
	close(fd);
	return ok;
}

#ifdef __linux__
/* The states of a whole connection, a bit each (the kernel's TCP_*, 1 to
 * 12): ESTABLISHED, SYN_SENT, FIN_WAIT1 and 2, CLOSE, CLOSE_WAIT, LAST_ACK
 * and CLOSING. Only one of these has a read or a connect to let go. Not
 * LISTEN (10): the server's listening socket stays for the core's own stop
 * (the link's option off). Not TIME_WAIT (6) nor a request (SYN_RECV 3,
 * NEW_SYN_RECV 12), which have no reader: the Brick's and the Smart Pro's
 * 4.9 answer a TIME_WAIT's destroy with EOPNOTSUPP (tcp_abort takes only
 * whole sockets and requests there; 7.1 takes it too), and that would stop
 * the cut before the live connection whenever the last link's connection,
 * closed, still waits out its TIME_WAIT with the same two ends */
#define CUT_STATES ((1u << 1) | (1u << 2) | (1u << 4) | (1u << 5) | (1u << 7) | \
                    (1u << 8) | (1u << 9) | (1u << 11))
#define CUT_MAX    8

/* The link's connection: on the server's core, the game's port at this end
 * and the other handheld at the other; on the client's, both at the other
 * end. In network order, as the kernel says them. */
typedef struct {
	unsigned short port;
	bool           server;
	uint32_t       peer;
} cut_want;

static bool is_link(const struct inet_diag_sockid *id, const cut_want *w)
{
	if (id->idiag_dst[0] != w->peer) return false;
	return w->server ? id->idiag_sport == w->port : id->idiag_dport == w->port;
}

/* One request to the kernel's socket monitor, and every answer to it read:
 * the dump's link connections (`want`) into `ids` (`*nids`, CUT_MAX at
 * most), or the destroy's acknowledgement (0, or the error it carries) */
static int diag_ask(int nl, int type, int flags, const struct inet_diag_sockid *id,
                    const cut_want *want, struct inet_diag_sockid *ids, int *nids)
{
	struct {
		struct nlmsghdr h;
		struct inet_diag_req_v2 r;
	} req;
	struct sockaddr_nl to;
	unsigned char buf[8192];
	unsigned seq = (unsigned)type;
	int err = 0;
	bool done = false;

	memset(&req, 0, sizeof req);
	req.h.nlmsg_len = sizeof req;
	req.h.nlmsg_type = (unsigned short)type;
	req.h.nlmsg_flags = (unsigned short)(NLM_F_REQUEST | flags);
	req.h.nlmsg_seq = seq;
	req.r.sdiag_family = AF_INET;
	req.r.sdiag_protocol = IPPROTO_TCP;
	req.r.idiag_states = CUT_STATES;
	if (id) req.r.id = *id;
	memset(&to, 0, sizeof to);
	to.nl_family = AF_NETLINK;
	if (sendto(nl, &req, sizeof req, 0, (struct sockaddr *)&to, sizeof to) != (ssize_t)sizeof req)
		return -errno;
	while (!done) {
		ssize_t got = recv(nl, buf, sizeof buf, 0);
		size_t at;

		if (got < 0) {
			if (errno == EINTR) continue;
			return -errno;
		}
		/* NLMSG_OK and NLMSG_NEXT, without their signed length */
		for (at = 0; !done && at + sizeof(struct nlmsghdr) <= (size_t)got; ) {
			struct nlmsghdr *h = (struct nlmsghdr *)(buf + at);

			if (h->nlmsg_len < sizeof *h || h->nlmsg_len > (size_t)got - at) break;
			at += NLMSG_ALIGN(h->nlmsg_len);
			if (h->nlmsg_seq != seq) continue;
			if (h->nlmsg_type == NLMSG_DONE) { done = true; continue; }
			if (h->nlmsg_type == NLMSG_ERROR) {
				const struct nlmsgerr *e = NLMSG_DATA(h);

				err = e->error;
				done = true;
				continue;
			}
			if (ids && h->nlmsg_type == SOCK_DIAG_BY_FAMILY) {
				const struct inet_diag_msg *m = NLMSG_DATA(h);

				if (is_link(&m->id, want) && *nids < CUT_MAX)
					ids[(*nids)++] = m->id;
			}
		}
	}
	return err;
}

int linknet_cut(int port, bool server, const char *peer)
{
	struct inet_diag_sockid ids[CUT_MAX];
	struct in_addr a;
	cut_want want;
	int nids = 0, nl, err, k, cut = 0;

	if (port <= 0 || port > 65535 || !peer || inet_pton(AF_INET, peer, &a) != 1) {
		errno = EINVAL;
		return -1;
	}
	want.port = htons((unsigned short)port);
	want.server = server;
	want.peer = a.s_addr;
	nl = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
	if (nl < 0) return -1;
	/* The sockets first, then each destroyed: a destroy in the middle of
	 * the dump would change what it walks */
	err = diag_ask(nl, SOCK_DIAG_BY_FAMILY, NLM_F_DUMP, NULL, &want, ids, &nids);
	for (k = 0; !err && k < nids; k++) {
		err = diag_ask(nl, SOCK_DESTROY, NLM_F_ACK, &ids[k], &want, NULL, NULL);
		/* Gone by itself between the two (the core closed it): not a failure */
		if (err == -ENOENT) err = 0;
		else if (!err) cut++;
	}
	close(nl);
	if (err) {
		errno = -err;
		return -1;
	}
	return cut;
}
#else
int linknet_cut(int port, bool server, const char *peer)
{
	(void)port;
	(void)server;
	(void)peer;
	errno = ENOSYS;
	return -1;
}
#endif
