/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Text page (DESIGN.md 11.80): every string the launcher
 * shows (res/strings, src/i18n_ids.h), in each language Left/Right go
 * through, each marked where it is wider than a menu row's room in the
 * row's own type: the words a screen may cut. A shows the marked ones
 * alone, or all again. The row under the cursor and a heading wider than
 * the page slide to their ends, as every line of the pages does
 * (dt_text). The page itself stays English; the language that is
 * on comes back as each frame's reading ends. */
#include "devtools_page.h"

#include "ds/mark.h"         /* ds_more */
#include "i18n.h"
#include "panel.h"
#include "uisound.h"

#include <string.h>

static struct {
	lang     lang;
	bool     wide_only;
	int      sel, top;
	/* the strings shown: their ids; and how many are wide */
	int      ids[S_COUNT];
	int      n, wide;
	lang     counted;      /* the language `ids` was made for, -1 none */
	bool     counted_wide;
} g_tx;

/* A menu row's room for its words: the panel's widest content, less the
 * row's insets on both sides */
static int room(void) { return menu_most_w() - 2 * DT_ROW_IN; }

static bool is_wide(TTF_Font *f, const char *s)
{
	return ui_text_width(f, s) > room();
}

/* The list for the language chosen, read in it, the one on put back */
static void count(void)
{
	const lang was = i18n_lang();
	TTF_Font *f = ui_font(UI_F_MENU);
	int id;

	if (g_tx.counted == g_tx.lang && g_tx.counted_wide == g_tx.wide_only) return;
	i18n_set(g_tx.lang);
	g_tx.n = g_tx.wide = 0;
	for (id = 0; id < S_COUNT; id++) {
		const char *s = T((str_id)id);
		const bool w = *s && is_wide(f, s);

		g_tx.wide += w;
		if (!g_tx.wide_only || w) g_tx.ids[g_tx.n++] = id;
	}
	i18n_set(was);
	g_tx.counted = g_tx.lang;
	g_tx.counted_wide = g_tx.wide_only;
	if (g_tx.sel >= g_tx.n) g_tx.sel = g_tx.n ? g_tx.n - 1 : 0;
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	TTF_Font *f = ui_font(UI_F_META), *menu = ui_font(UI_F_MENU);
	const lang was = i18n_lang();
	const int bottom = dt_content_bottom(r);
	SDL_Rect box = { r->x, r->y + DT_ROW_H + DS_GRID, r->w, 0 };
	int vis, i;
	char head[96];

	count();
	box.h = bottom - box.y;
	vis = box.h / DT_ROW_H;
	snprintf(head, sizeof head, "%s \xc2\xb7 %d strings \xc2\xb7 %d wider than a row", lang_name(g_tx.lang),
	         S_COUNT, g_tx.wide);
	dt_line_draw(a, r->x + DT_ROW_IN, r->y, head, t->text_soft, -1);
	if (g_tx.sel < g_tx.top) g_tx.top = g_tx.sel;
	if (g_tx.sel >= g_tx.top + vis) g_tx.top = g_tx.sel - vis + 1;
	/* Other screens' words, held to their own shots, not to this page's
	 * cut (ui_fit_away): here each is cut on purpose */
	ui_fit_away(true);
	i18n_set(g_tx.lang);
	for (i = g_tx.top; i < g_tx.n && i < g_tx.top + vis; i++) {
		const int id = g_tx.ids[i], y = box.y + (i - g_tx.top) * DT_ROW_H, mid = y + DT_ROW_H / 2;
		const char *s = T((str_id)id);
		const bool wide = *s && is_wide(menu, s), sel = i == g_tx.sel;
		char num[24], fit[200];
		SDL_Color c = dt_col(sel ? t->on_accent : t->text), m = dt_col(sel ? t->on_accent : t->warning);
		int nw;

		if (sel) ui_round_rect(a->r, &(SDL_Rect){ box.x, y, box.w, DT_ROW_H }, DS_RADIUS_ROW, dt_col(t->accent));
		snprintf(num, sizeof num, wide ? "Wide \xc2\xb7 %d" : "%d", id);
		nw = ui_text_tabular_width(f, num);
		ui_text_tabular(a->r, f, num, box.x + box.w - DT_ROW_IN, ui_cap_y(f, mid), 1,
		                wide ? m : dt_col(sel ? t->on_accent : t->text_dim));
		/* each string cut to its room on purpose, the mark saying which
		 * would be cut in a row; the one under the cursor slides to its
		 * end, whole (dt_text) */
		if (sel && *s) {
			dt_text(a, f, s, box.x + DT_ROW_IN, ui_cap_y(f, mid), box.w - 3 * DT_ROW_IN - nw, c, true);
		} else {
			ui_fit_text(f, *s ? s : "(empty)", fit, sizeof fit, box.w - 3 * DT_ROW_IN - nw);
			ui_text(a->r, f, fit, box.x + DT_ROW_IN, ui_cap_y(f, mid), -1, *s ? c : dt_col(t->text_dim));
		}
	}
	i18n_set(was);
	ui_fit_away(false);
	if (g_tx.top > 0) ds_more(a->r, (float)(box.x + box.w / 2), (float)(box.y - DS_MORE_H - 2), true, dt_col(t->text_dim));
	if (g_tx.top + vis < g_tx.n)
		ds_more(a->r, (float)(box.x + box.w / 2), (float)(box.y + vis * DT_ROW_H + 2), false, dt_col(t->text_dim));
	dt_foot(a, r, (key_hint[]){ { "A", g_tx.wide_only ? "Show All" : "Wide Only" }, { KEYHINT_LEFT_RIGHT, "Language" },
	                            { "Y", "Snapshot" }, { "B", "Back" } }, 4);
}

