/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_RGSP_INPUT_H
#define ZYPEROS_RGSP_INPUT_H

/* Anbernic RG SP (Allwinner H700) controls as ANBERNIC-keys + axp2202-pek send them.
 * Proven from reference/rgsp.dts, PLAST1.LOG (2026-12-10), and Slot-Pro evdev.rs:
 *   - D-pad arrives on ABS_HAT0X / ABS_HAT0Y (translated to BTN_DPAD_* in poll_fd).
 *   - Face buttons on ANBERNIC-keys:
 *     0x130 (BTN_SOUTH) = A, 0x131 (BTN_EAST) = B,
 *     0x132 (BTN_C)     = Y, 0x133 (BTN_NORTH) = X.
 *   - Shoulders & menu on ANBERNIC-keys:
 *     0x134 (BTN_WEST)   = L1, 0x135 (BTN_Z)     = R1,
 *     0x136 (BTN_TL)     = SELECT, 0x137 (BTN_TR) = START,
 *     0x138 (BTN_TL2)    = MENU,
 *     0x13a (BTN_SELECT) = L2, 0x13b (BTN_START) = R2.
 *   - Volume keys on ANBERNIC-keys: KEY_VOLUMEUP (115), KEY_VOLUMEDOWN (114).
 *   - Power key on axp2202-pek: KEY_POWER (116). */
#include "devinput.h"
#include "evcode.h"

static const dev_code RGSP_KEYS[] = {
	{ EVC_BTN_DPAD_UP,   IN_UP },     { EVC_BTN_DPAD_DOWN,  IN_DOWN },
	{ EVC_BTN_DPAD_LEFT, IN_LEFT },   { EVC_BTN_DPAD_RIGHT, IN_RIGHT },
	{ EVC_BTN_SOUTH,     IN_ACCEPT }, { EVC_BTN_EAST,       IN_BACK },
	{ EVC_BTN_NORTH,     IN_X },      { EVC_BTN_C,          IN_Y },
	{ EVC_BTN_WEST,      IN_L1 },     { EVC_BTN_Z,          IN_R1 },
	{ EVC_BTN_SELECT,    IN_L2 },     { EVC_BTN_START,      IN_R2 },
	{ EVC_BTN_TL,        IN_SELECT }, { EVC_BTN_TR,         IN_START },
	{ EVC_BTN_TL2,       IN_MENU },
	{ EVC_KEY_VOLUMEUP,  IN_VOLUP },  { EVC_KEY_VOLUMEDOWN, IN_VOLDN },
	{ EVC_KEY_POWER,     IN_POWER },
};

#define RGSP_INPUT { DEV_KEYS(RGSP_KEYS), { DEV_NO_STICK, DEV_NO_STICK } }

/* Verified on live RG SP hardware with SDL_LINUX_JOYSTICK_CLASSIC=1
 * (sd/rgsp/portmaster.txt):
 *   - GUID 00002cb4414e4245524e49432d6b6500, CRC-16 b42c (LE 2cb4)
 *   - a:b0 (A cap), b:b1 (B cap), x:b3, y:b2, L1:b4, R1:b5, L2:b9, R2:b10,
 *     START:b7, SELECT:b6 (b8 is MENU, omitted), D-pad on ABS_HAT0X/Y. */
#define RGSP_SDL_PAD { "00002cb4414e4245524e49432d6b6500", "ANBERNIC-keys", "b42c", 11, 0, \
                       true, true, { 0, 1, 3, 2, 4, 5, 9, 10, 7, 6 } }

#endif
