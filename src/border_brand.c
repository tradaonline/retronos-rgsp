/* SPDX-License-Identifier: GPL-3.0-only */
/* Balanced system icon, pill emblem, title & subtitle branding drawn onto
 * matte bezels strictly outside the game aperture. See src/border_brand.h. */
#include "border_brand.h"

#include <SDL_image.h>
#include <SDL_ttf.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
	const char *tag;
	const char *title;
	const char *subtitle;
	const char *badge;
} brand_meta;

static const brand_meta BRAND_TABLE[] = {
	{ "GB",     "GAME BOY",           "DOT MATRIX · 1989",    "GB"     },
	{ "GBC",    "GAME BOY COLOR",     "PORTABLE · 1998",      "GBC"    },
	{ "GBA",    "GAME BOY ADVANCE",   "32-BIT · 2001",        "GBA"    },
	{ "GG",     "GAME GEAR",          "COLOR · 1990",         "GG"     },
	{ "NGP",    "NEO GEO POCKET",     "HANDHELD · 1998",      "NGP"    },
	{ "NGPC",   "NEO GEO POCKET C.",  "COLOR · 1999",         "NGPC"   },
	{ "WS",     "WONDERSWAN",         "16-BIT · 1999",        "WS"     },
	{ "WSC",    "WONDERSWAN COLOR",   "16-BIT · 2000",        "WSC"    },
	{ "LYNX",   "ATARI LYNX",         "16-BIT · 1989",        "LYNX"   },
	{ "PICO8",  "PICO-8",             "FANTASY CONSOLE",      "PICO-8" },
	{ "PKMINI", "POKEMON MINI",       "POCKET · 2001",        "MINI"   },
	{ "NES",    "NINTENDO NES",       "8-BIT · 1985",         "NES"    },
	{ "SFC",    "SUPER NINTENDO",     "16-BIT · 1990",        "SNES"   },
	{ "MD",     "SEGA GENESIS",       "16-BIT · 1989",        "MD"     },
	{ "SEGACD", "SEGA CD",            "16-BIT CD · 1992",     "CD"     },
	{ "32X",    "SEGA 32X",           "32-BIT · 1994",        "32X"    },
	{ "SMS",    "MASTER SYSTEM",      "8-BIT · 1985",         "SMS"    },
	{ "PCE",    "TURBOGRAFX-16",      "16-BIT · 1989",        "PCE"    },
	{ "PS1",    "PLAYSTATION",        "32-BIT · 1994",        "PS1"    },
	{ "N64",    "NINTENDO 64",        "64-BIT · 1996",        "N64"    },
	{ "SATURN", "SEGA SATURN",        "32-BIT · 1994",        "SATURN" },
	{ "DC",     "DREAMCAST",          "128-BIT · 1998",       "DC"     },
	{ "ARCADE", "ARCADE",             "COIN-OP CLASSICS",     "ARC"    },
	{ "MAME",   "ARCADE MAME",        "COIN-OP CLASSICS",     "MAME"   },
	{ "NEOGEO", "NEO GEO",            "MVS · 1990",           "MVS"    },
	{ "NEOCD",  "NEO GEO CD",         "CD · 1994",            "NGCD"   },
	{ "NAOMI",  "SEGA NAOMI",         "ARCADE · 1998",        "NAOMI"  },
	{ "AW",     "ATOMISWAVE",         "ARCADE · 2003",        "AW"     },
	{ "NDS",    "NINTENDO DS",        "DUAL SCREEN · 2004",   "NDS"    },
	{ "PSP",    "PLAYSTATION P.",     "PORTABLE · 2004",      "PSP"    },
	{ "3DO",    "3DO",                "32-BIT · 1993",        "3DO"    },
	{ "A2600",  "ATARI 2600",         "CLASSIC · 1977",       "2600"   },
	{ "A5200",  "ATARI 5200",         "CLASSIC · 1982",       "5200"   },
	{ "A7800",  "ATARI 7800",         "8-BIT · 1986",         "7800"   },
	{ "VB",     "VIRTUAL BOY",        "32-BIT · 1995",        "VB"     },
	{ "TIC80",  "TIC-80",             "TINY COMPUTER",        "TIC-80" },
	{ "MSX2",   "MSX2",               "COMPUTER · 1985",      "MSX2"   },
};

static void copy_upper(const char *src, char *dst, size_t n)
{
	size_t i = 0;

	if (!dst || n == 0) return;
	if (!src) { dst[0] = '\0'; return; }
	while (src[i] && i + 1 < n) {
		unsigned char ch = (unsigned char)src[i];
		dst[i] = (char)(ch < 128 ? toupper(ch) : ch);
		i++;
	}
	dst[i] = '\0';
}

static void resolve_meta(const char *tag, const char *sys_name,
                         char *title, size_t tn,
                         char *subtitle, size_t sn,
                         char *badge, size_t bn)
{
	size_t i;

	for (i = 0; tag && i < sizeof BRAND_TABLE / sizeof BRAND_TABLE[0]; i++) {
		if (!strcmp(tag, BRAND_TABLE[i].tag)) {
			snprintf(title, tn, "%s", BRAND_TABLE[i].title);
			snprintf(subtitle, sn, "%s", BRAND_TABLE[i].subtitle);
			snprintf(badge, bn, "%s", BRAND_TABLE[i].badge);
			return;
		}
	}
	if (sys_name && sys_name[0])
		copy_upper(sys_name, title, tn);
	else if (tag && tag[0])
		copy_upper(tag, title, tn);
	else
		snprintf(title, tn, "RETRONOS");
	snprintf(subtitle, sn, "RETRONOS");
	if (tag && tag[0])
		copy_upper(tag, badge, bn);
	else
		snprintf(badge, bn, "RETRO");
}

