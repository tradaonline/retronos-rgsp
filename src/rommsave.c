/* SPDX-License-Identifier: GPL-3.0-only */
/* See rommsave.h. */
#include "rommsave.h"

#include "db.h"
#include "net.h"
#include "rahash.h"
#include "rajson.h"
#include "romm.h"
#include "rommdl.h"
#include "rommopt.h"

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

/* The slot RomM's own player keeps a game's save in (frontend
 * services/api/save.ts, AUTOSAVE_SLOT): the same slot, so the browser and
 * the handheld are one save and not two. */
#define SLOT "autosave"

/* Before a game: the player is waiting, so a server that does not answer
 * soon is no sync this time. After: behind the shelf, the usual. */
#define ROMMSAVE_PULL_S ROMM_LAUNCH_S
#define ROMMSAVE_PUSH_S ROMM_TIMEOUT_S

/* A battery save is kilobytes - an N64's flash 128 KB, a GBA's 128 KB, a
 * PlayStation card 128 KB. Past this it is not one, and is not read whole. */
#define SAVE_MAX (16u * 1024 * 1024)

bool rommsave_shelf_ok(const char *tag, const char *core)
{
	static const char *const NOT[] = { "PSP", "PICO8", "OPENBOR", "PRT", "SCUMMVM", "DOOM" };
	size_t i;

	if (!tag || !core || !*core || !strncmp(core, "run:", 4) || !strcmp(core, "port"))
		return false;
	for (i = 0; i < sizeof NOT / sizeof NOT[0]; i++)
		if (!strcmp(tag, NOT[i])) return false;
	return true;
}

/* ---- pure ----------------------------------------------------------------- */

static bool json_text_ok(const char *s)
{
	for (; *s; s++)
		if (*s == '"' || *s == '\\' || (unsigned char)*s < 0x20) return false;
	return true;
}

bool rommsave_negotiate_json(const char *device, long rom, bool have,
                             const char *file_name, const char *emulator,
                             const char *md5, long long mtime, long long bytes,
                             char *out, size_t n)
{
	char when[32] = "";
	time_t t = (time_t)mtime;
	struct tm tm;
	int w;

	if (!device || !json_text_ok(device)) return false;
	if (have) {
		if (!file_name || !emulator || !md5 || !json_text_ok(file_name) ||
		    !json_text_ok(emulator) || !json_text_ok(md5) || !gmtime_r(&t, &tm))
			return false;
		strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &tm);
		w = snprintf(out, n,
		             "{\"device_id\":\"%s\",\"rom_ids\":[%ld],\"saves\":[{\"rom_id\":%ld,"
		             "\"file_name\":\"%s\",\"slot\":\"" SLOT "\",\"emulator\":\"%s\","
		             "\"content_hash\":\"%s\",\"updated_at\":\"%s\",\"file_size_bytes\":%lld}]}",
		             device, rom, rom, file_name, emulator, md5, when, bytes);
	} else {
		w = snprintf(out, n, "{\"device_id\":\"%s\",\"rom_ids\":[%ld],\"saves\":[]}",
		             device, rom);
	}
	return w > 0 && w < (int)n;
}

rommsave_op rommsave_read_plan(const char *json, size_t len, long rom,
                               long *save_id, long *session)
{
	jsv root, ops, it = { 0 }, e, v;
	rommsave_op op = ROMMSAVE_OP_NONE;

	if (save_id) *save_id = 0;
	if (session) *session = 0;
	if (!json) return op;
	root = js_root(json, len);
	if (session && js_member(root, "session_id", &v)) *session = js_int(v);
	if (!js_member(root, "operations", &ops)) return op;
	while (js_next(ops, &it, &e)) {
		char action[16], slot[32] = "";

		if (!js_member(e, "rom_id", &v) || js_int(v) != rom) continue;
		/* Only this slot: another (a manual one) is not this save */
		if (js_member(e, "slot", &v)) js_str(v, slot, sizeof slot);
		if (slot[0] && strcmp(slot, SLOT)) continue;
		if (!js_member(e, "action", &v) || !js_str(v, action, sizeof action)) continue;
		if (save_id && js_member(e, "save_id", &v)) *save_id = js_int(v);
		if (!strcmp(action, "upload")) op = ROMMSAVE_OP_UPLOAD;
		else if (!strcmp(action, "download")) op = ROMMSAVE_OP_DOWNLOAD;
		else if (!strcmp(action, "conflict")) op = ROMMSAVE_OP_CONFLICT;
		else op = ROMMSAVE_OP_NOOP;
		break;
	}
	return op;
}

