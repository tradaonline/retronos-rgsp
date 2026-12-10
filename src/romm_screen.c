/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM's pages (src/romm_screen.h): the account and its pairing, the
 * library by system from the catalog kept on the card (src/rommcat.h), a
 * search of every system's games, what is downloading, Save Sync, and the
 * page that says why RomM could not be reached. Each is a menu_run panel,
 * so it is drawn as every list of the launcher is, at every screen's size;
 * the network is the threads' (src/romm.h, rommcat.h), polled from the
 * builds, which run every frame. */
#include "romm_screen.h"

#include "app.h"
#include "home.h"
#include "hotpanel.h"
#include "net.h"
#include "panel.h"
#include "romm.h"
#include "rommcat.h"
#include "rommdl.h"
#include "rommsave.h"
#include "search.h"
#include "wifi.h"

#include <SDL_image.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* A page of games: what a panel lists without pausing (each row is two
 * short strings); L1 and R1 turn to the next */
#define PAGE 50

/* ---- helpers --------------------------------------------------------------- */

static const system_cfg *shelf_of(app *a, const char *tag)
{
	int i;

	if (!tag) return NULL;
	for (i = 0; i < a->sys.count; i++)
		if (!strcmp(a->sys.systems[i].tag, tag)) return &a->sys.systems[i];
	return NULL;
}

static void host_of(const char *url, char *out, size_t n)
{
	const char *h = strstr(url, "://");

	snprintf(out, n, "%s", h ? h + 3 : url);
}

static void size_text(long long b, char *out, size_t n)
{
	if (b >= 1024LL * 1024 * 1024) snprintf(out, n, "%.1f GB", b / (1024.0 * 1024 * 1024));
	else if (b >= 1024 * 1024) snprintf(out, n, "%.1f MB", b / (1024.0 * 1024));
	else snprintf(out, n, "%lld KB", (b + 1023) / 1024);
}

/* ---- the pairing page ------------------------------------------------------- */

typedef struct {
	char code[40], link[ROMM_URL_MAX + 96];
	const char *said;
	bool done;
} pair_ctx;

static pair_ctx *g_pair;

static void pair_qr(app *a, const SDL_Rect *r)
{
	int side, module;

	if (!g_pair || !g_pair->link[0]) return;
	side = hotpanel_code_side(g_pair->link, 1);
	module = side > 0 ? r->h / side : 0;
	if (module < 1) return;
	hotpanel_code(a->r, r->x + (r->w - side * module) / 2, r->y, module, g_pair->link);
}

static int pair_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	pair_ctx *p = ctx;
	int n = 0;

	(void)max;
	*heading = T(S_ROMM_PAIR_HEADING);
	switch (romm_pair_poll()) {
	case ROMM_PAIR_ASKING:    p->said = T(S_ROMM_PAIR_ASKING); break;
	case ROMM_PAIR_CODE:
		snprintf(p->code, sizeof p->code, "%s", romm_pair_code());
		snprintf(p->link, sizeof p->link, "%s", romm_pair_link());
		p->said = T(S_ROMM_PAIR_WAITING);
		break;
	case ROMM_PAIR_PAIRED:    p->said = T(S_ROMM_PAIR_DONE); p->done = true; p->link[0] = '\0'; break;
	case ROMM_PAIR_DENIED:    p->said = T(S_ROMM_PAIR_DENIED); p->link[0] = '\0'; break;
	case ROMM_PAIR_EXPIRED:   p->said = T(S_ROMM_PAIR_EXPIRED); p->link[0] = '\0'; break;
	case ROMM_PAIR_NO_SERVER: p->said = T(S_ROMM_PAIR_NO_SERVER); break;
	case ROMM_PAIR_REFUSED:   p->said = T(S_ROMM_PAIR_REFUSED); break;
	default: break;
	}
	if (p->link[0]) {
		rows[n++] = (menu_row){ T(S_ROMM_PAIR_CODE), p->code, true };
		rows[n++] = (menu_row){ T(S_ROMM_PAIR_OPEN), p->link, true };
	}
	if (p->said) rows[n++] = MENU_NOTE(p->said);
	return n;
}

static menu_result pair_key(app *a, void *ctx, in_button key, int sel)
{
	pair_ctx *p = ctx;
	romm_pair_state st = romm_pair_poll();

	(void)a; (void)sel;
	if (key != IN_ACCEPT) return MENU_STAY;
	if (p->done) return MENU_DONE;
	/* A again after it ended: a new code */
	if (st != ROMM_PAIR_ASKING && st != ROMM_PAIR_CODE) {
		p->said = NULL;
		romm_pair_begin();
		return MENU_CHANGED;
	}
	return MENU_STAY;
}

static void pair_page(app *a)
{
	static pair_ctx p;

	memset(&p, 0, sizeof p);
	if (!romm_pair_begin()) return;
	g_pair = &p;
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a),
	                           .header = pair_qr, .header_h = 40 * DS_GRID },
	         pair_build, pair_key, &p);
	g_pair = NULL;
	romm_pair_stop();
}

