/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMSAVE_H
#define ZYPEROS_ROMMSAVE_H

#include <stdbool.h>
#include <stddef.h>

/* A game's battery save kept the same on the RomM server and on every
 * handheld paired with it, and in RomM's own player in a browser.
 *
 * Only for a game that came from RomM (src/rommdl.h keeps its id), and only
 * its battery save: Saves/<game>.srm, the cartridge's RAM as the core gave
 * it, which is the file RomM's player (EmulatorJS) reads too. A game's
 * save state, its resume point, is src/rommstate.h's: between Retronos
 * handhelds alone, after this save and never at the same time.
 *
 * RomM decides, not the handheld. Each sync sends the save as it is - its
 * MD5, its time, its size - to /api/sync/negotiate in the slot "autosave",
 * the slot RomM's player uses too, scoped to that one game; the server
 * answers upload, download, conflict or nothing, from what this device last
 * saw of it. So a save is never sent over one the server has newer, and
 * never fetched over one this handheld changed since.
 *
 *   before a game starts: rommsave_pull - the server's save fetched if it
 *     is newer, the one it replaces kept in Saves/.romm/ first. Blocking,
 *     with a short timeout, behind the launch's panel; no network is no
 *     sync, said in the log, and the game starts on the card's save.
 *   after it ends: rommsave_push_start - the save sent if it changed, on a
 *     thread of its own, behind the shelf.
 *   a conflict (both changed): the player picks, rommsave_resolve. */

typedef enum {
	ROMMSAVE_NONE,       /* not a RomM game, or nothing to do */
	ROMMSAVE_SAME,       /* both the same */
	ROMMSAVE_FETCHED,    /* the server's came */
	ROMMSAVE_SENT,       /* this one went */
	ROMMSAVE_CONFLICT,   /* both changed since the last sync */
	ROMMSAVE_OFFLINE,    /* no answer */
	ROMMSAVE_FAILED,     /* an answer, and not the one wanted */
} rommsave_result;

/* Whether a shelf's games keep their save as Saves/<game>.srm: a libretro
 * core's, through Diatom. Not a port, a standalone program, PSP (its own
 * SAVEDATA), PICO-8 or OpenBOR. Pure. */
bool rommsave_shelf_ok(const char *tag, const char *core);

/* Before `file` of shelf `tag` starts on `core`, with the saves in
 * `saves_dir`. */
rommsave_result rommsave_pull(const char *tag, const char *core, const char *file,
                              const char *saves_dir);
/* After it ended, behind the shelf: false when one is still going */
bool rommsave_push_start(const char *tag, const char *core, const char *file,
                         const char *saves_dir);
/* The last push's end, once: ROMMSAVE_NONE while one runs or none ran */
rommsave_result rommsave_push_poll(void);
bool rommsave_pushing(void);
/* A send going on behind the shelf, waited for and settled: before a game
 * starts, so its save is not fetched while it is being sent */
void rommsave_push_wait(void);

/* Saves waiting to go to RomM (played with RomM out of reach, or not sent
 * after), how many; the first of them sent now (false with none, a send
 * already going, or no network); and when a save last went or came */
int    rommsave_waiting(void);
bool   rommsave_push_waiting(void);
#include <time.h>
time_t rommsave_last_sync(void);

/* Each game's last sync, newest first, up to `max`: Save Sync's Latest.
 * `warn` for one left to decide (both changed, decided later). How many. */
typedef struct {
	char tag[8];
	char file[256];
	time_t when;
	bool warn;
} rommsave_event;
int rommsave_latest(rommsave_event *out, int max);
/* One game's, false when it never synced */
bool rommsave_last_of(const char *tag, const char *file, rommsave_event *out);
/* True when `tag`/`file` synced cleanly within ROMM_SYNC_FRESH_S and is
 * neither waiting to upload nor currently pushing */
bool rommsave_is_fresh(const char *tag, const char *file, time_t now);
/* Invalidate recent-sync freshness so the next launch asks RomM right away */
void rommsave_clear_fresh(void);
/* A shelf's games whose save is in step with RomM, how many */
int rommsave_synced(const char *tag);
/* Both changed and the player decided later: Latest says so */
void rommsave_later(const char *tag, const char *file);

/* A conflict settled: the server's save kept (fetched over this one, which
 * is kept in Saves/.romm/ first) or this one's (sent over the server's) */
rommsave_result rommsave_resolve(const char *tag, const char *core, const char *file,
                                 const char *saves_dir, bool keep_server);

/* ---- pure, for tools/romm-check.c --------------------------------------- */

/* The negotiate body for one game's save: `have` false sends no save, so
 * the server offers its own. False if it did not fit. */
bool rommsave_negotiate_json(const char *device, long rom, bool have,
                             const char *file_name, const char *emulator,
                             const char *md5, long long mtime, long long bytes,
                             char *out, size_t n);
/* The one operation in a negotiate reply for `rom`: its action, the
 * server's save id, and the session. */
typedef enum { ROMMSAVE_OP_NONE, ROMMSAVE_OP_UPLOAD, ROMMSAVE_OP_DOWNLOAD,
               ROMMSAVE_OP_CONFLICT, ROMMSAVE_OP_NOOP } rommsave_op;
rommsave_op rommsave_read_plan(const char *json, size_t len, long rom,
                               long *save_id, long *session);

#endif
