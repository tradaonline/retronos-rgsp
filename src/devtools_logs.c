/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Logs page (DESIGN.md 11.80): four sources, Left/Right
 * going round them: zyperos.log as it grows (the logs folder's, which
 * launch.sh writes), the kernel's log (dmesg), the crash reports in the
 * logs folder (A opens one), and the last restart ZyperOS made
 * (src/lastboot.h). A line too long for the body goes on under itself, as
 * many screen lines as it takes, at its own indent and in its own color:
 * nothing of it is cut. Up/Down scroll a log a screen line at a time,
 * holding it where it is while new lines come; at the end it follows them
 * again. START saves the log pack,
 * the one File Transfer's Download logs makes, in the card's Developer
 * folder, beside Y's snapshots. */
#include "devtools_page.h"

#include "devmode.h"        /* DEVMODE_KEYS_DIR */
#include "devtools.h"       /* devtools_tail */
#include "ds/mark.h"         /* ds_more */
#include "hwreport.h"       /* hw_klog_text */
#include "lastboot.h"
#include "panel.h"
#include "uisound.h"
#include "xfer_screen.h"    /* xfer_logs_pack */

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LG_TEXT   (1 << 18)
#define LG_LINES  256
#define LG_CRASH  16
/* The screen lines the log's lines make, wrapped to the body: a line of a
 * few hundred letters takes a handful, so this holds every line kept */
#define LG_ROWS   2048

static const char *const SOURCE[] = { "zyperos.log", "dmesg", "Crashes", "Restart" };
#define LG_SOURCES ((int)(sizeof SOURCE / sizeof SOURCE[0]))

static struct {
	int      src;
	char     text[LG_TEXT];
	const char *line[LG_LINES];
	int      nline;
	/* the lines wrapped to the body's width: each screen line a piece of
	 * a line, the first at the line's own x and the rest at its indent */
	struct { const char *s; int len, line, x; } row[LG_ROWS];
	int      nrow;
	int      wrap_w;               /* the width they were made for, 0 none yet */
	int      vis;                  /* screen lines the body shows */
	int      back;                 /* screen lines scrolled back from the end */
	char     crash[LG_CRASH][96];
	int      ncrash, csel;
	bool     open;                 /* a crash report open */
	unsigned read_at;
	char     saved[160];           /* the pack's line */
} g_lg;

/* Whether the text shown reads from its top: the last restart's summary
 * and an open crash report, which do not grow */
static bool top_down(void) { return g_lg.src == 3 || g_lg.open; }

static void logs_dir(char *out, size_t n) { snprintf(out, n, "%s/logs", P_USERDATA); }

/* The text's last LG_LINES lines, cut where it ends */
static void lines_of(void)
{
	char *p = g_lg.text, *e = g_lg.text + strlen(g_lg.text);
	int total = 0;

	g_lg.nline = 0;
	while (p < e) {
		char *nl = strchr(p, '\n');

		if (nl) *nl = '\0';
		if (*p) {
			if (g_lg.nline == LG_LINES) memmove(g_lg.line, g_lg.line + 1, (LG_LINES - 1) * sizeof g_lg.line[0]);
			else g_lg.nline++;
			g_lg.line[g_lg.nline - 1] = p;
			total++;
		}
		if (!nl) break;
		p = nl + 1;
	}
	(void)total;
}

/* How wide a piece of a line is drawn: its first `n` bytes */
static int piece_w(TTF_Font *f, const char *s, int n)
{
	char buf[1024];

	if (n >= (int)sizeof buf) n = (int)sizeof buf - 1;
	memcpy(buf, s, (size_t)n);
	buf[n] = '\0';
	return ui_text_width(f, buf);
}

/* A character's advance in `f`, the ASCII ones kept: a log's lines are
 * measured a letter at a time to find where each screen line ends, and
 * checked once whole (piece_w) */
