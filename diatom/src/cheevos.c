/* SPDX-License-Identifier: MPL-2.0 */
/* Achievements: the address space, and reading from it.
 *
 * See cheevos.h for why this is Diatom's job and not the launcher's, and for
 * the measurement behind it.
 *
 * A RetroAchievements condition names an address like `0x06f3`. That address
 * is not the core's, and it is not the console's either: it is an offset into
 * a flat space RetroAchievements defines per console, whose layout lives in
 * the vendored rc_consoles.h. The job here is to lay the memory a core has
 * actually offered underneath that space, in order, leaving holes where
 * nothing maps - because an RA address is an offset into the CONCATENATION of
 * the spans, so quietly dropping an unmapped region would shift every address
 * after it and make conditions read the wrong bytes rather than fail.
 *
 * Two sources, in order of preference:
 *
 *   SET_MEMORY_MAPS      a core describing its whole address space, region by
 *                        region. Richer, and the only way to reach anything
 *                        beyond system RAM.
 *   retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM / SAVE_RAM / VIDEO_RAM)
 *                        always available if the core supports achievements at
 *                        all. save.c already uses the SAVE_RAM sibling of this
 *                        call, so the binding exists.
 *
 * Both are captured rather than trusted to persist. libretro's header is
 * explicit that a memory map belongs to the core for the duration of the call
 * only - "the frontend must maintain its own copy of this object and its
 * contents" - and a core re-declares its map on every retro_load_game, so a
 * pointer held across a load points into memory that core has freed.
 *
 * PROVENANCE. The descriptor decoding and the region-splitting below follow
 * rcheevos' own src/rc_libretro.c, which is MIT like the rest of it and like
 * Diatom. That one file is not vendored - it drags in rhash's disc and archive
 * readers for playlist hashing Diatom will never do - but not vendoring it is
 * not a license to guess. The console tables it reads ARE vendored and are
 * used here unmodified; what is rewritten is the plumbing between them and
 * libretro's descriptors, and it is rewritten to match. The bit-collapsing
 * loop in desc_for() is upstream's, which took it in turn from RetroArch's
 * mmap_reduce.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cheevos.h"
#include "diatom.h"
#include "progbest.h"

#include "rc_consoles.h"
#include "rc_error.h"
#include "rc_runtime.h"
#include "rc_runtime_types.h"

/* ---------------------------------------------------------------- capture */

/* Our own copy of the descriptors. Only the fields the decoding reads are
 * kept; the address-space names are not, because nothing here shows them to
 * anyone and copying them would be storage with no reader. `offset` is folded
 * into `ptr` on the way in, which is what every use of it would have done. */
typedef struct {
	uint8_t *ptr;
	size_t   start;
	size_t   select;
	size_t   disconnect;
	size_t   len;
} kept_descriptor;

static kept_descriptor g_desc[DIATOM_MEM_DESCS];
static int             g_ndesc;

static diatom_mem_span g_span[DIATOM_MEM_SPANS];
static int             g_nspan;
static size_t          g_total;      /* RA address space covered, holes included */
static size_t          g_mapped;     /* of which readable */

/* Which source the spans actually came from, which is not the same as which
 * one was available: a core can declare a map that resolves nothing, and
 * reporting "via the core's memory map" after falling back off it is the
 * report contradicting the warning printed one line above it. */
static bool g_used_map;

static unsigned g_console;
static bool     g_supported = true;  /* until a core says otherwise */
static bool     g_support_stated;    /* ...and whether it ever said anything */

/* Kept so a map arriving AFTER the load can be acted on. Most cores declare
 * theirs inside retro_load_game, but the API does not require it and some send
 * one on a region or cartridge change, which is exactly when the old pointers
 * stop being right. */
static diatom_core *g_core;

static void pending_drop(void);

void diatom_cheevos_reset(void)
{
	memset(g_desc, 0, sizeof g_desc);
	memset(g_span, 0, sizeof g_span);
	g_ndesc = 0;
	g_nspan = 0;
	g_total = 0;
	g_mapped = 0;
	g_supported = true;
	g_support_stated = false;
	g_core = NULL;
	diatom_cheevos_unload();
	pending_drop();
	/* g_console is NOT cleared: it is the launcher's statement about the
	 * content it is about to ask for, and it arrives before the load. */
}

static void   report(void);
static size_t resolve_now(diatom_core *c);

void diatom_cheevos_set_console(unsigned ra_console_id)
{
	if (g_console == ra_console_id) return;
	g_console = ra_console_id;

	/* The address space is laid out per console, so changing the console
	 * changes every address in it. Re-resolving here rather than leaving it to
	 * the caller, for the same reason note_map does: a launcher that hands
	 * over a set mid-game - the normal path when the set was still
	 * downloading - would otherwise get a console it named and a map
	 * laid out for the one before it.
	 *
	 * Seen on the device: a SNES game started with no set, resolved as
	 * "Unknown", and kept that layout after SETCHEEVOS said console 3. It
	 * happened to work, because the fallback puts system RAM first and RA puts
	 * SNES work RAM first too - which is luck, not design, and not true of
	 * every console. */
	if (g_core) {
		const size_t before = g_mapped;

		resolve_now(g_core);
		if (g_mapped != before || g_nspan) report();
	}
}

