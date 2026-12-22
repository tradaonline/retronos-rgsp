/* SPDX-License-Identifier: GPL-3.0-only */
/* See romm.h. The requests are net.c's (net_call), the JSON rajson.c's. */
#include "romm.h"

#include "db.h"
#include "net.h"
#include "rajson.h"

#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#ifndef ZYPEROS_VERSION
#define ZYPEROS_VERSION "0.0"
#endif

#define K_URL    "romm.url"
#define K_TOKEN  "romm.token"    /* hidden by db_dump: see db.c's secret_key */
#define K_DEVICE "romm.device"
#define K_IDENT  "romm.ident"    /* this handheld's own name for itself */

/* How long one request may take: ten seconds, then the screen says RomM
 * did not answer (the owner's choice, 2026-12-10). romm.h has it. */

static char g_url[ROMM_URL_MAX];
static char g_token[ROMM_TOKEN_MAX];
static char g_device[ROMM_DEVICE_MAX];

/* ---- the account ---------------------------------------------------------- */

bool romm_url_clean(const char *in, char *out, size_t n)
{
	char buf[ROMM_URL_MAX];
	const char *b, *e, *host;
	size_t len, i;

	if (!out || n == 0) return false;
	out[0] = '\0';
	if (!in) return false;
	for (b = in; *b && isspace((unsigned char)*b); b++) ;
	for (e = b + strlen(b); e > b && isspace((unsigned char)e[-1]); e--) ;
	len = (size_t)(e - b);
	if (len == 0) return false;

	if (!strncasecmp(b, "https://", 8) || !strncasecmp(b, "http://", 7)) {
		if (len >= sizeof buf) return false;
		memcpy(buf, b, len);
		buf[len] = '\0';
	} else {
		if (strstr(b, "://") && (size_t)(strstr(b, "://") - b) < len) return false;
		if (len + 8 >= sizeof buf) return false;
		memcpy(buf, "https://", 8);
		memcpy(buf + 8, b, len);
		buf[len + 8] = '\0';
	}
	/* The scheme in lower case, as curl's proto list compares it */
	for (i = 0; buf[i] && buf[i] != ':'; i++) buf[i] = (char)tolower((unsigned char)buf[i]);

	for (i = 0; buf[i]; i++) {
		unsigned char c = (unsigned char)buf[i];
		if (c <= 0x20 || c >= 0x7f || c == '?' || c == '#' || c == '"' || c == '\\')
			return false;
	}
	host = strstr(buf, "://") + 3;
	if (!*host || *host == '/' || *host == ':') return false;
	{
		const char *slash = strchr(host, '/');
		const char *at = strchr(host, '@');
		if (at && (!slash || at < slash)) return false;   /* no user:password@ */
	}
	len = strlen(buf);
	if (len && buf[len - 1] == '/') buf[--len] = '\0';
	if (len + 1 > n) return false;
	memcpy(out, buf, len + 1);
	return true;
}

bool romm_load(void)
{
	char url[ROMM_URL_MAX];

	db_get_str(db_dev(), K_URL, url, sizeof url, "");
	if (url[0] && !romm_url_clean(url, g_url, sizeof g_url)) {
		fprintf(stderr, "romm: the stored address is not usable; ignoring it\n");
		g_url[0] = '\0';
	}
	db_get_str(db_dev(), K_TOKEN, g_token, sizeof g_token, "");
	db_get_str(db_dev(), K_DEVICE, g_device, sizeof g_device, "");
	if (!g_url[0]) g_token[0] = '\0';
	return romm_paired();
}

bool romm_paired(void) { return g_url[0] && g_token[0]; }
const char *romm_server(void) { return g_url; }
const char *romm_device(void) { return g_device; }
const char *romm_secret(void) { return g_token[0] ? g_token : NULL; }

bool romm_server_keep(const char *url)
{
	char clean[ROMM_URL_MAX];

	if (!romm_url_clean(url, clean, sizeof clean)) return false;
	/* Another server: this one's pairing means nothing there */
	if (strcmp(clean, g_url)) romm_forget();
	if (!db_set_str(db_dev(), K_URL, clean)) return false;
	snprintf(g_url, sizeof g_url, "%s", clean);
	return true;
}

/* A token is what RomM made it, and goes into a header: printable ASCII and
 * no white space, or it is not kept. */
static bool token_ok(const char *t)
{
	size_t n = 0;

	if (!t) return false;
	for (; *t; t++, n++)
		if ((unsigned char)*t <= 0x20 || (unsigned char)*t >= 0x7f) return false;
	return n >= 8 && n < ROMM_TOKEN_MAX;
}

