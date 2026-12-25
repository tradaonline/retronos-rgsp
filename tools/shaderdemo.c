/* SPDX-License-Identifier: GPL-3.0-only */
/* The Shader list's demonstration (DESIGN.md 11.3, a choice with a picture):
 * a game-like scene of its own (Zyper on a ledge, a bone, a score, a night
 * sky; no game's art), in the launcher's colors and with Zyper as the
 * launcher draws him (his cells, src/zyper.h: Try It's hero and his head),
 * drawn here at a console's 256x224, through
 * each of Diatom's filters as the handheld draws it, and the top left of it
 * kept at the handheld's own pixels, one image a filter and, for an old
 * screen, a Strength step. CRT Curved's is its whole screen instead, its
 * curve made larger so it reads that small (curved_small). LCD No
 * Backlight's, which only the Game Boy's three offer, is a Game Boy Color's
 * 160x144 scene of the same things on white (draw_handheld), at the square
 * pixels Original Shape draws it with: white is what it changes. Each filter is
 * Diatom's GLSL (diatom/port/gles_shaders.h) in C, line for line: the same
 * numbers in the same order, in float as the GPU's highp is.
 *
 *     build-native/shaderdemo OUT_DIR
 *
 * writes OUT_DIR/<panel>/<filter>.png (at 100%) and <filter>-<strength>.png
 * (10 to 90): a panel's pictures, which src/shaderdemo.c reads by the
 * panel's size (dmode_surface).
 *
 *     build-native/shaderdemo --rgb565 OUT_DIR
 *
 * is for setting them beside a device's (tools/shaderdemo-device.sh): the
 * scene as a core hands it over, in RGB565 (OUT_DIR/scene.rgb565, the stub
 * core's STUBCORE_IMAGE), and what each filter makes of that, the whole
 * 640x480 panel at 100% and 50% (OUT_DIR/<filter>[-50].png).
 *
 *     build-native/shaderdemo --image SCENE.ppm FILTER STRENGTH W H OUT.ppm
 *
 * is any picture up to 256x224 (a binary PPM) through one filter, drawn at
 * W x H: what Diatom's GLSL makes of it, for setting beside what a GPU drew
 * (tools/p8fx-gl-check.py, your PICO-8's shader). */
#include <SDL.h>
#include <SDL_image.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "zyper.h"   /* Zyper's cells, the launcher's own */

/* A 256x224 console's picture, as NES, Super NES and Mega Drive games draw,
 * shown 4:3 as Original Shape shows it: a scale no panel divides evenly,
 * where Off's pixels come out of two sizes and Sharp-Shimmerless's do not */
#define SW 256
#define SH 224

static unsigned char scene[SH][SW][3];
/* The scene's size: SW x SH, or the handheld's, smaller (draw_handheld) */
static int g_sw = SW, g_sh = SH;

/* ---- the scene: a night sky, a score, Zyper on a ledge, a bone, hills ------- */

/* The launcher's colors (tools/designdef.py: the themes' tokens and the ten
 * accents), and the night of ZyperOS's pixel art; Zyper's are his own
 * (zy_rgb, src/zyper.h) */
#define INK      0x111310u   /* ink */
#define OUTLINE  0x2b2d2cu   /* the cell round Zyper (ZY_OUT) */
#define DIM      0x5a5d5au   /* text-dim */
#define CREAM    0xf5f4eeu   /* surface */
#define GROUND   0xe6e4dau   /* ground */
#define RAISED   0xd9d7ccu   /* raised */
#define EDGE     0xc9c7bcu   /* edge */
#define STONE_LO 0xa9a79cu   /* edge, in shade */
#define LIME     0xbef23cu   /* accent */
#define LIME_INK 0x476b00u   /* accent-ink */
#define GOLD     0xf2d27au   /* light, Salt & Pepper's */
#define GREEN    0x5ee08au   /* the green accent */
#define YELLOW   0xffd84du   /* the yellow accent */

static void put(int x, int y, unsigned rgb)
{
	if (x < 0 || y < 0 || x >= g_sw || y >= g_sh) return;
	scene[y][x][0] = (unsigned char)(rgb >> 16);
	scene[y][x][1] = (unsigned char)(rgb >> 8);
	scene[y][x][2] = (unsigned char)rgb;
}

/* The 4x4 ordered dither's threshold at (x, y), 0 to 15 */
static int bayer(int x, int y)
{
	static const int B[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

	return B[(y & 3) * 4 + (x & 3)];
}

/* A 3x5 font for the score's letters and digits */
static const char *GLYPH(char c)
{
	switch (c) {
	case '0': return "111101101101111";
	case '1': return "010110010010111";
	case '2': return "111001111100111";
	case '3': return "111001111001111";
	case '4': return "101101111001001";
	case '5': return "111100111001111";
	case '6': return "111100111101111";
	case '7': return "111001001010010";
	case '8': return "111101111101111";
	case '9': return "111101111001111";
	case 'x': return "000101010101000";
	case 'S': return "111100111001111";
	case 'C': return "111100100100111";
	case 'O': return "111101101101111";
	case 'R': return "110101110101101";
	case 'E': return "111100110100111";
	default:  return "000000000000000";
	}
}

static void text(int x, int y, const char *s, unsigned rgb, unsigned shadow)
{
	for (; *s; s++, x += 4) {
		const char *g = GLYPH(*s);

		for (int j = 0; j < 5; j++)
			for (int i = 0; i < 3; i++)
				if (g[j * 3 + i] == '1') {
					put(x + i + 1, y + j + 1, shadow);
					put(x + i, y + j, rgb);
				}
	}
}

/* Cells of Zyper's (src/zyper.h), a scene pixel a cell */
static void zyper_cells(const uint8_t *c, int w, int h, int stride, int x, int y)
{
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++)
			if (c[j * stride + i] != ZY_NONE) put(x + i, y + j, zy_rgb[c[j * stride + i]]);
}

/* Zyper whole, from the side, as Try It draws him (zy_body): standing,
 * his tongue out, the cell round him; his feet on row `ground` */
static void zyper_hero(int x, int ground)
{
	static uint8_t c[ZY_BODY_ROWS][ZY_BODY_COLS];
	const zy_body_pose p = { .gait = ZY_BODY_STAND, .squash = 1.0f, .pant = 1.0f };

	memset(c, 0, sizeof c);
	zy_body(&p, 0, c);
	zy_outline(&c[0][0], ZY_BODY_COLS, ZY_BODY_ROWS, ZY_BODY_COLS);
	/* His feet are on row ZY_BODY_ROWS - 2, the cell round them under */
	zyper_cells(&c[0][0], ZY_BODY_COLS, ZY_BODY_ROWS, ZY_BODY_COLS, x, ground - (ZY_BODY_ROWS - 2));
}

/* His head from the front, n cells across his frame (zy_head), at rest:
 * the lives' mark beside a score. (x, y) is its box's top left. */
