/* SPDX-License-Identifier: GPL-3.0-only */
/* The plain badge and the Retronos emblem, as pixels. See src/noticeart.h. */
#include "noticeart.h"

#include "blur.h"
#include "retroemblem.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- shapes by their distance ------------------------------------------- */

/* Signed distances, in the units they are drawn in: negative inside */
static double sd_disc(double x, double y, double cx, double cy, double r)
{
	return sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r;
}

static double sd_box(double x, double y, double cx, double cy, double hx, double hy)
{
	double dx = fabs(x - cx) - hx, dy = fabs(y - cy) - hy;
	double ox = dx > 0.0 ? dx : 0.0, oy = dy > 0.0 ? dy : 0.0;
	double in = dx > dy ? dx : dy;

	return sqrt(ox * ox + oy * oy) + (in < 0.0 ? in : 0.0);
}

/* A coverage from a distance in pixels: the edge at 0, a pixel of blend */
static double cover(double d_px)
{
	double a = 0.5 - d_px;

	return a < 0.0 ? 0.0 : a > 1.0 ? 1.0 : a;
}

/* ---- the plain badge ----------------------------------------------------- */

/* The trophy in a 100-unit box, its middle at (50, 50): a cup (a box on a
 * half disc), a ring for a handle each side, a stem and a base. Drawn as one
 * shape, so a handle's inside is the cup's. */
static double trophy(double x, double y)
{
	double cup, ring, stem, base;

	y -= 3.0;   /* the shape runs 24 to 70.5: this puts its middle on 50 */
	cup = fmin(sd_box(x, y, 50.0, 29.0, 20.0, 5.0),
	           fmax(sd_disc(x, y, 50.0, 34.0, 20.0), 34.0 - y));
	ring = fmin(fabs(sd_disc(x, y, 27.0, 34.0, 9.0)),
	            fabs(sd_disc(x, y, 73.0, 34.0, 9.0))) - 2.3;
	stem = sd_box(x, y, 50.0, 58.0, 4.5, 5.5);
	base = sd_box(x, y, 50.0, 67.0, 15.0, 1.5) - 2.0;
	return fmin(fmin(cup, ring), fmin(stem, base));
}

SDL_Surface *noticeart_plain(int size, const ds_theme *t, bool locked)
{
	SDL_Surface *s;
	const ds_rgb tile = locked ? t->track : t->raised;
	const ds_rgb ink = locked ? t->text_dim : t->accent_ink;
	/* Locked is greyed and faded as the badges' own locked look is
	 * (src/rabadge.c): the tile at 70%, the trophy at about 80% of that */
	const double ta = locked ? 0.70 : 1.0, ia = locked ? 0.56 : 1.0;
	const double half = size / 2.0, rad = size / 6.0, k = 100.0 / size;
	int x, y;

	if (size <= 0) return NULL;
	if (!(s = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_ARGB8888)))
		return NULL;
	for (y = 0; y < size; y++) {
		uint8_t *row = (uint8_t *)s->pixels + (size_t)y * s->pitch;

		for (x = 0; x < size; x++) {
			double px = x + 0.5, py = y + 0.5;
			double qx = fabs(px - half) - (half - rad), qy = fabs(py - half) - (half - rad);
			double dt = sqrt((qx > 0 ? qx : 0) * (qx > 0 ? qx : 0) + (qy > 0 ? qy : 0) * (qy > 0 ? qy : 0))
			            + (fmax(qx, qy) < 0.0 ? fmax(qx, qy) : 0.0) - rad;
			double a = cover(dt) * ta;                 /* the tile */
			double g = cover(trophy(px * k, py * k) / k) * ia;   /* the trophy */
			double oa = g + a * (1.0 - g);
			double r, gr, b;

			if (oa <= 0.0) { memset(row + x * 4, 0, 4); continue; }
			r  = (ink.r * g + tile.r * a * (1.0 - g)) / oa;
			gr = (ink.g * g + tile.g * a * (1.0 - g)) / oa;
			b  = (ink.b * g + tile.b * a * (1.0 - g)) / oa;
			row[x * 4 + 0] = (uint8_t)(b + 0.5);
			row[x * 4 + 1] = (uint8_t)(gr + 0.5);
			row[x * 4 + 2] = (uint8_t)(r + 0.5);
			row[x * 4 + 3] = (uint8_t)(oa * 255.0 + 0.5);
		}
	}
	return s;
}