bool romm_pair_keep(const char *token, const char *device)
{
	if (!g_url[0] || !token_ok(token)) return false;
	if (!db_set_str(db_dev(), K_TOKEN, token) ||
	    !db_set_str(db_dev(), K_DEVICE, device ? device : "")) {
		fprintf(stderr, "romm: could not keep the pairing\n");
		return false;
	}
	snprintf(g_token, sizeof g_token, "%s", token);
	snprintf(g_device, sizeof g_device, "%s", device ? device : "");
	return true;
}

void romm_forget(void)
{
	db_del(db_dev(), K_TOKEN);
	db_del(db_dev(), K_DEVICE);
	memset(g_token, 0, sizeof g_token);
	g_device[0] = '\0';
}

bool romm_auth_header(char *out, size_t n)
{
	if (!romm_paired()) return false;
	return snprintf(out, n, "Authorization: Bearer %s", g_token) < (int)n;
}

/* This handheld's own name for itself, made once and kept: RomM files the
 * pairing under it, so pairing again is the same device and not a new one. */
static void ident(char *out, size_t n)
{
	db_get_str(db_dev(), K_IDENT, out, n, "");
	if (out[0]) return;
	{
		unsigned char r[16];
		FILE *f = fopen("/dev/urandom", "rb");
		size_t got = f ? fread(r, 1, sizeof r, f) : 0;
		size_t i;

		if (f) fclose(f);
		if (got != sizeof r) {
			/* No randomness to be had: a name of the moment, unkept, so
			 * the next pairing tries again */
			snprintf(out, n, "retronos-%ld-%ld", (long)time(NULL), (long)getpid());
			return;
		}
		for (i = 0; i < sizeof r && 2 * i + 2 < n; i++)
			snprintf(out + 2 * i, 3, "%02x", r[i]);
	}
	db_set_str(db_dev(), K_IDENT, out);
}

/* ---- the replies ---------------------------------------------------------- */

static void str_of(jsv obj, const char *k, char *out, size_t n)
{
	jsv v;

	out[0] = '\0';
	if (js_member(obj, k, &v)) js_str(v, out, n);
}

static long long ll_of(jsv obj, const char *k)
{
	jsv v;
	char num[32];
	size_t len;

	if (!js_member(obj, k, &v)) return 0;
	len = (size_t)(v.e - v.b);
	if (len == 0 || len >= sizeof num) return 0;
	memcpy(num, v.b, len);
	num[len] = '\0';
	return strtoll(num, NULL, 10);   /* js_int is a long, and a DVD is past 2^31 */
}

int romm_read_platforms(const char *json, size_t len, romm_platform *out, int max)
{
	jsv root, it = { 0 }, e;
	int n = 0;

	if (!json || !out || max <= 0) return 0;
	root = js_root(json, len);
	while (n < max && js_next(root, &it, &e)) {
		romm_platform *p = &out[n];
		char custom[ROMM_NAME_MAX];
		jsv v;

		memset(p, 0, sizeof *p);
		if (!js_member(e, "id", &v)) continue;
		p->id = js_int(v);
		p->roms = js_member(e, "rom_count", &v) ? (int)js_int(v) : 0;
		if (p->roms <= 0) continue;                /* nothing to download */
		str_of(e, "slug", p->slug, sizeof p->slug);
		str_of(e, "fs_slug", p->fs_slug, sizeof p->fs_slug);
		str_of(e, "custom_name", custom, sizeof custom);
		if (custom[0]) snprintf(p->name, sizeof p->name, "%s", custom);
		else str_of(e, "name", p->name, sizeof p->name);
		if (!p->name[0]) snprintf(p->name, sizeof p->name, "%s", p->fs_slug);
		p->tag = romm_tag_for(p->slug, p->fs_slug);
		n++;
	}
	return n;
}