/* ---- why RomM could not be reached ------------------------------------------------
 *
 * The steps in the order they are taken - the Wi-Fi, the server's name,
 * RomM's own answer - each with what it came to, the first that failed in
 * red words and what is after it not tried. A Try Again, Y the list kept on
 * the card, and Pair Again when it is the pairing RomM refused. */

typedef enum { REACH_BACK, REACH_AGAIN, REACH_OFFLINE, REACH_PAIR } reach_answer;

typedef struct {
	romm_err err;
	int http;
	bool offline_ok;
	char wifi[64], name[ROMM_URL_MAX], answers[64];
	reach_answer said;
} reach_ctx;

enum { RC_WIFI, RC_NAME, RC_ANSWERS, RC_RULE, RC_AGAIN, RC_OTHER };

static int reach_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	reach_ctx *r = ctx;
	int k = 0;

	(void)max;
	*heading = T(S_ROMM_REACH_HEADING);
	rows[k++] = (menu_row){ T(S_ROMM_REACH_WIFI), r->wifi, false };
	rows[k++] = (menu_row){ T(S_ROMM_REACH_NAME), r->name, false };
	rows[k++] = (menu_row){ T(S_ROMM_REACH_ANSWERS), r->answers, false };
	rows[k++] = MENU_RULE;
	rows[k++] = (menu_row){ T(S_ROMM_TRY_AGAIN), NULL, true };
	if (r->err == ROMM_E_UNPAIRED) rows[k++] = (menu_row){ T(S_ROMM_PAIR_AGAIN), NULL, true };
	else if (r->offline_ok) rows[k++] = (menu_row){ T(S_ROMM_OFFLINE_LIST), NULL, true };
	rows[k++] = MENU_NOTE(T(S_ROMM_REACH_NOTE));
	return k;
}

static menu_result reach_key(app *a, void *ctx, in_button key, int sel)
{
	reach_ctx *r = ctx;

	(void)a;
	if (key == IN_Y && r->offline_ok) { r->said = REACH_OFFLINE; return MENU_DONE; }
	if (key != IN_ACCEPT) return MENU_STAY;
	if (sel == RC_AGAIN) { r->said = REACH_AGAIN; return MENU_DONE; }
	if (sel == RC_OTHER) { r->said = r->err == ROMM_E_UNPAIRED ? REACH_PAIR : REACH_OFFLINE; return MENU_DONE; }
	return MENU_STAY;
}

static reach_answer reach_page(app *a, romm_err err, int http, bool offline_ok)
{
	static reach_ctx r;
	const char *bad = NULL;

	memset(&r, 0, sizeof r);
	r.err = net_online() ? err : ROMM_E_WIFI;
	r.http = http;
	r.offline_ok = offline_ok;
	host_of(romm_server(), r.name, sizeof r.name);
	/* The Wi-Fi: its network's name, or none */
	if (r.err == ROMM_E_WIFI) {
		snprintf(r.wifi, sizeof r.wifi, "%s", T(S_ROMM_WIFI_OFF));
	} else {
		char ssid[WIFI_SSID_MAX] = "";

		if (wifi_status(ssid, sizeof ssid, NULL, 0) == WIFI_CONNECTED && ssid[0])
			snprintf(r.wifi, sizeof r.wifi, "%s", ssid);
		else
			snprintf(r.wifi, sizeof r.wifi, "%s", T(S_ROMM_STEP_OK));
	}
	switch (r.err) {
	case ROMM_E_WIFI:     break;
	case ROMM_E_DNS:      bad = T(S_ROMM_NAME_BAD); break;
	case ROMM_E_TIMEOUT:  snprintf(r.answers, sizeof r.answers, T(S_ROMM_NO_ANSWER), ROMM_TIMEOUT_S); break;
	case ROMM_E_TLS:      bad = T(S_ROMM_TLS_BAD); break;
	case ROMM_E_SERVER:
	case ROMM_E_REFUSED:  snprintf(r.answers, sizeof r.answers, T(S_ROMM_SERVER_ERR), http); break;
	case ROMM_E_UNPAIRED: bad = T(S_ROMM_TAKEN_BACK); break;
	default:              bad = T(S_ROMM_NO_LISTENER); break;
	}
	/* The name: what it came to, or the failure, or not tried */
	if (r.err == ROMM_E_WIFI) {
		snprintf(r.name, sizeof r.name, "%s", T(S_ROMM_STEP_SKIPPED));
		snprintf(r.answers, sizeof r.answers, "%s", T(S_ROMM_STEP_SKIPPED));
	} else if (r.err == ROMM_E_DNS) {
		snprintf(r.name, sizeof r.name, "%s", bad);
		snprintf(r.answers, sizeof r.answers, "%s", T(S_ROMM_STEP_SKIPPED));
	} else if (bad) {
		snprintf(r.answers, sizeof r.answers, "%s", bad);
	}
	uisound_play(DS_SOUND_DENY);
	r.said = REACH_BACK;
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a),
	                           .start_sel = RC_AGAIN },
	         reach_build, reach_key, &r);
	return r.said;
}

/* ---- the systems' icons ---------------------------------------------------------- */

#define ICONS 48
static struct { char tag[8]; SDL_Texture *t; bool tried; } g_icon[ICONS];
static int g_nicon;
static app *g_icon_app;

