/* SPDX-License-Identifier: GPL-3.0-only */
/* See mp4lib.h. */
#include "mp4lib.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "i18n.h"
#include "macfiles.h"

/* What FFmpeg on the device was measured playing, plus the containers those
 * codecs arrive in. An .mp4 is the same container as an .m4a, often with
 * nothing but sound in it; a video in one plays its sound alone. */
static const char *AUDIO[] = {
	"mp3", "m4a", "m4b", "mp4", "aac", "flac", "ogg", "oga", "opus", "wav", NULL
};

/* The containers the device's FFmpeg opens that carry pictures people keep:
 * MP4 and its relatives, Matroska and WebM, AVI, MPEG program and transport
 * streams. */
static const char *VIDEO[] = {
	"mp4", "m4v", "mov", "mkv", "webm", "avi", "mpg", "mpeg", "ts", NULL
};

static bool ext_in(const char *name, const char *const *list)
{
	const char *dot = strrchr(name, '.');
	int i;

	if (!dot || card_hidden_name(name)) return false;
	for (i = 0; list[i]; i++)
		if (!strcasecmp(dot + 1, list[i])) return true;
	return false;
}

bool ml_is_audio(const char *name) { return ext_in(name, AUDIO); }
bool ml_is_video(const char *name) { return ext_in(name, VIDEO); }

/* Whether `s` joins its words with dots or underscores instead of spaces:
 * no space at all, two words or more, and one of them three letters or more,
 * so "Used.To.Be" is words and "R.E.M." is initials */
static bool scene_style(const char *s)
{
	int words = 0, long_words = 0, run = 0;

	if (strchr(s, ' ')) return false;
	for (; ; s++) {
		if (*s && *s != '.' && *s != '_') { run++; continue; }
		if (run) words++;
		if (run >= 3) long_words++;
		run = 0;
		if (!*s) break;
	}
	return words >= 2 && long_words >= 1;
}

/* Spaces for dots and underscores, then one space at a time and none at the
 * ends. True when it changed anything. */
static bool unscene(char *s)
{
	char *r, *w;

	if (!scene_style(s)) return false;
	for (r = s; *r; r++)
		if (*r == '.' || *r == '_') *r = ' ';
	for (r = w = s; *r; r++)
		if (*r != ' ' || (w > s && w[-1] != ' ')) *w++ = *r;
	while (w > s && w[-1] == ' ') w--;
	*w = '\0';
	return true;
}

void ml_clean_words(char *s)
{
	unscene(s);
}

/* A word that only says what format or bitrate a download was */
static bool format_word(const char *w, size_t n)
{
	static const char *const WORDS[] = {
		"mp3", "flac", "aac", "m4a", "ogg", "opus", "wav", "web", "webrip",
		"cd", "cdrip", "vinyl", "kbps", "320kbps", "256kbps", "192kbps",
		"128kbps", "v0", "v2", "16bit", "24bit", "44khz", "48khz", NULL
	};
	int i;

	for (i = 0; WORDS[i]; i++)
		if (strlen(WORDS[i]) == n && !strncasecmp(w, WORDS[i], n)) return true;
	return false;
}

void ml_clean_album(char *s, const char *artist)
{
	char out[128], clean_artist[128];
	const char *p, *word;
	size_t o = 0, al;
	bool first = true;

	if (!unscene(s)) return;
	/* Its artist in front, when that leaves a name behind */
	snprintf(clean_artist, sizeof clean_artist, "%s", artist ? artist : "");
	unscene(clean_artist);
	al = strlen(clean_artist);
	p = s;
	if (al && !strncasecmp(p, clean_artist, al) && !strncmp(p + al, " - ", 3) && p[al + 3])
		p += al + 3;
	/* Word by word, up to a release year, without the format words */
	while (*p) {
		size_t n;

		while (*p == ' ') p++;
		if (!*p) break;
		word = p;
		while (*p && *p != ' ') p++;
		n = (size_t)(p - word);
		if (!first && n == 4 && (word[0] == '1' || word[0] == '2') &&
		    isdigit((unsigned char)word[1]) && isdigit((unsigned char)word[2]) &&
		    isdigit((unsigned char)word[3]) &&
		    (!strncmp(word, "19", 2) || !strncmp(word, "20", 2)))
			break;
		first = false;
		if (format_word(word, n)) continue;
		if (o && o + 1 < sizeof out) out[o++] = ' ';
		if (o + n >= sizeof out) n = sizeof out - o - 1;
		memcpy(out + o, word, n);
		o += n;
	}
	out[o] = '\0';
	/* A trailing lone dash, left where "Artist - " was the whole of it */
	while (o > 0 && (out[o - 1] == '-' || out[o - 1] == ' ')) out[--o] = '\0';
	if (o) snprintf(s, 128, "%s", out);
}

