/* SPDX-License-Identifier: GPL-3.0-only */
/* The handhelds' faces in millimetres (src/handframe.h), from the LCD's
 * active area's top left, x right and y down. ZyperOS's own drawing: the
 * plastic, the lens, its window, its lines and the light, and no logo, no
 * maker's name and no printed text (where a logo sits, the plastic is
 * plain).
 *
 * Where each number comes from (DESIGN.md 11.59 lists them with links):
 *
 *   published   Nintendo's: each body's size (Nintendo Japan's spec tables
 *               and Nintendo UK's history pages) and the LCD's screen size
 *               (the Game Boy's 47 x 43 mm, the Advance's 61.2 x 40.8 mm)
 *   measured    from straight-on pictures, scaled by a published size:
 *               the Game Boy from a flatbed scan (Wikimedia Commons,
 *               "DMG-01.jpg"), scaled by its 148 mm height; the Color from
 *               a flatbed scan ("Game Boy Color (green).png"), by its
 *               133.5 mm height; both about +-0.5 mm. The Advance from
 *               Nintendo Japan's own front drawing of it (n08/hardware/gba/
 *               zu.gif) and a photo corrected for its perspective on the
 *               LCD's published size ("Game Boy Advance front.jpg"), about
 *               +-1.5 mm: the photo's heights carry the LCD's depth under
 *               the lens, so its widths are used and the drawing's heights
 *   colors      sampled from those pictures and from Nintendo's own
 *               (nintendo.co.jp's Color and Advance pages); Clear Purple
 *               from a studio photo ("Game-Boy-Color-Purple.jpg", Evan-Amos)
 *               beside the lens. Not under a grey card, so near, not exact.
 *               The Game Boy Color's Red (Berry) has no picture found:
 *               Nintendo's name only. */
#include "handframe.h"

#include <string.h>

#define RGB(r, g, b) { (r), (g), (b) }

/* A rounded rect with its radii: top left, top right, bottom right, bottom
 * left */
#define RR(x0, y0, x1, y1, tl, tr, br, bl) { (x0), (y0), (x1), (y1), { (tl), (tr), (br), (bl) }, 0, 0 }
#define DISC(cx, cy, d) RR((cx) - (d) / 2, (cy) - (d) / 2, (cx) + (d) / 2, (cy) + (d) / 2, \
                           (d) / 2, (d) / 2, (d) / 2, (d) / 2)

/* ---- Game Boy (DMG-01) ----------------------------------------------------
 *
 * LCD 47 x 43 mm (Nintendo UK's technical data; the 1989 manual, p. 12), 160
 * x 144: 0.294 x 0.299 mm a dot. Body 90 x 148 mm (Nintendo Japan, Nintendo
 * UK); the scan's face is 87.3 mm wide at 148 tall (the 90 takes in the
 * wheels on its sides). From the scan, the active area in the middle of the
 * window it shows through:
 *
 *   window   47.6 x 43.8 (a quarter millimetre round the active area)
 *   lens     75.0 x 57.2, its corners 2.55, 2.3, 11.5 (the bottom right, the
 *            Game Boy's own) and 2.6 (a seller lists the lens 75 x 57)
 *   lines    two, 0.47 mm each, magenta over blue 1.5 mm apart, from 3.5 mm
 *            inside the lens's left edge to the printed words' band, and from
 *            that band to 3.2 mm before its right edge
 *   light    2.26 across, 8.3 left of the active area, 14.7 down
 *   groove   across the top of the face, a dark line and the ridge's light
 *            one under it, 12.3 and 10.9 above the active area */
