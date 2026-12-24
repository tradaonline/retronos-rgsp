/* SPDX-License-Identifier: GPL-3.0-only */
/* TrimUI Smart Pro S (TG5050 / Allwinner A523/T527 + Mali-G57 MC1):
 * Uses the shared KMSDRM + GBM + EGL + evdev platform layer (pixel2.c) with
 * TG5050's proven sysfs paths (PLAST1.LOG, 2026-12-07):
 *   - backlight: /sys/class/backlight/backlight0 (0..255, default 50)
 *   - battery:   /sys/class/power_supply/axp2202-battery (voltage_now)
 *   - charger:   /sys/class/power_supply/axp2202-usb/online
 *   - display:   /dev/dri/card0 (sunxi-drm, 1280x720 landscape)
 *   - input:     trimui_inputd uinput + axp2202-pek + audiocodec Headphones */
#define RK_ID             "tg5050"
#define RK_LEVELS_H       "tg5050_levels.h"
#define RK_BACKLIGHT_PATH "/sys/class/backlight/backlight0"
#define RK_BL_SKIP_POWER  1
#define RK_DIM_FLOOR      50
#define RK_AUTO_GAIN_SCALE 1
#define RK_CABLE_LINK     0
#define RK_BATT_DIR       "/sys/class/power_supply/axp2202-battery"
#define RK_BATT_VOLT_FILE "/sys/class/power_supply/axp2202-battery/voltage_now"
#define RK_CHARGER_ONLINE "/sys/class/power_supply/axp2202-usb/online"
#define RK_JACK           1
#define RK_WIFI_BUILTIN   1
#define RK_FN_SWITCH      1
#define RK_TG5050_POWER   1
/* /mnt/SDCARD/ZyperOS is the root squashfs here, read-only (tg5050-ui-start) */
#define RK_STATE_DIR      "/mnt/SDCARD/.userdata/" RK_ID

#include "pixel2.c"
