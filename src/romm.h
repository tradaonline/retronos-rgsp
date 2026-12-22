/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_ROMM_H
#define ZYPEROS_ROMM_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "db.h"

/* RomM, a self-hosted game library (romm.app), as a store on the handheld.
 *
 * The least of it that is enough to play from: pair the handheld with the
 * owner's server, look through its systems and games, download a game into
 * the shelf's own folder, fetch its cover when missing, and keep its battery
 * save the same on the server and on every handheld (src/rommsave.h). Nothing
 * of RomM's that a shelf already does - names, collections, achievements - is
 * asked for.
 *
 * PAIRING, NOT A PASSWORD. RomM 5 has a device flow (/api/auth/device): the
 * handheld asks for a code, shows it with a QR of the page that takes it,
 * and asks every few seconds whether the owner has said yes on the web. The
 * answer is a token bound to this handheld, which RomM lists under its
 * devices and can take back. Nothing is typed on the handheld but the
 * server's address. The token is kept in the per-device database, 0600, as
 * "romm.token" - a ".token" key, so db_dump shows its length and never its
 * value - and it travels as a request header through net.c's 0600 config
 * file, never in argv or a URL.
 *
 * Everything that can be pure is: the address as typed made into one, the
 * replies read into the few fields a page draws, and which shelf a RomM
 * platform's games go on. tools/romm-check.c holds all of it to written
 * replies, and the requests to a fake server. */

/* How long a request may take before RomM is said not to answer: before a
 * game, where the player waits, three seconds; anything else ten (the
 * owner's choice, 2026-12-10) */
#ifndef ROMM_TIMEOUT_S
#define ROMM_TIMEOUT_S 10
#endif
#ifndef ROMM_LAUNCH_S
#define ROMM_LAUNCH_S 3
#endif
/* How long a recent sync (or unreachable server) stays fresh before the next
 * game launch asks RomM again: one minute, so launching a game never stalls
 * on redundant network calls (cleared immediately by manual Sync Now). */
#ifndef ROMM_SYNC_FRESH_S
#define ROMM_SYNC_FRESH_S 60
#endif

#define ROMM_URL_MAX    256
#define ROMM_TOKEN_MAX  512
#define ROMM_DEVICE_MAX 80
#define ROMM_NAME_MAX   160
#define ROMM_FILE_MAX   256

/* What a request is sent as and what is asked for when pairing: read the
 * library and the firmware, and read and write this account's saves and
 * this device. The same set grout asks for (rommapp/grout, device_auth.go). */
#define ROMM_CLIENT "Retronos"
#define ROMM_SCOPES "me.read", "platforms.read", "roms.read", "firmware.read", \
                    "assets.read", "assets.write", "devices.read", "devices.write"

/* ---- the account ---------------------------------------------------------- */

/* Read from the per-device database. True when the handheld is paired. */
bool romm_load(void);
bool romm_paired(void);
/* The server, "https://host[:port][/path]" without a closing slash; "" for
 * none. Kept on its own, so a pairing that is taken back keeps the address. */
const char *romm_server(void);
/* The device id RomM gave the pairing, "" for none */
const char *romm_device(void);

/* What was typed made into a server address: white space dropped, https://
 * put in front of a bare host, one closing slash dropped. Only http:// and
 * https://, a host, and no user:password@, no query, no fragment and nothing
 * that is not printable ASCII. False with `out` "" otherwise. */
bool romm_url_clean(const char *in, char *out, size_t n);

/* Keep an address (unpaired), a pairing, or forget the pairing (the address
 * stays). */
bool romm_server_keep(const char *url);
bool romm_pair_keep(const char *token, const char *device);
void romm_forget(void);

/* "Authorization: Bearer <token>", for net.c's header: a credential, wiped by
 * the caller once its request has started. False when not paired. */
bool romm_auth_header(char *out, size_t n);
/* The token, for the log pack's list of strings to mask. NULL when none. */
const char *romm_secret(void);

/* ---- what the replies hold ---------------------------------------------- */

