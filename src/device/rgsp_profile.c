/* SPDX-License-Identifier: GPL-3.0-only */
/* Anbernic RG SP (Allwinner H700 + Mali-G31 MP2) device profile.
 * Hardware facts proven from reference/rgsp.dts and PLAST1.LOG (2026-12-10):
 *   - Panel: 720x480 landscape (rg34xxsp_v1, 3:2 aspect, 3.4" ~71.8 x 47.9 mm)
 *   - Thermal zones: cpu_thermal_zone, gpu_thermal_zone
 *   - PMIC: axp2202-battery / axp2202-usb
 *   - Input: ANBERNIC-keys (ABS_HAT0X/Y D-pad, EV_FF rumble) + axp2202-pek */
#include "profile.h"
#include "rgsp_input.h"
#include "rgsp_gpio.h"

extern const dev_default dev_coreopts_rgsp[];

static const dev_button rgsp_buttons[] = {
	{ IN_UP,     "UP",     DEV_CAP_DPAD,     DEV_ICON_NONE, 0 },
	{ IN_DOWN,   "DOWN",   DEV_CAP_DPAD,     DEV_ICON_NONE, 0 },
	{ IN_LEFT,   "LEFT",   DEV_CAP_DPAD,     DEV_ICON_NONE, 0 },
	{ IN_RIGHT,  "RIGHT",  DEV_CAP_DPAD,     DEV_ICON_NONE, 0 },
	{ IN_ACCEPT, "A",      DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
	{ IN_BACK,   "B",      DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
	{ IN_X,      "X",      DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
	{ IN_Y,      "Y",      DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
	{ IN_L1,     "L1",     DEV_CAP_SHOULDER, DEV_ICON_NONE, 0 },
	{ IN_R1,     "R1",     DEV_CAP_SHOULDER, DEV_ICON_NONE, 0 },
	{ IN_L2,     "L2",     DEV_CAP_SHOULDER, DEV_ICON_NONE, 0 },
	{ IN_R2,     "R2",     DEV_CAP_SHOULDER, DEV_ICON_NONE, 0 },
	{ IN_SELECT, "SELECT", DEV_CAP_ROUND,    DEV_ICON_SQUARE, 0 },
	{ IN_START,  "START",  DEV_CAP_ROUND,    DEV_ICON_PLAY,   0 },
	{ IN_MENU,   "MENU",   DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
	{ IN_VOLUP,  "VOL+",   DEV_CAP_PILL,     DEV_ICON_NONE, 0 },
	{ IN_VOLDN,  "VOL-",   DEV_CAP_PILL,     DEV_ICON_NONE, 0 },
	{ IN_POWER,  "POWER",  DEV_CAP_ROUND,    DEV_ICON_NONE, 0 },
};

static const char *const rgsp_zones[] = {
	"cpu_thermal_zone", "gpu_thermal_zone", NULL
};

const device_profile device_profile_rgsp = {
	.id = "rgsp",
	.name = "Anbernic RG SP",
	.short_name = "RG SP",
	.kernel = { "Allwinner", "RG SP" },
	.userdata = "rgsp",
	.boot_label = "RETRONOS",
	.screen = {
		.panel_w = 720, .panel_h = 480, .turn = 0,
		.active_w_mm = 71.8f, .active_h_mm = 47.9f,
		.aspect_w = 3, .aspect_h = 2,
		.still = false,
	},
	.chords = {
		.bright = DEV_BRIGHT_MENU_VOL,
		.menu_on_release = true,
		.lr2_taps = true,
		.battery_chord = false,
		.home_chord = false,
	},
	.input = RGSP_INPUT,
	.sdl_pad = RGSP_SDL_PAD,
	.buttons = rgsp_buttons,
	.n_buttons = (int)(sizeof rgsp_buttons / sizeof rgsp_buttons[0]),
	.model = NULL,
	.bluetooth = true,
	.gpu_shaders = true,
	/* Diatom's GPU path (diatom/port/rgsp.c, the Brick's): fb0's pages as
	 * dma-buf images drawn on a surfaceless Mali-G31 context, so the cores
	 * that draw with the GPU (the Dreamcast's flycast2021, the N64's, the
	 * PSP's, the Saturn's: config/systems.cfg's needs lines) have shelves */
	.gpu_frames = true,
	.coreopts = dev_coreopts_rgsp,
	.speaker_mono = false,
	.codec_unmixed = true,
	.rumble = true,
	.stick_gains = false,
	.player2 = true,
	.link_wifi = true,
	.link_cable = false,
	.usb_shared_port = false,
	.screen_colors = true,
	.side_lights = 0,
	.wifi = DEV_WIFI_BUILTIN,
	.thermal_zones = rgsp_zones,
	.batt_empty_mv = 3400,
	.gpio = DEV_GPIO(RGSP_GPIO),
	.usb_5v = NULL,
};
