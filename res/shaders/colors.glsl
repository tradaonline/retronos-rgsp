// SPDX-License-Identifier: GPL-3.0-only
//
// The Game Boy Color's and the first Game Boy Advance's screens: the panel's
// measured colours, brighter than it was with no light behind it, its grid,
// and the soft shadow a dark pixel casts on a light one.
//
// From Authentic LCD shaders, Copyright Prashant Vaibhav, GPL-3.0
// (https://github.com/pvaibhav/authentic-shaders, nextui/src/shaders.py and
// authentic.py at f23fb4f), changed for Retronos on 2026-12-25: the original's
// two passes are one here, the first one's sums done where the second read
// them; the gap keeps its width at a scale that is not whole; and Strength.
// The colours are fitted to Pokefan531's measurements, the Color's to BGB's
// "GBC reality" too. Their brighter panel and the shadow are from the pack
// "TrimUI Brick LCD" 1.2.1 (its Lime and Rainbow), itself made from Authentic;
// its search for small details round every pixel is left out, and the shadow's
// colour is worked out from one blended read rather than from a pass before.
//
// Not part of Diatom's program: it reads this file as the filter is first
// drawn (diatom/port/gles_draw.h, family_source) and puts before it the
// #version, a #define of the look and, under 100%, #define SOFT.

// Coordinates and CURVE need highp; colours are mediump, which a Mali works
// out two at a time.
precision highp float;
precision highp int;
uniform sampler2D u_tex;
uniform vec2 u_size;    // the texture, in texels
uniform vec2 u_scale;   // screen pixels a game pixel
uniform vec2 u_inv;     // 1 / u_scale
uniform vec2 u_origin;  // the picture's first texel
uniform vec2 u_quad;    // the picture, in texels
#ifdef SOFT
uniform float u_strength;
#endif
in vec2 v_src;
out vec4 o_color;

// CURVE: the square root of a channel's light, a curve through the 32 lights
// measured for its 5-bit codes: within 2 levels of 255 of each on the Color, 1
// on the Advance. DIM: a shorter one for the shadow, straight to the light.
// RESPONSE, WHITE, BLACK, LEAST: the panel's matrix, its
// reflector's white, its black and the darkest a colour is drawn, all linear. PAPER: what white comes to, for the ink. GAP: how dark the
// gaps between columns and rows are. GRAIN: the reflector's sparkle through the
// filters, a still one.
#if defined(GBC)
#define CURVE(x) (x * (1.630864 + x * (-14.146683 + x * (172.216136 + x * (-803.550659 + x * (1856.73218 + x * (-2290.872076 + x * (1447.369185 - x * 368.387647))))))))
#define DIM(x) (x * (0.2201 + x * (2.1285 - x * 1.3693)))
const mediump mat3 RESPONSE = mat3(
	0.641388, 0.056941, 0.087286,
	0.109077, 0.463082, 0.074418,
	-0.051182, 0.172693, 0.505052);
const mediump vec3 WHITE = vec3(0.704283, 0.697716, 0.671757);
const mediump vec3 BLACK = vec3(0.005, 0.005, 0.005);
const mediump vec3 LEAST = vec3(0.0, 0.0, 0.0);
const mediump vec3 PAPER = vec3(0.704283, 0.697716, 0.671757);
const mediump vec2 GAP = vec2(0.6, 0.85);
const mediump float GRAIN = 0.03;
#elif defined(GBA)
#define CURVE(x) (x * (-0.434646 + x * (8.805496 + x * (-20.313511 + x * (19.899961 - x * 6.951304)))))
#define DIM(x) (x * (0.0385 + x * (0.4983 + x * 0.4733)))
const mediump mat3 RESPONSE = mat3(
	0.198242, 0.009492, 0.024496,
	0.011923, 0.178481, 0.020612,
	-0.0258, 0.043446, 0.204684);
const mediump vec3 WHITE = vec3(0.213011, 0.266982, 0.288944);
const mediump vec3 BLACK = vec3(0.006208, 0.007399, 0.008751);
const mediump vec3 LEAST = vec3(0.006208, 0.007399, 0.008751);
const mediump vec3 PAPER = vec3(0.190573, 0.238818, 0.258543);
const mediump vec2 GAP = vec2(0.45, 0.2);
const mediump float GRAIN = 0.0;
#endif
const mediump vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

// The light of a colour of 0 to 1. Worked out and not looked up in an array of
// the 32: indexed by what a texel says, one is copied to each thread's own
// memory, which the RG SP's Mali-G31 ran out of (GL_OUT_OF_MEMORY, nothing
// drawn), and picking the numbers by a code's bits took longer than a frame.
mediump vec3 lit(vec3 x) {
	highp vec3 r = max(CURVE(x), 0.0);
	mediump vec3 root = r;
	return root * root;
}

mediump vec3 panel(mediump vec3 light) {
	return clamp(RESPONSE * light + BLACK, LEAST, WHITE);
}

