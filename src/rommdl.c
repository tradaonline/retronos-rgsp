/* SPDX-License-Identifier: GPL-3.0-only */
/* See rommdl.h. The lane is src/dlq.h's, the request net.c's. */
#include "rommdl.h"

#include "artscrape.h"
#include "artshrink.h"
#include "db.h"
#include "net.h"
#include "rommcat.h"

#include <SDL_image.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

extern const char *P_USERDATA;

/* How long one file may take, whole: a ceiling, so a server that stops
 * sending frees the lane rather than holding it for ever. curl needs one
 * (max-time), and a PlayStation disc is 700 MB: five minutes, and a second
 * for every 64 KB, which a link that is moving at all keeps under. */
#define ROMMDL_BASE_S    300
#define ROMMDL_PER_S     (64 * 1024)

static rommdl_item g_q[ROMMDL_MAX];
static int  g_n;
static int  g_cur = -1;
static bool g_shelf_due;
static unsigned g_done_gen;

/* Optional metadata + box-art fetch after a ROM lands: GET /api/roms/{id}
 * fills missing library.db metadata and refreshes cover paths, then box art
 * prefers path_cover_large with fallback to cached/remote path_cover_small.
 * Never overwrites existing box art or scraped metadata. */
#define ROMM_META_MAX (512 * 1024)
enum { COV_IDLE = 0, COV_FETCH_META, COV_FETCH_LARGE, COV_FETCH_SMALL, COV_CONVERT };
static struct {
	int state;
	int step;                    /* 0 try large, 1 try small, 2 exhausted */
	bool from_large;
	bool unlink_src;
	bool want_meta;
	bool want_cover;
	long rom;
	char folder[128];
	char file[ROMM_FILE_MAX];
	char large[ROMM_URL_MAX];
	char small[ROMM_URL_MAX];
	char media_dir[600];
	char dest[800];
	char tmp[820];
	char meta_tmp[128];
	char src[820];
	pthread_t thr;
	_Atomic int conv_done;       /* 0 running, 1 ok, -1 failed */
} g_cov;

static bool meta_needed(const char *folder, const char *file)
{
	game_meta have;

	if (!db_lib() || !folder || !folder[0] || !file || !file[0]) return false;
	if (!db_game_get(db_lib(), folder, file, &have)) return true;
	return !have.title[0] || !have.synopsis[0] || !have.year[0] ||
	       !have.developer[0] || !have.publisher[0] || !have.genres[0];
}

static bool meta_merge_field(char *dst, size_t n, const char *src)
{
	if (dst[0] || !src || !src[0]) return false;
	snprintf(dst, n, "%s", src);
	return true;
}

static bool meta_apply(const char *folder, const char *file, const game_meta *got)
{
	game_meta have;
	bool changed = false;

	if (!db_lib() || !folder || !folder[0] || !file || !file[0] || !got) return false;
	if (!db_game_get(db_lib(), folder, file, &have)) {
		if (!got->title[0] && !got->synopsis[0] && !got->year[0] &&
		    !got->developer[0] && !got->publisher[0] && !got->genres[0] &&
		    !got->players[0] && !got->esrb[0] && !got->note[0])
			return false;
		return db_game_set(db_lib(), folder, file, got);
	}
	changed |= meta_merge_field(have.year, sizeof have.year, got->year);
	changed |= meta_merge_field(have.publisher, sizeof have.publisher, got->publisher);
	changed |= meta_merge_field(have.developer, sizeof have.developer, got->developer);
	changed |= meta_merge_field(have.players, sizeof have.players, got->players);
	changed |= meta_merge_field(have.genres, sizeof have.genres, got->genres);
	changed |= meta_merge_field(have.esrb, sizeof have.esrb, got->esrb);
	changed |= meta_merge_field(have.note, sizeof have.note, got->note);
	changed |= meta_merge_field(have.synopsis, sizeof have.synopsis, got->synopsis);
	if (changed) {
		have.title[0] = '\0';   /* keep existing title and renamed flag */
		db_game_set(db_lib(), folder, file, &have);
	}
	if (got->title[0] && db_game_title_fill(db_lib(), folder, file, got->title, false))
		changed = true;
	return changed;
}