void diatom_cheevos_note_support(bool supported)
{
	g_supported = supported;
	g_support_stated = true;
}

void diatom_cheevos_note_map(const void *mmap_v)
{
	const struct retro_memory_map *m = mmap_v;
	unsigned i;

	g_ndesc = 0;
	if (!m || !m->descriptors) return;

	for (i = 0; i < m->num_descriptors && g_ndesc < DIATOM_MEM_DESCS; i++) {
		const struct retro_memory_descriptor *d = &m->descriptors[i];

		/* A descriptor with no pointer describes an address range that maps
		 * to nothing readable - a mirror of something already claimed, or
		 * hardware. It is kept anyway, pointer and all: it still CLAIMS those
		 * addresses, and dropping it would let a later descriptor answer for
		 * them. The mapping turns it into a hole. */
		g_desc[g_ndesc].ptr = d->ptr ? (uint8_t *)d->ptr + d->offset : NULL;
		g_desc[g_ndesc].start      = d->start;
		g_desc[g_ndesc].select     = d->select;
		g_desc[g_ndesc].disconnect = d->disconnect;
		g_desc[g_ndesc].len        = d->len;
		g_ndesc++;
	}

	if (i < m->num_descriptors)
		diatom_port_log(DIATOM_LOG_WARN,
		                "cheevos: core declared more memory regions than we keep");

	/* A map that lands after the load replaces the one the load produced.
	 * Silent unless the answer actually changed, because a core is free to
	 * re-send the same map and a log line per frame is not information. */
	if (g_core) {
		const size_t before = g_mapped;

		resolve_now(g_core);
		if (g_mapped != before) report();
	}
}

/* ---------------------------------------------------------------- mapping */

static void span_add(uint8_t *data, size_t size)
{
	if (size == 0) return;

	/* Merge with the previous span when the two are one run of host memory,
	 * or both holes. The NES alone is eleven console regions over three
	 * descriptors; without merging, the interesting cores would spend the
	 * span budget on bookkeeping. */
	if (g_nspan > 0) {
		diatom_mem_span *last = &g_span[g_nspan - 1];

		if ((!data && !last->data) ||
		    (data && last->data && data == last->data + last->size)) {
			last->size += size;
			g_total    += size;
			if (data) g_mapped += size;
			return;
		}
	}

	if (g_nspan == DIATOM_MEM_SPANS) {
		diatom_port_log(DIATOM_LOG_WARN,
		                "cheevos: out of memory spans; the tail of the address "
		                "space is unreadable");
		return;
	}

	g_span[g_nspan].data = data;
	g_span[g_nspan].size = size;
	g_nspan++;
	g_total += size;
	if (data) g_mapped += size;
}

/* Which descriptor claims a console address, and where in it the address
 * lands. libretro's rule: `select` says which bits of the address must match
 * `start`, and `disconnect` says which bits are not wired to the memory chip
 * at all and have to be squeezed out. First match wins, per the header. */
static const kept_descriptor *desc_for(uint32_t real_address, size_t *offset)
{
	int i;

	for (i = 0; i < g_ndesc; i++) {
		const kept_descriptor *d = &g_desc[i];
		uint32_t reduced, disconnect;

		if (d->select == 0) {
			/* No select: start and len are the whole mapping, each byte
			 * once. */
			if (real_address >= d->start && real_address < d->start + d->len) {
				*offset = real_address - d->start;
				return d;
			}
			continue;
		}

		if (((uint32_t)d->start ^ real_address) & (uint32_t)d->select) continue;

		reduced    = real_address - (uint32_t)d->start;
		disconnect = (uint32_t)d->disconnect;

		/* Remove the disconnected bits and close the gaps they leave. From
		 * RetroArch's mmap_reduce by way of rcheevos. */
		while (disconnect) {
			const uint32_t low = (disconnect - 1) & ~disconnect;

			reduced    = (reduced & low) | ((reduced >> 1) & ~low);
			disconnect = (disconnect & (disconnect - 1)) >> 1;
		}

		/* A descriptor can match the select bits and still be too small to
		 * hold the address; that is not this one, so keep looking. */
		if (reduced < d->len) {
			*offset = reduced;
			return d;
		}
	}

	*offset = 0;
	return NULL;
}

/* Defined below, beside the other libretro accessors. */
static void core_memory(diatom_core *c, unsigned retro_type,
                        uint8_t **data, size_t *size);

/* The core's own blocks, gathered once so the descriptor loop does not ask
 * the core the same three questions for every region it walks. */
typedef struct {
	uint8_t *base[3];
	size_t   size[3];
} core_blocks;

static void blocks_of(diatom_core *c, core_blocks *b)
{
	static const unsigned kind[3] = {
		RETRO_MEMORY_SYSTEM_RAM, RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_VIDEO_RAM
	};
	int i;

	for (i = 0; i < 3; i++) core_memory(c, kind[i], &b->base[i], &b->size[i]);
}

