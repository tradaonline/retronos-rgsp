/* SPDX-License-Identifier: GPL-3.0-only */
/* A stick's gauge (src/ds/gauge.h). */
#include "ds/gauge.h"

#include <math.h>

#include "theme.h"
#include "ui.h"

#define PI_F 3.14159265f
#define WAYS 8

static SDL_Color role(ds_rgb c, float op)
{
	return ui_col(c, (Uint8)(op * 255.0f + 0.5f));
}

static void tris(SDL_Renderer *r, const SDL_Vertex *v, int nv, const int *idx, int ni)
{
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(r, NULL, v, nv, idx, ni);
}

/* A disc, a fan of `n` sides about its middle */
static void disc(SDL_Renderer *r, float cx, float cy, float rad, SDL_Color c)
{
	enum { N = 32 };
	SDL_Vertex v[N + 1];
	int idx[N * 3], i;

	if (rad <= 0.0f || c.a == 0) return;
	v[0] = (SDL_Vertex){ { cx, cy }, c, { 0, 0 } };
	for (i = 0; i < N; i++) {
		const float t = 2.0f * PI_F * (float)i / N;

		v[1 + i] = (SDL_Vertex){ { cx + cosf(t) * rad, cy + sinf(t) * rad }, c, { 0, 0 } };
		idx[i * 3] = 0;
		idx[i * 3 + 1] = 1 + i;
		idx[i * 3 + 2] = 1 + (i + 1) % N;
	}
	tris(r, v, N + 1, idx, N * 3);
}

/* A band `w` wide about (cx, cy), its middle at radius `rad`, from a0 to a1
 * (radians, 0 to the right, clockwise on the screen), its ends square */
static void band(SDL_Renderer *r, float cx, float cy, float rad, float a0, float a1, float w, SDL_Color c)
{
	enum { N = 48 };
	SDL_Vertex v[2 * (N + 1)];
	int idx[N * 6], i, n;

	if (c.a == 0 || a1 <= a0) return;
	/* As many steps as the arc needs: a whole turn N */
	n = (int)ceilf((a1 - a0) / (2.0f * PI_F) * N);
	if (n < 1) n = 1;
	if (n > N) n = N;
	for (i = 0; i <= n; i++) {
		const float a = a0 + (a1 - a0) * (float)i / (float)n, ca = cosf(a), sa = sinf(a);

		v[2 * i] = (SDL_Vertex){ { cx + ca * (rad - w / 2), cy + sa * (rad - w / 2) }, c, { 0, 0 } };
		v[2 * i + 1] = (SDL_Vertex){ { cx + ca * (rad + w / 2), cy + sa * (rad + w / 2) }, c, { 0, 0 } };
	}
	for (i = 0; i < n; i++) {
		int *q = &idx[i * 6];

		q[0] = 2 * i; q[1] = 2 * i + 1; q[2] = 2 * i + 2;
		q[3] = 2 * i + 1; q[4] = 2 * i + 3; q[5] = 2 * i + 2;
	}
	tris(r, v, 2 * (n + 1), idx, n * 6);
}

/* A line `w` wide from (x0, y0) to (x1, y1); round ends where `round` */
static void line(SDL_Renderer *r, float x0, float y0, float x1, float y1, float w, bool round, SDL_Color c)
{
	const float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	SDL_Vertex v[4];
	static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
	float nx, ny;

	if (l <= 0.0f || c.a == 0) return;
	nx = -dy / l * w / 2;
	ny = dx / l * w / 2;
	v[0] = (SDL_Vertex){ { x0 + nx, y0 + ny }, c, { 0, 0 } };
	v[1] = (SDL_Vertex){ { x1 + nx, y1 + ny }, c, { 0, 0 } };
	v[2] = (SDL_Vertex){ { x1 - nx, y1 - ny }, c, { 0, 0 } };
	v[3] = (SDL_Vertex){ { x0 - nx, y0 - ny }, c, { 0, 0 } };
	tris(r, v, 4, idx, 6);
	if (round) {
		disc(r, x0, y0, w / 2, c);
		disc(r, x1, y1, w / 2, c);
	}
}

/* The way a bin is in: the nearest of the eight to its middle */
static int way_of_bin(int b, int n)
{
	const float a = ((float)b + 0.5f) * 2.0f * PI_F / (float)n;

	return (int)floorf(a / (PI_F / 4) + 0.5f) % WAYS;
}

static float capped(float v)
{
	return v < DS_GAUGE_PAST ? v : DS_GAUGE_PAST;
}

