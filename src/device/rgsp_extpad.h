/* SPDX-License-Identifier: GPL-3.0-only */
/* Event-driven external/Bluetooth gamepad monitor and pure key/axis helpers
 * for Anbernic RG SP (Linux evdev hotplug via NETLINK_KOBJECT_UEVENT). */
#ifndef ZYPEROS_RGSP_EXTPAD_H
#define ZYPEROS_RGSP_EXTPAD_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RGSP_EXTPAD_CFG "/tmp/zyperos_btpad.cfg"

#define RGSP_EXT_LAYOUT_NINTENDO 0
#define RGSP_EXT_LAYOUT_XBOX     1

enum {
	RGSP_EXT_UP = 0,
	RGSP_EXT_DOWN,
	RGSP_EXT_LEFT,
	RGSP_EXT_RIGHT,
	RGSP_EXT_A,
	RGSP_EXT_B,
	RGSP_EXT_X,
	RGSP_EXT_Y,
	RGSP_EXT_L1,
	RGSP_EXT_R1,
	RGSP_EXT_L2,
	RGSP_EXT_R2,
	RGSP_EXT_SELECT,
	RGSP_EXT_START,
	RGSP_EXT_MENU,
	RGSP_EXT_L3,
	RGSP_EXT_R3,
	RGSP_EXT_COUNT
};

#define RGSP_EXT_BIT(b) (1u << (b))

static inline bool rgsp_extpad_cfg_write_at(const char *path, int port, int layout)
{
	char tmp[512];
	FILE *f;

	if (!path) return false;
	if (port < 1) port = 1;
	if (port > 2) port = 2;
	if (layout < 0) layout = 0;
	if (layout > 1) layout = 1;
	if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return false;
	f = fopen(tmp, "w");
	if (!f) return false;
	fprintf(f, "port=%d\nlayout=%d\n", port, layout);
	if (fclose(f) != 0) {
		unlink(tmp);
		return false;
	}
	if (rename(tmp, path) != 0) {
		unlink(tmp);
		return false;
	}
	return true;
}

static inline bool rgsp_extpad_cfg_write(int port, int layout)
{
	return rgsp_extpad_cfg_write_at(RGSP_EXTPAD_CFG, port, layout);
}

static inline void rgsp_extpad_cfg_read_at(const char *path, int *port, int *layout)
{
	int p = 1, l = RGSP_EXT_LAYOUT_NINTENDO;
	char line[64];
	FILE *f;

	if (path && (f = fopen(path, "r"))) {
		while (fgets(line, sizeof line, f)) {
			if (!strncmp(line, "port=", 5)) {
				int v = atoi(line + 5);
				if (v == 1 || v == 2) p = v;
			} else if (!strncmp(line, "layout=", 7)) {
				int v = atoi(line + 7);
				if (v == 0 || v == 1) l = v;
			}
		}
		fclose(f);
	}
	if (port) *port = p;
	if (layout) *layout = l;
}

static inline void rgsp_extpad_cfg_read(int *port, int *layout)
{
	rgsp_extpad_cfg_read_at(RGSP_EXTPAD_CFG, port, layout);
}

typedef enum {
	RGSP_HID_STD = 0,       /* Standard Linux gamepad (!BTN_C || !BTN_Z) */
	RGSP_HID_COMPACT10 = 1, /* 10-button sequential HID + analog L2/R2 (045e:02e0) */
	RGSP_HID_COMPACT12 = 2  /* 12..14-button sequential HID with digital L2/R2 (Switch Pro 0x3f) */
} rgsp_hid_kind;

/* Pure evdev key code mapper using numeric Linux constants so host checks
 * do not require <linux/input-event-codes.h>. */
