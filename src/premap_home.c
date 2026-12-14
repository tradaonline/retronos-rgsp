/* SPDX-License-Identifier: GPL-3.0-only */
/* The home's cores for Diatom to map ahead (src/premap.h): gathered from the
 * shelves as they are, and said as PREMAP from the home's loop. */
#include "app.h"
#include "db.h"
#include "favorites.h"
#include "homesys.h"
#include "platform.h"
#include "premap.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* Cores at or above 8 MiB (e.g. FBNeo, MAME, Flycast, PPSSPP, Genesis Plus GX)
 * stay unmapped at Home start to keep idle RAM low and boot fast; they are
 * added to PREMAP when their system folder is opened (premap_system_say). */
#define PREMAP_HEAVY_BYTES (8ULL * 1024ULL * 1024ULL)

/* Gathered again at the next pass after any change to the home (a scan,
 * Home Systems, a core chosen), and said when it is not what the Diatom of
 * this connection was last told */
static bool        g_dirty = true;
static premap_list g_want, g_said, g_opened;
static bool        g_said_ok;
static unsigned    g_said_gen;

static bool core_is_heavy(const char *core)
{
	char path[512];
	struct stat st;

	if (!core || !core[0]) return false;
	snprintf(path, sizeof path, "%s/cores/%s_libretro.so", P_ROOT, core);
	return stat(path, &st) == 0 && (unsigned long long)st.st_size >= PREMAP_HEAVY_BYTES;
}

void premap_home_changed(void)
{
	g_dirty = true;
}

/* A game's core of its own (core.<TAG>.<file>) on a system with more than
 * one: what core_game_get answers, for a game still on its shelf. Read by
 * each such system's keys, one walk of the database apiece, rather than by
 * every game asked one at a time. The systems on the home first, then the
 * ones turned off it, whose games on Recents and Favorites are mapped too
 * (src/premap.h). */
#define OWN_MAX 64
typedef struct {
	int  sys;
	char file[LIB_PATH];
	char core[CFG_STR];
} own_core;

static own_core g_own[OWN_MAX];
static int      g_nown;

typedef struct {
	app        *a;
	int         sys;
	size_t      skip;      /* the key's prefix, "core.<TAG>." */
} own_walk;

static bool own_key(const char *key, const char *value, void *ctx)
{
	own_walk *w = ctx;
	const system_cfg *s = &w->a->sys.systems[w->sys];
	const game_list *l = sys_games(&w->a->view[w->sys]);
	const char *file = key + w->skip;
	char core[CFG_STR];
	int i;

	(void)value;
	if (g_nown >= OWN_MAX) return false;
	if (!*file || !core_game_get(s, file, core, sizeof core) || !strcmp(core, s->core)) return true;
	for (i = 0; i < l->count; i++)
		if (!strcmp(l->items[i].file, file)) break;
	if (i >= l->count) return true;      /* a game gone from the card */
	g_own[g_nown].sys = w->sys;
	snprintf(g_own[g_nown].file, sizeof g_own[0].file, "%s", file);
	snprintf(g_own[g_nown].core, sizeof g_own[0].core, "%s", core);
	g_nown++;
	return true;
}

static const char *own_of(int sys, const char *file)
{
	int i;

	for (i = 0; i < g_nown; i++)
		if (g_own[i].sys == sys && !strcmp(g_own[i].file, file)) return g_own[i].core;
	return NULL;
}

/* The games of a group shelf of the home (Recents, Favorites), as the shelf
 * has them, into `out` from `n`; its new count */
static int group_games(app *a, const char *tag, premap_game *out, int n, int cap)
{
	int i, k;

	for (i = 0; i < a->sys.count; i++) {
		const sysview *v = &a->view[i];

		if (!v->owner || strcmp(a->sys.systems[i].tag, tag)) continue;
		for (k = 0; k < v->list.count && n < cap; k++) {
			out[n].sys = v->owner[k];
			out[n].core = own_of(v->owner[k], v->list.items[k].file);
			n++;
		}
		break;
	}
	return n;
}

