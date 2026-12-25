// SPDX-License-Identifier: GPL-3.0-only
//
// The Game Boy's, the Pocket's and the Light's screens, and one after the Nokia
// 1280's: dots of ink over a lit panel, their shadow on it.
//
// From Authentic LCD shaders, Copyright Prashant Vaibhav, GPL-3.0
// (https://github.com/pvaibhav/authentic-shaders, nextui/src/shaders.py and
// authentic.py at f23fb4f), changed for Retronos on 2026-12-25: the original's
// two passes are one here, the first one's sums done where the second read
// them; the gap keeps its width at a scale that is not whole; and Strength.
// The dots are Harlequin's gameboy shader's, its dmg-3x and gb-pocket-3x
// presets (libretro glsl-shaders); the Light's colours are TWB64's.
// FROST is the pack "TrimUI Brick LCD" 1.2.1's Frost 1280, itself made from
// Authentic's Pocket.
//
// Not part of Diatom's program: it reads this file as the filter is first
// drawn (diatom/port/gles_draw.h, family_source) and puts before it the
// #version, a #define of the look and, under 100%, #define SOFT.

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

// PANEL and INK, the colours. DOTS: the ink's gain, the ink a white dot still
// holds, the share a gap takes of each neighbour's, the shadow's strength.
// GLASS: the ink's contrast, the panel's light, how much of it a dot takes.
#if defined(DMG)
const vec3 PANEL = vec3(0.631373, 0.631373, 0.0);
const vec3 INK = vec3(0.0, 0.352941, 0.666667);
const vec4 DOTS = vec4(1.153846, 0.05, 0.38, 0.2835);
const vec3 GLASS = vec3(0.7, 0.85, 0.63);
#elif defined(POCKET)
const vec3 PANEL = vec3(0.65098, 0.67451, 0.517647);
const vec3 INK = vec3(0.070588, 0.098039, 0.133333);
const vec4 DOTS = vec4(0.857143, 0.03, 0.38, 0.324);
const vec3 GLASS = vec3(0.8, 0.9, 0.76);
#elif defined(LIGHT)
const vec3 PANEL = vec3(0.0, 0.796078, 0.564706);
const vec3 INK = vec3(0.0, 0.396078, 0.313725);
const vec4 DOTS = vec4(0.857143, 0.03, 0.38, 0.324);
const vec3 GLASS = vec3(0.8, 0.9, 0.76);
#elif defined(FROST)
const vec3 PANEL = vec3(0.756863, 0.760784, 0.831373);
const vec3 INK = vec3(0.058, 0.06, 0.098);
const vec4 DOTS = vec4(1.0, 0.0, 0.45, 0.155);
#endif

// A dot's ink from its grey: white is the bare panel, black full ink. The core
// draws grey while this is on (diatom_options_look).
float ink(vec2 p) {
	float grey = dot(texture(u_tex, (p + u_origin) / u_size).rgb, vec3(1.0 / 3.0));
	return min(DOTS.x * (1.0 - grey) + DOTS.y, 1.0);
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
	vec2 room = clamp(u_scale - 1.0, 0.0, 1.0);
	vec2 g = clamp((min(hi, b + u_inv) - max(lo, b)) * u_scale, 0.0, 1.0) * room;
	// The game pixel across the nearest gap on each axis, none past the picture
	vec2 o = mix(b, b - 1.0, vec2(equal(m, b)));
	vec2 there = step(vec2(0.0), o) * step(o, u_quad - 1.0);
	float d = ink(m + 0.5);
	float col = DOTS.z * (d + there.x * ink(vec2(o.x, m.y) + 0.5));
	float row = DOTS.z * (d + there.y * ink(vec2(m.x, o.y) + 0.5));
	// Where two gaps cross there is no ink, but on FROST half of each gap's
	float a = (1.0 - g.x) * (1.0 - g.y) * d + g.x * (1.0 - g.y) * col + (1.0 - g.x) * g.y * row;
#ifdef FROST
	a += g.x * g.y * 0.5 * (col + row);
#endif
	// The shadow, a game pixel down and to the left, soft as the sampler
	// makes it, and none from past the picture; ink in front of it hides it
	vec2 s = q + vec2(1.0, -1.0);
	vec2 cover = clamp(min(s, u_quad - s) + 0.5, 0.0, 1.0);
	float shadow = min(ink(s) * cover.x * cover.y * DOTS.w * (1.0 - 0.75 * a), 1.0);
#ifdef FROST
	// Lit from behind: the ink covers the panel, whose gaps are a little darker
	vec3 c = mix(PANEL * (1.0 - 0.056 * max(g.x, g.y)) * (1.0 - shadow), INK, a);
#else
	vec3 c = INK * a * (1.0 - GLASS.x * a * a) + PANEL * (1.0 - shadow) * (GLASS.y - GLASS.z * a);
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