static void enter(void)
{
	g_tx.lang = i18n_lang() < LANG_COUNT ? i18n_lang() : LANG_EN;
	g_tx.sel = g_tx.top = 0;
	g_tx.wide_only = false;
	g_tx.counted = (lang)-1;
}

static void leave(void) { }

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (dir) {
		g_tx.lang = (lang)(((int)g_tx.lang + dir + LANG_COUNT) % LANG_COUNT);
		g_tx.sel = g_tx.top = 0;
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
	}
	count();
	if (g_tx.n && in_repeat(&a->in, IN_UP)) g_tx.sel = list_step_heard(a, IN_UP, g_tx.n, g_tx.sel);
	if (g_tx.n && in_repeat(&a->in, IN_DOWN)) g_tx.sel = list_step_heard(a, IN_DOWN, g_tx.n, g_tx.sel);
	if (a->in.pressed[IN_ACCEPT]) {
		g_tx.wide_only = !g_tx.wide_only;
		g_tx.sel = g_tx.top = 0;
		uisound_play(DS_SOUND_ACCEPT);
	}
}

static bool back(app *a) { (void)a; return false; }

/* The snapshot: every wide string of the language shown, whole */
static void snap(FILE *f)
{
	const lang was = i18n_lang();
	TTF_Font *menu = ui_font(UI_F_MENU);
	int id;

	fprintf(f, "Language: %s (%s), a row's room %d units\n\nWider than a row:\n", lang_name(g_tx.lang),
	        lang_code(g_tx.lang), room());
	i18n_set(g_tx.lang);
	for (id = 0; id < S_COUNT; id++) {
		const char *s = T((str_id)id);

		if (*s && is_wide(menu, s)) fprintf(f, "%d\t%d\t%s\n", id, ui_text_width(menu, s), s);
	}
	i18n_set(was);
}

static void line(char *out, size_t n)
{
	snprintf(out, n, "%d Languages", (int)LANG_COUNT);
}

static unsigned tick(unsigned now)
{
	(void)now;
	return (unsigned)g_tx.lang * 1000003u + (unsigned)g_tx.sel * 131u + (unsigned)g_tx.top + (unsigned)g_tx.wide_only;
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "text") && strcmp(what, "text-wide")) return false;
	enter();
	if (!strcmp(what, "text-wide")) {
		g_tx.lang = LANG_DE;
		g_tx.wide_only = true;
	}
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_text_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