/* ---- one game ---------------------------------------------------------------- */

typedef struct {
	long rom;
	char tag[8], core[64];
	char srm[1024], name[ROMM_FILE_MAX + 8];
	bool have;
	char md5[33];
	long long mtime, bytes;
} game;

/* A save's MD5, as RomM hashes one (assets_handler, a plain file's md5), its
 * time and its size: false when there is none, or none that is a save */
static bool hash_file(const char *path, char *md5, long long *mtime, long long *bytes)
{
	struct stat st;
	FILE *f;
	unsigned char *buf;
	bool ok = false;

	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
	    (unsigned long long)st.st_size > SAVE_MAX)
		return false;
	f = fopen(path, "rb");
	buf = malloc((size_t)st.st_size);
	if (f && buf && fread(buf, 1, (size_t)st.st_size, f) == (size_t)st.st_size) {
		ra_md5_hex(buf, (size_t)st.st_size, md5);
		*mtime = (long long)st.st_mtime;
		*bytes = (long long)st.st_size;
		ok = true;
	}
	if (f) fclose(f);
	free(buf);
	return ok;
}

static bool game_of(game *g, const char *tag, const char *core, const char *file,
                    const char *saves_dir)
{
	const char *dot;
	int stem;

	memset(g, 0, sizeof *g);
	if (!romm_paired() || !romm_device()[0] || !rommsave_shelf_ok(tag, core)) return false;
	g->rom = rommdl_rom_of(tag, file);
	if (g->rom <= 0) return false;
	snprintf(g->tag, sizeof g->tag, "%s", tag);
	snprintf(g->core, sizeof g->core, "%s", core);
	/* Saves/<stem>.srm, as Diatom names it (diatom/src/save.c) */
	dot = strrchr(file, '.');
	stem = dot ? (int)(dot - file) : (int)strlen(file);
	if (snprintf(g->name, sizeof g->name, "%.*s.srm", stem, file) >= (int)sizeof g->name ||
	    snprintf(g->srm, sizeof g->srm, "%s/%s", saves_dir, g->name) >= (int)sizeof g->srm)
		return false;
	g->have = hash_file(g->srm, g->md5, &g->mtime, &g->bytes);
	return true;
}

static rommsave_result answer_of(int http)
{
	return http ? ROMMSAVE_FAILED : ROMMSAVE_OFFLINE;
}

static rommsave_op negotiate(const game *g, int timeout_s, long *save_id, long *session,
                             rommsave_result *fail)
{
	char url[ROMM_URL_MAX + 32], hdr[ROMM_TOKEN_MAX + 32], body[2048];
	static char reply[64 * 1024];
	int http = 0;
	long len;
	net_call_req r = { .method = "POST", .url = url, .header = hdr, .json = body,
	                   .timeout_s = timeout_s };

	*fail = ROMMSAVE_NONE;
	if (!rommsave_negotiate_json(romm_device(), g->rom, g->have, g->name, g->core, g->md5,
	                             g->mtime, g->bytes, body, sizeof body) ||
	    !romm_auth_header(hdr, sizeof hdr)) {
		*fail = ROMMSAVE_FAILED;
		return ROMMSAVE_OP_NONE;
	}
	snprintf(url, sizeof url, "%s/api/sync/negotiate", romm_server());
	len = net_call(&r, reply, sizeof reply, &http);
	memset(hdr, 0, sizeof hdr);
	if (len < 0 || http < 200 || http > 299) {
		fprintf(stderr, "romm: save sync for %s not asked: HTTP %d\n", g->name, http);
		*fail = answer_of(http);
		return ROMMSAVE_OP_NONE;
	}
	return rommsave_read_plan(reply, (size_t)len, g->rom, save_id, session);
}