static char *read_meta_file(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	struct stat st;
	char *buf;

	*len = 0;
	if (!f) return NULL;
	if (fstat(fileno(f), &st) != 0 || st.st_size <= 0 || st.st_size > ROMM_META_MAX ||
	    !(buf = malloc((size_t)st.st_size + 1))) {
		fclose(f);
		return NULL;
	}
	*len = fread(buf, 1, (size_t)st.st_size, f);
	fclose(f);
	buf[*len] = '\0';
	return buf;
}

static void *cover_conv_main(void *arg)
{
	SDL_Surface *s = IMG_Load(g_cov.src);
	char part[830];
	bool ok = false;

	(void)arg;
	if (s) {
		if (snprintf(part, sizeof part, "%s.part", g_cov.dest) < (int)sizeof part) {
			ok = IMG_SavePNG(s, part) == 0 && rename(part, g_cov.dest) == 0;
			if (!ok) unlink(part);
		}
		SDL_FreeSurface(s);
	}
	if (g_cov.unlink_src) unlink(g_cov.src);
	atomic_store(&g_cov.conv_done, ok ? 1 : -1);
	return NULL;
}

static bool cover_start_conv(const char *src, bool unlink_src, bool from_large)
{
	if (snprintf(g_cov.src, sizeof g_cov.src, "%s", src) >= (int)sizeof g_cov.src)
		return false;
	g_cov.unlink_src = unlink_src;
	g_cov.from_large = from_large;
	atomic_store(&g_cov.conv_done, 0);
	if (pthread_create(&g_cov.thr, NULL, cover_conv_main, NULL) != 0)
		return false;
	g_cov.state = COV_CONVERT;
	return true;
}

static bool cover_advance(void)
{
	char url[ROMM_URL_MAX * 3], hdr[ROMM_TOKEN_MAX + 32], cache[600];
	struct stat st;

	if (!g_cov.want_cover) {
		g_cov.state = COV_IDLE;
		return false;
	}
	while (g_cov.step < 2) {
		int cur = g_cov.step++;

		if (cur == 0) {
			if (!g_cov.large[0] || !net_online() || !romm_paired()) continue;
			if (!romm_cover_url(romm_server(), g_cov.large, url, sizeof url) ||
			    !romm_auth_header(hdr, sizeof hdr))
				continue;
			{
				bool ok = net_get_async_hdr(url, g_cov.tmp, ROMM_TIMEOUT_S, hdr);

				memset(hdr, 0, sizeof hdr);
				if (ok) {
					g_cov.state = COV_FETCH_LARGE;
					return true;
				}
			}
		} else {
			if (snprintf(cache, sizeof cache, "%s/romm/covers/%ld", P_USERDATA, g_cov.rom) < (int)sizeof cache &&
			    stat(cache, &st) == 0 && st.st_size > 0) {
				if (cover_start_conv(cache, false, false)) return true;
			}
			if (!g_cov.small[0] || !net_online() || !romm_paired()) continue;
			if (!romm_cover_url(romm_server(), g_cov.small, url, sizeof url) ||
			    !romm_auth_header(hdr, sizeof hdr))
				continue;
			{
				bool ok = net_get_async_hdr(url, g_cov.tmp, ROMM_TIMEOUT_S, hdr);

				memset(hdr, 0, sizeof hdr);
				if (ok) {
					g_cov.state = COV_FETCH_SMALL;
					return true;
				}
			}
		}
	}
	g_cov.state = COV_IDLE;
	return false;
}

