/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef DIATOM_NETPLAY_H
#define DIATOM_NETPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "diatom.h"

#define NP_MAGIC           0x524E5450u /* "RNTP" */
#define NP_PROTO_VER       2
#define NP_MAX_PLAYERS     4
#define NP_RING_SLOTS      16
#define NP_MAX_ROLLBACK    8
#define NP_HIST_SLOTS      128
#define NP_MAX_STATE_BYTES (8u * 1024u * 1024u)
#define NP_DEFAULT_PORT    56410
#define NP_DEFAULT_DELAY   1
#define NP_MAX_DELAY       4
#define NP_LOST_MS         5000
#define NP_KEEPALIVE_MS    500
#define NP_CRC_INTERVAL    60

typedef enum {
	NP_OFF = 0,
	NP_WAITING,
	NP_CONNECTING,
	NP_SYNCING,
	NP_LINKED,
	NP_LOST,
	NP_ERROR
} np_state;

typedef enum {
	NP_ACTION_RUN = 0,
	NP_ACTION_STALL,
	NP_ACTION_PEER_PAUSED,
	NP_ACTION_LOST
} np_action;

typedef struct {
	bool     is_host;
	char     peer[64];
	int      tcp_port;
	int      delay;
	int      players;
	char     core_name[32];
	uint32_t rom_crc32;
	uint64_t rom_size;
} diatom_netplay_cfg;

typedef void (*diatom_netplay_replay_fn)(void *ctx);

/* Start/stop a netplay session for the currently loaded core. */
bool diatom_netplay_start(const diatom_core *core, const diatom_netplay_cfg *cfg);
void diatom_netplay_stop(bool send_bye);

/* Emit current state line (NETPLAY\tstate=...) on diatom_proto_send. */
void diatom_netplay_emit(void);

/* Query state. */
bool     diatom_netplay_active(void);       /* true while NP_LINKED */
bool     diatom_netplay_busy(void);         /* true for any state != NP_OFF */
np_state diatom_netplay_state(void);
bool     diatom_netplay_peer_paused(void);
int      diatom_netplay_poll_fd(void);      /* TCP fd to watch while paused, or -1 */
int      diatom_netplay_local_player(void); /* 0=host, 1=guest, -1=off */
uint16_t diatom_netplay_pad(unsigned port);

/* Pause synchronization from local menu / resume. */
void diatom_netplay_set_local_paused(bool paused);

/* Pump TCP control & UDP input sockets (safe while paused or waiting). */
void diatom_netplay_tick(const diatom_core *core, uint64_t now_us);

/* Frame loop hooks: call begin_frame before g_core->run(), end_frame after. */
np_action diatom_netplay_begin_frame(const diatom_core *core, uint16_t local_pad,
                                     uint64_t now_us, double *pace_adj_us,
                                     diatom_netplay_replay_fn replay_cb, void *replay_ctx);
void diatom_netplay_end_frame(void);

/* Stats for diagnostics and tests. */
void diatom_netplay_stats(uint32_t *cur_frame, uint32_t *rollbacks, uint32_t *rollback_frames);

#endif
