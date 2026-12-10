/* SPDX-License-Identifier: GPL-3.0-only */
/* See rommdl.h. The lane is src/dlq.h's, the request net.c's. */
#include "rommdl.h"

#include "db.h"
#include "net.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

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

static int lane_step(unsigned now_ms);
static void lane_done(dlq_end how);
static int lane_pct(void);

static dlq_lane_def ROMM_LANE = {
	.name = "romm", .slot = NET_SLOT_ROMM,
	.step = lane_step, .done = lane_done, .pct = lane_pct,
	.every_ms = 100,
};

static bool lane_begin(void) { return true; }

static void key_of(const char *tag, const char *file, char *out, size_t n)
{
	snprintf(out, n, "romm.rom.%s/%s", tag, file);
}

long rommdl_rom_of(const char *tag, const char *file)
{
	char k[16 + 8 + ROMM_FILE_MAX];

	if (!tag || !file) return 0;
	key_of(tag, file, k, sizeof k);
	return db_get_int(db_dev(), k, 0);
}

bool rommdl_add(long rom, long file_id, const char *tag, const char *dir,
                const char *file, const char *title, long long bytes)
{
	rommdl_item *it;
	int i;

	if (!romm_paired() || !tag || !dir || !file || !*file || strchr(file, '/')) return false;
	for (i = 0; i < g_n; i++)
		if ((g_q[i].state == ROMMDL_QUEUED || g_q[i].state == ROMMDL_GOING) &&
		    !strcmp(g_q[i].dir, dir) && !strcmp(g_q[i].file, file))
			return false;
	if (g_n == ROMMDL_MAX) {
		/* Room made from the ones that are over, oldest first */
		int w = 0;

		for (i = 0; i < g_n; i++)
			if (g_q[i].state == ROMMDL_QUEUED || g_q[i].state == ROMMDL_GOING) {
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
	if (snprintf(it->dir, sizeof it->dir, "%s", dir) >= (int)sizeof it->dir) return false;
	snprintf(it->file, sizeof it->file, "%s", file);
	snprintf(it->title, sizeof it->title, "%s", title && *title ? title : file);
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
			key_of(it->tag, it->file, k, sizeof k);
			db_set_int(db_dev(), k, (int)it->rom);
			continue;
		}
		if (mkdir(it->dir, 0755) != 0 && stat(it->dir, &st) != 0) {
			fail(it, 0, "no folder");
			continue;
		}
		if (!room_for(it->dir, it->bytes)) { fail(it, 0, "no room on the card"); continue; }
		if (!romm_content_url(romm_server(), it->rom, it->file, it->file_id, url, sizeof url) ||
		    !romm_auth_header(hdr, sizeof hdr)) {
			fail(it, 0, "no address");
			continue;
		}
		secs = ROMMDL_BASE_S + (it->bytes > 0 ? it->bytes / ROMMDL_PER_S : 0);
		ok = net_get_async_hdr(url, dest, secs > 0x7fffffff ? 0x7fffffff : (int)secs, hdr);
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
	if (g_cur < 0) return start_next() ? 1 : 0;
	{
		rommdl_item *it = &g_q[g_cur];
		int r = net_async_poll();

		if (r == 0) return 1;
		if (r == 1) {
			char k[16 + 8 + ROMM_FILE_MAX];

			it->state = ROMMDL_DONE;
			key_of(it->tag, it->file, k, sizeof k);
			if (!db_set_int(db_dev(), k, (int)it->rom))
				fprintf(stderr, "romm: %s came, and its RomM id was not kept\n", it->file);
			g_shelf_due = true;
			fprintf(stderr, "romm: %s/%s came in %d ms\n", it->tag, it->file, net_async_ms());
		} else {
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
		if (g_q[i].state == ROMMDL_QUEUED || g_q[i].state == ROMMDL_GOING) {
			if (i == g_cur) g_cur = w;
			g_q[w++] = g_q[i];
		}
	}
	g_n = w;
}

bool rommdl_shelf_due(bool take)
{
	bool due = g_shelf_due;

	if (take) g_shelf_due = false;
	return due;
}