static void complete(long session, bool ok, int timeout_s)
{
	char url[ROMM_URL_MAX + 64], hdr[ROMM_TOKEN_MAX + 32], body[96], reply[512];
	int http = 0;
	net_call_req r = { .method = "POST", .url = url, .header = hdr, .json = body,
	                   .timeout_s = timeout_s };

	if (session <= 0 || !romm_auth_header(hdr, sizeof hdr)) return;
	snprintf(url, sizeof url, "%s/api/sync/sessions/%ld/complete", romm_server(), session);
	snprintf(body, sizeof body, "{\"operations_completed\":%d,\"operations_failed\":%d}",
	         ok ? 1 : 0, ok ? 0 : 1);
	if (net_call(&r, reply, sizeof reply, &http) < 0 || http < 200 || http > 299)
		fprintf(stderr, "romm: sync session %ld not closed: HTTP %d\n", session, http);
	memset(hdr, 0, sizeof hdr);
}

/* The card's save kept before the server's replaces it, in
 * Saves/.romm-backup/<name>.<when>, the last of a game as Save Sync's
 * Backups says (src/rommopt.h; five unless changed); the oldest go */

static int name_cmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The oldest of a game's backups gone, past the last `keep`: their names
 * end in the time, so they sort oldest first */
static void prune(const char *dir, const char *name, int keep)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	char *list[64], path[1400];
	size_t len = strlen(name);
	int n = 0, i;

	if (!d) return;
	while ((e = readdir(d)) && n < (int)(sizeof list / sizeof *list))
		if (!strncmp(e->d_name, name, len) && e->d_name[len] == '.' && (list[n] = strdup(e->d_name)))
			n++;
	closedir(d);
	qsort(list, (size_t)n, sizeof *list, name_cmp);
	for (i = 0; i < n; i++) {
		if (i < n - keep && snprintf(path, sizeof path, "%s/%s", dir, list[i]) < (int)sizeof path)
			unlink(path);
		free(list[i]);
	}
}

static bool keep_old(const game *g, const char *saves_dir)
{
	char dir[1024], to[1400], when[32];
	time_t now = time(NULL);
	struct tm tm;

	if (!g->have) return true;
	snprintf(dir, sizeof dir, "%s/.romm-backup", saves_dir);
	if (mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
	if (!localtime_r(&now, &tm) || !strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm)) return false;
	if (snprintf(to, sizeof to, "%s/%s.%s", dir, g->name, when) >= (int)sizeof to) return false;
	/* A copy, not a rename: until the new one is in place, the save stays */
	{
		FILE *in = fopen(g->srm, "rb"), *out = NULL;
		char buf[16384];
		size_t got;
		bool ok = in != NULL;

		if (ok) out = fopen(to, "wb");
		ok = ok && out;
		while (ok && (got = fread(buf, 1, sizeof buf, in)) > 0)
			ok = fwrite(buf, 1, got, out) == got;
		if (in) fclose(in);
		if (out && fclose(out) != 0) ok = false;
		if (!ok) { unlink(to); return false; }
	}
	prune(dir, g->name, rommopt_keep());
	return true;
}

static rommsave_result fetch(const game *g, long save_id, long session,
                             const char *saves_dir, int timeout_s)
{
	char url[ROMM_URL_MAX + 160], hdr[ROMM_TOKEN_MAX + 32], body[160], reply[512];
	int http = 0;
	long got;

	if (save_id <= 0 || !romm_auth_header(hdr, sizeof hdr)) return ROMMSAVE_FAILED;
	if (!keep_old(g, saves_dir)) {
		fprintf(stderr, "romm: %s not fetched: the card's could not be kept first\n", g->name);
		memset(hdr, 0, sizeof hdr);
		return ROMMSAVE_FAILED;
	}
	snprintf(url, sizeof url, "%s/api/saves/%ld/content?device_id=%s&optimistic=false"
	         "&session_id=%ld", romm_server(), save_id, romm_device(), session);
	{
		/* Written through <srm>.part, put in place whole (net_call's `to`) */
		net_call_req r = { .url = url, .header = hdr, .to = g->srm, .timeout_s = timeout_s };
		got = net_call(&r, NULL, 0, &http);
	}
	if (got <= 0) {
		memset(hdr, 0, sizeof hdr);
		fprintf(stderr, "romm: %s not fetched: HTTP %d\n", g->name, http);
		return answer_of(http);
	}
	/* Told it is here, with what it is, so the next sync knows */
	{
		char md5[33] = "";
		long long mt, sz;
		net_call_req r = { .method = "POST", .url = url, .header = hdr, .json = body,
		                   .timeout_s = timeout_s };

		if (!hash_file(g->srm, md5, &mt, &sz)) md5[0] = '\0';
		snprintf(url, sizeof url, "%s/api/saves/%ld/downloaded", romm_server(), save_id);
		snprintf(body, sizeof body, "{\"device_id\":\"%s\",\"content_hash\":\"%s\"}",
		         romm_device(), md5);
		if (net_call(&r, reply, sizeof reply, &http) < 0 || http < 200 || http > 299)
			fprintf(stderr, "romm: %s fetched, and not confirmed: HTTP %d\n", g->name, http);
	}
	memset(hdr, 0, sizeof hdr);
	fprintf(stderr, "romm: %s fetched (%ld bytes)\n", g->name, got);
	return ROMMSAVE_FETCHED;
}