static inline int rgsp_extpad_map_key(int code, rgsp_hid_kind kind, int layout)
{
	bool nintendo = (layout != RGSP_EXT_LAYOUT_XBOX);

	switch (code) {
	case 0x220: return RGSP_EXT_UP;     /* BTN_DPAD_UP */
	case 0x221: return RGSP_EXT_DOWN;   /* BTN_DPAD_DOWN */
	case 0x222: return RGSP_EXT_LEFT;   /* BTN_DPAD_LEFT */
	case 0x223: return RGSP_EXT_RIGHT;  /* BTN_DPAD_RIGHT */
	case 139:                           /* KEY_MENU (System Main Menu, e.g. 045e:02e0 Xbox Home) */
	case 172:   return RGSP_EXT_MENU;   /* KEY_HOMEPAGE */
	default: break;
	}
	if (kind == RGSP_HID_COMPACT10) {
		switch (code) {
		case 0x130: return nintendo ? RGSP_EXT_B : RGSP_EXT_A; /* BTN_SOUTH */
		case 0x131: return nintendo ? RGSP_EXT_A : RGSP_EXT_B; /* BTN_EAST */
		case 0x132: return nintendo ? RGSP_EXT_Y : RGSP_EXT_X; /* BTN_C */
		case 0x133: return nintendo ? RGSP_EXT_X : RGSP_EXT_Y; /* BTN_NORTH */
		case 0x134: return RGSP_EXT_L1;     /* BTN_WEST */
		case 0x135: return RGSP_EXT_R1;     /* BTN_Z */
		case 0x136: return RGSP_EXT_SELECT; /* BTN_TL -> View/Select */
		case 0x137: return RGSP_EXT_START;  /* BTN_TR -> Menu/Start */
		case 0x138: return RGSP_EXT_L3;     /* BTN_TL2 -> L3 */
		case 0x139: return RGSP_EXT_R3;     /* BTN_TR2 -> R3 */
		case 0x13c: return RGSP_EXT_MENU;   /* BTN_MODE */
		default: return -1;
		}
	}
	if (kind == RGSP_HID_COMPACT12) {
		switch (code) {
		case 0x130: return nintendo ? RGSP_EXT_B : RGSP_EXT_A; /* BTN_SOUTH */
		case 0x131: return nintendo ? RGSP_EXT_A : RGSP_EXT_B; /* BTN_EAST */
		case 0x132: return nintendo ? RGSP_EXT_Y : RGSP_EXT_X; /* BTN_C */
		case 0x133: return nintendo ? RGSP_EXT_X : RGSP_EXT_Y; /* BTN_NORTH */
		case 0x134: return RGSP_EXT_L1;     /* BTN_WEST */
		case 0x135: return RGSP_EXT_R1;     /* BTN_Z */
		case 0x136: return RGSP_EXT_L2;     /* BTN_TL */
		case 0x137: return RGSP_EXT_R2;     /* BTN_TR */
		case 0x138: return RGSP_EXT_SELECT; /* BTN_TL2 */
		case 0x139: return RGSP_EXT_START;  /* BTN_TR2 */
		case 0x13a: return RGSP_EXT_L3;     /* BTN_SELECT */
		case 0x13b: return RGSP_EXT_R3;     /* BTN_START */
		case 0x13c: return RGSP_EXT_MENU;   /* BTN_MODE */
		default: return -1;
		}
	}
	switch (code) {
	case 0x130: return nintendo ? RGSP_EXT_B : RGSP_EXT_A; /* BTN_SOUTH / BTN_A */
	case 0x131: return nintendo ? RGSP_EXT_A : RGSP_EXT_B; /* BTN_EAST / BTN_B */
	case 0x133: return nintendo ? RGSP_EXT_Y : RGSP_EXT_X; /* BTN_NORTH / BTN_X */
	case 0x134: return nintendo ? RGSP_EXT_X : RGSP_EXT_Y; /* BTN_WEST / BTN_Y */
	case 0x136: return RGSP_EXT_L1;     /* BTN_TL */
	case 0x137: return RGSP_EXT_R1;     /* BTN_TR */
	case 0x138: return RGSP_EXT_L2;     /* BTN_TL2 */
	case 0x139: return RGSP_EXT_R2;     /* BTN_TR2 */
	case 0x13a:                         /* BTN_SELECT */
	case 158:   return RGSP_EXT_SELECT; /* KEY_BACK */
	case 0x13b: return RGSP_EXT_START;  /* BTN_START */
	case 0x13c: return RGSP_EXT_MENU;   /* BTN_MODE */
	case 0x13d: return RGSP_EXT_L3;     /* BTN_THUMBL */
	case 0x13e: return RGSP_EXT_R3;     /* BTN_THUMBR */
	default: return -1;
	}
}

