/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMDL_H
#define ZYPEROS_ROMMDL_H

#include <stdbool.h>

#include "dlq.h"
#include "romm.h"

/* Games downloaded from RomM, one after another, behind every screen.
 *
 * A lane of the downloads' queue (src/dlq.h, DLQ_ROMM), so it is what box
 * art and achievements are: it goes on with its page closed, waits while a
 * game runs, stops with POWER and below the card's floor, and shows in the
 * status corner's ring. Each file is a GET of RomM's content endpoint with
 * the pairing's token in its header, written through `<file>.part` and put
 * in place only whole (net_get_async_resume), straight into the shelf's folder
 * - Roms/<folder>/<file>, the folder the shelf reads - so a game that came
 * is on its shelf at the next rescan, with nothing moved.
 *
 * One file at a time (the owner's choice, 2026-12-10: the handheld stays
 * cool and a game being played does not stutter). A download that the
 * network drops keeps its .part and waits: for the Wi-Fi to come back, when
 * it is the Wi-Fi that went (main.c starts it again), or for Try Again on
 * the queue's page, when the Wi-Fi is there and RomM did not answer. Either
 * way it goes on from where it stopped.
 *
 * A game of several files (a disc set) is its files, each its own download,
 * side by side in the same folder, as a cue and its bins are kept.
 *
 * What came is kept against its RomM id in the device database,
 * "romm.rom.<tag>/<file>", which is how its save finds its way back to the
 * same game on the server (src/rommsave.h). */

#define ROMMDL_MAX 64

typedef enum {
	ROMMDL_QUEUED,
	ROMMDL_GOING,
	ROMMDL_DONE,
	ROMMDL_HAD,       /* already on the card, the same size: not downloaded */
	ROMMDL_FAILED,
	ROMMDL_WAIT_NET,  /* the Wi-Fi went: goes on when it is back */
	ROMMDL_WAIT_SERVER, /* RomM did not answer: goes on with Try Again */
} rommdl_state;

typedef struct {
	long rom, file_id;
	char tag[8];
	char folder[128];              /* shelf folder relative to P_ROMS for library.db */
	char dir[512];                 /* Roms/<folder>, where it goes */
	char file[ROMM_FILE_MAX];
	char title[ROMM_NAME_MAX];
	char cover_large[ROMM_URL_MAX];
	char cover_small[ROMM_URL_MAX];
	long long bytes;
	rommdl_state state;
	int  http;                     /* a FAILED one's answer, 0 for none */
} rommdl_item;

/* Add a file to the queue and start the lane when it is not running. False
 * when the queue is full, the handheld is not paired, or the same file is
 * already waiting. */
bool rommdl_add(long rom, long file_id, const char *tag, const char *folder,
                const char *dir, const char *file, const char *title, long long bytes,
                const char *cover_large, const char *cover_small);

/* What is in the queue, for the page: `n` items, the first the oldest. The
 * done ones stay until rommdl_clear_done. */
const rommdl_item *rommdl_items(int *n);
/* How far the one going has got, 0 to 100 */
int  rommdl_going_pct(void);
void rommdl_clear_done(void);
/* Games came since the shelf was last read: the shelf reads the card again
 * (rescan_all) and calls this */
bool rommdl_shelf_due(bool take);

/* The item at `at` taken out of the queue: stopped if it is the one going,
 * its .part deleted; the next goes on */
void rommdl_remove(int at);
/* Downloads waiting, for the Wi-Fi (`net`) or for RomM */
int  rommdl_waiting(bool net);
/* Start again what waits (and what failed, with `failed`), from where each
 * stopped: Try Again, or the Wi-Fi back */
void rommdl_retry(bool failed);

/* The id a file on the card came from RomM as, 0 for one that did not */
long rommdl_rom_of(const char *tag, const char *file);

/* Monotonic count of downloads that finished (DONE or HAD), so callers
 * caching card state know whenever a file landed even if g_q was trimmed. */
unsigned rommdl_done_gen(void);

#endif