int romm_read_roms(const char *json, size_t len, romm_rom *out, int max, long *total)
{
	jsv root, items, it = { 0 }, e, v;
	int n = 0;

	if (total) *total = 0;
	if (!json || !out || max <= 0) return 0;
	root = js_root(json, len);
	if (!js_member(root, "items", &items)) return 0;
	if (total && js_member(root, "total", &v)) *total = js_int(v);
	while (n < max && js_next(items, &it, &e)) {
		romm_rom *r = &out[n];

		memset(r, 0, sizeof *r);
		if (!js_member(e, "id", &v)) continue;
		r->id = js_int(v);
		if (js_member(e, "platform_id", &v)) r->platform = js_int(v);
		str_of(e, "fs_name", r->file, sizeof r->file);
		/* A name with no path in it, or the game is not downloadable as
		 * one: a file's name never carries a folder */
		if (!r->file[0] || strchr(r->file, '/') || !strcmp(r->file, ".") ||
		    !strcmp(r->file, ".."))
			continue;
		str_of(e, "name", r->name, sizeof r->name);
		if (!r->name[0]) str_of(e, "fs_name_no_ext", r->name, sizeof r->name);
		if (!r->name[0]) snprintf(r->name, sizeof r->name, "%s", r->file);
		r->bytes = ll_of(e, "fs_size_bytes");
		r->multi = js_member(e, "has_multiple_files", &v) && js_is_true(v);
		str_of(e, "path_cover_small", r->cover, sizeof r->cover);
		str_of(e, "path_cover_large", r->cover_large, sizeof r->cover_large);
		r->ra_id = (long)ll_of(e, "ra_id");
		/* Its first region, as the file's tags say it ("USA", "Europe") */
		{
			jsv regions, rit = { 0 }, first;

			if (js_member(e, "regions", &regions) && js_next(regions, &rit, &first))
				js_str(first, r->region, sizeof r->region);
		}
		/* The year it came out: the merged metadata's first release, a
		 * Unix time in milliseconds */
		{
			jsv meta;
			long long ms;

			if (js_member(e, "metadatum", &meta) && (ms = ll_of(meta, "first_release_date")) > 0) {
				time_t t = (time_t)(ms / 1000);
				struct tm tm;

				if (gmtime_r(&t, &tm)) r->year = tm.tm_year + 1900;
			}
		}
		n++;
	}
	return n;
}

bool romm_read_version(const char *json, size_t len, char *out, size_t n)
{
	jsv root = js_root(json, len), sys;

	out[0] = '\0';
	if (js_member(root, "SYSTEM", &sys)) str_of(sys, "VERSION", out, n);
	return out[0] != '\0';
}

bool romm_read_user(const char *json, size_t len, char *out, size_t n)
{
	str_of(js_root(json, len), "username", out, n);
	return out[0] != '\0';
}

int romm_read_ra(const char *json, size_t len, long *user_id, char *ra_user, size_t n,
                 romm_ra_game *out, int max)
{
	jsv root = js_root(json, len), prog, res, it = { 0 }, e;
	int k = 0;

	if (user_id) *user_id = (long)ll_of(root, "id");
	if (ra_user && n) str_of(root, "ra_username", ra_user, n);
	if (!out || max <= 0) return 0;
	/* ra_progression is null for an account with no name linked */
	if (!js_member(root, "ra_progression", &prog) || !js_member(prog, "results", &res)) return 0;
	while (k < max && js_next(res, &it, &e)) {
		romm_ra_game *g = &out[k];

		g->ra_id = (long)ll_of(e, "rom_ra_id");
		g->max = (int)ll_of(e, "max_possible");
		g->got = (int)ll_of(e, "num_awarded");
		g->got_hc = (int)ll_of(e, "num_awarded_hardcore");
		/* A game with none to earn, or none RomM can tie to a game */
		if (g->ra_id <= 0 || g->max <= 0) continue;
		if (g->got < 0) g->got = 0;
		if (g->got > g->max) g->got = g->max;
		k++;
	}
	return k;
}

bool romm_ra_refresh_url(const char *base, long user_id, char *out, size_t n)
{
	int w;

	if (!base || !base[0] || user_id <= 0) return false;
	w = snprintf(out, n, "%s/api/users/%ld/ra/refresh", base, user_id);
	return w > 0 && (size_t)w < n;
}

static int year_of_ms(long long ms)
{
	time_t t;
	struct tm tm;

	if (ms <= 0) return 0;
	t = (time_t)(ms / 1000);
	if (!gmtime_r(&t, &tm)) return 0;
	return tm.tm_year + 1900;
}

static void join_arr(jsv obj, const char *k, char *out, size_t n)
{
	jsv arr, it = { 0 }, e;
	size_t used = 0;

	if (!out || !n) return;
	out[0] = '\0';
	if (!js_member(obj, k, &arr)) return;
	while (js_next(arr, &it, &e)) {
		char item[128];
		size_t len, fit;

		if (!js_str(e, item, sizeof item) || !item[0]) continue;
		if (used) {
			if (used + 2 >= n) break;
			out[used++] = ',';
			out[used++] = ' ';
		}
		if (used + 1 >= n) break;
		len = strlen(item);
		fit = n - 1 - used;
		if (len > fit) len = fit;
		memcpy(out + used, item, len);
		used += len;
		out[used] = '\0';
	}
}

static bool is_esrb(const char *s)
{
	static const char *const CODES[] = { "EC", "E", "E10+", "T", "M", "AO", "RP" };
	size_t i;

	for (i = 0; i < sizeof CODES / sizeof CODES[0]; i++)
		if (!strcmp(s, CODES[i])) return true;
	return false;
}

