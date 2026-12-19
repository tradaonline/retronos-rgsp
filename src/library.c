/* SPDX-License-Identifier: GPL-3.0-only */
#include "library.h"
#include "macfiles.h"
#include "sheet.h"
#include "titletext.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* Disc-image extensions, in launch preference. A folder holding one of these
 * is a disc-based game -- a PC Engine CD or PlayStation title, typically --
 * and becomes one entry launching the image inside it. .m3u wins so a
 * multi-disc set is a single entry with disc switching. .mdf and .cbn are
 * PlayStation images pcsx_rearmed loads directly, so they are discs too, and
 * need the shelf's disc BIOS like any other. .mds is the Saturn's, last so a
 * PlayStation folder that holds an .mds beside its .mdf still opens the .mdf.
 * .cso is the PSP's compressed .iso, so a PSP game in a folder of its own is
 * one entry whichever of the two it is. */
static const char *DISC_EXTS[] = {
	"m3u", "chd", "cue", "ccd", "toc", "iso", "cso", "img", "pbp", "mdf", "cbn", "bin", "mds", NULL
};

static const char *ext_of(const char *name)
{
	const char *dot = strrchr(name, '.');
	return (dot && dot != name) ? dot + 1 : NULL;
}

/* See library.h. One rule for systems.cfg's list wherever it is read: Box Art
 * kept one of its own, commas only, and a shelf whose list was "nes sfc"
 * showed its games and got no covers. */
bool lib_ext_allowed(const char *ext, const char *list)
{
	const char *p = list;
	size_t n;

	if (!list || !*list) return true;
	if (!ext) return false;
	n = strlen(ext);
	while (*p) {
		const char *start = p;
		while (*p && *p != ',' && *p != ' ') p++;
		if ((size_t)(p - start) == n && strncasecmp(start, ext, n) == 0) return true;
		while (*p == ',' || *p == ' ') p++;
	}
	return false;
}

/* Is this filename a disc image? The shelf needs to know because a disc may
 * need firmware a cartridge on the same shelf does not - see disc_bios in
 * config.h. Same table the disc-folder ranking uses, so the two cannot drift. */
bool lib_is_disc(const char *name)
{
	const char *ext = ext_of(name);
	int i;

	if (!ext) return false;
	for (i = 0; DISC_EXTS[i]; i++)
		if (strcasecmp(ext, DISC_EXTS[i]) == 0) return true;
	return false;
}

/* A folder's disc images, in launch preference: DISC_EXTS's order, with the
 * Dreamcast's .gdi and .cdi after .cue. A .gdi set is a sheet and tracks, and
 * launching its track01.bin, as DISC_EXTS alone picked, was never the game.
 * Only for which file of a set folder starts it: whether a file is a disc
 * (lib_is_disc, the disc BIOS) is DISC_EXTS's alone, as before. */
static const char *SET_EXTS[] = {
	"m3u", "chd", "cue", "gdi", "cdi", "ccd", "toc", "iso", "img", "pbp", "mdf", "cbn", "bin", "mds", NULL
};
/* The sheets: files naming the others of their set. Beside one, a .bin or an
 * .img is its track, not a disc of its own. */
static const char *SHEET_EXTS[] = { "m3u", "cue", "gdi", "ccd", "toc", "mds", NULL };

static int ext_index(const char *name, const char *const *list)
{
	const char *ext = ext_of(name);
	if (!ext) return -1;
	for (int i = 0; list[i]; i++)
		if (strcasecmp(ext, list[i]) == 0) return i;
	return -1;
}

/* What disc image `name` says it is a disc of, to tell one game's discs from
 * several games' (set_read): the name up to its first bracket after a space,
 * as lib_title cuts it, in lower case and letters and digits alone, less a
 * disc or track number at its end. "Final Fantasy VII (USA) (Disc 2).chd",
 * "Final Fantasy VII (USA) (Disc 1).cue" and "ff7 cd1.bin" give
 * "finalfantasyvii", "finalfantasyvii" and "ff7"; "Disc 1.chd" gives "". A
 * game's own number stays: "megaman2" is not "megaman3". */
static void set_key(const char *name, char *out, size_t n)
{
	static const char *const MARKS[] = { "disc", "disk", "cd", "track", "side", NULL };
	const char *dot = strrchr(name, '.'), *end = dot && dot != name ? dot : name + strlen(name);
	size_t o = 0, digits;

	for (const char *p = name; p < end && o + 1 < n; p++) {
		unsigned char c = (unsigned char)*p;

		if (p != name && (c == '(' || c == '[')) break;
		if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) out[o++] = (char)c;
	}
	out[o] = '\0';
	for (digits = o; digits > 0 && out[digits - 1] >= '0' && out[digits - 1] <= '9'; digits--)
		;
	if (digits == o) return;
	for (int i = 0; MARKS[i]; i++) {
		size_t ml = strlen(MARKS[i]);

		if (digits >= ml && !strncmp(out + digits - ml, MARKS[i], ml)) {
			out[digits - ml] = '\0';
			return;
		}
	}
}

/* A folder's names and kinds, read once (dir_read): the scan decides what a
 * folder is from them and, when it is a folder of games, goes on with them,
 * so no folder is read twice. On the Pixel 2's exFAT card a directory entry
 * costs about 40 us (2026-11-07), and a second read of a folder of folders
 * was its whole cost again. */
typedef struct {
	char  *pool;       /* the names, each ended */
	size_t used, cap;
	int   *at;         /* each entry's name in the pool */
	unsigned char *type;   /* DT_REG, DT_DIR, or 0 for anything else */
	int    n, ncap;
} dir_list;

static void dir_free(dir_list *l)
{
	free(l->pool); free(l->at); free(l->type);
	memset(l, 0, sizeof *l);
}

static const char *dir_name(const dir_list *l, int i)
{
	return l->pool + l->at[i];
}

/* What an entry is: DT_REG, DT_DIR or anything else (a link is not followed,
 * as before). readdir says so on ext4 and on the Pixel 2's exFAT card; a
 * filesystem that answers DT_UNKNOWN costs one stat per entry instead. */