/* How many bytes really exist behind a descriptor's pointer.
 *
 * A DESCRIPTOR'S `len` IS ITS ADDRESS WINDOW, NOT ITS ALLOCATION, and nothing
 * requires a core to make them the same. Reading to `len` therefore reads off
 * the end of the block whenever they differ, and the addresses in between are
 * a hole rather than a short read - they are still claimed by the descriptor,
 * so they have to be spanned or every later address shifts.
 *
 * MBC2 is the case that makes the gap concrete rather than theoretical: the
 * Game Boy's cartridge RAM window is 8KB and mGBA allocates 256 bytes for it,
 * because the mapper keeps 512 nibbles internally instead of driving a RAM
 * chip. That is a window thirty-two times its allocation, in a shipped core.
 *
 * BE CLEAR THAT THIS FIXED NOTHING WE HAVE SEEN. The MBC2 crash chased on
 * 2026-09-09 was inside mGBA, on its own sramBank, and no clamp here would
 * have stopped it.
 *
 * Whether an MBC2 cart even reaches this function turns on something
 * unrelated to the mapper: whether RetroAchievements knows the title. X
 * resolves as Unknown and takes the retro_get_memory_data path; Kirby's
 * Pinball Land resolves as GameBoy and maps twelve spans through here. So
 * this code IS exercised by an MBC2 cart. What is NOT established is the
 * clamp ever firing, which needs a span measured shorter than its descriptor
 * claims, and no build carrying this code has run on the device yet.
 *
 * The three blocks retro_get_memory_data answers for are the only memory
 * whose true size can be asked for, so a pointer inside one of them is
 * clamped to the end of it. A pointer belonging to none is left alone rather
 * than rejected: cores describe memory through their map that they expose by
 * no other route, and refusing to read it would break every core whose map is
 * honest to fix a hypothetical one whose window overruns. */
static size_t bytes_behind(const core_blocks *b, const uint8_t *p)
{
	int i;

	for (i = 0; i < 3; i++)
		if (b->base[i] && p >= b->base[i] && p < b->base[i] + b->size[i])
			return (size_t)(b->base[i] + b->size[i] - p);
	return (size_t)-1;                       /* not ours to bound */
}

static void map_from_descriptors(diatom_core *c,
                                 const rc_memory_regions_t *regions)
{
	core_blocks blocks;
	uint32_t i;

	blocks_of(c, &blocks);

	for (i = 0; i < regions->num_regions; i++) {
		const rc_memory_region_t *r = &regions->region[i];
		size_t   remaining = (size_t)(r->end_address - r->start_address) + 1;
		uint32_t real      = r->real_address;
		size_t   flip      = 0;

		while (remaining > 0) {
			const kept_descriptor *d;
			size_t   offset = 0, run, lim;
			uint8_t *at;

			d = desc_for(real, &offset);
			if (!d) {
				/* The gap may only last until the next time the lowest
				 * disconnected bit flips, and what follows may well be
				 * mapped. Skip that far rather than abandoning the region. */
				if (flip && remaining > flip) {
					span_add(NULL, flip);
					remaining -= flip;
					real      += (uint32_t)flip;
					flip       = 0;
					continue;
				}
				span_add(NULL, remaining);
				break;
			}

			/* Measured from the descriptor's BASE, not from the address
			 * this iteration reached: clamping the running pointer would
			 * shorten one span and then let the next iteration start at the
			 * end of the block, where it belongs to no block at all and the
			 * clamp would not fire. Bounding the window once is stable for
			 * every pass over it. */
			lim = d->len;
			if (d->ptr) {
				const size_t cap = bytes_behind(&blocks, d->ptr);

				if (cap < lim) lim = cap;
			}

			/* Past what the core allocated is a hole, not a short read. The
			 * addresses are still claimed by this descriptor, so they have to
			 * be spanned or every later address shifts. */
			at  = (d->ptr && offset < lim) ? d->ptr + offset : NULL;
			run = offset < lim ? lim - offset : d->len - offset;

			if (d->disconnect && run > d->disconnect) {
				/* The longest run we can read straight through ends where the
				 * lowest disconnected bit next changes. */
				flip = d->disconnect & (~d->disconnect + 1);
				run  = flip - (real & (flip - 1));
			}

			if (run == 0) {          /* no progress possible; stop guessing */
				span_add(NULL, remaining);
				break;
			}

			if (run > remaining) run = remaining;
			span_add(at, run);
			remaining -= run;
			real      += (uint32_t)run;
		}
	}
}

static unsigned retro_type_for(uint8_t rc_type)
{
	switch (rc_type) {
	case RC_MEMORY_TYPE_SAVE_RAM:  return RETRO_MEMORY_SAVE_RAM;
	case RC_MEMORY_TYPE_VIDEO_RAM: return RETRO_MEMORY_VIDEO_RAM;
	default:                       return RETRO_MEMORY_SYSTEM_RAM;
	}
}