static bool cover_safe_char(unsigned char c)
{
	if (c <= 0x20 || c >= 0x7f) return false;
	return !strchr("<>\"{}|\\^`[]", c);
}

bool romm_cover_url(const char *base, const char *path, char *out, size_t n)
{
	static const char HEX[] = "0123456789ABCDEF";
	const char *prefix;
	size_t j = 0, i;

	if (!base || !base[0] || !path || !path[0] || !out || !n || strstr(path, ".."))
		return false;
	prefix = path[0] == '/' ? "" : "/assets/romm/resources/";
	i = (size_t)snprintf(out, n, "%s%s", base, prefix);
	if (i >= n) { out[0] = '\0'; return false; }
	j = i;
	/* RomM 5.5.2 appends raw spaces in ?ts=YYYY-MM-DD HH:MM:SS, which curl
	 * rejects as exit 3 (URL malformed). Percent-encode unsafe URL bytes. */
	for (i = 0; path[i]; i++) {
		unsigned char c = (unsigned char)path[i];

		if (c < 0x20 || c == 0x7f) { out[0] = '\0'; return false; }
		if (cover_safe_char(c)) {
			if (j + 1 >= n) { out[0] = '\0'; return false; }
			out[j++] = (char)c;
		} else {
			if (j + 3 >= n) { out[0] = '\0'; return false; }
			out[j++] = '%';
			out[j++] = HEX[c >> 4];
			out[j++] = HEX[c & 0x0f];
		}
	}
	out[j] = '\0';
	return true;
}

bool romm_rom_url(const char *base, long rom, char *out, size_t n)
{
	int w;

	if (!base || !base[0] || rom <= 0 || !out || !n) return false;
	w = snprintf(out, n, "%s/api/roms/%ld", base, rom);
	return w > 0 && (size_t)w < n;
}

bool romm_read_meta(const char *json, size_t len, game_meta *out,
                    char *cover_large, size_t cln, char *cover_small, size_t csn)
{
	jsv root, meta, v;
	char tmp[32];

	if (out) memset(out, 0, sizeof *out);
	if (cover_large && cln) cover_large[0] = '\0';
	if (cover_small && csn) cover_small[0] = '\0';
	if (!json || !len) return false;
	root = js_root(json, len);
	if (cover_large && cln) str_of(root, "path_cover_large", cover_large, cln);
	if (cover_small && csn) str_of(root, "path_cover_small", cover_small, csn);
	if (out) {
		str_of(root, "name", out->title, sizeof out->title);
		if (!out->title[0]) str_of(root, "fs_name_no_ext", out->title, sizeof out->title);
		str_of(root, "summary", out->synopsis, sizeof out->synopsis);
		if (js_member(root, "metadatum", &meta)) {
			int yr = year_of_ms(ll_of(meta, "first_release_date"));

			if (yr >= 1000 && yr <= 9999 && yr != 1970)
				snprintf(out->year, sizeof out->year, "%d", yr);
			join_arr(meta, "genres", out->genres, sizeof out->genres);
			join_arr(meta, "developers", out->developer, sizeof out->developer);
			join_arr(meta, "publishers", out->publisher, sizeof out->publisher);
			if (js_member(meta, "player_count", &v)) {
				if (!js_str(v, out->players, sizeof out->players)) {
					long pc = js_int(v);

					if (pc > 0 && pc <= 9999) snprintf(out->players, sizeof out->players, "%ld", pc);
				}
			}
			{
				jsv arr, it = { 0 }, e;

				if (js_member(meta, "age_ratings", &arr)) {
					while (js_next(arr, &it, &e)) {
						char er[16];

						if (js_str(e, er, sizeof er) && is_esrb(er)) {
							snprintf(out->esrb, sizeof out->esrb, "%s", er);
							break;
						}
					}
				}
			}
			if (js_member(meta, "average_rating", &v)) {
				size_t vl = (size_t)(v.e - v.b);

				if (vl > 0 && vl < sizeof tmp) {
					char *end;
					double r;

					memcpy(tmp, v.b, vl);
					tmp[vl] = '\0';
					r = strtod(tmp, &end);
					if (end != tmp && r > 0 && r <= 100.0)
						snprintf(out->note, sizeof out->note, "%d", (int)(r / 5.0 + 0.5));
				}
			}
		}
		if (out->title[0] || out->synopsis[0] || out->year[0] || out->genres[0] ||
		    out->developer[0] || out->publisher[0] || out->players[0] ||
		    out->esrb[0] || out->note[0])
			return true;
	}
	return (cover_large && cln && cover_large[0]) || (cover_small && csn && cover_small[0]);
}