static void zyper_head(int n, int x, int y)
{
	static zy_frame f;
	const zy_look o = zy_rest();

	if (zy_head(n, &o, &f)) zyper_cells(&f.c[0][0], f.w, f.h, ZY_MAX, x, y);
}

/* A bone, 12 x 6 and the cell round it, as Zyper's: its knobs, its bar,
 * a shade under */
static void bone(int x, int y, unsigned light, unsigned shade, unsigned line)
{
	static const char *B[8] = {
		".oo......oo.",
		"oLLo....oLLo",
		"oLLLooooLLLo",
		".oLLLLLLLLo.",
		".oLSSSSSSLo.",
		"oLSSooooSSLo",
		"oSSo....oSSo",
		".oo......oo.",
	};

	for (int j = 0; j < 8; j++)
		for (int i = 0; i < 12; i++)
			switch (B[j][i]) {
			case 'L': put(x + i, y + j, light); break;
			case 'S': put(x + i, y + j, shade); break;
			case 'o': put(x + i, y + j, line); break;
			default: break;
			}
}

/* A star: a dot, or a twinkle with four arms of `arm` */
static void star(int x, int y, int arms, unsigned core, unsigned arm)
{
	put(x, y, core);
	for (int k = 1; k <= arms; k++) {
		put(x - k, y, arm);
		put(x + k, y, arm);
		put(x, y - k, arm);
		put(x, y + k, arm);
	}
}

/* A coin, 6 x 8: its rim and its shine */
static void coin(int x, int y)
{
	static const char *C[8] = { ".oooo.", "oYYYYo", "oYWYDo", "oYWYDo", "oYWYDo", "oYYYDo", "oDDDDo", ".oooo." };

	for (int j = 0; j < 8; j++)
		for (int i = 0; i < 6; i++)
			switch (C[j][i]) {
			case 'Y': put(x + i, y + j, YELLOW); break;
			case 'W': put(x + i, y + j, CREAM); break;
			case 'D': put(x + i, y + j, 0xc79a1eu); break;
			case 'o': put(x + i, y + j, OUTLINE); break;
			default: break;
			}
}

/* Pale stone blocks, 12 x 7, every other row moved half a block: a joint
 * line, a light top edge, a shade at the bottom */
static unsigned stone(int x, int y)
{
	const int row = y / 7, u = (x + (row & 1) * 6) % 12, v = y % 7;

	if (v == 6 || u == 11) return DIM;
	if (v == 0 || u == 0) return GROUND;
	if (v == 5 || u == 10) return STONE_LO;
	return (u * 7 + row * 5) % 13 == 0 ? EDGE : RAISED;
}

/* A grass edge: tufts on its first row, the lime, its dark line */
static unsigned grass(int x, int dy)
{
	if (dy == 0) return x % 5 == 2 || x % 7 == 4 ? LIME : 0;
	if (dy < 3) return LIME;
	if (dy == 3) return LIME_INK;
	return 0;
}

static void draw_scene(void)
{
	g_sw = SW;
	g_sh = SH;
	/* The night in bands, deep to a violet glow over the hills, each band
	 * dithered into the next over its last rows, as a console's palette
	 * steps */
	static const unsigned SKY[] = { 0x13151cu, 0x181b26u, 0x1e2233u, 0x262b42u, 0x2f3452u,
	                                0x3a3c62u, 0x4a4470u, 0x5b4c7au };
	const int nsky = (int)(sizeof SKY / sizeof SKY[0]), band = 20;
	for (int y = 0; y < SH; y++)
		for (int x = 0; x < SW; x++) {
			int b = y / band, in = y % band;

			if (b >= nsky - 1) { put(x, y, SKY[nsky - 1]); continue; }
			/* the band's last four rows: a quarter, half, three quarters */
			if (in >= band - 4 && bayer(x, y) < (in - (band - 4) + 1) * 4 - 1) b++;
			put(x, y, SKY[b]);
		}
	/* The moon, a crescent lit from below right, and the stars */
	for (int y = -14; y <= 14; y++)
		for (int x = -14; x <= 14; x++) {
			const int d = x * x + y * y, e = (x + 4) * (x + 4) + (y + 6) * (y + 6);

			if (d <= 144 && e > 110) put(210 + x, 30 + y, d <= 60 && y > -8 ? CREAM : GOLD);
		}
	static const int STAR[][3] = { { 66, 13, 1 }, { 9, 24, 0 }, { 38, 17, 0 }, { 71, 44, 0 }, { 104, 10, 1 },
	                               { 128, 30, 0 }, { 162, 14, 0 }, { 180, 52, 1 }, { 244, 64, 0 },
	                               { 236, 12, 0 }, { 92, 58, 0 }, { 150, 70, 0 } };
	for (size_t k = 0; k < sizeof STAR / sizeof STAR[0]; k++)
		star(STAR[k][0], STAR[k][1], STAR[k][2], CREAM, 0x8d93b8u);
	/* A cloud past the moon: three puffs on a flat foot, lit from above */
	static const int PUFF[][3] = { { 10, 9, 6 }, { 21, 6, 8 }, { 32, 9, 6 }, { 40, 11, 4 } };
	for (int y = 0; y < 15; y++)
		for (int x = 0; x < 46; x++) {
			bool in = false;

			for (size_t k = 0; k < sizeof PUFF / sizeof PUFF[0]; k++) {
				const int dx = x - PUFF[k][0], dy = y - PUFF[k][1];

				in |= dx * dx + dy * dy <= PUFF[k][2] * PUFF[k][2];
			}
			if (in) put(124 + x, 34 + y, y < 6 ? 0x9da3c6u : y < 11 ? 0x6b72a0u : 0x4d5380u);
		}
	/* Far hills, a darker violet */
	for (int x = 0; x < SW; x++) {
		const int far = 132 + (int)lroundf(9.0f * sinf((float)x * 0.045f) + 4.0f * sinf((float)x * 0.13f));

		for (int y = far; y < SH; y++) put(x, y, y == far ? 0x4a4470u : 0x342f55u);
	}
	/* A floating ledge over the hills, coins over it */
	for (int y = 96; y < 110; y++)
		for (int x = 156; x < 204; x++) {
			const unsigned g = grass(x, y - 96);

			if (g) put(x, y, g);
			else if (y >= 100) put(x, y, stone(x, y - 100));
		}
	for (int k = 0; k < 4; k++) coin(160 + k * 11, 82);
	/* The score, top left; the lives, top right */
	text(4, 4, "SCORE", LIME, INK);
	text(28, 4, "4200", CREAM, INK);
	zyper_head(9, 227, 2);
	text(240, 5, "x3", CREAM, INK);
	/* The ledge he stands on: a grass edge over pale stone, down to the
	 * bottom */
	for (int y = 51; y < SH; y++)
		for (int x = 0; x < 64; x++) {
			const unsigned g = grass(x, y - 51);

			if (g) put(x, y, g);
			else if (y >= 55) put(x, y, x == 63 ? DIM : stone(x, y - 55));
		}
	/* The near hills, green and rolling, in front of the ledge's foot */
	for (int x = 0; x < SW; x++) {
		const int top = 168 - (x - 64) / 5 + (int)lroundf(7.0f * sinf((float)x * 0.06f));

		for (int y = top; y < SH; y++) {
			const int dy = y - top;
			unsigned c = dy < 2 ? GREEN : dy == 2 ? 0x2f9e62u : 0x1f7a4cu;

			/* the green's dark below, dithered in */
			if (dy > 6 && bayer(x, y) < (dy - 6) / 2) c = 0x175c3au;
			put(x, y, c);
		}
	}
	/* Zyper on it, a bone floating past the edge, its twinkle */
	zyper_hero(-7, 52);
	bone(47, 26, CREAM, EDGE, OUTLINE);
	star(62, 22, 1, CREAM, LIME);
}