/* A name rather than a number: "1.5.mp3" is not track 1 of something */
static bool has_letter(const char *s)
{
	for (; *s; s++)
		if (isalpha((unsigned char)*s)) return true;
	return false;
}

bool ml_tidy_file(const char *name, char *out, size_t n)
{
	const char *dot = strrchr(name, '.'), *p = name, *q;
	char stem[256], num[8] = "";
	size_t len;
	bool dotted = false;    /* the number joined on by dots or underscores alone */

	if (!dot || dot == name) return false;
	/* The track number, up to three digits, and whatever joined it on */
	while (isdigit((unsigned char)*p)) p++;
	q = p;
	while (*q == ' ' || *q == '-' || *q == '.' || *q == '_') q++;
	if (p > name && p - name <= 3 && q > p && q < dot) {
		snprintf(num, sizeof num, "%.*s ", (int)(p - name), name);
		dotted = strspn(p, "._") == (size_t)(q - p);
		p = q;
	} else {
		p = name;
	}
	len = (size_t)(dot - p);
	if (len >= sizeof stem) return false;
	memcpy(stem, p, len);
	stem[len] = '\0';
	/* A title of one word has nothing to unscene, but "03..Toes" is the same
	 * download as "01..American.Music" and loses its dots the same way */
	if (!unscene(stem) && !(dotted && has_letter(stem))) return false;
	if (!stem[0]) return false;
	if ((size_t)snprintf(out, n, "%s%s%s", num, stem, dot) >= n) return false;
	return strcmp(out, name) != 0;
}

bool ml_tidy_folder(const char *name, const char *artist, char *out, size_t n)
{
	char s[128];

	if (strlen(name) >= sizeof s) return false;
	snprintf(s, sizeof s, "%s", name);
	ml_clean_album(s, artist);
	if (!s[0] || !strcmp(s, name)) return false;
	return (size_t)snprintf(out, n, "%s", s) < n;
}

void ml_track_name(const char *file, char *out, int n)
{
	const char *p = file, *dot = strrchr(file, '.');
	int len;

	/* "03 ", "03 - ", "03. ", "3-" - a number and its punctuation, but only
	 * when a name follows: a track CALLED "1979" keeps its name. */
	while (isdigit((unsigned char)*p)) p++;
	if (p > file && p - file <= 3) {
		const char *q = p;

		while (*q == ' ' || *q == '-' || *q == '.' || *q == '_') q++;
		if (q > p && *q && q != dot) p = q; else p = file;
	} else {
		p = file;
	}
	len = dot && dot > p ? (int)(dot - p) : (int)strlen(p);
	if (len >= n) len = n - 1;
	memcpy(out, p, (size_t)len);
	out[len] = '\0';
	ml_clean_words(out);
}

/* How much of a path is its folder: "A/B/c.mp3" is 3, "c.mp3" is 0. */
static size_t dir_len(const char *path)
{
	const char *s = strrchr(path, '/');

	return s ? (size_t)(s - path) : 0;
}

int ml_album_of(const ml_lib *l, const char *track)
{
	size_t n;
	int i;

	if (!track || !track[0]) return -1;
	n = dir_len(track);
	for (i = 0; i < l->nalbums; i++) {
		const char *p;

		if (l->albums[i].n <= 0) continue;
		p = l->tracks[l->albums[i].first].path;
		/* A film on its own is its file: every other one is in its folder. */
		if (l->albums[i].solo) {
			if (!strcmp(p, track)) return i;
			continue;
		}
		/* The same length first: "Pixies/Doolittle" is a prefix of
		 * "Pixies/Doolittle (Deluxe)", and they are two albums. */
		if (dir_len(p) == n && !strncmp(p, track, n)) return i;
	}
	return -1;
}

