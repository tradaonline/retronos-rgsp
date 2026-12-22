/* SPDX-License-Identifier: GPL-3.0-only */
/* RomM's pure parts (src/romm.h), against replies written here in the shape
 * RomM 5.5 sends them: the server's address as typed, the platforms, a page
 * of games and one game's files, the pairing's token reply, which shelf a
 * platform's games go on, and the API's addresses. No request is made. */
#include "../src/romm.h"
#include "../src/rommcat.h"
#include "../src/rommstate.h"
#include "../src/rommopt.h"

#include <stdlib.h>

#include <stdio.h>
#include <string.h>

/* rommcat.c's folder, which the launcher's platform layer has */
const char *P_USERDATA = "/nonexistent";

static int fails;

static void check(int ok, const char *what)
{
	if (!ok) {
		fails++;
		printf("FAIL %s\n", what);
	}
}

static void url(const char *in, const char *want)
{
	char out[ROMM_URL_MAX], what[512];
	bool ok = romm_url_clean(in, out, sizeof out);

	snprintf(what, sizeof what, "address \"%s\" is \"%s\", not \"%s\"", in, want ? want : "(refused)",
	         ok ? out : "(refused)");
	check(want ? ok && !strcmp(out, want) : !ok && !out[0], what);
}

static void addresses(void)
{
	url("romm.appdemo.dev", "https://romm.appdemo.dev");
	url("  https://romm.appdemo.dev/  ", "https://romm.appdemo.dev");
	url("HTTP://192.168.1.5:8080", "http://192.168.1.5:8080");
	url("https://example.org/romm/", "https://example.org/romm");
	url("", NULL);
	url("   ", NULL);
	url("ftp://example.org", NULL);
	url("https://user:pass@example.org", NULL);
	url("https://example.org/?a=1", NULL);
	url("https://example.org/#x", NULL);
	url("https://exa mple.org", NULL);
	url("https://ví.dụ", NULL);
	url("https://", NULL);
	url("https:///path", NULL);
	url("https://example.org/a\"b", NULL);
}

static void platforms(void)
{
	static const char J[] =
		"[{\"id\":3,\"slug\":\"gba\",\"fs_slug\":\"gba\",\"name\":\"Game Boy Advance\","
		"\"custom_name\":null,\"rom_count\":12,\"firmware\":[]},"
		"{\"id\":7,\"slug\":\"ps2\",\"fs_slug\":\"ps2\",\"name\":\"PlayStation 2\",\"rom_count\":0},"
		"{\"id\":9,\"slug\":\"snes\",\"fs_slug\":\"sfc\",\"name\":\"Super Nintendo\",\"rom_count\":4},"
		"{\"id\":11,\"slug\":\"xbox360\",\"fs_slug\":\"xbox360\",\"name\":\"Xbox 360\",\"rom_count\":2}]";
	romm_platform p[8];
	int n = romm_read_platforms(J, sizeof J - 1, p, 8);

	check(n == 3, "platforms: the three with games, not the one with none");
	if (n != 3) return;
	check(p[0].id == 3 && !strcmp(p[0].name, "Game Boy Advance") && p[0].roms == 12,
	      "platforms: the first one's id, name and count");
	check(p[0].tag && !strcmp(p[0].tag, "GBA"), "platforms: gba goes on the GBA shelf");
	check(p[1].tag && !strcmp(p[1].tag, "SFC"), "platforms: snes goes on the SFC shelf");
	check(!p[2].tag, "platforms: a platform with no shelf has none");
	check(romm_read_platforms("{\"detail\":\"x\"}", 14, p, 8) == 0, "platforms: an error is none");
	check(romm_read_platforms(J, sizeof J - 1, p, 1) == 1, "platforms: no more than asked for");
}