typedef struct {
	SDL_Surface *dst;
	int gx0, gy0, gx1, gy1;
} clip_ctx;

static inline void put_px_a(const clip_ctx *c, int x, int y, hf_rgb rgb, float a)
{
	Uint32 *row;
	Uint32 bg;
	int br, bgc, bb, nr, ng, nb;

	if (a <= 0.0f) return;
	if (x < 0 || y < 0 || x >= c->dst->w || y >= c->dst->h) return;
	/* Ironclad guard: never draw inside the game aperture */
	if (x >= c->gx0 && x < c->gx1 && y >= c->gy0 && y < c->gy1) return;
	if (a > 1.0f) a = 1.0f;
	row = (Uint32 *)((Uint8 *)c->dst->pixels + (size_t)y * (size_t)c->dst->pitch);
	bg = row[x];
	br = (int)((bg >> 16) & 255);
	bgc = (int)((bg >> 8) & 255);
	bb = (int)(bg & 255);
	nr = (int)lroundf((float)br + ((float)rgb.r - (float)br) * a);
	ng = (int)lroundf((float)bgc + ((float)rgb.g - (float)bgc) * a);
	nb = (int)lroundf((float)bb + ((float)rgb.b - (float)bb) * a);
	if (nr < 0) nr = 0; else if (nr > 255) nr = 255;
	if (ng < 0) ng = 0; else if (ng > 255) ng = 255;
	if (nb < 0) nb = 0; else if (nb > 255) nb = 255;
	row[x] = 0xff000000u | ((Uint32)nr << 16) | ((Uint32)ng << 8) | (Uint32)nb;
}

static void draw_accent_rule_h(const clip_ctx *c, int cx, int cy, int len, int thick, hf_rgb col, float max_a)
{
	int x0, x1, y0, x, y;

	if (len <= 0 || thick <= 0) return;
	x0 = cx - len / 2;
	x1 = x0 + len;
	y0 = cy - thick / 2;
	for (x = x0; x < x1; x++) {
		float u = len > 1 ? (float)(x - x0) / (float)(len - 1) : 0.5f;
		float fade = u < 0.2f ? u / 0.2f : (u > 0.8f ? (1.0f - u) / 0.2f : 1.0f);
		for (y = y0; y < y0 + thick; y++)
			put_px_a(c, x, y, col, max_a * fade);
	}
}

static void draw_accent_rule_v(const clip_ctx *c, int cx, int cy, int len, int thick, hf_rgb col, float max_a)
{
	int y0, y1, x0, x, y;

	if (len <= 0 || thick <= 0) return;
	y0 = cy - len / 2;
	y1 = y0 + len;
	x0 = cx - thick / 2;
	for (y = y0; y < y1; y++) {
		float u = len > 1 ? (float)(y - y0) / (float)(len - 1) : 0.5f;
		float fade = u < 0.2f ? u / 0.2f : (u > 0.8f ? (1.0f - u) / 0.2f : 1.0f);
		for (x = x0; x < x0 + thick; x++)
			put_px_a(c, x, y, col, max_a * fade);
	}
}

/* Render UTF-8 text with extra horizontal tracking (pixels) into an ARGB8888 surface. */
static SDL_Surface *render_tracked_text(TTF_Font *font, const char *text, int track, hf_rgb col)
{
	const SDL_Color white = { 255, 255, 255, 255 };
	const unsigned char *p = (const unsigned char *)text;
	int total_w = 0, max_h = 0, count = 0;
	char glyphs[96][8];
	SDL_Surface *gsurf[96];
	SDL_Surface *out;
	int i, x;

	if (!font || !text || !text[0]) return NULL;
	while (*p && count < 96) {
		int len = 1;
		SDL_Surface *raw;

		if ((*p & 0xE0) == 0xC0) len = 2;
		else if ((*p & 0xF0) == 0xE0) len = 3;
		else if ((*p & 0xF8) == 0xF0) len = 4;
		if (len > 4) len = 4;
		{
			int k;
			for (k = 0; k < len && p[k]; k++) glyphs[count][k] = (char)p[k];
			glyphs[count][k] = '\0';
			p += k;
		}
		if (glyphs[count][0] == ' ') {
			int adv = 0;
			TTF_GlyphMetrics(font, ' ', NULL, NULL, NULL, NULL, &adv);
			if (adv <= 0) adv = TTF_FontHeight(font) / 3;
			gsurf[count] = NULL;
			total_w += adv;
			if (TTF_FontHeight(font) > max_h) max_h = TTF_FontHeight(font);
			count++;
			continue;
		}
		raw = TTF_RenderUTF8_Blended(font, glyphs[count], white);
		if (!raw) continue;
		gsurf[count] = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
		SDL_FreeSurface(raw);
		if (!gsurf[count]) continue;
		total_w += gsurf[count]->w;
		if (gsurf[count]->h > max_h) max_h = gsurf[count]->h;
		count++;
	}
	if (count == 0 || total_w <= 0 || max_h <= 0) {
		for (i = 0; i < count; i++) if (gsurf[i]) SDL_FreeSurface(gsurf[i]);
		return NULL;
	}
	total_w += track * (count - 1);
	/* Trim trailing extra track added for trailing spaces */
	if (total_w < 1) total_w = 1;
	out = SDL_CreateRGBSurfaceWithFormat(0, total_w, max_h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!out) {
		for (i = 0; i < count; i++) if (gsurf[i]) SDL_FreeSurface(gsurf[i]);
		return NULL;
	}
	SDL_FillRect(out, NULL, 0);
	x = 0;
	for (i = 0; i < count; i++) {
		if (!gsurf[i]) {
			int adv = 0;
			TTF_GlyphMetrics(font, ' ', NULL, NULL, NULL, NULL, &adv);
			if (adv <= 0) adv = TTF_FontHeight(font) / 3;
			x += adv + track;
			continue;
		}
		{
			SDL_Surface *g = gsurf[i];
			int sy, sx;
			for (sy = 0; sy < g->h; sy++) {
				const Uint32 *sr = (const Uint32 *)((const Uint8 *)g->pixels + (size_t)sy * (size_t)g->pitch);
				Uint32 *dr = (Uint32 *)((Uint8 *)out->pixels + (size_t)sy * (size_t)out->pitch);
				for (sx = 0; sx < g->w; sx++) {
					Uint32 a = (sr[sx] >> 24) & 255;
					if (a == 0 || x + sx < 0 || x + sx >= out->w) continue;
					dr[x + sx] = (a << 24) | ((Uint32)col.r << 16) | ((Uint32)col.g << 8) | (Uint32)col.b;
				}
			}
			x += g->w + track;
			SDL_FreeSurface(g);
		}
	}
	return out;
}

