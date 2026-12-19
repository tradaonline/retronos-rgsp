/* SPDX-License-Identifier: MPL-2.0 */
/* Does a RetroAchievements address reach the byte it is supposed to?
 *
 * Achievements moved into Diatom on the strength of one claim: that
 * conditions compare against the PREVIOUS FRAME, so only something running at
 * frame rate can evaluate them. This is that claim, executed. It runs a real
 * condition out of Blaster Master's set through the vendored runtime, against
 * memory laid out by src/cheevos.c, and checks that it fires on the frame it
 * should and not on the frame before.
 *
 * It is offline and takes no core and no ROM: the "console" here is two byte
 * arrays. That is the point - the mapping is a pure function of what a core
 * declares, so it can be tested without one, and a test that needs hardware is
 * a test that stops being run.
 *
 * Build and run:  make check-cheevos
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cheevos.h"
#include "diatom.h"

#include "rc_consoles.h"
#include "rc_runtime.h"

/* cheevos.c logs through the port. Tests have no port, so this is it. */
void diatom_port_log(diatom_log_level lvl, const char *msg)
{
	static const char *n[] = { "DEBUG", "INFO", "WARN", "ERROR" };
	printf("    [%s] %s\n", n[lvl], msg);
}

/* cheevos.c reports to the launcher through this. Captured rather than
 * discarded, because what reaches the launcher IS the feature: an achievement
 * that fires and is not reported has not happened. */
#define CAP_LINES 4096
static char g_cap[CAP_LINES][192];
static int  g_ncap;

void diatom_proto_send(const char *fmt, ...)
{
	va_list ap;

	if (g_ncap >= CAP_LINES) return;
	va_start(ap, fmt);
	vsnprintf(g_cap[g_ncap], sizeof g_cap[0], fmt, ap);
	va_end(ap);
	g_ncap++;
}

static void sent_clear(void) { g_ncap = 0; }

static int sent(const char *line)
{
	int i;
	for (i = 0; i < g_ncap; i++)
		if (!strcmp(g_cap[i], line)) return 1;
	return 0;
}

static const char *sent_starting(const char *prefix)
{
	int i;
	for (i = 0; i < g_ncap; i++)
		if (!strncmp(g_cap[i], prefix, strlen(prefix))) return g_cap[i];
	return NULL;
}

static int sent_count(const char *prefix)
{
	int i, n = 0;
	for (i = 0; i < g_ncap; i++)
		if (!strncmp(g_cap[i], prefix, strlen(prefix))) n++;
	return n;
}

/* The progress lines' clock, moved by the checks */
static uint64_t g_fake_ms;
static uint64_t fake_ms(void) { return g_fake_ms; }

static int failures;

