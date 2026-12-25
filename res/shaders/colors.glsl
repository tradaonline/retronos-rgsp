// SPDX-License-Identifier: GPL-3.0-only
//
// The Game Boy Color's and the first Game Boy Advance's screens: the panel's
// measured colours, dull as it was with no light behind it, and its grid.
//
// From Authentic LCD shaders, Copyright Prashant Vaibhav, GPL-3.0
// (https://github.com/pvaibhav/authentic-shaders, nextui/src/shaders.py and
// authentic.py at f23fb4f), changed for Retronos on 2026-12-25: the original's
// two passes are one here, the first one's sums done where the second read
// them; the gap keeps its width at a scale that is not whole; and Strength.
// The colours are fitted to Pokefan531's measurements, the Color's to BGB's
// "GBC reality" too.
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

// Each channel's 5-bit code's light, the panel's matrix, its reflector's white
// and its black, all linear. GAP: how dark the gaps between columns and rows
// are. GRAIN: the reflector's sparkle through the filters, a still one.
#if defined(GBC)
const float RAMP_R[32] = float[32](
	0.0, 0.000493, 0.001963, 0.006585, 0.014311, 0.026549, 0.052842, 0.089194,
	0.119264, 0.157281, 0.193972, 0.242796, 0.267358, 0.302125, 0.329729, 0.358654,
	0.409826, 0.464741, 0.511398, 0.560499, 0.598942, 0.632043, 0.666117, 0.70117,
	0.737205, 0.781751, 0.812241, 0.851252, 0.923993, 0.9743, 0.991393, 1.0);
const float RAMP_G[32] = float[32](
	0.0, 0.002733, 0.007982, 0.020388, 0.037208, 0.060067, 0.102402, 0.153641,
	0.19244, 0.238464, 0.280542, 0.333859, 0.359747, 0.395499, 0.423225, 0.451724,
	0.500915, 0.55219, 0.594687, 0.638477, 0.672161, 0.700775, 0.72988, 0.759474,
	0.789552, 0.826281, 0.85115, 0.882663, 0.940575, 0.980024, 0.993323, 1.0);
const float RAMP_B[32] = float[32](
	0.0, 0.003999, 0.0109, 0.026209, 0.04601, 0.072016, 0.11862, 0.173377,
	0.214027, 0.261571, 0.304517, 0.358344, 0.384275, 0.41989, 0.447367, 0.475488,
	0.523763, 0.573757, 0.614965, 0.657229, 0.68961, 0.717036, 0.744859, 0.773075,
	0.801681, 0.836516, 0.860046, 0.889799, 0.9443, 0.981301, 0.993752, 1.0);
const mat3 RESPONSE = mat3(
	0.22117, 0.02148, 0.02484,
	0.037613, 0.174691, 0.021178,
	-0.017649, 0.065146, 0.143728);
const vec3 WHITE = vec3(0.242796, 0.267358, 0.197516);
const vec3 BLACK = vec3(0.001687, 0.006041, 0.007751);
const vec3 LEAST = vec3(0.0, 0.0, 0.0);
const vec2 GAP = vec2(0.6, 0.85);
const float GRAIN = 0.03;
#elif defined(GBA)
const float RAMP_R[32] = float[32](
	0.0, 0.000057, 0.000262, 0.000805, 0.001963, 0.006041, 0.013473, 0.027755,
	0.044553, 0.060032, 0.082414, 0.106156, 0.133209, 0.154152, 0.176774, 0.20471,
	0.230998, 0.259027, 0.288816, 0.320382, 0.358654, 0.399293, 0.442323, 0.487765,
	0.541798, 0.598942, 0.659224, 0.708298, 0.789314, 0.875138, 0.948965, 1.0);
const float RAMP_G[32] = float[32](
	0.0, 0.000057, 0.000262, 0.000805, 0.001963, 0.006041, 0.013473, 0.027755,
	0.044553, 0.060032, 0.082414, 0.106156, 0.133209, 0.154152, 0.176774, 0.20471,
	0.230998, 0.259027, 0.288816, 0.320382, 0.358654, 0.399293, 0.442323, 0.487765,
	0.541798, 0.598942, 0.659224, 0.708298, 0.789314, 0.875138, 0.948965, 1.0);
const float RAMP_B[32] = float[32](
	0.0, 0.000057, 0.000262, 0.000805, 0.001963, 0.006041, 0.013473, 0.027755,
	0.044553, 0.060032, 0.082414, 0.106156, 0.133209, 0.154152, 0.176774, 0.20471,
	0.230998, 0.259027, 0.288816, 0.320382, 0.358654, 0.399293, 0.442323, 0.487765,
	0.541798, 0.598942, 0.659224, 0.708298, 0.789314, 0.875138, 0.948965, 1.0);
const mat3 RESPONSE = mat3(
	0.165707, 0.026914, 0.045737,
	0.041095, 0.143873, 0.060899,
	-0.022437, 0.060632, 0.143156);
const vec3 WHITE = vec3(0.213011, 0.266982, 0.288944);
const vec3 BLACK = vec3(0.006208, 0.007399, 0.008751);
const vec3 LEAST = vec3(0.006208, 0.007399, 0.008751);
const vec2 GAP = vec2(0.45, 0.2);
const float GRAIN = 0.0;
#endif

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
	// The code is a channel's top 5 bits; the core's own colour correction is
	// off while this is on (diatom_options_look)
	ivec3 code = ivec3(texture(u_tex, (m + 0.5 + u_origin) / u_size).rgb * 255.0 + 0.5) >> 3;
	vec3 c = clamp(RESPONSE * vec3(RAMP_R[code.r], RAMP_G[code.g], RAMP_B[code.b]) + BLACK, LEAST, WHITE);
	// Lit so that with its gaps a pixel averages to the measured colour
	vec2 dark = GAP * room, thin = min(u_inv, 1.0);
	float grid = thin.x * (1.0 - thin.y) * dark.x + thin.y * (1.0 - thin.x) * dark.y
	           + thin.x * thin.y * max(dark.x, dark.y);
	// One screen pixel in ten, by an integer hash of its place
	uvec2 at = uvec2(ivec2(floor(q * u_scale)));
	uint h = at.x * 0x8da6b343u ^ at.y * 0xd8163841u;
	bool spark = (h ^ (h >> 15)) * 0x2c1b3c6du >= 0xe6666666u;
	float light = (spark ? 1.0 + 9.0 * GRAIN : 1.0 - GRAIN) / (1.0 - grid);
	c = min(BLACK + (c - BLACK) * light, vec3(1.0));
	c = mix(c, BLACK, max(g.x * GAP.x, g.y * GAP.y));
	c = pow(max(c, vec3(0.0)), vec3(1.0 / 2.2));
#ifdef SOFT
	// Under 100%: toward the game's own picture as Sharp-Shimmerless draws it
	vec2 px = q * u_scale, tl = floor(px), br = ceil(px);
	vec2 t_tl = floor(u_inv * tl), t_br = floor(u_inv * br);
	vec2 t = t_br + 0.5 - (1.0 - step(t_br, t_tl)) * (u_scale * t_br - tl);
	c = mix(texture(u_tex, (t + u_origin) / u_size).rgb, c, u_strength);
#endif
	o_color = vec4(c, 1.0);
}
