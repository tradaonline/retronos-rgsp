/* SPDX-License-Identifier: GPL-3.0-only */
/* A DS state's BIOS against the card's (src/dsbios.h), on this computer, with
 * states made as Diatom makes them (diatom/src/statefile.c, LZ4 and all):
 *
 *   - the hash a state was made with read back, packed (version 2, LZ4) and
 *     not (version 1, and version 2 raw), whatever LZ4 makes of the first
 *     bytes (a run of zeros there is a match, not literals);
 *   - not one: a file that is no Diatom state, a state of another core, one
 *     cut short;
 *   - the card's: DSB_FREEBIOS with no dumps, the dumps' FNV-1a (a vector
 *     made apart, with Python) with both, nothing with one alone or one of
 *     another size, as DSperate refuses to start then;
 *   - a resume made with no dumps refused where there are dumps, and the
 *     other way round; one made with the same dumps not.
 *
 * mk/dsperate-bios-check.sh holds the same to a built core.
 *
 *   build-native/dsbios-check */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../diatom/src/statefile.h"
#include "../src/dsbios.h"

static int failures, checks;

#define CHECK(c, ...) do { \
	checks++; \
	if (!(c)) { \
		failures++; \
		fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
		fprintf(stderr, __VA_ARGS__); \
		fputc('\n', stderr); \
	} \
} while (0)

/* The dumps' hash, from Python: FNV-1a 64 over bios9's 4096 bytes
 * ((i * 7 + 1) & 255) then bios7's 16384 ((i * 13 + 5) & 255) */
#define DUMPS 0x6856d60892dc2383ull

static char scratch[256];

static void put64(unsigned char *p, uint64_t v)
{
	int k;

	for (k = 0; k < 8; k++) p[k] = (unsigned char)(v >> (8 * k));
}

/* A DSperate state as the wrapper serializes it (its length, then DSST,
 * HEAD and the rest, zeros here as most of a real one is), in a Diatom
 * state file: version 2 packed, version 2 raw, or version 1 */
static void make_state(const char *path, uint64_t bios, const char *magic, int how)
{
	size_t n = 300000, len;
	unsigned char *payload = calloc(1, n), *file;
	FILE *f;

	memcpy(payload, &(uint32_t){ (uint32_t)(n - 4) }, 4);
	memcpy(payload + 4, magic, 4);
	memcpy(payload + 8, &(uint32_t){ 4 }, 4);
	memcpy(payload + 12, "HEAD", 4);
	memcpy(payload + 16, &(uint32_t){ 40 }, 4);
	/* the game code and the ROM's identity: zeros, so LZ4 makes a match
	 * inside the first 48 bytes */
	put64(payload + 32, bios);
	put64(payload + 40, 0x1122334455667788ull);
	for (len = 48; len < 4000; len++) payload[len] = (unsigned char)(len * 31);
	file = malloc(SF_HEADER + n);
	sf_header(file, "DSperate", "3.4.1", n);
	memcpy(file + SF_HEADER, payload, n);
	len = SF_HEADER + n;
	if (how == 2) file = sf_pack(file, &len);
	f = fopen(path, "wb");
	if (how == 1) {
		/* version 1: the 112 bytes before the codec, the bytes as they are */
		memcpy(file + 8, &(uint32_t){ 1 }, 4);
		fwrite(file, 1, 112, f);
		fwrite(payload, 1, n, f);
	} else
		fwrite(file, 1, len, f);
	fclose(f);
	free(file);
	free(payload);
}

static void make_dump(const char *dir, const char *name, size_t n, unsigned mul, unsigned add)
{
	char p[512];
	FILE *f;
	size_t i;

	snprintf(p, sizeof p, "%s/%s", dir, name);
	f = fopen(p, "wb");
	for (i = 0; i < n; i++) fputc((int)((i * mul + add) & 0xFF), f);
	fclose(f);
}