/* A Game Boy Color's 160x144: the same things on the white most of its
 * games stood on, in a handheld's light palette, so the close-up has white,
 * light colours and dark ones side by side. ZyperOS's own drawing. */
#define HW 160
#define HH 144

static void draw_handheld(void)
{
	g_sw = HW;
	g_sh = HH;
	for (int y = 0; y < HH; y++)
		for (int x = 0; x < HW; x++) put(x, y, 0xffffff);
	/* A pale cloud past the score */
	for (int y = 0; y < 12; y++)
		for (int x = 0; x < 30; x++) {
			int dx = x - 15, dy = y - 7;

			if (dx * dx / 4 + dy * dy * 2 < 60)
				put(64 + x, 4 + y, y > 8 ? 0xc8dcf5u : 0xe4eefbu);
		}
	/* Far hills, a light green, under the ledge's level */
	for (int x = 0; x < HW; x++) {
		int top = 40 + (int)lroundf(3.0f * sinf((float)x * 0.11f));

		for (int y = top; y < HH; y++) put(x, y, y == top ? 0x9ad86au : 0xd6f2b0u);
	}
	text(3, 2, "SCORE", INK, EDGE);
	text(26, 2, "4200", INK, EDGE);
	/* A ledge: a grass edge, then pale stone */
	for (int y = 34; y < HH; y++)
		for (int x = 0; x < 48; x++) {
			const unsigned g = grass(x, y - 34);

			if (g) put(x, y, g);
			else if (y >= 38) put(x, y, x == 47 ? DIM : stone(x, y - 38));
		}
	zyper_hero(-9, 35);
	bone(43, 12, CREAM, EDGE, OUTLINE);
}

/* The handheld's scene as a Game Boy draws it: the nearest of its four greys */
static void four_greys(void)
{
	for (int y = 0; y < HH; y++)
		for (int x = 0; x < HW; x++) {
			unsigned char *c = scene[y][x];
			const int l = (c[0] * 299 + c[1] * 587 + c[2] * 114) / 1000;
			const int v = (l * 3 + 127) / 255 * 85;

			put(x, y, (unsigned)(v << 16 | v << 8 | v));
		}
}

/* ---- GLSL in C ---------------------------------------------------------------- */

typedef struct { float x, y; } v2;
typedef struct { float r, g, b; } v3;

static float stepf(float edge, float x) { return x < edge ? 0.0f : 1.0f; }
static float mixf(float a, float b, float t) { return a * (1.0f - t) + b * t; }
static float fractf(float x) { return x - floorf(x); }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

/* texture(): LINEAR, clamped to the edge, at uv in texels / size */
static v3 texture(float u, float v)
{
	float x = u * (float)g_sw - 0.5f, y = v * (float)g_sh - 0.5f;
	int x0 = (int)floorf(x), y0 = (int)floorf(y);
	float fx = x - (float)x0, fy = y - (float)y0;
	v3 c = { 0, 0, 0 };

	for (int j = 0; j < 2; j++)
		for (int i = 0; i < 2; i++) {
			int xi = x0 + i < 0 ? 0 : x0 + i >= g_sw ? g_sw - 1 : x0 + i;
			int yi = y0 + j < 0 ? 0 : y0 + j >= g_sh ? g_sh - 1 : y0 + j;
			float w = (i ? fx : 1.0f - fx) * (j ? fy : 1.0f - fy);

			c.r += w * scene[yi][xi][0] / 255.0f;
			c.g += w * scene[yi][xi][1] / 255.0f;
			c.b += w * scene[yi][xi][2] / 255.0f;
		}
	return c;
}

typedef enum { F_NEAREST, F_SHIMMERLESS, F_CRT, F_CRT_CURVED, F_SCANLINES, F_LCD, F_LCD_UNLIT,
               F_DMG, F_POCKET, F_LIGHT, F_FROST, F_GBC, F_GBA, F_COUNT } filt;

/* CRT Curved's curve, the game's at 1 and 0 (its corner at quad.y): larger
 * only for the Shader list's picture of it (curved_small) */
static float g_warp = 1.0f, g_corner = 0.0f;
static const char *NAME[F_COUNT] = { "nearest", "shimmerless", "crt", "crt-curved", "scanlines", "lcd",
                                     "lcd-unlit", "dmg", "pocket", "light", "frost", "gbc", "gba" };
/* LCD No Backlight's backing, the colour white becomes, and its shadow
 * (UNLIT_BACKING) */
static const v3 BACKING = { 0.78f, 0.80f, 0.71f };
static const float SHADOW = 0.4f, SHADE = 0.35f;