#define CHECK(cond, ...)                                                      \
	do {                                                                      \
		if (!(cond)) {                                                        \
			printf("  FAIL: ");                                               \
			printf(__VA_ARGS__);                                              \
			printf("\n        at %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
			failures++;                                                       \
		}                                                                     \
	} while (0)

/* ---- a console made of two arrays ---------------------------------------- */

static uint8_t g_ram[0x800];     /* NES work RAM */
static uint8_t g_sram[0x2000];   /* cartridge RAM */

static int mem_calls;          /* so a test can assert the core was NOT asked */

/* PPSSPP's way: no memory at all until its boot, some frames into the game
 * (mem_none); and, for the moved case, system RAM somewhere else after it */
static bool     mem_none;
static uint8_t *mem_ram = g_ram;

static void *mem_data(unsigned id)
{
	mem_calls++;
	if (mem_none) return NULL;
	if (id == RETRO_MEMORY_SYSTEM_RAM) return mem_ram;
	if (id == RETRO_MEMORY_SAVE_RAM)   return g_sram;
	return NULL;
}

static size_t mem_size(unsigned id)
{
	if (mem_none) return 0;
	if (id == RETRO_MEMORY_SYSTEM_RAM) return sizeof g_ram;
	if (id == RETRO_MEMORY_SAVE_RAM)   return sizeof g_sram;
	return 0;
}

static diatom_core g_core;

static void console_reset(void)
{
	memset(g_ram, 0, sizeof g_ram);
	memset(g_sram, 0, sizeof g_sram);
	memset(&g_core, 0, sizeof g_core);
	g_core.get_memory_data = mem_data;
	g_core.get_memory_size = mem_size;
	/* This stub stands in for a core with content loaded, and says so: nothing
	 * may ask a core for its memory otherwise. See the test below. */
	g_core.game_loaded = true;
	mem_calls = 0;
	mem_none = false;
	mem_ram = g_ram;

	diatom_cheevos_reset();
	diatom_cheevos_set_console(RC_CONSOLE_NINTENDO);
	sent_clear();
}

/* A set file, written where the loader will actually have to read one. */
static char g_set_path[128];

static void write_set(const char *body)
{
	FILE *f;

	if (!g_set_path[0])
		snprintf(g_set_path, sizeof g_set_path,
		         "/tmp/diatom-cheevos-test-%ld.set", (long)getpid());
	f = fopen(g_set_path, "w");
	if (!f) { printf("  FAIL: cannot write %s\n", g_set_path); failures++; return; }
	fputs(body, f);
	fclose(f);
}

/* ---- 1. no memory map: system RAM, then cartridge RAM --------------------- */

/* The NES' RetroAchievements space is $0000-$FFFF laid out by rc_consoles.h:
 * 2KB of work RAM, three mirrors of it, the PPU and APU registers, cartridge
 * space, 8KB of cartridge RAM at $6000, then ROM. With no map from the core,
 * only the two blocks retro_get_memory_data can return are reachable; the
 * rest has to become holes of exactly the right size, or every address after
 * the first hole is wrong. */
static void test_unmapped(void)
{
	printf("  no memory map, NES:\n");
	console_reset();
	CHECK(diatom_cheevos_resolve(&g_core) == 0x800 + 0x2000,
	      "expected 0x2800 readable bytes");
	CHECK(diatom_cheevos_total_bytes() == 0x10000,
	      "the NES address space is 64KB; got 0x%zx", diatom_cheevos_total_bytes());

	/* work RAM, mirrors, cartridge RAM, ROM */
	CHECK(diatom_cheevos_span_count() == 4,
	      "expected 4 spans; got %d", diatom_cheevos_span_count());

	g_ram[0x6f3]  = 0x5a;
	g_sram[0]     = 0x11;
	g_sram[0x1fff] = 0x22;

	CHECK(diatom_cheevos_peek(0x06f3, 1, NULL) == 0x5a, "work RAM is not at $06f3");
	CHECK(diatom_cheevos_peek(0x6000, 1, NULL) == 0x11, "cartridge RAM is not at $6000");
	CHECK(diatom_cheevos_peek(0x7fff, 1, NULL) == 0x22, "cartridge RAM ends in the wrong place");

	/* $0800 is a mirror of $0000 on real hardware, but the core has not said
	 * so, and guessing would be inventing data. */
	g_ram[0] = 0x99;
	CHECK(diatom_cheevos_peek(0x0800, 1, NULL) == 0,
	      "an unmapped mirror must read as nothing, not as a guess");
	CHECK(diatom_cheevos_peek(0x8000, 1, NULL) == 0, "ROM is not mapped and must read 0");

	/* Little-endian, whatever the console is. */
	g_ram[0x10] = 0x34;
	g_ram[0x11] = 0x12;
	CHECK(diatom_cheevos_peek(0x0010, 2, NULL) == 0x1234, "16-bit read is not little-endian");

	/* A read that runs off the end of a span into a hole is not a short
	 * read: it is no read at all. */
	CHECK(diatom_cheevos_peek(0x07ff, 2, NULL) == 0,
	      "a read spanning into a hole must fail whole");
}

/* ---- 2. with a memory map: mirrors resolve -------------------------------- */

/* What an NES core declares when it describes its bus properly. `select`
 * $E000 claims $0000-$1FFF; `disconnect` $1800 says address lines 11 and 12
 * are not wired to the 2KB chip, which is exactly why the NES mirrors its work
 * RAM four times. */
static const struct retro_memory_descriptor NES_DESC[] = {
	{ RETRO_MEMDESC_SYSTEM_RAM, g_ram, 0, 0x0000, 0xE000, 0x1800, 0x0800, "RAM" },
	{ RETRO_MEMDESC_SAVE_RAM,   g_sram, 0, 0x6000, 0,      0,      0x2000, "SRAM" },
};

static void test_mapped(void)
{
	struct retro_memory_map mm;

	printf("  with a memory map, NES:\n");
	console_reset();
	mm.descriptors = NES_DESC;
	mm.num_descriptors = sizeof NES_DESC / sizeof NES_DESC[0];
	diatom_cheevos_note_map(&mm);

	CHECK(diatom_cheevos_resolve(&g_core) == 0x2000 + 0x2000,
	      "the mirrors should be readable now: 8KB of RAM views plus 8KB of SRAM");
	CHECK(diatom_cheevos_total_bytes() == 0x10000, "still a 64KB address space");

	g_ram[0x6f3] = 0x5a;
	g_ram[0]     = 0x99;

	CHECK(diatom_cheevos_peek(0x06f3, 1, NULL) == 0x5a, "work RAM is not at $06f3");
	CHECK(diatom_cheevos_peek(0x0800, 1, NULL) == 0x99, "mirror at $0800 does not follow $0000");
	CHECK(diatom_cheevos_peek(0x16f3, 1, NULL) == 0x5a, "mirror at $16f3 does not follow $06f3");
	CHECK(diatom_cheevos_peek(0x1ef3, 1, NULL) == 0x5a, "mirror at $1ef3 does not follow $06f3");

	/* The registers at $2000 are outside the descriptor's select, and no
	 * descriptor claims them. */
	CHECK(diatom_cheevos_peek(0x2000, 1, NULL) == 0, "$2000 is hardware, not memory");

	g_sram[0x0100] = 0x77;
	CHECK(diatom_cheevos_peek(0x6100, 1, NULL) == 0x77, "cartridge RAM is not at $6000");
}

/* ---- 2b. the Game Boy Advance and the Game Boy, as mGBA declares them ----- */

/* mGBA 0.11.0 (libretro/mgba e31759b, mk/build-mgba-bridge.sh), copied from
 * _setupMaps and retro_get_memory_data/size in src/platform/libretro/libretro.c.
 * Its save buffer is always FLASH1M's 128KB (retro_load_game), whatever part
 * of it the cartridge uses.
 *
 * The answers that matter: retro_get_memory_data(SYSTEM_RAM) on a GBA is
 * EWRAM, 256KB, while retro_get_memory_size(SYSTEM_RAM) is 0x8000 on every
 * platform (GB_SIZE_WORKING_RAM, the Game Boy's). So nothing but the map says
 * how much EWRAM there is.
 *
 * The memory is one block with gaps between its parts, so no two of them are
 * one run and each region is its own span: a span that ran on from IWRAM
 * into whatever followed it could not then pass for EWRAM. */
static struct {
	uint8_t ewram[0x40000];  uint8_t gap0[64];
	uint8_t iwram[0x8000];   uint8_t gap1[64];
	uint8_t save[0x20000];   uint8_t gap2[64];
	uint8_t vram[0x18000];   uint8_t gap3[64];
	uint8_t gbwram[0x8000];  uint8_t gap4[64];
	uint8_t other[0x4000];   /* ROM, BIOS, palette, OAM, I/O: never read */
} g_mg;
#define g_iwram  g_mg.iwram
#define g_ewram  g_mg.ewram
#define g_gbsave g_mg.save
#define g_vram   g_mg.vram
#define g_gbwram g_mg.gbwram
#define g_other  g_mg.other
static size_t  g_gbsave_size;
static bool    g_on_gb;

static void *mgba_data(unsigned id)
{
	mem_calls++;
	switch (id) {
	case RETRO_MEMORY_SAVE_RAM:   return g_gbsave;
	case RETRO_MEMORY_SYSTEM_RAM: return g_on_gb ? g_gbwram : g_ewram;
	case RETRO_MEMORY_VIDEO_RAM:  return g_vram;
	default:                      return NULL;
	}
}

static size_t mgba_size(unsigned id)
{
	switch (id) {
	case RETRO_MEMORY_SAVE_RAM:   return g_gbsave_size;
	case RETRO_MEMORY_SYSTEM_RAM: return 0x8000;   /* both platforms */
	case RETRO_MEMORY_VIDEO_RAM:  return 0x18000;  /* both platforms */
	default:                      return 0;
	}
}

static void mgba_core(bool gb, size_t save_size)
{
	console_reset();
	g_on_gb = gb;
	g_gbsave_size = save_size;
	g_core.get_memory_data = mgba_data;
	g_core.get_memory_size = mgba_size;
	memset(&g_mg, 0, sizeof g_mg);
}

/* The GBA's eleven, in mGBA's order, for a cartridge with save_size bytes */
static void mgba_gba_map(size_t save_size)
{
	static struct retro_memory_descriptor d[11];
	struct retro_memory_map mm;

	memset(d, 0, sizeof d);
	d[0]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_iwram, 0, 0x03000000, 0xFF000000, 0, 0x8000, NULL };
	d[1]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_ewram, 0, 0x02000000, 0xFF000000, 0, 0x40000, NULL };
	d[2]  = (struct retro_memory_descriptor){ 0, save_size ? g_gbsave : NULL, 0, 0x0E000000, 0, 0, save_size, NULL };
	d[3]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x08000000, 0, 0, sizeof g_other, NULL };
	d[4]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x0A000000, 0, 0, sizeof g_other, NULL };
	d[5]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x0C000000, 0, 0, sizeof g_other, NULL };
	d[6]  = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x00000000, 0, 0, 0x4000, NULL };
	d[7]  = (struct retro_memory_descriptor){ 0, g_vram,  0, 0x06000000, 0xFF000000, 0, 0x18000, NULL };
	d[8]  = (struct retro_memory_descriptor){ 0, g_other, 0, 0x05000000, 0xFF000000, 0, 0x400, NULL };
	d[9]  = (struct retro_memory_descriptor){ 0, g_other, 0, 0x07000000, 0xFF000000, 0, 0x400, NULL };
	d[10] = (struct retro_memory_descriptor){ 0, g_other, 0, 0x04000000, 0, 0, 0x400, NULL };
	mm.descriptors = d;
	mm.num_descriptors = 11;
	diatom_cheevos_note_map(&mm);
}