void ml_cover_base(const char *root, const ml_lib *l, int al, char *out, size_t n)
{
	const char *p;
	size_t d, cut;

	out[0] = '\0';
	if (al < 0 || al >= l->nalbums || l->albums[al].n <= 0) return;
	p = l->tracks[l->albums[al].first].path;
	d = dir_len(p);                         /* "Radiohead/The Bends" */
	if (l->albums[al].solo) {
		/* Videos/Film.mp4 keeps its in Videos/.media/Film: the .media
		 * beside the file, named after it without its extension. */
		const char *f = p + (d ? d + 1 : 0), *dot = strrchr(f, '.');

		snprintf(out, n, "%s/%.*s%s.media/%.*s", root, (int)d, p, d ? "/" : "",
		         (int)(dot ? dot - f : (long)strlen(f)), f);
		return;
	}
	for (cut = d; cut > 0 && p[cut - 1] != '/'; cut--) { }
	/* p[0..cut) is the parent with its slash, p[cut..d) the album's name. */
	snprintf(out, n, "%s/%.*s.media/%.*s", root, (int)cut, p,
	         (int)(d - cut), p + cut);
}

/* ---- a small growable list of names, sorted ------------------------------- */

typedef struct { char **v; int n, cap; } names;

static void names_add(names *l, const char *s)
{
	if (l->n == l->cap) {
		int cap = l->cap ? l->cap * 2 : 32;
		char **v = realloc(l->v, sizeof *v * (size_t)cap);

		if (!v) return;
		l->v = v;
		l->cap = cap;
	}
	l->v[l->n] = strdup(s);
	if (l->v[l->n]) l->n++;
}

