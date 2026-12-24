/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ARTSHRINK_H
#define ZYPEROS_ARTSHRINK_H

#include <stdbool.h>

/* Shrink a fetched cover in place to the largest size it is ever drawn at.
 *
 * Queues it and returns at once; a thread of its own does the work. Silent and
 * best-effort: anything that fails leaves the file exactly as it arrived,
 * because art that is too large still works and a half-written PNG does not.
 * Never upscales. */
void art_shrink(const char *path);

/* Pause/resume resizing while a game runs so PNG decode/re-encode and SD
 * writes never compete with gameplay or Netplay. Safe to call before the
 * worker thread has started. */
void art_shrink_game(bool on);

/* Finish the cover in hand, drop any still queued, and stop the thread.
 *
 * Before IMG_Quit, because the thread is in IMG_Load and IMG_SavePNG. A no-op if
 * no cover was ever fetched this session, since the thread starts on the first. */
void art_shrink_stop(void);

#endif