static bool cover_begin(const rommdl_item *it)
{
	char stem[ROMM_FILE_MAX], *dot;
	char url[ROMM_URL_MAX + 64], hdr[ROMM_TOKEN_MAX + 32];
	struct stat st;
	bool want_cover = false, want_meta = false;

	if (g_cov.state != COV_IDLE) return false;
	snprintf(stem, sizeof stem, "%s", it->file);
	dot = strrchr(stem, '.');
	if (dot && dot != stem) *dot = '\0';
	if ((it->cover_large[0] || it->cover_small[0] || it->folder[0]) &&
	    snprintf(g_cov.media_dir, sizeof g_cov.media_dir, "%s/.media", it->dir) < (int)sizeof g_cov.media_dir &&
	    snprintf(g_cov.dest, sizeof g_cov.dest, "%s/%s.png", g_cov.media_dir, stem) < (int)sizeof g_cov.dest &&
	    snprintf(g_cov.tmp, sizeof g_cov.tmp, "%s/%s.romm.tmp", g_cov.media_dir, stem) < (int)sizeof g_cov.tmp &&
	    !art_is_cover(g_cov.dest)) {
		if (mkdir(g_cov.media_dir, 0755) == 0 || stat(g_cov.media_dir, &st) == 0)
			want_cover = true;
	}
	want_meta = it->folder[0] && meta_needed(it->folder, it->file);
	if (!want_cover && !want_meta) return false;

	g_cov.rom = it->rom;
	g_cov.want_cover = want_cover;
	g_cov.want_meta = want_meta;
	snprintf(g_cov.folder, sizeof g_cov.folder, "%s", it->folder);
	snprintf(g_cov.file, sizeof g_cov.file, "%s", it->file);
	snprintf(g_cov.large, sizeof g_cov.large, "%s", it->cover_large);
	snprintf(g_cov.small, sizeof g_cov.small, "%s", it->cover_small);
	g_cov.step = 0;

	/* Fetch /api/roms/{id} first so metadata is complete and cover URLs are fresh */
	if (it->rom > 0 && net_online() && romm_paired() &&
	    snprintf(g_cov.meta_tmp, sizeof g_cov.meta_tmp, "/tmp/zyperos-romm-meta-%ld.json", (long)getpid()) < (int)sizeof g_cov.meta_tmp &&
	    romm_rom_url(romm_server(), it->rom, url, sizeof url) &&
	    romm_auth_header(hdr, sizeof hdr)) {
		bool ok = net_get_async_hdr(url, g_cov.meta_tmp, ROMM_TIMEOUT_S, hdr);

		memset(hdr, 0, sizeof hdr);
		if (ok) {
			g_cov.state = COV_FETCH_META;
			return true;
		}
	}
	return cover_advance();
}

