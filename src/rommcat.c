/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM's catalog on the card (rommcat.h) */
#include "rommcat.h"

#include "net.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Games a page: RomM's pages go to 1000, and a game without its providers'
 * metadata is a KB or two, so a page is well under a MB and comes in one
 * request's ten seconds on a slow line */
#ifndef ROMMCAT_PAGE
#define ROMMCAT_PAGE 250
#endif
#define HEAD "#rommcat 4"
/* Older catalog formats read as they are so an offline library stays intact. */
#define HEAD_3 "#rommcat 3"
#define HEAD_2 "#rommcat 2"
/* Games with RetroAchievements progress kept: RetroAchievements has fewer
 * than 10 000 games with achievements in all */
#define ROMMCAT_RA_MAX 4096

/* The device's own folder (src/platform.h, which brings SDL with it: this
 * file is pure but for its thread, and tools/romm-check.c builds it bare) */
extern const char *P_USERDATA;

static romm_platform g_plat[ROMMCAT_PLATFORMS];
static int           g_nplat;
static rommcat_rom  *g_rom;
static int           g_nrom;
static char         *g_text;
static time_t        g_when;
static unsigned      g_gen;
static char          g_user[64], g_version[32];
static long          g_user_id;
static char          g_ra_user[64];
static romm_ra_game *g_ra;
static int           g_nra;

/* ---- the file -------------------------------------------------------------- */

static void dir_of(char *out, size_t n)
{
	snprintf(out, n, "%s/romm", P_USERDATA);
}

static void path_of(char *out, size_t n, const char *suffix)
{
	snprintf(out, n, "%s/romm/catalog.tsv%s", P_USERDATA, suffix);
}

/* A field as one line's field: no tab, no line end */
static void put(FILE *f, const char *s)
{
	for (; s && *s; s++) fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f);
}

void rommcat_write_head(FILE *f, time_t when, const char *server, const char *user,
                        const char *version)
{
	fprintf(f, HEAD "\t%lld\t", (long long)when);
	put(f, server);
	fputc('\t', f);
	put(f, user);
	fputc('\t', f);
	put(f, version);
	fputc('\n', f);
}

void rommcat_write_platform(FILE *f, const romm_platform *p)
{
	fprintf(f, "P\t%ld\t", p->id);
	put(f, p->slug);
	fputc('\t', f);
	put(f, p->fs_slug);
	fputc('\t', f);
	put(f, p->name);
	fprintf(f, "\t%d\n", p->roms);
}

void rommcat_write_rom(FILE *f, const romm_rom *r)
{
	fprintf(f, "R\t%ld\t%ld\t%lld\t%d\t%d\t", r->id, r->platform, r->bytes, r->multi ? 1 : 0,
	        r->year);
	put(f, r->region);
	fputc('\t', f);
	put(f, r->cover);
	fputc('\t', f);
	put(f, r->name);
	fputc('\t', f);
	put(f, r->file);
	fprintf(f, "\t%ld\t", r->ra_id > 0 ? r->ra_id : 0);
	put(f, r->cover_large);
	fputc('\n', f);
}

void rommcat_write_account(FILE *f, long user_id, const char *ra_user)
{
	fprintf(f, "U\t%ld\t", user_id);
	put(f, ra_user);
	fputc('\n', f);
}

void rommcat_write_ra(FILE *f, const romm_ra_game *g)
{
	fprintf(f, "A\t%ld\t%d\t%d\t%d\n", g->ra_id, g->got, g->got_hc, g->max);
}

static void forget_mem(void)
{
	g_gen++;
	free(g_rom);
	free(g_text);
	free(g_ra);
	g_rom = NULL;
	g_text = NULL;
	g_ra = NULL;
	g_nrom = g_nplat = g_nra = 0;
	g_when = 0;
	g_user_id = 0;
	g_user[0] = g_version[0] = g_ra_user[0] = '\0';
}

/* The line's fields, its tabs made ends: up to `max`, how many */
static int fields(char *line, char **f, int max)
{
	int n = 0;

	f[n++] = line;
	for (; *line && n < max; line++)
		if (*line == '\t') { *line = '\0'; f[n++] = line + 1; }
	return n;
}