static SDL_Texture *icon_of(const char *tag)
{
	char path[600];
	const char *key;
	int i;

	if (!tag || !g_icon_app) return NULL;
	for (i = 0; i < g_nicon; i++) if (!strcmp(g_icon[i].tag, tag)) return g_icon[i].t;
	if (g_nicon == ICONS) return NULL;
	snprintf(g_icon[g_nicon].tag, sizeof g_icon[0].tag, "%s", tag);
	g_icon[g_nicon].t = NULL;
	if ((key = home_art_key(tag)) && *key &&
	    snprintf(path, sizeof path, "%s/system-icons/%s-still.png", P_ROOT, key) < (int)sizeof path &&
	    (g_icon[g_nicon].t = IMG_LoadTexture(g_icon_app->r, path))) {
		SDL_SetTextureScaleMode(g_icon[g_nicon].t, SDL_ScaleModeNearest);
		SDL_SetTextureBlendMode(g_icon[g_nicon].t, SDL_BLENDMODE_BLEND);
	}
	return g_icon[g_nicon++].t;
}

static void icons_free(void)
{
	int i;

	for (i = 0; i < g_nicon; i++) if (g_icon[i].t) SDL_DestroyTexture(g_icon[i].t);
	g_nicon = 0;
}

/* ---- the queue ---------------------------------------------------------------------- */

typedef struct {
	char val[ROMMDL_MAX][40];
} queue_ctx;

static void item_value(const rommdl_item *it, char *out, size_t n)
{
	switch (it->state) {
	case ROMMDL_QUEUED:      snprintf(out, n, "%s", T(S_ROMM_QUEUED)); break;
	case ROMMDL_GOING:       snprintf(out, n, "%d%%", rommdl_going_pct()); break;
	case ROMMDL_DONE:
	case ROMMDL_HAD:         snprintf(out, n, "%s", T(S_ROMM_ON_CARD)); break;
	case ROMMDL_WAIT_NET:    snprintf(out, n, "%s", T(S_ROMM_WAIT_NET)); break;
	case ROMMDL_WAIT_SERVER: snprintf(out, n, "%s", T(S_ROMM_WAIT_SERVER)); break;
	default:                 snprintf(out, n, "%s", T(S_ROMM_FAILED)); break;
	}
}

static bool queue_stuck(void)
{
	int n, i;
	const rommdl_item *it = rommdl_items(&n);

	for (i = 0; i < n; i++)
		if (it[i].state == ROMMDL_WAIT_SERVER || it[i].state == ROMMDL_FAILED) return true;
	return false;
}

static int queue_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	queue_ctx *q = ctx;
	int n, i, k = 0;
	const rommdl_item *it = rommdl_items(&n);

	*heading = T(S_ROMM_QUEUE);
	/* Try Again first where something waits on RomM or failed */
	if (queue_stuck()) rows[k++] = (menu_row){ T(S_ROMM_TRY_AGAIN), NULL, true };
	for (i = n - 1; i >= 0 && k < max - 2; i--) {   /* newest first */
		item_value(&it[i], q->val[i], sizeof q->val[i]);
		rows[k++] = (menu_row){ it[i].title, q->val[i], false };
	}
	if (!n) rows[k++] = MENU_NOTE(T(S_ROMM_QUEUE_NONE));
	else {
		rows[k++] = MENU_RULE;
		rows[k++] = (menu_row){ T(S_ROMM_CLEAR_DONE), NULL, true };
	}
	return k;
}

static menu_result queue_key(app *a, void *ctx, in_button key, int sel)
{
	(void)a; (void)ctx;
	if (key != IN_ACCEPT) return MENU_STAY;
	if (sel == 0 && queue_stuck()) {
		rommdl_retry(true);
		uisound_play(DS_SOUND_ACCEPT);
		return MENU_CHANGED;
	}
	rommdl_clear_done();
	return MENU_CHANGED;
}

static void queue_page(app *a)
{
	static queue_ctx q;

	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         queue_build, queue_key, &q);
}

/* ---- games: a system's, or what a search found ------------------------------------ */

typedef struct {
	app *a;
	char query[128];
	long only;                 /* a system's RomM id, 0 every system */
	bool system_page;          /* a system's games, opened from the library */
	int *hit;                  /* indices into the catalog, best first */
	int nhit, offset, sel;
	unsigned gen;              /* the catalog's the indices are into */
	unsigned val_at;           /* when the rows' values were read (a stat each) */
	int val_from;              /* and from which place */
	char val[PAGE][48], head[160], detail[256], filter[96], page[96];
	long want_files;           /* a game of several files, its details asked for */
	int  want_at;
} games_ctx;

static games_ctx *g_games;

static const rommcat_rom *hit_rom(const games_ctx *g, int i)
{
	int n;
	const rommcat_rom *roms = rommcat_roms(&n);

	return i >= 0 && i < g->nhit && g->hit[i] < n ? &roms[g->hit[i]] : NULL;
}

static const system_cfg *rom_shelf(const games_ctx *g, const rommcat_rom *r)
{
	const romm_platform *p = rommcat_platform(r->platform);

	return p ? shelf_of(g->a, p->tag) : NULL;
}

