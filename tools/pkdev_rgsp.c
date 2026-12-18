/* SPDX-License-Identifier: GPL-3.0-only */
/* The Anbernic RG SP's hardware as portkeys drives it (tools/pkdev.h), matching
 * the launcher (src/device/rgsp.c) and Diatom (diatom/port/rgsp.c):
 *   - ALSA audiocodec 'lineout volume' (0..31) over speaker/headphones, skipping
 *     when HDMI (/tmp/rgsp_hdmi) routes audio elsewhere;
 *   - sunxi disp2 /dev/disp 0x102 backlight ladder (8..255);
 *   - AXP2202 fuel gauge and USB charger status;
 *   - extcon0 / snd_soc_sunxi_component_jack netlink headphone jack sense. */
#include "pkdev.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "audioout.h"
#include "device/rgsp_jack.h"
#include "device/rgsp_levels.h"

_Static_assert(VOL_MAX == PK_VOL_MAX && BRIGHT_MAX == PK_BRIGHT_MAX,
               "rgsp_levels.h's scale is the launcher's (pkkeys.h)");

const unsigned char *const pkdev_ladder = bright_ladder;
const char *const pkdev_backlight_file = NULL;
const char *const pkdev_menu_fb = "/dev/fb0";

void pkdev_volume(int mixer, int vol, bool jack)
{
	long raw = 0;

	if (access("/tmp/rgsp_hdmi", F_OK) == 0) return;
	if (vol > 0) {
		int att = aout_level_to_raw(vol, VOL_MAX,
		                            jack ? HP_ATT_TOP : SPK_ATT_TOP,
		                            jack ? HP_ATT_BOTTOM : SPK_ATT_BOTTOM);
		raw = GAIN_RAW_MAX - att;
		if (raw < 1) raw = 1;
		if (raw > GAIN_RAW_MAX) raw = GAIN_RAW_MAX;
	}
	pkdev_ctl_write(mixer, GAIN_CTL, raw);
}

#define DISP_LCD_SET_BRIGHTNESS 0x102

void pkdev_brightness(int level)
{
	unsigned long a[4] = { 0, 0, 0, 0 };
	int fd;

	if (access("/tmp/rgsp_hdmi", F_OK) == 0) return;
	if (level < 0) level = 0;
	if (level > BRIGHT_MAX) level = BRIGHT_MAX;
	fd = open("/dev/disp", O_RDWR | O_CLOEXEC);
	if (fd < 0) return;
	a[1] = bright_ladder[level];
	ioctl(fd, DISP_LCD_SET_BRIGHTNESS, a);
	close(fd);
}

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

int pkdev_battery_mv(void)
{
	int uv = pkdev_read_int(AXP_BATTERY "/voltage_avg");

	if (uv == -1) uv = pkdev_read_int(AXP_BATTERY "/voltage_now");
	return uv > 0 ? uv / 1000 : 0;
}

static rgsp_jack_mon g_jack = RGSP_JACK_MON_INIT;

int pkdev_jack_fd(void)
{
	(void)rgsp_jack_poll(&g_jack, 0);
	return g_jack.nl_fd;
}

bool pkdev_jack_poll(long now_ms, bool *in)
{
	*in = rgsp_jack_poll(&g_jack, (unsigned long long)now_ms) != 0;
	return true;
}