static int entry_type(const char *full, const struct dirent *e)
{
	if (e->d_type != DT_UNKNOWN) return e->d_type;
	{
		struct stat st;

		if (stat(full, &st) != 0) return -1;
		return S_ISDIR(st.st_mode) ? DT_DIR : S_ISREG(st.st_mode) ? DT_REG : -1;
	}
}

/* Every entry of `path` but the dot ones, which nobody put there as a game:
 * false when it cannot be opened, or memory runs out partway */
static bool dir_read(const char *path, dir_list *l)
{
	DIR *d = opendir(path);
	struct dirent *e;
	bool ok = true;

	memset(l, 0, sizeof *l);
	if (!d) return false;
	while ((e = readdir(d))) {
		char full[LIB_PATH * 3];
		size_t len = strlen(e->d_name) + 1;
		int type;

		if (card_hidden_name(e->d_name)) continue;
		snprintf(full, sizeof full, "%s/%s", path, e->d_name);
		type = entry_type(full, e);
		if (l->n == l->ncap) {
			int more = l->ncap ? l->ncap * 2 : 64;
			int *at = realloc(l->at, (size_t)more * sizeof *at);
			unsigned char *ty;

			if (!at) { ok = false; break; }
			l->at = at;
			if (!(ty = realloc(l->type, (size_t)more))) { ok = false; break; }
			l->type = ty;
			l->ncap = more;
		}
		if (l->used + len > l->cap) {
			size_t more = l->cap ? l->cap * 2 : 4096;
			char *p;

			while (more < l->used + len) more *= 2;
			if (!(p = realloc(l->pool, more))) { ok = false; break; }
			l->pool = p;
			l->cap = more;
		}
		memcpy(l->pool + l->used, e->d_name, len);
		l->at[l->n] = (int)l->used;
		l->type[l->n] = type == DT_REG || type == DT_DIR ? (unsigned char)type : 0;
		l->used += len;
		l->n++;
	}
	closedir(d);
	return ok;
}

/* A folder's disc images, as set_read finds them */
typedef struct {
	char pick[LIB_NAME];   /* the one to launch: the best by SET_EXTS, then by name */
	int  games;            /* how many games they are discs of: 0, 1, or 2 for more */
	bool m3u;              /* a playlist, which makes them one game whatever */
	bool eboot;            /* an EBOOT.PBP: a PSP game's own folder, as the PSP keeps it */
	bool tracks;           /* a sheet with a track of its beside it (.cue and .bin) */
	int  images;           /* its discs: images, a track beside a sheet not counted */
	char key[LIB_NAME];    /* the game they are discs of, when games is 1 (set_key) */
} set_info;

/* Add `key` to up to two distinct ones; past two, *n is 3 and nothing more
 * is kept or read (keys has two places) */
static void key_add(char keys[2][LIB_NAME], int *n, const char *key)
{
	if (*n > 2) return;
	for (int i = 0; i < *n; i++)
		if (!strcmp(keys[i], key)) return;
	if (*n < 2) snprintf(keys[(*n)++], LIB_NAME, "%s", key);
	else *n = 3;
}

/* What a folder's disc images are: the one to launch it by, ties broken by
 * name so a folder of discs lands on Disc 1, and whether they are one game's
 * discs or several games'. A .bin or .img beside a sheet is the sheet's track
 * and says nothing; without one it is a disc. */
static void set_read(const dir_list *l, set_info *s)
{
	char strong[2][LIB_NAME], weak[2][LIB_NAME], key[LIB_NAME];
	int ns = 0, nw = 0, best = 9999, nstrong = 0, nweak = 0;
	bool sheet = false;

	memset(s, 0, sizeof *s);
	for (int i = 0; i < l->n; i++) {
		const char *name = dir_name(l, i);
		int r = ext_index(name, SET_EXTS);

		if (r < 0 || l->type[i] != DT_REG) continue;
		if (r < best || (r == best && strcasecmp(name, s->pick) < 0)) {
			best = r;
			snprintf(s->pick, sizeof s->pick, "%s", name);
		}
		if (ext_index(name, SHEET_EXTS) >= 0) sheet = true;
		if (!strcasecmp(SET_EXTS[r], "m3u")) s->m3u = true;
		if (!strcasecmp(name, "EBOOT.PBP")) s->eboot = true;
		set_key(name, key, sizeof key);
		if (!strcasecmp(SET_EXTS[r], "bin") || !strcasecmp(SET_EXTS[r], "img")) {
			key_add(weak, &nw, key);
			nweak++;
		} else {
			key_add(strong, &ns, key);
			nstrong++;
		}
	}
	if (!sheet)
		for (int i = 0; i < nw && i < 2; i++) key_add(strong, &ns, weak[i]);
	if (!sheet && nw > 2) ns = 3;
	s->games = ns > 2 ? 2 : ns;
	s->tracks = sheet && nweak > 0;
	s->images = nstrong + (sheet ? 0 : nweak);
	if (s->games == 1) snprintf(s->key, sizeof s->key, "%s", strong[0]);
}

/* Whether a folder holding disc images is that game's own folder, not a
 * folder of games that happens to hold one (2026-11-13: a PSP folder of one
 * game opened straight into it). It is the game's when its images are a set:
 * a playlist, a PSP game's EBOOT.PBP, two or more discs of the one game, or a
 * sheet with its tracks beside it; or when its one image is named as the
 * folder is ("God of War/God of War (USA).iso"). Discs of several games are
 * never one game's. */
static bool set_is_game(const set_info *s, const char *folder)
{
	char fkey[LIB_NAME];

	if (!s->pick[0]) return false;
	if (s->m3u || s->eboot) return true;
	if (s->games != 1) return false;
	if (s->images >= 2 || s->tracks) return true;
	set_key(folder, fkey, sizeof fkey);
	return !strcmp(fkey, s->key);
}