static const hf_model DMG = {
	.tag = "GB", .cols = 160, .lines = 144, .lcd_w = 47.0f, .lcd_h = 43.0f,
	.ncolors = 1,
	.color_name = { "gray" },
	.body = { RGB(190, 184, 182) }, .body_dark = { RGB(160, 154, 153) },
	.nparts = 10,
	.part = {
		/* The body's silhouette in its shade, and the face 1 mm inside it:
		 * the side turning away */
		{ RR(-20.26f, -20.14f, 67.08f, 127.86f, 3.0f, 3.0f, 3.0f, 3.0f), HF_BODY_DARK, RGB(0, 0, 0) },
		{ RR(-19.26f, -19.14f, 66.08f, 126.86f, 2.0f, 2.0f, 2.0f, 2.0f), HF_BODY, RGB(0, 0, 0) },
		/* The groove across the top */
		{ RR(-19.26f, -12.45f, 66.08f, -12.15f, 0, 0, 0, 0), HF_OWN, RGB(122, 112, 110) },
		{ RR(-19.26f, -11.05f, 66.08f, -10.75f, 0, 0, 0, 0), HF_OWN, RGB(214, 208, 206) },
		{ RR(-14.15f, -6.91f, 60.85f, 50.29f, 2.55f, 2.3f, 11.5f, 2.6f), HF_OWN, RGB(94, 90, 100) },
		/* The two lines, left and right of the words' band */
		{ RR(-10.60f, -4.55f, 9.15f, -4.08f, 0, 0, 0, 0), HF_OWN, RGB(124, 46, 86) },
		{ RR(-10.60f, -3.06f, 9.15f, -2.59f, 0, 0, 0, 0), HF_OWN, RGB(46, 32, 88) },
		{ RR(49.07f, -4.55f, 57.67f, -4.08f, 0, 0, 0, 0), HF_OWN, RGB(124, 46, 86) },
		{ RR(49.07f, -3.06f, 57.67f, -2.59f, 0, 0, 0, 0), HF_OWN, RGB(46, 32, 88) },
		/* The window, the LCD's own olive where the game is not */
		{ RR(-0.28f, -0.38f, 47.28f, 43.38f, 0, 0, 0, 0), HF_OWN, RGB(116, 120, 44) },
	},
	.lens = RR(-14.15f, -6.91f, 60.85f, 50.29f, 2.55f, 2.3f, 11.5f, 2.6f),
	.light = DISC(-8.32f, 14.67f, 2.26f),
};

/* The light is a part of its own, lit: its dark ring, then the red */
static hf_model dmg_lit(void)
{
	hf_model m = DMG;
	const hf_part ring = { DMG.light, HF_OWN, RGB(60, 51, 46) };
	const hf_part red = { DISC(-8.32f, 14.67f, 1.7f), HF_OWN, RGB(226, 42, 38) };

	m.part[m.nparts++] = ring;
	m.part[m.nparts++] = red;
	return m;
}

/* ---- Game Boy Color (CGB-001) ---------------------------------------------
 *
 * Body 78 x 133.5 mm (Nintendo Japan; Nintendo UK says 75 x 133). Nintendo's
 * screen size, 44 x 40 (or 39), takes in the black mask round the dots;
 * the scan's dots are 42.4 x 39.1 (RetroRGB measured 43 x 39): 0.265 x
 * 0.272 mm a dot. From the scan:
 *
 *   mask     1.0 mm of black round the dots
 *   lens     67.6 x 61.5 at its middle, its top corners 2.2, its bottom an
 *            arc standing 1.34 mm below its ends, a 4 mm fillet each side
 *   light    1.3 across, 9.1 left of the dots, 12.2 down
 *   body     76.5 wide at the lens (Nintendo's 78 is its widest) */
static const hf_model CGB = {
	.tag = "GBC", .cols = 160, .lines = 144, .lcd_w = 42.4f, .lcd_h = 39.1f,
	.ncolors = 6,
	.color_name = { "yellow", "red", "purple", "green", "teal", "clear_purple" },
	.body = { RGB(241, 197, 54), RGB(184, 36, 64), RGB(90, 70, 205), RGB(112, 220, 41), RGB(43, 146, 176),
	          RGB(178, 156, 200) },
	.body_dark = { RGB(205, 164, 38), RGB(150, 26, 50), RGB(70, 52, 170), RGB(88, 182, 30), RGB(30, 118, 146),
	               RGB(150, 122, 176) },
	.nparts = 6,
	.part = {
		{ RR(-17.17f, -13.38f, 59.33f, 120.12f, 4.0f, 4.0f, 4.0f, 4.0f), HF_BODY_DARK, RGB(0, 0, 0) },
		{ RR(-16.37f, -12.58f, 58.53f, 119.32f, 3.2f, 3.2f, 3.2f, 3.2f), HF_BODY, RGB(0, 0, 0) },
		{ { -12.48f, -7.75f, 55.13f, 53.73f, { 2.2f, 2.2f, 4.0f, 4.0f }, 0, 1.34f }, HF_OWN, RGB(19, 23, 30) },
		{ RR(-1.0f, -1.0f, 43.4f, 40.1f, 0, 0, 0, 0), HF_OWN, RGB(9, 10, 13) },
		{ DISC(-9.1f, 12.2f, 1.3f), HF_OWN, RGB(40, 20, 22) },
		{ DISC(-9.1f, 12.2f, 0.9f), HF_OWN, RGB(226, 42, 38) },
	},
	.lens = { -12.48f, -7.75f, 55.13f, 53.73f, { 2.2f, 2.2f, 4.0f, 4.0f }, 0, 1.34f },
	.light = DISC(-9.1f, 12.2f, 1.3f),
};