/* The Game Boy's, in mGBA's order: no second cartridge RAM descriptor, as no
 * cartridge here has more than 8KB of it */
static void mgba_gb_map(size_t save_size, bool color)
{
	static struct retro_memory_descriptor d[12];
	struct retro_memory_map mm;
	unsigned i = 0;

	memset(d, 0, sizeof d);
	d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x0000, 0, 0, 0x4000, NULL };
	d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_CONST, g_other, 0, 0x4000, 0, 0, 0x4000, NULL };
	d[i++] = (struct retro_memory_descriptor){ 0, g_vram, 0, 0x8000, 0, 0, 0x2000, NULL };
	d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_gbwram, 0, 0xC000, 0, 0, 0x1000, NULL };
	d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_gbwram, 0x1000, 0xD000, 0, 0, 0x1000, NULL };
	d[i++] = (struct retro_memory_descriptor){ 0, g_other, 0, 0xFE00, 0xFFFFFF60, 0, 0xA0, NULL };
	d[i++] = (struct retro_memory_descriptor){ 0, g_other, 0, 0xFF00, 0, 0, 0x80, NULL };
	d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_other, 0, 0xFF80, 0xFFFFFF80, 0, 0x7F, NULL };
	d[i++] = (struct retro_memory_descriptor){ 0, g_other, 0, 0xFFFF, 0, 0, 1, NULL };
	if (save_size)
		d[i++] = (struct retro_memory_descriptor){ 0, g_gbsave, 0, 0xA000, 0, 0, save_size, NULL };
	if (color)
		d[i++] = (struct retro_memory_descriptor){ RETRO_MEMDESC_SYSTEM_RAM, g_gbwram + 0x2000, 0, 0x10000, 0, 0, 0x6000, NULL };
	mm.descriptors = d;
	mm.num_descriptors = i;
	diatom_cheevos_note_map(&mm);
}

/* REGRESSION, 1.1.2-rc.1. A Pokemon FireRed set fired nothing: the device
 * said "131072 of 360448 bytes readable, 4 spans". All 32KB of IWRAM and the
 * 64KB of save the space has room for, but only the first 32KB of EWRAM, where
 * the map says 256KB: the rest was a hole, so every condition on a flag or a
 * count past 0x02008000 read nothing. */