static int game_cmp(const void *pa, const void *pb)
{
	return lib_name_cmp(pa, pb);
}

/* The display title: `name` up to the first bracketed group that follows a
 * space. ROM sets carry their cataloging in the filename - "(USA)", "(Rev 1)",
 * "(En,Fr,De)", "[!]", "[T+Eng]" - and a shelf is not a catalog, so the card
 * shows the game and the file keeps the provenance.
 *
 * The space before the bracket is what makes this safe to do blindly: a name
 * that OPENS with a bracket, which is how BIOS and disc-set folders are often
 * marked, has nothing before it to cut and survives whole. Cutting to nothing
 * falls back to the full name for the same reason - an empty card is worse
 * than a noisy one.
 *
 * This is only the filename fallback. Never apply this cleanup to a scraped
 * title: parentheses may be part of its official name. Identity and box-art
 * lookup continue to use the unmodified filename. */
/* No-Intro moves a leading article behind the name, so lists sort the game
 * under its first real word: "Legend of Zelda, The - Link's Awakening". A
 * shelf reads the name out, so the article goes back in front ("The Legend of
 * Zelda - Link's Awakening"); the shelf still sorts by the file's name, so it
 * stays under L. The, A and An, at the end of the name or before its " - "
 * subtitle. 2026-11-06: games showed as "Last Ninja, The". */
static void article_front(char *s, size_t n)
{
	static const char *const art[] = { "The", "An", "A" };
	const char *sub = strstr(s, " - ");
	size_t base = sub ? (size_t)(sub - s) : strlen(s), i;
	char out[LIB_NAME];

	for (i = 0; i < sizeof art / sizeof art[0]; i++) {
		size_t al = strlen(art[i]);

		if (base <= al + 2 || strncmp(s + base - al - 2, ", ", 2) ||
		    strncmp(s + base - al, art[i], al))
			continue;
		snprintf(out, sizeof out, "%s %.*s%s", art[i], (int)(base - al - 2), s, s + base);
		snprintf(s, n, "%s", out);
		return;
	}
}

void lib_title(const char *name, char *out, size_t n)
{
	const char *cut = NULL, *p;
	char bare[LIB_NAME];

	/* Searching from the second character, never the first: a name that OPENS
	 * with a bracket is how BIOS images and disc sets are usually marked, and
	 * it has nothing in front of the bracket to keep, so it survives whole
	 * instead of becoming nothing. */
	for (p = name; *p; p++) {
		if (p != name && (*p == '(' || *p == '[')) { cut = p; break; }
	}
	if (cut) {
		/* Take any run of spaces before the bracket with it. */
		while (cut > name && (cut[-1] == ' ' || cut[-1] == '\t')) cut--;
		if (cut == name) cut = NULL;
	}
	snprintf(bare, sizeof bare, "%.*s", cut ? (int)(cut - name) : (int)strlen(name), name);
	article_front(bare, sizeof bare);
	title_text(bare, out, n);
}

/* MENU > Display > Game Names (DESIGN.md 11.71): Short as it ships, or the
 * file's whole name */
static bool g_names_file;

void lib_names_set(bool file) { g_names_file = file; }
bool lib_names_file(void) { return g_names_file; }

/* File Name's title: the scan's stem as it is, every bracket in it and the
 * article where the file has it, in title_text's rules; false for none */
static bool file_title(const char *name, char *out, size_t n)
{
	if (!g_names_file) return false;
	title_text(name, out, n);
	return out[0] != '\0';
}

void lib_display_title(db *d, const char *folder, const char *file,
                       const char *name, char *out, size_t n)
{
	if (db_user_title(d, folder, file, out, n)) return;
	if (file_title(name, out, n)) return;
	if (!db_game_title(d, folder, file, out, n)) lib_title(name, out, n);
}

/* The launch path past the folders of games it is kept in, when `dir` is
 * the length of a run of them ("RPGs" of "RPGs/Xeno/Disc 1.cue"); anything
 * else leaves the path whole rather than cut it at a stray length */
static const char *own_path(const char *file, unsigned dir)
{
	size_t len = strlen(file);

	return dir && dir < len && file[dir] == '/' ? file + dir + 1 : file;
}

/* The name lib_title cuts, given back with its brackets (2026-11-21,
 * DoctorIssa on the Discord: "at least have them appear when you look at
 * the details of a game?"): a dump's brackets are how one copy is told from
 * another, a region, a revision, a disc, a hack's version. */
void lib_file_shown(const char *file, unsigned dir, bool hooked, char *out, size_t n)
{
	const char *own, *slash, *base, *dot;
	size_t len;

	if (!out || !n) return;
	if (!file) { out[0] = '\0'; return; }
	own = own_path(file, dir);
	slash = strchr(own, '/');
	if (hooked && slash) {
		snprintf(out, n, "%.*s", (int)(slash - own), own);
		return;
	}
	/* Less the extension, as Rename's keyboard has the name; a dot that
	 * opens the name is no extension (".hack") */
	base = strrchr(own, '/');
	base = base ? base + 1 : own;
	dot = strrchr(base, '.');
	len = dot && dot != base ? (size_t)(dot - own) : strlen(own);
	snprintf(out, n, "%.*s", (int)len, own);
}

int lib_discs(const char *roms_root, const char *folder, const char *file,
              unsigned dir, bool hooked)
{
	char path[LIB_PATH * 3];
	const char *slash;
	int n = 0;

	if (!roms_root || !folder || !file || hooked) return 1;
	slash = strchr(own_path(file, dir), '/');
	snprintf(path, sizeof path, "%s/%s", roms_root, folder);
	/* A playlist, loose or the one its set's folder starts by: the disc
	 * images it names, as hide_m3u_discs reads them (its discs alone, not
	 * the tracks their sheets name), and never a WAD a Doom .m3u names */
	if (ext_index(file, SET_EXTS) == 0) {
		sheet_names *s = malloc(sizeof *s);

		if (!s) return 1;
		s->n = 0;
		s->outside = false;
		sheet_read(path, file, s, 1);
		for (int i = 0; i < s->n; i++)
			if (ext_index(s->name[i], SET_EXTS) > 0) n++;
		free(s);
	} else if (slash) {
		/* A set in a folder of its own: its images as the scan counted
		 * them when it made the folder one game (set_read) */
		size_t at = strlen(path);
		dir_list l;
		set_info si;

		snprintf(path + at, sizeof path - at, "/%.*s", (int)(slash - file), file);
		if (dir_read(path, &l)) {
			set_read(&l, &si);
			n = si.images;
		}
		dir_free(&l);
	}
	return n > 1 ? n : 1;
}