static inline int16_t rgsp_extpad_norm_axis(int val, int minv, int maxv)
{
	long long span, num, v;

	if (maxv <= minv) return 0;
	span = (long long)maxv - (long long)minv;
	if (val < minv) val = minv;
	if (val > maxv) val = maxv;
	num = ((long long)val - (long long)minv) * 65534LL - span * 32767LL;
	v = num / span;
	if (v > -3932 && v < 3932) return 0;
	if (v > 32767) v = 32767;
	if (v < -32767) v = -32767;
	return (int16_t)v;
}

static inline bool rgsp_extpad_trig_down(int val, int minv, int maxv)
{
	return maxv > minv && (long long)(val - minv) * 4LL > (long long)(maxv - minv);
}

/* HID Usage Page: Physical Interface (0x05 0x0f), Usage PID Set Effect (0x09 0x21),
 * Report ID 3 (0x85 0x03) — used by Xbox Wireless BT PID rumble over hidraw. */
static inline bool rgsp_extpad_has_pid_report3(const uint8_t *desc, size_t len)
{
	static const uint8_t sig[6] = { 0x05, 0x0f, 0x09, 0x21, 0x85, 0x03 };

	if (!desc || len < sizeof sig) return false;
	for (size_t i = 0; i <= len - sizeof sig; i++) {
		if (memcmp(desc + i, sig, sizeof sig) == 0)
			return true;
	}
	return false;
}

static inline void rgsp_extpad_rumble_report(uint16_t strong, uint16_t weak,
                                             uint8_t duration_10ms, uint8_t out[9])
{
	uint8_t s = (uint8_t)(((unsigned)strong * 100u + 32767u) / 65535u);
	uint8_t w = (uint8_t)(((unsigned)weak   * 100u + 32767u) / 65535u);

	if (strong > 0 && s == 0) s = 1;
	if (weak > 0 && w == 0) w = 1;
	out[0] = 0x03; /* Report ID 3: PID Set Effect */
	out[1] = 0x03; /* Enable left/weak (0x01) + right/strong (0x02) actuators */
	out[2] = 0x00; /* Left trigger actuator magnitude */
	out[3] = 0x00; /* Right trigger actuator magnitude */
	out[4] = s;    /* Strong / low-frequency actuator (0..100) */
	out[5] = w;    /* Weak / high-frequency actuator (0..100) */
	if (s || w) {
		out[6] = duration_10ms ? duration_10ms : 0xFF;
		out[7] = 0x00;
		out[8] = duration_10ms ? 0x00 : 0xEB;
	} else {
		out[6] = 0x00;
		out[7] = 0x00;
		out[8] = 0x00;
	}
}

#ifdef __linux__

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <linux/netlink.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

typedef enum {
	RGSP_RUMBLE_NONE = 0,
	RGSP_RUMBLE_EVFF = 1,
	RGSP_RUMBLE_HIDRAW3 = 2
} rgsp_rumble_kind;

#define RGSP_EXT_BPL   (8 * (int)sizeof(long))
#define RGSP_EXT_NLONGS(m) (((m) + RGSP_EXT_BPL) / RGSP_EXT_BPL)
#define RGSP_EXT_BSET(a, b) (((a)[(b) / RGSP_EXT_BPL] >> ((b) % RGSP_EXT_BPL)) & 1UL)

typedef struct {
	int           fd;
	int           nl_fd;
	bool          nl_tried;
	bool          need_scan;
	char          path[32];
	char          name[64];
	rgsp_hid_kind hid_kind;
	int           layout;
	uint32_t buttons;
	uint32_t key_bits;
	uint32_t hat_bits;
	uint32_t trig_bits;
	int16_t  axes[4];
	bool     has_lstick;
	bool     has_rstick;
	int      hat_x;
	int      hat_y;
	int      code_lx, min_lx, max_lx;
	int      code_ly, min_ly, max_ly;
	int              code_rx, min_rx, max_rx;
	int              code_ry, min_ry, max_ry;
	int              code_l2, min_l2, max_l2;
	int              code_r2, min_r2, max_r2;
	rgsp_rumble_kind rumble_kind;
	int              rumble_fd;
	int              rumble_ff_id;
	bool             rumble_playing;
} rgsp_extpad_mon;

#define RGSP_EXTPAD_MON_INIT { \
	-1, -1, false, false, "", "", RGSP_HID_STD, RGSP_EXT_LAYOUT_NINTENDO, \
	0, 0, 0, 0, { 0, 0, 0, 0 }, false, false, 0, 0, \
	-1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, \
	RGSP_RUMBLE_NONE, -1, -1, false \
}