static void core_memory(diatom_core *c, unsigned retro_type,
                        uint8_t **data, size_t *size)
{
	*data = NULL;
	*size = 0;
	/* game_loaded IS PART OF THE GUARD, not a nicety. g_core here can be the
	 * PREVIOUS game's core: diatom_cheevos_set_console re-resolves the moment
	 * the launcher names a new console, and that happens before
	 * diatom_cheevos_reset clears g_core, which does not run until
	 * diatom_core_start. Asking a core for its memory after its game has been
	 * unloaded is asking it to dereference something it has freed. Measured
	 * 2026-09-10: SIGSEGV inside mGBA on the first NES launch after a GBA one,
	 * every time, because the clamp made this the first code to call into a
	 * core from a path that only ever walked descriptors before. */
	if (!c || !c->game_loaded || !c->get_memory_data || !c->get_memory_size)
		return;

	*data = c->get_memory_data(retro_type);
	*size = *data ? c->get_memory_size(retro_type) : 0;
	if (!*size) *data = NULL;
}

/* No memory map: the console's regions have to be found by offsetting into
 * whatever retro_get_memory_data hands back for each kind of memory. */
static void map_from_core(diatom_core *c, const rc_memory_regions_t *regions)
{
	uint32_t i, j;
	bool disjoint = false;

	for (i = 0; i < regions->num_regions; i++) {
		const rc_memory_region_t *r  = &regions->region[i];
		const size_t             want = (size_t)(r->end_address - r->start_address) + 1;
		const unsigned           rt   = retro_type_for(r->type);
		uint32_t base = 0;
		uint8_t *data;
		size_t   size, offset;

		/* A 64KB-or-larger hole in an address space bigger than 16MB is
		 * padding put there to keep real addresses aligned, which means the
		 * console's memory is not one run and cannot be reached by offsetting
		 * into system RAM. Stop resolving; the rest becomes holes. */
		if (!disjoint && r->type == RC_MEMORY_TYPE_UNUSED && want >= 0x10000 &&
		    regions->region[regions->num_regions - 1].end_address > 0x01000000)
			disjoint = true;

		/* Where this kind of memory starts in the console's space, so the
		 * offset is measured into the core's block and not into the map. */
		for (j = 0; j <= i; j++) {
			if (retro_type_for(regions->region[j].type) == rt) {
				base = regions->region[j].start_address;
				break;
			}
		}
		offset = r->start_address - base;

		if (disjoint) {
			data = NULL;
			size = want;
		} else {
			core_memory(c, rt, &data, &size);
		}

		if (offset < size) {
			size -= offset;
			if (data) data += offset;
		} else {
			data = NULL;
			size = 0;
		}

		if (want > size) {
			span_add(data, size);
			span_add(NULL, want - size);
		} else {
			span_add(data, want);
		}
	}
}

/* No console table either. rcheevos assumes system RAM then save RAM in that
 * case, and so does this: it is the layout the simplest sets are written
 * against, and being wrong here is no worse than mapping nothing. */
static void map_without_regions(diatom_core *c)
{
	uint8_t *data;
	size_t   size;

	core_memory(c, RETRO_MEMORY_SYSTEM_RAM, &data, &size);
	span_add(data, size);
	core_memory(c, RETRO_MEMORY_SAVE_RAM, &data, &size);
	span_add(data, size);
}

static size_t resolve_now(diatom_core *c)
{
	const rc_memory_regions_t *regions = rc_console_memory_regions(g_console);

	memset(g_span, 0, sizeof g_span);
	g_nspan  = 0;
	g_total  = 0;
	g_mapped = 0;

	g_used_map = false;

	if (!regions || regions->num_regions == 0) {
		map_without_regions(c);
		return g_mapped;
	}

	if (g_ndesc > 0) {
		map_from_descriptors(c, regions);
		g_used_map = true;

		/* A map that maps nothing is not a map. snes9x2010 declares one whose
		 * descriptors do not cover the addresses RetroAchievements uses for
		 * the SNES, and following it produced 0 of 657408 bytes readable -
		 * every condition reading zero, silently, for a game with a set
		 * loaded. retro_get_memory_data still answers, so use it.
		 *
		 * This is a fallback and not a preference: where a map does resolve,
		 * it is richer and reaches memory the plain call cannot. */
		if (g_mapped == 0) {
			char msg[160];

			snprintf(msg, sizeof msg,
			         "cheevos: the core's %d-descriptor map resolves none of "
			         "%s's address space; using retro_get_memory_data",
			         g_ndesc, rc_console_name(g_console));
			diatom_port_log(DIATOM_LOG_WARN, msg);

			memset(g_span, 0, sizeof g_span);
			g_nspan = 0;
			g_total = 0;
			g_used_map = false;
			map_from_core(c, regions);
		}
		return g_mapped;
	}

	map_from_core(c, regions);
	return g_mapped;
}

static void report(void)
{
	char msg[192];

	snprintf(msg, sizeof msg,
	         "cheevos: %s via %s: %zu of %zu bytes readable, %d spans%s",
	         rc_console_name(g_console),
	         g_used_map ? "the core's memory map" : "retro_get_memory_data",
	         g_mapped, g_total, g_nspan,
	         g_supported ? "" : " (core says achievements are unsupported)");

	/* A core that offered nothing and claimed nothing is the ordinary case for
	 * a core that is not an emulator, and not worth a warning. A core that
	 * declared a map, or said in so many words that it supports achievements,
	 * and still resolves to nothing is a real problem: every condition would
	 * read zero, and some conditions are true when their address is zero. */
	diatom_port_log(g_mapped == 0 && (g_ndesc > 0 ||
	                                  (g_support_stated && g_supported))
	                    ? DIATOM_LOG_WARN : DIATOM_LOG_INFO,
	                msg);
}

