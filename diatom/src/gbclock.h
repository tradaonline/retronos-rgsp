/* SPDX-License-Identifier: GPL-3.0-only */
/* A Game Boy cartridge's clock (an MBC3 with a timer: Pokemon Gold, Silver
 * and Crystal) in one layout on the card, whichever core runs the game.
 *
 * Both Game Boy cores hand that clock over apart from the battery RAM
 * (RETRO_MEMORY_RTC), and Diatom keeps it as <rom>.rtc beside the .srm
 * (src/save.c). The battery RAM is the same bytes on both, 32 KB for these
 * games; the clock is not:
 *
 *   mGBA (libretro/mgba e31759b, src/platform/libretro/libretro.c,
 *   retro_get_memory_data and _size): the 48 bytes right after the battery
 *   RAM, struct GBMBCRTCSaveBuffer (include/mgba/internal/gb/mbc.h): the five
 *   registers as they run, the five as last latched, each a little-endian
 *   u32, then the Unix time of that latch as a little-endian u64. mGBA reads
 *   the latched five and the time (src/gb/mbc.c GBMBCRTCRead). It is the
 *   footer VBA-M and BGB append to a .sav (44 bytes, a 32-bit time, in
 *   VBA-M's older builds), which SameBoy reads and writes too (Core/gb.c
 *   GB_load_battery_from_buffer, GB_save_battery_to_buffer).
 *
 *   Gambatte (libretro/gambatte-libretro 77f2567,
 *   libgambatte/src/mem/cartridge_libretro.cpp rtcdata_ptr and _size): 8
 *   bytes, Rtc::baseTime_, a u64 in the host's order: the Unix time at which
 *   the clock read day 0, 00:00:00 (src/mem/rtc.cpp doLatch: the clock is
 *   the time now less it; past 511 days it starts over and sets the carry).
 *
 * A file of one layout given to the other core is not that core's clock: it
 * was not read, the core's clock started over (mGBA's as 0xFF bytes, halted
 * and carried; Gambatte's at 1970, carried), the game asked for the time
 * again (Pokemon's "TIME NOT SET"), and the way out wrote the running core's
 * layout over the file. So the card keeps the footer, in its 48 bytes, and a
 * core whose clock is Gambatte's gets it as a base time at the start and
 * gives it back as a footer on the way out; a .rtc in Gambatte's layout, as
 * Diatom wrote it before, and a 44-byte footer are read too.
 *
 * Only for a cartridge whose header (0x147, Pan Docs: 0x0F and 0x10) says it
 * is an MBC3 with a timer, read in the bytes the core is handed as src/sgb.c
 * reads the Super Game Boy flag, and only for those two cores: any other
 * clock a core keeps apart (Gambatte's HuC3, Snes9x's S-RTC) stays the
 * core's own bytes, as before.
 *
 * Plain C, no SDL: test/gbclock.py holds it end to end. */
#ifndef DIATOM_GBCLOCK_H
#define DIATOM_GBCLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The card's layout: the footer with its 64-bit time */
#define GBCLOCK_FOOTER 48

typedef enum {
	GBCLOCK_RAW,      /* not an MBC3 clock of a core named here: as the core gives it */
	GBCLOCK_FOOTERS,  /* the core's clock is the footer itself (mGBA) */
	GBCLOCK_BASE,     /* the core's clock is Gambatte's base time */
} gbclock_kind;

/* Before the core loads a game: whether its cartridge is an MBC3 with a
 * timer, by the header in `rom` (`size` bytes). NULL, a ROM the core reads
 * from its path itself, or no game, is none. */
void diatom_gbclock_note(const unsigned char *rom, size_t size);

/* The running core's clock (its retro_system_info library_name and the
 * size it gives RETRO_MEMORY_RTC) for the game noted last */
gbclock_kind diatom_gbclock_kind(const char *library_name, size_t size);

/* A clock as the card had it (`file`, `len` bytes: a footer, 48 or 44
 * bytes, or Gambatte's base time, 8) into the core's (`core`, `n` bytes, of
 * kind `k`), at Unix time `now`. False, the core's untouched, for a file of
 * no layout named here or a footer whose time is no clock's (before 1997, as
 * SameBoy takes it). */
bool diatom_gbclock_in(gbclock_kind k, uint8_t *core, size_t n,
                       const uint8_t *file, size_t len, int64_t now);

/* The core's clock (`core`, `n` bytes, of kind `k`) as the card keeps it, at
 * Unix time `now`, into `out`: GBCLOCK_FOOTER bytes, or 0 for a kind or size
 * that has none */
size_t diatom_gbclock_out(gbclock_kind k, const uint8_t *core, size_t n,
                          uint8_t out[GBCLOCK_FOOTER], int64_t now);

#endif