static inline bool rgsp_extpad_builtin_name(const char *name)
{
	return !strcmp(name, "ANBERNIC-keys") ||
	       !strcmp(name, "axp2202-pek") ||
	       !strcmp(name, "dierct-keys-polled") ||
	       !strncmp(name, "ZyperOS ", 8);
}

static inline void rgsp_extpad_reset_axes(rgsp_extpad_mon *m)
{
	m->has_lstick = m->has_rstick = false;
	m->hat_x = m->hat_y = 0;
	m->code_lx = m->code_ly = m->code_rx = m->code_ry = m->code_l2 = m->code_r2 = -1;
	m->min_lx = m->max_lx = m->min_ly = m->max_ly = 0;
	m->min_rx = m->max_rx = m->min_ry = m->max_ry = 0;
	m->min_l2 = m->max_l2 = m->min_r2 = m->max_r2 = 0;
	memset(m->axes, 0, sizeof m->axes);
}

static inline void rgsp_extpad_disconnect(rgsp_extpad_mon *m)
{
	if (m->fd >= 0) {
		close(m->fd);
		m->fd = -1;
	}
	if (m->rumble_fd >= 0) {
		close(m->rumble_fd);
		m->rumble_fd = -1;
	}
	m->rumble_kind = RGSP_RUMBLE_NONE;
	m->rumble_ff_id = -1;
	m->rumble_playing = false;
	m->path[0] = '\0';
	m->name[0] = '\0';
	m->hid_kind = RGSP_HID_STD;
	m->buttons = m->key_bits = m->hat_bits = m->trig_bits = 0;
	rgsp_extpad_reset_axes(m);
}

