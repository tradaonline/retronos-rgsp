/* A built Beetle SuperGrafx core, loaded and run as Diatom runs it
 * (mk/mednafen_supergrafx-check.sh, which mk/build-small-cores.sh runs on the
 * core it builds, before it is installed).
 *
 * Beetle SuperGrafx is the PC Engine shelf's second core, for the
 * SuperGrafx, which Beetle PCE Fast leaves out. This boots a HuCard it writes
 * itself (no game needed), whose code maps the console's RAM and counts in
 * its first byte for ever, and holds:
 *
 *   - the core names itself "Beetle SuperGrafx", the name src/corestate.c
 *     keeps for it (a resume point is one core's own), and wants the game's
 *     path;
 *   - the card named .sgx runs as a SuperGrafx game: the console's RAM is
 *     the SuperGrafx's 32 KB (mednafen/pce_fast/pce.cpp at the pin, IsSGX),
 *     and the same card named .pce as a PC Engine's, 8 KB, which is how a
 *     .sgx on the shelf is told from a HuCard, with the core's options at
 *     their defaults as Diatom gives them (its Force SuperGrafx off);
 *   - the CPU runs it: the count moves while frames are run, 60 of them,
 *     each a picture;
 *   - a state saved, the game run on, the state loaded: the count is the
 *     saved one.
 *
 *   sgx-check core.so workdir sgx|pce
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

static char sysdir[512], savedir[512];
static int fails, frames, width, height;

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
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;

		/* The core's own default for it (libretro_core_options.h), which
		 * Diatom answers for a key the player never set. Unanswered, the
		 * core keeps the true of mednafen/settings.cpp and plays every
		 * game as a SuperGrafx one. */
		if (!strcmp(v->key, "sgx_forcesgx")) { v->value = "disabled"; return true; }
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
static void audio1(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio(const int16_t *d, size_t f) { (void)d; return f; }
static void poll_(void) {}
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

/* An 8 KB HuCard. At reset the HuC6280 has bank 0 at $E000, whose last two
 * bytes are the reset vector, $E000. There:
 *
 *   78        sei
 *   A9 F8     lda #$F8        the console's RAM, bank $F8,
 *   53 02     tam #$02        at $2000 (MPR1)
 *   EE 00 20  inc $2000       its first byte counted
 *   80 FB     bra -5          for ever
 */
static int write_card(const char *path)
{
	static const uint8_t code[] = { 0x78, 0xA9, 0xF8, 0x53, 0x02, 0xEE, 0x00, 0x20, 0x80, 0xFB };
	static uint8_t rom[8192];
	FILE *f;

	memcpy(rom, code, sizeof code);
	rom[0x1FFE] = 0x00;
	rom[0x1FFF] = 0xE0;
	f = fopen(path, "wb");
	if (!f || fwrite(rom, 1, sizeof rom, f) != sizeof rom) return -1;
	return fclose(f);
}

int main(int argc, char **argv)
{
	char card[512];
	void *h;
	struct retro_game_info game;
	struct retro_system_info si;
	uint8_t *ram, *state, c0, c1, saved;
	size_t i, n;
	int sgx;

	if (argc != 4 || (strcmp(argv[3], "sgx") && strcmp(argv[3], "pce"))) {
		fprintf(stderr, "usage: %s core.so workdir sgx|pce\n", argv[0]);
		return 2;
	}
	sgx = !strcmp(argv[3], "sgx");
	snprintf(sysdir, sizeof sysdir, "%s/system", argv[2]);
	snprintf(savedir, sizeof savedir, "%s/saves", argv[2]);
	snprintf(card, sizeof card, "%s/count.%s", argv[2], argv[3]);
	mkdir(sysdir, 0755);
	mkdir(savedir, 0755);
	if (write_card(card)) { perror(card); return 2; }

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
	printf("%s %s, count.%s\n", si.library_name, si.library_version, argv[3]);
	check(!strcmp(si.library_name, "Beetle SuperGrafx"),
	      "it names itself \"%s\", as src/corestate.c keeps it", si.library_name);
	check(si.need_fullpath, "it wants the game's path (Diatom stages a zipped game for it)");

	memset(&game, 0, sizeof game);
	game.path = card;
	if (!retro_load_game(&game)) { printf("  FAIL the core did not load the card\n"); return 1; }

	n = retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
	check(n == (sgx ? 32768u : 8192u), "named .%s it is %s: %zu bytes of RAM", argv[3],
	      sgx ? "a SuperGrafx game" : "a PC Engine game", n);
	ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	if (!ram) { printf("  FAIL no RAM from the core\n"); return 1; }

	retro_run();
	c0 = ram[0];
	for (i = 0; i < 59; i++) retro_run();
	c1 = ram[0];
	check(frames == 60 && width > 0 && height > 0, "60 frames drawn, %dx%d", width, height);
	check(c1 != c0, "the CPU runs the card: its count is %u, 59 frames later %u", c0, c1);

	n = retro_serialize_size();
	state = n ? malloc(n) : NULL;
	if (!state || !retro_serialize(state, n)) { printf("  FAIL no state\n"); return 1; }
	saved = ram[0];
	for (i = 0; i < 30; i++) retro_run();
	check(retro_unserialize(state, n) && ram[0] == saved,
	      "a state saved at %u, 30 frames on, loaded: %u again", saved, ram[0]);
	free(state);

	retro_unload_game();
	retro_deinit();
	printf(fails ? "%d FAILED\n" : "all ok\n", fails);
	return fails != 0;
}
