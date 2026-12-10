/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM's pages (src/romm_screen.h): the account and its pairing, the
 * library by system, a system's games a page at a time, and what is
 * downloading. Each is a menu_run panel, so it is drawn as every list of the
 * launcher is, at every screen's size; the network is the job's and the
 * pairing's threads (src/romm.h), polled from the build, which runs every
 * frame. */
#include "romm_screen.h"

#include "app.h"
#include "hotpanel.h"
#include "panel.h"
#include "romm.h"
#include "rommdl.h"
#include "rommsave.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* A page of games: what one request brings, and what a panel lists without
 * pausing (each row is two short strings) */
#define PAGE 50
#define PLATFORMS_MAX 128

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

/* ---- the downloads page ------------------------------------------------------ */

typedef struct {
	char val[ROMMDL_MAX][32];
} queue_ctx;

static void item_value(const rommdl_item *it, char *out, size_t n)
{
	switch (it->state) {
	case ROMMDL_QUEUED: snprintf(out, n, "%s", T(S_ROMM_QUEUED)); break;
	case ROMMDL_GOING:  snprintf(out, n, "%d%%", rommdl_going_pct()); break;
	case ROMMDL_DONE:
	case ROMMDL_HAD:    snprintf(out, n, "%s", T(S_ROMM_ON_CARD)); break;
	default:            snprintf(out, n, "%s", T(S_ROMM_FAILED)); break;
	}
}

static int queue_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	queue_ctx *q = ctx;
	int n, i, k = 0;
	const rommdl_item *it = rommdl_items(&n);

	*heading = T(S_ROMM_QUEUE);
	for (i = n - 1; i >= 0 && k < max - 2; i--) {   /* newest first */
		item_value(&it[i], q->val[i], sizeof q->val[i]);
		rows[k++] = (menu_row){ it[i].title, q->val[i], false };
	}
	if (!k) rows[k++] = MENU_NOTE(T(S_ROMM_QUEUE_NONE));
	else {
		rows[k++] = MENU_RULE;
		rows[k++] = (menu_row){ T(S_ROMM_CLEAR_DONE), NULL, true };
	}
	return k;
}

static menu_result queue_key(app *a, void *ctx, in_button key, int sel)
{
	(void)a; (void)ctx; (void)sel;
	if (key != IN_ACCEPT) return MENU_STAY;
	rommdl_clear_done();
	return MENU_CHANGED;
}

static void queue_page(app *a)
{
	static queue_ctx q;

	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         queue_build, queue_key, &q);
}

/* ---- a system's games -------------------------------------------------------- */

typedef struct {
	app *a;
	romm_platform p;
	const system_cfg *sc;
	/* Every system's games (a search from the library): each row's system
	 * found among the library's platforms by its platform_id */
	bool all;
	const romm_platform *plats;
	int nplats;
	romm_rom roms[PAGE];
	char val[PAGE][64];
	int n;
	long offset, total;
	char search[128];
	bool asked, failed, unpaired;
	char page[96];
	/* A game of several files, its details being asked for (romm_job_rom) */
	long want_files;
} games_ctx;

static void games_ask(games_ctx *g)
{
	g->asked = romm_job_roms(g->p.id, g->offset, PAGE, g->search);
	g->failed = !g->asked;
	g->n = 0;
}

/* The shelf a game goes on: the page's, or in a search of every system its
 * own platform's; NULL for a system this handheld has no shelf for */
static const romm_platform *rom_platform(const games_ctx *g, const romm_rom *r)
{
	int i;

	if (!g->all) return &g->p;
	for (i = 0; i < g->nplats; i++)
		if (g->plats[i].id == r->platform) return &g->plats[i];
	return NULL;
}

static const system_cfg *rom_shelf(const games_ctx *g, const romm_rom *r)
{
	const romm_platform *p;

	if (!g->all) return g->sc;
	return (p = rom_platform(g, r)) ? shelf_of(g->a, p->tag) : NULL;
}

static bool rom_dir(const games_ctx *g, const romm_rom *r, char *dir, size_t n)
{
	const system_cfg *sc = rom_shelf(g, r);

	return sc && snprintf(dir, n, "%s/%s", P_ROMS, sc->folder) < (int)n;
}

static bool on_card(const games_ctx *g, const romm_rom *r)
{
	char dir[512], path[800];
	struct stat st;

	if (!rom_dir(g, r, dir, sizeof dir)) return false;
	if (snprintf(path, sizeof path, "%s/%s", dir, r->file) >= (int)sizeof path) return false;
	return stat(path, &st) == 0;
}