static void roms(void)
{
	static const char J[] =
		"{\"items\":["
		"{\"id\":101,\"platform_id\":3,\"name\":\"Advance Wars\",\"fs_name\":\"Advance Wars (USA).gba\","
		"\"fs_size_bytes\":4194304,\"has_multiple_files\":false,\"regions\":[\"USA\",\"Europe\"],"
		"\"path_cover_small\":\"/assets/romm/resources/roms/3/101/cover/small.png\","
		"\"path_cover_large\":\"/assets/romm/resources/roms/3/101/cover/big.png\","
		"\"metadatum\":{\"rom_id\":101,\"first_release_date\":1012262400000}},"
		"{\"id\":102,\"platform_id\":3,\"name\":null,\"fs_name_no_ext\":\"Homebrew\",\"fs_name\":\"Homebrew.gba\","
		"\"fs_size_bytes\":5000000000,\"has_multiple_files\":false},"
		"{\"id\":103,\"platform_id\":3,\"name\":\"Bad\",\"fs_name\":\"../evil.gba\",\"fs_size_bytes\":1},"
		"{\"id\":104,\"platform_id\":3,\"name\":\"Dots\",\"fs_name\":\"..\",\"fs_size_bytes\":1},"
		"{\"id\":105,\"platform_id\":3,\"name\":\"Final Fantasy VII\",\"fs_name\":\"Final Fantasy VII\","
		"\"fs_size_bytes\":2000000000,\"has_multiple_files\":true}"
		"],\"total\":87,\"limit\":50,\"offset\":0}";
	romm_rom r[8];
	long total = 0;
	int n = romm_read_roms(J, sizeof J - 1, r, 8, &total);

	check(n == 3, "games: the three whose files have no folder in their name");
	check(total == 87, "games: how many match in all");
	if (n != 3) return;
	check(r[0].id == 101 && r[0].platform == 3 && !strcmp(r[0].name, "Advance Wars") &&
	      !strcmp(r[0].file, "Advance Wars (USA).gba") && r[0].bytes == 4194304 && !r[0].multi,
	      "games: the first one's fields");
	check(!strcmp(r[0].region, "USA") && r[0].year == 2002, "games: the first region and the year");
	check(!strcmp(r[0].cover, "/assets/romm/resources/roms/3/101/cover/small.png") &&
	      !strcmp(r[0].cover_large, "/assets/romm/resources/roms/3/101/cover/big.png"),
	      "games: small and large cover paths");
	check(!r[1].region[0] && !r[1].year, "games: no region and no year are none");
	check(!strcmp(r[1].name, "Homebrew"), "games: no title is the file's name without its extension");
	check(r[1].bytes == 5000000000LL, "games: a size past 4 GB");
	check(r[2].multi, "games: a game of more than one file");
	check(romm_read_roms("[]", 2, r, 8, &total) == 0, "games: not RomM's page is none");
}

static void files(void)
{
	static const char J[] =
		"{\"id\":105,\"name\":\"Final Fantasy VII\",\"files\":["
		"{\"id\":900,\"file_name\":\"FF7 (Disc 1).chd\",\"file_size_bytes\":600000000},"
		"{\"id\":901,\"file_name\":\"FF7 (Disc 2).chd\",\"file_size_bytes\":610000000},"
		"{\"id\":902,\"file_name\":\"../x.chd\",\"file_size_bytes\":1}]}";
	romm_file f[8];
	int n = romm_read_files(J, sizeof J - 1, f, 8);

	check(n == 2, "files: the two whose names have no folder");
	if (n != 2) return;
	check(f[0].id == 900 && !strcmp(f[0].name, "FF7 (Disc 1).chd") && f[0].bytes == 600000000,
	      "files: the first one's fields");
}

static void tags(void)
{
	static const struct { const char *slug, *fs, *tag; } T[] = {
		{ "gba", "gba", "GBA" },        { "snes", "snes", "SFC" },   { "sfam", "sfam", "SFC" },
		{ "genesis", "genesis", "MD" }, { "psx", "psx", "PS1" },     { "tg16", "tg16", "PCE" },
		{ "arcade", "arcade", "ARCADE" }, { "pico", "pico", "PICO8" }, { "nes", "nes", "NES" },
		{ "unknown", "gba", "GBA" },    { "xbox", "xbox", NULL },
	};
	size_t i;
	char what[160];

	for (i = 0; i < sizeof T / sizeof *T; i++) {
		const char *got = romm_tag_for(T[i].slug, T[i].fs);

		snprintf(what, sizeof what, "shelf for %s/%s is %s, not %s", T[i].slug, T[i].fs,
		         T[i].tag ? T[i].tag : "none", got ? got : "none");
		check(T[i].tag ? got && !strcmp(got, T[i].tag) : !got, what);
	}
}