/* Measure rendered horizontal bounds of non-zero alpha inside `s`. */
static bool trim_alpha_bounds(SDL_Surface *s, int *ox0, int *oy0, int *ox1, int *oy1)
{
	int x, y, x0, y0, x1, y1;

	if (!s || s->w <= 0 || s->h <= 0) return false;
	x0 = s->w; y0 = s->h; x1 = -1; y1 = -1;
	for (y = 0; y < s->h; y++) {
		const Uint32 *r = (const Uint32 *)((const Uint8 *)s->pixels + (size_t)y * (size_t)s->pitch);
		for (x = 0; x < s->w; x++) {
			if (((r[x] >> 24) & 255) > 8) {
				if (x < x0) x0 = x;
				if (y < y0) y0 = y;
				if (x > x1) x1 = x;
				if (y > y1) y1 = y;
			}
		}
	}
	if (x1 < x0 || y1 < y0) return false;
	*ox0 = x0; *oy0 = y0; *ox1 = x1 + 1; *oy1 = y1 + 1;
	return true;
}

static void blit_surface_argb(const clip_ctx *c, SDL_Surface *s, int dx, int dy, float opacity, bool shadow)
{
	int sx, sy;
	const hf_rgb sh = { 4, 5, 8 };

	if (!s) return;
	if (shadow) {
		for (sy = 0; sy < s->h; sy++) {
			const Uint32 *r = (const Uint32 *)((const Uint8 *)s->pixels + (size_t)sy * (size_t)s->pitch);
			for (sx = 0; sx < s->w; sx++) {
				float a = (float)((r[sx] >> 24) & 255) / 255.0f;
				if (a > 0.02f) put_px_a(c, dx + sx + 1, dy + sy + 1, sh, a * opacity * 0.55f);
			}
		}
	}
	for (sy = 0; sy < s->h; sy++) {
		const Uint32 *r = (const Uint32 *)((const Uint8 *)s->pixels + (size_t)sy * (size_t)s->pitch);
		for (sx = 0; sx < s->w; sx++) {
			Uint32 px = r[sx];
			float a = (float)((px >> 24) & 255) / 255.0f;
			hf_rgb col;
			if (a <= 0.01f) continue;
			col.r = (uint8_t)((px >> 16) & 255);
			col.g = (uint8_t)((px >> 8) & 255);
			col.b = (uint8_t)(px & 255);
			put_px_a(c, dx + sx, dy + sy, col, a * opacity);
		}
	}
}

/* Rotate ARGB8888 surface 90 deg CCW (dir < 0, bottom->top) or CW (dir > 0, top->bottom). */
static SDL_Surface *rotate_90(SDL_Surface *src, int dir)
{
	SDL_Surface *dst;
	int x, y;

	if (!src) return NULL;
	dst = SDL_CreateRGBSurfaceWithFormat(0, src->h, src->w, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst) return NULL;
	for (y = 0; y < src->h; y++) {
		const Uint32 *sr = (const Uint32 *)((const Uint8 *)src->pixels + (size_t)y * (size_t)src->pitch);
		for (x = 0; x < src->w; x++) {
			int dx, dy;
			Uint32 *dr;
			if (dir < 0) {
				/* 90 deg CCW: left pillar reads naturally bottom -> top */
				dx = y;
				dy = src->w - 1 - x;
			} else {
				/* 90 deg CW: right pillar reads naturally top -> bottom */
				dx = src->h - 1 - y;
				dy = x;
			}
			dr = (Uint32 *)((Uint8 *)dst->pixels + (size_t)dy * (size_t)dst->pitch);
			dr[dx] = sr[x];
		}
	}
	return dst;
}

static TTF_Font *open_font_fallback(const char *primary, const char *fallback, int pt)
{
	TTF_Font *f = NULL;

	if (pt < 8) pt = 8;
	if (primary && primary[0]) f = TTF_OpenFont(primary, pt);
	if (!f && fallback && fallback[0]) f = TTF_OpenFont(fallback, pt);
	return f;
}