bool lib_refresh_title(db *d, const char *folder, game_entry *entry)
{
	char title[LIB_NAME] = { 0 };

	lib_display_title(d, folder, entry->file, entry->name, title, sizeof title);
	/* The title under lib_titles_apart's mark, if it has one */
	if (entry->apart && entry->apart < sizeof entry->title &&
	    strlen(title) == entry->apart && !strncmp(entry->title, title, entry->apart))
		return false;
	if (!entry->apart && !strcmp(entry->title, title)) return false;
	memcpy(entry->title, title, sizeof entry->title);
	entry->apart = 0;
	return true;
}

/* ---- games of one title told apart (library.h) ---------------------------- */

/* A bracket's words that are a region: No-Intro's and Redump's names, and
 * GoodTools' letters. "USA, Europe" is a region too, every part of it one. */
static bool region_word(const char *w, size_t n)
{
	static const char *const REGIONS[] = {
		"USA", "Japan", "Europe", "World", "Korea", "China", "Taiwan", "Hong Kong",
		"Asia", "Brazil", "Australia", "Canada", "France", "Germany", "Spain",
		"Italy", "Netherlands", "Sweden", "Scandinavia", "UK", "Russia",
		"Latin America", "Mexico", "Portugal", "Greece", "Denmark", "Norway",
		"Finland", "Poland", "Belgium", "Switzerland", "Austria", "India",
		"New Zealand", "Unknown",
		"U", "J", "E", "W", "K", "B", "A", "F", "G", "S", "I", "C",
		"JU", "UE", "JE", "JUE", NULL
	};

	for (int i = 0; REGIONS[i]; i++)
		if (strlen(REGIONS[i]) == n && !strncasecmp(REGIONS[i], w, n)) return true;
	return false;
}

/* Whether the bracket `b` (its brackets included) names a region */
static bool region_bracket(const char *b)
{
	size_t n = strlen(b);
	const char *p, *end;

	if (n < 3 || b[0] != '(' || b[n - 1] != ')') return false;
	p = b + 1;
	end = b + n - 1;
	while (p < end) {
		const char *w = p;
		size_t wn;

		while (p < end && *p != ',') p++;
		wn = (size_t)(p - w);
		while (wn && w[0] == ' ') { w++; wn--; }
		while (wn && w[wn - 1] == ' ') wn--;
		if (!wn || !region_word(w, wn)) return false;
		if (p < end) p++;
	}
	return true;
}

#define APART_BRACKETS 12
typedef struct {
	int  at;                                  /* the entry in the list */
	int  n;                                   /* its file's brackets */
	char b[APART_BRACKETS][LIB_NAME];
	int  region;                              /* which of them, -1 none */
	char tag[LIB_PATH + 8];
} apart_one;

/* The brackets of an entry's file as its details show it (lib_file_shown):
 * every "(...)" and "[...]" after its first character, in order */
static void apart_read(const game_entry *g, apart_one *o)
{
	char shown[LIB_PATH + 1];
	const char *p;

	lib_file_shown(g->file, g->dir, false, shown, sizeof shown);
	o->n = 0;
	o->region = -1;
	for (p = shown; *p && o->n < APART_BRACKETS; p++) {
		char close = *p == '(' ? ')' : *p == '[' ? ']' : 0;
		const char *q;

		if (!close || p == shown) continue;
		if (!(q = strchr(p, close))) break;
		snprintf(o->b[o->n], sizeof o->b[0], "%.*s", (int)(q - p + 1), p);
		if (o->region < 0 && region_bracket(o->b[o->n])) o->region = o->n;
		o->n++;
		p = q;
	}
}

static bool has_bracket(const apart_one *o, const char *b)
{
	for (int i = 0; i < o->n; i++)
		if (!strcmp(o->b[i], b)) return true;
	return false;
}

/* Whether every tag of the group is different from every other */
static bool tags_differ(const apart_one *g, int n)
{
	for (int i = 0; i < n; i++)
		for (int k = i + 1; k < n; k++)
			if (!strcasecmp(g[i].tag, g[k].tag)) return false;
	return true;
}

/* One group of the same title: each one's tag, by the rules in library.h */
static void apart_tags(const game_list *l, apart_one *g, int n)
{
	bool regions = true;
	int i, k;

	for (i = 0; i < n; i++) apart_read(&l->items[g[i].at], &g[i]);
	/* Its region, when each has one */
	for (i = 0; i < n && regions; i++) {
		regions = g[i].region >= 0;
		if (regions) snprintf(g[i].tag, sizeof g[i].tag, "%s", g[i].b[g[i].region]);
	}
	if (regions && tags_differ(g, n)) return;
	/* Its region and the brackets the others do not all have */
	for (i = 0; i < n; i++) {
		size_t at = 0;

		g[i].tag[0] = '\0';
		for (int b = 0; b < g[i].n; b++) {
			bool everyone = true;

			if (b != g[i].region) {
				for (k = 0; k < n && everyone; k++)
					everyone = k == i || has_bracket(&g[k], g[i].b[b]);
				if (everyone) continue;
			}
			at += (size_t)snprintf(g[i].tag + at, sizeof g[i].tag - at, "%s%s",
			                       at ? " " : "", g[i].b[b]);
			if (at >= sizeof g[i].tag) break;
		}
	}
	if (tags_differ(g, n)) return;
	/* Its file, as the shelf keeps it; its extension alone when the title is
	 * the file's name already ("Bonk (USA) · pce", never "Bonk (USA) · Bonk
	 * (USA).pce"), as it is where the shelf names games by their files */
	for (i = 0; i < n; i++) {
		const game_entry *e = &l->items[g[i].at];
		const char *own = e->dir && e->dir < strlen(e->file) && e->file[e->dir] == '/'
		                ? e->file + e->dir + 1 : e->file;
		const char *base = strrchr(own, '/'), *dot;
		char shown[LIB_PATH + 1];

		base = base ? base + 1 : own;
		dot = strrchr(base, '.');
		lib_file_shown(e->file, e->dir, false, shown, sizeof shown);
		if (dot && dot != base && dot[1] && !strcmp(e->title, shown))
			snprintf(g[i].tag, sizeof g[i].tag, "\xc2\xb7 %s", dot + 1);
		else
			snprintf(g[i].tag, sizeof g[i].tag, "\xc2\xb7 %s", own);
	}
	if (tags_differ(g, n)) return;
	/* Two of one file name in two folders: the whole path */
	for (i = 0; i < n; i++)
		snprintf(g[i].tag, sizeof g[i].tag, "\xc2\xb7 %s", l->items[g[i].at].file);
}