static void token(void)
{
	static const char OK[] = "{\"access_token\":\"rmm_abcdefghijklmnop\",\"token_type\":\"bearer\","
	                         "\"device_id\":\"dev-42\"}";
	char t[ROMM_TOKEN_MAX], d[ROMM_DEVICE_MAX];

	check(romm_read_token(200, OK, sizeof OK - 1, t, sizeof t, d, sizeof d) == ROMM_PAIR_PAIRED &&
	      !strcmp(t, "rmm_abcdefghijklmnop") && !strcmp(d, "dev-42"), "token: paired, its token and device");
	check(romm_read_token(400, "{\"detail\":\"authorization_pending\"}", 34, t, sizeof t, d, sizeof d) ==
	      ROMM_PAIR_CODE && !t[0], "token: still waiting (RomM's own reply)");
	check(romm_read_token(400, "{\"detail\":\"slow_down\"}", 22, t, sizeof t, d, sizeof d) == ROMM_PAIR_CODE,
	      "token: slow down is still waiting");
	check(romm_read_token(400, "{\"detail\":\"access_denied\"}", 26, t, sizeof t, d, sizeof d) ==
	      ROMM_PAIR_DENIED, "token: the owner said no");
	check(romm_read_token(400, "{\"detail\":\"expired_token\"}", 26, t, sizeof t, d, sizeof d) ==
	      ROMM_PAIR_EXPIRED, "token: the code ran out");
	check(romm_read_token(0, NULL, 0, t, sizeof t, d, sizeof d) == ROMM_PAIR_NO_SERVER, "token: no answer");
	check(romm_read_token(404, "<html>", 6, t, sizeof t, d, sizeof d) == ROMM_PAIR_REFUSED,
	      "token: not RomM 5");
	check(romm_read_token(200, "{\"access_token\":\"has space x\"}", 30, t, sizeof t, d, sizeof d) ==
	      ROMM_PAIR_REFUSED && !t[0], "token: one that cannot go in a header is not kept");
}

static void urls(void)
{
	char u[1024];

	check(romm_roms_url("https://r.example", 3, 50, 50, "", u, sizeof u) &&
	      !strcmp(u, "https://r.example/api/roms?platform_ids=3&offset=50&limit=50&order_by=name"
	                 "&order_dir=asc&with_filter_values=false&with_char_index=false"),
	      "address: a page of games");
	check(romm_roms_url("https://r.example", 3, 0, 50, "mario & luigi", u, sizeof u) &&
	      strstr(u, "&search_term=mario%20%26%20luigi"), "address: a search, encoded");
	check(romm_content_url("https://r.example", 101, "Advance Wars (USA).gba", 0, u, sizeof u) &&
	      !strcmp(u, "https://r.example/api/roms/101/content/Advance%20Wars%20%28USA%29.gba"),
	      "address: a game's file");
	check(romm_content_url("https://r.example", 105, "FF7 (Disc 1).chd", 900, u, sizeof u) &&
	      strstr(u, "?file_ids=900"), "address: one file of several");
	check(romm_roms_url("https://r.example", 0, 0, 50, "zelda", u, sizeof u) &&
	      !strstr(u, "platform_ids") && strstr(u, "?offset=0&") && strstr(u, "&search_term=zelda"),
	      "address: a search of every system names none");
	check(!romm_roms_url("https://r.example", 3, 0, 50, "", u, 20), "address: cut short is refused");
}