/* What a game's row says: on the card, its download's state, or its size */
static void rom_value(const games_ctx *g, const romm_rom *r, char *out, size_t n)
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
	if (g->all) {
		/* Which system, before what it is: its shelf's tag, else RomM's name */
		const system_cfg *sc = rom_shelf(g, r);
		const romm_platform *p = rom_platform(g, r);
		char what[32];

		snprintf(what, sizeof what, "%s", out);
		snprintf(out, n, "%s · %s", sc ? sc->tag : p ? p->name : "?", what);
	}
}

static int games_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	games_ctx *g = ctx;
	int i, k = 0;

	*heading = !g->all ? g->p.name : g->search[0] ? g->search : T(S_ROMM_SEARCH_ALL);
	if (g->asked) {
		romm_job_state st = romm_job_poll();
		size_t len;
		const char *body;

		if (st == ROMM_JOB_DONE && g->want_files) {
			/* A game of several files: each its own download */
			romm_file f[32];
			int nf, j;

			body = romm_job_body(&len);
			nf = romm_read_files(body, len, f, 32);
			for (j = 0; j < nf; j++) {
				const romm_rom *r = NULL;

				const system_cfg *sc;
				char dir[512];

				for (i = 0; i < g->n; i++) if (g->roms[i].id == g->want_files) r = &g->roms[i];
				if (!r || !(sc = rom_shelf(g, r)) || !rom_dir(g, r, dir, sizeof dir)) break;
				rommdl_add(g->want_files, f[j].id, sc->tag, dir, f[j].name, r->name, f[j].bytes);
			}
			g->want_files = 0;
			g->asked = false;
		} else if (st == ROMM_JOB_DONE) {
			body = romm_job_body(&len);
			g->n = romm_read_roms(body, len, g->roms, PAGE, &g->total);
			g->asked = false;
		} else if (st == ROMM_JOB_FAILED) {
			g->unpaired = romm_job_http() == 401;
			g->failed = true;
			g->asked = false;
			g->want_files = 0;
		}
	}
	if (g->failed) {
		rows[k++] = MENU_NOTE(T(g->unpaired ? S_ROMM_UNPAIRED : S_ROMM_LOAD_FAILED));
		return k;
	}
	if (g->asked && !g->want_files) {
		rows[k++] = MENU_NOTE(T(S_ROMM_LOADING));
		return k;
	}
	for (i = 0; i < g->n && k < max - 2; i++) {
		rom_value(g, &g->roms[i], g->val[i], sizeof g->val[i]);
		rows[k++] = (menu_row){ g->roms[i].name, g->val[i], rom_shelf(g, &g->roms[i]) != NULL };
	}
	if (!g->n) rows[k++] = MENU_NOTE(T(S_ROMM_EMPTY));
	{
		long pages = g->total > 0 ? (g->total + PAGE - 1) / PAGE : 1;

		snprintf(g->page, sizeof g->page, T(S_ROMM_PAGE), g->offset / PAGE + 1, pages);
		rows[k++] = MENU_RULE;
		rows[k++] = MENU_NOTE(g->page);
	}
	return k;
}

static menu_result games_key(app *a, void *ctx, in_button key, int sel)
{
	games_ctx *g = ctx;

	if (key == IN_Y) {
		char q[128];

		snprintf(q, sizeof q, "%s", g->search);
		if (keyboard_prompt(a, T(S_ROMM_SEARCH), q, (int)sizeof q) != KB_ACCEPT) return MENU_STAY;
		snprintf(g->search, sizeof g->search, "%s", q);
		g->offset = 0;
		games_ask(g);
		menu_cursor_to(0);
		return MENU_CHANGED;
	}
	if ((key == IN_R1 || key == IN_L1) && !g->asked) {
		long to = g->offset + (key == IN_R1 ? PAGE : -PAGE);

		if (to < 0 || to >= g->total) { uisound_play(DS_SOUND_EDGE); return MENU_STAY; }
		g->offset = to;
		games_ask(g);
		menu_cursor_to(0);
		return MENU_CHANGED;
	}
	if (key != IN_ACCEPT || g->asked || sel < 0 || sel >= g->n) return MENU_STAY;
	{
		const romm_rom *r = &g->roms[sel];
		const system_cfg *sc = rom_shelf(g, r);
		char dir[512];

		if (!sc || !rom_dir(g, r, dir, sizeof dir)) { uisound_play(DS_SOUND_DENY); return MENU_STAY; }
		if (r->multi) {
			/* Its files first: a disc set is downloaded file by file */
			if (!romm_job_rom(r->id)) { uisound_play(DS_SOUND_DENY); return MENU_STAY; }
			g->want_files = r->id;
			g->asked = true;
		} else if (on_card(g, r) ||
		           !rommdl_add(r->id, 0, sc->tag, dir, r->file, r->name, r->bytes)) {
			uisound_play(DS_SOUND_DENY);
			return MENU_STAY;
		}
		uisound_play(DS_SOUND_ACCEPT);
	}
	return MENU_CHANGED;
}

