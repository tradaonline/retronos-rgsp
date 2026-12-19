/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_R36S_GPIO_H
#define ZYPEROS_R36S_GPIO_H

/* The R36S's GPIO lines (src/device/devgpio.h), as plastron's
 * board/r36s/dts names them: rk3326-gameconsole-r36s.dts's joypad keys
 * (btn-pins, each pulled up, active low; the tree's labels begin "GPIO ",
 * left out here) and the sticks' ADC mux, rk3326-gameconsole-r3xs.dtsi's
 * volume keys on gpio-keys, the blue light, the panel's reset and the two
 * card slots' lines, and rk3326-gameconsole-r36s-zyperos.dts's own: the
 * jack's line active low, the red light, the DC port's charger line and
 * the OTG port's 5 V switch. POWER is the RK817's own key, no GPIO. */
#include "devgpio.h"

#define R36S_GPIO_BEFORE_FN \
	{  44, "gpio1 PB4", "DPAD-UP",     DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_UP }, \
	{  45, "gpio1 PB5", "DPAD-DOWN",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_DOWN }, \
	{  46, "gpio1 PB6", "DPAD-LEFT",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_LEFT }, \
	{  47, "gpio1 PB7", "DPAD-RIGHT",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_RIGHT }, \
	{  34, "gpio1 PA2", "KEY BTN-A",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_ACCEPT }, \
	{  37, "gpio1 PA5", "BTN-B",       DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_BACK }, \
	{  39, "gpio1 PA7", "BTN-X",       DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_X }, \
	{  38, "gpio1 PA6", "BTN-Y",       DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_Y }, \
	{  70, "gpio2 PA6", "TOP-LEFT",    DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_L1 }, \
	{  71, "gpio2 PA7", "TOP-RIGHT",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_R1 }, \
	{ 106, "gpio3 PB2", "TOP-LEFT2",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_L2 }, \
	{ 111, "gpio3 PB7", "TOP-RIGHT2",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_R2 }, \
	{ 105, "gpio3 PB1", "BTN_SELECT",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_SELECT }, \
	{ 108, "gpio3 PB4", "BTN_START",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_START }

/* The lines after FN's up to the OTG port's 5 V switch, and those after
 * it: the Powkiddy RGB20S has the rest on the same lines, and its motor on
 * the switch's (rgb20s_gpio.h) */
#define R36S_GPIO_BEFORE_5V \
	{  66, "gpio2 PA2", "BTN_THUMBL",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_L3 }, \
	{  67, "gpio2 PA3", "BTN_THUMBR",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_R3 }, \
	{  64, "gpio2 PA0", "VOLUMEUP",    DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gpio-keys", IN_VOLUP }, \
	{  65, "gpio2 PA1", "VOLUMEDOWN",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gpio-keys", IN_VOLDN }, \
	{  11, "gpio0 PB3", "dc-charger",  DEV_GPIO_POWER, false, false, DEV_PULL_NONE, "gpio-charger", IN_NONE }

#define R36S_GPIO_AFTER_5V \
	{  77, "gpio2 PB5", "red:status",  DEV_GPIO_LIGHTS, true, false, DEV_PULL_NONE, "gpio-leds", IN_NONE }, \
	{  17, "gpio0 PC1", "blue (heartbeat)", DEV_GPIO_LIGHTS, true, false, DEV_PULL_NONE, "gpio-leds", IN_NONE }, \
	{  86, "gpio2 PC6", "hp-det",      DEV_GPIO_OTHER, false, true, DEV_PULL_DOWN, "simple-audio-card", IN_NONE }, \
	{   3, "gpio0 PA3", "sdmmc cd",    DEV_GPIO_OTHER, false, true, DEV_PULL_NONE, "sdmmc", IN_NONE }, \
	{ 110, "gpio3 PB6", "sdio cd (TF2)", DEV_GPIO_OTHER, false, true, DEV_PULL_NONE, "sdio", IN_NONE }, \
	{ 107, "gpio3 PB3", "amux-a",      DEV_GPIO_OTHER, true, true, DEV_PULL_NONE, "rocknix-singleadc-joypad", IN_NONE }, \
	{ 104, "gpio3 PB0", "amux-b",      DEV_GPIO_OTHER, true, true, DEV_PULL_NONE, "rocknix-singleadc-joypad", IN_NONE }, \
	{ 109, "gpio3 PB5", "amux-en",     DEV_GPIO_OTHER, true, true, DEV_PULL_NONE, "rocknix-singleadc-joypad", IN_NONE }, \
	{ 112, "gpio3 PC0", "panel reset", DEV_GPIO_OTHER, true, true, DEV_PULL_NONE, "panel", IN_NONE }

#define R36S_GPIO_AFTER_FN \
	R36S_GPIO_BEFORE_5V, \
	{  15, "gpio0 PB7", "vcc_host",    DEV_GPIO_POWER, true, false, DEV_PULL_NONE, "regulator-fixed", IN_NONE }, \
	R36S_GPIO_AFTER_5V

static const dev_gpio R36S_GPIO[] = {
	R36S_GPIO_BEFORE_FN,
	{  68, "gpio2 PA4", "BTN_FN",      DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_MENU },
	R36S_GPIO_AFTER_FN,
};

/* The R36H boots the same tree (src/device/r36h_profile.c): every line the
 * same, but its case has no FN key, so the tree's BTN_FN pin is a line
 * with no button on it */
static const dev_gpio R36H_GPIO[] = {
	R36S_GPIO_BEFORE_FN,
	{  68, "gpio2 PA4", "BTN_FN (no key)", DEV_GPIO_OTHER, false, true, DEV_PULL_UP, "rocknix-singleadc-joypad", IN_NONE },
	R36S_GPIO_AFTER_FN,
};

#endif