int romm_read_files(const char *json, size_t len, romm_file *out, int max)
{
	jsv root, files, it = { 0 }, e, v;
	int n = 0;

	if (!json || !out || max <= 0) return 0;
	root = js_root(json, len);
	if (!js_member(root, "files", &files)) return 0;
	while (n < max && js_next(files, &it, &e)) {
		romm_file *f = &out[n];

		memset(f, 0, sizeof *f);
		if (!js_member(e, "id", &v)) continue;
		f->id = js_int(v);
		str_of(e, "file_name", f->name, sizeof f->name);
		if (!f->name[0] || strchr(f->name, '/') || f->name[0] == '.') continue;
		f->bytes = ll_of(e, "file_size_bytes");
		n++;
	}
	return n;
}

/* RomM's universal slugs (backend/utils/platform_slugs.py) to this
 * handheld's shelves, by their tags (config/systems.cfg): the tag, not the
 * folder, since a card from EmulationStation keeps its own folder names
 * (shelf_folders_apply). A platform not here has no shelf and is shown
 * greyed, its games not offered. */
static const struct { const char *slug, *tag; } TAGS[] = {
	{ "atari2600", "A2600" },
	{ "g-and-w", "GW" },
	{ "colecovision", "COLECO" },
	{ "atari5200", "A5200" },
	{ "vectrex", "VECTREX" },
	{ "sg1000", "SG1000" },
	{ "nes", "NES" }, { "famicom", "NES" }, { "fds", "NES" },
	{ "msx", "MSX2" }, { "msx2", "MSX2" }, { "msx2plus", "MSX2" },
	{ "atari7800", "A7800" },
	{ "sms", "SMS" },
	{ "gb", "GB" },
	{ "genesis", "MD" }, { "genesis-slash-megadrive", "MD" }, { "megadrive", "MD" },
	{ "tg16", "PCE" }, { "turbografx-cd", "PCE" },
	{ "pc-engine", "PCE" }, { "supergrafx", "PCE" },
	{ "lynx", "LYNX" },
	{ "gamegear", "GG" },
	{ "neogeoaes", "NEOGEO" }, { "neogeomvs", "NEOGEO" },
	{ "snes", "SFC" }, { "sfam", "SFC" },
	{ "segacd", "SEGACD" },
	{ "3do", "3DO" },
	{ "doom", "DOOM" },
	{ "sega32", "32X" },
	{ "saturn", "SATURN" },
	{ "virtualboy", "VB" },
	{ "psx", "PS1" },
	{ "neo-geo-cd", "NEOCD" },
	{ "n64", "N64" },
	{ "neo-geo-pocket", "NGP" },
	{ "gbc", "GBC" },
	{ "wonderswan", "WS" },
	{ "neo-geo-pocket-color", "NGPC" },
	{ "dc", "DC" },
	{ "wonderswan-color", "WSC" },
	{ "j2me", "J2ME" },
	{ "gba", "GBA" },
	{ "scummvm", "SCUMMVM" },
	{ "pokemon-mini", "PKMINI" },
	{ "openbor", "OPENBOR" },
	{ "nds", "NDS" },
	{ "psp", "PSP" },
	{ "pico-8", "PICO8" }, { "pico", "PICO8" },
	{ "tic-80", "TIC80" },
	{ "arcade", "ARCADE" }, { "fbneo", "ARCADE" }, { "cps1", "ARCADE" },
	{ "cps2", "ARCADE" }, { "cps3", "ARCADE" },
	{ "mame", "MAME" },
	{ "naomi", "NAOMI" },
	{ "atomiswave", "AW" },
};

const char *romm_tag_for(const char *slug, const char *fs_slug)
{
	const char *k[2] = { slug, fs_slug };
	size_t i, j;

	for (j = 0; j < 2; j++) {
		if (!k[j] || !*k[j]) continue;
		for (i = 0; i < sizeof TAGS / sizeof TAGS[0]; i++)
			if (!strcasecmp(k[j], TAGS[i].slug)) return TAGS[i].tag;
	}
	return NULL;
}

romm_pair_state romm_read_token(int http, const char *json, size_t len,
                                char *token, size_t tn, char *device, size_t dn)
{
	jsv root;
	char detail[48];

	if (token && tn) token[0] = '\0';
	if (device && dn) device[0] = '\0';
	if (!http || !json) return ROMM_PAIR_NO_SERVER;
	root = js_root(json, len);
	if (http >= 200 && http <= 299) {
		char t[ROMM_TOKEN_MAX];

		str_of(root, "access_token", t, sizeof t);
		if (!token_ok(t) || !token || snprintf(token, tn, "%s", t) >= (int)tn)
			return ROMM_PAIR_REFUSED;
		if (device) str_of(root, "device_id", device, dn);
		memset(t, 0, sizeof t);
		return ROMM_PAIR_PAIRED;
	}
	str_of(root, "detail", detail, sizeof detail);
	/* RomM's four words for a flow still going or over (device/auth.py),
	 * and the IETF's for the same states (RFC 8628 3.5) */
	if (!strcmp(detail, "authorization_pending") || !strcmp(detail, "slow_down") ||
	    http == 429)
		return ROMM_PAIR_CODE;
	if (!strcmp(detail, "access_denied")) return ROMM_PAIR_DENIED;
	if (!strcmp(detail, "expired_token")) return ROMM_PAIR_EXPIRED;
	return ROMM_PAIR_REFUSED;
}