typedef struct {
	long id;
	char slug[48], fs_slug[48];
	char name[ROMM_NAME_MAX];
	int  roms;
	/* The shelf its games go on, by tag (romm_tag_for); NULL for none */
	const char *tag;
} romm_platform;

typedef struct {
	long id;
	long platform;
	char name[ROMM_NAME_MAX];      /* RomM's title, else the file's name */
	char file[ROMM_FILE_MAX];      /* fs_name, the name it is stored under */
	long long bytes;               /* fs_size_bytes */
	bool multi;                    /* more than one file: a disc set, a folder */
	char region[24];               /* its first region, "" for none */
	int  year;                     /* when it came out, 0 unknown */
	char cover[ROMM_URL_MAX];      /* path_cover_small: its cover's path on the server, "" none */
	char cover_large[ROMM_URL_MAX]; /* path_cover_large: full cover for shelf box art, "" none */
	long ra_id;                    /* its game on RetroAchievements, 0 none */
} romm_rom;

/* /api/platforms: the platforms with games, up to `max`. Pure. */
int  romm_read_platforms(const char *json, size_t len, romm_platform *out, int max);
/* /api/roms: one page of games, up to `max`, and how many match in all. */
int  romm_read_roms(const char *json, size_t len, romm_rom *out, int max, long *total);

/* /api/heartbeat: RomM's version ("5.5.2"); /api/users/me: the account's
 * name. Pure; false when the reply has none. */
bool romm_read_version(const char *json, size_t len, char *out, size_t n);
bool romm_read_user(const char *json, size_t len, char *out, size_t n);

/* RetroAchievements as RomM keeps it for the account (/api/users/me): the
 * account's id, its RetroAchievements name ("" none linked), and for each
 * game played there how many achievements were earned (and of those in
 * hardcore) of how many. RomM only shows these: it brings them from
 * RetroAchievements (on its own schedule, or when asked, romm_ra_refresh_url),
 * and unlocks nothing itself. Pure; how many games, up to `max`. */
typedef struct {
	long ra_id;
	int  got, got_hc, max;
} romm_ra_game;
int  romm_read_ra(const char *json, size_t len, long *user_id, char *ra_user, size_t n,
                  romm_ra_game *out, int max);
/* POST: RomM asked to bring the account's progress from RetroAchievements
 * again (RomM 4.x and later: /api/users/<id>/ra/refresh) */
bool romm_ra_refresh_url(const char *base, long user_id, char *out, size_t n);
/* A cover's address from its path as the server gives it: RomM 5 gives
 * one from the root ("/assets/romm/resources/..."), older ones under the
 * resources' folder. False when it does not fit. */
bool romm_cover_url(const char *base, const char *path, char *out, size_t n);

/* One of a game's files, for a game of more than one (romm_read_files) */
typedef struct {
	long id;
	char name[ROMM_FILE_MAX];
	long long bytes;
} romm_file;
/* /api/roms/{id}: its files, up to `max`. Pure. */
int  romm_read_files(const char *json, size_t len, romm_file *out, int max);
/* /api/roms/{id}: full game metadata for library.db and its latest cover
 * paths (each out pointer optional). Pure. */
bool romm_read_meta(const char *json, size_t len, game_meta *out,
                    char *cover_large, size_t cln, char *cover_small, size_t csn);
/* /api/roms/{id} endpoint URL. Pure. */
bool romm_rom_url(const char *base, long rom, char *out, size_t n);

/* The shelf (config/systems.cfg's tag) for a RomM platform, by its
 * universal slug and then its folder's slug: NULL for a platform the
 * handheld has no shelf for. Pure; the table is RomM's own slugs
 * (backend/utils/platform_slugs.py). */
const char *romm_tag_for(const char *slug, const char *fs_slug);

/* ---- why nothing came, pure ------------------------------------------------
 *
 * What a request that brought nothing ran into, from curl's exit and the
 * status, in the order the error page checks them (Wi-Fi is the page's own
 * question): the name, the connection, the time, the certificate, then the
 * server's own answer. */
