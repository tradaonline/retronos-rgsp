/* SPDX-License-Identifier: GPL-3.0-only */
/* See src/coreopts_page.h. */
#include "coreopts_page.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "confirmq.h"
#include "coreopts.h"
#include "db.h"
#include "i18n.h"
#include "ingame_screen.h"
#include "menu_panel.h"
#include "panel.h"
#include "platform.h"
#include "ui.h"
#include "uisound.h"

static void on_option_line(const char *line, void *ctx)
{
	codefs *out = ctx;
	codef o;

	/* An OPTMORE line carries on the option before it */
	if (out->n > 0 && codef_parse_more(line, &out->opt[out->n - 1])) return;
	if (!codef_parse_line(line, &o)) return;
	if (out->n >= CODEFS_MAX) {
		codef_clear(&o);
		return;
	}
	out->opt[out->n++] = o;
}

static void load_current(coreopts_ui *ui)
{
	int i, k, n;

	for (i = 0; i < ui->defs.n; i++) {
		codef *o = &ui->defs.opt[i];
		const char *pick = o->deflt[0] ? o->deflt : (o->nvals ? o->vals[0] : "");

		if (o->value[0]) pick = o->value;
		/* The last of the option's lines in what the game is sent, as
		 * Diatom keeps the last SETOPT of a key: every system's go before
		 * the system's own (coreopt_nth), so the system's pick shows, not
		 * an every-system default under it. The first one showed mGBA's
		 * Super Game Boy borders off on a shelf whose pick was on, which
		 * the core ran with. */
		n = plat_coreopt_count(ui->tag);
		for (k = 0; k < n; k++) {
			const char *kv = plat_coreopt(ui->tag, k);
			size_t len = strlen(o->key);

			if (kv && !strncmp(kv, o->key, len) && kv[len] == '=') pick = kv + len + 1;
		}
		snprintf(ui->cur[i], sizeof ui->cur[i], "%s", pick);
		if (codef_value_index(o, ui->cur[i]) < 0 && o->nvals > 0)
			snprintf(ui->cur[i], sizeof ui->cur[i], "%s", o->vals[0]);
	}
}

/* The core's options by key, for the library's rows of them */
static int opt_keys(const coreopts_ui *ui, const char **keys)
{
	int i;

	for (i = 0; i < ui->defs.n; i++) keys[i] = ui->defs.opt[i].key;
	return ui->defs.n;
}

/* Whether some option has a row of the player's for this system: Reset
 * Core Settings is live while one has, as Reset Buttons is while the
 * buttons shown differ from their default (11.28) */
static void find_own(coreopts_ui *ui)
{
	const char *keys[CODEFS_MAX];
	int n = opt_keys(ui, keys);

	ui->own = !ui->empty && coreopts_own(db_lib(), ui->tag, keys, n) > 0;
}

/* Live OPTIONS from the resident only. No userdata cache: Core Settings is
 * in-game, and without a running core there is nothing to show. */
static void gather(coreopts_ui *ui)
{
	char path[512];
	char allow[CODEFS_ALLOW_MAX][CODEFS_KEY_MAX];
	int n_allow;

	codefs_clear(&ui->defs);
	ui->empty = false;

	if (plat_resident_ready())
		plat_resident_options(on_option_line, &ui->defs, 400);

	snprintf(path, sizeof path, "%s/coreopts-show.cfg", P_ROOT);
	n_allow = codefs_load_allow(path, ui->core, allow, CODEFS_ALLOW_MAX);
	codefs_filter(&ui->defs, allow, n_allow);
	if (ui->defs.n == 0) ui->empty = true;
	else load_current(ui);
	find_own(ui);
}

static void keep(coreopts_ui *ui, int i)
{
	char key[160];
	codef *o;
	const char *deflt;

	if (i < 0 || i >= ui->defs.n) return;
	o = &ui->defs.opt[i];
	codef_db_key(ui->tag, o->key, key, sizeof key);
	/* The core's default (its OPTION line's, else its first value) counts
	 * only where ZyperOS gives none: a pick of the value the game gets with
	 * no row drops the key, so a later device default can still apply;
	 * any other pick is kept, the core's own default too, or ZyperOS's
	 * (DMG Green for mGBA's Game Boy) would come back at the next start */
	deflt = o->deflt[0] ? o->deflt : (o->nvals > 0 ? o->vals[0] : "");
	if (coreopt_at_default(plat_coreopt_default(ui->tag, o->key), deflt, ui->cur[i]))
		db_del(db_lib(), key);
	else
		db_set_str(db_lib(), key, ui->cur[i]);
	plat_coreopts_invalidate();
	plat_resident_line("SETOPT\tkey=%s\tvalue=%s", o->key, ui->cur[i]);
	find_own(ui);
}

void coreopts_ui_init(coreopts_ui *ui, const char *tag, const char *core)
{
	memset(ui, 0, sizeof *ui);
	snprintf(ui->tag, sizeof ui->tag, "%s", tag ? tag : "");
	snprintf(ui->core, sizeof ui->core, "%s", core ? core : "");
	gather(ui);
}