/* Render text trimmed tightly to its visible ink bounds. */
static SDL_Surface *render_label_trimmed(const char *font_a, const char *font_b, int pt,
                                         const char *text, int track, hf_rgb col)
{
	TTF_Font *f = open_font_fallback(font_a, font_b, pt);
	SDL_Surface *raw, *trim;
	int x0, y0, x1, y1, tw, th;
	SDL_Rect sr;

	if (!f) return NULL;
	raw = render_tracked_text(f, text, track, col);
	TTF_CloseFont(f);
	if (!raw) return NULL;
	if (!trim_alpha_bounds(raw, &x0, &y0, &x1, &y1)) {
		SDL_FreeSurface(raw);
		return NULL;
	}
	tw = x1 - x0;
	th = y1 - y0;
	trim = SDL_CreateRGBSurfaceWithFormat(0, tw, th, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!trim) {
		SDL_FreeSurface(raw);
		return NULL;
	}
	SDL_FillRect(trim, NULL, 0);
	sr = (SDL_Rect){ x0, y0, tw, th };
	SDL_SetSurfaceBlendMode(raw, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(raw, &sr, trim, NULL);
	SDL_FreeSurface(raw);
	return trim;
}

/* Load system icon, trim transparent border, and box-sample to fit max_w x max_h. */
static SDL_Surface *load_icon_scaled(const char *icon_path, int max_w, int max_h)
{
	SDL_Surface *raw, *src, *dst;
	int x0, y0, x1, y1, bw, bh, dw, dh, dx, dy;
	float scale;

	if (!icon_path || !icon_path[0] || max_w < 8 || max_h < 8) return NULL;
	raw = IMG_Load(icon_path);
	if (!raw) return NULL;
	src = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
	SDL_FreeSurface(raw);
	if (!src) return NULL;
	if (!trim_alpha_bounds(src, &x0, &y0, &x1, &y1)) {
		SDL_FreeSurface(src);
		return NULL;
	}
	bw = x1 - x0;
	bh = y1 - y0;
	scale = (float)max_w / (float)bw;
	if ((float)max_h / (float)bh < scale) scale = (float)max_h / (float)bh;
	dw = (int)lroundf((float)bw * scale);
	dh = (int)lroundf((float)bh * scale);
	if (dw < 1) dw = 1;
	if (dh < 1) dh = 1;
	dst = SDL_CreateRGBSurfaceWithFormat(0, dw, dh, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst) {
		SDL_FreeSurface(src);
		return NULL;
	}
	/* Area-averaged box downscale keeps pixel art crisp without jagged holes */
	for (dy = 0; dy < dh; dy++) {
		Uint32 *dr = (Uint32 *)((Uint8 *)dst->pixels + (size_t)dy * (size_t)dst->pitch);
		float fy0 = (float)y0 + (float)dy * (float)bh / (float)dh;
		float fy1 = (float)y0 + (float)(dy + 1) * (float)bh / (float)dh;
		int sy0 = (int)floorf(fy0);
		int sy1 = (int)ceilf(fy1);
		if (sy0 < y0) sy0 = y0;
		if (sy1 > y1) sy1 = y1;
		if (sy1 <= sy0) sy1 = sy0 + 1;

		for (dx = 0; dx < dw; dx++) {
			float fx0 = (float)x0 + (float)dx * (float)bw / (float)dw;
			float fx1 = (float)x0 + (float)(dx + 1) * (float)bw / (float)dw;
			int sx0 = (int)floorf(fx0);
			int sx1 = (int)ceilf(fx1);
			float sr = 0, sg = 0, sb = 0, sa = 0, wsum = 0;
			int sy, sx;
			if (sx0 < x0) sx0 = x0;
			if (sx1 > x1) sx1 = x1;
			if (sx1 <= sx0) sx1 = sx0 + 1;

			for (sy = sy0; sy < sy1; sy++) {
				const Uint32 *row = (const Uint32 *)((const Uint8 *)src->pixels + (size_t)sy * (size_t)src->pitch);
				for (sx = sx0; sx < sx1; sx++) {
					Uint32 p = row[sx];
					float a = (float)((p >> 24) & 255) / 255.0f;
					sr += (float)((p >> 16) & 255) * a;
					sg += (float)((p >> 8) & 255) * a;
					sb += (float)(p & 255) * a;
					sa += a;
					wsum += 1.0f;
				}
			}
			if (sa > 0.01f && wsum > 0.0f) {
				int a8 = (int)lroundf((sa / wsum) * 255.0f);
				int r8 = (int)lroundf(sr / sa);
				int g8 = (int)lroundf(sg / sa);
				int b8 = (int)lroundf(sb / sa);
				if (a8 > 255) a8 = 255;
				if (r8 > 255) r8 = 255;
				if (g8 > 255) g8 = 255;
				if (b8 > 255) b8 = 255;
				dr[dx] = ((Uint32)a8 << 24) | ((Uint32)r8 << 16) | ((Uint32)g8 << 8) | (Uint32)b8;
			} else {
				dr[dx] = 0;
			}
		}
	}
	SDL_FreeSurface(src);
	return dst;
}

static float rrect_sd(float px, float py, float cx, float cy, float hx, float hy, float r)
{
	float qx = fabsf(px - cx) - hx + r;
	float qy = fabsf(py - cy) - hy + r;
	float mx = qx > 0.0f ? qx : 0.0f;
	float my = qy > 0.0f ? qy : 0.0f;
	return fminf(fmaxf(qx, qy), 0.0f) + sqrtf(mx * mx + my * my) - r;
}

/* Draw an anti-aliased rounded pill badge centered at (cx, cy). */
static void draw_pill_badge(const clip_ctx *c, int cx, int cy, int pw, int ph,
                            const char *text, const char *font_a, const char *font_b,
                            int pt, hf_rgb accent)
{
	const hf_rgb fill = { 18, 20, 26 };
	const hf_rgb txt_col = { 236, 238, 244 };
	const float hx = (float)pw * 0.5f;
	const float hy = (float)ph * 0.5f;
	const float rad = hy < 10.0f ? hy : 9.0f;
	int x0 = cx - pw / 2 - 2, x1 = cx + pw / 2 + 2;
	int y0 = cy - ph / 2 - 2, y1 = cy + ph / 2 + 2;
	int x, y;
	SDL_Surface *lbl;

	if (pw < 18 || ph < 12) return;
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			float d = rrect_sd((float)x + 0.5f, (float)y + 0.5f, (float)cx, (float)cy, hx, hy, rad);
			float cov = 0.5f - d;
			if (cov <= 0.0f) continue;
			if (cov > 1.0f) cov = 1.0f;
			if (d >= -1.6f) {
				put_px_a(c, x, y, accent, cov * 0.90f);
			} else {
				put_px_a(c, x, y, fill, cov * 0.88f);
			}
		}
	}
	lbl = render_label_trimmed(font_a, font_b, pt, text, 1, txt_col);
	if (lbl) {
		if (lbl->w <= pw - 8 && lbl->h <= ph - 4) {
			blit_surface_argb(c, lbl, cx - lbl->w / 2, cy - lbl->h / 2, 0.96f, false);
		} else {
			SDL_FreeSurface(lbl);
			lbl = render_label_trimmed(font_a, font_b, pt > 10 ? pt - 2 : pt, text, 0, txt_col);
			if (lbl)
				blit_surface_argb(c, lbl, cx - lbl->w / 2, cy - lbl->h / 2, 0.96f, false);
		}
		if (lbl) SDL_FreeSurface(lbl);
	}
}

