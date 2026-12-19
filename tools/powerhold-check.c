/* SPDX-License-Identifier: GPL-3.0-only */
/* MENU > Power Button's rule (src/powerhold.h): a press turns the handheld off
 * in Press mode, a hold of POWERHOLD_MS in Hold mode, once per time down, and
 * how far a hold has got for the pill. With music playing as it goes down,
 * in either mode: a hold, and a click let go before it is the lock's. */
#include <stdio.h>

#include "../src/design.h"
#include "../src/osdbar.h"
#include "../src/powerhold.h"

static int checks, failures;

static void ck(int ok, const char *what)
{
	checks++;
	if (!ok) {
		failures++;
		fprintf(stderr, "FAIL: %s\n", what);
	}
}

int main(void)
{
	powerhold p = { 0 };
	const unsigned t0 = 5000, step = POWERHOLD_MS / OSDBAR_POWER_STEPS;

	/* The hold is one second (my pick, 2026-11-17), its
	 * own design time, which the charging screen's Hold POWER to start uses
	 * too (since 1.0.6; tools/charging-check.c); MP4's unlock keeps its two
	 * (DS_MS_HOLD_UNLOCK) */
	ck(POWERHOLD_MS == 1000, "Hold: one second");
	ck(POWERHOLD_MS == DS_MS_HOLD_POWER && DS_MS_HOLD_UNLOCK == 2000,
	   "Hold: its own time, the lock's two seconds kept");
	/* The pill's segments even over it: each one a whole number of
	 * milliseconds, the last one lit as the hold fires */
	ck(POWERHOLD_MS % OSDBAR_POWER_STEPS == 0, "Hold: the pill's segments are even over the hold");

	/* Press, the default */
	ck(!powerhold_mode(), "Press is the default");
	ck(powerhold_key(&p, true, t0), "Press: the press is the turn-off");
	ck(!powerhold_key(&p, true, t0 + 10), "Press: a second down while down is nothing");
	ck(!powerhold_due(&p, t0 + POWERHOLD_MS * 3), "Press: holding it on is no second turn-off");
	ck(powerhold_permille(&p, t0 + 100) == -1 && powerhold_wait_ms(&p, t0) == -1,
	   "Press: no hold shows, nothing to wake for");
	ck(!powerhold_key(&p, false, t0 + 200), "Press: the let-go is nothing");
	ck(powerhold_key(&p, true, t0 + 300), "Press: the next press is the turn-off again");
	powerhold_key(&p, false, t0 + 400);

	/* Hold */
	powerhold_set_mode(true);
	ck(!powerhold_key(&p, true, t0), "Hold: the press is not the turn-off");
	ck(powerhold_permille(&p, t0) == 0, "Hold: the hold starts empty");
	ck(powerhold_permille(&p, t0 + POWERHOLD_MS / 2) == 500, "Hold: halfway is 500");
	ck(!powerhold_due(&p, t0 + POWERHOLD_MS - 1), "Hold: a millisecond short is not due");
	ck(powerhold_wait_ms(&p, t0 + POWERHOLD_MS - 30) == 30, "Hold: the wait is to its end");
	ck(powerhold_next_ms(&p, t0, OSDBAR_POWER_STEPS) == (int)step,
	   "Hold: the next segment is a step away at the start");
	ck(powerhold_next_ms(&p, t0 + step + 7, OSDBAR_POWER_STEPS) == (int)step - 7,
	   "Hold: and the rest of a step after it");
	ck(powerhold_next_ms(&p, t0 + POWERHOLD_MS - 3, OSDBAR_POWER_STEPS) == 3,
	   "Hold: and never past its end");
	ck(powerhold_due(&p, t0 + POWERHOLD_MS), "Hold: due at POWERHOLD_MS");
	ck(!powerhold_due(&p, t0 + POWERHOLD_MS + 500), "Hold: and only once");
	ck(powerhold_permille(&p, t0 + POWERHOLD_MS + 1) == -1, "Hold: done, no hold shows");
	ck(!powerhold_key(&p, false, t0 + POWERHOLD_MS + 600), "Hold: the let-go is nothing");

	/* Let go early */
	ck(!powerhold_key(&p, true, t0 + 10000), "Hold: a new press");
	powerhold_key(&p, false, t0 + 10300);
	ck(!powerhold_due(&p, t0 + 10000 + POWERHOLD_MS * 2), "Hold: let go early, nothing is due");
	ck(powerhold_permille(&p, t0 + 10400) == -1, "Hold: and nothing shows");

	/* Taken for something else: the charging screen's hold to start */
	powerhold_key(&p, true, t0 + 20000);
	powerhold_consume(&p);
	ck(!powerhold_due(&p, t0 + 20000 + POWERHOLD_MS), "Hold: a hold taken is no turn-off");
	ck(powerhold_permille(&p, t0 + 20100) == -1, "Hold: and shows nothing");
	powerhold_key(&p, false, t0 + 23000);
	powerhold_key(&p, true, t0 + 24000);
	ck(powerhold_due(&p, t0 + 24000 + POWERHOLD_MS), "Hold: the next hold turns it off");
	powerhold_key(&p, false, t0 + 27000);
	powerhold_consume(&p);
	powerhold_key(&p, true, t0 + 28000);
	ck(powerhold_due(&p, t0 + 28000 + POWERHOLD_MS), "Hold: a consume with the key up takes nothing");
	powerhold_key(&p, false, t0 + 29500);

	/* The charging screen's start and the turn-off are the same second: the
	 * launcher's input can see the turn-off due a pass before the screen
	 * starts and takes the hold. Taken after it fired, the key held on is
	 * still no second turn-off, and the next hold is a whole one. */
	powerhold_key(&p, true, t0 + 30000);
	ck(powerhold_due(&p, t0 + 30000 + POWERHOLD_MS), "Hold: due as the charging screen starts");
	powerhold_consume(&p);
	ck(!powerhold_due(&p, t0 + 30000 + POWERHOLD_MS * 3), "Hold: taken after it fired, no second turn-off");
	ck(powerhold_permille(&p, t0 + 30000 + POWERHOLD_MS + 10) == -1, "Hold: and shows nothing");
	powerhold_key(&p, false, t0 + 34000);
	powerhold_key(&p, true, t0 + 35000);
	ck(!powerhold_due(&p, t0 + 35000 + POWERHOLD_MS - 1), "Hold: the next hold starts empty");
	ck(powerhold_due(&p, t0 + 35000 + POWERHOLD_MS), "Hold: and turns it off at its second");
	powerhold_key(&p, false, t0 + 37000);

	/* Music playing as it goes down (1.1.2): in Press mode too a hold, the
	 * pill filling; let go early, a click, once; music asked only at the
	 * down, and a press with none is the row's again */
	powerhold_set_mode(false);
	powerhold_key(&p, false, t0 + 40000);
	ck(!powerhold_key_music(&p, true, t0 + 40000, true), "Music, Press: the press is not the turn-off");
	ck(powerhold_permille(&p, t0 + 40000 + POWERHOLD_MS / 2) == 500, "Music, Press: the pill fills as a hold's");
	ck(!powerhold_key_music(&p, true, t0 + 40100, false), "Music: a repeat while down is nothing");
	ck(!powerhold_clicked(&p), "Music: no click while it is down");
	powerhold_key_music(&p, false, t0 + 40300, false);
	ck(powerhold_clicked(&p), "Music, Press: let go early, a click");
	ck(!powerhold_clicked(&p), "Music: the click is taken once");
	ck(!powerhold_due(&p, t0 + 40000 + POWERHOLD_MS * 2), "Music: a click turns nothing off");
	powerhold_key_music(&p, true, t0 + 41000, true);
	ck(!powerhold_due(&p, t0 + 41000 + POWERHOLD_MS - 1), "Music, Press: a millisecond short is not due");
	ck(powerhold_due(&p, t0 + 41000 + POWERHOLD_MS), "Music, Press: held, the turn-off at POWERHOLD_MS");
	ck(!powerhold_due(&p, t0 + 41000 + POWERHOLD_MS * 2), "Music: and only once");
	powerhold_key_music(&p, false, t0 + 43000, false);
	ck(!powerhold_clicked(&p), "Music: let go after the turn-off, no click");
	powerhold_key_music(&p, true, t0 + 44000, true);
	powerhold_consume(&p);
	powerhold_key_music(&p, false, t0 + 44200, false);
	ck(!powerhold_clicked(&p), "Music: a press taken for something else is no click");
	powerhold_key_music(&p, true, t0 + 45000, true);
	powerhold_key_music(&p, false, t0 + 45100, false);
	powerhold_key_music(&p, true, t0 + 46000, false);
	ck(!powerhold_clicked(&p), "Music: a click nobody took is forgotten at the next press");
	powerhold_key_music(&p, false, t0 + 46100, false);
	ck(powerhold_key_music(&p, true, t0 + 47000, false), "No music, Press: the press is the turn-off again");
	ck(powerhold_permille(&p, t0 + 47100) == -1, "No music, Press: and no pill");
	powerhold_key_music(&p, false, t0 + 47200, false);
	ck(!powerhold_clicked(&p), "No music, Press: no click");
	powerhold_set_mode(true);
	powerhold_key_music(&p, true, t0 + 48000, true);
	powerhold_key_music(&p, false, t0 + 48300, false);
	ck(powerhold_clicked(&p), "Music, Hold: let go early, a click too");
	powerhold_key_music(&p, true, t0 + 49000, false);
	powerhold_key_music(&p, false, t0 + 49300, false);
	ck(!powerhold_clicked(&p), "No music, Hold: let go early is nothing, as before");
	ck(!powerhold_due(&p, t0 + 49000 + POWERHOLD_MS * 2), "No music, Hold: and turns nothing off");

	/* Across the clock's wrap */
	powerhold_key(&p, false, 0);
	powerhold_key(&p, true, 0xFFFFFF00u);
	ck(!powerhold_due(&p, 0xFFFFFF00u + 100), "Hold: no early turn-off across the wrap");
	ck(powerhold_due(&p, 0xFFFFFF00u + POWERHOLD_MS), "Hold: due across the wrap");

	printf("powerhold: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