/* ---- why nothing came ------------------------------------------------------ */

romm_err romm_err_of(int curl_exit, int http)
{
	if (http >= 200 && http <= 299) return ROMM_OK;
	if (http == 401 || http == 403) return ROMM_E_UNPAIRED;
	if (http >= 500) return ROMM_E_SERVER;
	if (http) return ROMM_E_REFUSED;
	switch (curl_exit) {
	case 6: return ROMM_E_DNS;                          /* the name */
	case 7: return ROMM_E_CONNECT;                      /* nothing listening */
	case 28: return ROMM_E_TIMEOUT;
	/* TLS: the handshake, a certificate and its chain, the name in it */
	case 35: case 51: case 53: case 54: case 58: case 59: case 60: case 66:
	case 77: case 80: case 82: case 83: case 90: case 91:
		return ROMM_E_TLS;
	default: return ROMM_E_CONNECT;
	}
}

/* ---- addresses ------------------------------------------------------------ */

bool romm_roms_url(const char *base, long platform, long offset, int limit,
                   const char *search, char *out, size_t n)
{
	char q[3 * 128 + 1] = "", pf[40] = "";
	int w;

	if (search && *search) net_urlencode(search, q, sizeof q);
	/* platform 0: every system, as the web's own search is */
	if (platform > 0) snprintf(pf, sizeof pf, "platform_ids=%ld&", platform);
	/* by name, A to Z, as the shelf is; no filter values or character
	 * index, which a page of 50 does not draw */
	w = snprintf(out, n, "%s/api/roms?%soffset=%ld&limit=%d"
	             "&order_by=name&order_dir=asc&with_filter_values=false"
	             "&with_char_index=false%s%s",
	             base, pf, offset, limit, q[0] ? "&search_term=" : "", q);
	return w > 0 && w < (int)n;
}

bool romm_content_url(const char *base, long rom, const char *file, long file_id,
                      char *out, size_t n)
{
	char f[3 * ROMM_FILE_MAX + 1];
	int w;

	net_urlencode(file, f, sizeof f);
	if (file_id > 0)
		w = snprintf(out, n, "%s/api/roms/%ld/content/%s?file_ids=%ld", base, rom, f, file_id);
	else
		w = snprintf(out, n, "%s/api/roms/%ld/content/%s", base, rom, f);
	return w > 0 && w < (int)n;
}

/* ---- pairing ---------------------------------------------------------------- */

static pthread_t      g_pair_th;
static bool           g_pair_th_on;
static atomic_int     g_pair_state;
static atomic_bool    g_pair_stop;
static char           g_pair_code[32];
static char           g_pair_link[ROMM_URL_MAX + 96];
static _Atomic long long g_pair_until;
/* What the thread hands over once, read by romm_pair_poll on the screens'
 * thread, which alone writes the database */
static char           g_pair_token[ROMM_TOKEN_MAX];
static char           g_pair_dev[ROMM_DEVICE_MAX];
static char           g_pair_base[ROMM_URL_MAX];
static char           g_pair_ident[64];

/* A JSON string's text: the ident and the client's name are ours, and the
 * only characters in them that JSON would need escaped are refused here */
static bool json_safe(const char *s)
{
	for (; *s; s++)
		if (*s == '"' || *s == '\\' || (unsigned char)*s < 0x20) return false;
	return true;
}

