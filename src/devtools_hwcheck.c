/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Hardware Check page (DESIGN.md 11.80): the motor's buzz
 * at each of Rumble's levels and the lights one at a time, on every
 * handheld with a motor or lights. It was the Brick's and the Smart Pro's
 * test kits' page, Y on MENU > About (src/device/brick_kit.c); here the
 * motor is Rumble's own buzz (plat_rumble_buzz, the same duty cycle as a
 * game's) and the walk is src/ledwalk.h's, through the LED class, with the
 * lights' own power where a handheld has one (plat_lights_power). Each
 * starts on A alone, and a walk stopped or left turns off what it lit. */
#include "devtools_page.h"

#include "ledwalk.h"
#include "panel.h"
#include "uisound.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

/* The motor's levels, Rumble's (src/rumble.h): its share of full, each buzz
 * as long as Rumble's step's */
#define HC_BUZZ_MS 300
static const struct { const char *name; float scale; } LEVEL[] = {
	{ "Low", 0.35f }, { "Medium", 0.65f }, { "Full", 1.0f },
};
#define HC_LEVELS ((int)(sizeof LEVEL / sizeof LEVEL[0]))

static struct {
	int      sel;             /* 0 Rumble, 1 Lights */
	int      level;
	char     names[KW_NAMES][KW_NAME];
	int      nnames;
	kw_led   leds[KW_LEDS];
	int      nleds;
	kw_walk  walk;
	char     last[96];        /* what the last A did */
} g_hc;

/* The LED devices' names, and the LEDs among them */
static void leds_read(void)
{
	char path[512];
	DIR *d = opendir(dt_path("/sys/class/leds", path, sizeof path));
	struct dirent *e;

	g_hc.nnames = 0;
	while (d && (e = readdir(d)) && g_hc.nnames < KW_NAMES)
		if (e->d_name[0] != '.') snprintf(g_hc.names[g_hc.nnames++], KW_NAME, "%.47s", e->d_name);
	if (d) closedir(d);
	g_hc.nleds = kw_group((const char (*)[KW_NAME])g_hc.names, g_hc.nnames, g_hc.leds, KW_LEDS);
}

static int led_num(const char *name, const char *file)
{
	char abs[160], v[16];

	snprintf(abs, sizeof abs, "/sys/class/leds/%s/%s", name, file);
	return dt_read(abs, v, sizeof v) && v[0] ? atoi(v) : -1;
}

/* One of the walk's steps, done: the lights' power, or a channel's level */
static void act(const kw_act *k)
{
	char abs[160], path[512];
	FILE *f;

	if (k->kind == KW_ACT_POWER_ON || k->kind == KW_ACT_POWER_OFF) {
		plat_lights_power(k->kind == KW_ACT_POWER_ON);
		return;
	}
	snprintf(abs, sizeof abs, "/sys/class/leds/%s/brightness", g_hc.names[g_hc.leds[k->led].ch[k->ch]]);
	if ((f = fopen(dt_path(abs, path, sizeof path), "w"))) {
		fprintf(f, "%d", k->value);
		fclose(f);
	}
}

static void walk_start(unsigned now)
{
	static unsigned char held[KW_LEDS][3];
	int i, c;

	leds_read();
	for (i = 0; i < g_hc.nleds; i++)
		for (c = 0; c < g_hc.leds[i].nch; c++) {
			const int b = led_num(g_hc.names[g_hc.leds[i].ch[c]], "brightness");

			held[i][c] = (unsigned char)(b < 0 ? 0 : b > 255 ? 255 : b);
		}
	fprintf(stderr, "devtools: lights: walk of %d\n", g_hc.nleds);
	kw_start(&g_hc.walk, g_hc.leds, g_hc.nleds, (const unsigned char (*)[3])held, now);
}

/* The walk ended here and now, its steps taken waiting between them: the
 * page is going, so nothing else draws meanwhile (a few writes) */
