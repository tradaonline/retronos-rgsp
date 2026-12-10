/* SPDX-License-Identifier: GPL-3.0-only */
/* The RG SP's brightness rungs (src/device/rgsp_levels.h): twelve, 11 the
 * brightest; each brighter than the last; none 0, which is the screen off
 * (src/device/rgsp.c, bright_write); the top the driver's 255; and the
 * bottom not darker than 8, about 3%, the least Jack asked for without a
 * black screen. */
#include <stdio.h>
#include "../src/device/rgsp_levels.h"

static int fails;

#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
	int i;

	printf("rgsp-bright:\n");
	CHECK(BRIGHT_MAX == 11, "12 rungs, 11 the brightest (got %d)", BRIGHT_MAX);
	CHECK(bright_ladder[0] >= 8, "the bottom rung %d is darker than 8", bright_ladder[0]);
	CHECK(bright_ladder[BRIGHT_MAX] == 255, "the top rung %d is not 255", bright_ladder[BRIGHT_MAX]);
	for (i = 1; i <= BRIGHT_MAX; i++)
		CHECK(bright_ladder[i] > bright_ladder[i - 1], "rung %d not brighter than %d", i, i - 1);
	printf(fails ? "rgsp-bright: %d FAILED\n"
	       : "  ok   12 rungs, each brighter, none 0, 8 to 255\nrgsp-bright: as designed\n", fails);
	return fails != 0;
}