static bool cover_step(void)
{
	if (g_cov.state == COV_IDLE) return false;
	if (g_cov.state == COV_FETCH_META) {
		int r = net_async_poll();

		if (r == 0) return true;
		if (r == 1) {
			size_t len = 0;
			char *json = read_meta_file(g_cov.meta_tmp, &len);

			unlink(g_cov.meta_tmp);
			if (json) {
				game_meta meta;
				char cl[ROMM_URL_MAX], cs[ROMM_URL_MAX];

				romm_read_meta(json, len, &meta, cl, sizeof cl, cs, sizeof cs);
				free(json);
				if (cl[0]) snprintf(g_cov.large, sizeof g_cov.large, "%s", cl);
				if (cs[0]) snprintf(g_cov.small, sizeof g_cov.small, "%s", cs);
				if (g_cov.want_meta && meta_apply(g_cov.folder, g_cov.file, &meta)) {
					g_shelf_due = true;
					fprintf(stderr, "romm: meta saved -> %s/%s (%s)\n",
					        g_cov.folder, g_cov.file, meta.title);
				}
			}
		} else {
			unlink(g_cov.meta_tmp);
			fprintf(stderr, "romm: meta not fetched for rom %ld (HTTP %d, curl %d)\n",
			        g_cov.rom, net_async_http(), net_async_exit());
		}
		return cover_advance();
	}
	if (g_cov.state == COV_FETCH_LARGE || g_cov.state == COV_FETCH_SMALL) {
		int r = net_async_poll();
		bool from_large = g_cov.state == COV_FETCH_LARGE;

		if (r == 0) return true;
		if (r == 1) {
			if (cover_start_conv(g_cov.tmp, true, from_large)) return true;
			unlink(g_cov.tmp);
		}
		if (!from_large) {
			fprintf(stderr, "romm: cover not fetched for %s (HTTP %d, curl %d)\n",
			        g_cov.dest, net_async_http(), net_async_exit());
			g_cov.state = COV_IDLE;
			return false;
		}
		return cover_advance();
	}
	if (g_cov.state == COV_CONVERT) {
		int done = atomic_load(&g_cov.conv_done);

		if (done == 0) return true;
		pthread_join(g_cov.thr, NULL);
		if (done == 1) {
			art_shrink(g_cov.dest);
			g_shelf_due = true;
			fprintf(stderr, "romm: cover saved (%s) -> %s\n",
			        g_cov.from_large ? "large" : "small", g_cov.dest);
			g_cov.state = COV_IDLE;
			return false;
		}
		if (g_cov.from_large) return cover_advance();
		fprintf(stderr, "romm: cover invalid for %s\n", g_cov.dest);
		g_cov.state = COV_IDLE;
		return false;
	}
	return false;
}

static void cover_abort(void)
{
	if (g_cov.state == COV_FETCH_META) {
		net_async_abort();
		unlink(g_cov.meta_tmp);
	} else if (g_cov.state == COV_FETCH_LARGE || g_cov.state == COV_FETCH_SMALL) {
		net_async_abort();
		unlink(g_cov.tmp);
	} else if (g_cov.state == COV_CONVERT) {
		pthread_join(g_cov.thr, NULL);
		if (atomic_load(&g_cov.conv_done) == 1) {
			art_shrink(g_cov.dest);
			g_shelf_due = true;
		}
	}
	g_cov.state = COV_IDLE;
}

static int lane_step(unsigned now_ms);
static void lane_done(dlq_end how);
static int lane_pct(void);

static dlq_lane_def ROMM_LANE = {
	.name = "romm", .slot = NET_SLOT_ROMM,
	.step = lane_step, .done = lane_done, .pct = lane_pct,
	.every_ms = 100,
};

static bool lane_begin(void) { return true; }

/* An item that is over: nothing more will come of it without asking */
static bool over(rommdl_state st)
{
	return st == ROMMDL_DONE || st == ROMMDL_HAD || st == ROMMDL_FAILED;
}

static void key_of(const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, "romm.rom.%s/%s", tag, file);
}

long rommdl_rom_of(const char *tag, const char *file)
{
	char k[16 + 8 + ROMM_FILE_MAX];
	long id;

	if (!tag || !file) return 0;
	key_of(tag, file, k, sizeof k);
	id = db_get_int(db_dev(), k, 0);
	if (id > 0) return id;
	if (!romm_paired()) return 0;
	if (!rommcat_when()) rommcat_load();
	id = rommcat_find_rom(tag, file);
	if (id > 0) {
		db_set_int(db_dev(), k, (int)id);
		fprintf(stderr, "romm: matched %s/%s -> rom %ld from catalog\n", tag, file, id);
	}
	return id;
}