static bool rom_dir(const games_ctx *g, const rommcat_rom *r, char *dir, size_t n)
{
	const system_cfg *sc = rom_shelf(g, r);

	return sc && snprintf(dir, n, "%s/%s", P_ROMS, sc->folder) < (int)n;
}

static bool on_card(const games_ctx *g, const rommcat_rom *r)
{
	char dir[512], path[800];
	struct stat st;

	if (!rom_dir(g, r, dir, sizeof dir)) return false;
	if (snprintf(path, sizeof path, "%s/%s", dir, r->file) >= (int)sizeof path) return false;
	return stat(path, &st) == 0;
}

/* What a game's row says at its right: its download's state, on the card,
 * or its size */
static void rom_value(const games_ctx *g, const rommcat_rom *r, char *out, size_t n)
{
	int qn, i;
	const rommdl_item *it = rommdl_items(&qn);

	for (i = qn - 1; i >= 0; i--)
		if (it[i].rom == r->id && it[i].state != ROMMDL_DONE && it[i].state != ROMMDL_HAD) {
			item_value(&it[i], out, n);
			return;
		}
	if (!r->multi && on_card(g, r)) snprintf(out, n, "%s", T(S_ROMM_ON_CARD));
	else size_text(r->bytes, out, n);
}

/* The selected game's line under the list: its system's whole name, its
 * region, its year and its size */
static void rom_detail(const rommcat_rom *r, char *out, size_t n)
{
	const romm_platform *p = rommcat_platform(r->platform);
	char sz[24];
	int w;

	size_text(r->bytes, sz, sizeof sz);
	w = snprintf(out, n, "%s", p ? p->name : "?");
	if (r->region && r->region[0] && w < (int)n) w += snprintf(out + w, n - (size_t)w, " · %s", r->region);
	if (r->year > 0 && w < (int)n) w += snprintf(out + w, n - (size_t)w, " · %d", r->year);
	if (w < (int)n) snprintf(out + w, n - (size_t)w, " · %s", sz);
}

/* Every game the query and the system find, into g->hit */
static void games_find(games_ctx *g)
{
	int n, i, k = 0;
	const rommcat_rom *roms = rommcat_roms(&n);

	free(g->hit);
	g->hit = NULL;
	g->nhit = g->offset = 0;
	g->gen = rommcat_gen();
	g->val_at = 0;
	if (n <= 0 || !(g->hit = malloc((size_t)n * sizeof *g->hit))) return;
	if (!g->query[0]) {
		/* No words: the system's games, A to Z as the catalog has them */
		for (i = 0; i < n; i++)
			if (!g->only || roms[i].platform == g->only) g->hit[k++] = i;
		g->nhit = k;
		return;
	}
	{
		sr_item *items = malloc((size_t)n * sizeof *items), *out = malloc((size_t)n * sizeof *out);
		int m = 0, found;

		if (!items || !out) { free(items); free(out); return; }
		for (i = 0; i < n; i++)
			if (!g->only || roms[i].platform == g->only)
				items[m++] = (sr_item){ roms[i].name, roms[i].file, i, 0 };
		found = sr_search(g->query, items, m, out, m);
		for (i = 0; i < found && i < m; i++) g->hit[k++] = out[i].shelf;
		g->nhit = k;
		free(items);
		free(out);
	}
}

/* The catalog replaced under the page (brought up to date): found again */
static void games_fresh(games_ctx *g)
{
	int at = g->offset;

	if (g->gen == rommcat_gen()) return;
	games_find(g);
	g->offset = at < g->nhit ? at : 0;
}

static SDL_Texture *games_icon(int row)
{
	games_ctx *g = g_games;
	const rommcat_rom *r;
	const romm_platform *p;

	if (!g || !(r = hit_rom(g, g->offset + row)) || row >= PAGE) return NULL;
	p = rommcat_platform(r->platform);
	return p ? icon_of(p->tag) : NULL;
}