static const game_list *g_apart_list;
static int apart_cmp(const void *a, const void *b)
{
	const game_entry *x = &g_apart_list->items[*(const int *)a];
	const game_entry *y = &g_apart_list->items[*(const int *)b];
	int c = strcasecmp(x->title, y->title);

	return c ? c : strcmp(x->file, y->file);
}

void lib_titles_apart(game_list *l)
{
	int *idx, n = 0, i, k;

	if (!l || !l->items || l->count < 2) return;
	/* Each one's marks off first: its title as the shelf named it */
	for (i = 0; i < l->count; i++) {
		game_entry *e = &l->items[i];

		if (e->apart && e->apart < sizeof e->title) e->title[e->apart] = '\0';
		e->apart = 0;
	}
	if (!(idx = malloc(sizeof *idx * (size_t)l->count))) return;
	for (i = 0; i < l->count; i++)
		if (!l->items[i].folder && l->items[i].title[0]) idx[n++] = i;
	g_apart_list = l;
	qsort(idx, (size_t)n, sizeof *idx, apart_cmp);
	for (i = 0; i < n; i = k) {
		apart_one *g;
		int m;

		for (k = i + 1; k < n && !strcasecmp(l->items[idx[k]].title, l->items[idx[i]].title); k++)
			;
		if ((m = k - i) < 2 || !(g = calloc((size_t)m, sizeof *g))) continue;
		for (int j = 0; j < m; j++) g[j].at = idx[i + j];
		apart_tags(l, g, m);
		for (int j = 0; j < m; j++) {
			game_entry *e = &l->items[g[j].at];
			char both[LIB_NAME + LIB_PATH + 16], shown[LIB_NAME];
			size_t bare = strlen(e->title);

			if (!g[j].tag[0]) continue;
			snprintf(both, sizeof both, "%s %s", e->title, g[j].tag);
			title_text(both, shown, sizeof shown);
			if (!shown[0] || strlen(shown) <= bare) continue;
			memcpy(e->title, shown, sizeof e->title);
			e->apart = (unsigned short)bare;
		}
		free(g);
	}
	free(idx);
}

bool lib_titles_copy(game_list *list, const game_list *all)
{
	bool changed = false;

	for (int i = 0; list && all && list != all && i < list->count; i++) {
		game_entry *e = &list->items[i];
		int at;

		if (e->folder || (at = lib_find_entry(all, NULL, 0, e->file)) < 0) continue;
		if (strcmp(e->title, all->items[at].title)) changed = true;
		memcpy(e->title, all->items[at].title, sizeof e->title);
		e->apart = all->items[at].apart;
	}
	return changed;
}

uint64_t lib_titles_digest(const game_list *l)
{
	uint64_t h = 1469598103934665603ull;

	for (int i = 0; l && i < l->count; i++) {
		for (const unsigned char *p = (const unsigned char *)l->items[i].title; *p; p++)
			h = (h ^ *p) * 1099511628211ull;
		h = (h ^ 0xff) * 1099511628211ull;
	}
	return h;
}

int lib_find_entry(const game_list *list, const int *owners, int owner, const char *file)
{
	int i;

	for (i = 0; i < list->count; i++)
		if ((!owners || owners[i] == owner) && !strcmp(list->items[i].file, file))
			return i;
	return -1;
}

long lib_added(const char *roms_root, const char *folder, const char *file,
               unsigned dir)
{
	char path[LIB_PATH * 3];
	const char *part = file + (dir && dir < strlen(file) ? dir + 1 : 0);
	const char *slash = strchr(part, '/');
	struct stat st;

	snprintf(path, sizeof path, "%s/%s/%.*s", roms_root, folder,
	         (int)(slash ? (size_t)(slash - file) : strlen(file)), file);
	return stat(path, &st) == 0 ? (long)st.st_mtime : 0;
}

void lib_free(game_list *l)
{
	free(l->items);
	l->items = NULL;
	l->count = 0;
	l->scanned = false;
}

/* lib_refresh_title's answer for a fresh entry, from the folder's names
 * read at once, in lib_display_title's order: the player's name, the file's
 * whole name under Game Names' File Name, the stored title as db_game_title
 * gives it, else the cleaned filename. */
static void scan_title(const db_titles *users, const db_titles *titles, game_entry *e)
{
	const char *user = db_titles_find(users, e->file), *stored = db_titles_find(titles, e->file);
	char title[LIB_NAME] = { 0 };

	if (user) title_text(user, title, sizeof title);
	if (!title[0] && file_title(e->name, title, sizeof title)) stored = NULL;
	if (!title[0] && stored) title_text(stored, title, sizeof title);
	if (!title[0]) lib_title(e->name, title, sizeof title);
	memcpy(e->title, title, sizeof e->title);
}

