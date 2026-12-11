/* SPDX-License-Identifier: GPL-3.0-only */
/* make check-progbest: a progress pop-up only at a new best
 * (diatom/src/progbest.h). A count climbs 1..12, the game resets it and it
 * climbs to 12 again: nothing shown on the second climb until it passes 12. */
#include <stdio.h>

#include "../diatom/src/progbest.h"

static int fails;

static void want(bool got, bool exp, const char *what, unsigned v)
{
	if (got != exp) {
		fprintf(stderr, "progbest: %s at %u: %s, wanted %s\n", what, v,
		        got ? "shown" : "held", exp ? "shown" : "held");
		fails++;
	}
}

int main(void)
{
	static progbest p;
	unsigned v;

	progbest_clear(&p);
	for (v = 1; v <= 12; v++) want(progbest_beats(&p, 314833, v), true, "first climb", v);
	for (v = 1; v <= 12; v++) want(progbest_beats(&p, 314833, v), false, "second climb", v);
	for (v = 13; v <= 15; v++) want(progbest_beats(&p, 314833, v), true, "past the best", v);
	/* Another achievement keeps its own best */
	want(progbest_beats(&p, 314850, 1), true, "another achievement", 1);
	want(progbest_beats(&p, 314850, 1), false, "another achievement again", 1);
	/* A percent: its value, the same rule */
	want(progbest_beats(&p, 7, 40), true, "percent", 40);
	want(progbest_beats(&p, 7, 35), false, "percent down", 35);
	want(progbest_beats(&p, 7, 41), true, "percent up", 41);
	/* Weighed without being kept: a candidate not chosen keeps its best */
	want(progbest_would_beat(&p, 7, 42), true, "a candidate past the best", 42);
	want(progbest_would_beat(&p, 7, 41), false, "a candidate at the best", 41);
	want(progbest_would_beat(&p, 7, 42), true, "the candidate weighed again", 42);
	want(progbest_would_beat(&p, 99, 1), true, "a candidate never shown", 1);
	/* A new game, or the set loaded again: nothing kept */
	progbest_clear(&p);
	want(progbest_beats(&p, 314833, 1), true, "after the set is let go", 1);
	if (fails) return 1;
	printf("progbest: ok\n");
	return 0;
}
