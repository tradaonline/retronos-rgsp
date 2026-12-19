/* SPDX-License-Identifier: GPL-3.0-only */
/* A Game Boy cartridge's clock in one layout on the card. See src/gbclock.h. */
#include "gbclock.h"

#include <string.h>

/* The cartridge header's type byte (Pan Docs, "The Cartridge Header") */
#define HDR_TYPE 0x147
#define HDR_END  0x150

#define DAY 86400u
/* Gambatte's latch starts the count over past 0x1FF days and sets the carry
 * (rtc.cpp doLatch), where the MBC3 itself goes on to day 511 */
#define WRAP (0x1FFull * DAY)
/* SameBoy's test of a footer's time (Core/gb.c): no game with a clock was
 * made before 1 January 1997, so an earlier time is not a clock's */
#define FIRST_CLOCK 852076800

/* The footer: the running five at 0, the latched five at 20, a u32 each
 * (seconds, minutes, hours, the day's low 8 bits, then the high byte: the
 * day's ninth bit, the halt at 0x40, the carry at 0x80), the time at 40 */
#define LATCHED  20
#define TIME_AT  40
#define DH_DAY8  0x01
#define DH_CARRY 0x80

static bool g_mbc3;

void diatom_gbclock_note(const unsigned char *rom, size_t size)
{
	g_mbc3 = rom && size >= HDR_END &&
	         (rom[HDR_TYPE] == 0x0F || rom[HDR_TYPE] == 0x10);
}

gbclock_kind diatom_gbclock_kind(const char *library_name, size_t size)
{
	if (!g_mbc3 || !library_name) return GBCLOCK_RAW;
	if (!strcmp(library_name, "mGBA") && size == GBCLOCK_FOOTER) return GBCLOCK_FOOTERS;
	if (!strcmp(library_name, "Gambatte") && size == sizeof(uint64_t)) return GBCLOCK_BASE;
	return GBCLOCK_RAW;
}

static uint64_t le(const uint8_t *p, int bytes)
{
	uint64_t v = 0;

	while (bytes--) v = v << 8 | p[bytes];
	return v;
}

static void put_le(uint8_t *p, uint64_t v, int bytes)
{
	while (bytes--) { *p++ = (uint8_t)v; v >>= 8; }
}

/* The footer of a clock that reads `secs` past day 0 at `now`, its carry
 * set or not: the running and the latched five the same, as SameBoy writes
 * them at that moment */
static void footer(uint8_t out[GBCLOCK_FOOTER], uint64_t secs, bool carry, int64_t now)
{
	uint8_t r[5];
	uint64_t days = secs / DAY;
	int i;

	secs %= DAY;
	r[0] = (uint8_t)(secs % 60);
	r[1] = (uint8_t)(secs / 60 % 60);
	r[2] = (uint8_t)(secs / 3600);
	r[3] = (uint8_t)days;
	r[4] = (uint8_t)((days >> 8 & DH_DAY8) | (carry ? DH_CARRY : 0));
	memset(out, 0, GBCLOCK_FOOTER);
	for (i = 0; i < 5; i++) {
		put_le(out + 4 * i, r[i], 4);
		put_le(out + LATCHED + 4 * i, r[i], 4);
	}
	put_le(out + TIME_AT, (uint64_t)now, 8);
}

/* Gambatte's base time as the footer of what its latch would read at
 * `now` (rtc.cpp doLatch, its wrap and carry). A base ahead of now has no
 * count to give: its footer reads day 0 with the carry, the hint SameBoy
 * gives a game that its clock wants setting (Core/gb.c, reset_rtc). */
static void footer_of_base(uint8_t out[GBCLOCK_FOOTER], uint64_t base, int64_t now)
{
	uint64_t t;

	if (now < 0 || base > (uint64_t)now) {
		footer(out, 0, true, now);
		return;
	}
	t = (uint64_t)now - base;
	if (t > WRAP) {
		footer(out, t - (t - 1) / WRAP * WRAP, true, now);
		return;
	}
	footer(out, t, false, now);
}

/* A footer (48 bytes, or 44 with a 32-bit time) as Gambatte's base time:
 * the latched five at the footer's time, as mGBA reads them. A time ahead
 * of `now` (a clock set ahead on the machine that wrote it) is taken as now,
 * since Gambatte cannot count back from one (its latch would underflow); a
 * carry is kept as Gambatte keeps one, the base a wrap further back, so its
 * first latch sets it again. */
static bool base_of_footer(const uint8_t *f, size_t len, int64_t now, uint64_t *base)
{
	const uint8_t *l = f + LATCHED;
	int64_t t = (int64_t)le(f + TIME_AT, len == GBCLOCK_FOOTER ? 8 : 4);
	uint64_t secs;

	if (t < FIRST_CLOCK) return false;
	if (t > now) t = now;
	secs = l[0] + 60ull * l[4] + 3600ull * l[8] + DAY * (l[12] | (uint64_t)(l[16] & DH_DAY8) << 8);
	*base = (uint64_t)t - secs;
	if (l[16] & DH_CARRY) *base -= WRAP;
	return true;
}

bool diatom_gbclock_in(gbclock_kind k, uint8_t *core, size_t n,
                       const uint8_t *file, size_t len, int64_t now)
{
	uint64_t base;

	if (k == GBCLOCK_FOOTERS && n == GBCLOCK_FOOTER) {
		if (len == GBCLOCK_FOOTER) {
			memcpy(core, file, GBCLOCK_FOOTER);
			return true;
		}
		if (len == GBCLOCK_FOOTER - 4) {
			/* VBA-M's 32-bit time, widened */
			memcpy(core, file, TIME_AT);
			put_le(core + TIME_AT, le(file + TIME_AT, 4), 8);
			return true;
		}
		if (len == sizeof base) {
			memcpy(&base, file, sizeof base);
			footer_of_base(core, base, now);
			return true;
		}
		return false;
	}
	if (k == GBCLOCK_BASE && n == sizeof base) {
		if (len == sizeof base) {
			memcpy(core, file, sizeof base);
			return true;
		}
		if ((len == GBCLOCK_FOOTER || len == GBCLOCK_FOOTER - 4) &&
		    base_of_footer(file, len, now, &base)) {
			memcpy(core, &base, sizeof base);
			return true;
		}
	}
	return false;
}

size_t diatom_gbclock_out(gbclock_kind k, const uint8_t *core, size_t n,
                          uint8_t out[GBCLOCK_FOOTER], int64_t now)
{
	uint64_t base;

	if (k == GBCLOCK_FOOTERS && n == GBCLOCK_FOOTER) {
		memcpy(out, core, GBCLOCK_FOOTER);
		return GBCLOCK_FOOTER;
	}
	if (k == GBCLOCK_BASE && n == sizeof base) {
		memcpy(&base, core, sizeof base);
		footer_of_base(out, base, now);
		return GBCLOCK_FOOTER;
	}
	return 0;
}