/* ---- Game Boy Advance (AGB-001) -------------------------------------------
 *
 * LCD 61.2 x 40.8 mm, 240 x 160 (Nintendo Japan's spec table): 0.255 mm a
 * dot. Body 144.5 x 82 mm (Nintendo Japan). From Nintendo's front drawing
 * and the corrected photo, about +-1.5 mm:
 *
 *   lens     75.2 wide (7.0 each side of the dots; Retro Modding's shell
 *            window is about 77), 6.4 over the dots and 13.6 under them at
 *            its middle, its top and bottom gently arched (1.5 and 2.0),
 *            top fillets 3.7, bottom 8
 *   light    on the body right of the lens's top, 2 across, 76.5 right of
 *            the dots' left edge, 2.5 over their top
 *   body     centred across the dots, its middle 3.6 mm under theirs */
static const hf_model AGB = {
	.tag = "GBA", .cols = 240, .lines = 160, .lcd_w = 61.2f, .lcd_h = 40.8f,
	.ncolors = 1,
	.color_name = { "violet" },
	.body = { RGB(78, 60, 140) }, .body_dark = { RGB(60, 46, 112) },
	.nparts = 6,
	.part = {
		{ RR(-41.65f, -16.6f, 102.85f, 65.4f, 16.0f, 16.0f, 16.0f, 16.0f), HF_BODY_DARK, RGB(0, 0, 0) },
		{ RR(-40.65f, -15.6f, 101.85f, 64.4f, 15.0f, 15.0f, 15.0f, 15.0f), HF_BODY, RGB(0, 0, 0) },
		{ { -7.0f, -6.4f, 68.2f, 54.4f, { 3.7f, 3.7f, 8.0f, 8.0f }, 1.5f, 2.0f }, HF_OWN, RGB(28, 36, 44) },
		{ RR(-0.25f, -0.25f, 61.45f, 41.05f, 0, 0, 0, 0), HF_OWN, RGB(16, 20, 24) },
		{ DISC(76.5f, -2.5f, 2.0f), HF_OWN, RGB(30, 30, 40) },
		{ DISC(76.5f, -2.5f, 1.4f), HF_OWN, RGB(70, 200, 90) },
	},
	.lens = { -7.0f, -6.4f, 68.2f, 54.4f, { 3.7f, 3.7f, 8.0f, 8.0f }, 1.5f, 2.0f },
	.light = DISC(76.5f, -2.5f, 2.0f),
};

/* ---- Procedural matte/dark handheld & console bezels ----------------------
 * Clean, glare-free housing drawn in C with zero copyrighted logos or text.
 * Home consoles and arcade systems use lcd_w=80 x lcd_h=60 (4:3) with a wide
 * outer chassis (-28..108 mm) so they fill 16:9 (1280x720) and 3:2 (720x480)
 * pillarboxes cleanly with a recessed CRT aperture, subtle signature accent
 * stripes, and a tiny power LED. */