static void errors(void)
{
	check(romm_err_of(0, 200) == ROMM_OK, "why: a 2xx is none");
	check(romm_err_of(0, 401) == ROMM_E_UNPAIRED && romm_err_of(0, 403) == ROMM_E_UNPAIRED,
	      "why: 401 and 403 are the pairing taken back");
	check(romm_err_of(0, 502) == ROMM_E_SERVER, "why: a 5xx is the server's");
	check(romm_err_of(0, 404) == ROMM_E_REFUSED, "why: another status is a refusal");
	check(romm_err_of(6, 0) == ROMM_E_DNS, "why: curl 6 is the name");
	check(romm_err_of(7, 0) == ROMM_E_CONNECT, "why: curl 7 is the connection");
	check(romm_err_of(28, 0) == ROMM_E_TIMEOUT, "why: curl 28 is the time");
	check(romm_err_of(60, 0) == ROMM_E_TLS && romm_err_of(35, 0) == ROMM_E_TLS, "why: 35 and 60 are TLS");
}

/* The catalog written as the refresh writes it, and read back */
static void catalog(void)
{
	romm_platform p = { .id = 3, .slug = "gba", .fs_slug = "gba", .name = "Game\tBoy Advance", .roms = 2 };
	romm_rom r1 = { .id = 101, .platform = 3, .name = "Advance Wars", .file = "Advance Wars (USA).gba",
	                .bytes = 4194304, .region = "USA", .year = 2002,
	                .cover = "/assets/romm/resources/roms/3/101/cover/small.png",
	                .cover_large = "/assets/romm/resources/roms/3/101/cover/big.png" };
	romm_rom r2 = { .id = 102, .platform = 3, .name = "Line\nbreak", .file = "Disc set", .bytes = 5000000000LL,
	                .multi = true };
	char *text = NULL, *copy;
	size_t len = 0;
	FILE *f = open_memstream(&text, &len);
	int n;
	const rommcat_rom *roms;
	const romm_platform *pl;

	rommcat_write_head(f, 1765400000, "https://r.example", "jack", "5.5.2");
	rommcat_write_platform(f, &p);
	rommcat_write_rom(f, &r1);
	rommcat_write_rom(f, &r2);
	fclose(f);
	copy = malloc(len + 1);
	memcpy(copy, text, len + 1);
	check(!rommcat_parse(copy, len, "https://other.example"), "catalog: another server's is not read");
	check(rommcat_parse(text, len, "https://r.example"), "catalog: read back");
	roms = rommcat_roms(&n);
	check(n == 2, "catalog: both games");
	if (n == 2) {
		check(roms[0].id == 101 && roms[0].platform == 3 && roms[0].bytes == 4194304 && !roms[0].multi &&
		      roms[0].year == 2002 && !strcmp(roms[0].region, "USA") && !strcmp(roms[0].name, "Advance Wars") &&
		      !strcmp(roms[0].file, "Advance Wars (USA).gba"), "catalog: the first game's fields");
		check(roms[1].multi && roms[1].bytes == 5000000000LL && !strcmp(roms[1].name, "Line break") &&
		      !roms[1].region[0], "catalog: a line's end in a name is a space; past 4 GB; several files");
	}
	pl = rommcat_platform(3);
	check(pl && !strcmp(pl->name, "Game Boy Advance") && pl->roms == 2 && pl->tag && !strcmp(pl->tag, "GBA"),
	      "catalog: the platform, a tab in its name a space, its shelf");
	check(rommcat_when() == 1765400000, "catalog: when it was fetched");
	check(!strcmp(rommcat_user(), "jack") && !strcmp(rommcat_version(), "5.5.2"),
	      "catalog: the account and RomM's version");
	check(n == 2 && !strcmp(roms[0].cover, "/assets/romm/resources/roms/3/101/cover/small.png") &&
	      !strcmp(roms[0].cover_large, "/assets/romm/resources/roms/3/101/cover/big.png") &&
	      !roms[1].cover[0] && !roms[1].cover_large[0], "catalog: a cover's paths, and none");
	check(rommcat_find_rom("GBA", "Advance Wars (USA).gba") == 101, "catalog: find_rom exact shelf and file");
	check(rommcat_find_rom("SNES", "Advance Wars (USA).gba") == 0, "catalog: find_rom ignores other shelf");
	check(rommcat_find_rom("GBA", "Missing.gba") == 0 &&
	      rommcat_find_rom(NULL, "Advance Wars (USA).gba") == 0 &&
	      rommcat_find_rom("GBA", "") == 0, "catalog: find_rom missing or empty");
	check(!rommcat_parse(strdup("not a catalog\n"), 14, "https://r.example"), "catalog: not one is refused");
}