void coreopts_ui_finish(coreopts_ui *ui)
{
	if (ui) codefs_clear(&ui->defs);
}

int coreopts_ui_count(const coreopts_ui *ui)
{
	if (!ui || ui->empty) return 0;
	return ui->defs.n;
}

int coreopts_ui_rows(coreopts_ui *ui, menu_row *rows, int max)
{
	int i, n = 0;

	memset(ui->sound, 0, sizeof ui->sound);
	memset(ui->choice, 0, sizeof ui->choice);

	if (ui->empty || ui->defs.n == 0) {
		if (max > 0) rows[n++] = MENU_NOTE(T(S_SYSMENU_CORE_SETTINGS_EMPTY));
		return n;
	}

	/* Options, then Reset Core Settings: no rule/note footer. The row's
	 * label is already the option's words; a pinned caption that repeated
	 * them said nothing. */
	for (i = 0; i < ui->defs.n && n < max; i++) {
		codef *o = &ui->defs.opt[i];
		int v, k;

		v = codef_value_index(o, ui->cur[i]);
		if (v < 0) v = 0;
		/* The core's words for the value where it has some (FBNeo's
		 * "AES Japan (Japanese)", not AES_JAP); what is kept and sent
		 * stays the value */
		rows[n] = (menu_row){ o->desc[0] ? o->desc : o->key,
		                      o->nvals ? codef_label(o, v) : ui->cur[i], true };
		ui->sound[n] = MENU_SND_RING;
		for (k = 0; k < o->nvals && k < CODEFS_VALUES_MAX; k++)
			ui->labels[i][k] = codef_label(o, k);
		ui->choice[n] = (menu_choice){
			.n = (unsigned char)(o->nvals > 255 ? 255 : o->nvals),
			.cur = (unsigned char)v,
			.labels = ui->labels[i],
		};
		n++;
	}
	/* Last, as Cheats' Turn All Off is: live while some option has a pick
	 * of the player's, quiet otherwise, as Reset Buttons is; no value and
	 * no choices, so A is the page's, which asks first (11.65) */
	if (n < max) rows[n++] = (menu_row){ T(S_SYSMENU_CORE_SETTINGS_RESET), NULL, ui->own };
	return n;
}

bool coreopts_ui_key(coreopts_ui *ui, in_button key, int sel)
{
	int d = 0;

	if (ui->empty) return false;
	if (sel < 0 || sel >= ui->defs.n) return false;
	/* A is the runner's (menu_choice): two values flip, more open a list,
	 * each applied as Left/Right here. */
	if (key == IN_LEFT) d = -1;
	else if (key == IN_RIGHT) d = 1;
	else return false;

	{
		codef *o = &ui->defs.opt[sel];
		int cur = codef_value_index(o, ui->cur[sel]);
		int to = codef_value_step(o, cur < 0 ? 0 : cur, d);

		if (o->nvals <= 0) return true;
		snprintf(ui->cur[sel], sizeof ui->cur[sel], "%s", o->vals[to]);
		keep(ui, sel);
	}
	return true;
}

bool coreopts_ui_is_reset(const coreopts_ui *ui, int sel)
{
	return ui && !ui->empty && sel == ui->defs.n;
}

int coreopts_ui_reset(coreopts_ui *ui)
{
	const char *keys[CODEFS_MAX];
	int i, n, gone;

	if (!ui || ui->empty) return 0;
	for (i = 0; i < ui->defs.n; i++) {
		codef *o = &ui->defs.opt[i];
		const char *key = o->key;
		/* What the game gets with no row (keep's rule): ZyperOS's default
		 * where it gives one the core offers, else the core's own */
		const char *zy = plat_coreopt_default(ui->tag, o->key);
		const char *core = o->deflt[0] ? o->deflt : (o->nvals > 0 ? o->vals[0] : "");
		const char *to = zy && codef_value_index(o, zy) >= 0 ? zy : core;
		const bool had = coreopts_own(db_lib(), ui->tag, &key, 1) > 0;

		if (!to[0]) continue;
		/* Sent where it changes, and where a row of the player's went: the
		 * core runs what that row said, whatever the page showed */
		if (had || strcmp(ui->cur[i], to)) {
			plat_resident_line("SETOPT\tkey=%s\tvalue=%s", o->key, to);
			fprintf(stderr, "coreopts: %s back to %s\n", o->key, to);
		}
		snprintf(ui->cur[i], sizeof ui->cur[i], "%s", to);
	}
	n = opt_keys(ui, keys);
	gone = coreopts_reset(db_lib(), ui->tag, keys, n);
	plat_coreopts_invalidate();
	find_own(ui);
	fprintf(stderr, "coreopts: Reset Core Settings, %d rows of %s forgotten\n", gone, ui->tag);
	return gone;
}