bool rommcat_parse(char *text, size_t len, const char *server)
{
	char *p = text, *end = text + len, *nl, *f[12];
	int lines = 0, nr = 0, np = 0, na = 0;
	rommcat_rom *roms;
	romm_ra_game *ra;
	long long when;

	if (!text) return false;
	/* The header first: this server's, or nothing */
	if (len < sizeof HEAD ||
	    (strncmp(text, HEAD "\t", sizeof HEAD) &&
	     strncmp(text, HEAD_3 "\t", sizeof HEAD_3) &&
	     strncmp(text, HEAD_2 "\t", sizeof HEAD_2))) {
		free(text);
		return false;
	}
	for (nl = text; nl < end; nl++) lines += *nl == '\n';
	if (!(nl = memchr(p, '\n', len))) { free(text); return false; }
	*nl = '\0';
	if (fields(p, f, 5) != 5 || strcmp(f[2], server ? server : "")) { free(text); return false; }
	when = strtoll(f[1], NULL, 10);
	p = nl + 1;
	if (!(roms = calloc((size_t)(lines > 0 ? lines : 1), sizeof *roms))) { free(text); return false; }
	if (!(ra = calloc(ROMMCAT_RA_MAX, sizeof *ra))) { free(roms); free(text); return false; }

	forget_mem();
	snprintf(g_user, sizeof g_user, "%s", f[3]);
	snprintf(g_version, sizeof g_version, "%s", f[4]);
	while (p < end) {
		int n;

		if (!(nl = memchr(p, '\n', (size_t)(end - p)))) nl = end;
		*nl = '\0';
		n = fields(p, f, 12);
		if (p[0] == 'P' && n == 6 && np < ROMMCAT_PLATFORMS) {
			romm_platform *pl = &g_plat[np];

			memset(pl, 0, sizeof *pl);
			pl->id = strtol(f[1], NULL, 10);
			snprintf(pl->slug, sizeof pl->slug, "%s", f[2]);
			snprintf(pl->fs_slug, sizeof pl->fs_slug, "%s", f[3]);
			snprintf(pl->name, sizeof pl->name, "%s", f[4]);
			pl->roms = (int)strtol(f[5], NULL, 10);
			pl->tag = romm_tag_for(pl->slug, pl->fs_slug);
			np++;
		} else if (p[0] == 'R' && (n == 10 || n == 11 || n == 12) && f[9][0]) {
			rommcat_rom *r = &roms[nr++];

			r->id = strtol(f[1], NULL, 10);
			r->platform = strtol(f[2], NULL, 10);
			r->bytes = strtoll(f[3], NULL, 10);
			r->multi = f[4][0] == '1';
			r->year = (int)strtol(f[5], NULL, 10);
			r->region = f[6];
			r->cover = f[7];
			r->name = f[8];
			r->file = f[9];
			r->ra_id = n >= 11 ? strtol(f[10], NULL, 10) : 0;
			r->cover_large = n == 12 ? f[11] : "";
		} else if (p[0] == 'U' && n == 3) {
			g_user_id = strtol(f[1], NULL, 10);
			snprintf(g_ra_user, sizeof g_ra_user, "%s", f[2]);
		} else if (p[0] == 'A' && n == 5 && na < ROMMCAT_RA_MAX) {
			romm_ra_game *g = &ra[na++];

			g->ra_id = strtol(f[1], NULL, 10);
			g->got = (int)strtol(f[2], NULL, 10);
			g->got_hc = (int)strtol(f[3], NULL, 10);
			g->max = (int)strtol(f[4], NULL, 10);
		}
		p = nl + 1;
	}
	g_gen++;
	g_text = text;
	g_rom = roms;
	g_nrom = nr;
	g_ra = ra;
	g_nra = na;
	g_nplat = np;
	g_when = (time_t)when;
	return true;
}

static char *read_all(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	struct stat st;
	char *buf;

	*len = 0;
	if (!f) return NULL;
	if (fstat(fileno(f), &st) != 0 || st.st_size <= 0 || !(buf = malloc((size_t)st.st_size + 1))) {
		fclose(f);
		return NULL;
	}
	*len = fread(buf, 1, (size_t)st.st_size, f);
	fclose(f);
	buf[*len] = '\0';
	return buf;
}