static void walk_end(void)
{
	kw_act k;

	if (!kw_running(&g_hc.walk)) return;
	kw_stop(&g_hc.walk, plat_now_ms());
	while (kw_running(&g_hc.walk)) {
		const unsigned now = plat_now_ms(), due = kw_due(&g_hc.walk);

		if (kw_next(&g_hc.walk, now, &k)) act(&k);
		else if ((int)(due - now) > 0) SDL_Delay(due - now);
	}
}

static void lights_value(char *out, size_t n)
{
	if (g_hc.walk.state != KW_IDLE) kw_text(&g_hc.walk, out, n);
	else if (!g_hc.nleds) snprintf(out, n, "None Found");
	else snprintf(out, n, "%d Light%s", g_hc.nleds, g_hc.nleds == 1 ? "" : "s");
}

static int rows_of(dt_row *rows, char (*v)[64])
{
	int n = 0;

	if (plat_has_rumble()) snprintf(v[n], 64, "%s", LEVEL[g_hc.level].name);
	else snprintf(v[n], 64, "No Motor");
	rows[n] = (dt_row){ "Rumble", v[n], !plat_has_rumble() };
	n++;
	lights_value(v[n], 64);
	rows[n] = (dt_row){ "Lights", v[n], !g_hc.nleds };
	n++;
	snprintf(v[n], 64, "%s", plat_has_rumble() ? "Rumble's Buzz" : "None");
	rows[n] = (dt_row){ "Motor", v[n], false };
	n++;
	if (kw_running(&g_hc.walk) && g_hc.walk.shown < g_hc.nleds)
		snprintf(v[n], 64, "%s", g_hc.leds[g_hc.walk.shown].stem);
	else snprintf(v[n], 64, "None");
	rows[n] = (dt_row){ "Lit", v[n], false };
	n++;
	snprintf(v[n], 64, "%s", g_hc.last[0] ? g_hc.last : "Nothing Yet");
	rows[n] = (dt_row){ "Last", v[n], false };
	return n + 1;
}

/* The readout: each light as a dot in the kernel's order, the lit one in
 * **accent-ink** */
static void lights_draw(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	const int per = r->w / (6 * DS_GRID) > 0 ? r->w / (6 * DS_GRID) : 1, dot = 2 * DS_GRID;
	int i;

	for (i = 0; i < g_hc.nleds; i++) {
		const int cx = r->x + DT_ROW_IN + (i % per) * 6 * DS_GRID + dot, cy = r->y + (i / per) * 6 * DS_GRID + dot;
		const bool lit = kw_running(&g_hc.walk) && g_hc.walk.shown == i;

		if (cy + dot > r->y + r->h) break;
		ui_round_rect(a->r, &(SDL_Rect){ cx - dot, cy - dot, 2 * dot, 2 * dot }, dot,
		              dt_col(lit ? t->accent_ink : t->track));
	}
	if (!g_hc.nleds) dt_line_draw(a, r->x + DT_ROW_IN, r->y, "No lights in /sys/class/leds", t->text_soft, -1);
}

static void body(app *a, const SDL_Rect *r)
{
	SDL_Rect ro, rw;
	dt_row rows[8];
	char v[8][64];
	const int n = rows_of(rows, v), lines = (g_hc.nleds + 13) / 14;
	int i;

	dt_split(r, DT_READOUT_W, (lines > 0 ? lines : 1) * 6 * DS_GRID + DS_GRID, &ro, &rw);
	lights_draw(a, &ro);
	for (i = 0; i < n && rw.y + (i + 1) * DT_ROW_H <= rw.y + rw.h; i++)
		dt_row_draw(a, rw.x, rw.y + i * DT_ROW_H, rw.w, &rows[i], i == g_hc.sel);
	dt_foot(a, r, (key_hint[]){ { "A", g_hc.sel ? (kw_running(&g_hc.walk) ? "Stop" : "Walk") : "Buzz" },
	                            { KEYHINT_LEFT_RIGHT, "Level" }, { "Y", "Snapshot" },
	                            { "L1/R1", "Page" }, { "B", "Back" } }, 5);
}