/* The Game Boy family's own screens (res/shaders/dots.glsl and colors.glsl) */
static const struct { float panel[3], ink[3], dots[4], glass[3]; } DOTS_LOOK[] = {
	{ { 0.631373f, 0.631373f, 0.0f }, { 0.0f, 0.352941f, 0.666667f },
	  { 1.153846f, 0.05f, 0.38f, 0.2835f }, { 0.7f, 0.85f, 0.63f } },
	{ { 0.65098f, 0.67451f, 0.517647f }, { 0.070588f, 0.098039f, 0.133333f },
	  { 0.857143f, 0.03f, 0.38f, 0.324f }, { 0.8f, 0.9f, 0.76f } },
	{ { 0.0f, 0.796078f, 0.564706f }, { 0.0f, 0.396078f, 0.313725f },
	  { 0.857143f, 0.03f, 0.38f, 0.324f }, { 0.8f, 0.9f, 0.76f } },
	{ { 0.756863f, 0.760784f, 0.831373f }, { 0.058f, 0.06f, 0.098f },
	  { 1.0f, 0.0f, 0.45f, 0.155f }, { 0.0f, 0.0f, 0.0f } },
};
static const struct { float ramp[32], response[9], white[3], black[3], least[3], paper[3], gap[2], grain; } COLORS_LOOK[] = {
	{ { 0.0f, 0.002348f, 0.006913f, 0.017874f, 0.032976f, 0.053804f, 0.093036f, 0.141365f, 0.178441f, 0.222873f, 0.263868f, 0.316267f, 0.341876f, 0.377409f, 0.405091f, 0.433653f, 0.483199f, 0.535155f, 0.578444f, 0.623253f, 0.657854f, 0.687337f, 0.717405f, 0.748061f, 0.779299f, 0.817553f, 0.84352f, 0.8765f, 0.937319f, 0.978899f, 0.992944f, 1.0f },
	  { 0.641388f, 0.056941f, 0.087286f, 0.109077f, 0.463082f, 0.074418f, -0.051182f, 0.172693f, 0.505052f },
	  { 0.704283f, 0.697716f, 0.671757f }, { 0.005f, 0.005f, 0.005f }, { 0.0f, 0.0f, 0.0f },
	  { 0.704283f, 0.697716f, 0.671757f }, { 0.6f, 0.85f }, 0.03f },
	{ { 0.0f, 0.000057f, 0.000262f, 0.000805f, 0.001963f, 0.006041f, 0.013473f, 0.027755f, 0.044553f, 0.060032f, 0.082414f, 0.106156f, 0.133209f, 0.154152f, 0.176774f, 0.20471f, 0.230998f, 0.259027f, 0.288816f, 0.320382f, 0.358654f, 0.399293f, 0.442323f, 0.487765f, 0.541798f, 0.598942f, 0.659224f, 0.708298f, 0.789314f, 0.875138f, 0.948965f, 1.0f },
	  { 0.198242f, 0.009492f, 0.024496f, 0.011923f, 0.178481f, 0.020612f, -0.0258f, 0.043446f, 0.204684f },
	  { 0.213011f, 0.266982f, 0.288944f }, { 0.006208f, 0.007399f, 0.008751f },
	  { 0.006208f, 0.007399f, 0.008751f }, { 0.190573f, 0.238818f, 0.258543f }, { 0.45f, 0.2f }, 0.0f },
};
static const float LUMA[3] = { 0.2126f, 0.7152f, 0.0722f };

/* colors.glsl's panel() */
static void colors_panel(int i, const float light[3], float out[3])
{
	const float *w = COLORS_LOOK[i].response;

	for (int k = 0; k < 3; k++)
		out[k] = clampf(w[k] * light[0] + w[3 + k] * light[1] + w[6 + k] * light[2] + COLORS_LOOK[i].black[k],
		                COLORS_LOOK[i].least[k], COLORS_LOOK[i].white[k]);
}

/* colors.glsl's ink() */
static float colors_ink(int i, const float c[3])
{
	float up = 0.0f, of = 0.0f;

	for (int k = 0; k < 3; k++) {
		up += (c[k] - COLORS_LOOK[i].black[k]) * LUMA[k];
		of += (COLORS_LOOK[i].paper[k] - COLORS_LOOK[i].black[k]) * LUMA[k];
	}
	return 0.857143f * (1.0f - clampf(up / of, 0.0f, 1.0f)) + 0.03f;
}

static float smoothf(float a, float b, float x)
{
	const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);

	return t * t * (3.0f - 2.0f * t);
}

/* dots.glsl's ink(), at a point in texels */
static float dots_ink(const float *dots, float x, float y)
{
	const v3 c = texture(x / (float)g_sw, y / (float)g_sh);

	return fminf(dots[0] * (1.0f - (c.r + c.g + c.b) * (1.0f / 3.0f)) + dots[1], 1.0f);
}