bool rommcat_load(void)
{
	char path[600];
	size_t len;
	char *text;

	path_of(path, sizeof path, "");
	if (!romm_server()[0] || !(text = read_all(path, &len))) { forget_mem(); return false; }
	if (!rommcat_parse(text, len, romm_server())) { forget_mem(); return false; }
	return true;
}

time_t rommcat_when(void) { return g_when; }
const char *rommcat_user(void) { return g_user; }
const char *rommcat_version(void) { return g_version; }
unsigned rommcat_gen(void) { return g_gen; }
long rommcat_user_id(void) { return g_user_id; }
const char *rommcat_ra_user(void) { return g_ra_user; }

bool rommcat_ra_of(long ra_id, int *got, int *max)
{
	int i;

	if (ra_id <= 0) return false;
	for (i = 0; i < g_nra; i++)
		if (g_ra[i].ra_id == ra_id) {
			if (got) *got = g_ra[i].got;
			if (max) *max = g_ra[i].max;
			return true;
		}
	return false;
}

const romm_platform *rommcat_platforms(int *n)
{
	*n = g_nplat;
	return g_plat;
}

const rommcat_rom *rommcat_roms(int *n)
{
	*n = g_nrom;
	return g_rom;
}

const romm_platform *rommcat_platform(long id)
{
	int i;

	for (i = 0; i < g_nplat; i++) if (g_plat[i].id == id) return &g_plat[i];
	return NULL;
}

long rommcat_find_rom(const char *tag, const char *file)
{
	int i;

	if (!tag || !*tag || !file || !*file) return 0;
	for (i = 0; i < g_nrom; i++) {
		const romm_platform *p;

		if (!g_rom[i].file || strcmp(g_rom[i].file, file)) continue;
		p = rommcat_platform(g_rom[i].platform);
		if (p && p->tag && !strcmp(p->tag, tag)) return g_rom[i].id;
	}
	return 0;
}

void rommcat_drop(void)
{
	char path[600];

	forget_mem();
	path_of(path, sizeof path, "");
	unlink(path);
}

/* ---- bringing it up to date ------------------------------------------------- */

static pthread_t   g_th;
static bool        g_th_on;
static atomic_int  g_state;
static int         g_http, g_exit;
static char        g_base[ROMM_URL_MAX];
static char        g_hdr[ROMM_TOKEN_MAX + 32];

/* One request into a file, then read whole. NULL with g_http and g_exit
 * saying why. */
static char *fetch(const char *url, const char *to, size_t *len)
{
	net_call_req r = { .url = url, .header = g_hdr, .to = to, .timeout_s = ROMM_TIMEOUT_S,
	                   .curl_exit = &g_exit };
	char *text;

	if (net_call(&r, NULL, 0, &g_http) < 0) return NULL;
	text = read_all(to, len);
	unlink(to);
	return text;
}

