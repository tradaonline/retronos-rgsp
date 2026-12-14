/* SPDX-License-Identifier: GPL-3.0-only */
/* See rommstate.h. The pure half is rommstate_plan.c. */
#include "rommstate.h"

#include "db.h"
#include "net.h"
#include "rahash.h"
#include "romm.h"
#include "rommdl.h"
#include "rommopt.h"

#include <SDL.h>
#include <SDL_image.h>

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The listing before a game is one small reply: the launch's short wait.
 * The state itself, either way, is a file of any size: it ends when nothing
 * moved for this long (net_call_req.stall_s), not at a fixed time. */
#define LIST_LAUNCH_S ROMM_LAUNCH_S
#define LIST_S        ROMM_TIMEOUT_S
#define STALL_LAUNCH_S ROMM_LAUNCH_S
#define STALL_S       ROMM_TIMEOUT_S


/* The device database: each game's state as it last matched RomM's, "<md5>\t
 * <mtime>\t<size>"; the ones waiting to go, "<core>\t<state path>"; and the
 * last sync's time. Written on the screens' thread only. */
#define K_MATCH "romm.st."
#define K_WAIT  "romm.stwait."
#define K_LAST  "romm.stlast"

typedef struct {
	long rom;
	char tag[8], core[64], file[ROMM_FILE_MAX];
	char path[1024], bmp[1024];
	char emu[80], name[96];
} game;

static bool game_of(game *g, const char *tag, const char *core, const char *file,
                    const char *state_path)
{
	size_t n;

	memset(g, 0, sizeof *g);
	if (!romm_paired() || !romm_device()[0] || !rommstate_shelf_ok(tag, core) || !state_path)
		return false;
	if (!rommstate_names(core, g->emu, sizeof g->emu, g->name, sizeof g->name)) return false;
	g->rom = rommdl_rom_of(tag, file);
	if (g->rom <= 0) return false;
	n = strlen(state_path);
	/* <game>.auto.state, its picture <game>.auto.bmp beside it (src/main.c
	 * slot_state_path, preview_path) */
	if (n < 6 || strcmp(state_path + n - 6, ".state") || n >= sizeof g->path) return false;
	snprintf(g->tag, sizeof g->tag, "%s", tag);
	snprintf(g->core, sizeof g->core, "%s", core);
	snprintf(g->file, sizeof g->file, "%s", file);
	snprintf(g->path, sizeof g->path, "%s", state_path);
	snprintf(g->bmp, sizeof g->bmp, "%.*s.bmp", (int)(n - 6), state_path);
	return true;
}

static void key_of(const char *prefix, const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, "%s%s/%s", prefix, tag, file);
}

/* What matched last: its MD5, the file's time and size then, and when this
 * game's state was last checked/synced against RomM */
typedef struct { char md5[33]; long long mtime, bytes; time_t checked; } match;

