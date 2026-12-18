/* SPDX-License-Identifier: GPL-3.0-only */
/* make check-pkdisp: sunxi disp2 overlay clipping & ABI layout (tools/pkdisp.h). */
#include "pkdisp.h"

#include <stdio.h>

static int fails;

#define CHECK(cond, msg) do { \
	if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); fails++; } \
} while (0)

int main(void)
{
	pkdisp_win w;

	printf("pkdisp:\n");
	CHECK(pkdisp_clip_win(173, 18, 373, 58, 720, 480, &w) &&
	      w.sx == 0 && w.sy == 0 && w.cx == 173 && w.cy == 18 && w.cw == 373 && w.ch == 58,
	      "centered bar inside 720x480 stays unclipped");

	CHECK(pkdisp_clip_win(173, -12, 373, 58, 720, 480, &w) &&
	      w.sx == 0 && w.sy == 12 && w.cx == 173 && w.cy == 0 && w.cw == 373 && w.ch == 46,
	      "slide-in above top edge shifts source y into crop");

	CHECK(pkdisp_clip_win(-20, 450, 100, 60, 720, 480, &w) &&
	      w.sx == 20 && w.sy == 0 && w.cx == 0 && w.cy == 450 && w.cw == 80 && w.ch == 30,
	      "left and bottom overhang clips cleanly inside screen");

	CHECK(!pkdisp_clip_win(0, -58, 373, 58, 720, 480, &w),
	      "completely above top edge clips to hidden");

	CHECK(!pkdisp_clip_win(720, 0, 100, 50, 720, 480, &w),
	      "completely past right edge clips to hidden");

	if (!fails) printf("  ok   disp2 ABI sizes/offsets + window clipping\npkdisp: as designed\n");
	return fails ? 1 : 0;
}