static void *refresh_main(void *arg)
{
	char dir[512], url[ROMM_URL_MAX + 512], page[600], tmp[600], user[64] = "", version[32] = "";
	char ra_user[64] = "";
	romm_platform *plats = NULL;
	romm_rom *roms = NULL;
	romm_ra_game *ra = NULL;
	long user_id = 0;
	int nra = 0;
	FILE *out = NULL;
	char *text;
	size_t len;
	long offset = 0, total = 1;
	int np, i;
	bool ok = false;

	(void)arg;
	dir_of(dir, sizeof dir);
	if (mkdir(dir, 0700) != 0 && errno != EEXIST) goto done;
	snprintf(page, sizeof page, "%s/page.json", dir);
	path_of(tmp, sizeof tmp, ".new");

	/* Whose and which RomM, for the Downloads' panel and the account:
	 * part of the catalog, so what it says is as old as the list */
	snprintf(url, sizeof url, "%s/api/heartbeat", g_base);
	if (!(text = fetch(url, page, &len))) goto done;
	romm_read_version(text, len, version, sizeof version);
	free(text);
	snprintf(url, sizeof url, "%s/api/users/me", g_base);
	if (!(text = fetch(url, page, &len))) goto done;
	romm_read_user(text, len, user, sizeof user);
	/* RetroAchievements as RomM keeps it for the account: in the same
	 * answer, so no request more */
	if ((ra = calloc(ROMMCAT_RA_MAX, sizeof *ra)))
		nra = romm_read_ra(text, len, &user_id, ra_user, sizeof ra_user, ra, ROMMCAT_RA_MAX);
	free(text);
	if (!ra) goto done;

	snprintf(url, sizeof url, "%s/api/platforms", g_base);
	if (!(plats = calloc(ROMMCAT_PLATFORMS, sizeof *plats)) ||
	    !(roms = calloc(ROMMCAT_PAGE, sizeof *roms)))
		goto done;
	if (!(text = fetch(url, page, &len))) goto done;
	np = romm_read_platforms(text, len, plats, ROMMCAT_PLATFORMS);
	free(text);

	if (!(out = fopen(tmp, "w"))) goto done;
	rommcat_write_head(out, time(NULL), g_base, user, version);
	rommcat_write_account(out, user_id, ra_user);
	for (i = 0; i < nra; i++) rommcat_write_ra(out, &ra[i]);
	for (i = 0; i < np; i++) rommcat_write_platform(out, &plats[i]);
	while (offset < total) {
		int n;

		if (!romm_roms_url(g_base, 0, offset, ROMMCAT_PAGE, "", url, sizeof url)) goto done;
		/* Only what a row draws: no provider's own metadata, no index */
		if (strlen(url) + 64 >= sizeof url) goto done;
		strcat(url, "&with_provider_metadata=false&with_rom_id_index=false");
		if (!(text = fetch(url, page, &len))) goto done;
		n = romm_read_roms(text, len, roms, ROMMCAT_PAGE, &total);
		free(text);
		for (i = 0; i < n; i++) rommcat_write_rom(out, &roms[i]);
		/* A page with nothing in it ends it: RomM's count was stale */
		if (n == 0 && offset < total) break;
		offset += ROMMCAT_PAGE;
	}
	if (fflush(out) != 0 || fsync(fileno(out)) != 0) goto done;
	ok = true;
done:
	if (out && fclose(out) != 0) ok = false;
	free(plats);
	free(roms);
	free(ra);
	memset(g_hdr, 0, sizeof g_hdr);
	if (ok) {
		char path[600];

		path_of(path, sizeof path, "");
		ok = rename(tmp, path) == 0;
	}
	if (!ok) {
		unlink(tmp);
		if (!g_http && !g_exit) g_exit = 7;
		fprintf(stderr, "romm: the catalog was not brought up to date (curl %d, HTTP %d)\n",
		        g_exit, g_http);
	}
	atomic_store(&g_state, ok ? ROMMCAT_DONE : ROMMCAT_FAILED);
	return NULL;
}

bool rommcat_refresh(void)
{
	if (atomic_load(&g_state) == ROMMCAT_RUNNING) return true;
	if (g_th_on) { pthread_join(g_th, NULL); g_th_on = false; }
	if (!romm_paired() || !romm_auth_header(g_hdr, sizeof g_hdr)) return false;
	snprintf(g_base, sizeof g_base, "%s", romm_server());
	g_http = g_exit = 0;
	atomic_store(&g_state, ROMMCAT_RUNNING);
	if (pthread_create(&g_th, NULL, refresh_main, NULL) != 0) {
		memset(g_hdr, 0, sizeof g_hdr);
		atomic_store(&g_state, ROMMCAT_FAILED);
		return false;
	}
	g_th_on = true;
	return true;
}

rommcat_state rommcat_poll(void)
{
	rommcat_state st = (rommcat_state)atomic_load(&g_state);

	if (g_th_on && st != ROMMCAT_RUNNING) {
		pthread_join(g_th, NULL);
		g_th_on = false;
		/* The new file in memory, on the screens' thread */
		if (st == ROMMCAT_DONE) rommcat_load();
		atomic_store(&g_state, st);
	}
	return st;
}

romm_err rommcat_err(void) { return romm_err_of(g_exit, g_http); }
int      rommcat_http(void) { return g_http; }