static int adv_of(TTF_Font *f, const char *p, int *bytes)
{
	static TTF_Font *kept;
	static int ascii[128];
	const unsigned char c = (unsigned char)*p;
	Uint32 cp = c;
	int n = 1, minx, maxx, miny, maxy, adv = 0;

	if (f != kept) {
		kept = f;
		memset(ascii, -1, sizeof ascii);
	}
	if (c < 128 && ascii[c] >= 0) {
		*bytes = 1;
		return ascii[c];
	}
	if (c >= 0xF0) { cp = c & 0x07u; n = 4; }
	else if (c >= 0xE0) { cp = c & 0x0Fu; n = 3; }
	else if (c >= 0xC0) { cp = c & 0x1Fu; n = 2; }
	for (int i = 1; i < n; i++) {
		if (((unsigned char)p[i] & 0xC0u) != 0x80u) { n = i; break; }
		cp = cp << 6 | ((unsigned char)p[i] & 0x3Fu);
	}
	if (TTF_GlyphMetrics32(f, cp, &minx, &maxx, &miny, &maxy, &adv) != 0) adv = 0;
	if (c < 128) ascii[c] = adv;
	*bytes = n;
	return adv;
}

/* Where the screen line from `p` (`len` bytes left of its line) ends in
 * `room`: after the last space that fits, or where the letters stop
 * fitting in a word wider than the room; never inside a character, and
 * never nothing */
static int piece_end(TTF_Font *f, const char *p, int len, int room)
{
	int at = 0, w = 0, space = -1, b;

	while (at < len) {
		const int a = adv_of(f, p + at, &b);

		if (at > 0 && w + a > room) break;
		w += a;
		if (p[at] == ' ') space = at + 1;
		at += b;
	}
	if (at < len && space > 0) at = space;
	/* the letters' sum is near what is drawn; the drawing is what counts */
	while (at > 1 && piece_w(f, p, at) > room) {
		do at--; while (at > 1 && ((unsigned char)p[at] & 0xC0u) == 0x80u);
	}
	return at;
}

/* The lines into screen lines `w` wide (DESIGN.md 11.80: a long line goes
 * on under itself at its own indent, in its color). A growing log keeps its
 * last LG_ROWS, a report its first */
static void wrap(TTF_Font *f, int w)
{
	int i;

	g_lg.nrow = 0;
	g_lg.wrap_w = w;
	for (i = 0; i < g_lg.nline; i++) {
		const char *p = g_lg.line[i];
		int len = (int)strlen(p), lead = 0, indent, first = 1;

		while (lead < len && p[lead] == ' ') lead++;
		indent = lead ? piece_w(f, p, lead) : 0;
		if (indent > w / 2) indent = 0;
		while (len > 0) {
			const int x = first ? 0 : indent, n = piece_end(f, p, len, w - x);

			if (g_lg.nrow == LG_ROWS) {
				int k = 0;

				if (top_down()) return;
				/* the oldest line's screen lines go */
				while (k < g_lg.nrow && g_lg.row[k].line == g_lg.row[0].line) k++;
				memmove(g_lg.row, g_lg.row + k, (size_t)(g_lg.nrow - k) * sizeof g_lg.row[0]);
				g_lg.nrow -= k;
			}
			g_lg.row[g_lg.nrow].s = p;
			g_lg.row[g_lg.nrow].len = n;
			g_lg.row[g_lg.nrow].line = i;
			g_lg.row[g_lg.nrow].x = x;
			g_lg.nrow++;
			p += n;
			len -= n;
			first = 0;
			/* the next screen line starts at a word, not at the space */
			while (len > 0 && *p == ' ') { p++; len--; }
		}
	}
}

/* The furthest Up and Down go: a whole body of screen lines in view */
static int back_most(void)
{
	const int most = g_lg.nrow - (g_lg.vis > 0 ? g_lg.vis : 1);

	return most > 0 ? most : 0;
}

/* The file's last bytes, as many as the text holds, from a line's start
 * (devtools_tail: bounded by the buffer, always ended) */
static void tail(const char *path)
{
	devtools_tail(path, g_lg.text, sizeof g_lg.text);
}