#define CONSOLE_BEZEL(TAG, BODY_C, DARK_C, LENS_C, ACC1, ACC2, LED_C) \
	{ \
		.tag = (TAG), .cols = 320, .lines = 240, .lcd_w = 80.0f, .lcd_h = 60.0f, \
		.ncolors = 1, .color_name = { "classic" }, \
		.body = { BODY_C }, .body_dark = { DARK_C }, \
		.nparts = 11, \
		.part = { \
			/* Outer chassis + inner face */ \
			{ RR(-28.0f, -12.0f, 108.0f, 72.0f, 0, 0, 0, 0), HF_BODY_DARK, RGB(0, 0, 0) }, \
			{ RR(-26.5f, -10.5f, 106.5f, 70.5f, 2.0f, 2.0f, 2.0f, 2.0f), HF_BODY, RGB(0, 0, 0) }, \
			/* Subtle horizontal vents / trim on both sides */ \
			{ RR(-12.5f, 18.0f, -5.0f, 19.0f, 0.4f, 0.4f, 0.4f, 0.4f), HF_BODY_DARK, RGB(0, 0, 0) }, \
			{ RR(-12.5f, 22.0f, -5.0f, 23.0f, 0.4f, 0.4f, 0.4f, 0.4f), HF_BODY_DARK, RGB(0, 0, 0) }, \
			{ RR(85.0f, 18.0f, 92.5f, 19.0f, 0.4f, 0.4f, 0.4f, 0.4f), HF_BODY_DARK, RGB(0, 0, 0) }, \
			{ RR(85.0f, 22.0f, 92.5f, 23.0f, 0.4f, 0.4f, 0.4f, 0.4f), HF_BODY_DARK, RGB(0, 0, 0) }, \
			/* Signature vertical accent stripes beside CRT aperture */ \
			{ RR(-4.4f, -1.5f, -3.5f, 61.5f, 0.3f, 0.3f, 0.3f, 0.3f), HF_OWN, ACC1 }, \
			{ RR(83.5f, -1.5f, 84.4f, 61.5f, 0.3f, 0.3f, 0.3f, 0.3f), HF_OWN, ACC2 }, \
			/* Recessed CRT bezel lens */ \
			{ RR(-3.0f, -3.0f, 83.0f, 63.0f, 2.0f, 2.0f, 2.0f, 2.0f), HF_OWN, LENS_C }, \
			/* Subtle power LED (left pillar) */ \
			{ DISC(-8.6f, 48.0f, 2.1f), HF_OWN, RGB(20, 20, 24) }, \
			{ DISC(-8.6f, 48.0f, 1.3f), HF_OWN, LED_C }, \
		}, \
		.lens = RR(-3.0f, -3.0f, 83.0f, 63.0f, 2.0f, 2.0f, 2.0f, 2.0f), \
		.light = DISC(-8.6f, 48.0f, 2.1f), \
	}

#define HANDHELD_BEZEL(TAG, COLS, LINES, LW, LH, BODY_C, DARK_C, LENS_C, ACC1, ACC2, LED_C) \
	{ \
		.tag = (TAG), .cols = (COLS), .lines = (LINES), .lcd_w = (LW), .lcd_h = (LH), \
		.ncolors = 1, .color_name = { "classic" }, \
		.body = { BODY_C }, .body_dark = { DARK_C }, \
		.nparts = 8, \
		.part = { \
			{ RR(-(LW) * 0.55f, -(LH) * 0.25f, (LW) * 1.55f, (LH) * 1.25f, 4.0f, 4.0f, 4.0f, 4.0f), HF_BODY_DARK, RGB(0, 0, 0) }, \
			{ RR(-(LW) * 0.52f, -(LH) * 0.22f, (LW) * 1.52f, (LH) * 1.22f, 3.0f, 3.0f, 3.0f, 3.0f), HF_BODY, RGB(0, 0, 0) }, \
			/* Lens */ \
			{ RR(-6.5f, -5.0f, (LW) + 6.5f, (LH) + 5.0f, 2.8f, 2.8f, 2.8f, 2.8f), HF_OWN, LENS_C }, \
			/* Accent lines above & below screen inside lens */ \
			{ RR(-4.5f, -3.2f, (LW) * 0.42f, -2.5f, 0.2f, 0.2f, 0.2f, 0.2f), HF_OWN, ACC1 }, \
			{ RR((LW) * 0.58f, -3.2f, (LW) + 4.5f, -2.5f, 0.2f, 0.2f, 0.2f, 0.2f), HF_OWN, ACC2 }, \
			/* Inner aperture frame */ \
			{ RR(-0.6f, -0.6f, (LW) + 0.6f, (LH) + 0.6f, 0, 0, 0, 0), HF_OWN, RGB(12, 12, 16) }, \
			/* Power LED in left lens margin */ \
			{ DISC(-3.8f, (LH) * 0.34f, 1.8f), HF_OWN, RGB(24, 24, 28) }, \
			{ DISC(-3.8f, (LH) * 0.34f, 1.2f), HF_OWN, LED_C }, \
		}, \
		.lens = RR(-6.5f, -5.0f, (LW) + 6.5f, (LH) + 5.0f, 2.8f, 2.8f, 2.8f, 2.8f), \
		.light = DISC(-3.8f, (LH) * 0.34f, 1.8f), \
	}