/* RetroAchievements as RomM keeps it: read from users/me, kept in the
 * catalog, found by a game's ra_id; and a catalog from before it */
static void retroachievements(void)
{
	static const char me[] = "{\"id\":7,\"username\":\"jack\",\"ra_username\":\"JackRA\","
		"\"ra_progression\":{\"total\":3,\"results\":["
		"{\"rom_ra_id\":228,\"max_possible\":40,\"num_awarded\":12,\"num_awarded_hardcore\":5,\"earned_achievements\":[]},"
		"{\"rom_ra_id\":null,\"max_possible\":10,\"num_awarded\":1},"
		"{\"rom_ra_id\":11,\"max_possible\":0,\"num_awarded\":0}]}}";
	static const char none[] = "{\"id\":2,\"username\":\"amy\",\"ra_username\":null,\"ra_progression\":null}";
	static const char old[] = "#rommcat 2\t1765400000\thttps://r.example\tjack\t5.5.2\n"
		"R\t101\t3\t10\t0\t2002\tUSA\t\tAdvance Wars\tAW.gba\n";
	romm_ra_game g[4];
	romm_rom r = { .id = 101, .platform = 3, .name = "Advance Wars", .file = "AW.gba", .ra_id = 228 };
	char name[64], url[256], *text = NULL;
	size_t len = 0;
	long id = 0;
	int n, got = 0, max = 0;
	const rommcat_rom *roms;
	FILE *f;

	n = romm_read_ra(me, sizeof me - 1, &id, name, sizeof name, g, 4);
	check(id == 7 && !strcmp(name, "JackRA"), "ra: the account's id and its RetroAchievements name");
	check(n == 1 && g[0].ra_id == 228 && g[0].got == 12 && g[0].got_hc == 5 && g[0].max == 40,
	      "ra: a game's progress; one with no game or none to earn left out");
	n = romm_read_ra(none, sizeof none - 1, &id, name, sizeof name, g, 4);
	check(n == 0 && id == 2 && !name[0], "ra: no name linked");
	check(romm_ra_refresh_url("https://r.example", 7, url, sizeof url) &&
	      !strcmp(url, "https://r.example/api/users/7/ra/refresh"), "ra: the refresh's address");
	check(!romm_ra_refresh_url("https://r.example", 0, url, sizeof url), "ra: no refresh for no account");

	f = open_memstream(&text, &len);
	rommcat_write_head(f, 1765400000, "https://r.example", "jack", "5.5.2");
	rommcat_write_account(f, 7, "JackRA");
	romm_read_ra(me, sizeof me - 1, &id, name, sizeof name, g, 4);
	rommcat_write_ra(f, &g[0]);
	rommcat_write_rom(f, &r);
	fclose(f);
	check(rommcat_parse(text, len, "https://r.example"), "ra: the catalog read back");
	roms = rommcat_roms(&n);
	check(n == 1 && roms[0].ra_id == 228, "ra: a game's ra_id kept");
	check(rommcat_user_id() == 7 && !strcmp(rommcat_ra_user(), "JackRA"), "ra: the account kept");
	check(rommcat_ra_of(228, &got, &max) && got == 12 && max == 40, "ra: a game's progress found");
	check(!rommcat_ra_of(11, &got, &max) && !rommcat_ra_of(0, &got, &max), "ra: none for another or none");

	check(rommcat_parse(strdup(old), sizeof old - 1, "https://r.example"), "ra: a catalog from before is read");
	roms = rommcat_roms(&n);
	check(n == 1 && roms[0].ra_id == 0 && !rommcat_ra_user()[0] && !rommcat_user_id(),
	      "ra: from before, no ra_id and no account");
}

