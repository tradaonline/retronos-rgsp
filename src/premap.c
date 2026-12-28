/* SPDX-License-Identifier: GPL-3.0-only */
/* The cores Diatom maps ahead: src/premap.h says which and why. */
#include "premap.h"

#include <string.h>

void premap_clear(premap_list *l)
{
	l->names[0] = '\0';
	l->n = 0;
}

bool premap_has(const premap_list *l, const char *core)
{
	size_t n = strlen(core);
	const char *p = l->names;

	while (*p) {
		size_t len = strcspn(p, ",");

		if (len == n && !strncmp(p, core, n)) return true;
		p += len;
		if (*p) p++;
	}
	return false;
}

/* A libretro core's name, which Diatom maps as <cores>/<name>_libretro.so:
 * not a port, nor a program run through a script (src/app.h's PORT_CORE and
 * RUN_PREFIX), nor anything with a comma, a path or a space in it */
static bool core_name(const char *core)
{
	const char *c;

	if (!core || !*core || *core == '.' || !strcmp(core, "port") ||
	    !strncmp(core, "run:", 4) || !strncmp(core, "app:", 4))
		return false;
	for (c = core; *c; c++)
		if (*c == ',' || *c == '/' || *c == '\\' || (unsigned char)*c <= ' ') return false;
	return true;
}

bool premap_add(premap_list *l, const char *core)
{
	size_t at = strlen(l->names), n;

	if (!core_name(core) || premap_has(l, core)) return false;
	n = strlen(core);
	if (at + (at ? 1 : 0) + n + 1 > sizeof l->names) return false;
	/* Measured to fit just above, so copied whole */
	if (at) l->names[at++] = ',';
	memcpy(l->names + at, core, n + 1);
	l->n++;
	return true;
}

/* A game's core: its own, else its system's; NULL for a game of no system
 * here */
static const char *game_core(const premap_sys *sys, int nsys, const premap_game *g)
{
	if (g->sys < 0 || g->sys >= nsys) return NULL;
	return g->core && *g->core ? g->core : sys[g->sys].core;
}

void premap_build(premap_list *out, const premap_sys *sys, int nsys,
                  const premap_game *first, int nfirst,
                  const premap_game *own, int nown)
{
	int i, k;

	premap_clear(out);
	/* Recents' and Favorites' games, a system turned off the home or not:
	 * it keeps its games there, one press from a start (#621) */
	for (i = 0; i < nfirst; i++) {
		const char *c = game_core(sys, nsys, &first[i]);

		if (c) premap_add(out, c);
	}
	for (i = 0; i < nsys; i++) {
		if (!sys[i].home) continue;
		premap_add(out, sys[i].core);
		for (k = 0; k < nown; k++)
			if (own[k].sys == i) {
				const char *c = game_core(sys, nsys, &own[k]);

				if (c) premap_add(out, c);
			}
	}
}