static int games_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	games_ctx *g = ctx;
	int i, k = 0, shown = 0;
	const romm_platform *only;
	unsigned now = SDL_GetTicks();
	bool read_vals;

	games_fresh(g);
	only = g->only ? rommcat_platform(g->only) : NULL;
	/* Each row's value is a look at the card and the queue: twice a
	 * second, and at once on another page */
	read_vals = !g->val_at || g->val_from != g->offset || now - g->val_at >= 500;
	if (read_vals) { g->val_at = now ? now : 1; g->val_from = g->offset; }
	if (g->system_page && only) *heading = only->name;
	else {
		snprintf(g->head, sizeof g->head, "\xe2\x80\x9c%s\xe2\x80\x9d", g->query);
		*heading = g->head;
	}
	/* A multi-file game's details, asked for: each file its own download */
	if (g->want_files) {
		romm_job_state st = romm_job_poll();

		if (st == ROMM_JOB_DONE) {
			romm_file f[32];
			size_t len;
			const char *body = romm_job_body(&len);
			const rommcat_rom *r = hit_rom(g, g->want_at);
			const system_cfg *sc = r ? rom_shelf(g, r) : NULL;
			char dir[512];
			int nf = romm_read_files(body, len, f, 32), j;

			if (r && sc && rom_dir(g, r, dir, sizeof dir))
				for (j = 0; j < nf; j++)
					rommdl_add(g->want_files, f[j].id, sc->tag, dir, f[j].name, r->name, f[j].bytes);
			g->want_files = 0;
		} else if (st == ROMM_JOB_FAILED) {
			g->want_files = 0;
			uisound_play(DS_SOUND_DENY);
		}
	}
	for (i = g->offset; i < g->nhit && shown < PAGE && k < max - 5; i++, shown++) {
		const rommcat_rom *r = hit_rom(g, i);

		if (read_vals) rom_value(g, r, g->val[shown], sizeof g->val[shown]);
		rows[k++] = (menu_row){ r->name, g->val[shown], rom_shelf(g, r) != NULL };
	}
	if (!g->nhit) {
		if (g->query[0]) {
			snprintf(g->detail, sizeof g->detail, T(S_ROMM_NO_RESULTS), g->query);
			rows[k++] = MENU_NOTE(g->detail);
		} else {
			rows[k++] = MENU_NOTE(T(S_ROMM_EMPTY));
		}
		return k;
	}
	rows[k++] = MENU_RULE;
	/* Under the list: the game under the cursor, then which systems and
	 * how many, and the page */
	{
		const rommcat_rom *r = hit_rom(g, g->offset + (g->sel >= 0 && g->sel < shown ? g->sel : 0));

		if (r) {
			rom_detail(r, g->detail, sizeof g->detail);
			rows[k++] = MENU_NOTE(g->detail);
		}
	}
	if (only) snprintf(g->filter, sizeof g->filter, T(S_ROMM_FILTER_ONE), only->name, g->nhit);
	else snprintf(g->filter, sizeof g->filter, T(S_ROMM_FILTER_ALL), g->nhit);
	if (g->nhit > PAGE) {
		long pages = (g->nhit + PAGE - 1) / PAGE;

		snprintf(g->page, sizeof g->page, T(S_ROMM_PAGE), (long)(g->offset / PAGE + 1), pages);
		rows[k++] = MENU_NOTE(g->page);
	}
	rows[k++] = MENU_NOTE(g->filter);
	return k;
}

static menu_result games_key(app *a, void *ctx, in_button key, int sel)
{
	games_ctx *g = ctx;

	games_fresh(g);
	if (key == IN_Y) {
		char q[128];

		snprintf(q, sizeof q, "%s", g->query);
		if (keyboard_prompt(a, T(S_ROMM_SEARCH_ALL), q, (int)sizeof q) != KB_ACCEPT) return MENU_STAY;
		snprintf(g->query, sizeof g->query, "%s", q);
		if (!g->system_page) g->only = 0;
		games_find(g);
		menu_cursor_to(0);
		return MENU_CHANGED;
	}
	if (key == IN_X && !g->system_page) {
		long was = g->only;

		/* games_next_system walks from the one on now */
		g->only = was;
		{
			int n, i, j;
			const rommcat_rom *roms;
			long next = 0;
			bool past = was == 0;

			g->only = 0;
			games_find(g);
			roms = rommcat_roms(&n);
			for (i = 0; i < g->nhit && !next; i++) {
				long p = roms[g->hit[i]].platform;
				bool seen = false;

				for (j = 0; j < i && !seen; j++) seen = roms[g->hit[j]].platform == p;
				if (seen) continue;
				if (past) next = p;
				else if (p == was) past = true;
			}
			g->only = next;
			games_find(g);
		}
		uisound_play(DS_SOUND_MOVE);
		menu_cursor_to(0);
		return MENU_CHANGED;
	}
	if ((key == IN_R1 || key == IN_L1)) {
		int to = g->offset + (key == IN_R1 ? PAGE : -PAGE);

		if (to < 0 || to >= g->nhit) { uisound_play(DS_SOUND_EDGE); return MENU_STAY; }
		g->offset = to;
		menu_cursor_to(0);
		return MENU_CHANGED;
	}
	if (key != IN_ACCEPT || sel < 0 || sel >= PAGE) return MENU_STAY;
	{
		const rommcat_rom *r = hit_rom(g, g->offset + sel);
		const system_cfg *sc = r ? rom_shelf(g, r) : NULL;
		char dir[512];

		if (!r || !sc || !rom_dir(g, r, dir, sizeof dir) || g->want_files) {
			uisound_play(DS_SOUND_DENY);
			return MENU_STAY;
		}
		if (r->multi) {
			/* Its files first: a disc set is downloaded file by file */
			if (!romm_job_rom(r->id)) { uisound_play(DS_SOUND_DENY); return MENU_STAY; }
			g->want_files = r->id;
			g->want_at = g->offset + sel;
		} else if (on_card(g, r) ||
		           !rommdl_add(r->id, 0, sc->tag, dir, r->file, r->name, r->bytes)) {
			uisound_play(DS_SOUND_DENY);
			return MENU_STAY;
		}
		uisound_play(DS_SOUND_ACCEPT);
		g->val_at = 0;   /* its row says Queued at once */
	}
	return MENU_CHANGED;
}

/* A system's games (only, opened from the library), or what `query` finds
 * in every system's */
