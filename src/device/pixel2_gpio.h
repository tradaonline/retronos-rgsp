/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_PIXEL2_GPIO_H
#define ZYPEROS_PIXEL2_GPIO_H

/* The GKD Pixel 2's GPIO lines (src/device/devgpio.h), as plastron's
 * board/px2/dts/rk3326s-gkd-pixel2.dts names them: its fifteen buttons on
 * the joypad (btn-pins, each pulled up, active low), the volume keys on
 * gpio-keys (volume-gpio), the headphone jack's line, the card's, the
 * motor's hog before PWM0 takes the pin, the five battery lights, and the
 * panel's three. POWER is the RK817's own key, no GPIO. */
#include "devgpio.h"

static const dev_gpio PIXEL2_GPIO[] = {
	{ 109, "gpio3 PB5", "DPAD-UP",    DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_UP },
	{ 116, "gpio3 PC4", "DPAD-DOWN",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_DOWN },
	{ 107, "gpio3 PB3", "DPAD-LEFT",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_LEFT },
	{ 100, "gpio3 PA4", "DPAD-RIGHT", DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_RIGHT },
	{ 121, "gpio3 PD1", "SOUTH",      DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_ACCEPT },
	{ 122, "gpio3 PD2", "EAST",       DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_BACK },
	{ 101, "gpio3 PA5", "NORTH",      DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_X },
	{ 102, "gpio3 PA6", "WEST",       DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_Y },
	{ 112, "gpio3 PC0", "TOP-LEFT",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_L1 },
	{ 106, "gpio3 PB2", "TOP-RIGHT",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_R1 },
	{ 113, "gpio3 PC1", "TOP-LEFT2",  DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_L2 },
	{ 115, "gpio3 PC3", "TOP-RIGHT2", DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_R2 },
	{ 114, "gpio3 PC2", "SELECT",     DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_SELECT },
	{ 123, "gpio3 PD3", "START",      DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_START },
	{ 117, "gpio3 PC5", "FUNCTION",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gkd-pixel2-joypad", IN_MENU },
	{ 108, "gpio3 PB4", "VOLUMEUP",   DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gpio-keys", IN_VOLUP },
	{ 110, "gpio3 PB6", "VOLUMEDOWN", DEV_GPIO_KEYS, false, true, DEV_PULL_UP, "gpio-keys", IN_VOLDN },
	{  15, "gpio0 PB7", "rumble-off", DEV_GPIO_POWER, true, false, DEV_PULL_NONE, "a hog, then PWM0", IN_NONE },
	{  42, "gpio1 PB2", "battery0",   DEV_GPIO_LIGHTS, true, true, DEV_PULL_NONE, "gpio-leds", IN_NONE },
	{  44, "gpio1 PB4", "battery1",   DEV_GPIO_LIGHTS, true, true, DEV_PULL_NONE, "gpio-leds", IN_NONE },
	{  45, "gpio1 PB5", "battery2",   DEV_GPIO_LIGHTS, true, true, DEV_PULL_NONE, "gpio-leds", IN_NONE },
	{  46, "gpio1 PB6", "battery3",   DEV_GPIO_LIGHTS, true, true, DEV_PULL_NONE, "gpio-leds", IN_NONE },
	{  47, "gpio1 PB7", "battery4",   DEV_GPIO_LIGHTS, true, true, DEV_PULL_NONE, "gpio-leds", IN_NONE },
	{  86, "gpio2 PC6", "hp-det",     DEV_GPIO_OTHER, false, false, DEV_PULL_NONE, "simple-audio-card", IN_NONE },
	{   3, "gpio0 PA3", "sdmmc cd",   DEV_GPIO_OTHER, false, true, DEV_PULL_NONE, "sdmmc", IN_NONE },
	{  17, "gpio0 PC1", "panel enable", DEV_GPIO_OTHER, true, false, DEV_PULL_NONE, "panel", IN_NONE },
	{  12, "gpio0 PB4", "panel reset", DEV_GPIO_OTHER, true, true, DEV_PULL_UP, "panel", IN_NONE },
	{  13, "gpio0 PB5", "vcc-mipi-lcd0", DEV_GPIO_OTHER, true, true, DEV_PULL_NONE, "regulator-fixed", IN_NONE },
};

#endif