/* dots.glsl or colors.glsl */
static v3 shade_family(filt f, v2 px, v2 scale)
{
	const float p[2] = { px.x, px.y }, s[2] = { scale.x, scale.y }, size[2] = { (float)g_sw, (float)g_sh };
	float q[2], inv[2], m[2], o[2], g[2], c[3];

	for (int k = 0; k < 2; k++) {
		inv[k] = 1.0f / s[k];
		q[k] = p[k] * inv[k];
		m[k] = clampf(floorf(q[k]), 0.0f, size[k] - 1.0f);
		const float lo = q[k] - 0.5f * inv[k], hi = q[k] + 0.5f * inv[k], b = floorf(hi);

		g[k] = clampf((fminf(hi, b + inv[k]) - fmaxf(lo, b)) * s[k], 0.0f, 1.0f) * clampf(s[k] - 1.0f, 0.0f, 1.0f);
		o[k] = m[k] == b ? b - 1.0f : b;
	}
	if (f <= F_FROST) {
		const float *dots = DOTS_LOOK[f - F_DMG].dots, *glass = DOTS_LOOK[f - F_DMG].glass;
		const float dot = dots_ink(dots, m[0] + 0.5f, m[1] + 0.5f);
		const float in_x = stepf(0.0f, o[0]) * stepf(o[0], size[0] - 1.0f);
		const float in_y = stepf(0.0f, o[1]) * stepf(o[1], size[1] - 1.0f);
		const float col = dots[2] * (dot + in_x * dots_ink(dots, o[0] + 0.5f, m[1] + 0.5f));
		const float row = dots[2] * (dot + in_y * dots_ink(dots, m[0] + 0.5f, o[1] + 0.5f));
		const float a = (1.0f - g[0]) * (1.0f - g[1]) * dot + g[0] * (1.0f - g[1]) * col + (1.0f - g[0]) * g[1] * row
		              + (f == F_FROST ? g[0] * g[1] * 0.5f * (col + row) : 0.0f);
		const float sx = q[0] + 1.0f, sy = q[1] - 1.0f;
		float shadow = dots_ink(dots, sx, sy) * clampf(fminf(sx, size[0] - sx) + 0.5f, 0.0f, 1.0f)
		             * clampf(fminf(sy, size[1] - sy) + 0.5f, 0.0f, 1.0f);

		shadow = fminf(shadow * dots[3] * (1.0f - 0.75f * a), 1.0f);
		for (int k = 0; k < 3; k++)
			c[k] = f == F_FROST
			     ? mixf(DOTS_LOOK[f - F_DMG].panel[k] * (1.0f - 0.056f * fmaxf(g[0], g[1])) * (1.0f - shadow),
			            DOTS_LOOK[f - F_DMG].ink[k], a)
			     : DOTS_LOOK[f - F_DMG].ink[k] * a * (1.0f - glass[0] * a * a)
			     + DOTS_LOOK[f - F_DMG].panel[k] * (1.0f - shadow) * (glass[1] - glass[2] * a);
	} else {
		const int i = f - F_GBC;
		const unsigned char *t = scene[(int)m[1]][(int)m[0]];
		const float *ramp = COLORS_LOOK[i].ramp, *black = COLORS_LOOK[i].black;
		const float r[3] = { ramp[t[0] >> 3], ramp[t[1] >> 3], ramp[t[2] >> 3] };
		float gap[2], thin[2], own[3], from[3], cast[3];

		for (int k = 0; k < 2; k++) {
			gap[k] = COLORS_LOOK[i].gap[k] * clampf(s[k] - 1.0f, 0.0f, 1.0f);
			thin[k] = fminf(inv[k], 1.0f);
		}
		const float grid = thin[0] * (1.0f - thin[1]) * gap[0] + thin[1] * (1.0f - thin[0]) * gap[1]
		                 + thin[0] * thin[1] * fmaxf(gap[0], gap[1]);
		const uint32_t h = (uint32_t)floorf(p[0]) * 0x8da6b343u ^ (uint32_t)floorf(p[1]) * 0xd8163841u;
		const bool spark = (h ^ (h >> 15)) * 0x2c1b3c6du >= 0xe6666666u;
		const float grain = COLORS_LOOK[i].grain;
		const float dark = fmaxf(g[0] * COLORS_LOOK[i].gap[0], g[1] * COLORS_LOOK[i].gap[1]);
		const float sx = q[0] + 1.0f, sy = q[1] - 1.0f;
		const v3 at = texture(sx / size[0], sy / size[1]);
		const float raw[3] = { at.r, at.g, at.b };
		float high = (1.0f + 9.0f * grain) / (1.0f - grid), tone = 0.0f, y = 0.0f;

		colors_panel(i, r, own);
		if (f == F_GBC) high = mixf(high, 1.4f, smoothf(0.54f, 0.7f, fmaxf(own[0], fmaxf(own[1], own[2]))));
		for (int k = 0; k < 3; k++) {
			const float v = raw[k] * 31.0f;
			const int e = v < 30.0f ? (int)v : 30;

			from[k] = mixf(ramp[e], ramp[e + 1], v - (float)e);
		}
		colors_panel(i, from, cast);
		const float over = colors_ink(i, cast), front = colors_ink(i, own);
		const float shadow = mixf(over, fmaxf(over - front, 0.0f), 0.9f) * 0.72f
		                   * clampf(fminf(sx, size[0] - sx) + 0.5f, 0.0f, 1.0f)
		                   * clampf(fminf(sy, size[1] - sy) + 0.5f, 0.0f, 1.0f)
		                   * (1.0f - 0.55f * front * (1.0f - fmaxf(g[0], g[1])))
		                   * clampf(fminf(s[0], s[1]) - 1.0f, 0.0f, 1.0f);

		for (int k = 0; k < 3; k++) {
			float v = fminf(black[k] + (own[k] - black[k]) * (spark ? high : (1.0f - grain) / (1.0f - grid)), 1.0f);

			v = mixf(v, black[k], dark);
			c[k] = powf(fmaxf(black[k] + (v - black[k]) * (1.0f - shadow), black[k]), 1.0f / 2.2f);
			tone += LUMA[k] * clampf((own[k] - black[k]) / (COLORS_LOOK[i].paper[k] - black[k]), 0.0f, 1.0f);
		}
		if (f == F_GBA) {
			static const float WHITER[3] = { 1.566255f, 1.406042f, 1.334468f };

			for (int k = 0; k < 3; k++) {
				c[k] = fminf(c[k] * WHITER[k] * (1.0f + 0.22f * tone * (1.0f - tone)), 1.0f);
				y += c[k] * LUMA[k];
			}
			for (int k = 0; k < 3; k++)
				c[k] = fmaxf(c[k] * (0.8f + 0.2f * smoothf(0.19f, 0.49f, y)) - 0.28f * fmaxf(0.32f - y, 0.0f), 0.0f);
		}
	}
	return (v3){ c[0], c[1], c[2] };
}