static void crashes_read(void)
{
	char dir[512];
	DIR *d;
	struct dirent *e;

	logs_dir(dir, sizeof dir);
	g_lg.ncrash = 0;
	if (!(d = opendir(dir))) return;
	while ((e = readdir(d)) && g_lg.ncrash < LG_CRASH)
		if (!strncmp(e->d_name, "crash-", 6)) snprintf(g_lg.crash[g_lg.ncrash++], sizeof g_lg.crash[0], "%.95s", e->d_name);
	closedir(d);
	/* newest first: their names are their dates */
	{
		int i, j;
		char t[96];

		for (i = 0; i < g_lg.ncrash; i++)
			for (j = i + 1; j < g_lg.ncrash; j++)
				if (strcmp(g_lg.crash[i], g_lg.crash[j]) < 0) {
					memcpy(t, g_lg.crash[i], sizeof t);
					memcpy(g_lg.crash[i], g_lg.crash[j], sizeof t);
					memcpy(g_lg.crash[j], t, sizeof t);
				}
	}
}

static void read_src(void)
{
	char path[600];

	if (g_lg.src == 0) {
		logs_dir(path, sizeof path);
		strncat(path, "/zyperos.log", sizeof path - strlen(path) - 1);
		tail(path);
	} else if (g_lg.src == 1) {
		/* the kernel's ring as it is now; on a computer's shots, the
		 * stand-in tree's copy (dt_path) */
		if (!getenv("ZYPEROS_DEVTOOLS_ROOT") || dt_read_all("/kmsg.txt", g_lg.text, sizeof g_lg.text) < 0)
			hw_klog_text(g_lg.text, sizeof g_lg.text);
	} else if (g_lg.src == 2) {
		crashes_read();
		g_lg.text[0] = '\0';
		if (g_lg.open && g_lg.csel < g_lg.ncrash) {
			logs_dir(path, sizeof path);
			strncat(path, "/", sizeof path - strlen(path) - 1);
			strncat(path, g_lg.crash[g_lg.csel], sizeof path - strlen(path) - 1);
			tail(path);
		}
	} else {
		lastboot lb;
		char code[64];

		snprintf(path, sizeof path, "%s/%s", P_USERDATA, LASTBOOT_FILE);
		g_lg.text[0] = '\0';
		if (lastboot_read(path, &lb)) {
			/* the code first, then the summary in the room left
			 * (devtools_restart_text: nothing moved, nothing past the end) */
			lastboot_code(&lb, code, sizeof code);
			devtools_restart_text(code, path, g_lg.text, sizeof g_lg.text);
		} else {
			snprintf(g_lg.text, sizeof g_lg.text, "No restart Retronos made is kept (%s)\n", LASTBOOT_FILE);
		}
	}
	lines_of();
	if (g_lg.wrap_w > 0) wrap(ui_font(UI_F_META), g_lg.wrap_w);
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	TTF_Font *f = ui_font(UI_F_META);
	const int bottom = dt_content_bottom(r) - (g_lg.saved[0] ? DT_ROW_H : 0);
	SDL_Rect box = { r->x, r->y + DT_ROW_H + DS_GRID, r->w, 0 };
	int i, y;

	dt_tabs(a, r->x + DT_ROW_IN, r->y, SOURCE, LG_SOURCES, g_lg.src);
	box.h = bottom - box.y;
	if (g_lg.src == 2 && !g_lg.open) {
		dt_row rows[LG_CRASH];

		for (i = 0; i < g_lg.ncrash; i++) rows[i] = (dt_row){ g_lg.crash[i], "", false };
		if (!g_lg.ncrash) dt_line_draw(a, box.x + DT_ROW_IN, box.y, "No crash reports in the logs folder", t->text_soft, -1);
		else dt_list(a, &box, rows, g_lg.ncrash, g_lg.csel, 0);
	} else {
		/* the screen lines that fit, the last at the bottom: every line
		 * whole, wrapped to the body (wrap), none cut */
		const int lh = ui_font_line(UI_F_META) + DS_GRID / 2, room = box.w - 2 * DT_ROW_IN;
		int end, start;

		g_lg.vis = box.h / lh > 0 ? box.h / lh : 1;
		if (g_lg.wrap_w != room) wrap(f, room);
		if (g_lg.back > back_most()) g_lg.back = back_most();
		/* a growing log from its end, held back `back` screen lines; a
		 * report (the restart, a crash) from its top, `back` down */
		if (top_down()) {
			start = g_lg.back;
			end = start + g_lg.vis < g_lg.nrow ? start + g_lg.vis : g_lg.nrow;
		} else {
			end = g_lg.nrow - g_lg.back;
			start = end - g_lg.vis;
		}
		if (start < 0) start = 0;
		for (i = start, y = box.y + (top_down() ? 0 : (g_lg.vis - (end - start)) * lh); i < end; i++, y += lh) {
			const char *whole = g_lg.line[g_lg.row[i].line];
			char piece[1024];
			const int n = g_lg.row[i].len < (int)sizeof piece ? g_lg.row[i].len : (int)sizeof piece - 1;

			memcpy(piece, g_lg.row[i].s, (size_t)n);
			piece[n] = '\0';
			ui_text(a->r, f, piece, box.x + DT_ROW_IN + g_lg.row[i].x, ui_line_y(UI_F_META, y), -1,
			        dt_col(strstr(whole, "rror") || strstr(whole, "FAIL") ? t->warning : t->text_soft));
		}
		/* more below, held back or reading on, as a page's list marks it
		 * (a log has always more above: no mark for that) */
		if (end < g_lg.nrow)
			ds_more(a->r, (float)(box.x + box.w / 2), (float)(box.y + g_lg.vis * lh + 2), false, dt_col(t->text_dim));
	}
	if (g_lg.saved[0]) dt_line_draw(a, r->x + DT_ROW_IN, bottom, g_lg.saved, t->accent_ink, -1);
	if (g_lg.src == 2 && !g_lg.open)
		dt_foot(a, r, (key_hint[]){ { "A", "Open" }, { "START", "Log Pack" }, { "Y", "Snapshot" },
		                            { "B", "Back" } }, 4);
	else
		dt_foot(a, r, (key_hint[]){ { "START", "Log Pack" }, { "Y", "Snapshot" }, { "L1/R1", "Page" },
		                            { "B", g_lg.open ? "Close" : "Back" } }, 4);
}