static void gather(app *a, premap_list *out)
{
	static premap_sys sys[CFG_MAX_SYSTEMS];
	static premap_game first[HOMESYS_RECENTS + FAV_MAX], own[OWN_MAX];
	int i, n = sys_kept(a), nfirst = 0, homes = 0;

	if (n > CFG_MAX_SYSTEMS) n = CFG_MAX_SYSTEMS;
	g_nown = 0;
	for (i = 0; i < n; i++) {
		const system_cfg *s = &a->sys.systems[i];

		/* On the home: before sys.count (the systems turned off are after
		 * it, app.parked), and a system's shelf, not a group's or MP4's */
		sys[i] = (premap_sys){ s->tag, s->core, i < a->sys.count && !a->view[i].owner && !is_mp4(s) };
		homes += sys[i].home;
		if (!a->view[i].owner && !is_mp4(s) && cfg_core_count(s) > 1) {
			char prefix[CFG_STR + 8];
			own_walk w = { a, i, 0 };

			w.skip = (size_t)snprintf(prefix, sizeof prefix, "core.%s.", s->tag);
			db_each_prefix(db_dev(), prefix, own_key, &w);
		}
	}
	nfirst = group_games(a, HOMESYS_RECENT, first, nfirst, (int)(sizeof first / sizeof first[0]));
	nfirst = group_games(a, HOMESYS_FAV, first, nfirst, (int)(sizeof first / sizeof first[0]));
	premap_list full;
	int deferred = 0;

	for (i = 0; i < g_nown; i++) own[i] = (premap_game){ g_own[i].sys, g_own[i].core };
	premap_build(&full, sys, n, first, nfirst, own, g_nown);
	premap_clear(out);
	{
		const char *p = full.names;

		while (*p) {
			const char *c = strchr(p, ',');
			size_t len = c ? (size_t)(c - p) : strlen(p);
			char name[CFG_STR];

			if (len > 0 && len < sizeof name) {
				memcpy(name, p, len);
				name[len] = '\0';
				if (!core_is_heavy(name) || premap_has(&g_opened, name))
					premap_add(out, name);
				else
					deferred++;
			}
			if (!c) break;
			p = c + 1;
		}
	}
	fprintf(stderr, "premap: %s (%d core%s for the %d system%s on the home)\n",
	        out->n ? out->names : "none", out->n, out->n == 1 ? "" : "s", homes, homes == 1 ? "" : "s");
	if (deferred)
		fprintf(stderr, "premap: deferred %d heavy core%s until folder open\n",
		        deferred, deferred == 1 ? "" : "s");
}

static bool open_if_heavy(const char *core)
{
	if (!core || !core[0] || !core_is_heavy(core) || premap_has(&g_opened, core))
		return false;
	return premap_add(&g_opened, core);
}

void premap_system_say(app *a, int sys_idx)
{
	const system_cfg *s;
	bool added = false;

	if (!a || sys_idx < 0 || sys_idx >= a->sys.count) return;
	if (a->view[sys_idx].owner) return;
	s = &a->sys.systems[sys_idx];
	if (is_mp4(s)) return;
	if (open_if_heavy(s->core)) added = true;
	for (int i = 0; i < g_nown; i++)
		if (g_own[i].sys == sys_idx && open_if_heavy(g_own[i].core)) added = true;
	if (!added) return;
	g_dirty = true;
	premap_home_say(a);
}

void premap_home_say(app *a)
{
	unsigned gen = plat_resident_generation();

	if (g_said_ok && gen != g_said_gen) {
		premap_clear(&g_opened);
		g_dirty = true;
	}
	if (g_dirty) {
		gather(a, &g_want);
		g_dirty = false;
	}
	/* Said already to the Diatom of this connection. A new one (restarted for
	 * a language, after a crash) is told again: it has mapped nothing. */
	if (g_said_ok && gen == g_said_gen && !strcmp(g_want.names, g_said.names)) return;
	/* Not sent, no Diatom to take it yet: tried again at the next pass, as
	 * the sound's route is (aout_route.c). Remembered as said only once it
	 * went. */
	if (!plat_resident_line("PREMAP\tcores=%s", g_want.names)) return;
	g_said = g_want;
	g_said_ok = true;
	g_said_gen = plat_resident_generation();
}