static const hf_model GG_MODEL     = HANDHELD_BEZEL("GG",     160, 144, 48.0f, 43.2f, RGB(42, 44, 50),  RGB(28, 30, 35),  RGB(22, 24, 30), RGB(215, 52, 58),  RGB(44, 130, 210), RGB(224, 48, 42));
static const hf_model NGP_MODEL    = HANDHELD_BEZEL("NGP",    160, 152, 42.0f, 39.9f, RGB(58, 60, 68),  RGB(40, 42, 48),  RGB(24, 26, 32), RGB(196, 198, 206),RGB(196, 198, 206),RGB(230, 60, 48));
static const hf_model NGPC_MODEL   = HANDHELD_BEZEL("NGPC",   160, 152, 42.0f, 39.9f, RGB(34, 48, 86),  RGB(22, 32, 60),  RGB(20, 24, 32), RGB(230, 74, 54),  RGB(60, 178, 92),  RGB(230, 60, 48));
static const hf_model WS_MODEL     = HANDHELD_BEZEL("WS",     224, 144, 54.0f, 34.7f, RGB(70, 74, 80),  RGB(48, 52, 58),  RGB(28, 30, 34), RGB(164, 170, 178),RGB(164, 170, 178),RGB(224, 62, 48));
static const hf_model WSC_MODEL    = HANDHELD_BEZEL("WSC",    224, 144, 54.0f, 34.7f, RGB(34, 58, 98),  RGB(22, 40, 70),  RGB(20, 26, 38), RGB(240, 196, 62), RGB(80, 190, 224), RGB(224, 62, 48));
static const hf_model LYNX_MODEL   = HANDHELD_BEZEL("LYNX",   160, 102, 56.0f, 35.7f, RGB(46, 48, 52),  RGB(30, 32, 36),  RGB(22, 24, 28), RGB(214, 114, 36), RGB(214, 114, 36), RGB(226, 170, 42));
static const hf_model PICO8_MODEL  = HANDHELD_BEZEL("PICO8",  128, 128, 40.0f, 40.0f, RGB(29, 43, 83),  RGB(18, 28, 56),  RGB(22, 22, 32), RGB(255, 0, 77),   RGB(41, 173, 255), RGB(0, 228, 54));
static const hf_model PKMINI_MODEL = HANDHELD_BEZEL("PKMINI",  96,  64, 36.0f, 24.0f, RGB(38, 66, 110), RGB(24, 44, 78),  RGB(20, 28, 42), RGB(246, 206, 66), RGB(246, 206, 66), RGB(84, 212, 110));

static const hf_model NES_MODEL    = CONSOLE_BEZEL("NES",    RGB(46, 46, 52),  RGB(28, 28, 34),  RGB(18, 18, 22), RGB(196, 44, 44),  RGB(196, 44, 44),  RGB(226, 42, 38));
static const hf_model SFC_MODEL    = CONSOLE_BEZEL("SFC",    RGB(52, 50, 62),  RGB(34, 32, 42),  RGB(20, 20, 26), RGB(126, 98, 198), RGB(126, 98, 198), RGB(224, 52, 48));
static const hf_model MD_MODEL     = CONSOLE_BEZEL("MD",     RGB(32, 34, 38),  RGB(20, 22, 26),  RGB(16, 16, 20), RGB(204, 48, 44),  RGB(60, 128, 204), RGB(224, 48, 42));
static const hf_model SMS_MODEL    = CONSOLE_BEZEL("SMS",    RGB(34, 36, 42),  RGB(22, 24, 28),  RGB(16, 18, 22), RGB(204, 44, 44),  RGB(204, 44, 44),  RGB(224, 48, 42));
static const hf_model PCE_MODEL    = CONSOLE_BEZEL("PCE",    RGB(46, 46, 50),  RGB(30, 30, 34),  RGB(18, 18, 22), RGB(230, 114, 44), RGB(230, 114, 44), RGB(230, 124, 44));
static const hf_model PS1_MODEL    = CONSOLE_BEZEL("PS1",    RGB(50, 52, 58),  RGB(34, 36, 40),  RGB(20, 22, 26), RGB(76, 178, 146), RGB(86, 134, 206), RGB(72, 210, 108));
static const hf_model N64_MODEL    = CONSOLE_BEZEL("N64",    RGB(38, 40, 46),  RGB(24, 26, 32),  RGB(18, 18, 24), RGB(224, 54, 48),  RGB(52, 168, 84),  RGB(226, 48, 42));
static const hf_model SATURN_MODEL = CONSOLE_BEZEL("SATURN", RGB(34, 36, 44),  RGB(22, 24, 30),  RGB(16, 18, 24), RGB(72, 124, 212), RGB(72, 124, 212), RGB(84, 204, 110));
static const hf_model DC_MODEL     = CONSOLE_BEZEL("DC",     RGB(48, 50, 56),  RGB(32, 34, 40),  RGB(20, 22, 26), RGB(236, 114, 42), RGB(236, 114, 42), RGB(236, 122, 42));
static const hf_model ARCADE_MODEL = CONSOLE_BEZEL("ARCADE", RGB(28, 30, 36),  RGB(18, 20, 24),  RGB(14, 14, 18), RGB(240, 190, 54), RGB(224, 68, 62),  RGB(240, 196, 62));