static void enter(void)
{
	g_lg.back = 0;
	g_lg.wrap_w = 0;
	g_lg.open = false;
	g_lg.csel = 0;
	g_lg.saved[0] = '\0';
	read_src();
	g_lg.read_at = plat_now_ms();
}

static void leave(void) { g_lg.open = false; }

/* START: the log pack, copied from /tmp into the card's Developer folder */
static void pack_save(void)
{
	char tmp[512], name[128], dir[512], out[700], buf[1 << 15];
	FILE *in, *o;
	size_t n;
	bool ok = false;

	snprintf(dir, sizeof dir, "%s/%s", P_CARD, DEVMODE_KEYS_DIR);
	if (!xfer_logs_pack(tmp, sizeof tmp, name, sizeof name) || (mkdir(dir, 0755) != 0 && errno != EEXIST)) {
		uisound_play(DS_SOUND_DENY);
		snprintf(g_lg.saved, sizeof g_lg.saved, "The log pack could not be made");
		return;
	}
	snprintf(out, sizeof out, "%s/%s", dir, name);
	if ((in = fopen(tmp, "rb"))) {
		if ((o = fopen(out, "wb"))) {
			ok = true;
			while ((n = fread(buf, 1, sizeof buf, in)) > 0)
				if (fwrite(buf, 1, n, o) != n) ok = false;
			if (fclose(o) != 0) ok = false;
		}
		fclose(in);
	}
	unlink(tmp);
	fprintf(stderr, "devtools: log pack %s%s\n", out, ok ? "" : ": not written");
	snprintf(g_lg.saved, sizeof g_lg.saved, ok ? "Saved %s/%s" : "Not saved: %s/%s", DEVMODE_KEYS_DIR, name);
	uisound_play(ok ? DS_SOUND_REWARD : DS_SOUND_DENY);
}

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (a->in.pressed[IN_START]) pack_save();
	if (dir && !g_lg.open) {
		g_lg.src = (g_lg.src + dir + LG_SOURCES) % LG_SOURCES;
		g_lg.back = 0;
		read_src();
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
		return;
	}
	if (g_lg.src == 2 && !g_lg.open) {
		if (g_lg.ncrash && in_repeat(&a->in, IN_UP)) g_lg.csel = list_step_heard(a, IN_UP, g_lg.ncrash, g_lg.csel);
		if (g_lg.ncrash && in_repeat(&a->in, IN_DOWN)) g_lg.csel = list_step_heard(a, IN_DOWN, g_lg.ncrash, g_lg.csel);
		if (a->in.pressed[IN_ACCEPT]) {
			if (g_lg.ncrash) {
				g_lg.open = true;
				g_lg.back = 0;
				read_src();
				uisound_play(DS_SOUND_ACCEPT);
			} else {
				uisound_play(DS_SOUND_DENY);
			}
		}
		return;
	}
	/* A growing log: Up holds it back a screen line, Down brings it on,
	 * and at the end it follows again. A report: Down reads on, Up goes
	 * back */
	{
		const int up = in_repeat(&a->in, IN_UP), down = in_repeat(&a->in, IN_DOWN);
		const int more = top_down() ? down : up, less = top_down() ? up : down;
		const in_button mb = top_down() ? IN_DOWN : IN_UP, lb = top_down() ? IN_UP : IN_DOWN;

		/* Each step heard as a list's: held at the end, edge once
		 * (DESIGN.md 9) */
		if (more) {
			int was = g_lg.back;

			if (g_lg.back < back_most()) g_lg.back++;
			step_sound(a, mb, was, g_lg.back);
		}
		if (less) {
			int was = g_lg.back;

			if (g_lg.back > 0) g_lg.back--;
			step_sound(a, lb, was, g_lg.back);
		}
	}
	if (a->in.pressed[IN_ACCEPT]) uisound_play(DS_SOUND_DENY);
}

