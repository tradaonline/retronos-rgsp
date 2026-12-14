/* SPDX-License-Identifier: GPL-3.0-only */
/* Event-driven headphone jack monitor for Anbernic RG SP (Allwinner H700
 * extcon0 + snd_soc_sunxi_component_jack). Drains NETLINK_KOBJECT_UEVENT on
 * each frame (0 sysfs opens while idle/playing) and falls back to 250 ms
 * rate-limited sysfs polling if the netlink socket cannot be opened. */
#ifndef ZYPEROS_RGSP_JACK_H
#define ZYPEROS_RGSP_JACK_H

#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
	int cached;
	int nl_fd;
	bool nl_tried;
	unsigned long long last_ms;
} rgsp_jack_mon;

#define RGSP_JACK_MON_INIT { -1, -1, false, 0 }

static inline int rgsp_jack_read_raw(void)
{
	char buf[64] = "";
	int fd = open("/sys/class/switch/extcon0/state", O_RDONLY | O_CLOEXEC);

	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			return strstr(buf, "HEADPHONE=1") != NULL ? 1 : 0;
		}
	}
	fd = open("/sys/module/snd_soc_sunxi_component_jack/parameters/jack_state", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			return atoi(buf) != 0 ? 1 : 0;
		}
	}
	return 0;
}

static inline int rgsp_jack_poll(rgsp_jack_mon *m, unsigned long long now_ms)
{
	if (m->cached < 0) {
		m->cached = rgsp_jack_read_raw();
		m->last_ms = now_ms;
	}
	if (!m->nl_tried) {
		struct sockaddr_nl sa;
		int fd;

		m->nl_tried = true;
		memset(&sa, 0, sizeof sa);
		sa.nl_family = AF_NETLINK;
		sa.nl_groups = 1;
		fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
		if (fd >= 0 && bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
			close(fd);
			fd = -1;
		}
		m->nl_fd = fd;
	}
	if (m->nl_fd >= 0) {
		bool dirty = false;
		char buf[1024];

		for (;;) {
			ssize_t n = recv(m->nl_fd, buf, sizeof buf - 1, MSG_DONTWAIT);
			ssize_t off = 0;

			if (n < 0) {
				if (errno == ENOBUFS) {
					dirty = true;
					continue;
				}
				break;
			}
			buf[n] = '\0';
			while (off < n) {
				size_t len = strnlen(buf + off, (size_t)(n - off));
				if (strstr(buf + off, "extcon") || strstr(buf + off, "jack"))
					dirty = true;
				off += (ssize_t)len + 1;
			}
		}
		if (dirty) m->cached = rgsp_jack_read_raw();
		return m->cached;
	}
	if (now_ms - m->last_ms >= 250ULL) {
		m->last_ms = now_ms;
		m->cached = rgsp_jack_read_raw();
	}
	return m->cached;
}

static inline void rgsp_jack_close(rgsp_jack_mon *m)
{
	if (m->nl_fd >= 0) {
		close(m->nl_fd);
		m->nl_fd = -1;
	}
	m->nl_tried = false;
	m->cached = -1;
}

#endif
