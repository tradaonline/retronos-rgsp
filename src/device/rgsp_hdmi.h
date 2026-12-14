/* SPDX-License-Identifier: GPL-3.0-only */
/* Event-driven HDMI hotplug monitor for Anbernic RG SP (Allwinner H700
 * extcon/switch). Reads sysfs once on init and re-reads only when
 * NETLINK_KOBJECT_UEVENT reports an extcon/switch/hdmi event. */
#ifndef ZYPEROS_RGSP_HDMI_H
#define ZYPEROS_RGSP_HDMI_H

#include <stdbool.h>
#include <string.h>

static inline int rgsp_hdmi_parse_state(const char *text, bool bare_bool)
{
	const char *p;

	if (!text) return 0;
	if (strstr(text, "HDMI=1") != NULL) return 1;
	if (bare_bool) {
		p = text;
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		if (*p == '1') return 1;
	}
	return 0;
}

#ifdef __linux__

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
	int  cached;
	int  nl_fd;
	bool nl_tried;
} rgsp_hdmi_mon;

#define RGSP_HDMI_MON_INIT { -1, -1, false }

static inline int rgsp_hdmi_read_file(const char *path, bool bare_bool)
{
	char buf[128] = "";
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0) return -1;
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0) return 0;
	buf[n] = '\0';
	return rgsp_hdmi_parse_state(buf, bare_bool);
}

static inline int rgsp_hdmi_read_dir(const char *root)
{
	DIR *d = opendir(root);
	struct dirent *de;

	if (!d) return -1;
	while ((de = readdir(d))) {
		char path[320];
		int v;

		if (de->d_name[0] == '.') continue;
		snprintf(path, sizeof path, "%s/%s/state", root, de->d_name);
		v = rgsp_hdmi_read_file(path, !strcmp(de->d_name, "hdmi"));
		if (v == 1) {
			closedir(d);
			return 1;
		}
	}
	closedir(d);
	return 0;
}

static inline int rgsp_hdmi_read_raw(void)
{
	int v;

	v = rgsp_hdmi_read_file("/sys/class/extcon/hdmi/state", true);
	if (v >= 0) return v;
	v = rgsp_hdmi_read_file("/sys/class/switch/hdmi/state", true);
	if (v >= 0) return v;
	if (rgsp_hdmi_read_dir("/sys/class/extcon") == 1) return 1;
	if (rgsp_hdmi_read_dir("/sys/class/switch") == 1) return 1;
	return 0;
}

static inline int rgsp_hdmi_nl_fd(const rgsp_hdmi_mon *m) { return m->nl_fd; }

static inline int rgsp_hdmi_poll(rgsp_hdmi_mon *m)
{
	if (m->cached < 0)
		m->cached = rgsp_hdmi_read_raw();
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
				if (strstr(buf + off, "extcon") ||
				    strstr(buf + off, "switch") ||
				    strstr(buf + off, "hdmi"))
					dirty = true;
				off += (ssize_t)len + 1;
			}
		}
		if (dirty) m->cached = rgsp_hdmi_read_raw();
	}
	return m->cached;
}

static inline void rgsp_hdmi_close(rgsp_hdmi_mon *m)
{
	if (m->nl_fd >= 0) {
		close(m->nl_fd);
		m->nl_fd = -1;
	}
	m->nl_tried = false;
	m->cached = -1;
}

#endif /* __linux__ */

#endif /* ZYPEROS_RGSP_HDMI_H */