static void test_gba_mgba(void)
{
	size_t got;

	printf("  the Game Boy Advance, mGBA's map (FireRed: 128KB of flash):\n");
	mgba_core(false, 0x20000);
	diatom_cheevos_set_console(RC_CONSOLE_GAMEBOY_ADVANCE);
	mgba_gba_map(0x20000);
	got = diatom_cheevos_resolve(&g_core);
	CHECK(got == 0x58000,
	      "IWRAM, all 256KB of EWRAM and 64KB of save should be readable: "
	      "%zu of 360448", got);
	CHECK(diatom_cheevos_total_bytes() == 0x58000, "the GBA's space is 0x58000");
	CHECK(diatom_cheevos_span_count() == 3, "IWRAM, EWRAM and save, a span each; got %d",
	      diatom_cheevos_span_count());

	g_iwram[0x0000] = 0x11; g_iwram[0x7fff] = 0x12;
	g_ewram[0x0000] = 0x21; g_ewram[0x7fff] = 0x22;
	g_ewram[0x8000] = 0x23; g_ewram[0x3fffc] = 0x78; g_ewram[0x3fffd] = 0x56;
	g_ewram[0x3fffe] = 0x34; g_ewram[0x3ffff] = 0x12;
	g_gbsave[0x0000] = 0x31; g_gbsave[0xffff] = 0x32;
	CHECK(diatom_cheevos_peek(0x00000, 1, NULL) == 0x11, "IWRAM is not at 0x00000");
	CHECK(diatom_cheevos_peek(0x07fff, 1, NULL) == 0x12, "IWRAM does not end at 0x07fff");
	CHECK(diatom_cheevos_peek(0x08000, 1, NULL) == 0x21, "EWRAM is not at 0x08000");
	CHECK(diatom_cheevos_peek(0x0ffff, 1, NULL) == 0x22, "EWRAM's first 32KB");
	CHECK(diatom_cheevos_peek(0x10000, 1, NULL) == 0x23,
	      "EWRAM past its first 32KB (0x02008000) reads nothing");
	CHECK(diatom_cheevos_peek(0x47ffc, 4, NULL) == 0x12345678,
	      "the last word of EWRAM (0x0203fffc)");
	CHECK(diatom_cheevos_peek(0x48000, 1, NULL) == 0x31, "save RAM is not at 0x48000");
	CHECK(diatom_cheevos_peek(0x57fff, 1, NULL) == 0x32, "save RAM does not end at 0x57fff");

	/* A flag deep in EWRAM, set in a fight: it fires on that frame */
	write_set("910101\t0xH02d000=1_d0xH02d000=0\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the set should load");
	sent_clear();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=910101"), "fired before the flag was set");
	g_ewram[0x25000] = 1;
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=910101\tstate=unlocked"),
	      "a flag at 0x02025000 never unlocked 910101");
	diatom_cheevos_reset();

	/* 512 bytes of EEPROM: the map says 512, and the rest of the room for
	 * save is a hole */
	printf("  the Game Boy Advance, mGBA's map (512 bytes of EEPROM):\n");
	mgba_core(false, 0x200);
	diatom_cheevos_set_console(RC_CONSOLE_GAMEBOY_ADVANCE);
	mgba_gba_map(0x200);
	got = diatom_cheevos_resolve(&g_core);
	CHECK(got == 0x8000 + 0x40000 + 0x200,
	      "IWRAM, EWRAM and the 512 bytes of EEPROM: %zu readable", got);
	CHECK(diatom_cheevos_span_count() == 4, "IWRAM, EWRAM, EEPROM and a hole; got %d",
	      diatom_cheevos_span_count());
	g_gbsave[0x1ff] = 0x61;
	CHECK(diatom_cheevos_peek(0x481ff, 1, NULL) == 0x61, "the EEPROM's last byte");
	CHECK(diatom_cheevos_peek(0x48200, 1, NULL) == 0, "past the EEPROM is a hole");
	diatom_cheevos_reset();
}

/* What the device reads on the Game Boy and the Game Boy Color, the same
 * mGBA, held as it was: these maps were already whole. */
static void test_gb_mgba(void)
{
	size_t got;

	printf("  the Game Boy, mGBA's map (no cartridge RAM):\n");
	mgba_core(true, 0);
	diatom_cheevos_set_console(RC_CONSOLE_GAMEBOY);
	mgba_gb_map(0, false);
	got = diatom_cheevos_resolve(&g_core);
	CHECK(got == 57248 && diatom_cheevos_total_bytes() == 212992,
	      "57248 of 212992, as on the device; got %zu of %zu",
	      got, diatom_cheevos_total_bytes());
	g_gbwram[0x0123] = 0x41; g_gbwram[0x1234] = 0x42;
	CHECK(diatom_cheevos_peek(0xc123, 1, NULL) == 0x41, "work RAM is not at $c123");
	CHECK(diatom_cheevos_peek(0xd234, 1, NULL) == 0x42, "work RAM bank 1 is not at $d234");
	CHECK(diatom_cheevos_peek(0xe123, 1, NULL) == 0x41, "echo RAM does not follow $c123");
	diatom_cheevos_reset();

	printf("  the Game Boy Color, mGBA's map (8KB of cartridge RAM):\n");
	mgba_core(true, 0x2000);
	diatom_cheevos_set_console(RC_CONSOLE_GAMEBOY_COLOR);
	mgba_gb_map(0x2000, true);
	got = diatom_cheevos_resolve(&g_core);
	CHECK(got == 90016 && diatom_cheevos_total_bytes() == 212992,
	      "90016 of 212992, as on the device; got %zu of %zu",
	      got, diatom_cheevos_total_bytes());
	g_gbsave[0x1fff] = 0x51; g_gbwram[0x7fff] = 0x52;
	CHECK(diatom_cheevos_peek(0xbfff, 1, NULL) == 0x51, "cartridge RAM does not end at $bfff");
	CHECK(diatom_cheevos_peek(0x15fff, 1, NULL) == 0x52, "work RAM bank 7 does not end at 0x15fff");
	diatom_cheevos_reset();
}

/* ---- 3. a real condition, at frame rate ---------------------------------- */

static unsigned g_triggered;

static void on_event(const rc_runtime_event_t *e)
{
	if (e->type == RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED) g_triggered = e->id;
}

/* Blaster Master, achievement 76195, fetched from RetroAchievements
 * 2026-08-29. The last term is the whole argument for keeping achievements in
 * the frontend: `d0xH06f0` is that byte's value on the PREVIOUS FRAME, so the
 * condition is true only on the single frame the value goes down. A launcher
 * polling a socket at 10Hz against a 60Hz core sees one frame in six and
 * would miss it. */
static const char *BLASTER_MASTER =
	"0xH06f3=0_0xH0400=3_0xH00ba=0_0xH06f0<d0xH06f0";

static void frame(rc_runtime_t *rt)
{
	rc_runtime_do_frame(rt, on_event, diatom_cheevos_peek, NULL, NULL);
}