static int cmp_name(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static void names_free(names *l)
{
	int i;

	for (i = 0; i < l->n; i++) free(l->v[i]);
	free(l->v);
	memset(l, 0, sizeof *l);
}

/* The subfolders and the audio files in `dir` - the video files, for
 * Videos - each sorted. Dot entries are skipped: macOS leaves AppleDouble
 * files beside every copied track, and they carry the track's own extension. */
static bool g_videos;                   /* list_dir lists videos; scan_into sets it */

static void list_dir(const char *dir, names *dirs, names *files)
{
	DIR *d = opendir(dir);
	struct dirent *e;

	if (!d) return;
	while ((e = readdir(d))) {
		char full[LIB_PATH * 2];
		struct stat st;

		if (card_hidden_name(e->d_name)) continue;
		if (snprintf(full, sizeof full, "%s/%s", dir, e->d_name) >= (int)sizeof full)
			continue;
		if (stat(full, &st) != 0) continue;
		if (S_ISDIR(st.st_mode)) { if (dirs) names_add(dirs, e->d_name); }
		else if (files && (g_videos ? ml_is_video(e->d_name) : ml_is_audio(e->d_name)))
			names_add(files, e->d_name);
	}
	closedir(d);
	if (dirs)  qsort(dirs->v, (size_t)dirs->n, sizeof *dirs->v, cmp_name);
	if (files) qsort(files->v, (size_t)files->n, sizeof *files->v, cmp_name);
}

/* ---- the library ---------------------------------------------------------- */

static bool grow(void **v, int n, int *cap, size_t sz)
{
	void *p;
	int c;

	if (n < *cap) return true;
	c = *cap ? *cap * 2 : 64;
	p = realloc(*v, sz * (size_t)c);
	if (!p) return false;
	*v = p;
	*cap = c;
	return true;
}

/* One album: `rel` is its folder relative to the root. */
static void add_album(ml_lib *l, int *acap, int *tcap, ml_kind kind,
                      const char *rel, const char *name, const names *files)
{
	ml_album *al;
	int i;

	if (files->n == 0) return;
	if (!grow((void **)&l->albums, l->nalbums, acap, sizeof *l->albums)) return;
	al = &l->albums[l->nalbums++];
	snprintf(al->name, sizeof al->name, "%s", name);
	al->kind = kind;
	al->book = kind == ML_BOOKS;
	al->singles = al->solo = false;
	al->first = l->ntracks;
	al->n = 0;
	for (i = 0; i < files->n; i++) {
		ml_track *t;

		if (!grow((void **)&l->tracks, l->ntracks, tcap, sizeof *l->tracks)) break;
		t = &l->tracks[l->ntracks];
		if (snprintf(t->path, sizeof t->path, "%s/%s", rel, files->v[i])
		    >= (int)sizeof t->path)
			continue;
		ml_track_name(files->v[i], t->name, sizeof t->name);
		l->ntracks++;
		al->n++;
	}
}

/* How far each array has grown, across the folders one library is read from. */
typedef struct { int a, t, r; } caps;

/* `root` into `out`, after whatever is there already. Paths are `prefix/` and
 * then relative to `root`, or relative to it when `prefix` is empty. */
static bool scan_into(ml_lib *out, caps *c, const char *root, const char *prefix,
                      ml_kind kind)
{
	names top = { 0 }, loose = { 0 };
	bool book = kind == ML_BOOKS;
	int i;
	struct stat st;

	if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode)) return false;

	g_videos = kind == ML_VIDEOS;
	/* Loose files at the top count only in Videos, where a film sits on its
	 * own; in Music the launcher moves them into Singles first. */
	list_dir(root, &top, g_videos ? &loose : NULL);
	for (i = 0; i < top.n; i++) {
		char dir[LIB_PATH * 2];
		names sub = { 0 }, files = { 0 };
		ml_artist *ar;
		int j, before = out->nalbums;

		char top_rel[LIB_PATH];

		snprintf(dir, sizeof dir, "%s/%s", root, top.v[i]);
		list_dir(dir, &sub, &files);
		if (prefix[0]) snprintf(top_rel, sizeof top_rel, "%s/%s", prefix, top.v[i]);
		else           snprintf(top_rel, sizeof top_rel, "%s", top.v[i]);

		/* Music/<name>/<tracks>: its own artist, one album of the same name. */
		add_album(out, &c->a, &c->t, kind, top_rel, top.v[i], &files);
		if (!book && out->nalbums > before && !strcmp(top.v[i], ML_SINGLES))
			out->albums[before].singles = true;
		for (j = 0; j < sub.n; j++) {
			char adir[LIB_PATH * 2], rel[LIB_PATH];
			names tracks = { 0 };

			snprintf(adir, sizeof adir, "%s/%s", dir, sub.v[j]);
			snprintf(rel, sizeof rel, "%s/%s", top_rel, sub.v[j]);
			list_dir(adir, NULL, &tracks);
			add_album(out, &c->a, &c->t, kind, rel, sub.v[j], &tracks);
			names_free(&tracks);
		}
		names_free(&sub);
		names_free(&files);

		if (out->nalbums == before) continue;          /* nothing to play */
		if (!grow((void **)&out->artists, out->nartists, &c->r, sizeof *out->artists))
			break;
		ar = &out->artists[out->nartists++];
		snprintf(ar->name, sizeof ar->name, "%s", top.v[i]);
		/* The shelf's names, the folders' untouched: an album's loses its
		 * artist in front, which only the folder's own name still has */
		for (j = before; j < out->nalbums; j++)
			if (strcmp(out->albums[j].name, top.v[i]))
				ml_clean_album(out->albums[j].name, top.v[i]);
			else
				ml_clean_album(out->albums[j].name, NULL);
		ml_clean_words(ar->name);
		ar->first = before;
		ar->n = out->nalbums - before;
		ar->book = book;
		ar->kind = kind;
	}
	/* Videos/<film>: an album each, named as a track is, under one artist
	 * with no name - they are by nobody in particular, and a shelf line
	 * reading "Videos" under every film would say nothing. */
	if (loose.n > 0) {
		int before = out->nalbums;

		for (i = 0; i < loose.n; i++) {
			names one = { &loose.v[i], 1, 1 };
			ml_album *al;

			add_album(out, &c->a, &c->t, kind, prefix[0] ? prefix : ".", "", &one);
			if (out->nalbums == before + i) break;          /* out of memory */
			al = &out->albums[out->nalbums - 1];
			al->solo = true;
			snprintf(al->name, sizeof al->name, "%s", out->tracks[al->first].name);
			if (!prefix[0]) {
				/* "./Film.mp4" from the root itself: just the name. */
				ml_track *t = &out->tracks[al->first];
				memmove(t->path, t->path + 2, strlen(t->path + 2) + 1);
			}
		}
		if (out->nalbums > before &&
		    grow((void **)&out->artists, out->nartists, &c->r, sizeof *out->artists)) {
			ml_artist *ar = &out->artists[out->nartists++];

			ar->name[0] = '\0';
			ar->first = before;
			ar->n = out->nalbums - before;
			ar->book = false;
			ar->kind = kind;
		}
	}
	names_free(&loose);
	names_free(&top);
	g_videos = false;
	return true;
}