typedef struct {
	coreopts_ui       ui;
	SDL_Texture      *bg;
	const char       *name;   /* the system's, for the question */
	const menu_style *st;
	bool              quit;
} cop_page;

static int cop_build(void *ctx, menu_row *rows, int max, const char **heading)
{
	cop_page *pg = ctx;

	*heading = T(S_SYSMENU_CORE_SETTINGS);
	return coreopts_ui_rows(&pg->ui, rows, max);
}

static menu_result cop_key(app *a, void *ctx, in_button key, int sel)
{
	cop_page *pg = ctx;

	/* X is Quit here too, as from any row of the in-game menu this page
	 * opened from (DESIGN.md 11.28, gm_x_row): heard as A is, and done by
	 * the menu's own Quit once the page has closed */
	if (key == IN_X) {
		uisound_play(DS_SOUND_ACCEPT);
		pg->quit = true;
		return MENU_DONE;
	}
	/* Reset Core Settings asks first, on Cancel, as Reset Buttons does
	 * (11.3's question): every game of the system loses its picks */
	if (key == IN_ACCEPT && coreopts_ui_is_reset(&pg->ui, sel)) {
		char q[512];

		if (!pg->ui.own) return MENU_STAY;
		cq_text(CQ_COREOPTS_RESET, q, sizeof q, pg->name);
		if (confirm_ask_over(a, CQ_COREOPTS_RESET, q, pg->st, pg)) coreopts_ui_reset(&pg->ui);
		return MENU_STAY;
	}
	coreopts_ui_key(&pg->ui, key, sel);
	return MENU_STAY;
}

static void cop_backdrop(app *a, void *ctx, float k)
{
	cop_page *pg = ctx;

	if (pg->bg) paused_backdrop(a, pg->bg, k);
}

static menu_result cop_power(app *a, void *ctx)
{
	(void)a; (void)ctx;
	plat_note_power_pressed();
	plat_resident_line("STOP");
	return MENU_DONE;
}

bool coreopts_page(app *a, const system_cfg *s, SDL_Texture *bg)
{
	/* On the heap: with libretro's 128 values an option (CODEFS_VALUES_MAX)
	 * the page's state is some 370 KB */
	cop_page *pg = calloc(1, sizeof *pg);
	menu_style st;
	bool quit;

	if (!pg) return false;
	coreopts_ui_init(&pg->ui, s->tag, s->core);
	pg->bg = bg;
	pg->name = s->name;
	pg->st = &st;

	memset(&st, 0, sizeof st);
	st.fixed_w = gm_width(a);
	st.follow_tint = true;
	st.sound = pg->ui.sound;
	st.choices = pg->ui.choice;
	st.sel_out = &pg->ui.sel;
	st.backdrop = cop_backdrop;
	st.on_power = cop_power;
	menu_run(a, &st, cop_build, cop_key, pg);
	coreopts_ui_finish(&pg->ui);
	quit = pg->quit;
	free(pg);
	if (quit) fprintf(stderr, "coreopts: X on the page, Quit\n");
	return quit;
}

/* Host shots only: load the fixture cache so the page can be drawn without
 * a resident. The real page never reads that cache. */
static void gather_shot(coreopts_ui *ui)
{
	char path[512];
	char allow[CODEFS_ALLOW_MAX][CODEFS_KEY_MAX];
	int n_allow;

	codefs_clear(&ui->defs);
	ui->empty = false;
	codefs_cache_path(P_USERDATA, ui->core, path, sizeof path);
	if (!codefs_load_file(&ui->defs, path))
		ui->empty = true;
	snprintf(path, sizeof path, "%s/coreopts-show.cfg", P_ROOT);
	n_allow = codefs_load_allow(path, ui->core, allow, CODEFS_ALLOW_MAX);
	codefs_filter(&ui->defs, allow, n_allow);
	if (ui->defs.n == 0) ui->empty = true;
	else load_current(ui);
	find_own(ui);
}

void coreopts_shot_draw(app *a, int row)
{
	static coreopts_ui ui;   /* some 370 KB, so not on the stack */
	menu_row rows[CODEFS_MAX + 4];
	const system_cfg *s;
	int n, sel;

	if (!a || a->sys.count <= 0) return;
	s = &a->sys.systems[a->sys_cursor];
	memset(&ui, 0, sizeof ui);
	snprintf(ui.tag, sizeof ui.tag, "%s", s->tag);
	snprintf(ui.core, sizeof ui.core, "%s", s->core);
	gather_shot(&ui);
	n = coreopts_ui_rows(&ui, rows, CODEFS_MAX + 4);
	if (n > 0) {
		sel = row >= 0 && row < n ? row : 0;
		ui_scrim(a->r, 0);
		menu_draw(a, T(S_SYSMENU_CORE_SETTINGS), rows, n, sel,
		          gm_width(a), MENU_ZYPEROS);
	}
	coreopts_ui_finish(&ui);
}