/* Split uppercase title/subtitle into at most 2 balanced lines. Prefer
 * splitting cleanly on " · " (dropping the dot separator between lines). */
static void split_two_lines(const char *title, char *l1, size_t n1, char *l2, size_t n2)
{
	const char *dot = strstr(title, " \xC2\xB7 ");
	const char *sp, *best = NULL;
	size_t len = strlen(title), half = len / 2;
	size_t best_diff = len + 1;

	l1[0] = '\0';
	l2[0] = '\0';
	if (dot) {
		size_t a = (size_t)(dot - title);
		if (a >= n1) a = n1 - 1;
		memcpy(l1, title, a);
		l1[a] = '\0';
		snprintf(l2, n2, "%s", dot + 4);
		return;
	}
	for (sp = title; *sp; sp++) {
		if (*sp == ' ') {
			size_t pos = (size_t)(sp - title);
			size_t diff = pos > half ? pos - half : half - pos;
			if (diff < best_diff) { best_diff = diff; best = sp; }
		}
	}
	if (!best) {
		snprintf(l1, n1, "%s", title);
		return;
	}
	{
		size_t a = (size_t)(best - title);
		if (a >= n1) a = n1 - 1;
		memcpy(l1, title, a);
		l1[a] = '\0';
		snprintf(l2, n2, "%s", best + 1);
	}
}

/* Draw centered horizontal bar branding (used in top/bottom letterbox margins). */
static void draw_h_bar(const clip_ctx *c, int bar_y, int bar_h,
                       const char *text, const char *icon_path,
                       const char *font_a, const char *font_b,
                       int pt, int track, hf_rgb txt_col,
                       hf_rgb acc_l, hf_rgb acc_r, bool show_icon, bool is_bottom)
{
	const int w = c->dst->w;
	/* Offset clear of the 3px lip+chamfer (or 9px pinstripe on tall bars >= 34px) */
	const int inset = bar_h >= 34 ? 9 : 3;
	const int cy = is_bottom ? (bar_y + inset + (bar_h - inset) / 2)
	                         : (bar_y + (bar_h - inset) / 2);
	const int clear_h = bar_h - inset;
	SDL_Surface *lbl = render_label_trimmed(font_a, font_b, pt, text, track, txt_col);
	SDL_Surface *ico = NULL;
	int gap = 7, group_w, gx, rule_avail, rule_len;

	if (!lbl) return;
	if (show_icon && clear_h >= 16)
		ico = load_icon_scaled(icon_path, clear_h - 4, clear_h - 4);
	group_w = lbl->w + (ico ? ico->w + gap : 0);
	gx = (w - group_w) / 2;
	if (ico) {
		blit_surface_argb(c, ico, gx, cy - ico->h / 2, 0.94f, true);
		blit_surface_argb(c, lbl, gx + ico->w + gap, cy - lbl->h / 2, 0.96f, true);
		SDL_FreeSurface(ico);
	} else {
		blit_surface_argb(c, lbl, gx, cy - lbl->h / 2, 0.92f, true);
	}
	SDL_FreeSurface(lbl);

	/* Symmetrical horizontal flanking accent rules */
	rule_avail = gx - 28;
	rule_len = rule_avail > 150 ? 150 : rule_avail;
	if (rule_len >= 18) {
		draw_accent_rule_h(c, gx - 14 - rule_len / 2, cy, rule_len, 2, acc_l, 0.80f);
		draw_accent_rule_h(c, gx + group_w + 14 + rule_len / 2, cy, rule_len, 2, acc_r, 0.80f);
	}
}