static void test_condition(void)
{
	rc_runtime_t rt;
	int rc;

	printf("  a real condition, evaluated frame by frame:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);

	rc_runtime_init(&rt);
	rc = rc_runtime_activate_achievement(&rt, 76195, BLASTER_MASTER, NULL, 0);
	CHECK(rc == RC_OK, "the runtime would not parse the condition: %d", rc);

	g_ram[0x06f3] = 0;
	g_ram[0x0400] = 3;
	g_ram[0x00ba] = 0;
	g_ram[0x06f0] = 5;

	g_triggered = 0;
	frame(&rt);
	CHECK(g_triggered == 0, "fired on the first frame, before there was a previous one");

	frame(&rt);
	CHECK(g_triggered == 0, "fired while the watched byte was unchanged");

	g_ram[0x06f0] = 4;              /* the frame it goes down */
	frame(&rt);
	CHECK(g_triggered == 76195, "did not fire on the frame the value dropped");

	rc_runtime_destroy(&rt);

	/* And the negative: same drop, one guard byte wrong. If this fires, the
	 * one above proves nothing. */
	console_reset();
	diatom_cheevos_resolve(&g_core);
	rc_runtime_init(&rt);
	rc_runtime_activate_achievement(&rt, 76195, BLASTER_MASTER, NULL, 0);

	g_ram[0x06f3] = 0;
	g_ram[0x0400] = 1;              /* wrong: the set wants 3 */
	g_ram[0x00ba] = 0;
	g_ram[0x06f0] = 5;

	g_triggered = 0;
	frame(&rt);
	frame(&rt);
	g_ram[0x06f0] = 4;
	frame(&rt);
	CHECK(g_triggered == 0, "fired with a guard condition unsatisfied");

	rc_runtime_destroy(&rt);
}

/* ---- 4. the set file ----------------------------------------------------- */

static void test_set_file(void)
{
	const char *summary;

	printf("  reading a set from a file:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);

	write_set("# a comment, and a blank line follow\n"
	          "\n"
	          "76195\t0xH06f3=0_0xH0400=3\n"
	          "76196\t0xH0010=7\ta title the format leaves room for\n"
	          "nonsense\t0xH0010=1\n"          /* id is not a number */
	          "77000 0xH0010=1\n"               /* space, not a tab */
	          "77001\t)(nonsense((\n"          /* rcheevos will refuse this */
	          "0\t0xH0010=1\n");               /* zero is not an id */

	CHECK(diatom_cheevos_load(g_set_path) == 2,
	      "expected exactly the two well-formed lines to be watched");

	sent_clear();
	diatom_cheevos_emit();
	summary = sent_starting("CHEEVOS\t");
	CHECK(summary && strstr(summary, "count=2") && strstr(summary, "unlocked=0"),
	      "CHEEVOS summary wrong: %s", summary ? summary : "(nothing sent)");
	CHECK(sent("CHEEVO\tid=76195\tstate=active"), "76195 not enumerated as active");
	CHECK(sent("CHEEVO\tid=76196\tstate=active"), "76196 not enumerated as active");

	/* A condition longer than any buffer anyone would have guessed at.
	 * Measured 2026-08-29 over 428 achievements from four RetroAchievements
	 * sets: median 113 characters, longest 30,897 - Gran Turismo 2. This is
	 * larger than that, and larger than the whole protocol line buffer, which
	 * is why the set travels as a file and the loader has no line limit. */
	{
		size_t n = 40000, off;
		char  *big = malloc(n + 64);

		CHECK(big != NULL, "out of memory building the long-condition case");
		if (big) {
			off = (size_t)snprintf(big, n, "99001\t0xH0010=1");
			while (off < n)
				off += (size_t)snprintf(big + off, n - off + 32,
				                        "_0xH%04x=1", (unsigned)(off % 0x100));
			big[off] = '\n';
			big[off + 1] = '\0';
			write_set(big);
			CHECK(diatom_cheevos_load(g_set_path) == 1,
			      "a %zu-character condition was not loaded", off);
			free(big);
		}
	}

	/* An empty path is how the launcher says "stop watching". */
	console_reset();
	diatom_cheevos_resolve(&g_core);
	CHECK(diatom_cheevos_load(NULL) == 0, "a null path should unload");
	sent_clear();
	diatom_cheevos_emit();
	summary = sent_starting("CHEEVOS\t");
	CHECK(summary && strstr(summary, "count=0"), "unload did not clear the set");
}

/* ---- 5. the whole path: file to unlock ----------------------------------- */

static void test_end_to_end(void)
{
	const char *summary;

	printf("  a set loaded from a file, unlocking through the frame call:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);

	write_set("76195\t0xH06f3=0_0xH0400=3_0xH00ba=0_0xH06f0<d0xH06f0\n"
	          "76196\t0xH0500=99\n");         /* never true here */
	CHECK(diatom_cheevos_load(g_set_path) == 2, "both achievements should load");

	g_ram[0x06f3] = 0;
	g_ram[0x0400] = 3;
	g_ram[0x00ba] = 0;
	g_ram[0x06f0] = 5;

	sent_clear();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=76195"), "fired before the byte moved");

	g_ram[0x06f0] = 4;
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=76195\tstate=unlocked"),
	      "the launcher was never told 76195 unlocked");
	CHECK(!sent_starting("CHEEVO\tid=76196"), "76196 fired and should not have");

	/* And it must not fire twice - a launcher counting unlocks would be
	 * counting frames. */
	sent_clear();
	g_ram[0x06f0] = 3;
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=76195"), "fired a second time");

	sent_clear();
	diatom_cheevos_emit();
	summary = sent_starting("CHEEVOS\t");
	CHECK(summary && strstr(summary, "unlocked=1"),
	      "summary should show one unlocked: %s", summary ? summary : "(nothing)");
	CHECK(sent("CHEEVO\tid=76195\tstate=unlocked"), "76195 not enumerated as unlocked");
}

/* ---- 5a. the Dreamcast, as flycast2021 gives its memory ------------------- */

/* flycast2021 (mk/build-flycast2021.sh, metallic77/flycast 603814c) declares
 * no memory map and answers retro_get_memory_data(SYSTEM_RAM) with its main
 * RAM, mem_b, 16 MB, from retro_load_game on (dc_init); every other kind is
 * NULL. RetroAchievements lays the Dreamcast out as that RAM alone, 0x000000
 * to 0xFFFFFF for the real 0x0C000000 (rc_consoles.h). So the whole space is
 * one span, read where the core keeps it, and a set's 32-bit counter there
 * unlocks on the frame it moves. */
#define DC_RAM (16u * 1024 * 1024)
static uint8_t *g_dcram;

static void *dc_data(unsigned id)
{
	mem_calls++;
	return id == RETRO_MEMORY_SYSTEM_RAM ? g_dcram : NULL;
}

static size_t dc_size(unsigned id)
{
	return id == RETRO_MEMORY_SYSTEM_RAM ? DC_RAM : 0;
}

static void test_dreamcast(void)
{
	printf("  the Dreamcast, flycast2021's way (no map, 16 MB of system RAM):\n");
	g_dcram = calloc(1, DC_RAM);
	if (!g_dcram) { printf("  FAIL: no 16 MB here\n"); failures++; return; }
	console_reset();
	g_core.get_memory_data = dc_data;
	g_core.get_memory_size = dc_size;
	diatom_cheevos_set_console(RC_CONSOLE_DREAMCAST);

	CHECK(diatom_cheevos_resolve(&g_core) == DC_RAM,
	      "all 16 MB should be readable; got %zu", diatom_cheevos_resolve(&g_core));
	CHECK(diatom_cheevos_total_bytes() == DC_RAM,
	      "the Dreamcast's space is 16 MB; got %zu", diatom_cheevos_total_bytes());
	CHECK(diatom_cheevos_span_count() == 1, "one span; got %d", diatom_cheevos_span_count());

	g_dcram[0x1a2b3c] = 5;
	g_dcram[0xfffffc] = 0x78; g_dcram[0xfffffd] = 0x56;
	g_dcram[0xfffffe] = 0x34; g_dcram[0xffffff] = 0x12;
	CHECK(diatom_cheevos_peek(0x1a2b3c, 1, NULL) == 5, "RAM is not at 0x1a2b3c");
	CHECK(diatom_cheevos_peek(0xfffffc, 4, NULL) == 0x12345678,
	      "the last word of RAM, little-endian as the SH-4 keeps it");

	/* A score at the top of RAM going up while a flag holds */
	write_set("910001\t0xH1a2b3c=5_0xXfffffc>d0xXfffffc\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the set should load");
	sent_clear();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=910001"), "fired before the score moved");
	g_dcram[0xfffffc] = 0x79;
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=910001\tstate=unlocked"),
	      "the launcher was never told 910001 unlocked");

	diatom_cheevos_reset();
	free(g_dcram);
	g_dcram = NULL;
}

/* ---- 5b. memory the core maps late ---------------------------------------- */

/* PPSSPP maps the PSP's memory in its first frames, after the load Diatom
 * resolves at. The set has to start watching when the memory comes, with no
 * reset of what it had (it had evaluated nothing); memory that MOVES after
 * that resets the runtime, so a hit count read through the old pointer does
 * not carry over; and a core whose memory never changes is asked only for
 * a few seconds. */
static uint8_t g_ram2[0x800];

static void frames(int n)
{
	while (n-- > 0) diatom_cheevos_frame();
}

static void test_late_memory(void)
{
	int calls;

	printf("  memory the core maps after the load:\n");
	console_reset();
	mem_none = true;
	CHECK(diatom_cheevos_resolve(&g_core) == 0, "nothing should resolve before the boot");
	write_set("9001\t0xH0010=5\n"
	          "9002\t0xH0020=1.3.\n");     /* three frames of 1 */
	CHECK(diatom_cheevos_load(g_set_path) == 2, "both achievements should load");

	g_ram[0x10] = 5;                      /* true, but there is no memory */
	sent_clear();
	frames(90);
	CHECK(!sent_starting("CHEEVO\tid=9001"), "fired with no memory under it");

	mem_none = false;                     /* the boot: memory appears */
	frames(30);                           /* the next look finds it */
	CHECK(diatom_cheevos_total_bytes() > 0 && sent_starting("CHEEVO") == NULL,
	      "a set should start watching, not fire, the frame memory appears");
	g_ram[0x10] = 0;
	frames(2);
	g_ram[0x10] = 5;
	frames(1);
	CHECK(sent("CHEEVO\tid=9001\tstate=unlocked"),
	      "9001 never fired once the memory was there");

	/* Two of three hits, then system RAM moves: the hits were counted on
	 * memory that is not there now, so they are gone - carried over, the
	 * first hit after the move would be the third */
	g_ram[0x20] = 1;
	frames(2);
	g_ram[0x20] = 0;                      /* read until the look sees the move */
	memset(g_ram2, 0, sizeof g_ram2);
	mem_ram = g_ram2;
	sent_clear();
	frames(30);                           /* the look that sees the move */
	g_ram2[0x20] = 1;
	frames(2);
	CHECK(!sent_starting("CHEEVO\tid=9002"),
	      "hits counted before the memory moved carried over");
	frames(1);
	CHECK(sent("CHEEVO\tid=9002\tstate=unlocked"),
	      "9002 should fire on three hits after the move");

	/* Steady memory: after LATE_STEADY looks the core is asked no more */
	frames(30 * 12);
	calls = mem_calls;
	frames(30 * 20);
	CHECK(mem_calls == calls, "a core with steady memory was still asked: %d calls",
	      mem_calls - calls);
}

/* ---- 6. a loaded state is a different timeline --------------------------- */

static void test_runtime_reset(void)
{
	const char *summary;

	printf("  a state load discards progress in flight:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);

	/* True once the byte has been 1 on three separate frames. Hit counts are
	 * exactly the progress a state load must not carry. */
	write_set("90001\t0xH0010=1.3.\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the hit-count set should load");

	g_ram[0x0010] = 1;
	sent_clear();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90001"), "fired after two of three hits");

	diatom_cheevos_runtime_reset();

	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90001"),
	      "the two hits before the reset were carried across it");

	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=90001\tstate=unlocked"),
	      "three hits after the reset should still unlock");

	/* And now the case that took a device and someone save-scumming Contra to
	 * find: rc_runtime_reset puts a TRIGGERED achievement back to active, so
	 * without deactivating it on the way out, loading a state and playing
	 * forward reports the same unlock again. */
	sent_clear();
	diatom_cheevos_runtime_reset();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90001"),
	      "an already-unlocked achievement fired again after a state load");

	/* It must still READ as unlocked, though. Deactivating leaves the runtime
	 * with no state to report, and the naive answer to that is "disabled" -
	 * which is what a launcher shows for an achievement whose memory is
	 * missing. */
	sent_clear();
	diatom_cheevos_emit();
	CHECK(sent("CHEEVO\tid=90001\tstate=unlocked"),
	      "an earned achievement should still enumerate as unlocked");
	summary = sent_starting("CHEEVOS\t");
	CHECK(summary && strstr(summary, "unlocked=1"),
	      "the summary lost the unlock: %s", summary ? summary : "(nothing)");
}