bool ml_scan(const char *root, ml_lib *out)
{
	caps c = { 0 };

	memset(out, 0, sizeof *out);
	return scan_into(out, &c, root, "", ML_MUSIC);
}

bool ml_scan_card(const char *card, ml_lib *out)
{
	char dir[LIB_PATH * 2];
	caps c = { 0 };
	bool music, books, videos;

	memset(out, 0, sizeof *out);
	snprintf(dir, sizeof dir, "%s/Music", card);
	music = scan_into(out, &c, dir, "Music", ML_MUSIC);
	snprintf(dir, sizeof dir, "%s/Audiobooks", card);
	books = scan_into(out, &c, dir, "Audiobooks", ML_BOOKS);
	snprintf(dir, sizeof dir, "%s/Videos", card);
	videos = scan_into(out, &c, dir, "Videos", ML_VIDEOS);
	return music || books || videos;
}

int ml_count_kind(const ml_lib *l, ml_kind k)
{
	int i, n = 0;

	if (k == ML_ALL) return l->nalbums;
	for (i = 0; i < l->nalbums; i++)
		if (l->albums[i].kind == k) n++;
	return n;
}

int ml_count(const ml_lib *l, bool books)
{
	return ml_count_kind(l, books ? ML_BOOKS : ML_MUSIC);
}

bool ml_folder_image(const char *root, const ml_lib *l, int al, char *out, size_t n)
{
	static const char *const NAMED[] = { "cover", "folder", NULL };
	char dir[LIB_PATH * 2], only[256] = "";
	const char *p;
	DIR *d;
	struct dirent *e;
	int pictures = 0, k;
	bool found = false;

	if (al < 0 || al >= l->nalbums || l->albums[al].n <= 0) return false;
	p = l->tracks[l->albums[al].first].path;
	snprintf(dir, sizeof dir, "%s/%.*s", root, (int)dir_len(p), p);
	if (l->albums[al].solo) {
		/* A film's own picture beside it, named as it is: Film.jpg for
		 * Film.mp4. Not the folder's cover - the folder is every film's. */
		static const char *const EXT[] = { "jpg", "jpeg", "png", "JPG", "JPEG", "PNG", NULL };
		const char *f = p + dir_len(p) + (dir_len(p) ? 1 : 0), *dot = strrchr(f, '.');
		struct stat st;

		for (k = 0; EXT[k]; k++) {
			if (snprintf(out, n, "%s/%.*s.%s", dir, (int)(dot ? dot - f : (long)strlen(f)), f,
			             EXT[k]) >= (int)n)
				return false;
			if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return true;
		}
		return false;
	}
	if (!(d = opendir(dir))) return false;
	while ((e = readdir(d)) && !found) {
		const char *dot = strrchr(e->d_name, '.');

		if (card_hidden_name(e->d_name) || !dot) continue;
		if (strcasecmp(dot, ".jpg") && strcasecmp(dot, ".jpeg") &&
		    strcasecmp(dot, ".png"))
			continue;
		for (k = 0; NAMED[k]; k++)
			if ((size_t)(dot - e->d_name) == strlen(NAMED[k]) &&
			    !strncasecmp(e->d_name, NAMED[k], strlen(NAMED[k])))
				found = true;
		if (found || pictures++ == 0)
			snprintf(only, sizeof only, "%s", e->d_name);
	}
	closedir(d);
	if (!found && pictures != 1) return false;
	return snprintf(out, n, "%s/%s", dir, only) < (int)n;
}

