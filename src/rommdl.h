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
 * in place only whole (net_get_async_hdr), straight into the shelf's folder
 * - Roms/<folder>/<file>, the folder the shelf reads - so a game that came
 * is on its shelf at the next rescan, with nothing moved.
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
} rommdl_state;

typedef struct {
	long rom, file_id;
	char tag[8];
	char dir[512];                 /* Roms/<folder>, where it goes */
	char file[ROMM_FILE_MAX];
	char title[ROMM_NAME_MAX];
	long long bytes;
	rommdl_state state;
	int  http;                     /* a FAILED one's answer, 0 for none */
} rommdl_item;

/* Add a file to the queue and start the lane when it is not running. False
 * when the queue is full, the handheld is not paired, or the same file is
 * already waiting. */
bool rommdl_add(long rom, long file_id, const char *tag, const char *dir,
                const char *file, const char *title, long long bytes);

/* What is in the queue, for the page: `n` items, the first the oldest. The
 * done ones stay until rommdl_clear_done. */
const rommdl_item *rommdl_items(int *n);
/* How far the one going has got, 0 to 100 */
int  rommdl_going_pct(void);
void rommdl_clear_done(void);
/* Games came since the shelf was last read: the shelf reads the card again
 * (rescan_all) and calls this */
bool rommdl_shelf_due(bool take);

/* The id a file on the card came from RomM as, 0 for one that did not */
long rommdl_rom_of(const char *tag, const char *file);

#endif