static void enter(void)
{
	g_hc.sel = 0;
	g_hc.level = HC_LEVELS - 1;
	memset(&g_hc.walk, 0, sizeof g_hc.walk);
	leds_read();
}

static void leave(void) { walk_end(); }

static void keys(app *a)
{
	if (in_repeat(&a->in, IN_UP)) g_hc.sel = list_step_heard(a, IN_UP, 2, g_hc.sel);
	if (in_repeat(&a->in, IN_DOWN)) g_hc.sel = list_step_heard(a, IN_DOWN, 2, g_hc.sel);
	/* The level only, on its row: the buzz waits for A */
	if (g_hc.sel == 0 && plat_has_rumble()) {
		const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

		if (dir) {
			const int to = g_hc.level + dir;

			if (to < 0 || to >= HC_LEVELS) uisound_play(DS_SOUND_EDGE);
			else {
				g_hc.level = to;
				moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
			}
		}
	}
	if (!a->in.pressed[IN_ACCEPT]) return;
	if (g_hc.sel == 0) {
		if (!plat_has_rumble() || !plat_rumble_buzz(LEVEL[g_hc.level].scale, HC_BUZZ_MS)) {
			uisound_play(DS_SOUND_DENY);
			return;
		}
		snprintf(g_hc.last, sizeof g_hc.last, "Buzzed %d ms at %s", HC_BUZZ_MS, LEVEL[g_hc.level].name);
		fprintf(stderr, "devtools: rumble: %d ms at %.2f\n", HC_BUZZ_MS, LEVEL[g_hc.level].scale);
		uisound_play(DS_SOUND_ACCEPT);
		return;
	}
	if (kw_running(&g_hc.walk)) {
		kw_stop(&g_hc.walk, plat_now_ms());
		uisound_play(DS_SOUND_BACK);
	} else if (g_hc.nleds) {
		walk_start(plat_now_ms());
		snprintf(g_hc.last, sizeof g_hc.last, "Walked %d", g_hc.nleds);
		uisound_play(DS_SOUND_ACCEPT);
	} else {
		uisound_play(DS_SOUND_DENY);
	}
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	dt_row rows[8];
	char v[8][64];
	int n = rows_of(rows, v), i;

	for (i = 0; i < n; i++) fprintf(f, "%s: %s\n", rows[i].l, rows[i].v);
	fprintf(f, "\nLED devices (/sys/class/leds), max_brightness:\n");
	for (i = 0; i < g_hc.nnames; i++)
		fprintf(f, "%s\t%d\n", g_hc.names[i], led_num(g_hc.names[i], "max_brightness"));
}

static void line(char *out, size_t n)
{
	if (!g_hc.nnames) leds_read();
	/* the motor named where there is one; the lights' count always */
	snprintf(out, n, "%s%d Light%s", plat_has_rumble() ? "Motor, " : "", g_hc.nleds, g_hc.nleds == 1 ? "" : "s");
}

/* The walk's steps that are due, and a wake for the next */
static unsigned tick(unsigned now)
{
	kw_act k;

	while (kw_next(&g_hc.walk, now, &k)) act(&k);
	if (kw_running(&g_hc.walk)) redraw_at(kw_due(&g_hc.walk));
	return (unsigned)(g_hc.sel * 64 + g_hc.level * 8 + g_hc.walk.state) * 128u + (unsigned)g_hc.walk.shown;
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "hwcheck") && strcmp(what, "hwcheck-walk")) return false;
	enter();
	if (!strcmp(what, "hwcheck-walk") && g_hc.nleds) {
		g_hc.sel = 1;
		g_hc.walk.state = KW_RUN;
		g_hc.walk.n = g_hc.nleds;
		g_hc.walk.shown = g_hc.nleds > 2 ? 2 : 0;
	}
	dt_page_draw(a);
	memset(&g_hc.walk, 0, sizeof g_hc.walk);
	return true;
}

const dt_page_ops devtools_hwcheck_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