int main(void)
{
	char st[512], bios[512], p[560];
	uint64_t id = 0, here = 0;
	bool dumps = true;
	int how;

	snprintf(scratch, sizeof scratch, "/tmp/zyperos-dsbios-check-XXXXXX");
	if (!mkdtemp(scratch)) return 2;
	snprintf(st, sizeof st, "%s/game.auto.state", scratch);
	snprintf(bios, sizeof bios, "%s/Bios", scratch);
	mkdir(bios, 0755);

	for (how = 0; how < 3; how++) {
		make_state(st, DSB_FREEBIOS, "DSST", how);
		id = 0;
		CHECK(dsb_state_bios(st, &id) && id == DSB_FREEBIOS, "%s: the BIOS read back, got %016llx",
		      how == 2 ? "packed" : how == 1 ? "version 1" : "version 2 raw", (unsigned long long)id);
	}
	{
		struct stat s;

		make_state(st, DUMPS, "DSST", 2);
		stat(st, &s);
		CHECK(s.st_size < 120000 && dsb_state_bios(st, &id) && id == DUMPS,
		      "a packed state's (%lld bytes): the dumps' hash", (long long)s.st_size);
	}
	make_state(st, DUMPS, "XXXX", 2);
	CHECK(!dsb_state_bios(st, &id), "another core's state: not one");
	{
		FILE *f = fopen(st, "wb");

		fputs("DIATOMST", f);
		fclose(f);
		CHECK(!dsb_state_bios(st, &id), "a state cut short: not one");
		f = fopen(st, "wb");
		fputs("not a state at all, but long enough to read a header out of, and then some more bytes "
		      "for good measure, past the hundred and twenty that a header is", f);
		fclose(f);
		CHECK(!dsb_state_bios(st, &id), "not a Diatom state");
	}
	snprintf(p, sizeof p, "%s/none.state", scratch);
	CHECK(!dsb_state_bios(p, &id), "no file");

	/* The card's */
	CHECK(dsb_card_bios(bios, &here, &dumps) && here == DSB_FREEBIOS && !dumps, "no dumps: the free BIOS");
	make_dump(bios, "bios9.bin", 4096, 7, 1);
	CHECK(!dsb_card_bios(bios, &here, &dumps), "bios9.bin alone: DSperate does not start");
	make_dump(bios, "bios7.bin", 16384, 13, 5);
	CHECK(dsb_card_bios(bios, &here, &dumps) && here == DUMPS && dumps,
	      "both: their hash, got %016llx", (unsigned long long)here);
	make_dump(bios, "bios7.bin", 16000, 13, 5);
	CHECK(!dsb_card_bios(bios, &here, &dumps), "a bios7.bin of another size: DSperate does not start");
	make_dump(bios, "bios7.bin", 16384, 13, 5);

	/* Refused or not: the state's against the card's */
	make_state(st, DSB_FREEBIOS, "DSST", 2);
	CHECK(dsb_state_bios(st, &id) && dsb_card_bios(bios, &here, &dumps) && id != here,
	      "a resume made with no dumps, on a card with dumps: refused");
	make_state(st, DUMPS, "DSST", 2);
	CHECK(dsb_state_bios(st, &id) && dsb_card_bios(bios, &here, &dumps) && id == here,
	      "one made with these dumps: it loads");
	snprintf(p, sizeof p, "%s/bios9.bin", bios);
	unlink(p);
	snprintf(p, sizeof p, "%s/bios7.bin", bios);
	unlink(p);
	CHECK(dsb_state_bios(st, &id) && dsb_card_bios(bios, &here, &dumps) && id != here,
	      "one made with dumps, on a card with none: refused");

	{
		char cmd[300];

		snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch);
		if (system(cmd)) { }
	}
	if (failures) {
		fprintf(stderr, "dsbios-check: %d of %d failed\n", failures, checks);
		return 1;
	}
	printf("dsbios-check: %d checks passed\n", checks);
	return 0;
}
