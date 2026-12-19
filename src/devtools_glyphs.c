/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Glyphs page (DESIGN.md 11.80): every control of a
 * handheld as the launcher draws its glyph (11.9), with the word printed on
 * it, its cap and the evdev code it sends; Left/Right go through the
 * handhelds this build links (plat_profile_at: every one on a computer, the
 * device's own and the ones its image carries on a handheld), its own
 * first. Up/Down choose one, the readout drawing it large, pressed. */
#include "devtools_page.h"

#include "devtools.h"
#include "panel.h"
#include "uisound.h"

#include <string.h>

/* The readout's glyphs: the tutorial's size (11.9) */
#define GL_BIG (12 * DS_GRID)

static struct {
	int at, sel, top;
} g_gl;

static const device_profile *shown(void)
{
	const device_profile *p = plat_profile_at(g_gl.at);

	return p ? p : plat_profile();
}

static int profiles(void)
{
	int n = 0;

	while (plat_profile_at(n)) n++;
	return n > 0 ? n : 1;
}

static const char *cap_name(dev_cap c)
{
	static const char *const N[] = { "Round", "Pill", "Rocker", "D-Pad", "Shoulder", "Stick", "Crescent" };

	return (unsigned)c < sizeof N / sizeof N[0] ? N[c] : "-";
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	const device_profile *p = shown();
	SDL_Rect ro, rw;
	dt_row rows[48];
	char v[48][48];
	int i, n = p->n_buttons < 48 ? p->n_buttons : 48;

	/* the readout: the handheld's name over its glyph large, at rest and
	 * pressed */
	dt_split(r, DT_READOUT_W, ui_font_line(UI_F_META) + 4 * DS_GRID + GL_BIG, &ro, &rw);
	{
		/* the handheld's name, and which of the linked ones at the right */
		char of[16];

		TTF_Font *f = ui_font(UI_F_META);
		const int room = ro.w - 2 * DT_ROW_IN;
		const bool beside = ui_text_width(f, p->name) + 2 * DS_GRID + ui_text_width(f, "99 / 99") <= room;

		snprintf(of, sizeof of, "%d / %d", g_gl.at + 1, profiles());
		dt_fits(f, p->name, room);
		dt_line_room(a, ro.x + DT_ROW_IN, ro.y, p->name, t->text_soft, -1,
		             beside ? room - ui_text_width(f, "99 / 99") - 2 * DS_GRID : room);
		/* beside the name, or under the glyphs in a wide screen's column */
		if (beside) dt_line_draw(a, ro.x + ro.w - DT_ROW_IN, ro.y, of, t->text_dim, 1);
		else dt_line_draw(a, ro.x + DT_ROW_IN, ro.y + ui_font_line(UI_F_META) + 4 * DS_GRID + GL_BIG, of, t->text_dim, -1);
	}
	if (n > 0 && g_gl.sel < n) {
		const dev_button *b = &p->buttons[g_gl.sel];
		const int y = ro.y + ui_font_line(UI_F_META) + 2 * DS_GRID + GL_BIG / 2, w = ui_button_width(b->label, GL_BIG);

		ui_button(a->r, b->label, ro.x + DT_ROW_IN + w / 2, y, GL_BIG, UI_BUTTON_PLAIN);
		ui_button_pressed(a->r, b->label, ro.x + DT_ROW_IN + w + 4 * DS_GRID + w / 2, y, GL_BIG, UI_BUTTON_PLAIN,
		                  1.0f, 1.0f, 1.0f);
	}
	for (i = 0; i < n; i++) {
		const dev_button *b = &p->buttons[i];
		const int code = dev_code_of(&p->input, b->id);
		char ct[32];

		devtools_code_text(code, ct, sizeof ct);
		snprintf(v[i], sizeof v[i], "%s \xc2\xb7 %s", cap_name(b->cap), code >= 0 ? ct : "-");
		rows[i] = (dt_row){ b->label, v[i], false };
	}
	g_gl.top = dt_list(a, &rw, rows, n, g_gl.sel, g_gl.top);
	dt_foot(a, r, (key_hint[]){ { KEYHINT_LEFT_RIGHT, "Handheld" }, { "Y", "Snapshot" }, { "L1/R1", "Page" },
	                            { "B", "Back" } }, 4);
}

static void enter(void)
{
	int i;

	g_gl.sel = g_gl.top = 0;
	/* its own first */
	for (i = 0, g_gl.at = 0; plat_profile_at(i); i++)
		if (plat_profile_at(i) == plat_profile()) g_gl.at = i;
}

static void leave(void) { }

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (dir) {
		const int n = profiles();

		if (n < 2) uisound_play(DS_SOUND_EDGE);
		else {
			g_gl.at = (g_gl.at + dir + n) % n;
			g_gl.sel = g_gl.top = 0;
			moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
		}
	}
	if (in_repeat(&a->in, IN_UP)) g_gl.sel = list_step_heard(a, IN_UP, shown()->n_buttons, g_gl.sel);
	if (in_repeat(&a->in, IN_DOWN)) g_gl.sel = list_step_heard(a, IN_DOWN, shown()->n_buttons, g_gl.sel);
	if (a->in.pressed[IN_ACCEPT]) uisound_play(DS_SOUND_DENY);
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	int k, i;

	for (k = 0; plat_profile_at(k); k++) {
		const device_profile *p = plat_profile_at(k);

		fprintf(f, "%s (%s):\n", p->name, p->id);
		for (i = 0; i < p->n_buttons; i++) {
			char ct[32];

			devtools_code_text(dev_code_of(&p->input, p->buttons[i].id), ct, sizeof ct);
			fprintf(f, "  %s\t%s\t%s\n", p->buttons[i].label, cap_name(p->buttons[i].cap), ct);
		}
	}
}

static void line(char *out, size_t n)
{
	snprintf(out, n, "%d Handheld%s", profiles(), profiles() == 1 ? "" : "s");
}

static unsigned tick(unsigned now)
{
	(void)now;
	return (unsigned)(g_gl.at * 4096 + g_gl.sel * 64 + g_gl.top);
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "glyphs")) return false;
	enter();
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_glyphs_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