/* Hook extensions: a file that names its folder's game for the core rather
 * than being the game. A ScummVM game is a folder of the original's files,
 * and ScummVM's libretro core starts it from a .scummvm file inside that
 * folder, which holds the game's ScummVM ID ("sky", "queen") - or, handed any
 * other file of the folder, detects the game from the folder itself
 * (backends/platform/libretro/README.md in ScummVM's tree). */
static const char *HOOK_EXTS[] = { "scummvm", NULL };

/* A shelf whose games are hooked folders: its extension list names a hook. */
bool lib_shelf_hooked(const char *exts)
{
	int i;

	if (!exts || !*exts) return false;
	for (i = 0; HOOK_EXTS[i]; i++)
		if (lib_ext_allowed(HOOK_EXTS[i], exts)) return true;
	return false;
}

/* A shelf of scripts: Ports', whose folders are what its scripts run from
 * (PortMaster's layout: Roms/PORTS/Game.sh beside Roms/PORTS/game/). A port's
 * folder holds scripts of its own, which would read as ports. */
bool lib_shelf_scripts(const char *exts)
{
	return exts && *exts && lib_ext_allowed("sh", exts);
}

/* The file to launch in a game folder on a hooked shelf, from its names: its
 * hook, else its first file by name, from which the core detects the game.
 * None when it holds no file at all: a folder of game folders, then. */
static bool hook_pick(const dir_list *l, char *out, size_t outsz)
{
	char hook[LIB_NAME] = "", first[LIB_NAME] = "";

	for (int i = 0; i < l->n; i++) {
		const char *name = dir_name(l, i);
		char *pick;

		if (l->type[i] != DT_REG) continue;
		pick = ext_index(name, HOOK_EXTS) >= 0 ? hook : first;
		if (!pick[0] || strcasecmp(name, pick) < 0)
			snprintf(pick, LIB_NAME, "%s", name);
	}
	if (!hook[0] && !first[0]) return false;
	snprintf(out, outsz, "%s", hook[0] ? hook : first);
	return true;
}

/* What EmulationStation's scrapers and its systems put in a console's folder
 * (Skraper's media/ layout, Batocera's images/ and videos/, ArkOS's and
 * ROGUE OS's downloaded_images/, RetroPie's and Recalbox's media/ folders,
 * ES-DE's downloaded_media) */
bool lib_es_media_dir(const char *name)
{
	static const char *const DIRS[] = {
		"images", "videos", "media", "manuals", "downloaded_images", "downloaded_videos",
		"downloaded_media", "boxart", "box2dfront", "box3d", "covers", "marquees", "wheel", "snap", "snaps",
		"screenshots", "titles", "titleshots", "fanart", "thumbnails", "mixart", NULL
	};
	int i;

	for (i = 0; name && DIRS[i]; i++)
		if (!strcasecmp(name, DIRS[i])) return true;
	return false;
}

/* The folders in use that systems.cfg does not name, by home folder */
#define LIB_FOLDERS 64
static struct { char home[LIB_NAME], folder[LIB_NAME]; } g_folders[LIB_FOLDERS];
static int g_nfolders;
static pthread_mutex_t g_folders_lock = PTHREAD_MUTEX_INITIALIZER;

void lib_folder_set(const char *home, const char *folder)
{
	int i;

	if (!home || !home[0]) return;
	pthread_mutex_lock(&g_folders_lock);
	for (i = 0; i < g_nfolders; i++)
		if (!strcmp(g_folders[i].home, home)) break;
	if (!folder || !folder[0] || !strcmp(folder, home)) {
		if (i < g_nfolders) g_folders[i] = g_folders[--g_nfolders];
	} else if (i < g_nfolders || g_nfolders < LIB_FOLDERS) {
		if (i == g_nfolders) g_nfolders++;
		snprintf(g_folders[i].home, sizeof g_folders[i].home, "%s", home);
		snprintf(g_folders[i].folder, sizeof g_folders[i].folder, "%s", folder);
	}
	pthread_mutex_unlock(&g_folders_lock);
}

const char *lib_folder_get(const char *home, char *out, size_t n)
{
	int i;

	snprintf(out, n, "%s", home ? home : "");
	pthread_mutex_lock(&g_folders_lock);
	for (i = 0; home && i < g_nfolders; i++)
		if (!strcmp(g_folders[i].home, home)) { snprintf(out, n, "%s", g_folders[i].folder); break; }
	pthread_mutex_unlock(&g_folders_lock);
	return out;
}

const char *lib_folder_home(const char *folder, char *out, size_t n)
{
	int i;

	snprintf(out, n, "%s", folder ? folder : "");
	pthread_mutex_lock(&g_folders_lock);
	for (i = 0; folder && i < g_nfolders; i++)
		if (!strcmp(g_folders[i].folder, folder)) { snprintf(out, n, "%s", g_folders[i].home); break; }
	pthread_mutex_unlock(&g_folders_lock);
	return out;
}

void lib_folder_reset(void)
{
	pthread_mutex_lock(&g_folders_lock);
	g_nfolders = 0;
	pthread_mutex_unlock(&g_folders_lock);
}

int lib_folder_pick(int home_games, const int *games, int n)
{
	int best = -1, i;

	if (home_games > 0) return -1;
	for (i = 0; i < n; i++)
		if (games[i] > 0 && (best < 0 || games[i] > games[best])) best = i;
	return best;
}

static void note_skip(game_list *out, const char *name)
{
	if (out->skipped < LIB_SKIPS_SHOWN)
		snprintf(out->skipped_eg[out->skipped], LIB_NAME, "%s", name);
	out->skipped++;
}

bool lib_scan(const char *roms_root, const char *folder, const char *exts,
              game_list *out)
{
	bool any = lib_scan_listing(roms_root, folder, exts, out);

	lib_scan_finish(folder, out);
	return any;
}