static void games_page(app *a, long only, const char *query)
{
	static games_ctx g;

	memset(&g, 0, sizeof g);
	g.a = a;
	g.only = only;
	g.system_page = only != 0;
	snprintf(g.query, sizeof g.query, "%s", query ? query : "");
	games_find(&g);
	g_games = &g;
	g_icon_app = a;
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a),
	                           .row_icon = games_icon, .sel_out = &g.sel, .pin_foot = true },
	         games_build, games_key, &g);
	if (g.want_files) romm_job_drop();
	g_games = NULL;
	icons_free();
	free(g.hit);
	g.hit = NULL;
}

/* Search: the keyboard, then what it found, in every system */
static void search(app *a)
{
	char q[128] = "";

	if (keyboard_prompt(a, T(S_ROMM_SEARCH_ALL), q, (int)sizeof q) != KB_ACCEPT || !q[0]) return;
	games_page(a, 0, q);
}

/* ---- the library: its systems, from the catalog --------------------------------- */

typedef struct {
	app *a;
	char val[ROMMCAT_PLATFORMS][48], status[96];
	/* The platforms in the rows' order, those with a shelf first: made
	 * again when the catalog changes */
	const romm_platform *order[ROMMCAT_PLATFORMS];
	bool here[ROMMCAT_PLATFORMS];
	int n;
	unsigned gen;
	bool made;
	rommcat_state st;
	reach_answer want;
} lib_ctx;

static void when_text(time_t t, char *out, size_t n)
{
	time_t now = time(NULL);
	struct tm a, b;

	localtime_r(&t, &a);
	localtime_r(&now, &b);
	strftime(out, n, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : "%d/%m %H:%M", &a);
}

static void lib_order(lib_ctx *l)
{
	int n, i, pass;
	const romm_platform *p = rommcat_platforms(&n);

	if (l->made && l->gen == rommcat_gen()) return;
	l->made = true;
	l->gen = rommcat_gen();
	l->n = 0;
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < n && l->n < ROMMCAT_PLATFORMS; i++) {
			bool here = p[i].tag && shelf_of(l->a, p[i].tag);

			if (here != (pass == 0)) continue;
			l->order[l->n] = &p[i];
			l->here[l->n] = here;
			if (here) snprintf(l->val[l->n], sizeof l->val[0], TN(S_ROMM_GAMES_N, p[i].roms), p[i].roms);
			else snprintf(l->val[l->n], sizeof l->val[0], "%s", T(S_ROMM_NO_SHELF));
			l->n++;
		}
}

/* The rows: the status line when there is one (updating; offline, or RomM
 * out of reach), Search, then the systems */
static int lib_head_rows(const lib_ctx *l)
{
	return l->status[0] ? 2 : 1;
}

static int lib_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	lib_ctx *l = ctx;
	int i, k = 0;
	char when[32];

	*heading = T(S_ROMM_LIBRARY);
	l->st = rommcat_poll();
	lib_order(l);
	l->status[0] = '\0';
	if (l->st == ROMMCAT_RUNNING) {
		snprintf(l->status, sizeof l->status, "%s", T(S_ROMM_UPDATING));
	} else if (l->st == ROMMCAT_FAILED && rommcat_when()) {
		when_text(rommcat_when(), when, sizeof when);
		snprintf(l->status, sizeof l->status, T(S_ROMM_OFFLINE_SINCE), when);
	} else if (l->st == ROMMCAT_FAILED) {
		snprintf(l->status, sizeof l->status, "%s", T(S_ROMM_REACH_HEADING));
	}
	/* Live when it failed: A says what went wrong, and tries again */
	if (l->status[0]) rows[k++] = (menu_row){ l->status, NULL, l->st == ROMMCAT_FAILED };
	if (!l->n) {
		rows[k++] = MENU_NOTE(T(l->st == ROMMCAT_RUNNING ? S_ROMM_LOADING : S_ROMM_EMPTY));
		return k;
	}
	rows[k++] = (menu_row){ T(S_ROMM_SEARCH_ALL), NULL, true };
	for (i = 0; i < l->n && k < max; i++)
		rows[k++] = (menu_row){ l->order[i]->name, l->val[i], l->here[i] };
	return k;
}

static menu_result lib_key(app *a, void *ctx, in_button key, int sel)
{
	lib_ctx *l = ctx;
	int head = lib_head_rows(l), at;

	lib_order(l);
	if (key == IN_Y && l->n) { uisound_play(DS_SOUND_ACCEPT); search(a); return MENU_CHANGED; }
	if (key != IN_ACCEPT) return MENU_STAY;
	if (l->status[0] && sel == 0) {
		/* What went wrong, and Try Again from there */
		if (l->st != ROMMCAT_FAILED) return MENU_STAY;
		l->want = reach_page(a, rommcat_err(), rommcat_http(), rommcat_when() != 0);
		if (l->want == REACH_AGAIN) { rommcat_refresh(); l->want = REACH_BACK; }
		return l->want == REACH_PAIR ? MENU_DONE : MENU_CHANGED;
	}
	if (!l->n) return MENU_STAY;
	if (sel == head - 1) { uisound_play(DS_SOUND_ACCEPT); search(a); return MENU_CHANGED; }
	at = sel - head;
	if (at < 0 || at >= l->n || !l->here[at]) return MENU_STAY;
	uisound_play(DS_SOUND_ACCEPT);
	games_page(a, l->order[at]->id, "");
	return MENU_CHANGED;
}