// How dark a colour stands on the panel: white almost nothing
mediump float ink(mediump float grey) {
	return 0.857143 * (1.0 - clamp(grey, 0.0, 1.0)) + 0.03;
}

void main() {
	// q, the point in the picture's texels; m, the game pixel it is in; g, how
	// much of this screen pixel is the dark gap along a game pixel's top and
	// left edge, one screen pixel wide. The original steps to it at whole
	// scales; its share is the same there, and one width at any other. Under
	// 2x there is no room for it and it fades, to none at 1x.
	vec2 q = v_src - u_origin;
	vec2 m = clamp(floor(q), vec2(0.0), u_quad - 1.0);
	vec2 lo = q - 0.5 * u_inv, hi = q + 0.5 * u_inv, b = floor(hi);
	mediump vec2 room = clamp(u_scale - 1.0, 0.0, 1.0);
	mediump vec2 g = clamp((min(hi, b + u_inv) - max(lo, b)) * u_scale, 0.0, 1.0) * room;
	// The code is a channel's top 5 bits; the core's own colour correction is
	// off while this is on (diatom_options_look)
	vec3 code = floor((texture(u_tex, (m + 0.5 + u_origin) / u_size).rgb * 255.0 + 0.5) / 8.0);
	mediump vec3 own = panel(lit(code / 31.0));
	// Lit so that with its gaps a pixel averages to the measured colour
	mediump vec2 dark = GAP * room, thin = min(u_inv, 1.0);
	mediump float grid = thin.x * (1.0 - thin.y) * dark.x + thin.y * (1.0 - thin.x) * dark.y
	           + thin.x * thin.y * max(dark.x, dark.y);
#ifdef GBC
	// One screen pixel in ten, by an integer hash of its place
	uvec2 at = uvec2(ivec2(floor(q * u_scale)));
	uint h = at.x * 0x8da6b343u ^ at.y * 0xd8163841u;
	bool spark = (h ^ (h >> 15)) * 0x2c1b3c6du >= 0xe6666666u;
#else
	const bool spark = false;
#endif
	mediump float high = (1.0 + 9.0 * GRAIN) / (1.0 - grid);
#ifdef GBC
	// A bright colour's sparkle stays within what the screen can show
	high = mix(high, 1.4, smoothstep(0.54, 0.7, max(own.r, max(own.g, own.b))));
#endif
	mediump vec3 c = min(BLACK + (own - BLACK) * (spark ? high : (1.0 - GRAIN) / (1.0 - grid)), vec3(1.0));
	c = mix(c, BLACK, max(g.x * GAP.x, g.y * GAP.y));
	// The shadow, a game pixel down and to the left, soft as the sampler makes
	// it, none from past the picture: mostly where a dark pixel stands by a
	// lighter one, hidden by ink in front of it, less so in a gap
	vec2 s = q + vec2(1.0, -1.0);
	mediump vec2 cover = clamp(min(s, u_quad - s) + 0.5, 0.0, 1.0);
	mediump vec3 seen = texture(u_tex, (s + u_origin) / u_size).rgb, thrown = DIM(seen);
	// Its grey straight from the light, the matrix and LUMA in one
	mediump float paper = dot(PAPER - BLACK, LUMA);
	mediump float over = ink(dot(thrown, LUMA * RESPONSE) / paper), front = ink(dot(own - BLACK, LUMA) / paper);
	mediump float shadow = mix(over, max(over - front, 0.0), 0.9) * cover.x * cover.y * 0.72
	             * (1.0 - 0.55 * front * (1.0 - max(g.x, g.y))) * min(room.x, room.y);
	c = max(BLACK + (c - BLACK) * (1.0 - shadow), BLACK);
	c = pow(c, vec3(1.0 / 2.2));
#ifdef GBA
	// A lighter, more neutral white and a little more light in the middle, then
	// the darkest colours down to black
	mediump float tone = dot(clamp((own - BLACK) / (PAPER - BLACK), 0.0, 1.0), LUMA);
	c = min(c * vec3(1.566255, 1.406042, 1.334468) * (1.0 + 0.22 * tone * (1.0 - tone)), vec3(1.0));
	mediump float y = dot(c, LUMA);
	c = max(c * (0.8 + 0.2 * smoothstep(0.19, 0.49, y)) - 0.28 * max(0.32 - y, 0.0), vec3(0.0));
#endif
#ifdef SOFT
	// Under 100%: toward the game's own picture as Sharp-Shimmerless draws it
	vec2 px = q * u_scale, tl = floor(px), br = ceil(px);
	vec2 t_tl = floor(u_inv * tl), t_br = floor(u_inv * br);
	vec2 t = t_br + 0.5 - (1.0 - step(t_br, t_tl)) * (u_scale * t_br - tl);
	c = mix(texture(u_tex, (t + u_origin) / u_size).rgb, c, u_strength);
#endif
	o_color = vec4(c, 1.0);
}
