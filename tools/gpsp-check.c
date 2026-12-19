/* A built gpSP core, loaded and run as Diatom runs it (mk/gpsp-check.sh,
 * which mk/build-small-cores.sh runs on the gpSP it builds, before it is
 * installed).
 *
 * gpSP is the Game Boy Advance shelf's second core, for its ARMv8 dynarec:
 * the build is platform=arm64, and the plain platform=unix build has no
 * dynarec on aarch64 at all (the core's Makefile turns it on there for x86
 * alone), so a build that lost it would still load and play, at an
 * interpreter's speed. This boots a cartridge it writes itself
 * (tools/gpsp-check.s: no game needed), whose code counts VBlanks in IWRAM,
 * copies SRAM's first byte to EWRAM and writes a byte to SRAM, and holds:
 *
 *   - the core names itself "gpSP", the name src/corestate.c keeps for it
 *     (a resume point is one core's own), and wants the game's path;
 *   - its JIT cache is mapped (no "Failed to map the JIT translation
 *     cache" from the core, and a read-write-execute mapping of the cache's
 *     size in /proc/self/maps), and after a second of the game it holds
 *     code: the dynarec ran the cartridge, not the interpreter;
 *   - a frame a call: 240x160 pictures, and 60 frames add 60 to the count;
 *   - SRAM as a frontend loads a battery save into it, the way Diatom puts
 *     an .srm of any size at its start (diatom/src/save.c): the game reads
 *     the byte put there, and its own save is in the core's save RAM;
 *   - its memory map (SET_MEMORY_MAPS), which Diatom's achievements read
 *     the console's RAM through: IWRAM at 0x03000000 and EWRAM at
 *     0x02000000 are the game's live memory;
 *   - a state saved, the game run on, the state loaded: the count is the
 *     saved one, and 60 frames on it is 60 more.
 *
 * Exit 0 when all hold. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "libretro.h"

/* gpsp_config.h at the pin: the ROM and RAM translation caches, one mapping */
#define JIT_CACHE_SIZE (1024 * 1024 * 10 + 1024 * 512)

static char sysdir[512], savedir[512];
static int fails, frames, width, height, jit_failed;
static long samples;
static struct retro_memory_descriptor maps[16];
static unsigned nmaps;

static void check(int ok, const char *fmt, ...)
{
	va_list a;

	printf(ok ? "  ok   " : "  FAIL ");
	va_start(a, fmt);
	vprintf(fmt, a);
	va_end(a);
	printf("\n");
	if (!ok) fails++;
}

static void core_log(enum retro_log_level l, const char *fmt, ...)
{
	char line[512];
	va_list a;

	(void)l;
	va_start(a, fmt);
	vsnprintf(line, sizeof line, fmt, a);
	va_end(a);
	if (strstr(line, "Failed to map the JIT translation cache")) jit_failed = 1;
	printf("    core: %s", line);
	if (!strchr(line, '\n')) printf("\n");
}

static bool env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = sysdir; return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:   *(const char **)data = savedir; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = core_log;
		return true;
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
		const struct retro_memory_map *m = data;

		nmaps = m->num_descriptors < 16 ? m->num_descriptors : 16;
		memcpy(maps, m->descriptors, nmaps * sizeof maps[0]);
		return true;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;

		/* What ZyperOS sends (src/coreopts.c); the dynarec and the sound's
		 * rate are the core's own defaults, which Diatom answers with a
		 * key the player never set */
		if (!strcmp(v->key, "gpsp_drc")) { v->value = "enabled"; return true; }
		if (!strcmp(v->key, "gpsp_sound_rate")) { v->value = "32768"; return true; }
		if (!strcmp(v->key, "gpsp_frameskip")) { v->value = "auto"; return true; }
		if (!strcmp(v->key, "gpsp_rtc_time_source")) { v->value = "system"; return true; }
		return false;
	}
	default: return false;
	}
}

static void video(const void *d, unsigned w, unsigned h, size_t p)
{
	(void)d; (void)p;
	frames++;
	width = (int)w;
	height = (int)h;
}
static void audio1(int16_t l, int16_t r) { (void)l; (void)r; samples++; }
static size_t audio(const int16_t *d, size_t f) { (void)d; samples += (long)f; return f; }
static void poll_(void) {}
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