/* ------------------------------------------------------ late memory */

/* Memory a core maps after its game has loaded. PPSSPP is the one that
 * needs this: its retro_get_memory_data answers NULL until the deferred
 * boot inside retro_run has mapped the PSP's memory (its libretro.cpp says
 * as much), seconds into the game on the Pixel 2, and resolving only after
 * retro_load_game found 0 bytes - so a PSP set was loaded, watched nothing
 * and fired nothing for the whole session, with only the log saying so.
 *
 * So while a set is loaded the core is asked again every LATE_EVERY frames:
 * for as long as it has offered nothing, and after that until it has given
 * the same answer LATE_STEADY looks in a row, or LATE_LOOKS looks have
 * passed. A core whose memory is there from the start answers the same at
 * once and is left alone after five seconds; the cost is the few calls a
 * resolve makes, every half second. A map the core declared is not asked
 * again: its pointers are fixed, and a new SET_MEMORY_MAPS re-resolves on
 * its own (diatom_cheevos_note_map).
 *
 * From nothing to something, nothing is reset: no frame was evaluated, so
 * every trigger is as the set loaded it, or as a state restored it. From
 * something to something else - more memory, or the same moved - the
 * runtime IS reset, as a state load resets it: hit counts and deltas read
 * through the old pointers belong to memory that is not there now, and
 * rc_reset_trigger also puts an achievement marked disabled back to
 * waiting, which must see its condition false before it can fire. */
#define LATE_EVERY  30
#define LATE_STEADY 10
#define LATE_LOOKS  120

static unsigned g_late_frames, g_late_looks, g_late_steady;

static uint64_t span_signature(void)
{
	uint64_t h = 1469598103934665603ull;
	int i;

	for (i = 0; i < g_nspan; i++) {
		h = (h ^ (uint64_t)(uintptr_t)g_span[i].data) * 1099511628211ull;
		h = (h ^ (uint64_t)g_span[i].size) * 1099511628211ull;
	}
	return h ^ (uint64_t)g_mapped;
}

static bool late_due(void)
{
	if (++g_late_frames < LATE_EVERY) return false;
	g_late_frames = 0;
	if (!g_core || g_used_map) return false;
	if (g_mapped == 0) return true;
	return g_late_looks++ < LATE_LOOKS && g_late_steady < LATE_STEADY;
}

static void late_look(void);

size_t diatom_cheevos_resolve(diatom_core *c)
{
	g_core = c;
	g_late_frames = g_late_looks = g_late_steady = 0;
	resolve_now(c);
	report();
	return g_mapped;
}

/* ---------------------------------------------------------------- reading */

