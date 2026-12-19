/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_DEVGPIO_H
#define ZYPEROS_DEVGPIO_H

/* The GPIO lines a handheld's device tree names, as its profile states them
 * (src/device/profile.h, `gpio`): the keys, the headphone jack's line, the
 * charger's, the motor's, the lights', and the few others a driver holds.
 * ONE table a device, in src/device/<id>_gpio.h, read from plastron's tree
 * for it (each table says which file), so Developer Tools' GPIO page
 * (src/devtools.h) names every line and says what it is for without a
 * device name in shared code. What a line does now - its direction and its
 * level - is the kernel's to say, read live (devtools_gpio_parse); this is
 * what the tree asks for.
 *
 * Plain data with no SDL and no Linux header, so the checks link it on any
 * computer. */

#include <stdbool.h>

#include "../inbutton.h"

/* What a line is for, as the GPIO page's filters group them */
typedef enum {
	DEV_GPIO_KEYS,     /* a button the input driver reads */
	DEV_GPIO_POWER,    /* the charger's line, a 5 V switch, the motor */
	DEV_GPIO_LIGHTS,   /* an LED, or the LEDs' power */
	DEV_GPIO_OTHER,    /* the jack, the card, the panel, the sticks' mux */
	DEV_GPIO_GROUPS
} dev_gpio_group;

/* The pull the tree's pin config gives it */
typedef enum { DEV_PULL_NONE, DEV_PULL_UP, DEV_PULL_DOWN } dev_pull;

typedef struct {
	int            number;   /* the kernel's: Rockchip bank x 32 + port x 8 + pin; Allwinner port x 32 + pin */
	const char    *pin;      /* as the SoC names it: "gpio3 PB5", "PH13" */
	const char    *name;     /* as the tree names it: its label, or its node */
	dev_gpio_group group;
	bool           out;      /* the tree makes it an output */
	bool           active_low;
	dev_pull       pull;
	const char    *owner;    /* the driver that holds it, as the tree binds it */
	in_button      key;      /* the button it is, IN_NONE for none */
} dev_gpio;

/* A table's rows and their count, for the profile's `gpio` and `n_gpio` */
#define DEV_GPIO(t) (t), (int)(sizeof (t) / sizeof (t)[0])

#endif