/* The titles from the database, and the shelf's order (lib_scan's second half) */
void lib_scan_finish(const char *folder, game_list *l)
{
	db_titles titles, users;
	int i;

	if (!l->items || l->count <= 0) return;
	db_titles_load(db_lib(), folder, &titles);
	db_user_titles_load(db_lib(), folder, &users);
	for (i = 0; i < l->count; i++) scan_title(&users, &titles, &l->items[i]);
	db_titles_free(&users);
	db_titles_free(&titles);
	lib_titles_apart(l);
	qsort(l->items, (size_t)l->count, sizeof *l->items, game_cmp);
}

/* Folders that hold a shelf's pictures by another frontend's habit, never its
 * games: EmulationStation's (lib_es_media_dir) and MinUI's Imgs. Never a
 * folder of games, and never left out either: nobody put games there. Most
 * shelves would find no game in them anyway, but PICO-8's, whose games are
 * .png files, would take every picture in them. */
static bool art_folder(const char *name)
{
	return lib_es_media_dir(name) || !strcasecmp(name, "Imgs");
}

/* A walk over a shelf's folder and the folders in it */
typedef struct {
	const char *exts;
	bool        hooked;    /* its games are folders with a hook (ScummVM's) */
	bool        scripts;   /* its games are scripts and its folders their data */
	bool        discs;     /* it takes disc images: a folder of one game's is a game */
	game_list  *out;
	int         cap;
	bool        full;      /* no memory for more */
} scan_walk;

/* The next entry, cleared, or NULL. Grows the list only once the memory is
 * there, so a failed grow never leaves the count beyond the buffer. */
static game_entry *walk_add(scan_walk *w)
{
	game_list *l = w->out;

	if (w->full) return NULL;
	if (l->count == w->cap) {
		int more = w->cap ? w->cap * 2 : 64;
		game_entry *bigger = realloc(l->items, (size_t)more * sizeof *bigger);

		if (!bigger) { w->full = true; return NULL; }
		l->items = bigger;
		w->cap = more;
	}
	memset(&l->items[l->count], 0, sizeof l->items[0]);
	l->items[l->count].added = LIB_ADDED_UNKNOWN;   /* lib_added, when it is asked for */
	return &l->items[l->count];
}

/* A game: `rel`'s folder (the top when empty), the launch path in it, and the
 * name. False when the path is too long to keep, which skips it whole rather
 * than keep a launch path cut short. */
static bool walk_game(scan_walk *w, const char *rel, const char *path, const char *name)
{
	game_entry *g = walk_add(w);
	size_t rl = strlen(rel);
	int k;

	if (!g) return false;
	k = snprintf(g->file, sizeof g->file, "%s%s%s", rel, rl ? "/" : "", path);
	if (k < 0 || k >= (int)sizeof g->file || rl > 0xffff) return false;
	snprintf(g->name, sizeof g->name, "%s", name);
	g->dir = (unsigned short)rl;
	w->out->count++;
	return true;
}

/* One folder of a shelf, read already (`l`): `abs` on the card, `rel` its
 * path in the shelf's folder ("" for the shelf's own). A file is a game,
 * launched directly; a folder is a game of its own when it is one (a disc
 * set, a ScummVM game), else a folder of games, read the same way. How many
 * games it has at every depth. */
static int walk_folder(scan_walk *w, const char *abs, const char *rel,
                       const dir_list *l, int depth)
{
	int first = w->out->count, files_n, added = 0;

	for (int i = 0; i < l->n; i++) {
		const char *nm = dir_name(l, i);
		char stem[LIB_NAME], *dot;

		if (l->type[i] == DT_DIR) continue;
		if (!lib_ext_allowed(ext_of(nm), w->exts)) {
			/* EmulationStation's list of the folder's games is no game
			 * the shelf left out (src/esmedia.h reads it) */
			if (l->type[i] == DT_REG && strcasecmp(nm, "gamelist.xml")) {
				char shown[LIB_PATH];

				snprintf(shown, sizeof shown, "%s%s%s", rel, *rel ? "/" : "", nm);
				note_skip(w->out, shown);
			}
			continue;
		}
		if (l->type[i] != DT_REG) continue;
		snprintf(stem, sizeof stem, "%s", nm);
		dot = strrchr(stem, '.');
		if (dot && dot != stem) *dot = '\0';
		added += walk_game(w, rel, nm, stem);
	}
	files_n = w->out->count;

	/* The folders, in the read's order. A folder shadowed by a game file of
	 * its own name beside it is left alone, so the two layouts of one game
	 * cannot double up. */
	for (int i = 0; i < l->n && !w->full; i++) {
		const char *nm = dir_name(l, i);
		char full[LIB_PATH * 3], sub[LIB_PATH], inside[LIB_NAME], shown[LIB_PATH + 2];
		dir_list in;
		bool game = false, shadowed = false;
		int got = 0;

		if (l->type[i] != DT_DIR) continue;
		if (art_folder(nm)) continue;
		snprintf(full, sizeof full, "%s/%s", abs, nm);
		snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", nm);
		snprintf(shown, sizeof shown, "%s/", sub);
		if (!dir_read(full, &in)) { dir_free(&in); note_skip(w->out, shown); continue; }
		for (int k = first; k < files_n; k++)
			if (!strcasecmp(w->out->items[k].name, nm)) { shadowed = true; break; }

		if (w->hooked) {
			/* A ScummVM game by its hook, else its first file: its own
			 * .bin or .img is game data, not a disc to launch. A folder
			 * with no file in it is a folder of games. */
			game = hook_pick(&in, inside, sizeof inside);
		} else {
			set_info s;

			set_read(&in, &s);
			/* A disc set (set_is_game). On Ports' shelf any disc image, as
			 * it always was: a port's folder is never looked into. A
			 * folder of one game's image named otherwise, or of several
			 * games' discs, is a folder of games, on a shelf that takes
			 * discs. */
			game = s.pick[0] && (w->scripts || !w->discs ? w->scripts
			                                             : set_is_game(&s, nm));
			if (game) snprintf(inside, sizeof inside, "%s", s.pick);
		}
		if (game) {
			char launch[LIB_PATH];

			snprintf(launch, sizeof launch, "%s/%s", nm, inside);
			if (!shadowed) added += walk_game(w, rel, launch, nm);
		} else if (!w->scripts && depth < LIB_DEPTH) {
			int skipped = w->out->skipped;

			got = walk_folder(w, full, sub, &in, depth + 1);
			added += got;
			/* A folder with no game in it is one thing left out, as it
			 * always was, not each file in it */
			if (!got) {
				w->out->skipped = skipped;
				note_skip(w->out, shown);
			}
		} else {
			note_skip(w->out, shown);
		}
		dir_free(&in);
	}
	return added;
}