const hf_model *hf_model_for(const char *tag)
{
	static hf_model dmg;
	static int made;

	if (!made) { dmg = dmg_lit(); made = 1; }
	if (!tag) return NULL;
	if (!strcmp(tag, "GB")) return &dmg;
	if (!strcmp(tag, "GBC")) return &CGB;
	if (!strcmp(tag, "GBA")) return &AGB;
	if (!strcmp(tag, "GG")) return &GG_MODEL;
	if (!strcmp(tag, "NGP")) return &NGP_MODEL;
	if (!strcmp(tag, "NGPC")) return &NGPC_MODEL;
	if (!strcmp(tag, "WS")) return &WS_MODEL;
	if (!strcmp(tag, "WSC")) return &WSC_MODEL;
	if (!strcmp(tag, "LYNX")) return &LYNX_MODEL;
	if (!strcmp(tag, "PICO8")) return &PICO8_MODEL;
	if (!strcmp(tag, "PKMINI")) return &PKMINI_MODEL;
	if (!strcmp(tag, "NES")) return &NES_MODEL;
	if (!strcmp(tag, "SFC")) return &SFC_MODEL;
	if (!strcmp(tag, "MD") || !strcmp(tag, "SEGACD") || !strcmp(tag, "32X")) return &MD_MODEL;
	if (!strcmp(tag, "SMS")) return &SMS_MODEL;
	if (!strcmp(tag, "PCE")) return &PCE_MODEL;
	if (!strcmp(tag, "PS1")) return &PS1_MODEL;
	if (!strcmp(tag, "N64")) return &N64_MODEL;
	if (!strcmp(tag, "SATURN")) return &SATURN_MODEL;
	if (!strcmp(tag, "DC")) return &DC_MODEL;
	if (!strcmp(tag, "ARCADE") || !strcmp(tag, "MAME") || !strcmp(tag, "NEOGEO") ||
	    !strcmp(tag, "NEOCD") || !strcmp(tag, "NAOMI") || !strcmp(tag, "AW"))
		return &ARCADE_MODEL;
	return NULL;
}

static hf_rgb scale_rgb(hf_rgb c, float k)
{
	int r = (int)(c.r * k + 0.5f);
	int g = (int)(c.g * k + 0.5f);
	int b = (int)(c.b * k + 0.5f);
	hf_rgb o = {
		(uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r),
		(uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g),
		(uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b),
	};
	return o;
}

static hf_rgb mix_rgb(hf_rgb a, hf_rgb b, float t)
{
	int r = (int)(a.r + (b.r - a.r) * t + 0.5f);
	int g = (int)(a.g + (b.g - a.g) * t + 0.5f);
	int bl = (int)(a.b + (b.b - a.b) * t + 0.5f);
	hf_rgb o = {
		(uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r),
		(uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g),
		(uint8_t)(bl < 0 ? 0 : bl > 255 ? 255 : bl),
	};
	return o;
}