/* ---- 7. what a frame of this costs --------------------------------------- */

/* Printed, not asserted. A timing assertion in `make check` fails on a loaded
 * machine and gets disabled, and a disabled check is worse than none. The
 * number that decides anything is the device's, and this is not it. */
static void measure_cost(void)
{
	enum { SET = 100, FRAMES = 2000 };
	char  body[SET * 96];
	int   i, off = 0;
	clock_t t0, t1;
	double us;

	printf("  cost of a frame:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);

	/* A mix of shapes rather than a hundred copies of one: a plain compare, a
	 * delta, a hit count, and a chained pair with a reset. */
	for (i = 0; i < SET; i++) {
		static const char *shape[] = {
			"0xH%04x=3_0xH0011=1",
			"0xH%04x<d0xH0012_0xH0013=0",
			"0xH%04x=1.30._0xH0014>2",
			"R:0xH0015=0_N:0xH%04x=1_0xH0016=4",
		};
		off += snprintf(body + off, sizeof body - (size_t)off, "%d\t",
		                90100 + i);
		off += snprintf(body + off, sizeof body - (size_t)off,
		                shape[i % 4], 0x100 + i);
		off += snprintf(body + off, sizeof body - (size_t)off, "\n");
	}
	write_set(body);
	CHECK(diatom_cheevos_load(g_set_path) == SET,
	      "the benchmark set did not load whole");

	sent_clear();
	t0 = clock();
	for (i = 0; i < FRAMES; i++) {
		g_ram[0x0100 + (i % SET)] ^= 1;   /* keep memory actually moving */
		diatom_cheevos_frame();
	}
	t1 = clock();

	us = (double)(t1 - t0) * 1e6 / CLOCKS_PER_SEC / FRAMES;
	printf("    %d achievements, %d frames: %.1f us per frame on this host\n"
	       "    (%.2f%% of a 16.7 ms frame; the device number is not this one)\n",
	       SET, FRAMES, us, us / 16742.0 * 100.0);
}

/* A core with no game loaded is never asked for its memory.
 *
 * REGRESSION, 2026-09-10. g_core here can be the PREVIOUS game's core:
 * diatom_cheevos_set_console re-resolves as soon as the launcher names a new
 * console, and that runs before diatom_cheevos_reset clears g_core, which does
 * not happen until diatom_core_start. A clamp on the map's spans (since
 * removed) added the first call into a core from that path - it had only ever
 * walked descriptors - and the first
 * NES launch after a GBA one segfaulted inside mGBA, every time, because a core
 * whose game has been unloaded dereferences what it has already freed.
 *
 * The bug is invisible from the launcher's side: ZyperOS sees the resident die,
 * falls back to running the game standalone, and the player just notices that
 * turbo stopped working. */
static void test_no_game_no_questions(void)
{
	printf("a core with no game loaded:\n");
	console_reset();

	/* Resolve once with content, so cheevos.c is holding this core - that
	 * pointer is what outlives the game. */
	diatom_cheevos_resolve(&g_core);

	/* Now exactly what a core switch leaves behind: the pointer still live,
	 * the core still answering its function pointers, and the game gone. */
	g_core.game_loaded = false;
	mem_calls = 0;
	diatom_cheevos_set_console(RC_CONSOLE_GAMEBOY);
	CHECK(mem_calls == 0,
	      "changing console does not ask an unloaded core for memory");

	/* And the guard is not just refusing everything. */
	g_core.game_loaded = true;
	mem_calls = 0;
	diatom_cheevos_set_console(RC_CONSOLE_NINTENDO);
	CHECK(mem_calls > 0, "and it does ask once the game is loaded");
}

/* ---- 7. progress goes with the state that carried it --------------------- */

/* Two hits of three, as a state written then would hold them */
static uint8_t *two_hits(uint32_t *n)
{
	uint8_t *buf;

	g_ram[0x0010] = 1;
	diatom_cheevos_frame();
	diatom_cheevos_frame();
	*n = diatom_cheevos_progress_size();
	buf = *n ? malloc(*n) : NULL;
	if (buf && !diatom_cheevos_progress_save(buf, *n)) { free(buf); buf = NULL; }
	return buf;
}

static void test_progress_kept(void)
{
	uint8_t *buf;
	uint32_t n;

	printf("  progress goes with the state that carried it:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);
	write_set("90002\t0xH0010=1.3.\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the hit-count set should load");
	CHECK(diatom_cheevos_progress_size() > 0, "a running set has progress to keep");

	sent_clear();
	buf = two_hits(&n);
	CHECK(buf != NULL, "the progress should serialize");
	CHECK(!sent_starting("CHEEVO\tid=90002"), "fired after two of three hits");

	/* A state loaded: its two hits come back, so the third unlocks */
	diatom_cheevos_runtime_reset();
	diatom_cheevos_progress_restore(buf, n);
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=90002\tstate=unlocked"),
	      "the two hits a state carried were lost across its load");

	/* A state with no progress in it starts over, as before */
	write_set("90003\t0xH0010=1.3.\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the second set should load");
	free(buf);
	sent_clear();
	buf = two_hits(&n);
	diatom_cheevos_progress_restore(NULL, 0);
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90003"), "a state with no progress kept the old");

	/* Resume: the state is loaded before the set is running, and its
	 * progress waits for the set */
	diatom_cheevos_load(NULL);
	diatom_cheevos_progress_restore(buf, n);
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the set should load after the state");
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=90003\tstate=unlocked"),
	      "progress from a state loaded before the set was dropped");

	/* The launcher's trimmed watch list a few seconds in replaces the set:
	 * the progress made so far stays */
	write_set("90004\t0xH0010=1.3.\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the third set should load");
	free(buf);
	sent_clear();
	buf = two_hits(&n);
	CHECK(diatom_cheevos_load(g_set_path) == 1, "and load again, replacing itself");
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=90004\tstate=unlocked"),
	      "replacing the running set threw its progress away");
	free(buf);
	g_ram[0x0010] = 0;
}

