/* SPDX-License-Identifier: GPL-3.0-only */
#include "rommopt.h"

#include <stdio.h>

#include "db.h"

/* main.c (app.h, which this leaves out so tools/romm-check needs no SDL):
 * the way out to the internet is a phone's USB tethering */
bool net_via_phone(void);

static const char *const g_key[ROMMOPT_COUNT] = {
	"romm.opt.before", "romm.opt.after", "romm.opt.both",
	"romm.opt.backups", "romm.opt.states", "romm.opt.phone",
};
static const int g_count[ROMMOPT_COUNT] = { 2, 2, 3, 4, 2, 3 };
/* Backups' choices, by index: Keep 5 the default, as before */
static const int g_keep[4] = { 1, 3, 5, 10 };
static const int g_default[ROMMOPT_COUNT] = { 0, 0, ROMMOPT_BOTH_ASK, 2, 0, ROMMOPT_PHONE_SAVES };

/* Read once each, then kept as Save Sync changes them */
static int g_val[ROMMOPT_COUNT];
static bool g_read[ROMMOPT_COUNT];

int rommopt_choices(rommopt o)
{
	return o < ROMMOPT_COUNT ? g_count[o] : 1;
}

int rommopt_read(rommopt o, int stored)
{
	if (o >= ROMMOPT_COUNT) return 0;
	return stored >= 0 && stored < g_count[o] ? stored : g_default[o];
}

int rommopt_get(rommopt o)
{
	if (o >= ROMMOPT_COUNT) return 0;
	if (!g_read[o]) {
		g_val[o] = rommopt_read(o, db_get_int(db_dev(), g_key[o], -1));
		g_read[o] = true;
	}
	return g_val[o];
}

void rommopt_step(rommopt o, int d)
{
	int n, v;

	if (o >= ROMMOPT_COUNT) return;
	n = g_count[o];
	v = ((rommopt_get(o) + d) % n + n) % n;
	g_val[o] = v;
	if (!db_set_int(db_dev(), g_key[o], v))
		fprintf(stderr, "romm: %s not kept\n", g_key[o]);
	else
		fprintf(stderr, "romm: %s = %d\n", g_key[o], v);
}

bool rommopt_pull_saves(void) { return rommopt_get(ROMMOPT_BEFORE) == 0; }
bool rommopt_push_saves(void) { return rommopt_get(ROMMOPT_AFTER) == 0; }
int  rommopt_keep(void)       { return g_keep[rommopt_get(ROMMOPT_BACKUPS)]; }

bool rommopt_saves_now(void)
{
	return !net_via_phone() || rommopt_get(ROMMOPT_PHONE) != ROMMOPT_PHONE_NONE;
}

bool rommopt_states_now(void)
{
	if (rommopt_get(ROMMOPT_STATES) != 0) return false;
	return !net_via_phone() || rommopt_get(ROMMOPT_PHONE) == ROMMOPT_PHONE_ALL;
}
