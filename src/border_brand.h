/* SPDX-License-Identifier: GPL-3.0-only */
/* Minimalist hardware bezel branding: realistic glowing power LED, dual
 * vertical signature stripes, and slanted silkscreen system wordmark drawn
 * strictly outside the game aperture. No big console icons. */
#ifndef ZYPEROS_BORDER_BRAND_H
#define ZYPEROS_BORDER_BRAND_H

#include <SDL.h>
#include <stdbool.h>

#include "handframe.h"

/* Composite calm hardware-style branding onto `dst` (ARGB8888, packed
 * pitch == w * 4) strictly outside [gx, gx+gw) x [gy, gy+gh). */
void border_brand_surface(SDL_Surface *dst,
                          const char *tag, const char *sys_name,
                          const char *font_bold, const char *font_reg,
                          hf_rgb accent1, hf_rgb accent2,
                          hf_rgb led, bool battery_label,
                          int gx, int gy, int gw, int gh);

#endif