typedef enum {
	ROMM_OK,
	ROMM_E_WIFI,      /* the handheld is on no network (the page's own) */
	ROMM_E_DNS,       /* the server's name is not found */
	ROMM_E_CONNECT,   /* nothing listening there */
	ROMM_E_TIMEOUT,   /* no answer in time */
	ROMM_E_TLS,       /* https refused: the certificate, the handshake */
	ROMM_E_SERVER,    /* RomM answered 5xx */
	ROMM_E_UNPAIRED,  /* 401 or 403: the pairing was taken back */
	ROMM_E_REFUSED,   /* another status */
} romm_err;
romm_err romm_err_of(int curl_exit, int http);

/* ---- pairing ---------------------------------------------------------------
 *
 * A thread of its own: the page that shows the code keeps its frame loop,
 * where the power button is read.
 *
 *   romm_pair_begin  asks the server kept by romm_server_keep for a code.
 *   romm_pair_poll   every frame: where it has got. CODE once the code is in
 *                    (romm_pair_code has it), then PAIRED, DENIED, EXPIRED,
 *                    or NO_SERVER / REFUSED when the start itself failed.
 *   romm_pair_stop   the page closed: the thread stops asking. */
typedef enum {
	ROMM_PAIR_IDLE,
	ROMM_PAIR_ASKING,     /* waiting for the code */
	ROMM_PAIR_CODE,       /* the code is shown; waiting for the owner */
	ROMM_PAIR_PAIRED,
	ROMM_PAIR_DENIED,
	ROMM_PAIR_EXPIRED,
	ROMM_PAIR_NO_SERVER,  /* nothing answered at that address */
	ROMM_PAIR_REFUSED,    /* it answered, and not as RomM 5 does */
} romm_pair_state;

bool            romm_pair_begin(void);
romm_pair_state romm_pair_poll(void);
void            romm_pair_stop(void);
/* The code to type on the web ("ABCD-1234") and the page that takes it,
 * the code already in it, for the QR */
const char *romm_pair_code(void);
const char *romm_pair_link(void);
/* When the code shown expires (RomM's expires_in) */
time_t romm_pair_until(void);

/* The /api/auth/device/token reply read, pure: the state the status and the
 * body say, and the token and device id for PAIRED. */
romm_pair_state romm_read_token(int http, const char *json, size_t len,
                                char *token, size_t tn, char *device, size_t dn);

/* ---- one request behind a page ------------------------------------------
 *
 * The library's pages ask one thing at a time and draw while it comes: a
 * request is started, its reply lands in the job's buffer, and the page
 * polls. Only one in flight; a page that closes stops caring (romm_job_drop)
 * and its reply, when it comes, is thrown away. */
typedef enum { ROMM_JOB_IDLE, ROMM_JOB_RUNNING, ROMM_JOB_DONE, ROMM_JOB_FAILED } romm_job_state;

/* The platforms; a page of one platform's games, `search` "" or what was
 * typed; one game's details (its files). False when one is already running
 * or the handheld is not paired. */
bool romm_job_platforms(void);
bool romm_job_roms(long platform, long offset, int limit, const char *search);
bool romm_job_rom(long id);
romm_job_state romm_job_poll(void);
/* The finished reply, and its status (401: the pairing was taken back) */
const char *romm_job_body(size_t *len);
int         romm_job_http(void);
/* Why the last one failed (romm_err_of) */
romm_err    romm_job_err(void);
void        romm_job_drop(void);

/* ---- addresses, pure ---------------------------------------------------- */

/* The API's addresses on server `base`. False if cut short. A game's file
 * by its RomM name; `file_id` > 0 for one file of a game of several.
 * `platform` 0 for the games of every system. */
bool romm_roms_url(const char *base, long platform, long offset, int limit,
                   const char *search, char *out, size_t n);
bool romm_content_url(const char *base, long rom, const char *file, long file_id,
                      char *out, size_t n);

#endif