static void server_facts(void)
{
	static const char hb[] = "{\"SYSTEM\":{\"VERSION\":\"5.5.2\",\"GIT_BRANCH\":null}}";
	static const char me[] = "{\"id\":1,\"username\":\"jack\",\"role\":\"admin\"}";
	char out[64], url[256];

	check(romm_read_version(hb, sizeof hb - 1, out, sizeof out) && !strcmp(out, "5.5.2"), "heartbeat: the version");
	check(!romm_read_version("{}", 2, out, sizeof out), "heartbeat: none");
	check(romm_read_user(me, sizeof me - 1, out, sizeof out) && !strcmp(out, "jack"), "users/me: the name");
	check(romm_cover_url("https://r.example", "/assets/romm/resources/roms/3/1/cover/small.png?ts=9", url, sizeof url) &&
	      !strcmp(url, "https://r.example/assets/romm/resources/roms/3/1/cover/small.png?ts=9"), "cover: from the root");
	check(romm_cover_url("https://r.example", "/assets/romm/resources/roms/3/43/cover/big.png?ts=2026-12-22 04:15:37", url, sizeof url) &&
	      !strcmp(url, "https://r.example/assets/romm/resources/roms/3/43/cover/big.png?ts=2026-12-22%2004:15:37"),
	      "cover: spaces in RomM timestamp encoded");
	check(romm_cover_url("https://r.example", "roms/3/1/cover/small.png", url, sizeof url) &&
	      !strcmp(url, "https://r.example/assets/romm/resources/roms/3/1/cover/small.png"), "cover: under resources");
	check(!romm_cover_url("https://r.example", "", url, sizeof url) &&
	      !romm_cover_url("https://r.example", "/../etc", url, sizeof url), "cover: none, or a way out");
	check(romm_rom_url("https://r.example", 43, url, sizeof url) &&
	      !strcmp(url, "https://r.example/api/roms/43") &&
	      !romm_rom_url("https://r.example", 0, url, sizeof url), "rom detail URL");
	{
		static const char M[] =
			"{\"id\":43,\"name\":\"The Legend of Zelda: The Minish Cap\",\"fs_name_no_ext\":\"zelda14-rom-aowvn\","
			"\"summary\":\"Link returns in an all-new Game Boy Advance adventure.\","
			"\"path_cover_small\":\"/assets/romm/resources/roms/3/43/cover/small.png?ts=2026-12-22 04:15:37\","
			"\"path_cover_large\":\"/assets/romm/resources/roms/3/43/cover/big.png?ts=2026-12-22 04:15:37\","
			"\"metadatum\":{\"genres\":[\"Role Playing Game\",\"Action\"],\"publishers\":[\"Nintendo\"],"
			"\"developers\":[\"Capcom\"],\"age_ratings\":[\"+3 ans\",\"E\",\"free\"],"
			"\"player_count\":\"1\",\"first_release_date\":1105315200000,\"average_rating\":90.0}}";
		game_meta gm;
		char cl[256], cs[256];

		check(romm_read_meta(M, sizeof M - 1, &gm, cl, sizeof cl, cs, sizeof cs), "meta: parsed");
		check(!strcmp(gm.title, "The Legend of Zelda: The Minish Cap") &&
		      !strcmp(gm.year, "2005") &&
		      !strcmp(gm.publisher, "Nintendo") &&
		      !strcmp(gm.developer, "Capcom") &&
		      !strcmp(gm.players, "1") &&
		      !strcmp(gm.genres, "Role Playing Game, Action") &&
		      !strcmp(gm.esrb, "E") &&
		      !strcmp(gm.note, "18") &&
		      !strcmp(gm.synopsis, "Link returns in an all-new Game Boy Advance adventure."),
		      "meta: all fields mapped");
		check(!strcmp(cl, "/assets/romm/resources/roms/3/43/cover/big.png?ts=2026-12-22 04:15:37") &&
		      !strcmp(cs, "/assets/romm/resources/roms/3/43/cover/small.png?ts=2026-12-22 04:15:37"),
		      "meta: cover paths extracted");
	}
}

