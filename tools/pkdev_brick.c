/* SPDX-License-Identifier: GPL-3.0-only */
/* The TrimUI Brick's hardware as portkeys drives it (tools/pkdev.h), as the
 * launcher drives it (src/device/brick.c): the codec's "digital volume" in
 * the window of the output in use, with the cut at 0 and under the mute
 * switch; the display engine's backlight through /dev/disp; and the
 * AXP2202's gauge and USB input. The numbers are src/device/brick_levels.h's,
 * which the launcher and Diatom's Brick port read too. The Smart Pro runs
 * this board's code (its backend is the Brick's). */
#include "pkdev.h"

#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "audioout.h"            /* aout_level_to_raw, the launcher's */
#include "device/brick_levels.h"
#include "device/profile.h"

_Static_assert(VOL_MAX == PK_VOL_MAX && BRIGHT_MAX == PK_BRIGHT_MAX,
               "brick_levels.h's scale is the launcher's (pkkeys.h)");

const unsigned char *const pkdev_ladder = bright_ladder;

/* No file: the display engine is asked by ioctl, and the launcher always
 * leaves its rung in the database before a port */
const char *const pkdev_backlight_file = NULL;

/* Its display is fb0 (the display engine's, disp2), which every program's
 * PowerVR display context pans (dc_sunxi; tools/pkfb.h). /dev/dri/card0 is
 * the GPU alone, with no display to set (diatom/port/brick.c) */
const char *const pkdev_menu_fb = "/dev/fb0";

/* The mute switch, DOWN (1) muted, as the launcher reads it (brick.c's
 * mute_switch_down): read at every step, so a level set under it stays cut.
 * Only where the profile has one (its mute_switch, as the launcher's
 * plat_has_mute_switch): the Smart Pro's start script exports the same pin,
 * which is no switch there, so its reading never cuts a port's sound. */
#define MUTE_GPIO "/sys/class/gpio/gpio243/value"
extern const device_profile ZYPEROS_PROFILE;

void pkdev_volume(int mixer, int vol, bool jack)
{
	const bool cut = vol == 0 || (ZYPEROS_PROFILE.mute_switch && pkdev_read_int(MUTE_GPIO) == 1);
	const long raw = cut ? GAIN_RAW_MAX
	               : aout_level_to_raw(vol, VOL_MAX, jack ? HP_RAW_TOP : SPK_RAW_TOP,
	                                   jack ? HP_RAW_BOTTOM : SPK_RAW_BOTTOM);

	/* As brick.c's apply_volume: the gain, the headphone stage at its quiet
	 * end for the cut (the speaker switch cuts the speaker alone), the
	 * speaker's switch. Never "Headphone Switch": with it and the speaker's
	 * both off the codec stops taking samples */
	pkdev_ctl_write(mixer, GAIN_CTL, raw);
	pkdev_ctl_write(mixer, HP_CTL, cut ? HP_CTL_QUIET : 0);
	pkdev_ctl_write(mixer, SPEAKER_CTL, !cut);
}

/* sunxi_display2.h's command, not _IOWR: a plain number and four unsigned
 * longs, screen 0 first */
#define DISP_LCD_SET_BRIGHTNESS 0x102

void pkdev_brightness(int level)
{
	unsigned long a[4] = { 0, 0, 0, 0 };
	int fd = open("/dev/disp", O_RDWR | O_CLOEXEC);

	if (fd < 0) return;
	a[1] = bright_ladder[level];
	ioctl(fd, DISP_LCD_SET_BRIGHTNESS, a);
	close(fd);
}

/* The AXP2202's, as plastron's kernel names them (its patch 0016), as the
 * launcher reads them (brick.c's plat_charge_read): the level, the USB
 * input's online for the charger. /tmp/zyperos_fake_batt stands in, as for
 * the launcher. */
#define AXP_BATTERY    "/sys/class/power_supply/axp2202-battery"
#define AXP_USB_ONLINE "/sys/class/power_supply/axp2202-usb/online"

bool pkdev_battery(int *pct, bool *charging)
{
	int v = pkdev_read_int("/tmp/zyperos_fake_batt");

	*charging = false;
	if (v >= 0) {
		*pct = v;
		return true;
	}
	if ((*pct = pkdev_read_int(AXP_BATTERY "/capacity")) < 0) return false;
	*charging = pkdev_read_int(AXP_USB_ONLINE) == 1;
	return true;
}

/* The average where the driver gives one, else the reading of the moment,
 * in uV, as the launcher reads it */
int pkdev_battery_mv(void)
{
	int uv = pkdev_read_int(AXP_BATTERY "/voltage_avg");

	if (uv == -1) uv = pkdev_read_int(AXP_BATTERY "/voltage_now");
	return uv > 0 ? uv / 1000 : 0;
}

int pkdev_jack_fd(void) { return -1; }
bool pkdev_jack_poll(long now_ms, bool *in) { (void)now_ms; (void)in; return false; }