/* One destination pixel (dx, dy) of the g_sw x g_sh picture drawn scale times */
static v3 shade(filt f, int dx, int dy, v2 scale, float strength)
{
	const v2 inv = { 1.0f / scale.x, 1.0f / scale.y };
	const v2 px = { (float)dx + 0.5f, (float)dy + 0.5f };

	if (f == F_NEAREST) {
		int x = (int)floorf(px.x * inv.x), y = (int)floorf(px.y * inv.y);

		return (v3){ scene[y][x][0] / 255.0f, scene[y][x][1] / 255.0f, scene[y][x][2] / 255.0f };
	}
	if (f == F_SHIMMERLESS) {
		float t[2], p[2] = { px.x, px.y }, s[2] = { scale.x, scale.y }, iv[2] = { inv.x, inv.y };

		for (int k = 0; k < 2; k++) {
			float tl = floorf(p[k]), br = ceilf(p[k]);
			float t_tl = floorf(iv[k] * tl), t_br = floorf(iv[k] * br);

			t[k] = t_br + 0.5f - (1.0f - stepf(t_br, t_tl)) * (s[k] * t_br - tl);
		}
		return texture(t[0] / (float)g_sw, t[1] / (float)g_sh);
	}
	if (f >= F_DMG) {
		const v3 c = shade_family(f, px, scale);

		if (strength >= 1.0f) return c;
		/* SOFT: toward Sharp-Shimmerless */
		const v3 p = shade(F_SHIMMERLESS, dx, dy, scale, 1.0f);

		return (v3){ mixf(p.r, c.r, strength), mixf(p.g, c.g, strength), mixf(p.b, c.b, strength) };
	}
	if (f == F_SCANLINES || f == F_LCD || f == F_LCD_UNLIT) {
		const bool grid = f != F_SCANLINES;
		const float ratio[2] = { grid ? 0.3f : 0.0f, 0.3f }, opacity[2] = { grid ? 0.3f : 0.0f, 0.3f };
		float t[2], fv[2], p[2] = { px.x, px.y }, s[2] = { scale.x, scale.y }, iv[2] = { inv.x, inv.y };
		v3 c;

		for (int k = 0; k < 2; k++) {
			const float RATIO = 1.0f - ratio[k], ALPHA = 1.0f - opacity[k] * strength;
			float tl = iv[k] * floorf(p[k]), br = iv[k] * ceilf(p[k]);
			float t_tl = floorf(tl), t_br = floorf(br), ftl = fractf(tl), fbr = fractf(br);
			float a_tl = mixf(RATIO - ftl + ALPHA * (1.0f - RATIO), ALPHA * (1.0f - RATIO), stepf(RATIO, ftl));
			float a_br = mixf(fbr, RATIO + ALPHA * (fbr - RATIO), stepf(RATIO, fbr));
			float w = mixf(a_br / (a_tl + a_br), 1.0f, stepf(t_br, t_tl));
			float ff = (fbr + clampf(RATIO - ftl, 0.0f, 1.0f)) * s[k];

			ff = mixf(ff, RATIO * s[k], stepf(RATIO, fbr));
			ff = mixf(ff, clampf((RATIO - ftl) * s[k], 0.0f, 1.0f), stepf(t_br, t_tl));
			fv[k] = ALPHA + (1.0f - ALPHA) * ff;
			t[k] = t_br - 0.5f + w;
		}
		c = texture(t[0] / (float)g_sw, t[1] / (float)g_sh);
		if (f == F_LCD_UNLIT) {
			/* UNLIT_LIGHT: toward the backing by the luma squared, the
			 * backing in the shadow of the texels SHADOW up and left. v_src
			 * - u_origin is px * inv here, the quad's own texels. */
			const float l = c.r * 0.299f + c.g * 0.587f + c.b * 0.114f, k = strength * l * l;
			float q[2] = { px.x * inv.x - SHADOW - 0.5f, px.y * inv.y - SHADOW - 0.5f };

			for (int j = 0; j < 2; j++) {
				const float qp = floorf(q[j]);

				q[j] = qp + 0.5f + clampf((q[j] - qp - 0.5f) * 4.0f + 0.5f, 0.0f, 1.0f);
			}
			const v3 sh = texture(q[0] / (float)g_sw, q[1] / (float)g_sh);
			const float d = 1.0f - (sh.r * 0.299f + sh.g * 0.587f + sh.b * 0.114f);
			const float b = 1.0f - strength * SHADE * d;

			c = (v3){ mixf(c.r, BACKING.r * b, k), mixf(c.g, BACKING.g * b, k), mixf(c.b, BACKING.b * b, k) };
		}
		return (v3){ fv[0] * fv[1] * c.r, fv[0] * fv[1] * c.g, fv[0] * fv[1] * c.b };
	}
	{
		/* The CRT, and the CRT curved (WARP) */
		const float THIN = 0.75f, DARK = 0.5f, TX = 0.419207f, TY = 0.580793f;
		const v2 quad = { (float)g_sw, (float)g_sh };
		v2 pos = { px.x * inv.x, px.y * inv.y };
		float vin = 1.0f;

		if (f == F_CRT_CURVED) {
			v2 q = { px.x / (quad.x * scale.x) * 2.0f - 1.0f, px.y / (quad.y * scale.y) * 2.0f - 1.0f };
			v2 m = { 1.0f + q.y * q.y * 0.02f * g_warp, 1.0f + q.x * q.x * 0.015f * g_warp };

			q.x *= m.x;
			q.y *= m.y;
			vin = (1.0f - (1.0f - clampf(q.x * q.x, 0, 1)) * (1.0f - clampf(q.y * q.y, 0, 1))) * 1.001f;
			const float corner = g_corner > 0.0f ? g_corner : quad.y;

			vin = clampf(corner - vin * corner, 0.0f, 1.0f);
			pos.x = (q.x + 1.0f) * 0.5f * quad.x;
			pos.y = (q.y + 1.0f) * 0.5f * quad.y;
		}
		float y0 = floorf(pos.y - 0.5f) + 0.5f;
		float x = pos.x + 0.5f, xi = floorf(x), xf = x - xi;

		xf = xf * xf * xf * (xf * (xf * 6.0f - 15.0f) + 10.0f);
		v2 p = { xi + xf - 0.5f, y0 };
		v3 a, b, c;
		for (int k = 0; k < 2; k++) {
			float u = clampf(p.x, 0.5f, quad.x - 0.5f), v = clampf(p.y + (float)k, 0.5f, quad.y - 0.5f);
			v3 t = texture(u / (float)g_sw, v / (float)g_sh);

			t.r *= t.r; t.g *= t.g; t.b *= t.b;
			if (k) b = t; else a = t;
		}
		float off = pos.y - y0;
		float sa = cosf(fminf(0.5f, off * THIN) * 6.2831853f) * 0.5f + 0.5f;
		float sb = cosf(fminf(0.5f, (1.0f - off) * THIN) * 6.2831853f) * 0.5f + 0.5f;

		c.r = (a.r * sa + b.r * sb) * vin;
		c.g = (a.g * sa + b.g * sb) * vin;
		c.b = (a.b * sa + b.b * sb) * vin;
		float mm = fractf(px.x * (1.0f / 3.0f));
		if (mm < 1.0f / 3.0f) c.r *= DARK; else if (mm < 2.0f / 3.0f) c.g *= DARK; else c.b *= DARK;
		float peak = fmaxf(1.0f / (256.0f * 65536.0f), fmaxf(c.r, fmaxf(c.g, c.b)));
		float k = 1.0f / peak * (peak / (peak * TX + TY));

		c.r *= k; c.g *= k; c.b *= k;
		if (strength < 1.0f) {
			float qy = off * off * off * (off * (off * 6.0f - 15.0f) + 10.0f);

			c.r = mixf(mixf(a.r, b.r, qy) * vin, c.r, strength);
			c.g = mixf(mixf(a.g, b.g, qy) * vin, c.g, strength);
			c.b = mixf(mixf(a.b, b.b, qy) * vin, c.b, strength);
		}
		return (v3){ sqrtf(fmaxf(c.r, 0)), sqrtf(fmaxf(c.g, 0)), sqrtf(fmaxf(c.b, 0)) };
	}
}

/* The Brick's Sharp-Shimmerless, its CPU path (diatom/port/brick.c, its
 * column and row maps and BLIT_ROW_BLEND): on each axis a source pixel and
 * a weight in 256ths, mixed across, then down, in whole numbers */
typedef struct { int idx, w; } tap;

static void cpu_map(tap *m, int dst, int src)
{
	const double scale = (double)dst / (double)src;
	int i;

	for (i = 0; i < dst; i++) {
		int l = (int)floor((double)i / scale), r = (int)floor((double)(i + 1) / scale), p = r > l ? r - 1 : l;
		double fr = r > l ? 1.0 - (scale * (double)r - (double)i) : 0.0;

		if (fr < 0.0) fr = 0.0;
		if (fr > 1.0) fr = 1.0;
		if (p >= src - 1) { p = src - 1; fr = 0.0; }
		if (p < 0) p = 0;
		m[i].idx = p;
		m[i].w = (int)(fr * 256.0 + 0.5);
	}
	/* A map whose every weight is 0 or 256 is the plain copy */
	for (i = 0; i < dst; i++)
		if (m[i].w != 0 && m[i].w != 256) return;
	for (i = 0; i < dst; i++)
		if (m[i].w == 256) { m[i].idx++; m[i].w = 0; }
}

static int cpu_mix(int a, int b, int w)
{
	return a + (((b - a) * w) >> 8);
}

static v3 shimmerless_cpu(const tap *cx, const tap *cy, int dx, int dy)
{
	const tap tx = cx[dx], ty = cy[dy];
	int out[3];

	for (int k = 0; k < 3; k++) {
		int a = scene[ty.idx][tx.idx][k], b;

		if (tx.w) a = cpu_mix(a, scene[ty.idx][tx.idx + 1][k], tx.w);
		if (ty.w) {
			b = scene[ty.idx + 1][tx.idx][k];
			if (tx.w) b = cpu_mix(b, scene[ty.idx + 1][tx.idx + 1][k], tx.w);
			a = cpu_mix(a, b, ty.w);
		}
		out[k] = a;
	}
	return (v3){ out[0] / 255.0f, out[1] / 255.0f, out[2] / 255.0f };
}