static void match_get(const game *g, match *m)
{
	char k[32 + 8 + ROMM_FILE_MAX], v[128], tok[33];
	long long mt = 0, sz = 0, ch = 0;
	int n;

	memset(m, 0, sizeof *m);
	key_of(K_MATCH, g->tag, g->file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	n = sscanf(v, "%32[^\t]\t%lld\t%lld\t%lld", tok, &mt, &sz, &ch);
	if (n >= 1 && strcmp(tok, "-")) snprintf(m->md5, sizeof m->md5, "%s", tok);
	if (n >= 3) { m->mtime = mt; m->bytes = sz; }
	if (n >= 4) m->checked = (time_t)ch;
}

static void match_set(const game *g, const char *md5)
{
	char k[32 + 8 + ROMM_FILE_MAX], v[128];
	struct stat st;
	time_t now = time(NULL);

	key_of(K_MATCH, g->tag, g->file, k, sizeof k);
	if (!md5 || !md5[0] || stat(g->path, &st) != 0) st.st_mtime = 0, st.st_size = 0;
	snprintf(v, sizeof v, "%s\t%lld\t%lld\t%lld",
	         (md5 && md5[0]) ? md5 : "-", (long long)st.st_mtime,
	         (long long)st.st_size, (long long)now);
	if (!db_set_str(db_dev(), k, v)) fprintf(stderr, "romm: %s's state match not noted\n", g->file);
	if (md5 && md5[0]) db_set_int(db_dev(), K_LAST, (int)now);
}

static void match_touch(const game *g, const match *m)
{
	char k[32 + 8 + ROMM_FILE_MAX], v[128];

	key_of(K_MATCH, g->tag, g->file, k, sizeof k);
	snprintf(v, sizeof v, "%s\t%lld\t%lld\t%lld",
	         m->md5[0] ? m->md5 : "-", m->mtime, m->bytes, (long long)time(NULL));
	db_set_str(db_dev(), k, v);
}

/* The state here: its MD5 and time, "" when there is none. Hashed only when
 * its time or size moved since it last matched. */
static bool here_of(const game *g, const match *m, char *md5, time_t *when)
{
	struct stat st;

	md5[0] = '\0';
	*when = 0;
	if (stat(g->path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) return false;
	*when = st.st_mtime;
	if (m->md5[0] && m->mtime == (long long)st.st_mtime && m->bytes == (long long)st.st_size) {
		snprintf(md5, 33, "%s", m->md5);
		return true;
	}
	return ra_md5_file(g->path, md5);
}

static rommstate_result answer_of(int http)
{
	return http ? ROMMSTATE_FAILED : ROMMSTATE_OFFLINE;
}

/* This game's row on the server; `found` false when it has none */
static rommstate_result row_of(const game *g, int timeout_s, rommstate_row *row, bool *found)
{
	char url[ROMM_URL_MAX + 64], hdr[ROMM_TOKEN_MAX + 32];
	/* Its own: a launch's listing and the sender's can run at once */
	const size_t cap = 128 * 1024;
	char *reply;
	int http = 0;
	long len;
	net_call_req r = { .url = url, .header = hdr, .timeout_s = timeout_s };

	*found = false;
	if (!(reply = malloc(cap))) return ROMMSTATE_FAILED;
	if (!romm_auth_header(hdr, sizeof hdr)) { free(reply); return ROMMSTATE_FAILED; }
	snprintf(url, sizeof url, "%s/api/states?rom_id=%ld", romm_server(), g->rom);
	len = net_call(&r, reply, cap, &http);
	memset(hdr, 0, sizeof hdr);
	if (len < 0 || http < 200 || http > 299) {
		free(reply);
		fprintf(stderr, "romm: %s's states not listed: HTTP %d\n", g->file, http);
		return answer_of(http);
	}
	*found = rommstate_read_row(reply, (size_t)len, g->name, row);
	free(reply);
	return ROMMSTATE_NONE;
}

/* A file's first bytes, for its writer */
static bool writer_of(const char *path, char *name, size_t nn, char *ver, size_t vn)
{
	unsigned char head[112];
	FILE *f = fopen(path, "rb");
	bool ok;

	if (!f) return false;
	ok = fread(head, 1, sizeof head, f) == sizeof head &&
	     rommstate_writer(head, sizeof head, name, nn, ver, vn);
	fclose(f);
	return ok;
}

/* ---- backups --------------------------------------------------------------- */

static int name_cmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void prune(const char *dir, const char *base, int keep)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	char *list[64], path[1400];
	size_t len = strlen(base);
	int n = 0, i;

	if (!d) return;
	while ((e = readdir(d)) && n < (int)(sizeof list / sizeof *list))
		if (!strncmp(e->d_name, base, len) && e->d_name[len] == '.' && (list[n] = strdup(e->d_name)))
			n++;
	closedir(d);
	qsort(list, (size_t)n, sizeof *list, name_cmp);
	for (i = 0; i < n; i++) {
		if (i < n - keep && snprintf(path, sizeof path, "%s/%s", dir, list[i]) < (int)sizeof path)
			unlink(path);
		free(list[i]);
	}
}

/* The state here, moved to .romm-backup/<game>.auto.state.<when> beside it
 * before the server's takes its place: a rename, the same card. The last
 * of a game are kept as Save Sync's Backups says, as the saves' are. */
static bool keep_old(const game *g)
{
	char dir[1100], to[1400], when[32];
	const char *slash = strrchr(g->path, '/'), *base;
	time_t now = time(NULL);
	struct tm tm;

	if (access(g->path, F_OK) != 0) return true;
	if (!slash) return false;
	base = slash + 1;
	snprintf(dir, sizeof dir, "%.*s/.romm-backup", (int)(slash - g->path), g->path);
	if (mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
	if (!localtime_r(&now, &tm) || !strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm)) return false;
	if (snprintf(to, sizeof to, "%s/%s.%s", dir, base, when) >= (int)sizeof to) return false;
	if (rename(g->path, to) != 0) return false;
	prune(dir, base, rommopt_keep());
	return true;
}

/* ---- the picture ------------------------------------------------------------- */

/* Diatom's BMP as a PNG to send (RomM pairs a state with the PNG of its
 * name's stem), and a PNG that came as the BMP the shelf shows */
static bool picture_convert(const char *from, const char *to, bool png)
{
	SDL_Surface *s = IMG_Load(from);
	char part[1100];
	bool ok;

	if (!s) return false;
	if (snprintf(part, sizeof part, "%s.part", to) >= (int)sizeof part) { SDL_FreeSurface(s); return false; }
	ok = (png ? IMG_SavePNG(s, part) : SDL_SaveBMP(s, part)) == 0 && rename(part, to) == 0;
	if (!ok) unlink(part);
	SDL_FreeSurface(s);
	return ok;
}

/* ---- before a game ------------------------------------------------------------- */

static rommstate_result fetch(const game *g, const rommstate_row *row, const char *here_md5)
{
	char url[ROMM_URL_MAX + 600], hdr[ROMM_TOKEN_MAX + 32], tmp[1100], png[1100];
	char sn[64], sv[32], hn[64], hv[32];
	char got_md5[33];
	int http = 0;
	long got;

	if (!romm_auth_header(hdr, sizeof hdr)) return ROMMSTATE_FAILED;
	snprintf(tmp, sizeof tmp, "%s.romm", g->path);
	snprintf(url, sizeof url, "%s/api/states/%ld/content", romm_server(), row->id);
	{
		net_call_req r = { .url = url, .header = hdr, .to = tmp, .stall_s = STALL_LAUNCH_S };
		got = net_call(&r, NULL, 0, &http);
	}
	if (got <= 0) {
		memset(hdr, 0, sizeof hdr);
		fprintf(stderr, "romm: %s's state not fetched: HTTP %d\n", g->file, http);
		return answer_of(http);
	}
	/* What came is what the server said it is, and a state this handheld's
	 * core reads: the same writer as the state here (none here: any Diatom
	 * state, which Diatom itself checks as it loads) */
	if (!ra_md5_file(tmp, got_md5) || (row->md5[0] && strcmp(got_md5, row->md5)) ||
	    !writer_of(tmp, sn, sizeof sn, sv, sizeof sv)) {
		memset(hdr, 0, sizeof hdr);
		unlink(tmp);
		fprintf(stderr, "romm: %s's state from RomM is not a whole Diatom state\n", g->file);
		return ROMMSTATE_FAILED;
	}
	if (here_md5[0] && writer_of(g->path, hn, sizeof hn, hv, sizeof hv) &&
	    (strcmp(sn, hn) || strcmp(sv, hv))) {
		memset(hdr, 0, sizeof hdr);
		unlink(tmp);
		fprintf(stderr, "romm: %s's state on RomM is %s %s's, this one %s %s's: kept this one\n",
		        g->file, sn, sv, hn, hv);
		return ROMMSTATE_OTHER_CORE;
	}
	if (!keep_old(g)) {
		memset(hdr, 0, sizeof hdr);
		unlink(tmp);
		fprintf(stderr, "romm: %s's state not fetched: the card's could not be kept first\n", g->file);
		return ROMMSTATE_FAILED;
	}
	if (rename(tmp, g->path) != 0) {
		memset(hdr, 0, sizeof hdr);
		unlink(tmp);
		return ROMMSTATE_FAILED;
	}
	/* Its picture, or none: the one here is another moment's */
	unlink(g->bmp);
	if (row->shot[0]) {
		net_call_req r = { .url = url, .header = hdr, .to = png, .stall_s = STALL_LAUNCH_S };

		snprintf(png, sizeof png, "%s.romm.png", g->path);
		snprintf(url, sizeof url, "%s%s", romm_server(), row->shot);
		if (net_call(&r, NULL, 0, &http) > 0 && !picture_convert(png, g->bmp, false))
			fprintf(stderr, "romm: %s's state picture not read\n", g->file);
		unlink(png);
	}
	memset(hdr, 0, sizeof hdr);
	fprintf(stderr, "romm: %s's state fetched (%ld bytes, %s %s)\n", g->file, got, sn, sv);
	return ROMMSTATE_FETCHED;
}

static void mark_waiting(const game *g)
{
	char k[32 + 8 + ROMM_FILE_MAX], v[64 + 1024 + 2];

	key_of(K_WAIT, g->tag, g->file, k, sizeof k);
	snprintf(v, sizeof v, "%s\t%s", g->core, g->path);
	if (!db_set_str(db_dev(), k, v)) fprintf(stderr, "romm: %s's state not marked to send\n", g->file);
}

static void unmark_waiting(const char *tag, const char *file)
{
	char k[32 + 8 + ROMM_FILE_MAX];

	key_of(K_WAIT, tag, file, k, sizeof k);
	db_del(db_dev(), k);
}

rommstate_result rommstate_pull(const char *tag, const char *core, const char *file,
                                const char *state_path)
{
	rommstate_row row;
	rommstate_result r;
	match m;
	game g;
	char here[33];
	time_t here_t;
	bool found;

	if (!game_of(&g, tag, core, file, state_path)) return ROMMSTATE_NONE;
	/* Save Sync's States off: nothing asked. On a phone's data that it
	 * keeps resume points off: as with no network. */
	if (rommopt_get(ROMMOPT_STATES) != 0) return ROMMSTATE_NONE;
	if (!net_online() || !rommopt_states_now()) return ROMMSTATE_OFFLINE;
	match_get(&g, &m);
	here_of(&g, &m, here, &here_t);
	if ((r = row_of(&g, LIST_LAUNCH_S, &row, &found)) != ROMMSTATE_NONE) return r;
	switch (rommstate_plan(here, here_t, found ? row.md5 : "", row.updated, m.md5)) {
	case ROMMSTATE_OP_FETCH:
		r = fetch(&g, &row, here);
		if (r == ROMMSTATE_FETCHED) {
			match_set(&g, row.md5);
			unmark_waiting(tag, file);
		} else if (r == ROMMSTATE_OTHER_CORE) {
			match_touch(&g, &m);
		}
		return r;
	case ROMMSTATE_OP_SEND:
		/* The newer one is this handheld's: it goes after the game, with
		 * whatever the game adds to it */
		mark_waiting(&g);
		match_touch(&g, &m);
		return ROMMSTATE_KEPT;
	default:
		match_set(&g, here);
		return here[0] ? ROMMSTATE_SAME : ROMMSTATE_NONE;
	}
}

void rommstate_after(const char *tag, const char *core, const char *file,
                     const char *state_path)
{
	struct stat st;
	match m;
	game g;

	/* Save Sync's States off: none marked, so none goes once it is on
	 * again but the next game's */
	if (rommopt_get(ROMMOPT_STATES) != 0) return;
	if (!game_of(&g, tag, core, file, state_path) || stat(g.path, &st) != 0) return;
	match_get(&g, &m);
	/* The same file as last matched: nothing to send */
	if (m.md5[0] && m.mtime == (long long)st.st_mtime && m.bytes == (long long)st.st_size) return;
	mark_waiting(&g);
}

/* ---- the one sender ------------------------------------------------------------ */

static pthread_t  g_th;
static bool       g_on;
static atomic_int g_res;        /* -1 running, else a rommstate_result */
static game       g_send;
static match      g_send_match;   /* read on the screens' thread, as it started */
static char       g_sent_md5[33];

static rommstate_result send_one(const game *g, const match *mp, char *sent_md5)
{
	char url[ROMM_URL_MAX + 600], hdr[ROMM_TOKEN_MAX + 32], reply[16384];
	char emu[3 * 80 + 1], vn[64], vv[32], ver[3 * 32 + 1], png[1100], shotname[100];
	char here[33];
	time_t here_t;
	rommstate_row row;
	rommstate_result r;
	const match m = *mp;
	bool found, shot;
	int http = 0;
	long len;

	sent_md5[0] = '\0';
	if (!here_of(g, &m, here, &here_t)) return ROMMSTATE_NONE;   /* no state any more */
	if (!strcmp(here, m.md5)) { snprintf(sent_md5, 33, "%s", here); return ROMMSTATE_SAME; }
	if ((r = row_of(g, LIST_S, &row, &found)) != ROMMSTATE_NONE) return r;
	switch (rommstate_plan(here, here_t, found ? row.md5 : "", row.updated, m.md5)) {
	case ROMMSTATE_OP_NOTHING:
		snprintf(sent_md5, 33, "%s", here);
		return ROMMSTATE_SAME;
	case ROMMSTATE_OP_FETCH:
		/* RomM's is the newer: it is fetched before this game next starts,
		 * this one kept as a backup then */
		fprintf(stderr, "romm: %s's state not sent: RomM has a newer one\n", g->file);
		return ROMMSTATE_SAME;
	default:
		break;
	}
	if (!writer_of(g->path, vn, sizeof vn, vv, sizeof vv)) {
		fprintf(stderr, "romm: %s's state is not a Diatom state: not sent\n", g->file);
		return ROMMSTATE_FAILED;
	}
	snprintf(png, sizeof png, "%s.romm.png", g->path);
	snprintf(shotname, sizeof shotname, "%.*s.png", (int)(strlen(g->name) - 6), g->name);
	shot = access(g->bmp, R_OK) == 0 && picture_convert(g->bmp, png, true);
	if (!romm_auth_header(hdr, sizeof hdr)) { unlink(png); return ROMMSTATE_FAILED; }
	net_urlencode(g->emu, emu, sizeof emu);
	net_urlencode(vv, ver, sizeof ver);
	snprintf(url, sizeof url, "%s/api/states?rom_id=%ld&emulator=%s&core=%s&core_version=%s"
	         "&device_id=%s", romm_server(), g->rom, emu, emu, ver, romm_device());
	{
		net_call_req q = { .method = "POST", .url = url, .header = hdr,
		                   .file = g->path, .field = "stateFile", .fname = g->name,
		                   .file2 = shot ? png : NULL, .field2 = "screenshotFile",
		                   .fname2 = shotname, .stall_s = STALL_S };
		len = net_call(&q, reply, sizeof reply, &http);
	}
	memset(hdr, 0, sizeof hdr);
	unlink(png);
	if (len < 0 || http < 200 || http > 299) {
		fprintf(stderr, "romm: %s's state not sent: HTTP %d\n", g->file, http);
		return answer_of(http);
	}
	/* What the server took is what it now matches */
	if (!rommstate_read_row(reply, (size_t)len, g->name, &row) && len > 0) {
		/* a single object, not a list: read it as one */
		char wrapped[sizeof reply + 4];

		snprintf(wrapped, sizeof wrapped, "[%s]", reply);
		rommstate_read_row(wrapped, strlen(wrapped), g->name, &row);
	}
	if (row.md5[0] && strcmp(row.md5, here)) {
		fprintf(stderr, "romm: %s's state changed while sent: sent again later\n", g->file);
		return ROMMSTATE_FAILED;
	}
	snprintf(sent_md5, 33, "%s", here);
	fprintf(stderr, "romm: %s's state sent (%s %s)\n", g->file, vn, vv);
	return ROMMSTATE_SENT;
}

static void *send_main(void *arg)
{
	(void)arg;
	atomic_store(&g_res, (int)send_one(&g_send, &g_send_match, g_sent_md5));
	return NULL;
}

typedef struct { char key[32 + 8 + ROMM_FILE_MAX], val[1100]; bool got; } first_wait;

static bool take_first(const char *key, const char *value, void *ctx)
{
	first_wait *w = ctx;

	snprintf(w->key, sizeof w->key, "%s", key);
	snprintf(w->val, sizeof w->val, "%s", value);
	w->got = true;
	return false;
}

bool rommstate_step(void)
{
	first_wait w = { .got = false };
	char tag[8], *tab;
	const char *slash;
	const char *tf;

	if (g_on || !net_online() || !rommopt_states_now()) return false;
	db_each_prefix(db_dev(), K_WAIT, take_first, &w);
	if (!w.got) return false;
	tf = w.key + strlen(K_WAIT);
	if (!(slash = strchr(tf, '/')) || slash - tf >= (long)sizeof tag || !(tab = strchr(w.val, '\t'))) {
		db_del(db_dev(), w.key);   /* not one of ours as written */
		return false;
	}
	snprintf(tag, sizeof tag, "%.*s", (int)(slash - tf), tf);
	*tab = '\0';
	if (!game_of(&g_send, tag, w.val, slash + 1, tab + 1)) {
		/* Its game is gone from RomM's list, or RomM from this handheld */
		db_del(db_dev(), w.key);
		return false;
	}
	match_get(&g_send, &g_send_match);
	atomic_store(&g_res, -1);
	if (pthread_create(&g_th, NULL, send_main, NULL) != 0) return false;
	g_on = true;
	return true;
}

/* The sender's end, joined and settled here, on the screens' thread. Out
 * of reach: it waits on. Sent, the same, gone, or refused (it would be
 * refused again): it waits no more. */
static rommstate_result settle(void)
{
	int r;

	pthread_join(g_th, NULL);
	g_on = false;
	r = atomic_load(&g_res);
	if (r == ROMMSTATE_OFFLINE) return (rommstate_result)r;
	unmark_waiting(g_send.tag, g_send.file);
	if (g_sent_md5[0]) match_set(&g_send, g_sent_md5);
	return (rommstate_result)r;
}

rommstate_result rommstate_poll(void)
{
	if (!g_on || atomic_load(&g_res) < 0) return ROMMSTATE_NONE;
	return settle();
}

bool rommstate_busy(void) { return g_on; }

void rommstate_wait_for(const char *tag, const char *file)
{
	/* Each of its requests ends by itself (a stall, a timeout) */
	if (!g_on || strcmp(g_send.tag, tag) || strcmp(g_send.file, file)) return;
	settle();
}

static bool count_one(const char *key, const char *value, void *ctx)
{
	(void)key; (void)value;
	(*(int *)ctx)++;
	return true;
}

int rommstate_waiting(void)
{
	int n = 0;

	db_each_prefix(db_dev(), K_WAIT, count_one, &n);
	return n;
}

time_t rommstate_last_sync(void)
{
	return (time_t)db_get_int(db_dev(), K_LAST, 0);
}

static time_t g_fresh_floor;

void rommstate_clear_fresh(void)
{
	g_fresh_floor = time(NULL);
}

bool rommstate_is_fresh(const char *tag, const char *file, time_t now)
{
	char k[32 + 8 + ROMM_FILE_MAX], v[128], tok[33];
	long long mt = 0, sz = 0, ch = 0;

	if (!tag || !file) return false;
	if (g_on && !strcmp(g_send.tag, tag) && !strcmp(g_send.file, file)) return false;
	key_of(K_WAIT, tag, file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	if (v[0]) return false;
	key_of(K_MATCH, tag, file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	if (sscanf(v, "%32[^\t]\t%lld\t%lld\t%lld", tok, &mt, &sz, &ch) < 4) return false;
	return (time_t)ch > g_fresh_floor && now >= (time_t)ch && (now - (time_t)ch) < ROMM_SYNC_FRESH_S;
}