/* ---- 8. progress, reported and held to a rate ----------------------------- */

static void test_progress_events(void)
{
	printf("  a measured achievement reports its count:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);
	write_set("90010\tM:0xH0020=10\n");
	CHECK(diatom_cheevos_load(g_set_path) == 1, "the measured set should load");

	g_ram[0x0020] = 0;
	sent_clear();
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90010\tstate=progress"), "reported a count of 0");

	g_ram[0x0020] = 3;
	diatom_cheevos_frame();
	CHECK(sent_starting("CHEEVO\tid=90010\tstate=progress\tvalue=3\ttarget=10"),
	      "the count moving to 3 of 10 was not reported");

	/* Inside the gap: held, not sent */
	sent_clear();
	g_ram[0x0020] = 4;
	diatom_cheevos_frame();
	g_ram[0x0020] = 5;
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90010\tstate=progress"),
	      "a count moving every frame was reported every frame");

	/* At the target it is the unlock that is said */
	sent_clear();
	g_ram[0x0020] = 10;
	diatom_cheevos_frame();
	CHECK(sent("CHEEVO\tid=90010\tstate=unlocked"), "10 of 10 should unlock");
	CHECK(!sent_starting("CHEEVO\tid=90010\tstate=progress"), "and not report 10 of 10 too");
	g_ram[0x0020] = 0;
}