static rommsave_result send(const game *g, long session, bool overwrite, int timeout_s)
{
	char url[ROMM_URL_MAX + 400], hdr[ROMM_TOKEN_MAX + 32], reply[4096], emu[3 * 64 + 1];
	int http = 0;
	long len;

	if (!g->have || !romm_auth_header(hdr, sizeof hdr)) return ROMMSAVE_FAILED;
	net_urlencode(g->core, emu, sizeof emu);
	snprintf(url, sizeof url, "%s/api/saves?rom_id=%ld&emulator=%s&slot=" SLOT
	         "&device_id=%s&content_hash=%s&session_id=%ld%s",
	         romm_server(), g->rom, emu, romm_device(), g->md5, session,
	         overwrite ? "&overwrite=true" : "");
	{
		net_call_req r = { .method = "POST", .url = url, .header = hdr,
		                   .file = g->srm, .field = "saveFile", .fname = g->name,
		                   .timeout_s = timeout_s };
		len = net_call(&r, reply, sizeof reply, &http);
	}
	memset(hdr, 0, sizeof hdr);
	if (http == 409) return ROMMSAVE_CONFLICT;
	if (len < 0 || http < 200 || http > 299) {
		fprintf(stderr, "romm: %s not sent: HTTP %d\n", g->name, http);
		return answer_of(http);
	}
	fprintf(stderr, "romm: %s sent (%lld bytes)\n", g->name, g->bytes);
	return ROMMSAVE_SENT;
}

/* One sync of one game, as the server plans it. `pull`: before the game,
 * when the server's newer save is what is wanted; after it, an upload. */
static rommsave_result sync_one(const game *g, const char *saves_dir, int timeout_s)
{
	rommsave_result res, fail;
	long save_id = 0, session = 0;
	rommsave_op op = negotiate(g, timeout_s, &save_id, &session, &fail);

	if (fail != ROMMSAVE_NONE) return fail;
	switch (op) {
	case ROMMSAVE_OP_DOWNLOAD: res = fetch(g, save_id, session, saves_dir, timeout_s); break;
	case ROMMSAVE_OP_UPLOAD:   res = send(g, session, false, timeout_s); break;
	case ROMMSAVE_OP_CONFLICT: res = ROMMSAVE_CONFLICT; break;
	case ROMMSAVE_OP_NOOP:     res = ROMMSAVE_SAME; break;
	default:                   res = ROMMSAVE_NONE; break;
	}
	complete(session, res == ROMMSAVE_FETCHED || res == ROMMSAVE_SENT || res == ROMMSAVE_SAME ||
	                  res == ROMMSAVE_NONE, timeout_s);
	if (res == ROMMSAVE_CONFLICT)
		fprintf(stderr, "romm: %s changed here and on the server\n", g->name);
	return res;
}

/* ---- saves that wait for RomM ------------------------------------------------
 *
 * A game played with RomM out of reach, or whose save could not be sent
 * after, is marked in the device database, "romm.wait.<tag>/<file>" with
 * its core and its saves' folder, and sent when RomM is back (romm_tick,
 * the Save Sync page). Only the screens' thread writes the database: the
 * threads hand back what happened, and rommsave_push_poll settles it. */
#define K_WAIT "romm.wait."
#define K_LAST "romm.sync.last"
/* Each game's last sync: when, and whether it ended well or waits on the
 * player (both changed, decided later), for Save Sync's Latest */
#define K_DONE "romm.synced."
#define K_MATCH "romm.sm."

static void wait_key(const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, K_WAIT "%s/%s", tag, file);
}

static void match_key(const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, K_MATCH "%s/%s", tag, file);
}