uint32_t diatom_cheevos_peek(uint32_t address, uint32_t num_bytes, void *ud)
{
	uint8_t  buf[4];
	uint32_t got = 0;
	int      i;

	(void)ud;
	if (num_bytes == 0 || num_bytes > sizeof buf) return 0;

	for (i = 0; i < g_nspan && got < num_bytes; i++) {
		const size_t size = g_span[i].size;
		size_t       run;

		if (address >= size) {          /* not here; the space is contiguous */
			address -= (uint32_t)size;
			continue;
		}
		if (!g_span[i].data) return 0;  /* a hole: refuse rather than invent */

		run = size - address;
		if (run > num_bytes - got) run = num_bytes - got;
		memcpy(buf + got, g_span[i].data + address, run);
		got    += (uint32_t)run;
		address = 0;
	}

	/* All of it or none. A short read padded with zeroes is a value, and a
	 * value is something a condition can compare against and fire on. */
	if (got != num_bytes) return 0;

	switch (num_bytes) {
	case 1:  return buf[0];
	case 2:  return (uint32_t)buf[0] | ((uint32_t)buf[1] << 8);
	case 3:  return (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
	                ((uint32_t)buf[2] << 16);
	default: return (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
	                ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
	}
}

/* ------------------------------------------------- the set, and the frames */

/* The evaluator. Everything about a condition - deltas, hit counts, alt
 * groups, AndNext chains - is rcheevos' problem, which is the whole reason it
 * is vendored. Diatom's side is memory and a clock. */
static rc_runtime_t g_rt;
static bool         g_rt_live;

/* What has fired this session.
 *
 * Kept because rc_runtime_reset - which a state load must call, since hit
 * counts and deltas belong to a timeline that no longer exists - puts an
 * already-TRIGGERED achievement back to active, so playing forward fires it
 * again. Measured on the device 2026-08-29: a Contra session with four state
 * restores in it reported the same unlock twice.
 *
 * So a fired achievement is deactivated outright and remembered here. The
 * runtime then has nothing to revive, and this list is what tells emit() that
 * a trigger which is now absent is absent because it was earned rather than
 * because its memory was invalid. */
#define CHEEVOS_FIRED_MAX 512
static uint32_t g_fired[CHEEVOS_FIRED_MAX];
static int      g_nfired;

/* How many the launcher asked for. Deactivating does not null a trigger, it
 * REMOVES it and shrinks trigger_count, so the runtime's own count stops being
 * the size of the set the moment anything unlocks. */
static int      g_nloaded;

static bool already_fired(uint32_t id)
{
	int i;
	for (i = 0; i < g_nfired; i++) if (g_fired[i] == id) return true;
	return false;
}

static const char *state_name(uint8_t state)
{
	switch (state) {
	case RC_TRIGGER_STATE_TRIGGERED: return "unlocked";
	case RC_TRIGGER_STATE_PRIMED:    return "primed";
	case RC_TRIGGER_STATE_PAUSED:    return "paused";
	case RC_TRIGGER_STATE_DISABLED:  return "disabled";
	default:                         return "active";
	}
}

/* ---------------------------------------------------- progress, reported */

/* An achievement that counts something - coins, rings, wins - has a measured
 * value, and rcheevos says each time it moves. The launcher shows it ("74 /
 * 100") over the game, as RetroArch shows rc_client's progress indicator,
 * and on rc_client's terms (rc_client.c, rc_client_do_frame_process_
 * achievements): one indicator, not one per achievement, for the one moved
 * that is closest to its target, and a count kept as a percent only when
 * its percent moves. Before, each achievement that moved had its own pop-up
 * every PROGRESS_GAP_MS, queued one after another: a game counting several
 * things at once (Tetris' lines and score) kept them over the bottom of the
 * screen without a break (RG SP, 2026-12-11).
 *
 * Not at the rate memory moves: a count that changes every frame would be
 * sixty lines a second over the socket and sixty pictures rendered. At most
 * one line every PROGRESS_GAP_MS; the closest move inside the gap is held
 * and sent when it ends, at its value then. Never at 0 and never at the
 * target - the unlock says that - and only past the best this game has
 * shown (progbest.h).
 *
 * PROGRESS_GAP_MS is the maintainer's choice, not rc_client's, and no root
 * fix: rc_client updates its small indicator in place at every move and
 * hides it two seconds after the last, where the launcher shows each line
 * as a banner over the bottom of the screen. A count that climbs all game
 * long - Game Boy Tetris' score, measured toward 20,000 to 200,000 in set
 * 46824 and on - beats its best at nearly every move, and two seconds apart
 * the banners never left the screen (RG SP, 2026-12-11). The maintainer
 * asked for at most one in ten seconds. Unlocks are not held by it. */
#define PROGRESS_GAP_MS 10000   /* maintainer-requested limit, 2026-12-11 */

static uint64_t g_prog_at;        /* when the last line went, ms; 0 none yet */
static bool     g_prog_held;      /* a move waiting for the gap to end */
static uint32_t g_prog_id;        /* ...the closest one's */
static double   g_prog_near;      /* ...and how near its target, 0..1 */

static uint64_t mono_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint64_t (*now_ms)(void) = mono_ms;

void diatom_cheevos_clock(uint64_t (*fn)(void)) { now_ms = fn ? fn : mono_ms; }

/* Each achievement's best shown this game: a count the game resets says
 * nothing until it passes it (progbest.h) */
static progbest g_best;

/* The achievement's count as it would be shown, and what its best is kept
 * in: the value, or for one rcheevos writes as a percent the percent, which
 * is all a reader sees move. False for nothing worth showing. */
static bool progress_now(uint32_t id, unsigned *value, unsigned *target, unsigned *kept)
{
	const rc_trigger_t *t = rc_runtime_get_achievement(&g_rt, id);

	if (!rc_runtime_get_achievement_measured(&g_rt, id, value, target) ||
	    *target < 2 || *value == 0 || *value >= *target)
		return false;
	*kept = t && t->measured_as_percent
	      ? (unsigned)((unsigned long long)*value * 100 / *target) : *value;
	return true;
}

/* The line, if the value is still one worth showing: a new best for the game */
static void progress_send(uint32_t id)
{
	unsigned value = 0, target = 0, kept = 0;
	char text[32];

	if (!progress_now(id, &value, &target, &kept) || !progbest_beats(&g_best, id, kept))
		return;
	if (rc_runtime_format_achievement_measured(&g_rt, id, text, sizeof text) <= 0)
		snprintf(text, sizeof text, "%u/%u", value, target);
	g_prog_at = now_ms();
	diatom_proto_send("CHEEVO\tid=%u\tstate=progress\tvalue=%u\ttarget=%u\ttext=%s",
	                  (unsigned)id, value, target, text);
}

/* A move: the candidate if it is a new best and nearer its target than the
 * one already held */
static void progress_moved(uint32_t id)
{
	unsigned value, target, kept;
	double near;

	if (!progress_now(id, &value, &target, &kept) || !progbest_would_beat(&g_best, id, kept))
		return;
	near = (double)value / target;
	if (g_prog_held && near <= g_prog_near) return;
	g_prog_held = true;
	g_prog_id = id;
	g_prog_near = near;
}

/* After each frame: the move held, sent once the gap since the last is over */
static void progress_flush(void)
{
	if (!g_prog_held || (g_prog_at && now_ms() - g_prog_at < PROGRESS_GAP_MS)) return;
	g_prog_held = false;
	progress_send(g_prog_id);
}

/* Three events are reported, and the choice is deliberate.
 *
 * TRIGGERED is the feature. DISABLED means the achievement referenced memory
 * that is not there, which without a report is indistinguishable from one the
 * player has not earned - the silent failure this whole file is arranged to
 * avoid. PROGRESS_UPDATED, held to one line every PROGRESS_GAP_MS for the
 * achievement closest to its target (progress_moved), is the launcher's
 * "74 / 100" (2026-11-05).
 *
 * PRIMED and UNPRIMED are not reported yet. They would let a launcher show
 * "one condition away", but they are edge events on game state and can arrive
 * often. Adding an event later costs nothing, because the launcher protocol
 * promises unknown verbs are ignored; removing chatter from a launcher that
 * came to depend on it costs a great deal. */
static void on_event(const rc_runtime_event_t *e)
{
	char msg[96];

	switch (e->type) {
	case RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED:
		if (already_fired(e->id)) break;
		if (g_nfired < CHEEVOS_FIRED_MAX) g_fired[g_nfired++] = e->id;
		/* Out of the runtime entirely, so no later reset can bring it back.
		 * Reporting an unlock twice would have a launcher count it twice, and
		 * once unlocks are submitted it would send it twice. */
		rc_runtime_deactivate_achievement(&g_rt, e->id);
		diatom_proto_send("CHEEVO\tid=%u\tstate=unlocked", (unsigned)e->id);
		snprintf(msg, sizeof msg, "cheevos: %u unlocked", (unsigned)e->id);
		diatom_port_log(DIATOM_LOG_INFO, msg);
		break;
	case RC_RUNTIME_EVENT_ACHIEVEMENT_PROGRESS_UPDATED:
		progress_moved(e->id);
		break;
	case RC_RUNTIME_EVENT_ACHIEVEMENT_DISABLED:
		diatom_proto_send("CHEEVO\tid=%u\tstate=disabled", (unsigned)e->id);
		snprintf(msg, sizeof msg,
		         "cheevos: %u disabled; it reads memory this core does not map",
		         (unsigned)e->id);
		diatom_port_log(DIATOM_LOG_WARN, msg);
		break;
	default:
		break;
	}
}

/* Progress a state carried while no set was running, for the set's activation
 * (diatom_cheevos_progress_restore). The last game's is dropped with its
 * memory map, in diatom_cheevos_reset. */
static uint8_t *g_pending;
static uint32_t g_npending;

static void pending_drop(void)
{
	free(g_pending);
	g_pending = NULL;
	g_npending = 0;
}

/* Into the live runtime: false, and the runtime reset, if rcheevos refuses it */
static bool progress_apply(const uint8_t *buf, uint32_t size)
{
	char msg[96];
	int rc = rc_runtime_deserialize_progress_sized(&g_rt, buf, size, NULL);

	if (rc != RC_OK) {
		snprintf(msg, sizeof msg, "cheevos: progress refused (%s); starting over",
		         rc_error_str(rc));
		diatom_port_log(DIATOM_LOG_WARN, msg);
		rc_runtime_reset(&g_rt);
		return false;
	}
	diatom_port_log(DIATOM_LOG_INFO, "cheevos: progress restored from the state");
	return true;
}

uint32_t diatom_cheevos_progress_size(void)
{
	return g_rt_live && g_rt.trigger_count ? rc_runtime_progress_size(&g_rt, NULL) : 0;
}

bool diatom_cheevos_progress_save(uint8_t *buf, uint32_t size)
{
	return g_rt_live && size &&
	       rc_runtime_serialize_progress_sized(buf, size, &g_rt, NULL) == RC_OK;
}

void diatom_cheevos_progress_restore(const uint8_t *buf, uint32_t size)
{
	pending_drop();
	if (!buf || !size) {
		diatom_cheevos_runtime_reset();
		return;
	}
	if (g_rt_live) {
		progress_apply(buf, size);
		return;
	}
	if ((g_pending = malloc(size))) {
		memcpy(g_pending, buf, size);
		g_npending = size;
	}
}

void diatom_cheevos_unload(void)
{
	if (g_rt_live) {
		rc_runtime_destroy(&g_rt);
		g_rt_live = false;
	}
	g_nfired = 0;
	g_nloaded = 0;
	g_prog_at = 0;
	g_prog_held = false;
	progbest_clear(&g_best);
}

int diatom_cheevos_load(const char *path)
{
	/* getline, not a fixed buffer, and this is measured rather than cautious.
	 * Across 428 achievements from four RetroAchievements sets on 2026-08-29
	 * the median condition string is 113 characters and the longest is 30,897
	 * - Gran Turismo 2. Any buffer chosen by intuition would have been too
	 * small,
	 * and the failure would have been an achievement that quietly never fires,
	 * on the hardest achievements in the hardest games. */
	char  *line = NULL;
	size_t cap  = 0;
	char   msg[256];
	FILE  *f;
	int    ok = 0, bad = 0;

	/* A set replaced while one runs - the launcher's trimmed watch list a few
	 * seconds in - keeps the progress made so far: held as if a state had
	 * carried it, and applied below. */
	if (g_rt_live && !g_pending) {
		uint32_t n = diatom_cheevos_progress_size();

		if (n && (g_pending = malloc(n))) {
			if (diatom_cheevos_progress_save(g_pending, n)) g_npending = n;
			else pending_drop();
		}
	}
	diatom_cheevos_unload();
	if (!path || !*path) { pending_drop(); return 0; }

	f = fopen(path, "r");
	if (!f) {
		snprintf(msg, sizeof msg, "cheevos: cannot read the set at %s", path);
		diatom_port_log(DIATOM_LOG_WARN, msg);
		return 0;
	}

	rc_runtime_init(&g_rt);
	g_rt_live = true;

	while (getline(&line, &cap, f) > 0) {
		unsigned long id;
		char *tab, *end;
		int rc;

		line[strcspn(line, "\r\n")] = '\0';
		if (!line[0] || line[0] == '#') continue;

		tab = strchr(line, '\t');
		if (!tab) { bad++; continue; }
		*tab++ = '\0';

		id = strtoul(line, &end, 10);
		if (end == line || *end || id == 0) { bad++; continue; }

		/* Anything past a second tab is room the format leaves for a title
		 * or points later, and is not read here. */
		end = strchr(tab, '\t');
		if (end) *end = '\0';

		rc = rc_runtime_activate_achievement(&g_rt, (uint32_t)id, tab, NULL, 0);
		if (rc == RC_OK) {
			ok++;
		} else {
			bad++;
			snprintf(msg, sizeof msg, "cheevos: %lu rejected: %s",
			         id, rc_error_str(rc));
			diatom_port_log(DIATOM_LOG_WARN, msg);
		}
	}
	free(line);
	fclose(f);

	g_nloaded = ok;
	if (g_pending) {
		if (ok) progress_apply(g_pending, g_npending);
		pending_drop();
	}
	snprintf(msg, sizeof msg, "cheevos: %d watched, %d rejected, from %s",
	         ok, bad, path);
	diatom_port_log(bad ? DIATOM_LOG_WARN : DIATOM_LOG_INFO, msg);

	/* A set with nothing readable underneath it evaluates every condition
	 * against zero, and some conditions are true when their address is zero.
	 * Say so rather than firing achievements at a player who did nothing. */
	if (ok && g_mapped == 0)
		diatom_port_log(DIATOM_LOG_WARN,
		                "cheevos: a set is loaded but no memory resolved; "
		                "nothing will be evaluated");
	return ok;
}

static void late_look(void)
{
	const size_t   before = g_mapped;
	const uint64_t was    = span_signature();
	char msg[192];

	resolve_now(g_core);
	if (span_signature() == was) {
		if (g_mapped) g_late_steady++;
		return;
	}
	g_late_steady = 0;
	snprintf(msg, sizeof msg,
	         "cheevos: %s's memory changed after the load: %zu of %zu bytes "
	         "readable, %zu before%s",
	         rc_console_name(g_console), g_mapped, g_total, before,
	         before && g_rt_live ? "; the set starts over" : "");
	diatom_port_log(DIATOM_LOG_INFO, msg);
	if (before && g_rt_live) rc_runtime_reset(&g_rt);
}

/* A cheat has been on in this game (cheats.h): nothing is evaluated */
static bool g_paused_cheats;

void diatom_cheevos_pause(bool on) { g_paused_cheats = on; }

void diatom_cheevos_frame(void)
{
	if (g_paused_cheats) return;
	/* Both guards matter. Without a set there is nothing to do; without
	 * memory, every peek returns zero and the runtime would happily conclude
	 * things about a console that is not there. Between them, a core that
	 * maps its memory late is asked again (late_look). */
	if (!g_rt_live) return;
	if (late_due()) late_look();
	if (g_mapped == 0) return;

	rc_runtime_do_frame(&g_rt, on_event, diatom_cheevos_peek, NULL, NULL);
	progress_flush();
}

void diatom_cheevos_runtime_reset(void)
{
	if (g_rt_live) rc_runtime_reset(&g_rt);
}

void diatom_cheevos_emit(void)
{
	uint32_t i, n = g_rt_live ? g_rt.trigger_count : 0;
	int k;

	/* `count` is the SET, not what the runtime still holds. An unlocked
	 * achievement has been deactivated and is gone from the runtime, so
	 * reporting trigger_count would tell a launcher the set shrank every time
	 * the player earned something. */
	diatom_proto_send("CHEEVOS\tconsole=%u\tcount=%d\tunlocked=%d"
	                  "\tmemory=%zu\tspans=%d%s",
	                  g_console, g_nloaded, g_nfired, g_mapped, g_nspan,
	                  g_paused_cheats ? "\tpaused=cheats" : "");

	for (i = 0; i < n; i++) {
		const rc_runtime_trigger_t *rt = &g_rt.triggers[i];

		diatom_proto_send("CHEEVO\tid=%u\tstate=%s", (unsigned)rt->id,
		                  rt->trigger ? state_name(rt->trigger->state)
		                              : "disabled");
	}
	/* Then the ones the runtime no longer has, because they are done. */
	for (k = 0; k < g_nfired; k++)
		diatom_proto_send("CHEEVO\tid=%u\tstate=unlocked", (unsigned)g_fired[k]);
}

/* ---------------------------------------------------------------- reports */

size_t diatom_cheevos_total_bytes(void)  { return g_total; }
int    diatom_cheevos_span_count(void)   { return g_nspan; }
