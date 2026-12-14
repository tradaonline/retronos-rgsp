/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMSTATE_H
#define ZYPEROS_ROMMSTATE_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

/* A RomM game's resume point - its auto state, the one Diatom writes as the
 * game ends and resumes from as it starts - kept the same between the
 * Retronos handhelds paired with one RomM.
 *
 * WHAT GOES UP. The state as Diatom wrote it (DIATOMST, LZ4: a GBA's is
 * ~100 KB, an N64's a few MB), with its picture as a PNG, under the name
 * "retronos-<core>.auto.state" and the emulator "retronos-<core>": the same
 * on every handheld, so each one's resume point is the same row on the
 * server, and a different core of the shelf is a different row. Not turned
 * into RetroArch's RASTATE for RomM's player in a browser: Diatom loads a
 * state only into the exact core and version that wrote it (diatom/src/
 * save.c state_apply), EmulatorJS runs other builds of the cores and its
 * RASTATE carries no version, so a state could only cross by guessing - and
 * a browser core fed another build's state can write a broken battery save,
 * which the save sync would then carry everywhere. The "retronos-" name is
 * no core the browser has, so its player never offers these.
 *
 * WHEN, and never two at a time:
 *   - after a game: only marked as waiting (rommstate_after), nothing sent;
 *   - on the shelf, with Wi-Fi up, no game running, no save being sent and
 *     no ROM downloading: the first waiting one sent, on a thread of its
 *     own (rommstate_step, from romm_tick), the next only after it ended;
 *   - before a game: the server's, fetched when it is the newer
 *     (rommstate_pull), behind the launch's panel, after the save's sync.
 * No Wi-Fi: it stays waiting and goes when RomM answers again. Nothing is
 * asked of the server on a timer, and nothing in a game.
 *
 * WHICH WINS. The handheld remembers the state as it last matched RomM's
 * (its MD5). Only one side changed since: that one. Both: the newer, by the
 * file's time and the server's; a state of this handheld that is replaced
 * is kept first in .romm-backup beside it (as many as Save Sync keeps), so
 * nothing is lost. A state another core or another version of it wrote is
 * not fetched over this one's: Diatom would refuse it and start the game
 * from the beginning. */

typedef enum {
	ROMMSTATE_NONE,       /* not a RomM game, or no state either side */
	ROMMSTATE_SAME,       /* both the same */
	ROMMSTATE_FETCHED,    /* the server's came */
	ROMMSTATE_SENT,       /* this one went */
	ROMMSTATE_KEPT,       /* this one is the newer: it goes up later */
	ROMMSTATE_OTHER_CORE, /* the server's is another core's (or version's) */
	ROMMSTATE_OFFLINE,    /* no answer */
	ROMMSTATE_FAILED,     /* an answer, and not the one wanted */
} rommstate_result;

/* Whether a shelf's games resume through Diatom: a libretro core's. Pure. */
bool rommstate_shelf_ok(const char *tag, const char *core);

/* Before `file` of shelf `tag` starts on `core`, its auto state at
 * `state_path` (the launcher's state_path). Blocking, short timeouts. */
rommstate_result rommstate_pull(const char *tag, const char *core, const char *file,
                                const char *state_path);
/* After it ended: marked to send when its state changed */
void rommstate_after(const char *tag, const char *core, const char *file,
                     const char *state_path);

/* From the shelf's tick: the first waiting state started, when nothing else
 * is going. False when none was. */
bool rommstate_step(void);
/* The send's end, settled on the screens' thread, once: NONE while it runs
 * or none ran */
rommstate_result rommstate_poll(void);
bool rommstate_busy(void);
/* A send going on for this game, waited for and settled: before it starts */
void rommstate_wait_for(const char *tag, const char *file);

/* States waiting to go; and when one last went or came */
int    rommstate_waiting(void);
time_t rommstate_last_sync(void);
/* True when `tag`/`file` was checked/synced within ROMM_SYNC_FRESH_S and
 * is neither waiting to upload nor currently sending */
bool   rommstate_is_fresh(const char *tag, const char *file, time_t now);
/* Invalidate recent-sync freshness so the next launch asks RomM right away */
void   rommstate_clear_fresh(void);

/* ---- pure, for tools/romm-check.c --------------------------------------- */

/* The emulator a core's states go under ("retronos-mgba"), and the file
 * name ("retronos-mgba.auto.state"); false for a core name RomM would not
 * take as a folder name as it is */
bool rommstate_names(const char *core, char *emu, size_t en, char *file, size_t fn);

/* This handheld's row in a GET /api/states reply: the one named `file` */
typedef struct {
	long id;
	char md5[33];
	long long bytes;
	time_t updated;
	char shot[512];      /* its picture's download_path, "" none */
} rommstate_row;
bool rommstate_read_row(const char *json, size_t len, const char *file, rommstate_row *out);

/* RomM's time, "2026-12-10T22:10:00.123456Z" or "...+00:00": 0 when it is
 * not one */
time_t rommstate_time(const char *iso);

/* What to do, from what is on each side and what matched last (`last` ""
 * when they never did) */
typedef enum { ROMMSTATE_OP_NOTHING, ROMMSTATE_OP_SEND, ROMMSTATE_OP_FETCH } rommstate_op;
rommstate_op rommstate_plan(const char *here_md5, time_t here_time,
                            const char *server_md5, time_t server_time, const char *last);

/* A Diatom state's writer from its first bytes (DIATOMST, version 1 or 2):
 * core name and version. False when it is not one. */
bool rommstate_writer(const unsigned char *head, size_t n, char *name, size_t nn,
                      char *ver, size_t vn);

#endif
