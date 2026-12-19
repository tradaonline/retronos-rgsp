/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_HOMERESTR_H
#define ZYPEROS_HOMERESTR_H

/* The home's sprite settles after DS_MS_HOME_REST without input (DESIGN.md
 * 11.1): it plays its loop to the next time it is at its rest pose and holds
 * there, drawing nothing more until a press. The pose is the atlas's first
 * pose (tile 0), which the loop itself holds between its gestures; an asset
 * whose frames never show it rests on its first frame. Plain arithmetic on a
 * sprite's frames, no renderer, so tools/home-check.c holds it to its times.
 * Phases are milliseconds into the loop (a sprite's phase, plus the home's
 * skip), and the loop's length is duration_ms. */

#include "systemart_data.h"
#include <stdbool.h>
#include <stdint.h>

/* The tile a sprite rests on */
static inline unsigned hr_tile(const sa_asset *a)
{
    for (unsigned i = 0; i < a->nframes; i++)
        if (a->frames[i].tile == 0) return 0;
    return a->frames[0].tile;
}

/* Whether the sprite has a loop to rest from: one with a single frame, or
 * no duration, stands still already */
static inline bool hr_moves(const sa_asset *a)
{
    return a->frames && a->nframes > 1 && a->duration_ms;
}

/* The first phase at or after `at` where the loop is at its rest pose: `at`
 * itself inside a frame that shows it, else the start of the next. */
static inline uint32_t hr_hold_from(const sa_asset *a, uint32_t at)
{
    const unsigned tile = hr_tile(a);
    const uint32_t base = at - at % a->duration_ms;

    for (unsigned lap = 0; lap < 2; lap++) {
        uint32_t st = base + lap * a->duration_ms;

        for (unsigned i = 0; i < a->nframes; st += a->frames[i++].ms)
            if (a->frames[i].tile == tile && st + a->frames[i].ms > at)
                return st > at ? st : at;
    }
    return at;
}

/* Where the loop goes on from when a press wakes the sprite: the end of the
 * first stretch at rest, so the next frame is the loop's first step out of
 * it. Phase within one loop. */
static inline uint32_t hr_wake(const sa_asset *a)
{
    const unsigned tile = hr_tile(a);
    uint32_t t = 0;
    unsigned i = 0;

    while (i < a->nframes && a->frames[i].tile != tile) t += a->frames[i++].ms;
    while (i < a->nframes && a->frames[i].tile == tile) t += a->frames[i++].ms;
    return t % a->duration_ms;
}

#endif