/* Save states (src/rommstate.h): the names, a GET /api/states reply as
 * RomM 5.5.2 sends one, its times, the plan and a state's writer */
static void states(void)
{
	static const char L[] =
		"[{\"id\":7,\"rom_id\":12,\"user_id\":1,\"file_name\":\"Pokemon [2026-12-10 21-04-00-000].state\","
		"\"emulator\":\"mgba\",\"core\":\"mgba\",\"content_hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
		"\"updated_at\":\"2026-12-10T21:04:00Z\",\"file_size_bytes\":400000,\"screenshot\":null},"
		"{\"id\":9,\"rom_id\":12,\"user_id\":1,\"file_name\":\"retronos-mgba.auto.state\","
		"\"emulator\":\"retronos-mgba\",\"core\":\"retronos-mgba\","
		"\"content_hash\":\"0123456789abcdef0123456789abcdef\",\"file_size_bytes\":98765,"
		"\"updated_at\":\"2026-12-10T22:10:05.123456+00:00\",\"screenshot\":{\"id\":4,"
		"\"download_path\":\"/api/screenshots/4/content?timestamp=x&name=retronos-mgba.auto.png\"}},"
		"{\"id\":11,\"file_name\":\"retronos-gambatte.auto.state\",\"content_hash\":null,"
		"\"updated_at\":\"2026-12-10T22:10:05\",\"screenshot\":{\"download_path\":\"https://evil.example/x\"}}]";
	char emu[80], file[96], n[64], v[32];
	rommstate_row row;
	unsigned char h[120];

	check(rommstate_names("mgba", emu, sizeof emu, file, sizeof file) &&
	      !strcmp(emu, "retronos-mgba") && !strcmp(file, "retronos-mgba.auto.state"), "state names");
	check(rommstate_names("parallel_n64", emu, sizeof emu, file, sizeof file), "a core with an underscore");
	check(!rommstate_names("Mupen/64", emu, sizeof emu, file, sizeof file), "a core RomM would rename");
	check(!rommstate_names("", emu, sizeof emu, file, sizeof file), "no core");

	check(rommstate_read_row(L, sizeof L - 1, "retronos-mgba.auto.state", &row) && row.id == 9 &&
	      !strcmp(row.md5, "0123456789abcdef0123456789abcdef") && row.bytes == 98765 &&
	      row.updated == rommstate_time("2026-12-10T22:10:05Z") &&
	      !strncmp(row.shot, "/api/screenshots/4/content", 26), "this handheld's row read");
	check(!rommstate_read_row(L, sizeof L - 1, "retronos-snes9x.auto.state", &row) && row.id == 0,
	      "no row for another core");
	check(rommstate_read_row(L, sizeof L - 1, "retronos-gambatte.auto.state", &row) && !row.md5[0] &&
	      !row.shot[0], "a picture on another host is not fetched");
	check(!rommstate_read_row("{\"detail\":\"x\"}", 14, "retronos-mgba.auto.state", &row), "not a list");

	check(rommstate_time("1970-01-01T00:00:00Z") == 0, "the epoch");
	check(rommstate_time("2026-12-10T22:10:05Z") == 1796940605, "a Z time");
	check(rommstate_time("2026-12-11T05:10:05+07:00") == 1796940605, "an offset time");
	check(rommstate_time("2026-12-10T22:10:05.5") == 1796940605, "a naive time is UTC");
	check(rommstate_time("yesterday") == 0 && rommstate_time(NULL) == 0, "not a time");

	/* The plan: a b c are MD5s */
	check(rommstate_plan("", 0, "", 0, "") == ROMMSTATE_OP_NOTHING, "nothing either side");
	check(rommstate_plan("a", 5, "", 0, "") == ROMMSTATE_OP_SEND, "only here");
	check(rommstate_plan("", 0, "a", 5, "a") == ROMMSTATE_OP_FETCH, "only there");
	check(rommstate_plan("a", 5, "a", 9, "") == ROMMSTATE_OP_NOTHING, "the same");
	check(rommstate_plan("b", 5, "a", 9, "a") == ROMMSTATE_OP_SEND, "changed here");
	check(rommstate_plan("a", 9, "b", 5, "a") == ROMMSTATE_OP_FETCH, "changed there, older or not");
	check(rommstate_plan("b", 5, "c", 9, "a") == ROMMSTATE_OP_FETCH, "both: there newer");
	check(rommstate_plan("b", 9, "c", 5, "a") == ROMMSTATE_OP_SEND, "both: here newer");
	check(rommstate_plan("b", 7, "c", 7, "") == ROMMSTATE_OP_SEND, "never matched, a tie: here");

	memset(h, 0, sizeof h);
	memcpy(h, "DIATOMST", 8);
	h[8] = 2;
	memcpy(h + 16, "mGBA", 4);
	memcpy(h + 80, "0.11-219-e31759b", 16);
	check(rommstate_writer(h, sizeof h, n, sizeof n, v, sizeof v) && !strcmp(n, "mGBA") &&
	      !strcmp(v, "0.11-219-e31759b"), "a version 2 state's writer");
	h[8] = 1;
	check(rommstate_writer(h, 112, n, sizeof n, v, sizeof v), "a version 1 state's writer");
	h[8] = 3;
	check(!rommstate_writer(h, sizeof h, n, sizeof n, v, sizeof v), "a version 3 is not known");
	h[8] = 2;
	check(!rommstate_writer(h, 100, n, sizeof n, v, sizeof v), "too short");
	memcpy(h, "#!RZIPv", 7);
	check(!rommstate_writer(h, sizeof h, n, sizeof n, v, sizeof v), "not a Diatom state");

	check(rommstate_shelf_ok("GBA", "mgba") && rommstate_shelf_ok("PSP", "ppsspp") &&
	      !rommstate_shelf_ok("PICO8", "fake08") && !rommstate_shelf_ok("GBA", "run:x") &&
	      !rommstate_shelf_ok("PORTS", "port"), "which shelves resume through Diatom");
}