static tap g_cx[2048], g_cy[2048];
static bool g_cpu;   /* the device draws Sharp-Shimmerless on its CPU (the Brick) */

/* The Shader list's picture of CRT Curved (1.0.6): its whole screen,
 * as the small screen's inside holds it, with the curve made larger so it
 * reads at that size. At the game's curve the bow is 2% of the width and the
 * round corner smaller still: at a third of the panel, two or three pixels,
 * under the small screen's own round corner. CURVE_WARP times the warp and
 * a corner of CURVE_CORNER rows make the barrel, the round corners and the
 * dark edge plain; the lines and the grille are the game's, faded by
 * Strength as the game fades them, and the curve stays at every step, as
 * the game's does. The game's shader is not changed by this.
 *
 * The whole panel through the filter, then made iw x ih (the small screen's
 * inside at the panel's pixels) by a tent filter one picture pixel wide each
 * way, in the filter's linear light (its gamma 2), so the lines average out
 * rather than beat into bands. *out is cw x ch, black past iw x ih. */
#define CURVE_WARP   5.0f
#define CURVE_CORNER 40.0f

static int curved_small(v3 *out, float strength, v2 scale, int cw, int ch, int iw, int ih)
{
	const int pw = (int)lroundf(scale.x * SW), ph = (int)lroundf(scale.y * SH);
	const float sx = (float)pw / (float)iw, sy = (float)ph / (float)ih;
	v3 *full = malloc(sizeof *full * (size_t)pw * (size_t)ph);
	v3 *across = malloc(sizeof *across * (size_t)iw * (size_t)ph);

	if (!full || !across) { free(full); free(across); return 1; }
	g_warp = CURVE_WARP;
	g_corner = CURVE_CORNER;
	for (int y = 0; y < ph; y++)
		for (int x = 0; x < pw; x++) {
			v3 c = shade(F_CRT_CURVED, x, y, scale, strength);

			full[(size_t)y * pw + x] = (v3){ c.r * c.r, c.g * c.g, c.b * c.b };
		}
	g_warp = 1.0f;
	g_corner = 0.0f;
	for (int y = 0; y < ph; y++)
		for (int x = 0; x < iw; x++) {
			const float cx = ((float)x + 0.5f) * sx;
			v3 a = { 0, 0, 0 };
			float wsum = 0;

			for (int i = (int)floorf(cx - sx); i <= (int)ceilf(cx + sx); i++) {
				float w = 1.0f - fabsf((float)i + 0.5f - cx) / sx;

				if (i < 0 || i >= pw || w <= 0) continue;
				a.r += w * full[(size_t)y * pw + i].r;
				a.g += w * full[(size_t)y * pw + i].g;
				a.b += w * full[(size_t)y * pw + i].b;
				wsum += w;
			}
			across[(size_t)y * iw + x] = (v3){ a.r / wsum, a.g / wsum, a.b / wsum };
		}
	for (int y = 0; y < ch; y++)
		for (int x = 0; x < cw; x++) {
			const float cy = ((float)y + 0.5f) * sy;
			v3 a = { 0, 0, 0 };
			float wsum = 0;

			if (x >= iw || y >= ih) { out[(size_t)y * cw + x] = a; continue; }
			for (int j = (int)floorf(cy - sy); j <= (int)ceilf(cy + sy); j++) {
				float w = 1.0f - fabsf((float)j + 0.5f - cy) / sy;

				if (j < 0 || j >= ph || w <= 0) continue;
				a.r += w * across[(size_t)j * iw + x].r;
				a.g += w * across[(size_t)j * iw + x].g;
				a.b += w * across[(size_t)j * iw + x].b;
				wsum += w;
			}
			out[(size_t)y * cw + x] = (v3){ sqrtf(a.r / wsum), sqrtf(a.g / wsum), sqrtf(a.b / wsum) };
		}
	free(full);
	free(across);
	return 0;
}

/* `inner`: the small screen's inside at the panel's pixels, which a CRT
 * Curved picture is made to (curved_small); 0 x 0 for the device set */
static int save(const char *dir, const char *dev, filt f, int strength, v2 scale, int cw, int ch,
                int iw, int ih)
{
	char path[512];
	SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, cw, ch, 24, SDL_PIXELFORMAT_RGB24);
	v3 *small = NULL;

	if (!s) return 1;
	if (f == F_CRT_CURVED && iw > 0) {
		small = malloc(sizeof *small * (size_t)cw * (size_t)ch);
		if (!small || curved_small(small, (float)strength / 100.0f, scale, cw, ch, iw, ih)) {
			free(small);
			SDL_FreeSurface(s);
			return 1;
		}
	}
	for (int y = 0; y < ch; y++) {
		unsigned char *row = (unsigned char *)s->pixels + (size_t)y * s->pitch;

		for (int x = 0; x < cw; x++) {
			v3 c = small ? small[(size_t)y * cw + x]
			     : f == F_SHIMMERLESS && g_cpu ? shimmerless_cpu(g_cx, g_cy, x, y)
			                                   : shade(f, x, y, scale, (float)strength / 100.0f);

			row[3 * x + 0] = (unsigned char)lroundf(clampf(c.r, 0, 1) * 255.0f);
			row[3 * x + 1] = (unsigned char)lroundf(clampf(c.g, 0, 1) * 255.0f);
			row[3 * x + 2] = (unsigned char)lroundf(clampf(c.b, 0, 1) * 255.0f);
		}
	}
	if (strength >= 100) snprintf(path, sizeof path, "%s/%s/%s.png", dir, dev, NAME[f]);
	else snprintf(path, sizeof path, "%s/%s/%s-%d.png", dir, dev, NAME[f], strength);
	int bad = IMG_SavePNG(s, path) != 0;
	SDL_FreeSurface(s);
	free(small);
	if (bad) fprintf(stderr, "shaderdemo: %s: %s\n", path, IMG_GetError());
	return bad;
}

/* --rgb565: the scene a core hands over (5-6-5 bits, each widened back to 8
 * as a GPU reads them), and what the Pixel 2's filters make of it, whole */
