/* SPDX-License-Identifier: GPL-3.0-only */
/* rommstate.h's pure parts: names, the server's row, its time, the plan and
 * a state's writer. No request, no file, no SDL: tools/romm-check.c holds
 * them. */
#include "rommstate.h"

#include "rajson.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool rommstate_shelf_ok(const char *tag, const char *core)
{
	/* Not Diatom's: a standalone program's, a port's, and the shelves whose
	 * games run on one (src/rommsave.c names the same, less the PSP, whose
	 * battery save is its own SAVEDATA but whose state is Diatom's) */
	static const char *const NOT[] = { "PICO8", "OPENBOR", "PRT", "SCUMMVM", "DOOM" };
	size_t i;

	if (!tag || !core || !*core || !strncmp(core, "run:", 4) || !strcmp(core, "port"))
		return false;
	for (i = 0; i < sizeof NOT / sizeof NOT[0]; i++)
		if (!strcmp(tag, NOT[i])) return false;
	return true;
}

bool rommstate_names(const char *core, char *emu, size_t en, char *file, size_t fn)
{
	const char *c;

	if (!core || !*core) return false;
	/* A core's file name is lower case, digits and underscores; anything
	 * else RomM's folder check (is_emulator_folder_name) might change */
	for (c = core; *c; c++)
		if (!(islower((unsigned char)*c) || isdigit((unsigned char)*c) || *c == '_')) return false;
	return snprintf(emu, en, "retronos-%s", core) < (int)en &&
	       snprintf(file, fn, "retronos-%s.auto.state", core) < (int)fn;
}

time_t rommstate_time(const char *iso)
{
	int y, mo, d, h, mi, s, n = 0;
	struct tm tm;
	const char *z;
	long off = 0;
	time_t t;

	if (!iso || sscanf(iso, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &s, &n) != 6 || !n)
		return 0;
	z = iso + n;
	if (*z == '.') for (z++; isdigit((unsigned char)*z); z++) {}
	if (*z == '+' || *z == '-') {
		int oh, om;

		if (sscanf(z + 1, "%2d:%2d", &oh, &om) != 2) return 0;
		off = (oh * 3600L + om * 60L) * (*z == '-' ? -1 : 1);
	} else if (*z != 'Z' && *z != '\0') {
		return 0;
	}
	memset(&tm, 0, sizeof tm);
	tm.tm_year = y - 1900;
	tm.tm_mon = mo - 1;
	tm.tm_mday = d;
	tm.tm_hour = h;
	tm.tm_min = mi;
	tm.tm_sec = s;
	t = timegm(&tm);
	return t == (time_t)-1 ? 0 : t - off;
}

bool rommstate_read_row(const char *json, size_t len, const char *file, rommstate_row *out)
{
	jsv root, it = { 0 }, e, v, shot;

	memset(out, 0, sizeof *out);
	if (!json || !file) return false;
	root = js_root(json, len);
	while (js_next(root, &it, &e)) {
		char name[256], when[48] = "";

		if (!js_member(e, "file_name", &v) || !js_str(v, name, sizeof name) || strcmp(name, file))
			continue;
		if (!js_member(e, "id", &v) || (out->id = js_int(v)) <= 0) continue;
		if (js_member(e, "content_hash", &v)) js_str(v, out->md5, sizeof out->md5);
		if (js_member(e, "file_size_bytes", &v)) out->bytes = js_int(v);
		if (js_member(e, "updated_at", &v)) js_str(v, when, sizeof when);
		out->updated = rommstate_time(when);
		if (js_member(e, "screenshot", &shot) && js_member(shot, "download_path", &v))
			js_str(v, out->shot, sizeof out->shot);
		/* A path on this server, nothing else: it is fetched with the token */
		if (out->shot[0] != '/') out->shot[0] = '\0';
		return true;
	}
	return false;
}

rommstate_op rommstate_plan(const char *here_md5, time_t here_time,
                            const char *server_md5, time_t server_time, const char *last)
{
	bool here = here_md5 && *here_md5, there = server_md5 && *server_md5;
	bool here_new, there_new;

	if (!here && !there) return ROMMSTATE_OP_NOTHING;
	if (!there) return ROMMSTATE_OP_SEND;
	if (!here) return ROMMSTATE_OP_FETCH;
	if (!strcmp(here_md5, server_md5)) return ROMMSTATE_OP_NOTHING;
	if (!last) last = "";
	here_new = strcmp(here_md5, last) != 0;
	there_new = strcmp(server_md5, last) != 0;
	if (here_new && !there_new) return ROMMSTATE_OP_SEND;
	if (there_new && !here_new) return ROMMSTATE_OP_FETCH;
	/* Both moved (or they never matched): the later one, this one on a tie */
	return server_time > here_time ? ROMMSTATE_OP_FETCH : ROMMSTATE_OP_SEND;
}

bool rommstate_writer(const unsigned char *head, size_t n, char *name, size_t nn,
                      char *ver, size_t vn)
{
	unsigned v;

	/* diatom/src/statefile.h: magic 8, version 4 (little-endian), payload
	 * 4, core_name 64, core_version 32; the same in versions 1 and 2 */
	if (!head || n < 112 || memcmp(head, "DIATOMST", 8)) return false;
	v = head[8] | head[9] << 8 | head[10] << 16 | (unsigned)head[11] << 24;
	if (v != 1 && v != 2) return false;
	snprintf(name, nn, "%.*s", 64, (const char *)head + 16);
	snprintf(ver, vn, "%.*s", 32, (const char *)head + 80);
	return name[0] != '\0';
}