static bool save_matches(const char *tag, const char *file, long long mtime, long long bytes)
{
	char k[16 + 8 + ROMM_FILE_MAX], v[64];
	long long mt = 0, sz = 0;

	wait_key(tag, file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	if (v[0]) return false;
	match_key(tag, file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	return sscanf(v, "%lld	%lld", &mt, &sz) == 2 && mt == mtime && sz == bytes;
}

static void save_match_set(const char *tag, const char *file, const char *srm)
{
	char k[16 + 8 + ROMM_FILE_MAX], v[64];
	struct stat st;

	if (!srm || !srm[0] || stat(srm, &st) != 0) return;
	match_key(tag, file, k, sizeof k);
	snprintf(v, sizeof v, "%lld	%lld", (long long)st.st_mtime, (long long)st.st_size);
	db_set_str(db_dev(), k, v);
}

static void mark_waiting(const char *tag, const char *core, const char *file, const char *saves_dir)
{
	char k[16 + 8 + ROMM_FILE_MAX], v[64 + 512 + 2];

	wait_key(tag, file, k, sizeof k);
	snprintf(v, sizeof v, "%s\t%s", core, saves_dir);
	if (!db_set_str(db_dev(), k, v)) fprintf(stderr, "romm: %s's save not marked to send\n", file);
}

static void done_mark(const char *tag, const char *file, char state)
{
	char k[16 + 8 + ROMM_FILE_MAX], v[32];

	snprintf(k, sizeof k, K_DONE "%s/%s", tag, file);
	snprintf(v, sizeof v, "%lld\t%c", (long long)time(NULL), state);
	if (!db_set_str(db_dev(), k, v)) fprintf(stderr, "romm: %s's sync not noted\n", file);
}

static void synced(const char *tag, const char *file, const char *srm)
{
	char k[16 + 8 + ROMM_FILE_MAX];

	wait_key(tag, file, k, sizeof k);
	db_del(db_dev(), k);
	db_set_int(db_dev(), K_LAST, (int)time(NULL));
	done_mark(tag, file, 'k');
	save_match_set(tag, file, srm);
}

void rommsave_later(const char *tag, const char *file)
{
	done_mark(tag, file, 'w');
}

typedef struct {
	rommsave_event *out;
	int max, n;
	const char *tag;      /* rommsave_synced: one shelf's */
} latest_ctx;

static bool latest_one(const char *key, const char *value, void *ctx)
{
	latest_ctx *c = ctx;
	rommsave_event e;
	const char *slash, *tab;
	int i;

	memset(&e, 0, sizeof e);
	key += strlen(K_DONE);
	if (!(slash = strchr(key, '/')) || (size_t)(slash - key) >= sizeof e.tag) return true;
	memcpy(e.tag, key, (size_t)(slash - key));
	snprintf(e.file, sizeof e.file, "%s", slash + 1);
	e.when = (time_t)strtoll(value, NULL, 10);
	e.warn = (tab = strchr(value, '\t')) && tab[1] == 'w';
	if (c->tag) {
		c->n += !strcmp(c->tag, e.tag) && !e.warn;
		return true;
	}
	/* Newest first: put in its place, the oldest falling off the end */
	if (c->n < c->max) c->n++;
	else if (e.when <= c->out[c->max - 1].when) return true;
	for (i = c->n - 1; i > 0 && c->out[i - 1].when < e.when; i--) c->out[i] = c->out[i - 1];
	c->out[i] = e;
	return true;
}

bool rommsave_last_of(const char *tag, const char *file, rommsave_event *out)
{
	char k[16 + 8 + ROMM_FILE_MAX], v[32];
	const char *tab;

	snprintf(k, sizeof k, K_DONE "%s/%s", tag, file);
	db_get_str(db_dev(), k, v, sizeof v, "");
	if (!v[0]) return false;
	memset(out, 0, sizeof *out);
	snprintf(out->tag, sizeof out->tag, "%s", tag);
	snprintf(out->file, sizeof out->file, "%s", file);
	out->when = (time_t)strtoll(v, NULL, 10);
	out->warn = (tab = strchr(v, '\t')) && tab[1] == 'w';
	return true;
}

int rommsave_latest(rommsave_event *out, int max)
{
	latest_ctx c = { out, max, 0, NULL };

	if (max <= 0) return 0;
	db_each_prefix(db_dev(), K_DONE, latest_one, &c);
	return c.n;
}

int rommsave_synced(const char *tag)
{
	latest_ctx c = { NULL, 0, 0, tag };

	db_each_prefix(db_dev(), K_DONE, latest_one, &c);
	return c.n;
}

static bool count_one(const char *key, const char *value, void *ctx)
{
	(void)key; (void)value;
	(*(int *)ctx)++;
	return true;
}

int rommsave_waiting(void)
{
	int n = 0;

	db_each_prefix(db_dev(), K_WAIT, count_one, &n);
	return n;
}

time_t rommsave_last_sync(void)
{
	return (time_t)db_get_int(db_dev(), K_LAST, 0);
}

rommsave_result rommsave_pull(const char *tag, const char *core, const char *file,
                              const char *saves_dir)
{
	rommsave_result r;
	game g;

	if (!game_of(&g, tag, core, file, saves_dir)) return ROMMSAVE_NONE;
	/* Save Sync's Before a Game: Don't Ask RomM. The card's save, as it
	 * is; it goes up after the game as After a Game says. */
	if (!rommopt_pull_saves()) return ROMMSAVE_NONE;
	if (!net_online()) {
		fprintf(stderr, "romm: no network: %s starts on the card's save\n", g.name);
		r = ROMMSAVE_OFFLINE;
	} else if (!rommopt_saves_now()) {
		/* A phone's data, which Save Sync keeps saves off: as with no
		 * network, it waits for another way out */
		fprintf(stderr, "romm: on a phone's data: %s starts on the card's save\n", g.name);
		r = ROMMSAVE_OFFLINE;
	} else {
		r = sync_one(&g, saves_dir, ROMMSAVE_PULL_S);
	}
	/* Out of reach: it plays on the card's save, which goes up later. A
	 * refusal is not waited on (it would be refused again), and a conflict
	 * is asked about before the game starts. */
	if (r == ROMMSAVE_OFFLINE) mark_waiting(tag, core, file, saves_dir);
	else if (r != ROMMSAVE_CONFLICT && r != ROMMSAVE_FAILED) synced(tag, file, g.srm);
	return r;
}

rommsave_result rommsave_resolve(const char *tag, const char *core, const char *file,
                                 const char *saves_dir, bool keep_server)
{
	rommsave_result fail, res;
	long save_id = 0, session = 0;
	game g;

	if (!game_of(&g, tag, core, file, saves_dir)) return ROMMSAVE_NONE;
	/* Asked again for the session and the server's save id, then the one
	 * the player picked done in it */
	negotiate(&g, ROMMSAVE_PULL_S, &save_id, &session, &fail);
	if (fail != ROMMSAVE_NONE) return fail;
	res = keep_server ? fetch(&g, save_id, session, saves_dir, ROMMSAVE_PULL_S)
	                  : send(&g, session, true, ROMMSAVE_PULL_S);
	complete(session, res == ROMMSAVE_FETCHED || res == ROMMSAVE_SENT, ROMMSAVE_PULL_S);
	if (res == ROMMSAVE_FETCHED || res == ROMMSAVE_SENT) synced(tag, file, g.srm);
	return res;
}

/* ---- after the game, behind the shelf ------------------------------------------- */

static pthread_t  g_push_th;
static bool       g_push_on;
static atomic_int g_push_res;      /* -1 running, else a rommsave_result */
static bool       g_push_joined;   /* rommsave_push_wait joined it already */
static game       g_push;
static char       g_push_dir[512], g_push_file[ROMM_FILE_MAX];

static void *push_main(void *arg)
{
	(void)arg;
	atomic_store(&g_push_res, (int)sync_one(&g_push, g_push_dir, ROMMSAVE_PUSH_S));
	return NULL;
}

bool rommsave_push_start(const char *tag, const char *core, const char *file,
                         const char *saves_dir)
{
	if (g_push_on) {
		if (atomic_load(&g_push_res) < 0) return false;
		rommsave_push_poll();   /* the last one settled first */
	}
	/* Save Sync's After a Game: Don't Send. Left on the card, not marked. */
	if (!rommopt_push_saves()) return false;
	if (!game_of(&g_push, tag, core, file, saves_dir) || !g_push.have) return false;
	if (save_matches(tag, file, g_push.mtime, g_push.bytes)) return false;
	if (!net_online() || !rommopt_saves_now()) {
		mark_waiting(tag, core, file, saves_dir);
		return false;
	}
	snprintf(g_push_dir, sizeof g_push_dir, "%s", saves_dir);
	snprintf(g_push_file, sizeof g_push_file, "%s", file);
	atomic_store(&g_push_res, -1);
	if (pthread_create(&g_push_th, NULL, push_main, NULL) != 0) {
		atomic_store(&g_push_res, ROMMSAVE_FAILED);
		return false;
	}
	g_push_on = true;
	return true;
}

rommsave_result rommsave_push_poll(void)
{
	int r;

	if (!g_push_on) return ROMMSAVE_NONE;
	r = atomic_load(&g_push_res);
	if (r < 0) return ROMMSAVE_NONE;
	if (!g_push_joined) pthread_join(g_push_th, NULL);
	g_push_joined = false;
	g_push_on = false;
	/* Settled here, on the screens' thread: sent (or nothing to send), or
	 * kept to send when RomM answers again. A refusal would be refused
	 * again, and a conflict is asked about as the game next starts: neither
	 * waits to be sent. */
	if (r == ROMMSAVE_OFFLINE) {
		mark_waiting(g_push.tag, g_push.core, g_push_file, g_push_dir);
	} else if (r == ROMMSAVE_FAILED || r == ROMMSAVE_CONFLICT) {
		char k[16 + 8 + ROMM_FILE_MAX];

		wait_key(g_push.tag, g_push_file, k, sizeof k);
		db_del(db_dev(), k);
		fprintf(stderr, "romm: %s's save not sent: %s\n", g_push_file,
		        r == ROMMSAVE_CONFLICT ? "it changed on RomM too, asked at its next start" : "refused");
	} else {
		synced(g_push.tag, g_push_file, g_push.srm);
	}
	return (rommsave_result)r;
}

bool rommsave_pushing(void) { return g_push_on; }

static time_t g_fresh_floor;

void rommsave_clear_fresh(void)
{
	g_fresh_floor = time(NULL);
}

bool rommsave_is_fresh(const char *tag, const char *file, time_t now)
{
	rommsave_event ev;
	char k[16 + 8 + ROMM_FILE_MAX], v[16];

	if (!tag || !file) return false;
	/* A background push for this game must finish before launch */
	if (g_push_on && !strcmp(g_push.tag, tag) && !strcmp(g_push_file, file)) return false;
	wait_key(tag, file, k, sizeof k);
	db_get_str(db_dev(), k, v, sizeof v, "");
	if (v[0]) return false;
	if (!rommsave_last_of(tag, file, &ev) || ev.warn) return false;
	return ev.when > g_fresh_floor && now >= ev.when && (now - ev.when) < ROMM_SYNC_FRESH_S;
}

void rommsave_push_wait(void)
{
	if (!g_push_on) return;
	/* The thread's end, waited for: each of its requests has its own
	 * ROMMSAVE_PUSH_S. Then settled as any other end. */
	pthread_join(g_push_th, NULL);
	g_push_joined = true;
	rommsave_push_poll();
}
/* The first waiting save, started; false with none, or one already going */
typedef struct { char key[16 + 8 + ROMM_FILE_MAX], val[600]; bool got; } first_wait;

static bool take_first(const char *key, const char *value, void *ctx)
{
	first_wait *w = ctx;

	snprintf(w->key, sizeof w->key, "%s", key);
	snprintf(w->val, sizeof w->val, "%s", value);
	w->got = true;
	return false;
}

bool rommsave_push_waiting(void)
{
	first_wait w = { .got = false };
	char tag[8], *slash, *tab;
	const char *tf;

	/* Those that wait go when After a Game is Send It again, and not over
	 * a phone's data that Save Sync keeps saves off */
	if (g_push_on || !net_online() || !rommopt_push_saves() || !rommopt_saves_now()) return false;
	db_each_prefix(db_dev(), K_WAIT, take_first, &w);
	if (!w.got) return false;
	tf = w.key + strlen(K_WAIT);
	if (!(slash = strchr(tf, '/')) || slash - tf >= (long)sizeof tag || !(tab = strchr(w.val, '\t'))) {
		db_del(db_dev(), w.key);   /* not one of ours as written */
		return false;
	}
	snprintf(tag, sizeof tag, "%.*s", (int)(slash - tf), tf);
	*tab = '\0';
	if (!rommsave_push_start(tag, w.val, slash + 1, tab + 1)) {
		/* Its game or its save is gone: nothing to send */
		if (net_online()) db_del(db_dev(), w.key);
		return false;
	}
	return true;
}
