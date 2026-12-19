/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Power and USB page (DESIGN.md 11.80): on one row the
 * battery's level, its current now and its average over the last 20
 * seconds, with that current's line; then the battery's state and voltage,
 * every power supply the kernel has (the gauge, the USB charger, the R36S's
 * DC port's line: each /sys/class/power_supply entry, as its driver names
 * it), the USB port's role, its 5 V out (the profile's usb_5v regulator),
 * what is plugged into it, and the chip's and the battery's temperatures.
 *
 * The battery is read as the handheld reads it for its charging screen
 * (plat_charge_read, each device's own file): the gauge's files its driver
 * has (the RK817's battery has voltage_avg and current_avg and no _now; the
 * AXP's both), its current into the battery positive, and the charger in
 * as the board knows it (the R36S's DC line beside the RK817's input, whose
 * own charger is off while the DC port's charges). Where the device has no
 * such reading (a computer's shots, on a stand-in tree) the battery
 * power_supply's own files: _now, else _avg. Every value a small read,
 * twice a second while the page is open; nothing is written. */
#include "devtools_page.h"

#include "charging.h"       /* ch_reading, plat_charge_read */
#include "pace.h"
#include "panel.h"
#include "uisound.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define PW_SUPPLIES 8
#define PW_HIST     40          /* 20 s at two reads a second */
#define PW_ROWS     24

static struct {
	char  names[PW_SUPPLIES][32];
	int   n;
	int   battery;              /* its place, -1 none */
	float hist[PW_HIST];        /* the battery's current, mA, out positive */
	int   nhist;
	unsigned read_at;
	int   top;
	/* the rows, as last read */
	dt_row rows[PW_ROWS];
	char   lv[PW_ROWS][2][80];
	int    nrows;
	/* the readout: the level, the current now (into the battery
	 * positive) and its state's word */
	char   big[16], state[32];
	int    ma, mv;
	bool   ma_known, charging;
} g_pw;

/* A supply's file as text, "" for none */
static void supply(int i, const char *file, char *out, size_t n)
{
	char abs[160];

	snprintf(abs, sizeof abs, "/sys/class/power_supply/%s/%s", g_pw.names[i], file);
	if (!dt_read(abs, out, n)) out[0] = '\0';
}

static long supply_num(int i, const char *file, bool *ok)
{
	char v[32];
	long x = 0;

	supply(i, file, v, sizeof v);
	*ok = devtools_long(v, &x);
	return x;
}

static void supplies_read(void)
{
	char path[512];
	DIR *d = opendir(dt_path("/sys/class/power_supply", path, sizeof path));
	struct dirent *e;
	int i;

	g_pw.n = 0;
	g_pw.battery = -1;
	while (d && (e = readdir(d)) && g_pw.n < PW_SUPPLIES)
		if (e->d_name[0] != '.') snprintf(g_pw.names[g_pw.n++], sizeof g_pw.names[0], "%.31s", e->d_name);
	if (d) closedir(d);
	for (i = 0; i < g_pw.n; i++) {
		char type[32];

		supply(i, "type", type, sizeof type);
		if (!strcmp(type, "Battery") && g_pw.battery < 0) g_pw.battery = i;
	}
}

static void row(const char *l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void row(const char *l, const char *fmt, ...)
{
	va_list ap;

	if (g_pw.nrows >= PW_ROWS) return;
	snprintf(g_pw.lv[g_pw.nrows][0], sizeof g_pw.lv[0][0], "%s", l);
	va_start(ap, fmt);
	vsnprintf(g_pw.lv[g_pw.nrows][1], sizeof g_pw.lv[0][1], fmt, ap);
	va_end(ap);
	g_pw.rows[g_pw.nrows] = (dt_row){ g_pw.lv[g_pw.nrows][0], g_pw.lv[g_pw.nrows][1], false };
	g_pw.nrows++;
}

/* The regulator named `name`: whether it is on, "" for none found */
static const char *regulator_state(const char *name)
{
	char path[512];
	DIR *d;
	struct dirent *e;
	static char state[24];

	state[0] = '\0';
	if (!name || !(d = opendir(dt_path("/sys/class/regulator", path, sizeof path)))) return state;
	while ((e = readdir(d))) {
		char abs[200], v[48];

		if (e->d_name[0] == '.') continue;
		snprintf(abs, sizeof abs, "/sys/class/regulator/%s/name", e->d_name);
		if (!dt_read(abs, v, sizeof v) || strcmp(v, name)) continue;
		snprintf(abs, sizeof abs, "/sys/class/regulator/%s/state", e->d_name);
		if (!dt_read(abs, state, sizeof state)) snprintf(state, sizeof state, "unknown");
		break;
	}
	closedir(d);
	return state;
}

/* What is plugged into the port: each USB device's product, past the root
 * hubs (their names start "usb") */
static int plugged(char *out, size_t n)
{
	char path[512];
	DIR *d = opendir(dt_path("/sys/bus/usb/devices", path, sizeof path));
	struct dirent *e;
	int k = 0;

	out[0] = '\0';
	while (d && (e = readdir(d))) {
		char abs[200], v[64];
		size_t at = strlen(out);

		if (e->d_name[0] == '.' || !strncmp(e->d_name, "usb", 3) || strchr(e->d_name, ':')) continue;
		snprintf(abs, sizeof abs, "/sys/bus/usb/devices/%s/product", e->d_name);
		if (!dt_read(abs, v, sizeof v)) continue;
		snprintf(out + at, n - at, "%s%s", k ? ", " : "", v);
		k++;
	}
	if (d) closedir(d);
	return k;
}

static void read_all(void)
{
	char v[64], v2[64], type[32];
	bool ok, ok2;
	long x;
	int i;

	supplies_read();
	g_pw.nrows = 0;
	g_pw.big[0] = g_pw.state[0] = '\0';
	g_pw.charging = g_pw.ma_known = false;
	g_pw.ma = g_pw.mv = 0;
	if (g_pw.battery >= 0) {
		const int b = g_pw.battery;
		char status[32];
		ch_reading cr;
		bool online = false, full, held = false;
		long pct = 0;

		supply(b, "status", status, sizeof status);
		full = !strcmp(status, "Full");
		memset(&cr, 0, sizeof cr);
		if (!getenv("ZYPEROS_DEVTOOLS_ROOT") && plat_charge_read(&cr)) {
			/* the handheld's own reading: its gauge's files, into the
			 * battery positive, and its charger as the board knows it */
			pct = cr.pct;
			g_pw.ma_known = cr.ma_known;
			g_pw.ma = cr.ma;
			g_pw.mv = cr.mv;
			online = cr.online;
			full = cr.full;
			held = cr.held;
		} else {
			/* the power_supply's own: _now, else _avg; its sign as its
			 * status says (drivers write either) */
			const bool in = !strcmp(status, "Charging") || full;
			long ua = supply_num(b, "current_now", &ok);

			pct = supply_num(b, "capacity", &ok2);
			if (!ok) ua = supply_num(b, "current_avg", &ok);
			g_pw.ma_known = ok;
			g_pw.ma = (int)(labs(ua) / 1000) * (in ? 1 : -1);
			x = supply_num(b, "voltage_now", &ok2);
			if (!ok2) x = supply_num(b, "voltage_avg", &ok2);
			g_pw.mv = ok2 ? (int)(x / 1000) : 0;
		}
		/* Charging: current going in, or a charger in (the DC line where
		 * the board has one) */
		g_pw.charging = !full && !held && ((g_pw.ma_known && g_pw.ma > 0) || online);
		snprintf(g_pw.state, sizeof g_pw.state, "%s",
		         full ? "Full" : held ? "Held at Limit" : g_pw.charging ? "Charging" : "Discharging");
		snprintf(g_pw.big, sizeof g_pw.big, "%ld%%", pct);
		if (g_pw.ma_known) {
			if (g_pw.nhist == PW_HIST) memmove(g_pw.hist, g_pw.hist + 1, (PW_HIST - 1) * sizeof g_pw.hist[0]);
			else g_pw.nhist++;
			g_pw.hist[g_pw.nhist - 1] = (float)g_pw.ma;
		}
		row("Battery", "%s", g_pw.state);
		/* what the gauge's driver says, where it says otherwise: the R36S's
		 * RK817 says Not charging while the DC port's charger fills it */
		if (status[0] && strcmp(status, g_pw.state)) row("Gauge Says", "%s", status);
		if (g_pw.mv > 0) row("Voltage", "%d.%02d V", g_pw.mv / 1000, g_pw.mv % 1000 / 10);
		if (!g_pw.ma_known) row("Current", "Not Read");
		x = supply_num(b, "charge_full", &ok);
		if (ok) row("Full Charge", "%ld mAh", x / 1000);
		x = supply_num(b, "temp", &ok);
		if (ok) row("Battery Heat", "%ld.%ld C", x / 10, labs(x) % 10);
	}
	/* Every other supply: its kind, online or not, its USB type */
	for (i = 0; i < g_pw.n; i++) {
		if (i == g_pw.battery) continue;
		supply(i, "type", type, sizeof type);
		x = supply_num(i, "online", &ok);
		supply(i, "usb_type", v, sizeof v);
		{
			/* usb_type lists every type with the one in force in [brackets] */
			char *o = strchr(v, '['), *c = o ? strchr(o, ']') : NULL;

			if (o && c) {
				*c = '\0';
				memmove(v, o + 1, strlen(o + 1) + 1);
			} else {
				v[0] = '\0';
			}
		}
		x = ok ? x : 0;
		if (v[0]) row(g_pw.names[i], "%s \xc2\xb7 %s \xc2\xb7 %s", type, v, x ? "Online" : "Offline");
		else row(g_pw.names[i], "%s \xc2\xb7 %s", type[0] ? type : "Supply", x ? "Online" : "Offline");
		x = supply_num(i, "voltage_now", &ok);
		if (ok && x > 0) row("", "%.2f V", x / 1e6);
	}
	/* The port: its role, its 5 V out, what is in it */
	{
		char path[512];
		DIR *d = opendir(dt_path("/sys/class/usb_role", path, sizeof path));
		struct dirent *e;

		while (d && (e = readdir(d))) {
			char abs[200];

			if (e->d_name[0] == '.') continue;
			snprintf(abs, sizeof abs, "/sys/class/usb_role/%s/role", e->d_name);
			if (dt_read(abs, v, sizeof v)) row("Port Role", "%s", v);
			break;
		}
		if (d) closedir(d);
	}
	if (plat_profile()->usb_5v) {
		const char *st = regulator_state(plat_profile()->usb_5v);

		row("5 V Out", "%s \xc2\xb7 %s", st[0] ? st : "Not Found", plat_profile()->usb_5v);
	}
	{
		static char list[160];

		if (plugged(list, sizeof list)) row("Plugged In", "%s", list);
		else row("Plugged In", "Nothing");
	}
	/* The temperatures: the zones the profile names, each */
	{
		const char *const *z = plat_profile()->thermal_zones;
		char path[512];
		DIR *d = opendir(dt_path("/sys/class/thermal", path, sizeof path));
		struct dirent *e;

		while (z && d && (e = readdir(d))) {
			char abs[200];
			int k;

			if (strncmp(e->d_name, "thermal_zone", 12)) continue;
			snprintf(abs, sizeof abs, "/sys/class/thermal/%s/type", e->d_name);
			if (!dt_read(abs, v, sizeof v)) continue;
			for (k = 0; z[k] && strcmp(z[k], v); k++) ;
			if (!z[k]) continue;
			snprintf(abs, sizeof abs, "/sys/class/thermal/%s/temp", e->d_name);
			if (dt_read(abs, v2, sizeof v2) && devtools_long(v2, &x)) row(z[k], "%ld.%ld C", x / 1000, labs(x) % 1000 / 100);
		}
		if (d) closedir(d);
	}
}

/* The 20 s average, into the battery positive */
static int average(void)
{
	float sum = 0.0f;
	int i;

	for (i = 0; i < g_pw.nhist; i++) sum += g_pw.hist[i];
	return g_pw.nhist ? (int)(sum / (float)g_pw.nhist + (sum < 0.0f ? -0.5f : 0.5f)) : 0;
}

/* A current as the row says it: "412 mA In", "Out", or none read */
static void current_text(int ma, bool known, char *big, size_t nb, const char **dir)
{
	if (!known) {
		snprintf(big, nb, "-");
		*dir = "Not Read";
		return;
	}
	snprintf(big, nb, "%d mA", ma < 0 ? -ma : ma);
	*dir = ma > 0 ? "In" : ma < 0 ? "Out" : "None";
}

/* The top row: the level, the current now and its 20 s average, each a
 * figure (its number in `role`, its word under it in **text-soft**), from
 * x; how wide it is, drawn or (`draw` false) measured */
static int figures(app *a, int x, int y, ui_font_role role, bool draw)
{
	char num[3][24], word[3][40];
	const char *dir;
	TTF_Font *f = ui_font(role), *m = ui_font(UI_F_META);
	const int gap = 4 * DS_GRID;
	int i, w = 0;

	snprintf(num[0], sizeof num[0], "%s", g_pw.big);
	snprintf(word[0], sizeof word[0], "%s", g_pw.state);
	current_text(g_pw.ma, g_pw.ma_known, num[1], sizeof num[1], &dir);
	snprintf(word[1], sizeof word[1], "%s Now", dir);
	current_text(average(), g_pw.ma_known && g_pw.nhist, num[2], sizeof num[2], &dir);
	snprintf(word[2], sizeof word[2], "%s \xc2\xb7 20 s", g_pw.ma_known && g_pw.nhist ? dir : "Average");
	for (i = 0; i < 3; i++) {
		const int nw = ui_text_tabular_width(f, num[i]), ww = ui_text_width(m, word[i]);

		if (draw) {
			ui_text_tabular(a->r, f, num[i], x + w, ui_line_y(role, y), -1, dt_col(theme()->text));
			dt_line_draw(a, x + w, y + ui_font_line(role) + DS_GRID, word[i], theme()->text_soft, -1);
		}
		w += (nw > ww ? nw : ww) + (i < 2 ? gap : 0);
	}
	return w;
}

static void body(app *a, const SDL_Rect *r)
{
	SDL_Rect ro, rw;
	const int fig = ui_font_line(UI_F_TITLE) + DS_GRID + ui_font_line(UI_F_META);

	/* the row of three over the rows, on a wide screen too: it needs the
	 * width a wide screen's readout column has not */
	const ui_font_role role = UI_F_TITLE;
	const int bottom = dt_content_bottom(r);

	ro = (SDL_Rect){ r->x, r->y, r->w, fig + 2 * DS_GRID };
	rw = (SDL_Rect){ r->x, r->y + ro.h, r->w, bottom - r->y - ro.h };
	if (g_pw.battery >= 0) {
		const int x = ro.x + DT_ROW_IN, room = ro.w - 2 * DT_ROW_IN;
		const int w = figures(a, x, ro.y, role, true), sx = x + w + 4 * DS_GRID, sw = x + room - sx;
		float lo = 0, hi = 1;
		int i;

		/* the current's last 20 seconds beside them, where there is room
		 * (a wide screen's; on a 4:3 one the three take the row) */
		for (i = 0; i < g_pw.nhist; i++) {
			if (i == 0 || g_pw.hist[i] < lo) lo = g_pw.hist[i];
			if (i == 0 || g_pw.hist[i] > hi) hi = g_pw.hist[i];
		}
		if (hi - lo < 100) hi = lo + 100;
		if (sw >= 14 * DS_GRID)
			dt_spark(a, sx, ro.y + DS_GRID, sw, ui_font_line(role), g_pw.hist, g_pw.nhist, lo, hi);
	} else {
		dt_line_draw(a, ro.x + DT_ROW_IN, ro.y, "No battery in /sys/class/power_supply", theme()->text_soft, -1);
	}
	g_pw.top = dt_list(a, &rw, g_pw.rows, g_pw.nrows, -1, g_pw.top);
	dt_foot(a, r, (key_hint[]){ { "^ v", "Scroll" }, { "Y", "Snapshot" }, { "L1/R1", "Page" },
	                            { "B", "Back" } }, 4);
}

static void enter(void)
{
	g_pw.top = 0;
	g_pw.nhist = 0;
	read_all();
	g_pw.read_at = plat_now_ms();
}

static void leave(void) { }

static void keys(app *a)
{
	/* Each step heard as a list's: held at the end, edge once (DESIGN.md 9) */
	if (in_repeat(&a->in, IN_UP)) {
		int was = g_pw.top;

		if (g_pw.top > 0) g_pw.top--;
		step_sound(a, IN_UP, was, g_pw.top);
	}
	if (in_repeat(&a->in, IN_DOWN)) {
		int was = g_pw.top;

		if (g_pw.top + 1 < g_pw.nrows) g_pw.top++;
		step_sound(a, IN_DOWN, was, g_pw.top);
	}
	if (a->in.pressed[IN_ACCEPT]) uisound_play(DS_SOUND_DENY);
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	int i;

	if (g_pw.battery >= 0)
		fprintf(f, "Battery: %s, %s, %d mA now%s, %d mA over 20 s (into it positive), %d mV\n", g_pw.big,
		        g_pw.state, g_pw.ma_known ? g_pw.ma : 0, g_pw.ma_known ? "" : " (not read)", average(), g_pw.mv);
	for (i = 0; i < g_pw.nrows; i++) fprintf(f, "%s: %s\n", g_pw.rows[i].l, g_pw.rows[i].v);
}

static void line(char *out, size_t n)
{
	bool ok;

	supplies_read();
	if (g_pw.battery >= 0) snprintf(out, n, "%ld%%", supply_num(g_pw.battery, "capacity", &ok));
	else snprintf(out, n, "No Battery");
	(void)ok;
}

static unsigned tick(unsigned now)
{
	unsigned key = (unsigned)g_pw.top * 977u;
	int i;

	if (now - g_pw.read_at >= DS_MS_DEV_READ) {
		read_all();
		g_pw.read_at = now;
	}
	redraw_at(g_pw.read_at + DS_MS_DEV_READ);
	for (i = 0; i < g_pw.nrows; i++) key = pace_str(key, g_pw.rows[i].v);
	return pace_str(key, g_pw.big) * 31u + (unsigned)g_pw.ma * 7u + (unsigned)g_pw.nhist;
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	int i;

	if (strcmp(what, "power")) return false;
	enter();
	/* a steady draw with a step in it, as twenty seconds of a page */
	for (i = 0; i < PW_HIST; i++) g_pw.hist[i] = -(380.0f + 60.0f * (i > 24) + 12.0f * (float)(i % 5));
	g_pw.nhist = PW_HIST;
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_power_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