void ds_ring_fill(SDL_Renderer *r, float cx, float cy, float rad, float stroke, float fill,
                  SDL_Color c)
{
	const float a0 = -PI_F / 2, a1 = a0 + 2.0f * PI_F * (fill < 1 ? fill : 1);

	if (fill <= 0.0f) return;
	band(r, cx, cy, rad, a0, a1, stroke, c);
	disc(r, cx + cosf(a0) * rad, cy + sinf(a0) * rad, stroke / 2, c);
	disc(r, cx + cosf(a1) * rad, cy + sinf(a1) * rad, stroke / 2, c);
}

void ds_gauge_draw(SDL_Renderer *r, const ds_gauge *g)
{
	const ds_theme *t = theme();
	const float cx = g->cx, cy = g->cy, R = g->R, op = g->op;
	const float circ = 2.0f * PI_F * R;
	int k, b;

	if (op <= 0.0f || R <= 0.0f) return;
	/* Try It's run line: the band past it, where a game runs */
	if (g->run > 0.0f) {
		band(r, cx, cy, R * (1.0f + g->run) / 2, 0.0f, 2.0f * PI_F, R * (1.0f - g->run), role(t->track, op));
		band(r, cx, cy, R * g->run, 0.0f, 2.0f * PI_F, DS_GAUGE_EDGE, role(t->text_dim, op));
	}
	/* Full scale, dashed: whole dashes round, as many as fit */
	{
		const int n = (int)(circ / (DS_GAUGE_DASH + DS_GAUGE_GAP));
		const float step = 2.0f * PI_F / (float)(n > 0 ? n : 1);
		const float dash = step * DS_GAUGE_DASH / (DS_GAUGE_DASH + DS_GAUGE_GAP);

		for (k = 0; k < n; k++)
			band(r, cx, cy, R, step * (float)k, step * (float)k + dash, DS_GAUGE_EDGE, role(t->edge, op));
	}
	/* The middle */
	line(r, cx - DS_GAUGE_CROSS / 2, cy, cx + DS_GAUGE_CROSS / 2, cy, DS_GAUGE_EDGE, false, role(t->text_dim, op));
	line(r, cx, cy - DS_GAUGE_CROSS / 2, cx, cy + DS_GAUGE_CROSS / 2, DS_GAUGE_EDGE, false, role(t->text_dim, op));
	/* The outline: each bin to the next where both were reached, in its
	 * way's color */
	if (g->bins && g->nbins > 1) {
		for (b = 0; b < g->nbins; b++) {
			const int nb = (b + 1) % g->nbins;
			const float v = capped(g->bins[b]), w = capped(g->bins[nb]);
			const float a0 = ((float)b + 0.5f) * 2.0f * PI_F / (float)g->nbins;
			const float a1 = ((float)nb + 0.5f) * 2.0f * PI_F / (float)g->nbins;
			const int way = way_of_bin(b, g->nbins);
			const bool on = g->steady && g->steady[way];

			if (g->bins[b] <= 0.0f || g->bins[nb] <= 0.0f) continue;
			line(r, cx + cosf(a0) * v * R, cy + sinf(a0) * v * R, cx + cosf(a1) * w * R, cy + sinf(a1) * w * R,
			     DS_GAUGE_OUTLINE, true, role(on ? t->accent_ink : t->text_soft, op));
		}
	}
	if (g->marks)
		for (k = 0; k < WAYS; k++) {
			const float a = (float)k * PI_F / 4;
			const bool on = g->steady && g->steady[k];

			if (g->four && k % 2) continue;
			disc(r, cx + cosf(a) * R, cy + sinf(a) * R, DS_GAUGE_MARK, role(on ? t->accent_ink : t->edge, op));
		}
	/* The wait, filling from the top, clockwise */
	if (g->wait > 0.0f) {
		const float rad = R + DS_GAUGE_WAIT_OUT, a0 = -PI_F / 2, a1 = a0 + 2.0f * PI_F * (g->wait < 1 ? g->wait : 1);
		const SDL_Color c = role(g->wait_hold ? t->accent_ink : t->text_dim, op);

		band(r, cx, cy, rad, a0, a1, DS_GAUGE_WAIT, c);
		disc(r, cx + cosf(a0) * rad, cy + sinf(a0) * rad, DS_GAUGE_WAIT / 2, c);
		disc(r, cx + cosf(a1) * rad, cy + sinf(a1) * rad, DS_GAUGE_WAIT / 2, c);
	}
	if (g->dot) {
		const float dot = g->run > 0.0f ? DS_GAUGE_DOT_TRY : DS_GAUGE_DOT;
		float dx = g->px, dy = g->py, m = sqrtf(dx * dx + dy * dy);

		if (m > DS_GAUGE_PAST) {
			dx *= DS_GAUGE_PAST / m;
			dy *= DS_GAUGE_PAST / m;
		}
		disc(r, cx + dx * R, cy + dy * R, dot + DS_GAUGE_DOT_RIM, role(t->surface, op));
		disc(r, cx + dx * R, cy + dy * R, dot, role(t->accent_ink, op));
	}
}
