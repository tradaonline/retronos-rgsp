/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM told to bring RetroAchievements again (rommra.h) */
#include "rommra.h"

#include "cheevos.h"
#include "db.h"
#include "net.h"
#include "raqueue.h"
#include "romm.h"
#include "rommcat.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define K_DUE "romm.ra.due"

static pthread_t  g_th;
static bool       g_on;
static atomic_int g_http = -1;   /* -1 running, else the answer (0: none) */
static char       g_url[ROMM_URL_MAX + 64], g_hdr[ROMM_TOKEN_MAX + 32];

void rommra_due(void)
{
	if (!db_set_int(db_dev(), K_DUE, 1)) fprintf(stderr, "romm: RetroAchievements refresh not marked\n");
}

bool rommra_is_due(void)
{
	return db_get_int(db_dev(), K_DUE, 0) == 1;
}

static void *ra_main(void *arg)
{
	net_call_req r = { .method = "POST", .url = g_url, .header = g_hdr, .json = "{\"incremental\":true}",
	                   .timeout_s = ROMM_TIMEOUT_S };
	int http = 0;

	(void)arg;
	net_call(&r, NULL, 0, &http);
	memset(g_hdr, 0, sizeof g_hdr);
	atomic_store(&g_http, http);
	return NULL;
}

bool rommra_step(void)
{
	int game, id;

	if (g_on || !rommra_is_due() || !net_online() || !romm_paired()) return false;
	/* RetroAchievements first: what RomM would bring must be there */
	if (ra_flush_in_flight() || chv_pending_at(0, &game, &id)) return false;
	if (!rommcat_when()) rommcat_load();
	if (!rommcat_ra_user()[0]) {
		/* No name linked on RomM, as the catalog last had it: nothing for
		 * RomM to bring. Its next refresh says again. */
		db_del(db_dev(), K_DUE);
		return false;
	}
	if (!romm_ra_refresh_url(romm_server(), rommcat_user_id(), g_url, sizeof g_url) ||
	    !romm_auth_header(g_hdr, sizeof g_hdr))
		return false;
	atomic_store(&g_http, -1);
	if (pthread_create(&g_th, NULL, ra_main, NULL) != 0) {
		memset(g_hdr, 0, sizeof g_hdr);
		return false;
	}
	g_on = true;
	return true;
}

bool rommra_busy(void) { return g_on; }

void rommra_poll(void)
{
	int http;

	if (!g_on || (http = atomic_load(&g_http)) < 0) return;
	pthread_join(g_th, NULL);
	g_on = false;
	/* Asked; or RomM will not (no name linked, 404; a pairing made before
	 * the launcher asked for me.write, 403): the next unlock marks it again */
	if (http == 202 || http == 200 || http == 404 || http == 403 || http == 401) {
		db_del(db_dev(), K_DUE);
		fprintf(stderr, "romm: RetroAchievements refresh %s (HTTP %d)\n",
		        http == 404 ? "not wanted: no name linked"
		        : http >= 401 ? "refused: pair again for it" : "asked", http);
	} else {
		fprintf(stderr, "romm: RetroAchievements refresh not asked (HTTP %d), kept for later\n", http);
	}
}