static void *pair_main(void *arg)
{
	char url[ROMM_URL_MAX + 64], body[2048], device_code[160];
	char req[1024];
	int http = 0, interval = 5, expires = 900;
	long len;
	jsv root, v;
	time_t until;

	(void)arg;
	if (!json_safe(g_pair_ident)) { atomic_store(&g_pair_state, ROMM_PAIR_REFUSED); return NULL; }
	snprintf(url, sizeof url, "%s/api/auth/device/init", g_pair_base);
	snprintf(req, sizeof req,
	         "{\"client_device_identifier\":\"%s\",\"name\":\"" ROMM_CLIENT "\","
	         "\"client\":\"" ROMM_CLIENT "\",\"platform\":\"linux-arm64\","
	         "\"client_version\":\"" ZYPEROS_VERSION "\",\"requested_scopes\":[%s]}",
	         g_pair_ident,
	         "\"me.read\",\"me.write\",\"platforms.read\",\"roms.read\",\"firmware.read\","
	         "\"assets.read\",\"assets.write\",\"devices.read\",\"devices.write\"");
	{
		net_call_req r = { .method = "POST", .url = url, .json = req,
		                   .timeout_s = ROMM_TIMEOUT_S };
		len = net_call(&r, body, sizeof body, &http);
	}
	if (!http || len < 0) { atomic_store(&g_pair_state, ROMM_PAIR_NO_SERVER); return NULL; }
	root = js_root(body, (size_t)len);
	str_of(root, "device_code", device_code, sizeof device_code);
	str_of(root, "user_code", g_pair_code, sizeof g_pair_code);
	if (http < 200 || http > 299 || !device_code[0] || !g_pair_code[0] ||
	    !json_safe(device_code)) {
		fprintf(stderr, "romm: pairing refused, HTTP %d\n", http);
		atomic_store(&g_pair_state, ROMM_PAIR_REFUSED);
		return NULL;
	}
	{
		char path[160];

		str_of(root, "verification_path_complete", path, sizeof path);
		if (path[0] == '/')
			snprintf(g_pair_link, sizeof g_pair_link, "%s%s", g_pair_base, path);
		else
			snprintf(g_pair_link, sizeof g_pair_link, "%s", g_pair_base);
	}
	if (js_member(root, "interval", &v) && js_int(v) > 0) interval = (int)js_int(v);
	if (js_member(root, "expires_in", &v) && js_int(v) > 0) expires = (int)js_int(v);
	until = time(NULL) + expires;
	atomic_store(&g_pair_until, (long long)until);
	atomic_store(&g_pair_state, ROMM_PAIR_CODE);

	snprintf(url, sizeof url, "%s/api/auth/device/token", g_pair_base);
	snprintf(req, sizeof req, "{\"device_code\":\"%s\"}", device_code);
	/* Asked once an interval, the server's own (RFC 8628 3.5): the owner
	 * answers on another screen, and nothing but asking says when */
	while (!atomic_load(&g_pair_stop)) {
		romm_pair_state st;
		int s;

		for (s = 0; s < interval * 10 && !atomic_load(&g_pair_stop); s++)
			usleep(100 * 1000);
		if (atomic_load(&g_pair_stop)) break;
		if (time(NULL) > until) { atomic_store(&g_pair_state, ROMM_PAIR_EXPIRED); break; }
		{
			net_call_req r = { .method = "POST", .url = url, .json = req,
			                   .timeout_s = ROMM_TIMEOUT_S };
			len = net_call(&r, body, sizeof body, &http);
		}
		if (len < 0) continue;   /* no answer this time: the code still stands */
		st = romm_read_token(http, body, (size_t)len, g_pair_token, sizeof g_pair_token,
		                     g_pair_dev, sizeof g_pair_dev);
		/* RFC 8628: slow_down is five seconds more on every ask after */
		if (st == ROMM_PAIR_CODE && strstr(body, "slow_down")) interval += 5;
		memset(body, 0, sizeof body);
		if (st != ROMM_PAIR_CODE) { atomic_store(&g_pair_state, st); break; }
	}
	memset(req, 0, sizeof req);
	return NULL;
}

bool romm_pair_begin(void)
{
	if (!g_url[0]) return false;
	romm_pair_stop();
	snprintf(g_pair_base, sizeof g_pair_base, "%s", g_url);
	ident(g_pair_ident, sizeof g_pair_ident);
	g_pair_code[0] = g_pair_link[0] = '\0';
	atomic_store(&g_pair_stop, false);
	atomic_store(&g_pair_state, ROMM_PAIR_ASKING);
	if (pthread_create(&g_pair_th, NULL, pair_main, NULL) != 0) {
		atomic_store(&g_pair_state, ROMM_PAIR_IDLE);
		return false;
	}
	g_pair_th_on = true;
	return true;
}

romm_pair_state romm_pair_poll(void)
{
	romm_pair_state st = (romm_pair_state)atomic_load(&g_pair_state);

	if (st == ROMM_PAIR_PAIRED && g_pair_token[0]) {
		if (g_pair_th_on) { pthread_join(g_pair_th, NULL); g_pair_th_on = false; }
		if (!romm_pair_keep(g_pair_token, g_pair_dev))
			atomic_store(&g_pair_state, st = ROMM_PAIR_REFUSED);
		memset(g_pair_token, 0, sizeof g_pair_token);
	}
	return st;
}