/* tools/gpsp-check.s, assembled */
static const uint32_t PROGRAM[] = {
	0xE3A00403, 0xE3A01000, 0xE5801000, 0xE3A04402, 0xE3A0540E, 0xE5D56000, 0xE5C46000, 0xE3A0605A,
	0xE5C56001, 0xE59F2024, 0xE1D230B0, 0xE3130001, 0x1AFFFFFC, 0xE1D230B0, 0xE3130001, 0x0AFFFFFC,
	0xE5901000, 0xE2811001, 0xE5801000, 0xEAFFFFF5, 0x04000004,
};

/* A cartridge: its first word a branch past the header to the program, the
 * header's title, code, fixed byte and checksum, and the SDK's "SRAM_V"
 * string, by which gpSP takes its save to be SRAM. No Nintendo logo: the
 * core boots the game, not the BIOS. */
static int write_rom(const char *path)
{
	static uint8_t rom[0x1000];
	unsigned sum = 0;
	FILE *f;
	size_t i;

	put32(rom, 0xEA00002E);                       /* b 0x080000C0 */
	memcpy(rom + 0xA0, "ZYPEROS GPSP", 12);
	memcpy(rom + 0xAC, "ZGPS01", 6);
	rom[0xB2] = 0x96;
	for (i = 0xA0; i < 0xBD; i++) sum += rom[i];
	rom[0xBD] = (uint8_t)(-(int)sum - 0x19);
	for (i = 0; i < sizeof PROGRAM / 4; i++) put32(rom + 0xC0 + 4 * i, PROGRAM[i]);
	memcpy(rom + 0x800, "SRAM_V113", 9);
	f = fopen(path, "wb");
	if (!f || fwrite(rom, 1, sizeof rom, f) != sizeof rom) return -1;
	return fclose(f);
}

/* Where the map puts a console address, as rcheevos reads it */
static uint8_t *mapped(uint32_t addr)
{
	unsigned i;

	for (i = 0; i < nmaps; i++)
		if (addr >= maps[i].start && addr - maps[i].start < maps[i].len && maps[i].ptr)
			return (uint8_t *)maps[i].ptr + maps[i].offset + (addr - maps[i].start);
	return NULL;
}

/* The read-write-execute mapping of the JIT cache's size, NULL for none */
static const uint8_t *jit_cache(void)
{
	FILE *f = fopen("/proc/self/maps", "r");
	char line[512];
	const uint8_t *at = NULL;

	if (!f) return NULL;
	while (!at && fgets(line, sizeof line, f)) {
		unsigned long lo, hi;
		char perms[8];

		if (sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) == 3 &&
		    !strncmp(perms, "rwx", 3) && hi - lo == JIT_CACHE_SIZE)
			at = (const uint8_t *)lo;
	}
	fclose(f);
	return at;
}

static uint32_t count_now(void)
{
	uint32_t c = 0;
	uint8_t *p = mapped(0x03000000);

	if (p) memcpy(&c, p, 4);
	return c;
}

