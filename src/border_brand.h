/* SPDX-License-Identifier: GPL-3.0-only */
/* Balanced system icon, pill emblem, title & subtitle branding drawn onto
 * matte bezels strictly outside the game aperture. */
#ifndef ZYPEROS_BORDER_BRAND_H
#define ZYPEROS_BORDER_BRAND_H

#include <SDL.h>

#include "handframe.h"

/* Composite balanced logo + system name branding onto `dst` (ARGB8888,
 * packed pitch == w * 4) strictly outside [gx, gx+gw) x [gy, gy+gh).
 * Automatically chooses horizontal letterbox, 4-sided, narrow vertical
 * pillarbox, or wide vertical pillarbox layout from the actual margins. */
void border_brand_surface(SDL_Surface *dst,
                          const char *tag, const char *sys_name,
                          const char *icon_path,
                          const char *font_bold, const char *font_reg,
                          hf_rgb accent1, hf_rgb accent2,
                          int gx, int gy, int gw, int gh);

#endif
