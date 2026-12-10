/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMMCAT_H
#define ZYPEROS_ROMMCAT_H

#include <stdbool.h>
#include <time.h>

#include "romm.h"

/* RomM's catalog, kept on the card: every platform with games and every game
 * of them, the few fields a list and a search draw. The library and its
 * search read it and never wait on the network; opening the library brings
 * it up to date behind them (the owner's choice, 2026-12-10), and without a
 * network it is the library as it last was, with when that was.
 *
 * One text file, <userdata>/romm/catalog.tsv, written whole to a .new beside
 * it and renamed over, so a refresh cut short leaves the last one standing:
 *
 *   #rommcat 2 <TAB> <unix time> <TAB> <server> <TAB> <account> <TAB> <RomM's version>
 *   P <TAB> id <TAB> slug <TAB> fs_slug <TAB> name <TAB> games
 *   R <TAB> id <TAB> platform <TAB> bytes <TAB> multi <TAB> year <TAB> region <TAB> cover <TAB> name <TAB> file
 *
 * A tab or a line's end inside a field is written as a space. Read into one
 * buffer, the fields pointed into it: ten thousand games are a few hundred
 * KB. */

typedef struct {
	long id, platform;
	long long bytes;
	bool multi;
	int year;
	const char *region, *cover, *name, *file;
} rommcat_rom;

#define ROMMCAT_PLATFORMS 128

/* Read the file kept for the server paired now. False with nothing kept
 * (or kept for another server): an empty catalog. */
bool rommcat_load(void);
/* The account it was fetched for and RomM's version then, "" unknown */
const char *rommcat_user(void);
const char *rommcat_version(void);
/* When the catalog in memory was fetched, 0 for none */
time_t rommcat_when(void);
/* Goes up each time the catalog in memory is replaced: a page holding
 * places in it finds them again when it changed */
unsigned rommcat_gen(void);
const romm_platform *rommcat_platforms(int *n);
const rommcat_rom   *rommcat_roms(int *n);
/* A platform by its RomM id, NULL for one not in the catalog */
const romm_platform *rommcat_platform(long id);

/* Bring it up to date behind the screens: a thread that fetches the
 * platforms and then every game a page at a time, each request with
 * ROMM_TIMEOUT_S, writes the new file and says so. The screens poll:
 * RUNNING while it goes, then DONE (rommcat_load has the new one in
 * memory already) or FAILED with why (romm_err). One at a time. */
typedef enum { ROMMCAT_IDLE, ROMMCAT_RUNNING, ROMMCAT_DONE, ROMMCAT_FAILED } rommcat_state;
bool          rommcat_refresh(void);
rommcat_state rommcat_poll(void);
romm_err      rommcat_err(void);
int           rommcat_http(void);
/* Forget it: a new server, or the pairing forgotten */
void          rommcat_drop(void);

/* Written whole from parsed pages, pure, for tools/romm-check.c: a header
 * line, the platforms, and one game's line into `f`. */
#include <stdio.h>
void rommcat_write_head(FILE *f, time_t when, const char *server, const char *user,
                        const char *version);
void rommcat_write_platform(FILE *f, const romm_platform *p);
void rommcat_write_rom(FILE *f, const romm_rom *r);
/* A file's text read into the catalog in memory: its buffer is taken (freed
 * on the next load or drop). False for text that is not a catalog of
 * `server`. */
bool rommcat_parse(char *text, size_t len, const char *server);

#endif