static int device_set(const char *dir)
{
	static uint16_t frame[SH * SW];
	const v2 scale = { 640.0f / SW, 480.0f / SH };
	char path[512];
	FILE *f;
	int bad = 0;

	draw_scene();
	for (int y = 0; y < SH; y++)
		for (int x = 0; x < SW; x++) {
			unsigned char *c = scene[y][x];
			const unsigned r = c[0] >> 3, g = c[1] >> 2, b = c[2] >> 3;

			frame[y * SW + x] = (uint16_t)(r << 11 | g << 5 | b);
			c[0] = (unsigned char)(r << 3 | r >> 2);
			c[1] = (unsigned char)(g << 2 | g >> 4);
			c[2] = (unsigned char)(b << 3 | b >> 2);
		}
	mkdir(dir, 0755);
	snprintf(path, sizeof path, "%s/scene.rgb565", dir);
	f = fopen(path, "wb");
	if (!f || fwrite(frame, sizeof frame, 1, f) != 1) bad = 1;
	if (f) fclose(f);
	g_cpu = false;
	for (int i = 0; i < F_COUNT; i++) {   /* save() writes DIR/DEV/NAME.png: DEV is "." */
		bad |= save(dir, ".", (filt)i, 100, scale, 640, 480, 0, 0);
		if (i >= F_CRT) bad |= save(dir, ".", (filt)i, 50, scale, 640, 480, 0, 0);
	}
	if (bad) fprintf(stderr, "shaderdemo: %s: could not write the device set\n", dir);
	return bad;
}

/* --image: a picture of the caller's through one filter (above) */
static int image_mode(char **argv)
{
	const char *in = argv[2], *name = argv[3], *out = argv[7];
	const int strength = atoi(argv[4]), dw = atoi(argv[5]), dh = atoi(argv[6]);
	char magic[3] = "";
	int w = 0, h = 0, max = 0, f;
	FILE *fp = fopen(in, "rb");
	bool ok;

	for (f = 0; f < F_COUNT && strcmp(NAME[f], name); f++) ;
	if (!fp || fscanf(fp, "%2s %d %d %d", magic, &w, &h, &max) != 4 || strcmp(magic, "P6") || max != 255 ||
	    w < 1 || h < 1 || w > SW || h > SH || fgetc(fp) == EOF || f == F_COUNT || dw < 1 || dh < 1 ||
	    strength < 10 || strength > 100) {
		fprintf(stderr, "shaderdemo: --image %s %s: not a picture and a filter it can draw\n", in, name);
		if (fp) fclose(fp);
		return 1;
	}
	g_sw = w;
	g_sh = h;
	for (int y = 0; y < h; y++)
		if (fread(scene[y], 3, (size_t)w, fp) != (size_t)w) {
			fclose(fp);
			return 1;
		}
	fclose(fp);
	fp = fopen(out, "wb");
	ok = fp && fprintf(fp, "P6\n%d %d\n255\n", dw, dh) > 0;
	for (int y = 0; ok && y < dh; y++)
		for (int x = 0; ok && x < dw; x++) {
			const v3 c = shade((filt)f, x, y, (v2){ (float)dw / w, (float)dh / h }, (float)strength / 100.0f);
			const unsigned char px[3] = {
				(unsigned char)lroundf(clampf(c.r, 0, 1) * 255.0f),
				(unsigned char)lroundf(clampf(c.g, 0, 1) * 255.0f),
				(unsigned char)lroundf(clampf(c.b, 0, 1) * 255.0f),
			};

			ok = fwrite(px, 3, 1, fp) == 1;
		}
	ok = fp && fclose(fp) == 0 && ok;
	if (!ok) fprintf(stderr, "shaderdemo: %s: not written\n", out);
	return !ok;
}

int main(int argc, char **argv)
{
	/* Each panel a handheld has (tools/shaderdemo-check.py holds the list
	 * to their profiles): the 4:3 picture on it (the whole of 640x480 on
	 * the Pixel 2 and 1024x768 on the Brick, 960x720 in the Smart Pro's
	 * 1280x720, as Original Shape shows it), the close-up its preview's
	 * screen holds at its own pixels (304 x 228 units), and the filters it
	 * offers (the old screens where the GPU draws them) */
	static const struct { const char *id; int pw, ph, cw, ch; bool gpu, cpu; } DEV[] = {
		{ "640x480",   640, 480, 190, 142, true, false },  /* the Pixel 2: every filter a GLSL pass */
		{ "1024x768", 1024, 768, 304, 228, true, true },   /* the Brick (Sharp-Shimmerless on its CPU),
		                                                    * and the host's shots (the old screens) */
		{ "1280x720",  960, 720, 285, 213, true, true },   /* the Smart Pro: its 16:9 panel, the 4:3
		                                                    * picture inside it, its CPU's as the Brick's */
		{ "720x480",   640, 480, 190, 142, true, true },   /* the RG SP: its 3:2 panel, the 4:3
		                                                    * picture inside it */
	};
	int bad = 0;

	if (argc == 3 && !strcmp(argv[1], "--rgb565")) return device_set(argv[2]);
	if (argc == 8 && !strcmp(argv[1], "--image")) return image_mode(argv);
	if (argc != 2) {
		fprintf(stderr, "usage: shaderdemo OUT_DIR | --rgb565 OUT_DIR | --image SCENE.ppm FILTER STRENGTH W H OUT.ppm\n");
		return 2;
	}
	draw_scene();
	for (size_t d = 0; d < sizeof DEV / sizeof DEV[0]; d++) {
		char dir[512];
		const v2 scale = { (float)DEV[d].pw / SW, (float)DEV[d].ph / SH };

		g_cpu = DEV[d].cpu;
		cpu_map(g_cx, DEV[d].pw, SW);
		cpu_map(g_cy, DEV[d].ph, SH);

		snprintf(dir, sizeof dir, "%s/%s", argv[1], DEV[d].id);
		mkdir(argv[1], 0755);
		mkdir(dir, 0755);
		for (int f = 0; f < F_COUNT; f++) {
			if (f >= F_CRT && !DEV[d].gpu) continue;
			if (f >= F_LCD_UNLIT) continue;
			/* The small screen's inside (src/ds/preview.c: the 304 x 228
			 * units of the screen less DS_FRAME, 3, each side), at the
			 * panel's pixels: what a CRT Curved picture is made to */
			const int iw = (int)lroundf(298.0f * DEV[d].ph / 768.0f);
			const int ih = (int)lroundf(222.0f * DEV[d].ph / 768.0f);

			bad |= save(argv[1], DEV[d].id, (filt)f, 100, scale, DEV[d].cw, DEV[d].ch, iw, ih);
			if (f >= F_CRT)
				for (int s = 10; s < 100; s += 10)
					bad |= save(argv[1], DEV[d].id, (filt)f, s, scale, DEV[d].cw, DEV[d].ch, iw, ih);
		}
		/* LCD No Backlight and the Game Boy family's own screens on the
		 * handheld's scene, its pixels square, as Original Shape draws a
		 * Game Boy Color on the panel; the Game Boy's four in its grey */
		if (DEV[d].gpu) {
			const v2 hs = { (float)DEV[d].ph / HH, (float)DEV[d].ph / HH };

			for (int f = F_LCD_UNLIT; f < F_COUNT; f++) {
				draw_handheld();
				if (f >= F_DMG && f <= F_FROST) four_greys();
				for (int s = 10; s <= 100; s += 10)
					bad |= save(argv[1], DEV[d].id, (filt)f, s, hs, DEV[d].cw, DEV[d].ch, 0, 0);
			}
			draw_scene();
		}
	}
	return bad;
}
