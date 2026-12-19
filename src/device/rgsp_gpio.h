/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_RGSP_GPIO_H
#define ZYPEROS_RGSP_GPIO_H

/* The Anbernic RG SP (rg34xxsp_v1 / Allwinner H700) GPIO lines
 * (src/device/devgpio.h), verified from reference/rgsp.dts (Allwinner
 * numbering: port x 32 + pin):
 *   - keys (ANBERNIC-keys): PA0..PA12, PE0..PE3, active low, pull-up.
 *     Note: rgsp.dts labels keyX=PA3 (0x132) and keyY=PA2 (0x133), while
 *     src/device/rgsp_input.h maps 0x132 (BTN_C) to IN_Y and 0x133
 *     (BTN_NORTH) to IN_X.
 *   - power/USB/charger: PH13 (vbus_det), PH14 (acin_det), PI16 (usbc0 vbus),
 *     PE19 (usbc1 vbus), PH2 (moto_pwm).
 *   - other: PI3 (hp-det), PE4 (sdc2 pwr), PE22 (sdc2 cd), PG16/17/19 (BT). */
#include "devgpio.h"

static const dev_gpio RGSP_GPIO[] = {
	{   0, "PA0",  "keyA",           DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_ACCEPT },
	{   1, "PA1",  "keyB",           DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_BACK },
	{   2, "PA2",  "keyY",           DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_X },
	{   3, "PA3",  "keyX",           DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_Y },
	{   4, "PA4",  "keyStart",       DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_START },
	{   5, "PA5",  "keySEl",         DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_SELECT },
	{   6, "PA6",  "keyUP",          DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_UP },
	{   7, "PA7",  "keyR2",          DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_R2 },
	{   8, "PA8",  "keyLeft",        DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_LEFT },
	{   9, "PA9",  "keyRight",       DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_RIGHT },
	{  10, "PA10", "keyL1",          DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_L1 },
	{  11, "PA11", "keyL2",          DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_L2 },
	{  12, "PA12", "keyR1",          DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_R1 },
	{ 128, "PE0",  "keyDOWN",        DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_DOWN },
	{ 129, "PE1",  "keyVol+",        DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_VOLUP },
	{ 130, "PE2",  "keyvol-",        DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_VOLDN },
	{ 131, "PE3",  "keyMenu",        DEV_GPIO_KEYS,   false, true,  DEV_PULL_UP,   "ANBERNIC-keys",    IN_MENU },
	{ 132, "PE4",  "sdc2 pwr",       DEV_GPIO_POWER,  true,  true,  DEV_PULL_NONE, "sunxi-mmc",        IN_NONE },
	{ 147, "PE19", "usbc1 drv_vbus", DEV_GPIO_POWER,  true,  false, DEV_PULL_NONE, "usbc1",            IN_NONE },
	{ 150, "PE22", "sdc2 cd",        DEV_GPIO_OTHER,  false, true,  DEV_PULL_UP,   "sunxi-mmc",        IN_NONE },
	{ 208, "PG16", "bt_hostwake",    DEV_GPIO_OTHER,  false, false, DEV_PULL_NONE, "sunxi-btlpm",      IN_NONE },
	{ 209, "PG17", "bt_wake",        DEV_GPIO_OTHER,  true,  false, DEV_PULL_NONE, "sunxi-btlpm",      IN_NONE },
	{ 211, "PG19", "bt_rst_n",       DEV_GPIO_POWER,  true,  true,  DEV_PULL_NONE, "sunxi-bt",         IN_NONE },
	{ 226, "PH2",  "moto_pwm",       DEV_GPIO_POWER,  true,  true,  DEV_PULL_NONE, "axp2202-battery",  IN_NONE },
	{ 237, "PH13", "pmu_vbus_det",   DEV_GPIO_POWER,  false, true,  DEV_PULL_NONE, "axp2202-usb",      IN_NONE },
	{ 238, "PH14", "pmu_acin_det",   DEV_GPIO_POWER,  false, true,  DEV_PULL_NONE, "gpio-supply",      IN_NONE },
	{ 259, "PI3",  "hp-det",         DEV_GPIO_OTHER,  false, true,  DEV_PULL_NONE, "sunxi-snd-codec",  IN_NONE },
	{ 272, "PI16", "usbc0 drv_vbus", DEV_GPIO_POWER,  true,  false, DEV_PULL_NONE, "sunxi-otg",        IN_NONE },
};

#endif