int main(int argc, char **argv)
{
	char rom[512];
	void *h;
	struct retro_game_info game;
	struct retro_system_info si;
	uint8_t *sram, *ewram, *state;
	const uint8_t *jit;
	size_t i, n, code;
	uint32_t c0, c1;

	if (argc != 3) {
		fprintf(stderr, "usage: %s core.so workdir\n", argv[0]);
		return 2;
	}
	snprintf(sysdir, sizeof sysdir, "%s/system", argv[2]);
	snprintf(savedir, sizeof savedir, "%s/saves", argv[2]);
	snprintf(rom, sizeof rom, "%s/count.gba", argv[2]);
	mkdir(sysdir, 0755);   /* empty: no gba_bios.bin, so its built-in BIOS */
	mkdir(savedir, 0755);
	if (write_rom(rom)) { perror(rom); return 2; }

	h = dlopen(argv[1], RTLD_NOW);
	if (!h) { printf("  FAIL dlopen: %s\n", dlerror()); return 1; }
#define SYM(ret, name, args) ret (*name)args = (ret (*)args)dlsym(h, #name); \
	if (!name) { printf("  FAIL no %s in the core\n", #name); return 1; }
	SYM(void, retro_set_environment, (retro_environment_t))
	SYM(void, retro_set_video_refresh, (retro_video_refresh_t))
	SYM(void, retro_set_audio_sample, (retro_audio_sample_t))
	SYM(void, retro_set_audio_sample_batch, (retro_audio_sample_batch_t))
	SYM(void, retro_set_input_poll, (retro_input_poll_t))
	SYM(void, retro_set_input_state, (retro_input_state_t))
	SYM(void, retro_get_system_info, (struct retro_system_info *))
	SYM(void, retro_init, (void))
	SYM(bool, retro_load_game, (const struct retro_game_info *))
	SYM(void, retro_run, (void))
	SYM(void, retro_unload_game, (void))
	SYM(void, retro_deinit, (void))
	SYM(size_t, retro_serialize_size, (void))
	SYM(bool, retro_serialize, (void *, size_t))
	SYM(bool, retro_unserialize, (const void *, size_t))
	SYM(void *, retro_get_memory_data, (unsigned))
	SYM(size_t, retro_get_memory_size, (unsigned))

	retro_set_environment(env);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio1);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll_);
	retro_set_input_state(input);
	retro_init();
	retro_get_system_info(&si);
	printf("%s %s\n", si.library_name, si.library_version);
	check(!strcmp(si.library_name, "gpSP"), "it names itself \"%s\", as src/corestate.c keeps it",
	      si.library_name);
	check(si.need_fullpath, "it wants the game's path (Diatom stages a zipped game for it)");

	memset(&game, 0, sizeof game);
	game.path = rom;
	if (!retro_load_game(&game)) { printf("  FAIL the core did not load the cartridge\n"); return 1; }

	/* An .srm as Diatom loads one, at the start of the core's save RAM */
	sram = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	if (!sram || !n) { printf("  FAIL no save RAM from the core\n"); return 1; }
	sram[0] = 0xA5;

	for (i = 0; i < 60; i++) retro_run();
	jit = jit_cache();
	check(!jit_failed && jit != NULL, "its JIT cache is mapped read-write-execute (%u bytes)",
	      JIT_CACHE_SIZE);
	for (code = 0, i = 0; jit && i < JIT_CACHE_SIZE; i++) code += jit[i] != 0;
	check(code > 0, "after a second of the game it holds code (%zu bytes): the dynarec ran it", code);
	check(frames == 60 && width == 240 && height == 160, "60 frames drawn, %dx%d", width, height);
	check(samples > 32000 && samples < 34000, "a second of sound at 32768 Hz, %ld samples", samples);

	ewram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	check(nmaps >= 2 && mapped(0x03000000) && mapped(0x02000000),
	      "a memory map with IWRAM at 0x03000000 and EWRAM at 0x02000000 (%u descriptors)", nmaps);
	check(ewram && mapped(0x02000000) == ewram, "EWRAM in the map is its system RAM");
	check(ewram && ewram[0] == 0xA5, "the game read the byte put at the start of save RAM (0x%02X)",
	      ewram ? ewram[0] : 0);
	check(sram[1] == 0x5A && n == 0x20000, "its own save is in the save RAM (0x%02X), %zu bytes of it",
	      sram[1], n);

	c0 = count_now();
	for (i = 0; i < 60; i++) retro_run();
	c1 = count_now();
	check(c0 > 0 && c1 == c0 + 60, "IWRAM through the map is live: 60 frames took the count from %u to %u",
	      c0, c1);

	n = retro_serialize_size();
	state = n ? malloc(n) : NULL;
	if (!state || !retro_serialize(state, n)) { printf("  FAIL no state\n"); return 1; }
	for (i = 0; i < 30; i++) retro_run();
	check(retro_unserialize(state, n) && count_now() == c1,
	      "a state saved at %u, 30 frames on, loaded: %u again", c1, count_now());
	for (i = 0; i < 60; i++) retro_run();
	check(count_now() == c1 + 60, "60 frames on from the state: %u", count_now());
	free(state);

	retro_unload_game();
	retro_deinit();
	printf(fails ? "%d FAILED\n" : "all ok\n", fails);
	return fails != 0;
}