void romm_pair_stop(void)
{
	atomic_store(&g_pair_stop, true);
	if (g_pair_th_on) { pthread_join(g_pair_th, NULL); g_pair_th_on = false; }
	memset(g_pair_token, 0, sizeof g_pair_token);
	atomic_store(&g_pair_state, ROMM_PAIR_IDLE);
}

const char *romm_pair_code(void) { return g_pair_code; }
const char *romm_pair_link(void) { return g_pair_link; }
time_t romm_pair_until(void) { return (time_t)atomic_load(&g_pair_until); }

/* ---- one request behind a page ----------------------------------------------- */

/* A page of 50 games is about 150 KB from RomM 5.5 (each carries its
 * metadata); a game's details with its files can run past that. */
#ifndef ROMM_JOB_MAX
#define ROMM_JOB_MAX (1024 * 1024)
#endif

static pthread_t  g_job_th;
static bool       g_job_on;
static atomic_int g_job_state;
static char      *g_job_buf;
static long       g_job_len;
static int        g_job_http;
static int        g_job_exit;
static char       g_job_url[ROMM_URL_MAX + 512];
static char       g_job_hdr[ROMM_TOKEN_MAX + 32];
static atomic_bool g_job_dropped;

static void *job_main(void *arg)
{
	net_call_req r = { .url = g_job_url, .header = g_job_hdr, .timeout_s = ROMM_TIMEOUT_S,
	                   .curl_exit = &g_job_exit };

	(void)arg;
	g_job_len = net_call(&r, g_job_buf, ROMM_JOB_MAX, &g_job_http);
	memset(g_job_hdr, 0, sizeof g_job_hdr);
	atomic_store(&g_job_state, atomic_load(&g_job_dropped) ? ROMM_JOB_IDLE
	                           : g_job_len >= 0 && g_job_http >= 200 && g_job_http <= 299
	                           ? ROMM_JOB_DONE : ROMM_JOB_FAILED);
	return NULL;
}

static bool job_start(void)
{
	/* One in flight: a page that dropped its request waits for that one's
	 * end before it can ask again (at most ROMM_TIMEOUT_S) */
	if (atomic_load(&g_job_state) == ROMM_JOB_RUNNING) return false;
	if (g_job_on) { pthread_join(g_job_th, NULL); g_job_on = false; }
	if (!g_job_buf && !(g_job_buf = malloc(ROMM_JOB_MAX))) return false;
	if (!romm_auth_header(g_job_hdr, sizeof g_job_hdr)) return false;
	g_job_len = -1;
	g_job_http = 0;
	g_job_exit = 0;
	atomic_store(&g_job_dropped, false);
	atomic_store(&g_job_state, ROMM_JOB_RUNNING);
	if (pthread_create(&g_job_th, NULL, job_main, NULL) != 0) {
		atomic_store(&g_job_state, ROMM_JOB_FAILED);
		memset(g_job_hdr, 0, sizeof g_job_hdr);
		return false;
	}
	g_job_on = true;
	return true;
}

bool romm_job_platforms(void)
{
	if (!romm_paired()) return false;
	snprintf(g_job_url, sizeof g_job_url, "%s/api/platforms", g_url);
	return job_start();
}

bool romm_job_roms(long platform, long offset, int limit, const char *search)
{
	if (!romm_paired() || !romm_roms_url(g_url, platform, offset, limit, search,
	                                     g_job_url, sizeof g_job_url))
		return false;
	return job_start();
}

bool romm_job_rom(long id)
{
	if (!romm_paired()) return false;
	snprintf(g_job_url, sizeof g_job_url, "%s/api/roms/%ld", g_url, id);
	return job_start();
}

romm_job_state romm_job_poll(void)
{
	romm_job_state st = (romm_job_state)atomic_load(&g_job_state);

	if (g_job_on && st != ROMM_JOB_RUNNING) {
		pthread_join(g_job_th, NULL);
		g_job_on = false;
	}
	return st;
}

const char *romm_job_body(size_t *len)
{
	if (len) *len = g_job_len > 0 ? (size_t)g_job_len : 0;
	return atomic_load(&g_job_state) == ROMM_JOB_DONE ? g_job_buf : NULL;
}

int romm_job_http(void) { return g_job_http; }
romm_err romm_job_err(void) { return romm_err_of(g_job_exit, g_job_http); }

void romm_job_drop(void)
{
	/* Not waited for: the request runs on to its end, and its reply is
	 * thrown away (job_main sees the drop) */
	if (atomic_load(&g_job_state) == ROMM_JOB_RUNNING) atomic_store(&g_job_dropped, true);
	else atomic_store(&g_job_state, ROMM_JOB_IDLE);
}