/* main.c's, for src/rommopt.c: never a phone here */
bool net_via_phone(void) { return false; }

/* Save Sync's choices as the database gives them back: one kept is itself,
 * none or one out of range is the default (src/rommopt.h) */
static void options(void)
{
	check(rommopt_read(ROMMOPT_BEFORE, -1) == 0, "before: Get the Newest by default");
	check(rommopt_read(ROMMOPT_BEFORE, 1) == 1, "before: Don't Ask RomM kept");
	check(rommopt_read(ROMMOPT_AFTER, 2) == 0, "after: out of range is Send It");
	check(rommopt_read(ROMMOPT_BOTH, -1) == ROMMOPT_BOTH_ASK, "both: Ask Me by default");
	check(rommopt_read(ROMMOPT_BOTH, ROMMOPT_BOTH_ROMM) == ROMMOPT_BOTH_ROMM, "both: Use RomM's kept");
	check(rommopt_read(ROMMOPT_BACKUPS, -1) == 2, "backups: Keep 5 by default");
	check(rommopt_read(ROMMOPT_BACKUPS, 3) == 3, "backups: Keep 10 kept");
	check(rommopt_read(ROMMOPT_BACKUPS, 4) == 2, "backups: out of range is Keep 5");
	check(rommopt_read(ROMMOPT_STATES, -1) == 0, "states: on by default");
	check(rommopt_read(ROMMOPT_PHONE, -1) == ROMMOPT_PHONE_SAVES, "phone: Saves Only by default");
	check(rommopt_choices(ROMMOPT_PHONE) == 3 && rommopt_choices(ROMMOPT_BACKUPS) == 4, "choices");
}

int main(void)
{
	addresses();
	platforms();
	roms();
	files();
	tags();
	token();
	urls();
	errors();
	catalog();
	server_facts();
	states();
	options();
	retroachievements();
	if (!fails) printf("romm-check: addresses, platforms, games, files, shelves, pairing, URLs, failures, the catalog, save states, Save Sync's choices and RetroAchievements\n");
	return fails ? 1 : 0;
}