static inline bool rgsp_extpad_probe_hidraw_dir(rgsp_extpad_mon *m, const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *de;

	if (!d) return false;
	while ((de = readdir(d))) {
		char dev[64];
		struct hidraw_report_descriptor rd;
		int rfd, sz = 0;

		if (strncmp(de->d_name, "hidraw", 6)) continue;
		snprintf(dev, sizeof dev, "/dev/%s", de->d_name);
		rfd = open(dev, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (rfd < 0) continue;
		if (ioctl(rfd, HIDIOCGRDESCSIZE, &sz) == 0 && sz > 0 && sz <= HID_MAX_DESCRIPTOR_SIZE) {
			memset(&rd, 0, sizeof rd);
			rd.size = (unsigned)sz;
			if (ioctl(rfd, HIDIOCGRDESC, &rd) == 0 &&
			    rgsp_extpad_has_pid_report3(rd.value, rd.size)) {
				m->rumble_fd = rfd;
				m->rumble_kind = RGSP_RUMBLE_HIDRAW3;
				closedir(d);
				return true;
			}
		}
		close(rfd);
	}
	closedir(d);
	return false;
}

static inline void rgsp_extpad_rumble_probe(rgsp_extpad_mon *m, const char *evname)
{
	unsigned long ff[RGSP_EXT_NLONGS(FF_MAX)];
	char dir[96];

	memset(ff, 0, sizeof ff);
	if (ioctl(m->fd, EVIOCGBIT(EV_FF, sizeof ff), ff) >= 0 && RGSP_EXT_BSET(ff, FF_RUMBLE)) {
		int rfd = open(m->path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (rfd >= 0) {
			m->rumble_fd = rfd;
			m->rumble_kind = RGSP_RUMBLE_EVFF;
			m->rumble_ff_id = -1;
			m->rumble_playing = false;
			return;
		}
	}
	snprintf(dir, sizeof dir, "/sys/class/input/%s/device/device/hidraw", evname);
	if (rgsp_extpad_probe_hidraw_dir(m, dir)) return;
	snprintf(dir, sizeof dir, "/sys/class/input/%s/device/hidraw", evname);
	rgsp_extpad_probe_hidraw_dir(m, dir);
}

static inline bool rgsp_extpad_has_rumble(const rgsp_extpad_mon *m)
{
	return m->fd >= 0 && m->rumble_fd >= 0 && m->rumble_kind != RGSP_RUMBLE_NONE;
}

static inline bool rgsp_extpad_rumble_write_fd(int fd, rgsp_rumble_kind kind, int *ff_id,
                                               bool *playing, uint16_t strong, uint16_t weak,
                                               uint16_t ms)
{
	if (fd < 0 || kind == RGSP_RUMBLE_NONE) return false;
	if (kind == RGSP_RUMBLE_HIDRAW3) {
		uint8_t rep[9];
		uint8_t dur = 0;

		if (ms > 0) {
			unsigned d = ((unsigned)ms + 9u) / 10u;
			dur = (uint8_t)(d > 255u ? 255u : d);
		}
		rgsp_extpad_rumble_report(strong, weak, dur, rep);
		return write(fd, rep, sizeof rep) == (ssize_t)sizeof rep;
	}
	if (kind == RGSP_RUMBLE_EVFF) {
		struct ff_effect e;
		struct input_event ev;

		if (!strong && !weak) {
			if (*playing && *ff_id >= 0) {
				memset(&ev, 0, sizeof ev);
				ev.type = EV_FF;
				ev.code = (uint16_t)*ff_id;
				ev.value = 0;
				if (write(fd, &ev, sizeof ev) != (ssize_t)sizeof ev) return false;
			}
			*playing = false;
			return true;
		}
		memset(&e, 0, sizeof e);
		e.type = FF_RUMBLE;
		e.id = (int16_t)*ff_id;
		e.replay.length = ms;
		e.u.rumble.strong_magnitude = strong;
		e.u.rumble.weak_magnitude = weak;
		if (ioctl(fd, EVIOCSFF, &e) < 0) return false;
		*ff_id = e.id;
		memset(&ev, 0, sizeof ev);
		ev.type = EV_FF;
		ev.code = (uint16_t)*ff_id;
		ev.value = 1;
		if (write(fd, &ev, sizeof ev) != (ssize_t)sizeof ev) return false;
		*playing = true;
		return true;
	}
	return false;
}

static inline bool rgsp_extpad_rumble_write(rgsp_extpad_mon *m, uint16_t strong, uint16_t weak, uint16_t ms)
{
	if (!rgsp_extpad_has_rumble(m)) return false;
	return rgsp_extpad_rumble_write_fd(m->rumble_fd, m->rumble_kind,
	                                   &m->rumble_ff_id, &m->rumble_playing,
	                                   strong, weak, ms);
}

static inline void rgsp_extpad_apply_hat(rgsp_extpad_mon *m, int code, int val)
{
	if (code == ABS_HAT0X) {
		m->hat_x = val;
		m->hat_bits &= ~(RGSP_EXT_BIT(RGSP_EXT_LEFT) | RGSP_EXT_BIT(RGSP_EXT_RIGHT));
		if (val < 0) m->hat_bits |= RGSP_EXT_BIT(RGSP_EXT_LEFT);
		else if (val > 0) m->hat_bits |= RGSP_EXT_BIT(RGSP_EXT_RIGHT);
	} else if (code == ABS_HAT0Y) {
		m->hat_y = val;
		m->hat_bits &= ~(RGSP_EXT_BIT(RGSP_EXT_UP) | RGSP_EXT_BIT(RGSP_EXT_DOWN));
		if (val < 0) m->hat_bits |= RGSP_EXT_BIT(RGSP_EXT_UP);
		else if (val > 0) m->hat_bits |= RGSP_EXT_BIT(RGSP_EXT_DOWN);
	}
}

static inline void rgsp_extpad_apply_abs(rgsp_extpad_mon *m, int code, int val)
{
	if (code == ABS_HAT0X || code == ABS_HAT0Y) {
		rgsp_extpad_apply_hat(m, code, val);
		return;
	}
	if (code == m->code_lx) m->axes[0] = rgsp_extpad_norm_axis(val, m->min_lx, m->max_lx);
	if (code == m->code_ly) m->axes[1] = rgsp_extpad_norm_axis(val, m->min_ly, m->max_ly);
	if (code == m->code_rx) m->axes[2] = rgsp_extpad_norm_axis(val, m->min_rx, m->max_rx);
	if (code == m->code_ry) m->axes[3] = rgsp_extpad_norm_axis(val, m->min_ry, m->max_ry);
	if (code == m->code_l2) {
		if (rgsp_extpad_trig_down(val, m->min_l2, m->max_l2))
			m->trig_bits |= RGSP_EXT_BIT(RGSP_EXT_L2);
		else
			m->trig_bits &= ~RGSP_EXT_BIT(RGSP_EXT_L2);
	}
	if (code == m->code_r2) {
		if (rgsp_extpad_trig_down(val, m->min_r2, m->max_r2))
			m->trig_bits |= RGSP_EXT_BIT(RGSP_EXT_R2);
		else
			m->trig_bits &= ~RGSP_EXT_BIT(RGSP_EXT_R2);
	}
}

static inline void rgsp_extpad_resync(rgsp_extpad_mon *m)
{
	unsigned long keys[RGSP_EXT_NLONGS(KEY_MAX)];
	struct input_absinfo ai;
	int c;

	if (m->fd < 0) return;
	memset(keys, 0, sizeof keys);
	m->key_bits = 0;
	if (ioctl(m->fd, EVIOCGKEY(sizeof keys), keys) == 0) {
		for (c = BTN_MISC; c <= BTN_THUMBR; c++) {
			int b;
			if (!RGSP_EXT_BSET(keys, c)) continue;
			b = rgsp_extpad_map_key(c, m->hid_kind, m->layout);
			if (b >= 0) m->key_bits |= RGSP_EXT_BIT(b);
		}
		if (RGSP_EXT_BSET(keys, KEY_MENU)) {
			int b = rgsp_extpad_map_key(KEY_MENU, m->hid_kind, m->layout);
			if (b >= 0) m->key_bits |= RGSP_EXT_BIT(b);
		}
		if (RGSP_EXT_BSET(keys, KEY_BACK)) {
			int b = rgsp_extpad_map_key(KEY_BACK, m->hid_kind, m->layout);
			if (b >= 0) m->key_bits |= RGSP_EXT_BIT(b);
		}
		if (RGSP_EXT_BSET(keys, KEY_HOMEPAGE)) {
			int b = rgsp_extpad_map_key(KEY_HOMEPAGE, m->hid_kind, m->layout);
			if (b >= 0) m->key_bits |= RGSP_EXT_BIT(b);
		}
		for (c = BTN_DPAD_UP; c <= BTN_DPAD_RIGHT; c++) {
			int b;
			if (!RGSP_EXT_BSET(keys, c)) continue;
			b = rgsp_extpad_map_key(c, m->hid_kind, m->layout);
			if (b >= 0) m->key_bits |= RGSP_EXT_BIT(b);
		}
	}
	if (ioctl(m->fd, EVIOCGABS(ABS_HAT0X), &ai) == 0) rgsp_extpad_apply_hat(m, ABS_HAT0X, ai.value);
	if (ioctl(m->fd, EVIOCGABS(ABS_HAT0Y), &ai) == 0) rgsp_extpad_apply_hat(m, ABS_HAT0Y, ai.value);
	if (m->code_lx >= 0 && ioctl(m->fd, EVIOCGABS(m->code_lx), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_lx, ai.value);
	if (m->code_ly >= 0 && ioctl(m->fd, EVIOCGABS(m->code_ly), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_ly, ai.value);
	if (m->code_rx >= 0 && ioctl(m->fd, EVIOCGABS(m->code_rx), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_rx, ai.value);
	if (m->code_ry >= 0 && ioctl(m->fd, EVIOCGABS(m->code_ry), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_ry, ai.value);
	if (m->code_l2 >= 0 && ioctl(m->fd, EVIOCGABS(m->code_l2), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_l2, ai.value);
	if (m->code_r2 >= 0 && ioctl(m->fd, EVIOCGABS(m->code_r2), &ai) == 0) rgsp_extpad_apply_abs(m, m->code_r2, ai.value);
	m->buttons = m->key_bits | m->hat_bits | m->trig_bits;
}

static inline bool rgsp_extpad_probe_abs(int fd, int code, int *out_code, int *out_min, int *out_max)
{
	struct input_absinfo ai;

	if (ioctl(fd, EVIOCGABS(code), &ai) != 0 || ai.maximum <= ai.minimum) return false;
	*out_code = code;
	*out_min = ai.minimum;
	*out_max = ai.maximum;
	return true;
}

static inline void rgsp_extpad_scan(rgsp_extpad_mon *m)
{
	unsigned long keys[RGSP_EXT_NLONGS(KEY_MAX)];
	unsigned long abs[RGSP_EXT_NLONGS(ABS_MAX)];
	char path[32], name[64], evname[16];
	int i, fd;

	if (m->fd >= 0) {
		if (access(m->path, F_OK) == 0) return;
		fprintf(stderr, "extpad: disconnected %s (%s)\n", m->path, m->name);
		rgsp_extpad_disconnect(m);
	}
	for (i = 0; i < 32; i++) {
		snprintf(evname, sizeof evname, "event%d", i);
		snprintf(path, sizeof path, "/dev/input/%s", evname);
		if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) continue;
		memset(name, 0, sizeof name);
		if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) < 0 || rgsp_extpad_builtin_name(name)) {
			close(fd);
			continue;
		}
		memset(keys, 0, sizeof keys);
		if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 || !RGSP_EXT_BSET(keys, BTN_SOUTH)) {
			close(fd);
			continue;
		}
		m->fd = fd;
		snprintf(m->path, sizeof m->path, "%s", path);
		snprintf(m->name, sizeof m->name, "%s", name);
		if (RGSP_EXT_BSET(keys, BTN_C) && RGSP_EXT_BSET(keys, BTN_Z))
			m->hid_kind = (RGSP_EXT_BSET(keys, BTN_SELECT) || RGSP_EXT_BSET(keys, BTN_START))
			            ? RGSP_HID_COMPACT12 : RGSP_HID_COMPACT10;
		else
			m->hid_kind = RGSP_HID_STD;
		m->key_bits = m->hat_bits = m->trig_bits = m->buttons = 0;
		rgsp_extpad_reset_axes(m);

		memset(abs, 0, sizeof abs);
		if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs) >= 0) {
			bool has_rx = RGSP_EXT_BSET(abs, ABS_RX) && RGSP_EXT_BSET(abs, ABS_RY);
			bool has_zz = RGSP_EXT_BSET(abs, ABS_Z) && RGSP_EXT_BSET(abs, ABS_RZ);
			bool has_brg = RGSP_EXT_BSET(abs, ABS_BRAKE) || RGSP_EXT_BSET(abs, ABS_GAS);
			bool rstick_uses_zz = false;

			if (RGSP_EXT_BSET(abs, ABS_X) && RGSP_EXT_BSET(abs, ABS_Y)) {
				if (rgsp_extpad_probe_abs(fd, ABS_X, &m->code_lx, &m->min_lx, &m->max_lx) &&
				    rgsp_extpad_probe_abs(fd, ABS_Y, &m->code_ly, &m->min_ly, &m->max_ly))
					m->has_lstick = true;
			}
			if (has_rx) {
				if (rgsp_extpad_probe_abs(fd, ABS_RX, &m->code_rx, &m->min_rx, &m->max_rx) &&
				    rgsp_extpad_probe_abs(fd, ABS_RY, &m->code_ry, &m->min_ry, &m->max_ry))
					m->has_rstick = true;
			} else if (has_zz && has_brg) {
				if (rgsp_extpad_probe_abs(fd, ABS_Z, &m->code_rx, &m->min_rx, &m->max_rx) &&
				    rgsp_extpad_probe_abs(fd, ABS_RZ, &m->code_ry, &m->min_ry, &m->max_ry)) {
					m->has_rstick = true;
					rstick_uses_zz = true;
				}
			}
			if (has_brg) {
				if (RGSP_EXT_BSET(abs, ABS_BRAKE))
					rgsp_extpad_probe_abs(fd, ABS_BRAKE, &m->code_l2, &m->min_l2, &m->max_l2);
				if (RGSP_EXT_BSET(abs, ABS_GAS))
					rgsp_extpad_probe_abs(fd, ABS_GAS, &m->code_r2, &m->min_r2, &m->max_r2);
			} else if (has_zz && !rstick_uses_zz) {
				rgsp_extpad_probe_abs(fd, ABS_Z, &m->code_l2, &m->min_l2, &m->max_l2);
				rgsp_extpad_probe_abs(fd, ABS_RZ, &m->code_r2, &m->min_r2, &m->max_r2);
			}
		}
		rgsp_extpad_resync(m);
		rgsp_extpad_rumble_probe(m, evname);
		fprintf(stderr, "extpad: opened %s (%s, %s, sticks=%d/%d, triggers=%d/%d, rumble=%s)\n",
		        m->path, m->name,
		        m->hid_kind == RGSP_HID_COMPACT10 ? "compact10" :
		        m->hid_kind == RGSP_HID_COMPACT12 ? "compact12" : "std",
		        m->has_lstick ? 1 : 0, m->has_rstick ? 1 : 0,
		        m->code_l2 >= 0 ? 1 : 0, m->code_r2 >= 0 ? 1 : 0,
		        m->rumble_kind == RGSP_RUMBLE_EVFF ? "evff" :
		        m->rumble_kind == RGSP_RUMBLE_HIDRAW3 ? "hidraw" : "none");
		return;
	}
}

static inline void rgsp_extpad_init(rgsp_extpad_mon *m, int layout)
{
	m->layout = (layout == RGSP_EXT_LAYOUT_XBOX) ? RGSP_EXT_LAYOUT_XBOX : RGSP_EXT_LAYOUT_NINTENDO;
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
	m->need_scan = false;
	rgsp_extpad_scan(m);
}

static inline void rgsp_extpad_set_layout(rgsp_extpad_mon *m, int layout)
{
	int norm = (layout == RGSP_EXT_LAYOUT_XBOX) ? RGSP_EXT_LAYOUT_XBOX : RGSP_EXT_LAYOUT_NINTENDO;

	if (norm == m->layout) return;
	m->layout = norm;
	if (m->fd >= 0) rgsp_extpad_resync(m);
}

static inline void rgsp_extpad_close(rgsp_extpad_mon *m)
{
	rgsp_extpad_disconnect(m);
	if (m->nl_fd >= 0) {
		close(m->nl_fd);
		m->nl_fd = -1;
	}
	m->nl_tried = false;
	m->need_scan = false;
}

static inline void rgsp_extpad_poll(rgsp_extpad_mon *m)
{
	struct input_event ev[32];
	ssize_t n;

	if (m->nl_fd >= 0) {
		char buf[1024];

		for (;;) {
			ssize_t off = 0;
			n = recv(m->nl_fd, buf, sizeof buf - 1, MSG_DONTWAIT);
			if (n < 0) {
				if (errno == ENOBUFS) {
					m->need_scan = true;
					continue;
				}
				break;
			}
			buf[n] = '\0';
			while (off < n) {
				size_t len = strnlen(buf + off, (size_t)(n - off));
				if (strstr(buf + off, "SUBSYSTEM=input") || strstr(buf + off, "/input/event"))
					m->need_scan = true;
				off += (ssize_t)len + 1;
			}
		}
	}
	if (m->need_scan) {
		m->need_scan = false;
		rgsp_extpad_scan(m);
	}
	while (m->fd >= 0) {
		n = read(m->fd, ev, sizeof ev);
		if (n < 0) {
			if (errno == ENODEV) {
				fprintf(stderr, "extpad: removed %s (%s)\n", m->path, m->name);
				rgsp_extpad_disconnect(m);
				m->need_scan = true;
			}
			break;
		}
		if (n == 0) break;
		for (size_t i = 0; i < (size_t)n / sizeof ev[0]; i++) {
			if (ev[i].type == EV_SYN && ev[i].code == SYN_DROPPED) {
				rgsp_extpad_resync(m);
			} else if (ev[i].type == EV_ABS) {
				rgsp_extpad_apply_abs(m, ev[i].code, ev[i].value);
			} else if (ev[i].type == EV_KEY && ev[i].value != 2) {
				int b = rgsp_extpad_map_key(ev[i].code, m->hid_kind, m->layout);
				if (b >= 0) {
					if (ev[i].value) m->key_bits |= RGSP_EXT_BIT(b);
					else             m->key_bits &= ~RGSP_EXT_BIT(b);
				}
			}
		}
		m->buttons = m->key_bits | m->hat_bits | m->trig_bits;
	}
}

static inline void rgsp_extpad_flush(rgsp_extpad_mon *m)
{
	struct input_event ev[32];

	while (m->fd >= 0 && read(m->fd, ev, sizeof ev) > 0) { }
	if (m->fd >= 0) rgsp_extpad_resync(m);
}

#endif /* __linux__ */

#endif /* ZYPEROS_RGSP_EXTPAD_H */