static bool back(app *a)
{
	(void)a;
	if (!g_lg.open) return false;
	g_lg.open = false;
	read_src();
	uisound_play(DS_SOUND_BACK);
	return true;
}

static void snap(FILE *f)
{
	int i;

	fprintf(f, "Source: %s\n\n", SOURCE[g_lg.src]);
	for (i = 0; i < g_lg.nline; i++) fprintf(f, "%s\n", g_lg.line[i]);
}

static void line(char *out, size_t n)
{
	crashes_read();
	snprintf(out, n, "%d Crash Report%s", g_lg.ncrash, g_lg.ncrash == 1 ? "" : "s");
}

/* A growing log followed, twice a second, held where Up put it */
static unsigned tick(unsigned now)
{
	if (now - g_lg.read_at >= DS_MS_DEV_READ && g_lg.src <= 1) {
		const int was = g_lg.nline;
		const char *last = was ? g_lg.line[was - 1] : NULL;
		char kept[200] = "";

		if (last) snprintf(kept, sizeof kept, "%s", last);
		read_src();
		/* held back: the screen lines that came stay under it, not
		 * scrolled past it */
		if (g_lg.back && kept[0]) {
			int i, k;

			for (i = g_lg.nline - 1; i >= 0 && strncmp(g_lg.line[i], kept, sizeof kept - 1); i--) ;
			for (k = g_lg.nrow - 1; i >= 0 && k >= 0 && g_lg.row[k].line > i; k--) g_lg.back++;
			if (g_lg.back > back_most()) g_lg.back = back_most();
		}
		g_lg.read_at = now;
	}
	if (g_lg.src <= 1) redraw_at(g_lg.read_at + DS_MS_DEV_READ);
	return (unsigned)(g_lg.src * 4096 + g_lg.back * 16 + g_lg.csel * 2 + g_lg.open) * 131u + (unsigned)g_lg.nrow +
	       (unsigned)strlen(g_lg.nline ? g_lg.line[g_lg.nline - 1] : "") + (unsigned)strlen(g_lg.saved);
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "logs") && strcmp(what, "logs-dmesg") && strcmp(what, "logs-restart")) return false;
	g_lg.src = !strcmp(what, "logs-dmesg") ? 1 : !strcmp(what, "logs-restart") ? 3 : 0;
	enter();
	dt_page_draw(a);
	return true;
}

const dt_page_ops devtools_logs_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
