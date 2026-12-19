/* SPDX-License-Identifier: GPL-3.0-only */
/* A stick's gauge (DESIGN.md 11.74; my picks in the stick calibration lab,
 * 2026-12-01): the driver's full scale as a dashed **edge** ring, a cross
 * in **text-dim** at the middle, the outline of how far each way the stick
 * has reached (a part in **text-soft**, **accent-ink** once its way counts),
 * the eight ways' marks on the ring, a ring round it that fills while the
 * screen waits (the rest in **text-dim**, the hold in **accent-ink**), and
 * the stick's push as an **accent-ink** dot in a **surface** ring. Try It's
 * gauge has the run line instead: a **track** band from it to the ring, the
 * line in **text-dim**, and the marks of the four ways alone. Drawn from triangles each frame (SDL_RenderGeometry),
 * like the tutorial's stage; nothing kept. Part of the design system
 * (src/ds/, DESIGN.md "Where each part lives"). */
#ifndef ZYPEROS_DS_GAUGE_H
#define ZYPEROS_DS_GAUGE_H

#include <SDL.h>
#include <stdbool.h>

/* Its marks, in the launcher's units, the lab's */
#define DS_GAUGE_EDGE     3     /* the full-scale ring, the cross, the run line */
#define DS_GAUGE_DASH     10    /* the ring's dashes */
#define DS_GAUGE_GAP      12    /* ...and the gaps between them: the dash pattern's shape, not a place */
#define DS_GAUGE_CROSS    28    /* the cross's arms, end to end */
#define DS_GAUGE_OUTLINE  7     /* the outline's stroke */
#define DS_GAUGE_MARK     7     /* a way's mark, its radius */
#define DS_GAUGE_WAIT_OUT 20    /* the wait's ring, out from the full-scale one */
#define DS_GAUGE_WAIT     6     /* ...and its stroke */
#define DS_GAUGE_DOT      13    /* the push, its radius */
#define DS_GAUGE_DOT_TRY  12    /* ...on Try It's */
#define DS_GAUGE_DOT_RIM  4     /* its surface ring */
/* Room past the full-scale ring for the marks and the wait's ring: a gauge
 * with ring radius R stands in a square 2 * (R + DS_GAUGE_MARGIN) */
#define DS_GAUGE_MARGIN   34
/* The push and the outline are drawn to at most this share past the ring:
 * a long side reaches past full scale at gain 100 */
#define DS_GAUGE_PAST     1.2f

typedef struct {
	float cx, cy, R;            /* the middle, and the full-scale ring's radius */
	/* The outline: `nbins` furthest points round the circle, bin b at
	 * (b + 0.5) / nbins of a turn from the right, clockwise on the screen,
	 * each of full scale (0: not reached); NULL for none */
	const float *bins;
	int          nbins;
	/* The eight ways (0 right, clockwise) that count, NULL for none: the
	 * outline's part of each way and its mark on the ring in accent-ink */
	const bool  *steady;
	bool         marks;         /* the eight ways' marks on the ring */
	bool         four;          /* ...only up, down, left and right's */
	float        px, py;        /* the push, of full scale (+ right, down) */
	bool         dot;           /* draw it */
	float        wait;          /* the wait's ring, 0 to 1 (0 none) */
	bool         wait_hold;     /* in accent-ink (the hold); else text-dim (the rest) */
	float        run;           /* Try It: the run line, of full scale (0 none) */
	float        op;            /* the whole, 0 to 1 */
} ds_gauge;

void ds_gauge_draw(SDL_Renderer *r, const ds_gauge *g);
/* A ring `stroke` wide at `rad` about (cx, cy), filled clockwise from the top
 * by `fill` (0 to 1) in `c`, round-capped. */
void ds_ring_fill(SDL_Renderer *r, float cx, float cy, float rad, float stroke, float fill,
                  SDL_Color c);

#endif
