/* SPDX-License-Identifier: GPL-3.0-only */
/* The best measured value each achievement has shown this game, so a
 * progress pop-up says only a new best (src/cheevos.c, progress_send).
 *
 * A measured count that the game resets is shown climbing again from 1 every
 * time otherwise: Virtua Tennis' "Zero Hour, 9:00 AM" measures the shots in
 * the current rally to 50, and each point put "1 / 50" back over the game,
 * one pop-up every two seconds (RG SP, 2026-12-11). Kept for the game: let
 * go with the set (diatom_cheevos_unload), so a new game or a set loaded
 * again starts from nothing. A percent is its value and target, the same
 * rule. Pure: no clock, no runtime; tools/progbest-check.c holds it. */
#ifndef DIATOM_PROGBEST_H
#define DIATOM_PROGBEST_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* More than a set has measured achievements: the largest set on the card,
 * Gran Turismo 2's, has 30 of them */
#define PROGBEST_MAX 512

typedef struct {
	uint32_t id[PROGBEST_MAX];
	unsigned best[PROGBEST_MAX];
	int      n;
} progbest;

static inline void progbest_clear(progbest *p)
{
	memset(p, 0, sizeof *p);
}

/* Whether `value` would be past the best this achievement has shown, the
 * best kept as it was: a candidate weighed before one is chosen to show */
static inline bool progbest_would_beat(const progbest *p, uint32_t id, unsigned value)
{
	int i;

	for (i = 0; i < p->n; i++)
		if (p->id[i] == id) return value > p->best[i];
	return true;
}

/* True when `value` is past the best this achievement has shown, which it
 * then is. An achievement past PROGBEST_MAX others is shown as before. */
static inline bool progbest_beats(progbest *p, uint32_t id, unsigned value)
{
	int i;

	for (i = 0; i < p->n; i++)
		if (p->id[i] == id) {
			if (value <= p->best[i]) return false;
			p->best[i] = value;
			return true;
		}
	if (p->n < PROGBEST_MAX) {
		p->id[p->n] = id;
		p->best[p->n++] = value;
	}
	return true;
}

#endif