bool rommdl_add(long rom, long file_id, const char *tag, const char *folder,
                const char *dir, const char *file, const char *title, long long bytes,
                const char *cover_large, const char *cover_small)
{
	rommdl_item *it;
	int i;

	if (!romm_paired() || !tag || !dir || !file || !*file || strchr(file, '/')) return false;
	for (i = 0; i < g_n; i++)
		if ((g_q[i].state == ROMMDL_QUEUED || g_q[i].state == ROMMDL_GOING ||
		     g_q[i].state == ROMMDL_WAIT_NET || g_q[i].state == ROMMDL_WAIT_SERVER) &&
		    !strcmp(g_q[i].dir, dir) && !strcmp(g_q[i].file, file))
			return false;
	if (g_n == ROMMDL_MAX) {
		/* Room made from the ones that are over, oldest first */
		int w = 0;

		for (i = 0; i < g_n; i++)
			if (!over(g_q[i].state)) {
				if (i == g_cur) g_cur = w;
				g_q[w++] = g_q[i];
			}
		g_n = w;
		if (g_n == ROMMDL_MAX) return false;
	}
	it = &g_q[g_n];
	memset(it, 0, sizeof *it);
	it->rom = rom;
	it->file_id = file_id;
	snprintf(it->tag, sizeof it->tag, "%s", tag);
	snprintf(it->folder, sizeof it->folder, "%s", folder ? folder : "");
	if (snprintf(it->dir, sizeof it->dir, "%s", dir) >= (int)sizeof it->dir) return false;
	snprintf(it->file, sizeof it->file, "%s", file);
	snprintf(it->title, sizeof it->title, "%s", title && *title ? title : file);
	snprintf(it->cover_large, sizeof it->cover_large, "%s", cover_large ? cover_large : "");
	snprintf(it->cover_small, sizeof it->cover_small, "%s", cover_small ? cover_small : "");
	it->bytes = bytes;
	it->state = ROMMDL_QUEUED;
	g_n++;
	if (!dlq_running(DLQ_ROMM)) dlq_start(DLQ_ROMM, &ROMM_LANE, lane_begin);
	return true;
}

static bool dest_of(const rommdl_item *it, char *out, size_t n)
{
	return snprintf(out, n, "%s/%s", it->dir, it->file) < (int)n;
}

/* Whether the card has room for `bytes` and the floor every lane keeps */
static bool room_for(const char *dir, long long bytes)
{
	struct statvfs v;

	if (statvfs(dir, &v) != 0) return false;
	return (unsigned long long)v.f_bavail * v.f_frsize >= (unsigned long long)bytes + DLQ_FLOOR;
}

static void fail(rommdl_item *it, int http, const char *why)
{
	it->state = ROMMDL_FAILED;
	it->http = http;
	fprintf(stderr, "romm: %s/%s not downloaded: %s (HTTP %d)\n", it->tag, it->file, why, http);
}

