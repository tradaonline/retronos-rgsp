/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_BRICK_GPIO_H
#define ZYPEROS_BRICK_GPIO_H

/* The TrimUI Brick's and Smart Pro's GPIO lines (src/device/devgpio.h), as
 * plastron's board/brick/dts/sun50iw10p1-trimui-brick.dts and board/
 * smartpro/dts/sun50iw10p1-trimui-smartpro.dts name them (Allwinner's six
 * cells: port, pin, function, pull, drive, data): the AXP2202's USB ID
 * line, the speaker's amplifier, the LEDs' 5 V (led_power_gpio, PD11), the
 * panel's line and the card's detect, in both. Two more the trees do not
 * name: the motor, PH3, which TrimUI's kernel drives on the BLDO3 rail and
 * Diatom's port runs as a duty cycle (diatom/port/brick_motor.h), and the FN
 * switch, PH19 (the Brick's side switch, the Smart Pro's on its bottom edge),
 * exported and read by src/device/brick.c.
 *
 * The Brick's buttons are pins too: brick-pad reads them (plastron's kernel
 * patches 0009, 0010 and 0039: its key table, each pin pulled up there and
 * pulled low by its button), so F1, F2 and MENU are on PH12, PH13 and PH14,
 * which the vendor tree's AXP2202 node also names as its ACIN/USB ID drive,
 * VBUS and ACIN detect lines; on the Brick the buttons are what is wired
 * there. The Smart Pro's buttons come from its two controllers over serial
 * (sppad), so there those three pins are only the AXP2202's names. */
#include "devgpio.h"

#define BRICK_GPIO_COMMON \
	{ 232, "PH8",  "usb_id_gpio",   DEV_GPIO_POWER, false, false, DEV_PULL_NONE, "sunxi usbc", IN_NONE }, \
	{ 227, "PH3",  "motor",         DEV_GPIO_POWER, true, false, DEV_PULL_NONE, "none: no node names it", IN_NONE }, \
	{ 230, "PH6",  "gpio-spk",      DEV_GPIO_OTHER, true, false, DEV_PULL_UP, "sunxi codec", IN_NONE }, \
	{ 166, "PF6",  "sdc0 cd",       DEV_GPIO_OTHER, false, true, DEV_PULL_UP, "sunxi-mmc", IN_NONE }, \
	{ 118, "PD22", "lcd_gpio_0",    DEV_GPIO_OTHER, true, false, DEV_PULL_NONE, "sunxi lcd", IN_NONE }

/* The LEDs' 5 V where the LED controller holds it (led_power_gpio): the
 * Brick's and the Smart Pro's; the Brick Pro's tree gives the pin to its
 * sticks instead (brickpro_gpio.h) */
#define BRICK_GPIO_LED5V \
	{ 107, "PD11", "led_power_gpio (5 V)", DEV_GPIO_LIGHTS, true, false, DEV_PULL_NONE, "sunxi-leds", IN_NONE }

#define BRICK_KEY(n, pin, name, b) { n, pin, name, DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "brick-pad", b }

static const dev_gpio BRICK_GPIO[] = {
	BRICK_KEY(108, "PD12", "A",           IN_ACCEPT),
	BRICK_KEY(109, "PD13", "B",           IN_BACK),
	BRICK_KEY(114, "PD18", "X",           IN_X),
	BRICK_KEY(115, "PD19", "Y",           IN_Y),
	BRICK_KEY( 36, "PB4",  "L1",          IN_L1),
	BRICK_KEY(241, "PH17", "R1",          IN_R1),
	BRICK_KEY( 34, "PB2",  "L2",          IN_L2),
	BRICK_KEY( 37, "PB5",  "R2",          IN_R2),
	BRICK_KEY(239, "PH15", "Select",      IN_SELECT),
	BRICK_KEY(240, "PH16", "Start",       IN_START),
	BRICK_KEY(238, "PH14", "Menu",        IN_MENU),
	BRICK_KEY(236, "PH12", "F1",          IN_BRIGHTDN),
	BRICK_KEY(237, "PH13", "F2",          IN_BRIGHTUP),
	BRICK_KEY(113, "PD17", "Up",          IN_UP),
	BRICK_KEY(110, "PD14", "Down",        IN_DOWN),
	BRICK_KEY(111, "PD15", "Left",        IN_LEFT),
	BRICK_KEY(112, "PD16", "Right",       IN_RIGHT),
	BRICK_KEY(116, "PD20", "Volume down", IN_VOLDN),
	BRICK_KEY(117, "PD21", "Volume up",   IN_VOLUP),
	BRICK_GPIO_COMMON,
	BRICK_GPIO_LED5V,
	{ 243, "PH19", "FN switch",     DEV_GPIO_OTHER, false, false, DEV_PULL_NONE, "sysfs, exported", IN_NONE },
};

static const dev_gpio SMARTPRO_GPIO[] = {
	{ 237, "PH13", "pmu_vbus_det",  DEV_GPIO_POWER, false, false, DEV_PULL_NONE, "axp2202", IN_NONE },
	{ 238, "PH14", "pmu_acin_det",  DEV_GPIO_POWER, false, false, DEV_PULL_NONE, "axp2202", IN_NONE },
	{ 236, "PH12", "pmu_acin_usbid_drv", DEV_GPIO_POWER, false, false, DEV_PULL_NONE, "axp2202", IN_NONE },
	BRICK_GPIO_COMMON,
	BRICK_GPIO_LED5V,
	{ 243, "PH19", "FN switch",     DEV_GPIO_OTHER, false, false, DEV_PULL_NONE, "sysfs, exported", IN_NONE },
};

#endif