/* The library: the list on the card at once, brought up to date behind it;
 * with none on the card, its first line says it is coming, or why not */
static void library_page(app *a)
{
	static lib_ctx l;

	for (;;) {
		memset(&l, 0, sizeof l);
		l.a = a;
		if (!rommcat_when()) rommcat_load();
		rommcat_refresh();
		menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
		         lib_build, lib_key, &l);
		if (l.want == REACH_PAIR) {
			pair_page(a);
			if (romm_paired()) continue;
		}
		return;
	}
}

/* ---- Save Sync ------------------------------------------------------------------------ */

typedef struct {
	char last[48], waiting[64];
} sync_ctx;

static int sync_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	sync_ctx *s = ctx;
	time_t t = rommsave_last_sync();
	int w = rommsave_waiting(), k = 0;

	(void)max;
	*heading = T(S_ROMM_SYNC_TITLE);
	rommsave_push_poll();
	if (t) when_text(t, s->last, sizeof s->last);
	else snprintf(s->last, sizeof s->last, "%s", T(S_ROMM_SYNC_NEVER));
	snprintf(s->waiting, sizeof s->waiting, TN(S_ROMM_SYNC_WAITING, w), w);
	rows[k++] = (menu_row){ T(S_ROMM_SYNC_LAST), s->last, false };
	rows[k++] = (menu_row){ s->waiting, NULL, false };
	rows[k++] = MENU_RULE;
	rows[k++] = (menu_row){ T(S_ROMM_SYNC_NOW), rommsave_pushing() ? T(S_ROMM_LOADING) : NULL,
	                        w > 0 && !rommsave_pushing() };
	rows[k++] = MENU_NOTE(T(S_ROMM_SYNC_NOTE));
	return k;
}

static menu_result sync_key(app *a, void *ctx, in_button key, int sel)
{
	(void)ctx;
	if (key != IN_ACCEPT || sel != 3) return MENU_STAY;
	if (!net_online()) { reach_page(a, ROMM_E_WIFI, 0, false); return MENU_CHANGED; }
	if (!rommsave_push_waiting()) { uisound_play(DS_SOUND_DENY); return MENU_STAY; }
	uisound_play(DS_SOUND_ACCEPT);
	return MENU_CHANGED;
}

void romm_sync_page(app *a)
{
	static sync_ctx s;

	romm_load();
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         sync_build, sync_key, &s);
}

void romm_library(app *a)
{
	romm_load();
	if (!romm_paired()) { romm_screen(a); if (!romm_paired()) return; }
	library_page(a);
}

/* What the Downloads rows say: the games in the list on the card, and the
 * saves waiting or when the last went */
void romm_row_values(char *lib, size_t ln, char *sync, size_t sn)
{
	/* Read once a second: the hub draws every frame, and the saves that
	 * wait are a look in the database */
	static char l_was[64], s_was[64];
	static unsigned at;
	unsigned now = SDL_GetTicks();
	int n, w;

	if (at && now - at < 1000) {
		snprintf(lib, ln, "%s", l_was);
		snprintf(sync, sn, "%s", s_was);
		return;
	}
	at = now ? now : 1;
	if (!romm_paired()) {
		snprintf(lib, ln, "%s", T(S_ROMM_SET_UP_ROW));
		sync[0] = '\0';
	} else {
		if (!rommcat_when()) rommcat_load();
		rommcat_roms(&n);
		if (n) snprintf(lib, ln, TN(S_ROMM_GAMES_N, n), n);
		else lib[0] = '\0';
		w = rommsave_waiting();
		if (w) snprintf(sync, sn, TN(S_ROMM_SYNC_WAITING, w), w);
		else if (rommsave_last_sync()) when_text(rommsave_last_sync(), sync, sn);
		else sync[0] = '\0';
	}
	snprintf(l_was, sizeof l_was, "%s", lib);
	snprintf(s_was, sizeof s_was, "%s", sync);
}

/* Every frame, from the shelf's loop: a save sent behind it settled; and
 * once in a while, with the network back, what waited for it started */
void romm_tick(void)
{
	static unsigned last, saves_at;
	unsigned now = SDL_GetTicks();

	rommsave_push_poll();
	if (now - last < 2000) return;
	last = now;
	if (!romm_paired() || !net_online()) return;
	/* Downloads that waited for the Wi-Fi: it is back */
	if (rommdl_waiting(true)) rommdl_retry(false);
	/* Saves that waited for RomM: once a minute at most, so a RomM that
	 * is down is not asked over and over */
	if (!rommsave_pushing() && (!saves_at || now - saves_at >= 60000) && rommsave_waiting()) {
		saves_at = now ? now : 1;
		rommsave_push_waiting();
	}
}

/* ---- RomM's page --------------------------------------------------------------- */

enum { R_SERVER, R_PAIR, R_RULE, R_LIBRARY, R_QUEUE, R_RULE2, R_FORGET, R_ROWS };