/* Draw upright wrapped text block centered at cx starting at y_top, returning end y. */
static int draw_centered_text_block(const clip_ctx *c, int cx, int y_top, int max_w,
                                    const char *text, const char *font_a, const char *font_b,
                                    int pt, int track, hf_rgb col, float opacity)
{
	SDL_Surface *one = render_label_trimmed(font_a, font_b, pt, text, track, col);
	char l1[64], l2[64];
	SDL_Surface *s1, *s2;
	int y = y_top;

	if (one && one->w <= max_w) {
		blit_surface_argb(c, one, cx - one->w / 2, y, opacity, true);
		y += one->h;
		SDL_FreeSurface(one);
		return y;
	}
	if (one) SDL_FreeSurface(one);

	split_two_lines(text, l1, sizeof l1, l2, sizeof l2);
	if (l2[0]) {
		int p2 = pt;
		s1 = render_label_trimmed(font_a, font_b, p2, l1, track, col);
		s2 = render_label_trimmed(font_a, font_b, p2, l2, track, col);
		while (((s1 && s1->w > max_w) || (s2 && s2->w > max_w)) && p2 > 9) {
			if (s1) SDL_FreeSurface(s1);
			if (s2) SDL_FreeSurface(s2);
			p2--;
			s1 = render_label_trimmed(font_a, font_b, p2, l1, p2 > 12 ? track : 0, col);
			s2 = render_label_trimmed(font_a, font_b, p2, l2, p2 > 12 ? track : 0, col);
		}
		if (s1) {
			blit_surface_argb(c, s1, cx - s1->w / 2, y, opacity, true);
			y += s1->h + 5;
			SDL_FreeSurface(s1);
		}
		if (s2) {
			blit_surface_argb(c, s2, cx - s2->w / 2, y, opacity, true);
			y += s2->h;
			SDL_FreeSurface(s2);
		}
		return y;
	}

	/* Single unbroken word: shrink to fit max_w */
	{
		int p2 = pt - 1;
		while (p2 >= 9) {
			s1 = render_label_trimmed(font_a, font_b, p2, text, p2 > 12 ? track : 0, col);
			if (s1 && s1->w <= max_w) {
				blit_surface_argb(c, s1, cx - s1->w / 2, y, opacity, true);
				y += s1->h;
				SDL_FreeSurface(s1);
				return y;
			}
			if (s1) SDL_FreeSurface(s1);
			p2--;
		}
	}
	return y;
}

static int measure_text_block_h(const char *text, const char *font_a, const char *font_b,
                                int pt, int track, int max_w)
{
	const hf_rgb dummy = { 255, 255, 255 };
	SDL_Surface *one = render_label_trimmed(font_a, font_b, pt, text, track, dummy);
	char l1[64], l2[64];
	SDL_Surface *s1, *s2;
	int h = 0;

	if (one && one->w <= max_w) {
		h = one->h;
		SDL_FreeSurface(one);
		return h;
	}
	if (one) SDL_FreeSurface(one);
	split_two_lines(text, l1, sizeof l1, l2, sizeof l2);
	if (l2[0]) {
		int p2 = pt;
		s1 = render_label_trimmed(font_a, font_b, p2, l1, track, dummy);
		s2 = render_label_trimmed(font_a, font_b, p2, l2, track, dummy);
		while (((s1 && s1->w > max_w) || (s2 && s2->w > max_w)) && p2 > 9) {
			if (s1) SDL_FreeSurface(s1);
			if (s2) SDL_FreeSurface(s2);
			p2--;
			s1 = render_label_trimmed(font_a, font_b, p2, l1, p2 > 12 ? track : 0, dummy);
			s2 = render_label_trimmed(font_a, font_b, p2, l2, p2 > 12 ? track : 0, dummy);
		}
		if (s1) { h += s1->h + 5; SDL_FreeSurface(s1); }
		if (s2) { h += s2->h; SDL_FreeSurface(s2); }
		return h;
	}
	return pt;
}

/* Narrow vertical pillarbox layout (28px .. 87px): balanced CCW title + icon on
 * left pillar, CW subtitle + pill badge on right pillar, symmetrical rules.
 * Centers inside the clear band outside the 9px aperture pinstripe. */