/* ---- the emblem ---------------------------------------------------------- */

SDL_Surface *noticeart_zyper(int h, bool shadow, const ds_theme *t, int *pad)
{
	blur_shadow bs = { 0 };
	SDL_Surface *s = NULL;
	float *sh = NULL, *line = NULL;
	int cpx, x, y, zw, zh, m = 0, sw, sht;

	if (pad) *pad = 0;
	if (h <= 0) return NULL;
	/* Its cells whole pixels: as many a cell as fit all of it `h` tall */
	cpx = h / RETRO_EMBLEM_H;
	if (cpx < 1) return NULL;
	zw = RETRO_EMBLEM_W * cpx;
	zh = RETRO_EMBLEM_H * cpx;
	if (shadow) {
		/* As the menus' (src/zyperdraw.c): the blur alone, at a texel a pixel */
		bs = blur_shadow_size(DS_SHADOW_FOCUS_SMALL_BLUR, 0, 1);
		m = bs.m;
	}
	sw = zw + 2 * m;
	sht = zh + 2 * m;
	if (!(s = SDL_CreateRGBSurfaceWithFormat(0, sw, sht, 32, SDL_PIXELFORMAT_ARGB8888)))
		goto fail;
	if (shadow) {
		sh = calloc((size_t)sw * sht, sizeof *sh);
		line = malloc((size_t)(sw > sht ? sw : sht) * sizeof *line);
		if (!sh || !line) goto fail;
		for (y = 0; y < zh; y++)
			for (x = 0; x < zw; x++)
				if (retro_emblem_color(retro_emblem_art[y / cpx][x / cpx], false, false)) sh[(size_t)(y + m) * sw + x + m] = 1.0f;
		blur_box3_by(sh, sw, sht, bs.rad, line);
	}
	for (y = 0; y < sht; y++) {
		uint8_t *row = (uint8_t *)s->pixels + (size_t)y * s->pitch;

		for (x = 0; x < sw; x++) {
			const int zx = x - m, zy = y - m;
			const uint32_t c = zx >= 0 && zx < zw && zy >= 0 && zy < zh
			                   ? retro_emblem_color(retro_emblem_art[zy / cpx][zx / cpx], false, false)
			                   : 0u;
			double sa = 0.0;

			if (c) {
				/* its cells are whole: it covers its shadow */
				row[x * 4 + 0] = (uint8_t)(c & 255u);
				row[x * 4 + 1] = (uint8_t)(c >> 8 & 255u);
				row[x * 4 + 2] = (uint8_t)(c >> 16 & 255u);
				row[x * 4 + 3] = 255;
				continue;
			}
			if (shadow && y - DS_SHADOW_FOCUS_SMALL_Y >= 0) {
				const double v = sh[(size_t)(y - DS_SHADOW_FOCUS_SMALL_Y) * sw + x];

				sa = (v > 1.0 ? 1.0 : v) * DS_SHADOW_FOCUS_SMALL_A / 255.0;
			}
			if (sa <= 0.0) { memset(row + x * 4, 0, 4); continue; }
			row[x * 4 + 0] = t->ink.b;
			row[x * 4 + 1] = t->ink.g;
			row[x * 4 + 2] = t->ink.r;
			row[x * 4 + 3] = (uint8_t)(sa * 255.0 + 0.5);
		}
	}
	free(sh);
	free(line);
	if (pad) *pad = m;
	return s;
fail:
	free(sh);
	free(line);
	if (s) SDL_FreeSurface(s);
	return NULL;
}