void hf_bezel_theme_for(const char *tag, int color, unsigned cfg_accent, hf_bezel_theme *out)
{
	static const struct {
		const char *tag;
		hf_rgb body, edge, a1, a2, led;
		bool battery;
	} T[] = {
		/* Classic matte dark charcoal DMG with blue + magenta stripes & red BATTERY LED */
		{ "GB",     RGB(22, 22, 24), RGB(12, 12, 14), RGB(80, 98, 208),  RGB(194, 66, 142), RGB(236, 48, 42),  true  },
		{ "GBA",    RGB(20, 19, 26), RGB(11, 11, 15), RGB(116, 98, 214), RGB(88, 132, 218), RGB(72, 214, 92),  false },
		{ "GG",     RGB(20, 21, 24), RGB(11, 12, 14), RGB(214, 62, 66),  RGB(56, 138, 218), RGB(234, 54, 46),  true  },
		{ "NGP",    RGB(22, 22, 26), RGB(12, 12, 15), RGB(178, 182, 194),RGB(208, 68, 58),  RGB(232, 56, 48),  true  },
		{ "NGPC",   RGB(19, 22, 28), RGB(10, 12, 16), RGB(224, 78, 58),  RGB(66, 184, 98),  RGB(232, 56, 48),  true  },
		{ "WS",     RGB(22, 23, 26), RGB(12, 13, 15), RGB(144, 156, 174),RGB(102, 136, 188),RGB(232, 56, 48),  true  },
		{ "WSC",    RGB(19, 22, 29), RGB(10, 12, 17), RGB(234, 190, 66), RGB(72, 186, 220), RGB(232, 56, 48),  true  },
		{ "LYNX",   RGB(21, 21, 24), RGB(11, 12, 14), RGB(220, 124, 46), RGB(198, 84, 42),  RGB(240, 168, 48), true  },
		{ "PICO8",  RGB(18, 21, 28), RGB(10, 12, 17), RGB(248, 42, 100), RGB(48, 178, 248), RGB(62, 218, 96),  false },
		{ "PKMINI", RGB(19, 23, 29), RGB(10, 13, 17), RGB(240, 200, 68), RGB(80, 202, 118), RGB(68, 214, 102), true  },
		{ "NES",    RGB(22, 22, 25), RGB(12, 12, 14), RGB(208, 56, 52),  RGB(172, 176, 186),RGB(234, 48, 44),  false },
		{ "SFC",    RGB(22, 21, 26), RGB(12, 12, 15), RGB(132, 104, 206),RGB(92, 126, 208), RGB(234, 52, 46),  false },
		{ "MD",     RGB(19, 20, 24), RGB(10, 11, 14), RGB(212, 56, 52),  RGB(64, 136, 212), RGB(234, 50, 44),  false },
		{ "SEGACD", RGB(19, 20, 24), RGB(10, 11, 14), RGB(60, 176, 190), RGB(64, 136, 212), RGB(72, 210, 108), false },
		{ "32X",    RGB(19, 20, 23), RGB(10, 11, 13), RGB(230, 58, 54),  RGB(212, 168, 54), RGB(234, 50, 44),  false },
		{ "SMS",    RGB(20, 20, 24), RGB(11, 11, 14), RGB(208, 54, 52),  RGB(168, 174, 186),RGB(234, 50, 44),  false },
		{ "PCE",    RGB(22, 22, 24), RGB(12, 12, 14), RGB(232, 120, 50), RGB(210, 74, 52),  RGB(242, 152, 46), false },
		{ "PS1",    RGB(22, 23, 26), RGB(12, 13, 15), RGB(72, 182, 152), RGB(86, 136, 212), RGB(68, 212, 104), false },
		{ "N64",    RGB(20, 21, 24), RGB(11, 12, 14), RGB(220, 64, 56),  RGB(58, 176, 94),  RGB(236, 48, 42),  false },
		{ "SATURN", RGB(19, 20, 25), RGB(11, 11, 15), RGB(78, 132, 218), RGB(122, 158, 222),RGB(72, 210, 108), false },
		{ "DC",     RGB(22, 23, 26), RGB(12, 13, 15), RGB(236, 114, 46), RGB(86, 138, 212), RGB(242, 126, 44), false },
		{ "ARCADE", RGB(19, 20, 23), RGB(10, 11, 13), RGB(236, 188, 58), RGB(218, 72, 64),  RGB(242, 184, 52), false },
		{ "MAME",   RGB(19, 20, 23), RGB(10, 11, 13), RGB(236, 188, 58), RGB(88, 158, 218), RGB(242, 184, 52), false },
		{ "NEOGEO", RGB(20, 20, 22), RGB(11, 11, 13), RGB(224, 178, 58), RGB(210, 64, 52),  RGB(236, 52, 44),  false },
		{ "NEOCD",  RGB(20, 20, 23), RGB(11, 11, 13), RGB(224, 178, 58), RGB(72, 168, 212), RGB(236, 52, 44),  false },
		{ "NAOMI",  RGB(19, 20, 24), RGB(11, 11, 14), RGB(236, 138, 50), RGB(84, 158, 220), RGB(242, 154, 48), false },
		{ "AW",     RGB(19, 21, 24), RGB(11, 12, 14), RGB(68, 168, 220), RGB(232, 128, 56), RGB(242, 154, 48), false },
		{ "NDS",    RGB(21, 22, 26), RGB(12, 12, 15), RGB(154, 168, 196),RGB(108, 148, 212),RGB(72, 212, 108), false },
	};
	/* Six Game Boy Color variants matching CGB.color_name[], kept dark & calm */
	static const struct {
		hf_rgb body, edge, a1, a2;
	} GBC_VAR[6] = {
		{ RGB(26, 24, 18), RGB(14, 13, 10), RGB(236, 192, 62),  RGB(118, 188, 76) },  /* yellow */
		{ RGB(27, 19, 21), RGB(15, 11, 12), RGB(218, 66, 88),   RGB(234, 152, 64) },  /* red / berry */
		{ RGB(22, 20, 28), RGB(12, 11, 16), RGB(122, 102, 226), RGB(64, 178, 218) },  /* purple / grape */
		{ RGB(19, 25, 19), RGB(11, 14, 11), RGB(122, 212, 64),  RGB(60, 184, 140) },  /* green / kiwi */
		{ RGB(18, 24, 27), RGB(10, 13, 16), RGB(56, 180, 206),  RGB(122, 208, 128) }, /* teal */
		{ RGB(24, 20, 28), RGB(13, 11, 16), RGB(182, 152, 218), RGB(110, 182, 222) }, /* clear_purple */
	};
	size_t i;

	if (!out) return;
	if (tag && !strcmp(tag, "GBC")) {
		int c = (color >= 0 && color < 6) ? color : 0;
		out->body = GBC_VAR[c].body;
		out->edge = GBC_VAR[c].edge;
		out->accent1 = GBC_VAR[c].a1;
		out->accent2 = GBC_VAR[c].a2;
		out->led = (hf_rgb)RGB(236, 48, 42);
		out->battery_label = true;
		return;
	}
	for (i = 0; tag && i < sizeof T / sizeof T[0]; i++) {
		if (!strcmp(tag, T[i].tag)) {
			out->body = T[i].body;
			out->edge = T[i].edge;
			out->accent1 = T[i].a1;
			out->accent2 = T[i].a2;
			out->led = T[i].led;
			out->battery_label = T[i].battery;
			return;
		}
	}
	/* Calm matte charcoal fallback derived subtly from systems.cfg accent */
	if (cfg_accent <= 0xFFFFFFu) {
		const hf_rgb ac = {
			(uint8_t)((cfg_accent >> 16) & 255),
			(uint8_t)((cfg_accent >> 8) & 255),
			(uint8_t)(cfg_accent & 255)
		};
		const hf_rgb base = RGB(21, 22, 25);
		const hf_rgb hi = RGB(210, 216, 228);
		const hf_rgb cool = RGB(130, 156, 206);
		out->body = mix_rgb(base, ac, 0.08f);
		out->edge = scale_rgb(out->body, 0.56f);
		out->accent1 = mix_rgb(ac, hi, 0.16f);
		out->accent2 = mix_rgb(ac, cool, 0.28f);
		out->led = (hf_rgb)RGB(234, 54, 46);
		out->battery_label = false;
		return;
	}
	out->body = (hf_rgb)RGB(22, 22, 25);
	out->edge = (hf_rgb)RGB(12, 12, 14);
	out->accent1 = (hf_rgb)RGB(120, 140, 186);
	out->accent2 = (hf_rgb)RGB(168, 96, 148);
	out->led = (hf_rgb)RGB(234, 54, 46);
	out->battery_label = false;
}