static void draw_narrow_pillars(const clip_ctx *c, int left_w, int right_w,
                                const char *title, const char *subtitle, const char *badge,
                                const char *icon_path, const char *font_bold, const char *font_reg,
                                hf_rgb acc1, hf_rgb acc2)
{
	const int h = c->dst->h;
	const int w = c->dst->w;
	const int inset_l = left_w >= 12 ? 9 : 3;
	const int inset_r = right_w >= 12 ? 9 : 3;
	const int clear_l = left_w - inset_l;
	const int clear_r = right_w - inset_r;
	const int lcx = clear_l / 2;
	const int rcx = w - clear_r / 2;
	const int cy = h / 2;
	const hf_rgb title_col = { 234, 238, 246 };
	const hf_rgb sub_col = { 176, 184, 200 };
	int tpt = clear_l < 36 ? 12 : clear_l < 52 ? 14 : 16;
	int spt = clear_r < 36 ? 10 : clear_r < 52 ? 11 : 13;
	SDL_Surface *th = render_label_trimmed(font_bold, font_reg, tpt, title, 2, title_col);
	SDL_Surface *sh = render_label_trimmed(font_reg, font_bold, spt, subtitle, 2, sub_col);
	SDL_Surface *tv = rotate_90(th, -1);
	SDL_Surface *sv = rotate_90(sh, +1);
	SDL_Surface *ico = NULL;
	int pill_w = 0, pill_h = 0;

	if (th) SDL_FreeSurface(th);
	if (sh) SDL_FreeSurface(sh);

	if (clear_l >= 36 && clear_r >= 36) {
		int isz = clear_l - 12;
		if (isz > 34) isz = 34;
		if (isz >= 22) ico = load_icon_scaled(icon_path, isz, isz);
		pill_w = clear_r - 8;
		if (pill_w > 44) pill_w = 44;
		if (pill_w < 30) pill_w = 30;
		pill_h = 19;
	}

	{
		int l_span = (tv ? tv->h : 0) + (ico ? ico->h + 14 : 0);
		int r_span = (sv ? sv->h : 0) + (pill_h > 0 ? pill_h + 14 : 0);
		int l_top = cy - l_span / 2;
		int r_top = cy - r_span / 2;
		int l_rule = (h - l_span) / 2 - 26;
		int r_rule = (h - r_span) / 2 - 26;

		if (ico) {
			int iy = l_top + (tv ? tv->h : 0) + 14;
			if (tv) blit_surface_argb(c, tv, lcx - tv->w / 2, l_top, 0.96f, true);
			blit_surface_argb(c, ico, lcx - ico->w / 2, iy, 0.95f, true);
			SDL_FreeSurface(ico);
		} else if (tv) {
			blit_surface_argb(c, tv, lcx - tv->w / 2, l_top, 0.96f, true);
		}

		if (pill_h > 0) {
			int py_c = r_top + pill_h / 2;
			int sy = r_top + pill_h + 14;
			draw_pill_badge(c, rcx, py_c, pill_w, pill_h, badge, font_bold, font_reg, 9, acc2);
			if (sv) blit_surface_argb(c, sv, rcx - sv->w / 2, sy, 0.92f, true);
		} else if (sv) {
			blit_surface_argb(c, sv, rcx - sv->w / 2, r_top, 0.92f, true);
		}

		/* Symmetrical vertical fading accent rules above and below each side's block */
		if (l_rule > 96) l_rule = 96;
		if (r_rule > 96) r_rule = 96;
		if (l_rule >= 18) {
			draw_accent_rule_v(c, lcx, 12 + l_rule / 2, l_rule, 2, acc1, 0.78f);
			draw_accent_rule_v(c, lcx, h - 12 - l_rule / 2, l_rule, 2, acc1, 0.78f);
		}
		if (r_rule >= 18) {
			draw_accent_rule_v(c, rcx, 12 + r_rule / 2, r_rule, 2, acc2, 0.78f);
			draw_accent_rule_v(c, rcx, h - 12 - r_rule / 2, r_rule, 2, acc2, 0.78f);
		}
	}

	if (tv) SDL_FreeSurface(tv);
	if (sv) SDL_FreeSurface(sv);
}

/* Wide vertical pillarbox layout (>= 88px): crisp upright console icon + divider +
 * title on left pillar; matching accent pill badge + divider + subtitle on right.
 * Centers inside the clear band outside the 9px aperture pinstripe. */
static void draw_wide_pillars(const clip_ctx *c, int left_w, int right_w,
                              const char *title, const char *subtitle, const char *badge,
                              const char *icon_path, const char *font_bold, const char *font_reg,
                              hf_rgb acc1, hf_rgb acc2)
{
	const int h = c->dst->h;
	const int w = c->dst->w;
	const int inset_l = left_w >= 12 ? 9 : 3;
	const int inset_r = right_w >= 12 ? 9 : 3;
	const int clear_l = left_w - inset_l;
	const int clear_r = right_w - inset_r;
	const int lcx = clear_l / 2;
	const int rcx = w - clear_r / 2;
	const int cy = h / 2;
	const hf_rgb title_col = { 236, 240, 246 };
	const hf_rgb sub_col = { 176, 184, 200 };
	const int max_lw = clear_l - 18;
	const int max_rw = clear_r - 18;
	int icon_max = (int)(clear_l * 0.64f);
	int rule_w = (int)(clear_l * 0.56f);
	int tpt = clear_l >= 180 ? 22 : clear_l >= 130 ? 18 : 13;
	int spt = clear_r >= 180 ? 14 : clear_r >= 130 ? 12 : 10;
	int pill_w = (int)(clear_r * 0.58f);
	int pill_h = clear_r >= 180 ? 36 : clear_r >= 130 ? 32 : 25;
	int pill_pt = clear_r >= 180 ? 16 : clear_r >= 130 ? 13 : 11;
	SDL_Surface *ico;
	int th_est, sh_est, l_total, r_total, y;

	if (icon_max > 132) icon_max = 132;
	if (rule_w > 112) rule_w = 112;
	if (pill_w > 120) pill_w = 120;
	if (pill_w < 54) pill_w = 54;

	ico = load_icon_scaled(icon_path, icon_max, icon_max);
	th_est = measure_text_block_h(title, font_bold, font_reg, tpt, 2, max_lw);
	sh_est = measure_text_block_h(subtitle, font_reg, font_bold, spt, 1, max_rw);

	/* Left pillar: Icon -> Rule -> Title */
	l_total = (ico ? ico->h + 20 : 0) + 15 + th_est;
	y = cy - l_total / 2;
	if (ico) {
		blit_surface_argb(c, ico, lcx - ico->w / 2, y, 0.96f, true);
		y += ico->h + 20;
		SDL_FreeSurface(ico);
	}
	draw_accent_rule_h(c, lcx, y, rule_w, 2, acc1, 0.88f);
	y += 15;
	draw_centered_text_block(c, lcx, y, max_lw, title, font_bold, font_reg, tpt, 2, title_col, 0.96f);

	/* Right pillar: Pill emblem -> Rule -> Subtitle (symmetrically centered) */
	r_total = pill_h + 20 + 15 + sh_est;
	y = cy - r_total / 2;
	draw_pill_badge(c, rcx, y + pill_h / 2, pill_w, pill_h, badge, font_bold, font_reg, pill_pt, acc2);
	y += pill_h + 20;
	draw_accent_rule_h(c, rcx, y, rule_w, 2, acc2, 0.88f);
	y += 15;
	draw_centered_text_block(c, rcx, y, max_rw, subtitle, font_reg, font_bold, spt, 1, sub_col, 0.90f);

	/* Subtle outer vertical corner ticks for refined finish */
	if (clear_l >= 120) {
		draw_accent_rule_h(c, lcx, 22, rule_w / 2, 1, acc1, 0.42f);
		draw_accent_rule_h(c, lcx, h - 22, rule_w / 2, 1, acc1, 0.42f);
		draw_accent_rule_h(c, rcx, 22, rule_w / 2, 1, acc2, 0.42f);
		draw_accent_rule_h(c, rcx, h - 22, rule_w / 2, 1, acc2, 0.42f);
	}
}

