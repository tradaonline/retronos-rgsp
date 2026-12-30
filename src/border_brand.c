/* SPDX-License-Identifier: GPL-3.0-only */
/* Minimalist hardware bezel branding: realistic glowing power LED, dual
 * vertical signature stripes, and slanted silkscreen system wordmark.
 * See src/border_brand.h. */
#include "border_brand.h"

#include <SDL_ttf.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const struct {
	const char *tag;
	const char *title;
} WORDMARK_TABLE[] = {
	{ "GB",     "GAME BOY" },
	{ "GBC",    "GAME BOY COLOR" },
	{ "GBA",    "GAME BOY ADVANCE" },
	{ "GG",     "GAME GEAR" },
	{ "NGP",    "NEO GEO POCKET" },
	{ "NGPC",   "NEO GEO POCKET C." },
	{ "WS",     "WONDERSWAN" },
	{ "WSC",    "WONDERSWAN COLOR" },
	{ "LYNX",   "ATARI LYNX" },
	{ "PICO8",  "PICO-8" },
	{ "PKMINI", "POKEMON MINI" },
	{ "NES",    "NINTENDO NES" },
	{ "SFC",    "SUPER NINTENDO" },
	{ "MD",     "SEGA GENESIS" },
	{ "SEGACD", "SEGA CD" },
	{ "32X",    "SEGA 32X" },
	{ "SMS",    "MASTER SYSTEM" },
	{ "PCE",    "PC ENGINE" },
	{ "PS1",    "PLAYSTATION" },
	{ "N64",    "NINTENDO 64" },
	{ "SATURN", "SEGA SATURN" },
	{ "DC",     "DREAMCAST" },
	{ "ARCADE", "ARCADE" },
	{ "MAME",   "ARCADE MAME" },
	{ "NEOGEO", "NEO GEO" },
	{ "NEOCD",  "NEO GEO CD" },
	{ "NAOMI",  "SEGA NAOMI" },
	{ "AW",     "ATOMISWAVE" },
	{ "NDS",    "NINTENDO DS" },
	{ "PSP",    "PLAYSTATION P." },
	{ "3DO",    "3DO" },
	{ "A2600",  "ATARI 2600" },
	{ "A5200",  "ATARI 5200" },
	{ "A7800",  "ATARI 7800" },
	{ "VB",     "VIRTUAL BOY" },
	{ "TIC80",  "TIC-80" },
	{ "MSX2",   "MSX2" },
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

static void resolve_title(const char *tag, const char *sys_name, char *out, size_t n)
{
	size_t i;

	for (i = 0; tag && i < sizeof WORDMARK_TABLE / sizeof WORDMARK_TABLE[0]; i++) {
		if (!strcmp(tag, WORDMARK_TABLE[i].tag)) {
			snprintf(out, n, "%s", WORDMARK_TABLE[i].title);
			return;
		}
	}
	if (sys_name && sys_name[0]) copy_upper(sys_name, out, n);
	else if (tag && tag[0]) copy_upper(tag, out, n);
	else snprintf(out, n, "RETRONOS");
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

static SDL_Surface *trim_surface(SDL_Surface *src)
{
	int x0, y0, x1, y1, tw, th;
	SDL_Surface *out;
	SDL_Rect sr;

	if (!src) return NULL;
	if (!trim_alpha_bounds(src, &x0, &y0, &x1, &y1)) return NULL;
	tw = x1 - x0;
	th = y1 - y0;
	out = SDL_CreateRGBSurfaceWithFormat(0, tw, th, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!out) return NULL;
	SDL_FillRect(out, NULL, 0);
	sr = (SDL_Rect){ x0, y0, tw, th };
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(src, &sr, out, NULL);
	return out;
}

static TTF_Font *open_font_fallback(const char *primary, const char *fallback, int pt)
{
	TTF_Font *f = NULL;

	if (pt < 7) pt = 7;
	if (primary && primary[0]) f = TTF_OpenFont(primary, pt);
	if (!f && fallback && fallback[0]) f = TTF_OpenFont(fallback, pt);
	return f;
}

/* Render UTF-8 text with extra horizontal tracking (in pixels), optional per-glyph
 * color array (cycle or indexed), into an ARGB8888 surface. */
static SDL_Surface *render_tracked_run(TTF_Font *font, const char *text, int track,
                                       hf_rgb default_col, const hf_rgb *per_char, int n_per_char)
{
	const SDL_Color white = { 255, 255, 255, 255 };
	const unsigned char *p = (const unsigned char *)text;
	int total_w = 0, max_h = 0, count = 0, i, x;
	char glyphs[96][8];
	SDL_Surface *gsurf[96];
	SDL_Surface *out;

	if (!font || !text || !text[0]) return NULL;
	while (*p && count < 96) {
		int len = 1, k;
		SDL_Surface *raw;

		if ((*p & 0xE0) == 0xC0) len = 2;
		else if ((*p & 0xF0) == 0xE0) len = 3;
		else if ((*p & 0xF8) == 0xF0) len = 4;
		for (k = 0; k < len && p[k]; k++) glyphs[count][k] = (char)p[k];
		glyphs[count][k] = '\0';
		p += k;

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
			hf_rgb col = (per_char && n_per_char > 0) ? per_char[i % n_per_char] : default_col;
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

/* Bilinear horizontal shear for crisp italic hardware silkscreen look. */
static SDL_Surface *skew_surface(SDL_Surface *src, float slant)
{
	int extra, dw, x, y;
	SDL_Surface *dst;

	if (!src || fabsf(slant) < 0.001f) return src;
	extra = (int)ceilf(fabsf(slant) * (float)src->h) + 2;
	dw = src->w + extra;
	dst = SDL_CreateRGBSurfaceWithFormat(0, dw, src->h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst) return NULL;
	SDL_FillRect(dst, NULL, 0);

	for (y = 0; y < src->h; y++) {
		float shift = (float)(src->h - 1 - y) * slant;
		const Uint32 *sr = (const Uint32 *)((const Uint8 *)src->pixels + (size_t)y * (size_t)src->pitch);
		Uint32 *dr = (Uint32 *)((Uint8 *)dst->pixels + (size_t)y * (size_t)dst->pitch);
		for (x = 0; x < dw; x++) {
			float fx = (float)x - shift;
			int x0 = (int)floorf(fx);
			float tx = fx - (float)x0;
			int x1 = x0 + 1;
			float sr_ = 0, sg = 0, sb = 0, sa = 0;

			if (x0 >= 0 && x0 < src->w) {
				Uint32 p0 = sr[x0];
				float a0 = (float)((p0 >> 24) & 255) / 255.0f;
				float w0 = 1.0f - tx;
				sr_ += (float)((p0 >> 16) & 255) * a0 * w0;
				sg  += (float)((p0 >> 8) & 255) * a0 * w0;
				sb  += (float)(p0 & 255) * a0 * w0;
				sa  += a0 * w0;
			}
			if (x1 >= 0 && x1 < src->w) {
				Uint32 p1 = sr[x1];
				float a1 = (float)((p1 >> 24) & 255) / 255.0f;
				float w1 = tx;
				sr_ += (float)((p1 >> 16) & 255) * a1 * w1;
				sg  += (float)((p1 >> 8) & 255) * a1 * w1;
				sb  += (float)(p1 & 255) * a1 * w1;
				sa  += a1 * w1;
			}
			if (sa > 0.005f) {
				int a8 = (int)lroundf(sa * 255.0f);
				int r8 = (int)lroundf(sr_ / sa);
				int g8 = (int)lroundf(sg / sa);
				int b8 = (int)lroundf(sb / sa);
				if (a8 > 255) a8 = 255;
				if (r8 > 255) r8 = 255;
				if (g8 > 255) g8 = 255;
				if (b8 > 255) b8 = 255;
				dr[x] = ((Uint32)a8 << 24) | ((Uint32)r8 << 16) | ((Uint32)g8 << 8) | (Uint32)b8;
			}
		}
	}
	return dst;
}

static SDL_Surface *render_styled_part(const char *font_a, const char *font_b, int pt,
                                       const char *text, int track, float slant,
                                       hf_rgb col, const hf_rgb *per_char, int n_per_char)
{
	TTF_Font *f = open_font_fallback(font_a, font_b, pt);
	SDL_Surface *raw, *skewed, *trimmed;

	if (!f) return NULL;
	raw = render_tracked_run(f, text, track, col, per_char, n_per_char);
	TTF_CloseFont(f);
	if (!raw) return NULL;
	if (fabsf(slant) >= 0.001f) {
		skewed = skew_surface(raw, slant);
		SDL_FreeSurface(raw);
		if (!skewed) return NULL;
	} else {
		skewed = raw;
	}
	trimmed = trim_surface(skewed);
	SDL_FreeSurface(skewed);
	return trimmed;
}

static SDL_Surface *join_parts_h(SDL_Surface *a, SDL_Surface *b, int gap)
{
	int h, w;
	SDL_Surface *out;
	SDL_Rect da, db;

	if (!a) return b;
	if (!b) return a;
	h = a->h > b->h ? a->h : b->h;
	w = a->w + gap + b->w;
	out = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!out) { SDL_FreeSurface(a); SDL_FreeSurface(b); return NULL; }
	SDL_FillRect(out, NULL, 0);
	SDL_SetSurfaceBlendMode(a, SDL_BLENDMODE_NONE);
	SDL_SetSurfaceBlendMode(b, SDL_BLENDMODE_NONE);
	/* Align bottoms so stylized wordmarks sit on one clean baseline */
	da = (SDL_Rect){ 0, h - a->h, a->w, a->h };
	db = (SDL_Rect){ a->w + gap, h - b->h, b->w, b->h };
	SDL_BlitSurface(a, NULL, out, &da);
	SDL_BlitSurface(b, NULL, out, &db);
	SDL_FreeSurface(a);
	SDL_FreeSurface(b);
	return out;
}

/* Build factory-authentic silkscreen wordmark for `tag`. */
static SDL_Surface *render_wordmark(const char *tag, const char *sys_name,
                                    const char *font_bold, const char *font_reg,
                                    int pt)
{
	const hf_rgb silver = { 188, 192, 200 };
	const hf_rgb soft_silver = { 166, 170, 178 };
	static const hf_rgb COLOR_LETTERS[5] = {
		{ 212, 86, 108 },  /* C - coral red */
		{ 148, 118, 224 }, /* O - purple */
		{ 102, 204, 106 }, /* L - green */
		{ 228, 194, 74 },  /* O - gold */
		{ 78, 188, 224 },  /* R - cyan */
	};
	int gap = pt >= 20 ? 8 : pt >= 14 ? 6 : 4;

	if (tag && !strcmp(tag, "GBC")) {
		SDL_Surface *a = render_styled_part(font_bold, font_reg, pt, "GAME BOY", -1, 0.22f, silver, NULL, 0);
		SDL_Surface *b = render_styled_part(font_bold, font_reg, pt, "COLOR", 0, 0.22f, silver, COLOR_LETTERS, 5);
		return join_parts_h(a, b, gap);
	}
	if (tag && !strcmp(tag, "GBA")) {
		SDL_Surface *a = render_styled_part(font_bold, font_reg, pt, "GAME BOY", -1, 0.22f, silver, NULL, 0);
		int apt = (int)lroundf((float)pt * 0.80f);
		SDL_Surface *b = render_styled_part(font_reg, font_bold, apt, "ADVANCE", 1, 0.0f, soft_silver, NULL, 0);
		return join_parts_h(a, b, gap + 1);
	}
	if (tag && !strcmp(tag, "WSC")) {
		SDL_Surface *a = render_styled_part(font_bold, font_reg, pt, "WONDERSWAN", -1, 0.20f, silver, NULL, 0);
		SDL_Surface *b = render_styled_part(font_bold, font_reg, pt, "COLOR", 0, 0.20f, silver, COLOR_LETTERS, 5);
		return join_parts_h(a, b, gap);
	}
	{
		char title[64];
		resolve_title(tag, sys_name, title, sizeof title);
		return render_styled_part(font_bold, font_reg, pt, title, 0, 0.22f, silver, NULL, 0);
	}
}

/* Rotate ARGB8888 surface 90 deg CW (reads top -> bottom, matching reference Image 1). */
static SDL_Surface *rotate_90_cw(SDL_Surface *src)
{
	SDL_Surface *dst;
	int x, y;

	if (!src) return NULL;
	dst = SDL_CreateRGBSurfaceWithFormat(0, src->h, src->w, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst) return NULL;
	for (y = 0; y < src->h; y++) {
		const Uint32 *sr = (const Uint32 *)((const Uint8 *)src->pixels + (size_t)y * (size_t)src->pitch);
		for (x = 0; x < src->w; x++) {
			Uint32 *dr = (Uint32 *)((Uint8 *)dst->pixels + (size_t)x * (size_t)dst->pitch);
			dr[src->h - 1 - y] = sr[x];
		}
	}
	return dst;
}

static void blit_surface_argb(const clip_ctx *c, SDL_Surface *s, int dx, int dy, float opacity)
{
	int sx, sy;

	if (!s) return;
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

/* Realistic 4-layer illuminated hardware power LED (atmospheric halo, dark
 * circular socket ring, radial glowing dome, bright near-white specular core). */
static void draw_power_led(const clip_ctx *c, int cx, int cy, hf_rgb col,
                           float r_led, float r_halo)
{
	const hf_rgb socket = { 8, 8, 10 };
	const hf_rgb core = {
		(uint8_t)(col.r + (255 - col.r) * 0.85f),
		(uint8_t)(col.g + (255 - col.g) * 0.85f),
		(uint8_t)(col.b + (255 - col.b) * 0.85f),
	};
	const float r_ring = r_led + 1.8f;
	const int pad = (int)ceilf(r_halo) + 1;
	int x, y;

	for (y = cy - pad; y <= cy + pad; y++) {
		for (x = cx - pad; x <= cx + pad; x++) {
			float dx = (float)x + 0.5f - (float)cx;
			float dy = (float)y + 0.5f - (float)cy;
			float d = sqrtf(dx * dx + dy * dy);

			/* 1. Soft Gaussian atmospheric halo */
			if (d < r_halo) {
				float u = d / r_halo;
				float g = expf(-u * u * 3.8f) * (1.0f - u);
				put_px_a(c, x, y, col, g * 0.50f);
			}
			/* 2. Dark circular socket bezel ring */
			if (d <= r_ring && d >= r_led - 0.5f) {
				float cov = r_ring - d;
				if (cov > 1.0f) cov = 1.0f;
				if (cov > 0.0f) put_px_a(c, x, y, socket, cov * 0.82f);
			}
			/* 3. Glowing colored LED dome */
			if (d < r_led + 0.5f) {
				float cov = r_led + 0.5f - d;
				float u = d / r_led;
				hf_rgb dome;
				if (cov > 1.0f) cov = 1.0f;
				if (u > 1.0f) u = 1.0f;
				dome.r = (uint8_t)lroundf(col.r * (0.65f + 0.35f * (1.0f - u)));
				dome.g = (uint8_t)lroundf(col.g * (0.65f + 0.35f * (1.0f - u)));
				dome.b = (uint8_t)lroundf(col.b * (0.65f + 0.35f * (1.0f - u)));
				put_px_a(c, x, y, dome, cov * 0.96f);
			}
			/* 4. Tiny bright near-white specular core offset slightly up-left */
			{
				float hx = dx + 0.45f;
				float hy = dy + 0.45f;
				float dh = sqrtf(hx * hx + hy * hy);
				float r_core = r_led * 0.52f;
				if (dh < r_core) {
					float t = 1.0f - dh / r_core;
					put_px_a(c, x, y, core, t * t * 0.98f);
				}
			}
		}
	}
}

void border_brand_surface(SDL_Surface *dst,
                          const char *tag, const char *sys_name,
                          const char *font_bold, const char *font_reg,
                          hf_rgb accent1, hf_rgb accent2,
                          hf_rgb led, bool battery_label,
                          int gx, int gy, int gw, int gh)
{
	clip_ctx c;
	int left_m, right_m, top_m, bot_m;
	const hf_rgb lbl_col = { 166, 170, 178 };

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

	/* Layout A: Left/Right Pillarboxes (Image 1 style) */
	if (left_m >= 32 && right_m >= 32 && bot_m < 24) {
		const int h = dst->h;
		const int w = dst->w;
		/* On wide pillars (>= 110px), hug tastefully near the screen bezel just
		 * like Image 1; on narrower pillars, center cleanly in the margin. */
		int lcx = left_m >= 110 ? (gx - (int)(fminf(fmaxf(left_m * 0.34f, 44.0f), 78.0f)))
		                        : (gx / 2);
		int rcx = right_m >= 110 ? (c.gx1 + (int)(fminf(fmaxf(right_m * 0.24f, 30.0f), 50.0f)))
		                         : (c.gx1 + right_m / 2);
		int led_y = (int)lroundf((float)h * 0.29f);
		float r_led = left_m >= 110 ? 6.2f : left_m >= 52 ? 4.6f : 3.6f;
		float r_halo = left_m >= 110 ? 48.0f : left_m >= 52 ? 26.0f : 18.0f;
		int wpt = right_m >= 110 ? 28 : right_m >= 52 ? 18 : 14;
		int lpt = left_m >= 110 ? 12 : left_m >= 68 ? 10 : 8;
		int ltrack = left_m >= 68 ? 1 : 0;
		SDL_Surface *wh, *wv, *bl;

		if (lcx < 12) lcx = 12;
		if (rcx > w - 12) rcx = w - 12;

		/* Left pillar: realistic glowing power LED + tiny BATTERY/POWER caption */
		draw_power_led(&c, lcx, led_y, led, r_led, r_halo);
		if (left_m >= 48) {
			bl = render_styled_part(font_reg, font_bold, lpt,
			                        battery_label ? "BATTERY" : "POWER",
			                        ltrack, 0.0f, lbl_col, NULL, 0);
			if (bl) {
				int by = led_y + (int)ceilf(r_led) + (left_m >= 110 ? 14 : 9);
				blit_surface_argb(&c, bl, lcx - bl->w / 2, by, 0.88f);
				SDL_FreeSurface(bl);
			}
		}

		/* Right pillar: 90 deg CW slanted wordmark + dual continuous vertical
		 * signature stripes running straight down from y = 0 above the logo. */
		wh = render_wordmark(tag, sys_name, font_bold, font_reg, wpt);
		if (wh && wh->w > (int)((float)h * 0.62f)) {
			/* Keep long console names comfortably inside the frame height */
			int fit_pt = wpt - 2;
			while (fit_pt >= 10 && wh && wh->w > (int)((float)h * 0.62f)) {
				SDL_FreeSurface(wh);
				wh = render_wordmark(tag, sys_name, font_bold, font_reg, fit_pt);
				fit_pt--;
			}
		}
		wv = rotate_90_cw(wh);
		if (wh) SDL_FreeSurface(wh);
		if (wv) {
			int wy = (int)lroundf((float)h * 0.34f);
			int max_wy = h - wv->h - 24;
			int min_wy = (int)lroundf((float)h * 0.22f);
			if (wy > max_wy) wy = max_wy;
			if (wy < min_wy) wy = min_wy;
			if (wy < 18) wy = 18;

			/* Dual thin vertical signature stripes: y = 0 -> wy - 10 */
			{
				int stripe_end = wy - 10;
				int sw = right_m >= 110 ? 3 : 2;
				int sgap = right_m >= 110 ? 3 : 2;
				int sx1 = rcx - sw - sgap / 2;
				int sx2 = sx1 + sw + sgap;
				int sy, dx;
				for (sy = 0; sy < stripe_end; sy++) {
					for (dx = 0; dx < sw; dx++) {
						put_px_a(&c, sx1 + dx, sy, accent1, 0.94f);
						put_px_a(&c, sx2 + dx, sy, accent2, 0.94f);
					}
				}
			}
			blit_surface_argb(&c, wv, rcx - wv->w / 2, wy, 0.92f);
			SDL_FreeSurface(wv);
		}
		return;
	}

	/* Layout B: Top-Docked Horizontal Chin (Image 2 style, e.g. GBA 640x427+0+0) */
	if (bot_m >= 28 && left_m < 32) {
		int clear_y = c.gy1 + 6;
		int clear_h = dst->h - clear_y;
		int wpt = (int)lroundf((float)clear_h * 0.50f);
		SDL_Surface *wh;

		if (wpt < 12) wpt = 12;
		if (wpt > 32) wpt = 32;
		wh = render_wordmark(tag, sys_name, font_bold, font_reg, wpt);
		if (wh && (wh->h > clear_h - 10 || wh->w > dst->w - 48)) {
			int fit_pt = wpt - 1;
			while (fit_pt >= 10 && wh && (wh->h > clear_h - 10 || wh->w > dst->w - 48)) {
				SDL_FreeSurface(wh);
				wh = render_wordmark(tag, sys_name, font_bold, font_reg, fit_pt);
				fit_pt--;
			}
		}
		if (wh) {
			int cy = clear_y + clear_h / 2;
			blit_surface_argb(&c, wh, (dst->w - wh->w) / 2, cy - wh->h / 2, 0.90f);
			SDL_FreeSurface(wh);
		}
		return;
	}

	/* Layout C: 4-Sided Integer Margin (Image 3 style, e.g. GBA 2x 480x320) */
	if (left_m >= 32 && right_m >= 32 && bot_m >= 24) {
		int clear_y = c.gy1 + 4;
		int clear_h = dst->h - clear_y;
		int wpt = (int)lroundf((float)clear_h * 0.36f);
		SDL_Surface *wh;

		if (wpt < 11) wpt = 11;
		if (wpt > 22) wpt = 22;
		wh = render_wordmark(tag, sys_name, font_bold, font_reg, wpt);
		if (wh && (wh->h > clear_h - 8 || wh->w > gw + 24)) {
			int fit_pt = wpt - 1;
			while (fit_pt >= 9 && wh && (wh->h > clear_h - 8 || wh->w > gw + 24)) {
				SDL_FreeSurface(wh);
				wh = render_wordmark(tag, sys_name, font_bold, font_reg, fit_pt);
				fit_pt--;
			}
		}
		if (wh) {
			int cy = clear_y + clear_h / 2;
			blit_surface_argb(&c, wh, (dst->w - wh->w) / 2, cy - wh->h / 2, 0.90f);
			SDL_FreeSurface(wh);
		}

		/* Subtle power LED: upper-right for GBA (exact match to Image 3),
		 * upper-left with tiny caption for classic handhelds/consoles. */
		if (tag && !strcmp(tag, "GBA")) {
			int lx = c.gx1 + right_m / 2;
			int ly = top_m >= 40 ? (gy + 22) : (dst->h / 5);
			draw_power_led(&c, lx, ly, led, 4.4f, 26.0f);
		} else {
			int lx = left_m / 2;
			int ly = gy + (int)lroundf((float)gh * 0.25f);
			draw_power_led(&c, lx, ly, led, 4.2f, 24.0f);
			if (left_m >= 52) {
				SDL_Surface *bl = render_styled_part(font_reg, font_bold, 9,
				                                     battery_label ? "BATTERY" : "POWER",
				                                     1, 0.0f, lbl_col, NULL, 0);
				if (bl) {
					blit_surface_argb(&c, bl, lx - bl->w / 2, ly + 11, 0.84f);
					SDL_FreeSurface(bl);
				}
			}
		}
		return;
	}

	/* Ultra-compact bottom-only bar fallback */
	if (bot_m >= 18) {
		SDL_Surface *wh = render_wordmark(tag, sys_name, font_bold, font_reg, 12);
		if (wh) {
			int cy = c.gy1 + bot_m / 2;
			blit_surface_argb(&c, wh, (dst->w - wh->w) / 2, cy - wh->h / 2, 0.88f);
			SDL_FreeSurface(wh);
		}
	}
}