/* rc_client's progress indicator: one, for the count nearest its target,
 * not a pop-up for each count that moved (Tetris' lines and score at once) */
static void test_progress_one_indicator(void)
{
	printf("  one progress indicator, for the count nearest its target:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);
	write_set("90020\tM:0xH0021=10\n90021\tM:0xH0022=100\n");
	CHECK(diatom_cheevos_load(g_set_path) == 2, "the two measured achievements should load");

	g_ram[0x0021] = 0;
	g_ram[0x0022] = 0;
	diatom_cheevos_frame();
	sent_clear();
	g_ram[0x0021] = 2;      /* 20% of its target */
	g_ram[0x0022] = 50;     /* 50% of its */
	diatom_cheevos_frame();
	CHECK(sent_starting("CHEEVO\tid=90021\tstate=progress\tvalue=50\ttarget=100"),
	      "the count nearest its target was not the one reported");
	CHECK(!sent_starting("CHEEVO\tid=90020\tstate=progress"),
	      "a second pop-up was reported for the other count in the same frame");

	/* Inside the gap the other one moving is held, not sent */
	sent_clear();
	g_ram[0x0021] = 3;
	diatom_cheevos_frame();
	CHECK(!sent_starting("CHEEVO\tid=90020\tstate=progress"),
	      "a count moving inside the gap was reported at once");
	g_ram[0x0021] = 0;
	g_ram[0x0022] = 0;
}

/* The maintainer's limit (PROGRESS_GAP_MS, ten seconds): a score that
 * climbs all game long, as Game Boy Tetris' does, is shown at most once
 * every ten seconds, and an unlock inside the gap is not held */
static void test_progress_ten_seconds(void)
{
	int f, n;

	printf("  a count climbing for 30 s, shown at most once in 10 s:\n");
	console_reset();
	diatom_cheevos_resolve(&g_core);
	write_set("90030\tM:0xH0023=250\n90031\t0xH0024=1\n");
	CHECK(diatom_cheevos_load(g_set_path) == 2, "the climbing set should load");
	diatom_cheevos_clock(fake_ms);
	g_fake_ms = 1000;
	g_ram[0x0023] = 0;
	g_ram[0x0024] = 0;
	diatom_cheevos_frame();
	sent_clear();
	/* 30 s at 60 frames a second, the count one higher every eight frames */
	for (f = 0; f < 1800; f++) {
		g_fake_ms = 1000 + (uint64_t)f * 1000 / 60;
		g_ram[0x0023] = (uint8_t)(1 + f / 8);
		if (f == 300) g_ram[0x0024] = 1;     /* an unlock 5 s in, inside a gap */
		diatom_cheevos_frame();
		if (f == 300)
			CHECK(sent("CHEEVO\tid=90031\tstate=unlocked"),
			      "an unlock inside the progress gap was held back");
	}
	n = sent_count("CHEEVO\tid=90030\tstate=progress");
	printf("    %d progress line(s) in 30 s\n", n);
	CHECK(n >= 3 && n <= 4, "a count climbing for 30 s gave %d progress lines, wanted 3 or 4", n);
	diatom_cheevos_clock(NULL);
	g_ram[0x0023] = 0;
	g_ram[0x0024] = 0;
}

int main(void)
{
	printf("cheevos: address space and evaluation\n");
	test_unmapped();
	test_mapped();
	test_gba_mgba();
	test_gb_mgba();
	test_condition();
	test_set_file();
	test_end_to_end();
	test_dreamcast();
	test_late_memory();
	test_runtime_reset();
	test_progress_kept();
	test_progress_events();
	test_progress_one_indicator();
	test_progress_ten_seconds();
	test_no_game_no_questions();
	measure_cost();
	if (g_set_path[0]) unlink(g_set_path);

	if (failures) {
		printf("\n%d check(s) failed\n", failures);
		return 1;
	}
	printf("\nok: every check passed\n");
	return 0;
}
