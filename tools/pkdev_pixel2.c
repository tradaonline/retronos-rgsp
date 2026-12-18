/* SPDX-License-Identifier: GPL-3.0-only */
/* The GKD Pixel 2's hardware as portkeys drives it (tools/pkdev.h): the
 * RK817's "Master Playback Volume" in the window of the output in use and a
 * USB-C DAC's "USB Playback Volume", the backlight's sysfs file, and the
 * RK817's fuel gauge and charger. The numbers are src/device/
 * pixel2_levels.h's, the launcher's own (src/device/pixel2.c).
 *
 * The R36S's too (tools/pkdev_r36s.c), as the launcher's src/device/r36s.c
 * is pixel2.c with a few things said first: its levels header
 * (PKDEV_LEVELS_H), no jack read (PKDEV_JACK 0: the speaker's window
 * always, as its RK_JACK 0), and its DC port's charger input
 * (PKDEV_DC_ONLINE), the cable in when either input says so. */
#include "pkdev.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef PKDEV_LEVELS_H
#define PKDEV_LEVELS_H   "device/pixel2_levels.h"
#endif
#ifndef PKDEV_JACK
#define PKDEV_JACK       1
#endif
#ifndef PKDEV_DC_ONLINE
#define PKDEV_DC_ONLINE  NULL
#endif

#include PKDEV_LEVELS_H

_Static_assert(VOL_MAX == PK_VOL_MAX && BRIGHT_MAX == PK_BRIGHT_MAX,
               "the levels header's scale is the launcher's (pkkeys.h)");

const unsigned char *const pkdev_ladder = bright_ladder;

const char *const pkdev_backlight_file = BACKLIGHT;

/* Its display is DRM's (the VOP's), whose master the port holds */
const char *const pkdev_menu_fb = NULL;

void pkdev_volume(int mixer, int vol, bool jack)
{
	pkdev_ctl_write(mixer, GAIN_CTL, px2_gain_raw(vol, PKDEV_JACK && jack));
	pkdev_ctl_write(mixer, USB_CTL, px2_usb_raw(vol));
}

void pkdev_brightness(int level)
{
	FILE *f = fopen(BACKLIGHT, "w");

	if (!f) return;
	fprintf(f, "%d\n", bright_ladder[level]);
	fclose(f);
}

/* As the launcher reads it (plat_battery, src/device/pixel2.c): the level
 * from the fuel gauge, and for the charger the cable, not the battery's
 * status, which says Discharging on the cable too; the status only when the
 * charger has no online file. The cable is the RK817's input, or the
 * board's own charger input where it has one (PKDEV_DC_ONLINE), in when
 * either says so, as the launcher's charger_online. /tmp/zyperos_fake_batt,
 * a level, stands in for both, as it does for the launcher. */
bool pkdev_battery(int *pct, bool *charging)
{
	const char *dc = PKDEV_DC_ONLINE;
	char st[16];
	int v = pkdev_read_int("/tmp/zyperos_fake_batt"), d, fd;
	ssize_t r;

	*charging = false;
	if (v >= 0) {
		*pct = v;
		return true;
	}
	if ((*pct = pkdev_read_int("/sys/class/power_supply/battery/capacity")) < 0) return false;
	v = pkdev_read_int("/sys/class/power_supply/rk817-charger/online");
	d = dc ? pkdev_read_int(dc) : -1;
	if (v == 1 || d == 1) {
		*charging = true;
		return true;
	}
	if (v == 0 || d == 0) return true;
	if ((fd = open("/sys/class/power_supply/battery/status", O_RDONLY | O_CLOEXEC)) >= 0) {
		r = read(fd, st, sizeof st - 1);
		close(fd);
		if (r > 0) {
			st[r] = '\0';
			*charging = !strncmp(st, "Charging", 8) || !strncmp(st, "Full", 4);
		}
	}
	return true;
}

/* voltage_avg, in uV (plat_charge_read's) */
int pkdev_battery_mv(void)
{
	int uv = pkdev_read_int("/sys/class/power_supply/battery/voltage_avg");

	return uv > 0 ? uv / 1000 : 0;
}

int pkdev_jack_fd(void) { return -1; }
bool pkdev_jack_poll(long now_ms, bool *in) { (void)now_ms; (void)in; return false; }