/* The next queued file started, or false when none is left */
static bool start_next(void)
{
	char url[ROMM_URL_MAX + 3 * ROMM_FILE_MAX + 64], dest[800], hdr[ROMM_TOKEN_MAX + 32];
	struct stat st;
	int i;

	for (i = 0; i < g_n; i++) {
		rommdl_item *it = &g_q[i];
		long long secs;
		bool ok;

		if (it->state != ROMMDL_QUEUED) continue;
		if (!dest_of(it, dest, sizeof dest)) { fail(it, 0, "path too long"); continue; }
		if (stat(dest, &st) == 0 && it->bytes > 0 && st.st_size == it->bytes) {
			char k[16 + 8 + ROMM_FILE_MAX];

			it->state = ROMMDL_HAD;
			g_done_gen++;
			key_of(it->tag, it->file, k, sizeof k);
			db_set_int(db_dev(), k, (int)it->rom);
			if (cover_begin(it)) return true;
			continue;
		}
		if (mkdir(it->dir, 0755) != 0 && stat(it->dir, &st) != 0) {
			fail(it, 0, "no folder");
			continue;
		}
		{
			/* A .part that is whole already (the network went as its
			 * last bytes came): it is the file */
			char part[810];

			snprintf(part, sizeof part, "%s.part", dest);
			if (it->bytes > 0 && stat(part, &st) == 0 && st.st_size == it->bytes &&
			    rename(part, dest) == 0) {
				char k[16 + 8 + ROMM_FILE_MAX];

				it->state = ROMMDL_DONE;
				g_done_gen++;
				key_of(it->tag, it->file, k, sizeof k);
				db_set_int(db_dev(), k, (int)it->rom);
				g_shelf_due = true;
				if (cover_begin(it)) return true;
				continue;
			}
		}
		if (!room_for(it->dir, it->bytes)) { fail(it, 0, "no room on the card"); continue; }
		/* No network: it waits for one, and so does everything after it */
		if (!net_online()) {
			it->state = ROMMDL_WAIT_NET;
			fprintf(stderr, "romm: %s/%s waits for the Wi-Fi\n", it->tag, it->file);
			return false;
		}
		if (!romm_content_url(romm_server(), it->rom, it->file, it->file_id, url, sizeof url) ||
		    !romm_auth_header(hdr, sizeof hdr)) {
			fail(it, 0, "no address");
			continue;
		}
		secs = ROMMDL_BASE_S + (it->bytes > 0 ? it->bytes / ROMMDL_PER_S : 0);
		ok = net_get_async_resume(url, dest, secs > 0x7fffffff ? 0x7fffffff : (int)secs, hdr);
		memset(hdr, 0, sizeof hdr);
		if (!ok) { fail(it, 0, "could not start"); continue; }
		it->state = ROMMDL_GOING;
		g_cur = i;
		fprintf(stderr, "romm: downloading %s/%s (%lld bytes)\n", it->tag, it->file, it->bytes);
		return true;
	}
	return false;
}

static int lane_step(unsigned now_ms)
{
	(void)now_ms;
	if (g_cov.state != COV_IDLE) {
		if (cover_step()) return 1;
		return start_next() ? 1 : 0;
	}
	if (g_cur < 0) return start_next() ? 1 : 0;
	{
		rommdl_item *it = &g_q[g_cur];
		int r = net_async_poll();

		if (r == 0) return 1;
		if (r == 1) {
			char k[16 + 8 + ROMM_FILE_MAX];

			it->state = ROMMDL_DONE;
			g_done_gen++;
			key_of(it->tag, it->file, k, sizeof k);
			if (!db_set_int(db_dev(), k, (int)it->rom))
				fprintf(stderr, "romm: %s came, and its RomM id was not kept\n", it->file);
			g_shelf_due = true;
			fprintf(stderr, "romm: %s/%s came in %d ms\n", it->tag, it->file, net_async_ms());
			if (cover_begin(it)) { g_cur = -1; return 1; }
		} else if (!net_async_http()) {
			/* Nothing answered: the Wi-Fi went, or RomM did not answer.
			 * The .part stays, and it waits, with what is behind it. */
			it->state = net_online() ? ROMMDL_WAIT_SERVER : ROMMDL_WAIT_NET;
			fprintf(stderr, "romm: %s/%s stopped (curl %d), waits for %s\n", it->tag, it->file,
			        net_async_exit(), it->state == ROMMDL_WAIT_NET ? "the Wi-Fi" : "Try Again");
			g_cur = -1;
			return 0;
		} else {
			/* RomM answered, and not with the file: what the .part holds
			 * is not gone on from (a server that would not give a Range
			 * answers whole, which curl refuses), so Try Again starts it
			 * over */
			char dest[800], part[810];

			if (dest_of(it, dest, sizeof dest)) {
				snprintf(part, sizeof part, "%s.part", dest);
				unlink(part);
			}
			fail(it, net_async_http(), net_async_http() == 401 ? "the pairing was taken back"
			                           : "the download failed");
		}
		g_cur = -1;
		return start_next() ? 1 : 0;
	}
}

