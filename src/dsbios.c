/* SPDX-License-Identifier: GPL-3.0-only */
/* A DS state's BIOS against the card's (src/dsbios.h) */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "dsbios.h"

/* diatom/src/statefile.h: "DIATOMST", version, payload, core name (64),
 * core version (32), then in version 2 the codec and the stored length */
#define SF_V1     112u
#define SF_V2     120u
#define SF_LZ4    1u
#define HEAD_N    48u          /* through the BIOS's hash */
#define BIOS_AT   32u          /* in the payload: length 4, DSST 4, version 4, HEAD 4, size 4, code 4, ROM 8 */

#define FNV_BASIS 1469598103934665603ull
#define FNV_PRIME 1099511628211ull

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The first `want` bytes an LZ4 block makes (lz4's block format: a token,
 * its literals, a two-byte offset back and a match, again), from the
 * block's first `n` bytes; how many it made */
static size_t lz4_prefix(const uint8_t *in, size_t n, uint8_t *out, size_t want)
{
	size_t i = 0, o = 0;

	while (i < n && o < want) {
		unsigned tok = in[i++], b;
		size_t lit = tok >> 4, m, off;

		if (lit == 15)
			do {
				if (i >= n) return o;
				b = in[i++];
				lit += b;
			} while (b == 255);
		for (; lit; lit--) {
			if (i >= n) return o;
			if (o < want) out[o] = in[i];
			o++;
			i++;
			if (o >= want) return want;
		}
		if (i + 2 > n) return o;
		off = (size_t)in[i] | (size_t)in[i + 1] << 8;
		i += 2;
		if (!off || off > o) return o;
		m = (tok & 15u) + 4;
		if ((tok & 15u) == 15)
			do {
				if (i >= n) return o;
				b = in[i++];
				m += b;
			} while (b == 255);
		for (; m && o < want; m--, o++) out[o] = out[o - off];
	}
	return o < want ? o : want;
}

bool dsb_state_bios(const char *state_path, uint64_t *id)
{
	uint8_t file[SF_V2 + 4096], head[HEAD_N];
	size_t got, at, made;
	uint32_t version, codec = 0;
	FILE *f;
	int k;

	if (!state_path || !id || !(f = fopen(state_path, "rb"))) return false;
	got = fread(file, 1, sizeof file, f);
	fclose(f);
	if (got < SF_V1 || memcmp(file, "DIATOMST", 8)) return false;
	version = le32(file + 8);
	if (version == 1) at = SF_V1;
	else if (version == 2 && got >= SF_V2) {
		at = SF_V2;
		codec = le32(file + 112);
	} else
		return false;
	if (codec == SF_LZ4) made = lz4_prefix(file + at, got - at, head, sizeof head);
	else if (codec == 0) {
		made = got - at < sizeof head ? got - at : sizeof head;
		memcpy(head, file + at, made);
	} else
		return false;
	if (made < sizeof head || memcmp(head + 4, "DSST", 4) || memcmp(head + 12, "HEAD", 4)) return false;
	*id = 0;
	for (k = 7; k >= 0; k--) *id = *id << 8 | head[BIOS_AT + (unsigned)k];
	return true;
}

/* A dump of exactly `size` bytes into the hash; false when it is not that */
static bool hash_dump(const char *path, size_t size, uint64_t *h)
{
	uint8_t buf[16384];
	FILE *f = fopen(path, "rb");
	size_t got, i;
	int extra;

	if (!f) return false;
	got = fread(buf, 1, size, f);
	extra = fgetc(f);
	fclose(f);
	if (got != size || extra != EOF) return false;
	for (i = 0; i < size; i++) *h = (*h ^ buf[i]) * FNV_PRIME;
	return true;
}

bool dsb_card_bios(const char *dir, uint64_t *id, bool *dumps)
{
	char p9[1024], p7[1024];
	bool have9, have7;
	uint64_t h = FNV_BASIS;

	if (!dir || !id) return false;
	snprintf(p9, sizeof p9, "%s/bios9.bin", dir);
	snprintf(p7, sizeof p7, "%s/bios7.bin", dir);
	/* There as DSperate's wrapper finds it: a file it can open */
	have9 = access(p9, R_OK) == 0;
	have7 = access(p7, R_OK) == 0;
	if (dumps) *dumps = have9 && have7;
	if (!have9 && !have7) {
		*id = DSB_FREEBIOS;
		return true;
	}
	if (have9 != have7 || !hash_dump(p9, 4096, &h) || !hash_dump(p7, 16384, &h)) return false;
	*id = h;
	return true;
}