void border_brand_surface(SDL_Surface *dst,
                          const char *tag, const char *sys_name,
                          const char *icon_path,
                          const char *font_bold, const char *font_reg,
                          hf_rgb accent1, hf_rgb accent2,
                          int gx, int gy, int gw, int gh)
{
	clip_ctx c;
	int left_m, right_m, top_m, bot_m;
	char title[64], subtitle[64], badge[24];
	const hf_rgb title_col = { 228, 232, 240 };
	const hf_rgb sub_col = { 164, 172, 188 };

	if (!dst || dst->w <= 0 || dst->h <= 0) return;
	if (!TTF_WasInit() && TTF_Init() != 0) return;

	c.dst = dst;
	c.gx0 = gx;
	c.gy0 = gy;
	c.gx1 = gx + gw;
	c.gy1 = gy + gh;

	left_m = gx > 0 ? gx : 0;
	right_m = dst->w - c.gx1 > 0 ? dst->w - c.gx1 : 0;
	top_m = gy > 0 ? gy : 0;
	bot_m = dst->h - c.gy1 > 0 ? dst->h - c.gy1 : 0;

	resolve_meta(tag, sys_name, title, sizeof title, subtitle, sizeof subtitle, badge, sizeof badge);

	/* 1. Horizontal letterbox (e.g. GBA 640x427 on 640x480 -> T=26, B=27) */
	if (bot_m >= 20 && bot_m >= left_m) {
		int tpt = bot_m >= 38 ? 15 : 12;
		int spt = top_m >= 38 ? 11 : 10;
		draw_h_bar(&c, c.gy1, bot_m, title, icon_path, font_bold, font_reg,
		           tpt, 3, title_col, accent1, accent2, bot_m >= 22, true);
		if (top_m >= 18)
			draw_h_bar(&c, 0, top_m, subtitle, NULL, font_reg, font_bold,
			           spt, 2, sub_col, accent1, accent2, false, false);
		return;
	}

	/* 2. 4-sided margin (e.g. GB Integer 3x on 640x480 -> L=80,R=80,T=24,B=24) */
	if (left_m >= 36 && right_m >= 36 && bot_m >= 20) {
		int tpt = bot_m >= 32 ? 14 : 12;
		int spt = top_m >= 32 ? 11 : 10;
		draw_h_bar(&c, c.gy1, bot_m, title, icon_path, font_bold, font_reg,
		           tpt, 3, title_col, accent1, accent2, bot_m >= 22, true);
		if (top_m >= 18)
			draw_h_bar(&c, 0, top_m, subtitle, NULL, font_reg, font_bold,
			           spt, 2, sub_col, accent1, accent2, false, false);
		if (left_m >= 68 && right_m >= 68) {
			/* Balanced side accents centered clear of the 9px pinstripe */
			int clear_l = left_m - 9;
			int clear_r = right_m - 9;
			int isz = clear_l - 18;
			SDL_Surface *ico;
			if (isz > 56) isz = 56;
			ico = load_icon_scaled(icon_path, isz, isz);
			if (ico) {
				blit_surface_argb(&c, ico, clear_l / 2 - ico->w / 2, dst->h / 2 - ico->h / 2, 0.94f, true);
				SDL_FreeSurface(ico);
			}
			draw_pill_badge(&c, dst->w - clear_r / 2, dst->h / 2,
			                clear_r >= 84 ? 62 : 48, 22, badge, font_bold, font_reg, 10, accent2);
		}
		return;
	}

	/* 3. Wide vertical pillarboxes (>= 88px) */
	if (left_m >= 88 && right_m >= 88) {
		draw_wide_pillars(&c, left_m, right_m, title, subtitle, badge,
		                  icon_path, font_bold, font_reg, accent1, accent2);
		return;
	}

	/* 4. Narrow vertical pillarboxes (28px .. 87px) */
	if (left_m >= 28 && right_m >= 28) {
		draw_narrow_pillars(&c, left_m, right_m, title, subtitle, badge,
		                    icon_path, font_bold, font_reg, accent1, accent2);
		return;
	}

	/* 5. Ultra-narrow fallback: horizontal bar if top/bottom exist */
	if (bot_m >= 18) {
		draw_h_bar(&c, c.gy1, bot_m, title, NULL, font_bold, font_reg,
		           11, 2, title_col, accent1, accent2, false, true);
	}
}