static void lane_done(dlq_end how)
{
	int i;

	if (how == DLQ_ENDED) return;
	cover_abort();
	/* Stopped, or the card is full: what was going is dropped (its .part
	 * with it), and what waited stays queued for the next start */
	net_async_abort();
	if (g_cur >= 0) {
		g_q[g_cur].state = how == DLQ_FULL ? ROMMDL_FAILED : ROMMDL_QUEUED;
		g_cur = -1;
	}
	for (i = 0; i < g_n; i++)
		if (how == DLQ_FULL && g_q[i].state == ROMMDL_QUEUED) g_q[i].state = ROMMDL_FAILED;
}

int rommdl_going_pct(void)
{
	char dest[800], part[810];
	struct stat st;
	const rommdl_item *it;

	if (g_cur < 0) return 0;
	it = &g_q[g_cur];
	if (it->bytes <= 0 || !dest_of(it, dest, sizeof dest)) return 0;
	snprintf(part, sizeof part, "%s.part", dest);
	if (stat(part, &st) != 0) return 0;
	return st.st_size >= it->bytes ? 100 : (int)(st.st_size * 100 / it->bytes);
}

/* The queue's whole, by bytes: what came, and the one going's share */
static int lane_pct(void)
{
	long long all = 0, came = 0;
	int i;

	for (i = 0; i < g_n; i++) {
		if (g_q[i].state == ROMMDL_FAILED || g_q[i].state == ROMMDL_HAD) continue;
		all += g_q[i].bytes;
		if (g_q[i].state == ROMMDL_DONE) came += g_q[i].bytes;
		else if (i == g_cur) came += g_q[i].bytes * rommdl_going_pct() / 100;
	}
	return all > 0 ? (int)(came * 100 / all) : 0;
}

const rommdl_item *rommdl_items(int *n)
{
	if (n) *n = g_n;
	return g_q;
}

void rommdl_clear_done(void)
{
	int i, w = 0;

	for (i = 0; i < g_n; i++) {
		if (!over(g_q[i].state)) {
			if (i == g_cur) g_cur = w;
			g_q[w++] = g_q[i];
		}
	}
	g_n = w;
}

void rommdl_remove(int at)
{
	char dest[800], part[810];
	int i;

	if (at < 0 || at >= g_n) return;
	/* What it got so far goes with it: a removed game leaves nothing */
	if (at == g_cur) {
		net_async_abort();
		g_cur = -1;
	}
	if (!over(g_q[at].state) && dest_of(&g_q[at], dest, sizeof dest)) {
		snprintf(part, sizeof part, "%s.part", dest);
		if (unlink(part) != 0 && errno != ENOENT)
			fprintf(stderr, "romm: %s not removed: %s\n", part, strerror(errno));
	}
	for (i = at; i + 1 < g_n; i++) g_q[i] = g_q[i + 1];
	g_n--;
	if (g_cur > at) g_cur--;
}

int rommdl_waiting(bool net)
{
	int i, n = 0;

	for (i = 0; i < g_n; i++)
		n += g_q[i].state == (net ? ROMMDL_WAIT_NET : ROMMDL_WAIT_SERVER);
	return n;
}

void rommdl_retry(bool failed)
{
	int i, n = 0;

	for (i = 0; i < g_n; i++)
		if (g_q[i].state == ROMMDL_WAIT_NET || g_q[i].state == ROMMDL_WAIT_SERVER ||
		    (failed && g_q[i].state == ROMMDL_FAILED && g_q[i].http != 401)) {
			g_q[i].state = ROMMDL_QUEUED;
			g_q[i].http = 0;
			n++;
		}
	if (n && !dlq_running(DLQ_ROMM)) dlq_start(DLQ_ROMM, &ROMM_LANE, lane_begin);
}

bool rommdl_shelf_due(bool take)
{
	bool due = g_shelf_due;

	if (take) g_shelf_due = false;
	return due;
}

unsigned rommdl_done_gen(void)
{
	return g_done_gen;
}