/* One system's games (p), or a search of every system's (p NULL, `search`
 * what was typed, `plats` the library's platforms to name each game's) */
static void games_page(app *a, const romm_platform *p, const char *search,
                       const romm_platform *plats, int nplats)
{
	static games_ctx g;

	memset(&g, 0, sizeof g);
	g.a = a;
	if (p) {
		g.p = *p;
		if (!(g.sc = shelf_of(a, p->tag))) return;
	} else {
		g.all = true;
		g.plats = plats;
		g.nplats = nplats;
		snprintf(g.search, sizeof g.search, "%s", search);
	}
	games_ask(&g);
	menu_run(a, &(menu_style){ .accent = g.sc ? g.sc->accent : MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         games_build, games_key, &g);
	romm_job_drop();
}

/* ---- the library: its systems ------------------------------------------------- */

typedef struct {
	app *a;
	romm_platform p[PLATFORMS_MAX];
	char val[PLATFORMS_MAX][48];
	int n;
	bool asked, failed, unpaired;
} lib_ctx;

static int lib_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	lib_ctx *l = ctx;
	int i, k = 0;

	*heading = T(S_ROMM_LIBRARY);
	if (l->asked) {
		romm_job_state st = romm_job_poll();

		if (st == ROMM_JOB_DONE) {
			size_t len;
			const char *body = romm_job_body(&len);

			l->n = romm_read_platforms(body, len, l->p, PLATFORMS_MAX);
			l->asked = false;
		} else if (st == ROMM_JOB_FAILED) {
			l->unpaired = romm_job_http() == 401;
			l->failed = true;
			l->asked = false;
		}
	}
	if (l->failed) { rows[k++] = MENU_NOTE(T(l->unpaired ? S_ROMM_UNPAIRED : S_ROMM_LOAD_FAILED)); return k; }
	if (l->asked) { rows[k++] = MENU_NOTE(T(S_ROMM_LOADING)); return k; }
	/* Search every system first: the way in when the game, not its system,
	 * is what is known (lib_at counts it as row 0) */
	if (l->n) rows[k++] = (menu_row){ T(S_ROMM_SEARCH_ALL), NULL, true };
	/* The systems this handheld plays first, then the rest, quiet */
	for (int pass = 0; pass < 2; pass++)
		for (i = 0; i < l->n && k < max; i++) {
			bool here = l->p[i].tag && shelf_of(l->a, l->p[i].tag);

			if (here != (pass == 0)) continue;
			if (here) snprintf(l->val[i], sizeof l->val[i], TN(S_ROMM_GAMES_N, l->p[i].roms), l->p[i].roms);
			else snprintf(l->val[i], sizeof l->val[i], "%s", T(S_ROMM_NO_SHELF));
			rows[k++] = (menu_row){ l->p[i].name, l->val[i], here };
		}
	if (!k) rows[k++] = MENU_NOTE(T(S_ROMM_EMPTY));
	return k;
}

/* The platform at a row's place, in lib_build's order */
static const romm_platform *lib_at(lib_ctx *l, int sel)
{
	int i, k = 1;   /* row 0 is the search */

	for (int pass = 0; pass < 2; pass++)
		for (i = 0; i < l->n; i++) {
			bool here = l->p[i].tag && shelf_of(l->a, l->p[i].tag);

			if (here != (pass == 0)) continue;
			if (k++ == sel) return here ? &l->p[i] : NULL;
		}
	return NULL;
}

static menu_result lib_key(app *a, void *ctx, in_button key, int sel)
{
	lib_ctx *l = ctx;
	const romm_platform *p;

	if (l->asked || l->failed || !l->n) return MENU_STAY;
	if (key == IN_Y || (key == IN_ACCEPT && sel == 0)) {
		char q[128] = "";

		if (keyboard_prompt(a, T(S_ROMM_SEARCH_ALL), q, (int)sizeof q) != KB_ACCEPT || !q[0])
			return MENU_STAY;
		games_page(a, NULL, q, l->p, l->n);
		return MENU_CHANGED;
	}
	if (key != IN_ACCEPT || !(p = lib_at(l, sel))) return MENU_STAY;
	uisound_play(DS_SOUND_ACCEPT);
	games_page(a, p, "", NULL, 0);
	return MENU_CHANGED;
}

static void library_page(app *a)
{
	static lib_ctx l;

	memset(&l, 0, sizeof l);
	l.a = a;
	l.asked = romm_job_platforms();
	l.failed = !l.asked;
	menu_run(a, &(menu_style){ .accent = MENU_ZYPEROS, .fixed_w = menu_std_width(a) },
	         lib_build, lib_key, &l);
	romm_job_drop();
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