typedef struct {
	char server[ROMM_URL_MAX], queue[32];
	const char *said;
} home_ctx;

static int home_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	home_ctx *h = ctx;
	bool paired = romm_paired();
	int n, i, going = 0;
	const rommdl_item *it = rommdl_items(&n);

	(void)max;
	*heading = T(S_ROMM_TITLE);
	if (romm_server()[0]) host_of(romm_server(), h->server, sizeof h->server);
	else snprintf(h->server, sizeof h->server, "%s", T(S_ROMM_SET_UP));
	for (i = 0; i < n; i++) going += it[i].state == ROMMDL_QUEUED || it[i].state == ROMMDL_GOING;
	if (going) snprintf(h->queue, sizeof h->queue, T(S_ROMM_QUEUE_GOING), dlq_lane_pct(DLQ_ROMM));
	else snprintf(h->queue, sizeof h->queue, "%s", T(S_ROMM_QUEUE_NONE));

	rows[R_SERVER]  = (menu_row){ T(S_ROMM_SERVER), h->server, true };
	rows[R_PAIR]    = (menu_row){ T(S_ROMM_PAIRING), T(paired ? S_ROMM_PAIRED : S_ROMM_PAIR),
	                              romm_server()[0] != '\0' };
	rows[R_RULE]    = MENU_RULE;
	rows[R_LIBRARY] = (menu_row){ T(S_ROMM_LIBRARY), NULL, paired };
	rows[R_QUEUE]   = (menu_row){ T(S_ROMM_QUEUE), h->queue, n > 0 };
	if (!paired) {
		if (h->said) { rows[R_RULE2] = MENU_NOTE(h->said); return R_RULE2 + 1; }
		return R_QUEUE + 1;
	}
	rows[R_RULE2]   = MENU_RULE;
	rows[R_FORGET]  = (menu_row){ T(S_ROMM_FORGET), NULL, true };
	return R_ROWS;
}

static menu_result home_key(app *a, void *ctx, in_button key, int sel)
{
	home_ctx *h = ctx;

	if (key != IN_ACCEPT) return MENU_STAY;
	switch (sel) {
	case R_SERVER: {
		char typed[ROMM_URL_MAX];

		snprintf(typed, sizeof typed, "%s", romm_server());
		if (keyboard_prompt(a, T(S_ROMM_SERVER_PROMPT), typed, (int)sizeof typed) != KB_ACCEPT)
			return MENU_STAY;
		if (!romm_server_keep(typed)) {
			h->said = T(S_ROMM_SERVER_BAD);
			uisound_play(DS_SOUND_DENY);
			return MENU_FAILED;
		}
		h->said = NULL;
		/* A new server: straight on to pairing with it */
		if (!romm_paired()) pair_page(a);
		return MENU_CHANGED;
	}
	case R_PAIR:
		if (!romm_server()[0]) return MENU_STAY;
		pair_page(a);
		return MENU_CHANGED;
	case R_LIBRARY:
		if (!romm_paired()) return MENU_STAY;
		library_page(a);
		return MENU_CHANGED;
	case R_QUEUE:
		queue_page(a);
		return MENU_CHANGED;
	case R_FORGET:
		if (!confirm_ask(a, CQ_ROMM_FORGET, T(S_ROMM_FORGET_Q))) return MENU_STAY;
		romm_forget();
		menu_cursor_to(R_PAIR);
		return MENU_CHANGED;
	default:
		return MENU_STAY;
	}
}

void romm_screen(app *a)
{
	static home_ctx h;

	memset(&h, 0, sizeof h);
	romm_load();
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         home_build, home_key, &h);
}

/* ---- around a game ---------------------------------------------------------------- */

void romm_before_game(app *a, const system_cfg *s, const char *file, const char *saves_dir)
{
	rommsave_result r;

	if (!romm_paired() || !rommsave_shelf_ok(s->tag, s->core) || rommdl_rom_of(s->tag, file) <= 0)
		return;
	wait_panel(a, T(S_ROMM_TITLE), T(S_ROMM_SAVE_SYNC));
	/* A save still going up behind the shelf is let finish first: it may
	 * be this game's */
	rommsave_push_wait();
	r = rommsave_pull(s->tag, s->core, file, saves_dir);
	if (r != ROMMSAVE_CONFLICT) return;
	{
		char q[480];
		int ans;

		cq_text(CQ_ROMM_CONFLICT, q, sizeof q);
		ans = confirm_ask_ex(a, CQ_ROMM_CONFLICT, q, NULL, NULL, NULL);
		/* No answer (MENU, POWER): nothing changes on either side, and the
		 * game starts on the card's save; the next sync asks again */
		if (ans == CQ_NONE) return;
		wait_panel(a, T(S_ROMM_TITLE), T(S_ROMM_SAVE_SYNC));
		rommsave_resolve(s->tag, s->core, file, saves_dir, ans == CQ_RIGHT);
	}
}

void romm_after_game(const system_cfg *s, const char *file, const char *saves_dir)
{
	if (!romm_paired() || !rommsave_shelf_ok(s->tag, s->core)) return;
	rommsave_push_start(s->tag, s->core, file, saves_dir);
}