/* A shelf that takes disc images: one of the formats only a disc is (a .bin
 * or an .img can be a cartridge's dump: the Atari 2600's, the Genesis's) */
static bool shelf_discs(const char *exts)
{
	static const char *const ONLY[] = {
		"m3u", "chd", "cue", "gdi", "cdi", "ccd", "toc", "iso", "pbp", "mdf", "cbn", "mds", NULL
	};

	if (!exts || !*exts) return true;
	for (int i = 0; ONLY[i]; i++)
		if (lib_ext_allowed(ONLY[i], exts)) return true;
	return false;
}

/* ---- a playlist's discs (2026-11-19) ---------------------------------------
 *
 * metior and Davistoa on the Discord, my OK: a game with an .m3u beside its
 * discs is one entry, the .m3u, which starts it with its discs to swap. The
 * discs it names are off the list, the Grid, Search and Random Game, since
 * all of them are this listing. A disc no .m3u names stays, and so does every
 * .m3u. Only disc images (SET_EXTS) go: Doom's .m3u names WADs, each a game
 * of its own too.
 *
 * Only a loose .m3u is read: one in a folder of its own is that folder's game
 * (set_is_game), and its discs, in its folder, are no entries. The names are
 * src/sheet.c's, as Delete Game and File Transfer read them: relative to the
 * .m3u's folder, into the folders under it (Davistoa keeps his discs in one),
 * "#" lines and CRLF ends as any .m3u has them, a name that leaves the
 * console's folder or a disc that is not there hiding nothing. Matched
 * without case, as the card's exFAT opens them. One read a loose .m3u and no
 * more: a shelf with none pays a look at each entry's extension. */

/* Whether `g` is an .m3u lying loose (not the one a set folder launches) */
static bool loose_m3u(const game_entry *g)
{
	const char *in = g->file + (g->dir ? g->dir + 1 : 0);

	return !strchr(in, '/') && ext_index(in, SET_EXTS) == 0;
}

static int claim_cmp(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static void hide_m3u_discs(const char *dirpath, const char *exts, game_list *l)
{
	sheet_names *s = NULL;
	char **claim = NULL;
	int n = 0, cap = 0, i, o;

	if (!lib_ext_allowed("m3u", exts)) return;
	for (i = 0; i < l->count; i++) {
		if (!loose_m3u(&l->items[i])) continue;
		if (!s && !(s = malloc(sizeof *s))) break;
		s->n = 0;
		s->outside = false;
		/* Its discs alone, not the tracks their sheets name (depth 1) */
		sheet_read(dirpath, l->items[i].file, s, 1);
		for (int k = 0; k < s->n; k++) {
			if (n == cap) {
				int more = cap ? cap * 2 : 64;
				char **bigger = realloc(claim, (size_t)more * sizeof *bigger);

				if (!bigger) goto out;
				claim = bigger;
				cap = more;
			}
			if (!(claim[n] = strdup(s->name[k]))) goto out;
			n++;
		}
	}
	if (n == 0) goto out;
	qsort(claim, (size_t)n, sizeof *claim, claim_cmp);
	for (i = o = 0; i < l->count; i++) {
		const char *file = l->items[i].file;
		int r = ext_index(file, SET_EXTS);

		if (r > 0 && bsearch(&file, claim, (size_t)n, sizeof *claim, claim_cmp)) continue;
		if (o != i) l->items[o] = l->items[i];
		o++;
	}
	l->count = o;
out:
	for (i = 0; i < n; i++) free(claim[i]);
	free(claim);
	free(s);
}

bool lib_scan_listing(const char *roms_root, const char *folder, const char *exts,
                      game_list *out)
{
	char dirpath[LIB_PATH * 2];
	dir_list top;
	scan_walk w;

	lib_free(out);
	out->scanned = true;
	out->skipped = 0;
	snprintf(dirpath, sizeof dirpath, "%s/%s", roms_root, folder);
	if (!dir_read(dirpath, &top)) {
		dir_free(&top);
		/* What was read before memory ran out is no listing: none */
		return false;
	}
	memset(&w, 0, sizeof w);
	w.exts = exts;
	w.hooked = lib_shelf_hooked(exts);
	w.scripts = lib_shelf_scripts(exts);
	w.discs = shelf_discs(exts);
	w.out = out;
	walk_folder(&w, dirpath, "", &top, 0);
	dir_free(&top);
	hide_m3u_discs(dirpath, exts, out);
	if (out->count == 0) { free(out->items); out->items = NULL; return false; }
	return true;
}

/* FNV-1a, 64 bits */
static uint64_t fnv(uint64_t h, const char *s)
{
	for (; *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211ULL;
	return (h ^ 0xff) * 1099511628211ULL;      /* the end, so "ab"+"c" is not "a"+"bc" */
}

uint64_t lib_listing_digest(const game_list *l)
{
	uint64_t sum = 0;
	int i;

	/* A sum of the entries' hashes, so the order they came in does not count;
	 * then the counts beside it. The folder a game is in counts: a disc set
	 * at the top and a disc loose in a folder of the same name are two
	 * listings. */
	for (i = 0; i < l->count; i++)
		sum += fnv(fnv(14695981039346656037ULL ^ l->items[i].dir, l->items[i].file),
		           l->items[i].name);
	return sum * 1099511628211ULL ^
	       ((uint64_t)(unsigned)l->count << 32 | (uint64_t)(unsigned)l->skipped);
}