void ml_free(ml_lib *lib)
{
	free(lib->artists);
	free(lib->albums);
	free(lib->tracks);
	memset(lib, 0, sizeof *lib);
}

/* ---- the shelf's orders ----------------------------------------------------- */

/* The name the setting keeps, and what MENU's Sort By row says for music,
 * books and videos (string IDs, src/i18n.h) */
static const struct { const char *name; str_id label, book, video; } ORDERS[ML_ORDERS] = {
	[ML_BY_ARTIST] = { "artist", S_MUSICLIB_SORT_ARTIST, S_MUSICLIB_SORT_AUTHOR, S_MUSICLIB_SORT_FOLDER },
	[ML_BY_ALBUM]  = { "album",  S_MUSICLIB_SORT_ALBUM,  S_MUSICLIB_SORT_TITLE,  S_MUSICLIB_SORT_TITLE  },
};

const char *ml_order_name(ml_order o)
{
	return ORDERS[(unsigned)o < ML_ORDERS ? o : ML_BY_ARTIST].name;
}

const char *ml_order_label(ml_order o, bool books)
{
	return ml_order_label_kind(o, books ? ML_BOOKS : ML_MUSIC);
}

const char *ml_order_label_kind(ml_order o, ml_kind k)
{
	o = (unsigned)o < ML_ORDERS ? o : ML_BY_ARTIST;
	return T(k == ML_BOOKS ? ORDERS[o].book : k == ML_VIDEOS || k == ML_ALL ? ORDERS[o].video
	       : ORDERS[o].label);
}

ml_order ml_order_index(const char *name)
{
	int i;

	for (i = 0; name && i < ML_ORDERS; i++)
		if (!strcmp(ORDERS[i].name, name)) return (ml_order)i;
	return ML_BY_ARTIST;
}

/* An album as the album order compares it: its title, pointed at rather than
 * copied, and its number in the scan. The number is the tie-break, and it is
 * the artist one - the scan reads artists in order, so of two albums with the
 * same title the one whose artist comes first has the lower number. It is also
 * what keeps the order a function of the folder rather than of qsort. */
typedef struct { const char *album; int al; } shelf_key;

static int by_album(const void *a, const void *b)
{
	const shelf_key *x = a, *y = b;
	int c = strcasecmp(x->album, y->album);

	return c ? c : x->al - y->al;
}

/* The artist - the folder - album `al` is under */
static int artist_of(const ml_lib *l, int al)
{
	int ar;

	for (ar = 0; ar < l->nartists - 1; ar++)
		if (al < l->artists[ar].first + l->artists[ar].n) break;
	return ar;
}

int ml_shelf_order(const ml_lib *l, ml_order by, bool books, int *out)
{
	return ml_shelf_order_kind(l, by, books ? ML_BOOKS : ML_MUSIC, out);
}

int ml_shelf_order_kind(const ml_lib *l, ml_order by, ml_kind kind, int *out)
{
	shelf_key *k;
	int i, n = 0;

	for (i = 0; i < l->nalbums; i++)                  /* the scan's, by artist */
		if (kind == ML_ALL || l->albums[i].kind == kind) out[n++] = i;
	if ((by != ML_BY_ALBUM && kind != ML_ALL) || n < 2) return n;
	k = malloc(sizeof *k * (size_t)n);
	if (!k) return n;
	for (i = 0; i < n; i++) {
		const char *folder = l->artists[artist_of(l, out[i])].name;

		/* All by folder: the folder's name, or a loose film's own */
		k[i].album = by == ML_BY_ALBUM || !folder[0] ? l->albums[out[i]].name : folder;
		k[i].al    = out[i];
	}
	qsort(k, (size_t)n, sizeof *k, by_album);
	for (i = 0; i < n; i++) out[i] = k[i].al;
	free(k);
	return n;
}
