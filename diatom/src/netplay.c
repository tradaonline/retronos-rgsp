/* SPDX-License-Identifier: GPL-3.0-only */
/* Rollback Netplay engine for Diatom (2-player Phase 1, wire extensible to 4P).
 *
 * Uses:
 *   - Non-blocking TCP control stream (HELLO/WELCOME/STATE/STATE_ACK/PAUSE/RESYNC_REQ/BEAT/BYE)
 *     with LZ4-compressed initial/resync savestates (vendor/lz4).
 *   - Non-blocking UDP input datagrams carrying up to 8 redundant frames of RetroPad
 *     16-bit masks + periodic state CRC32 desync detection (zlib crc32).
 *   - Pre-allocated savestate ring buffer (NP_RING_SLOTS) and input history ring
 *     (NP_HIST_SLOTS) for zero-allocation steady-state rollback and replay.
 *   - GGPO-style drift pacing (+1.5 ms when >=2 frames ahead, -0.5 ms when >=2 behind).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <zlib.h>

#include "lz4.h"
#include "netplay.h"

/* TCP control message types (header: 1 byte type + 4 byte big-endian length). */
enum {
	NP_TCP_HELLO      = 1,
	NP_TCP_WELCOME    = 2,
	NP_TCP_STATE      = 3,
	NP_TCP_STATE_ACK  = 4,
	NP_TCP_PAUSE      = 5,
	NP_TCP_RESYNC_REQ = 6,
	NP_TCP_BEAT       = 7,
	NP_TCP_BYE        = 8
};

/* WELCOME status codes. */
enum {
	NP_W_OK            = 0,
	NP_W_ROM_MISMATCH  = 1,
	NP_W_CORE_MISMATCH = 2,
	NP_W_VER_MISMATCH  = 3,
	NP_W_BUSY          = 4,
	NP_W_NO_STATE      = 5
};

#define NP_TCP_HDR_LEN    5
#define NP_HELLO_LEN      54
#define NP_WELCOME_LEN    12
#define NP_STATE_HDR_LEN  20
#define NP_UDP_MAX_INPUTS 16
#define NP_UDP_PKT_LEN    (16 + NP_UDP_MAX_INPUTS * 2 + 8) /* 56 bytes */

#define NP_UDP_FLAG_CRC   1u
#define NP_RX_CRC_SLOTS   4

#define NP_MAX_TCP_PAYLOAD (NP_MAX_STATE_BYTES + 256u)
#define NP_TCP_TX_CAP      (NP_MAX_STATE_BYTES + 512u)

typedef struct {
	uint8_t  *data;
	size_t    size;
	uint32_t  frame;
	bool      valid;
} np_ring_slot;

typedef struct {
	uint32_t frame;
	uint32_t crc;
	uint16_t epoch;
	bool     pending;
} np_rx_crc_entry;

typedef struct {
	uint32_t frame;
	uint16_t local_pad;
	uint16_t remote_pad;
	uint16_t remote_pred;
	bool     local_set;
	bool     remote_confirmed;
} np_hist_entry;

static struct {
	np_state state;
	bool     is_host;
	int      players;
	int      local_player;
	int      remote_player;
	int      delay;
	int      tcp_port;
	char     peer_ip[64];
	char     core_name[32];
	uint32_t rom_crc32;
	uint64_t rom_size;
	char     err_code[32];

	/* Sockets */
	int listen_fd;
	int tcp_fd;
	int udp_fd;
	uint16_t local_udp_port;
	uint16_t peer_udp_port;
	struct sockaddr_in peer_udp_addr;
	bool     have_peer_udp;

	/* TCP rx framing */
	uint8_t  rx_hdr[NP_TCP_HDR_LEN];
	size_t   rx_hdr_used;
	uint8_t *rx_body;
	size_t   rx_body_cap;
	size_t   rx_body_len;
	size_t   rx_body_used;
	uint8_t  rx_type;

	/* TCP tx buffer */
	uint8_t *tx_buf;
	size_t   tx_cap;
	size_t   tx_off;
	size_t   tx_len;

	/* State ring & LZ4 scratch */
	size_t       state_size;
	np_ring_slot ring[NP_RING_SLOTS];
	uint8_t     *raw_scratch;
	uint8_t     *comp_scratch;
	size_t       comp_cap;

	/* Simulation & rollback tracking */
	np_hist_entry hist[NP_HIST_SLOTS];
	uint32_t cur_frame;
	int64_t  confirmed_remote;
	int64_t  peer_ack_frame;
	int64_t  remote_head_frame;
	uint16_t last_confirmed_remote_pad;
	uint32_t earliest_dirty;
	uint16_t active_pad[NP_MAX_PLAYERS];
	uint16_t epoch;
	bool     local_paused;
	bool     peer_paused;
	bool     resync_pending;
	bool     resync_req_sent;
	uint32_t last_crc_sent_frame;
	np_rx_crc_entry rx_crc[NP_RX_CRC_SLOTS];
	uint64_t last_rx_us;
	uint64_t last_beat_tx_us;
	uint64_t last_stall_tx_us;
	uint64_t stall_since_us;
	bool     have_tcp_rx;
	bool     tcp_connected;
	uint32_t rollbacks;
	uint32_t rollback_frames;
	bool     in_replay;
} g_np;

/* ---- big-endian helpers -------------------------------------------------- */

static void put_u16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)(v & 0xffu);
}

static void put_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)(v & 0xffu);
}

static void put_u64(uint8_t *p, uint64_t v)
{
	put_u32(p, (uint32_t)(v >> 32));
	put_u32(p + 4, (uint32_t)(v & 0xffffffffu));
}

static uint16_t get_u16(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t get_u32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static uint64_t get_u64(const uint8_t *p)
{
	return ((uint64_t)get_u32(p) << 32) | (uint64_t)get_u32(p + 4);
}

static uint32_t calc_crc32(const uint8_t *data, size_t len)
{
	return (uint32_t)crc32(crc32(0L, Z_NULL, 0), data, (uInt)len);
}

static void set_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void set_nodelay(int fd)
{
	int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}

static const char *welcome_err_code(uint8_t status)
{
	switch (status) {
	case NP_W_ROM_MISMATCH:  return "rom_mismatch";
	case NP_W_CORE_MISMATCH: return "core_mismatch";
	case NP_W_VER_MISMATCH:  return "ver_mismatch";
	case NP_W_BUSY:          return "busy";
	case NP_W_NO_STATE:      return "no_state";
	default:                 return "rejected";
	}
}

/* ---- buffer & resource helpers ------------------------------------------- */

static void free_buffers(void)
{
	int i;

	for (i = 0; i < NP_RING_SLOTS; i++) {
		free(g_np.ring[i].data);
		g_np.ring[i].data = NULL;
		g_np.ring[i].size = 0;
		g_np.ring[i].valid = false;
	}
	free(g_np.raw_scratch);
	free(g_np.comp_scratch);
	free(g_np.rx_body);
	free(g_np.tx_buf);
	g_np.raw_scratch = NULL;
	g_np.comp_scratch = NULL;
	g_np.rx_body = NULL;
	g_np.rx_body_cap = 0;
	g_np.tx_buf = NULL;
	g_np.tx_cap = 0;
	g_np.tx_off = 0;
	g_np.tx_len = 0;
	g_np.state_size = 0;
}

static void close_sockets(void)
{
	if (g_np.listen_fd >= 0) { close(g_np.listen_fd); g_np.listen_fd = -1; }
	if (g_np.tcp_fd >= 0)    { close(g_np.tcp_fd);    g_np.tcp_fd = -1; }
	if (g_np.udp_fd >= 0)    { close(g_np.udp_fd);    g_np.udp_fd = -1; }
	g_np.have_peer_udp = false;
	g_np.tcp_connected = false;
	g_np.stall_since_us = 0;
	g_np.rx_hdr_used = 0;
	g_np.rx_body_len = 0;
	g_np.rx_body_used = 0;
	g_np.tx_off = 0;
	g_np.tx_len = 0;
}

static void reset_hist(uint32_t start_frame, bool prefill_delay)
{
	int i;
	uint32_t d;

	memset(g_np.hist, 0, sizeof g_np.hist);
	for (i = 0; i < NP_HIST_SLOTS; i++)
		g_np.hist[i].frame = UINT32_MAX;
	for (i = 0; i < NP_RING_SLOTS; i++)
		g_np.ring[i].valid = false;
	memset(g_np.active_pad, 0, sizeof g_np.active_pad);

	g_np.cur_frame = start_frame;
	g_np.confirmed_remote = (int64_t)start_frame - 1;
	g_np.peer_ack_frame = (int64_t)start_frame - 1;
	g_np.remote_head_frame = (int64_t)start_frame - 1;
	g_np.last_confirmed_remote_pad = 0;
	g_np.earliest_dirty = UINT32_MAX;
	g_np.last_crc_sent_frame = start_frame;
	memset(g_np.rx_crc, 0, sizeof g_np.rx_crc);
	g_np.resync_req_sent = false;
	g_np.resync_pending = false;
	g_np.stall_since_us = 0;

	if (prefill_delay) {
		for (d = 0; d < (uint32_t)g_np.delay; d++) {
			uint32_t f = start_frame + d;
			np_hist_entry *h = &g_np.hist[f & (NP_HIST_SLOTS - 1)];
			h->frame = f;
			h->local_pad = 0;
			h->local_set = true;
			h->remote_pad = 0;
			h->remote_pred = 0;
			h->remote_confirmed = true;
			g_np.confirmed_remote = (int64_t)f;
			g_np.remote_head_frame = (int64_t)f;
		}
	}
}

static bool alloc_buffers(size_t state_size)
{
	int i;
	int cbound;

	if (state_size == 0 || state_size > NP_MAX_STATE_BYTES) return false;
	cbound = LZ4_compressBound((int)state_size);
	if (cbound <= 0) return false;

	free_buffers();
	g_np.state_size = state_size;
	for (i = 0; i < NP_RING_SLOTS; i++) {
		g_np.ring[i].data = malloc(state_size);
		if (!g_np.ring[i].data) { free_buffers(); return false; }
		g_np.ring[i].size = state_size;
		g_np.ring[i].valid = false;
	}
	g_np.raw_scratch = malloc(state_size);
	g_np.comp_cap = (size_t)cbound;
	g_np.comp_scratch = malloc(g_np.comp_cap);
	if (!g_np.raw_scratch || !g_np.comp_scratch) {
		free_buffers();
		return false;
	}
	return true;
}

static bool tcp_tx_flush(void)
{
	while (g_np.tcp_fd >= 0 && g_np.tx_off < g_np.tx_len) {
		ssize_t w = send(g_np.tcp_fd, g_np.tx_buf + g_np.tx_off,
		                 g_np.tx_len - g_np.tx_off, MSG_NOSIGNAL);
		if (w > 0) {
			g_np.tx_off += (size_t)w;
		} else if (w < 0 && errno == EINTR) {
			continue;
		} else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			return true;
		} else {
			return false;
		}
	}
	if (g_np.tx_off >= g_np.tx_len) {
		g_np.tx_off = 0;
		g_np.tx_len = 0;
	}
	return true;
}

static bool tcp_queue(uint8_t type, const uint8_t *payload, size_t len)
{
	size_t need = NP_TCP_HDR_LEN + len;

	if (g_np.tcp_fd < 0 || len > NP_MAX_TCP_PAYLOAD) return false;
	if (g_np.tx_off > 0 && g_np.tx_off == g_np.tx_len) {
		g_np.tx_off = 0;
		g_np.tx_len = 0;
	}
	if (g_np.tx_len + need > g_np.tx_cap) {
		size_t live = g_np.tx_len - g_np.tx_off;
		if (live + need <= g_np.tx_cap) {
			memmove(g_np.tx_buf, g_np.tx_buf + g_np.tx_off, live);
			g_np.tx_off = 0;
			g_np.tx_len = live;
		} else {
			size_t ncap = g_np.tx_cap ? g_np.tx_cap : 4096;
			uint8_t *nb;
			while (ncap < live + need) ncap *= 2;
			if (ncap > NP_TCP_TX_CAP) return false;
			nb = malloc(ncap);
			if (!nb) return false;
			if (live > 0) memcpy(nb, g_np.tx_buf + g_np.tx_off, live);
			free(g_np.tx_buf);
			g_np.tx_buf = nb;
			g_np.tx_cap = ncap;
			g_np.tx_off = 0;
			g_np.tx_len = live;
		}
	}
	g_np.tx_buf[g_np.tx_len] = type;
	put_u32(g_np.tx_buf + g_np.tx_len + 1, (uint32_t)len);
	if (len > 0 && payload)
		memcpy(g_np.tx_buf + g_np.tx_len + NP_TCP_HDR_LEN, payload, len);
	g_np.tx_len += need;
	return tcp_tx_flush();
}

static bool send_tcp_hello(void)
{
	uint8_t p[NP_HELLO_LEN];

	memset(p, 0, sizeof p);
	put_u32(p + 0, NP_MAGIC);
	put_u16(p + 4, NP_PROTO_VER);
	p[6] = (uint8_t)g_np.players;
	p[7] = (uint8_t)g_np.delay;
	put_u16(p + 8, g_np.local_udp_port);
	put_u32(p + 10, g_np.rom_crc32);
	put_u64(p + 14, g_np.rom_size);
	snprintf((char *)(p + 22), 32, "%s", g_np.core_name);
	return tcp_queue(NP_TCP_HELLO, p, sizeof p);
}

static bool send_tcp_welcome(uint8_t status, uint8_t assigned_player)
{
	uint8_t p[NP_WELCOME_LEN];

	memset(p, 0, sizeof p);
	put_u32(p + 0, NP_MAGIC);
	put_u16(p + 4, NP_PROTO_VER);
	p[6] = status;
	p[7] = assigned_player;
	p[8] = (uint8_t)g_np.players;
	p[9] = (uint8_t)g_np.delay;
	put_u16(p + 10, g_np.local_udp_port);
	return tcp_queue(NP_TCP_WELCOME, p, sizeof p);
}

static uint16_t next_epoch(void)
{
	if (++g_np.epoch == 0) g_np.epoch = 1;
	return g_np.epoch;
}

static bool send_tcp_state(const diatom_core *core, uint32_t frame, uint16_t epoch)
{
	uint8_t *hdr_and_data;
	int comp_sz;
	uint32_t crc;
	bool ok;

	if (!core || !core->serialize || !g_np.raw_scratch || !g_np.comp_scratch)
		return false;
	if (!core->serialize(g_np.raw_scratch, g_np.state_size))
		return false;
	crc = calc_crc32(g_np.raw_scratch, g_np.state_size);
	comp_sz = LZ4_compress_default((const char *)g_np.raw_scratch,
	                               (char *)g_np.comp_scratch,
	                               (int)g_np.state_size,
	                               (int)g_np.comp_cap);
	if (comp_sz <= 0) return false;

	hdr_and_data = malloc(NP_STATE_HDR_LEN + (size_t)comp_sz);
	if (!hdr_and_data) return false;
	put_u32(hdr_and_data + 0, frame);
	put_u32(hdr_and_data + 4, (uint32_t)g_np.state_size);
	put_u32(hdr_and_data + 8, (uint32_t)comp_sz);
	put_u32(hdr_and_data + 12, crc);
	put_u16(hdr_and_data + 16, epoch);
	put_u16(hdr_and_data + 18, 0);
	memcpy(hdr_and_data + NP_STATE_HDR_LEN, g_np.comp_scratch, (size_t)comp_sz);
	ok = tcp_queue(NP_TCP_STATE, hdr_and_data, NP_STATE_HDR_LEN + (size_t)comp_sz);
	free(hdr_and_data);
	return ok;
}

static bool send_tcp_state_ack(uint32_t frame, uint16_t epoch)
{
	uint8_t p[6];
	put_u32(p, frame);
	put_u16(p + 4, epoch);
	return tcp_queue(NP_TCP_STATE_ACK, p, sizeof p);
}

static bool send_tcp_pause(bool paused)
{
	uint8_t p = paused ? 1u : 0u;
	return tcp_queue(NP_TCP_PAUSE, &p, 1);
}

static bool send_tcp_resync_req(uint32_t frame, uint16_t epoch)
{
	uint8_t p[6];
	put_u32(p, frame);
	put_u16(p + 4, epoch);
	return tcp_queue(NP_TCP_RESYNC_REQ, p, sizeof p);
}

static bool send_tcp_beat(uint64_t now_us)
{
	uint8_t p[4];
	put_u32(p, (uint32_t)(now_us / 1000ULL));
	g_np.last_beat_tx_us = now_us;
	return tcp_queue(NP_TCP_BEAT, p, sizeof p);
}

static void fail_error(const char *code)
{
	fprintf(stderr, "netplay: diatom error=%s\n", code ? code : "error");
	snprintf(g_np.err_code, sizeof g_np.err_code, "%s", code ? code : "error");
	tcp_tx_flush();
	close_sockets();
	free_buffers();
	g_np.state = NP_ERROR;
	g_np.local_paused = false;
	g_np.peer_paused = false;
	diatom_netplay_emit();
}

static void enter_lost(void)
{
	if (g_np.state == NP_OFF || g_np.state == NP_LOST) return;
	fprintf(stderr, "netplay: diatom entering lost (was state=%d)\n", (int)g_np.state);
	close_sockets();
	g_np.state = NP_LOST;
	g_np.peer_paused = false;
	diatom_netplay_emit();
}

static bool open_udp_socket(void)
{
	struct sockaddr_in sin;
	socklen_t slen = sizeof sin;
	const char *env_port = getenv("DIATOM_NETPLAY_UDP_PORT");
	int want_port = env_port && *env_port ? atoi(env_port) : 0;

	g_np.udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (g_np.udp_fd < 0) return false;
	set_nonblock(g_np.udp_fd);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_ANY);
	sin.sin_port = htons((uint16_t)(want_port > 0 && want_port < 65536 ? want_port : 0));
	if (bind(g_np.udp_fd, (struct sockaddr *)&sin, sizeof sin) != 0) {
		close(g_np.udp_fd);
		g_np.udp_fd = -1;
		return false;
	}
	if (getsockname(g_np.udp_fd, (struct sockaddr *)&sin, &slen) != 0) {
		close(g_np.udp_fd);
		g_np.udp_fd = -1;
		return false;
	}
	g_np.local_udp_port = ntohs(sin.sin_port);
	return true;
}

static void setup_peer_udp(const char *ip, uint16_t port)
{
	const char *proxy_port = getenv("DIATOM_NETPLAY_UDP_PEER_PORT");
	int p = proxy_port && *proxy_port ? atoi(proxy_port) : (int)port;

	memset(&g_np.peer_udp_addr, 0, sizeof g_np.peer_udp_addr);
	g_np.peer_udp_addr.sin_family = AF_INET;
	g_np.peer_udp_addr.sin_port = htons((uint16_t)p);
	inet_pton(AF_INET, ip, &g_np.peer_udp_addr.sin_addr);
	g_np.peer_udp_port = (uint16_t)p;
	g_np.have_peer_udp = true;
}

static void send_udp_inputs(uint32_t head_frame, bool allow_crc)
{
	uint8_t pkt[NP_UDP_PKT_LEN];
	uint8_t count = 0;
	uint8_t flags = 0;
	uint32_t crc_frame = 0, crc_val = 0;
	uint32_t send_head = head_frame;
	int64_t start_f;
	int i;

	if (g_np.udp_fd < 0 || !g_np.have_peer_udp || g_np.epoch == 0) return;
	memset(pkt, 0, sizeof pkt);

	/* Start from the oldest unacked frame so no dropped input can ever slide
	 * out of the retransmit window while the peer is waiting on it. */
	start_f = g_np.peer_ack_frame + 1;
	if (start_f < 0) start_f = 0;
	if (start_f > (int64_t)head_frame)
		start_f = (int64_t)head_frame;
	if ((int64_t)head_frame - start_f + 1 > NP_UDP_MAX_INPUTS)
		send_head = (uint32_t)(start_f + NP_UDP_MAX_INPUTS - 1);

	for (i = 0; i < NP_UDP_MAX_INPUTS; i++) {
		if ((uint32_t)i > send_head) break;
		uint32_t f = send_head - (uint32_t)i;
		if ((int64_t)f < start_f) break;
		np_hist_entry *h = &g_np.hist[f & (NP_HIST_SLOTS - 1)];
		if (h->frame != f || !h->local_set) break;
		put_u16(pkt + 16 + (size_t)count * 2, h->local_pad);
		count++;
	}
	if (count == 0) return;

	if (allow_crc && g_np.confirmed_remote >= 0) {
		uint32_t cand = (uint32_t)g_np.confirmed_remote;
		cand -= cand % NP_CRC_INTERVAL;
		if (cand > g_np.last_crc_sent_frame && cand <= (uint32_t)g_np.confirmed_remote) {
			np_ring_slot *s = &g_np.ring[cand % NP_RING_SLOTS];
			if (s->valid && s->frame == cand) {
				crc_frame = cand;
				crc_val = calc_crc32(s->data, s->size);
				flags |= NP_UDP_FLAG_CRC;
				g_np.last_crc_sent_frame = cand;
			}
		}
	}

	pkt[0] = 'R';
	pkt[1] = 'N';
	pkt[2] = NP_PROTO_VER;
	pkt[3] = (uint8_t)g_np.local_player;
	pkt[4] = count;
	pkt[5] = flags;
	put_u16(pkt + 6, g_np.epoch);
	put_u32(pkt + 8, send_head);
	put_u32(pkt + 12, g_np.confirmed_remote >= 0 ? (uint32_t)g_np.confirmed_remote : UINT32_MAX);
	put_u32(pkt + 16 + NP_UDP_MAX_INPUTS * 2, crc_frame);
	put_u32(pkt + 16 + NP_UDP_MAX_INPUTS * 2 + 4, crc_val);

	sendto(g_np.udp_fd, pkt, sizeof pkt, 0,
	       (const struct sockaddr *)&g_np.peer_udp_addr, sizeof g_np.peer_udp_addr);
}

static void record_remote_input(uint32_t f, uint16_t pad)
{
	np_hist_entry *h = &g_np.hist[f & (NP_HIST_SLOTS - 1)];

	if ((int64_t)f > g_np.remote_head_frame)
		g_np.remote_head_frame = (int64_t)f;

	/* Ignore frames that have already fallen too far behind or wrapped the ring. */
	if (f + NP_HIST_SLOTS <= g_np.cur_frame) return;
	if (f > g_np.cur_frame + NP_HIST_SLOTS - 4) return;

	if (h->frame != f) {
		h->frame = f;
		h->local_pad = 0;
		h->local_set = false;
		h->remote_pad = pad;
		h->remote_pred = pad;
		h->remote_confirmed = true;
	} else if (!h->remote_confirmed) {
		h->remote_pad = pad;
		h->remote_confirmed = true;
		if (f < g_np.cur_frame && pad != h->remote_pred) {
			if (f < g_np.earliest_dirty)
				g_np.earliest_dirty = f;
		}
	}

	/* Advance contiguous confirmed_remote frontier. */
	while (g_np.confirmed_remote + 1 >= 0) {
		uint32_t nf = (uint32_t)(g_np.confirmed_remote + 1);
		np_hist_entry *nh = &g_np.hist[nf & (NP_HIST_SLOTS - 1)];
		if (nh->frame == nf && nh->remote_confirmed) {
			g_np.confirmed_remote = (int64_t)nf;
			g_np.last_confirmed_remote_pad = nh->remote_pad;
		} else {
			break;
		}
	}
}

static void drain_udp(uint64_t now_us)
{
	uint8_t pkt[NP_UDP_PKT_LEN];
	ssize_t n;

	if (g_np.udp_fd < 0) return;
	while ((n = recvfrom(g_np.udp_fd, pkt, sizeof pkt, 0, NULL, NULL)) > 0) {
		uint8_t count, flags, p_idx;
		uint16_t pkt_epoch;
		uint32_t head_frame;
		int i;

		if (n != NP_UDP_PKT_LEN) continue;
		if (pkt[0] != 'R' || pkt[1] != 'N' || pkt[2] != NP_PROTO_VER) continue;
		p_idx = pkt[3];
		if ((int)p_idx != g_np.remote_player) continue;
		count = pkt[4];
		flags = pkt[5];
		if (count == 0 || count > NP_UDP_MAX_INPUTS) continue;
		pkt_epoch = get_u16(pkt + 6);
		if (pkt_epoch == 0 || pkt_epoch != g_np.epoch) continue;
		head_frame = get_u32(pkt + 8);
		{
			uint32_t ack = get_u32(pkt + 12);
			if (ack != UINT32_MAX && (int64_t)ack > g_np.peer_ack_frame)
				g_np.peer_ack_frame = (int64_t)ack;
		}
		g_np.last_rx_us = now_us;

		for (i = (int)count - 1; i >= 0; i--) {
			if ((uint32_t)i > head_frame) continue;
			uint32_t f = head_frame - (uint32_t)i;
			uint16_t pad = get_u16(pkt + 16 + (size_t)i * 2);
			record_remote_input(f, pad);
		}

		if (flags & NP_UDP_FLAG_CRC) {
			uint32_t cf = get_u32(pkt + 16 + NP_UDP_MAX_INPUTS * 2);
			uint32_t cv = get_u32(pkt + 16 + NP_UDP_MAX_INPUTS * 2 + 4);
			int slot = -1, oldest = 0;

			for (i = 0; i < NP_RX_CRC_SLOTS; i++) {
				if (g_np.rx_crc[i].pending && g_np.rx_crc[i].frame == cf) {
					slot = i;
					break;
				}
				if (!g_np.rx_crc[i].pending && slot < 0)
					slot = i;
				if (g_np.rx_crc[i].frame < g_np.rx_crc[oldest].frame)
					oldest = i;
			}
			if (slot < 0) slot = oldest;
			g_np.rx_crc[slot].frame = cf;
			g_np.rx_crc[slot].crc = cv;
			g_np.rx_crc[slot].epoch = pkt_epoch;
			g_np.rx_crc[slot].pending = true;
		}
	}
}

static void handle_tcp_msg(const diatom_core *core, uint8_t type,
                           const uint8_t *body, size_t len, uint64_t now_us)
{
	g_np.last_rx_us = now_us;
	g_np.have_tcp_rx = true;

	switch (type) {
	case NP_TCP_HELLO: {
		uint32_t magic, rcrc;
		uint16_t ver, peer_udp;
		uint64_t rsize;
		uint8_t status = NP_W_OK;
		char cname[33];

		if (!g_np.is_host || g_np.state != NP_WAITING || len != NP_HELLO_LEN) return;
		magic = get_u32(body + 0);
		ver = get_u16(body + 4);
		peer_udp = get_u16(body + 8);
		rcrc = get_u32(body + 10);
		rsize = get_u64(body + 14);
		memcpy(cname, body + 22, 32);
		cname[32] = '\0';

		if (magic != NP_MAGIC || ver != NP_PROTO_VER)
			status = NP_W_VER_MISMATCH;
		else if (strcmp(cname, g_np.core_name) != 0)
			status = NP_W_CORE_MISMATCH;
		else if (rcrc != g_np.rom_crc32 || rsize != g_np.rom_size)
			status = NP_W_ROM_MISMATCH;
		else if (!core || !core->serialize_size || g_np.state_size == 0)
			status = NP_W_NO_STATE;

		send_tcp_welcome(status, 1);
		fprintf(stderr, "netplay: host HELLO from %s core=%s crc=%08x -> status=%u\n",
		        g_np.peer_ip, cname, rcrc, (unsigned)status);
		if (status != NP_W_OK) {
			fail_error(welcome_err_code(status));
			return;
		}
		if (g_np.listen_fd >= 0) {
			close(g_np.listen_fd);
			g_np.listen_fd = -1;
		}
		setup_peer_udp(g_np.peer_ip, peer_udp);
		g_np.state = NP_SYNCING;
		diatom_netplay_emit();
		g_np.epoch = 1;
		reset_hist(0, true);
		if (!send_tcp_state(core, 0, g_np.epoch)) {
			fail_error("sync_failed");
			return;
		}
		fprintf(stderr, "netplay: host sent initial state (%zu bytes) udp_peer=%s:%u\n",
		        g_np.state_size, g_np.peer_ip, (unsigned)peer_udp);
		break;
	}
	case NP_TCP_WELCOME: {
		uint32_t magic;
		uint16_t ver, peer_udp;
		uint8_t status;

		if (g_np.is_host || g_np.state != NP_CONNECTING || len != NP_WELCOME_LEN) return;
		magic = get_u32(body + 0);
		ver = get_u16(body + 4);
		status = body[6];
		peer_udp = get_u16(body + 10);
		if (magic != NP_MAGIC || ver != NP_PROTO_VER) {
			fail_error("ver_mismatch");
			return;
		}
		if (status != NP_W_OK) {
			fail_error(welcome_err_code(status));
			return;
		}
		g_np.local_player = body[7];
		g_np.remote_player = 0;
		g_np.delay = body[9] > NP_MAX_DELAY ? NP_MAX_DELAY : body[9];
		setup_peer_udp(g_np.peer_ip, peer_udp);
		g_np.state = NP_SYNCING;
		diatom_netplay_emit();
		break;
	}
	case NP_TCP_STATE: {
		uint32_t sframe, raw_sz, comp_sz, exp_crc, got_crc;
		uint16_t sepoch;
		int dec_sz;

		if (g_np.is_host || len < NP_STATE_HDR_LEN) return;
		sframe = get_u32(body + 0);
		raw_sz = get_u32(body + 4);
		comp_sz = get_u32(body + 8);
		exp_crc = get_u32(body + 12);
		sepoch = get_u16(body + 16);
		if (sepoch == 0 || sepoch == g_np.epoch) return;
		if (raw_sz != g_np.state_size || comp_sz != len - NP_STATE_HDR_LEN) {
			fail_error("state_mismatch");
			return;
		}
		dec_sz = LZ4_decompress_safe((const char *)(body + NP_STATE_HDR_LEN),
		                             (char *)g_np.raw_scratch,
		                             (int)comp_sz,
		                             (int)g_np.state_size);
		if (dec_sz != (int)g_np.state_size) {
			fail_error("state_decompress");
			return;
		}
		got_crc = calc_crc32(g_np.raw_scratch, g_np.state_size);
		if (got_crc != exp_crc) {
			fail_error("state_crc");
			return;
		}
		if (!core || !core->unserialize ||
		    !core->unserialize(g_np.raw_scratch, g_np.state_size)) {
			fail_error("state_apply");
			return;
		}
		g_np.epoch = sepoch;
		reset_hist(sframe, true);
		send_tcp_state_ack(sframe, sepoch);
		fprintf(stderr, "netplay: guest applied state frame=%u epoch=%u (%zu bytes), linked\n",
		        sframe, (unsigned)sepoch, g_np.state_size);
		if (g_np.state != NP_LINKED) {
			g_np.state = NP_LINKED;
			diatom_netplay_emit();
		}
		break;
	}
	case NP_TCP_STATE_ACK: {
		uint16_t ack_epoch;

		if (!g_np.is_host || len != 6) return;
		ack_epoch = get_u16(body + 4);
		if (ack_epoch != g_np.epoch) return;
		if (g_np.state == NP_SYNCING) {
			fprintf(stderr, "netplay: host got STATE_ACK epoch=%u, linked\n", (unsigned)ack_epoch);
			g_np.state = NP_LINKED;
			diatom_netplay_emit();
		}
		break;
	}
	case NP_TCP_PAUSE:
		if (len != 1) return;
		g_np.peer_paused = (body[0] != 0);
		break;
	case NP_TCP_RESYNC_REQ: {
		uint16_t req_epoch;

		if (!g_np.is_host || g_np.state != NP_LINKED || len != 6) return;
		req_epoch = get_u16(body + 4);
		if (req_epoch != g_np.epoch) return;
		g_np.resync_pending = true;
		break;
	}
	case NP_TCP_BEAT:
		break;
	case NP_TCP_BYE:
		enter_lost();
		break;
	default:
		break;
	}
}

static void drain_tcp(const diatom_core *core, uint64_t now_us)
{
	/* Accept incoming guest while hosting. */
	if (g_np.is_host && g_np.state == NP_WAITING && g_np.listen_fd >= 0 && g_np.tcp_fd < 0) {
		struct sockaddr_in sin;
		socklen_t slen = sizeof sin;
		int fd = accept(g_np.listen_fd, (struct sockaddr *)&sin, &slen);
		if (fd >= 0) {
			set_nonblock(fd);
			set_nodelay(fd);
			g_np.tcp_fd = fd;
			g_np.tcp_connected = true;
			g_np.rx_hdr_used = 0;
			g_np.rx_body_len = 0;
			g_np.rx_body_used = 0;
			g_np.last_rx_us = now_us;
			inet_ntop(AF_INET, &sin.sin_addr, g_np.peer_ip, sizeof g_np.peer_ip);
			fprintf(stderr, "netplay: host accepted TCP from %s\n", g_np.peer_ip);
		}
	}

	if (g_np.tcp_fd < 0) return;

	if (!tcp_tx_flush()) {
		enter_lost();
		return;
	}

	for (;;) {
		if (g_np.rx_hdr_used < NP_TCP_HDR_LEN) {
			ssize_t r = recv(g_np.tcp_fd, g_np.rx_hdr + g_np.rx_hdr_used,
			                 NP_TCP_HDR_LEN - g_np.rx_hdr_used, 0);
			if (r > 0) {
				g_np.rx_hdr_used += (size_t)r;
				if (g_np.rx_hdr_used == NP_TCP_HDR_LEN) {
					g_np.rx_type = g_np.rx_hdr[0];
					g_np.rx_body_len = get_u32(g_np.rx_hdr + 1);
					g_np.rx_body_used = 0;
					if (g_np.rx_body_len > NP_MAX_TCP_PAYLOAD) {
						fail_error("bad_packet");
						return;
					}
					if (g_np.rx_body_len > g_np.rx_body_cap) {
						uint8_t *nb = realloc(g_np.rx_body, g_np.rx_body_len);
						if (!nb) { fail_error("oom"); return; }
						g_np.rx_body = nb;
						g_np.rx_body_cap = g_np.rx_body_len;
					}
					if (g_np.rx_body_len == 0) {
						g_np.rx_hdr_used = 0;
						handle_tcp_msg(core, g_np.rx_type, NULL, 0, now_us);
						if (g_np.tcp_fd < 0) return;
					}
				}
			} else if (r == 0) {
				enter_lost();
				return;
			} else if (errno == EINTR) {
				continue;
			} else if (errno == EAGAIN || errno == EWOULDBLOCK) {
				break;
			} else {
				enter_lost();
				return;
			}
		} else {
			ssize_t r = recv(g_np.tcp_fd, g_np.rx_body + g_np.rx_body_used,
			                 g_np.rx_body_len - g_np.rx_body_used, 0);
			if (r > 0) {
				g_np.rx_body_used += (size_t)r;
				if (g_np.rx_body_used == g_np.rx_body_len) {
					uint8_t type = g_np.rx_type;
					size_t blen = g_np.rx_body_len;
					g_np.rx_hdr_used = 0;
					g_np.rx_body_len = 0;
					g_np.rx_body_used = 0;
					handle_tcp_msg(core, type, g_np.rx_body, blen, now_us);
					if (g_np.tcp_fd < 0) return;
				}
			} else if (r == 0) {
				enter_lost();
				return;
			} else if (errno == EINTR) {
				continue;
			} else if (errno == EAGAIN || errno == EWOULDBLOCK) {
				break;
			} else {
				enter_lost();
				return;
			}
		}
	}
}

/* ---- public API ---------------------------------------------------------- */

void diatom_netplay_emit(void)
{
	switch (g_np.state) {
	case NP_OFF:
		diatom_proto_send("NETPLAY\tstate=off");
		break;
	case NP_WAITING:
		diatom_proto_send("NETPLAY\tstate=waiting\tport=%d", g_np.tcp_port);
		break;
	case NP_CONNECTING:
		diatom_proto_send("NETPLAY\tstate=connecting\tpeer=%s\tport=%d",
		                  g_np.peer_ip, g_np.tcp_port);
		break;
	case NP_SYNCING:
		diatom_proto_send("NETPLAY\tstate=syncing\tplayer=%d", g_np.local_player + 1);
		break;
	case NP_LINKED:
		diatom_proto_send("NETPLAY\tstate=linked\tplayer=%d\tdelay=%d\trollbacks=%u",
		                  g_np.local_player + 1, g_np.delay, g_np.rollbacks);
		break;
	case NP_LOST:
		diatom_proto_send("NETPLAY\tstate=lost");
		break;
	case NP_ERROR:
		diatom_proto_send("NETPLAY\tstate=error\tcode=%s",
		                  g_np.err_code[0] ? g_np.err_code : "error");
		break;
	}
}

bool diatom_netplay_start(const diatom_core *core, const diatom_netplay_cfg *cfg)
{
	size_t ssz;
	struct sockaddr_in sin;
	int one = 1;

	diatom_netplay_stop(false);
	memset(&g_np, 0, sizeof g_np);
	g_np.listen_fd = -1;
	g_np.tcp_fd = -1;
	g_np.udp_fd = -1;
	g_np.local_player = -1;
	g_np.earliest_dirty = UINT32_MAX;

	if (!core || !core->serialize_size || !core->serialize || !core->unserialize || !cfg) {
		snprintf(g_np.err_code, sizeof g_np.err_code, "no_state");
		g_np.state = NP_ERROR;
		diatom_netplay_emit();
		return false;
	}
	ssz = core->serialize_size();
	if (ssz == 0 || ssz > NP_MAX_STATE_BYTES || !alloc_buffers(ssz)) {
		snprintf(g_np.err_code, sizeof g_np.err_code, "no_state");
		g_np.state = NP_ERROR;
		diatom_netplay_emit();
		return false;
	}

	g_np.is_host = cfg->is_host;
	g_np.players = 2; /* Phase 1: 2P; wire format carries players for 3-4P later. */
	g_np.local_player = cfg->is_host ? 0 : 1;
	g_np.remote_player = cfg->is_host ? 1 : 0;
	g_np.delay = cfg->delay < 0 ? NP_DEFAULT_DELAY
	           : cfg->delay > NP_MAX_DELAY ? NP_MAX_DELAY : cfg->delay;
	g_np.tcp_port = cfg->tcp_port > 0 && cfg->tcp_port < 65536
	              ? cfg->tcp_port : NP_DEFAULT_PORT;
	snprintf(g_np.peer_ip, sizeof g_np.peer_ip, "%s", cfg->peer);
	snprintf(g_np.core_name, sizeof g_np.core_name, "%s", cfg->core_name);
	g_np.rom_crc32 = cfg->rom_crc32;
	g_np.rom_size = cfg->rom_size;

	if (!open_udp_socket()) {
		fail_error("udp_failed");
		return false;
	}

	if (g_np.is_host) {
		socklen_t slen = sizeof sin;
		g_np.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
		if (g_np.listen_fd < 0) { fail_error("tcp_failed"); return false; }
		setsockopt(g_np.listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		set_nonblock(g_np.listen_fd);
		memset(&sin, 0, sizeof sin);
		sin.sin_family = AF_INET;
		sin.sin_addr.s_addr = htonl(INADDR_ANY);
		sin.sin_port = htons((uint16_t)g_np.tcp_port);
		if (bind(g_np.listen_fd, (struct sockaddr *)&sin, sizeof sin) != 0 ||
		    listen(g_np.listen_fd, 1) != 0) {
			fail_error("bind_failed");
			return false;
		}
		if (getsockname(g_np.listen_fd, (struct sockaddr *)&sin, &slen) == 0)
			g_np.tcp_port = (int)ntohs(sin.sin_port);
		g_np.tcp_connected = false;
		g_np.state = NP_WAITING;
		fprintf(stderr, "netplay: host listening tcp=%d udp=%u core=%s crc=%08x delay=%d\n",
		        g_np.tcp_port, (unsigned)g_np.local_udp_port, g_np.core_name,
		        g_np.rom_crc32, g_np.delay);
		diatom_netplay_emit();
		return true;
	} else {
		int rc;
		if (!g_np.peer_ip[0]) { fail_error("no_peer"); return false; }
		memset(&sin, 0, sizeof sin);
		sin.sin_family = AF_INET;
		sin.sin_port = htons((uint16_t)g_np.tcp_port);
		if (inet_pton(AF_INET, g_np.peer_ip, &sin.sin_addr) != 1) {
			fail_error("bad_peer");
			return false;
		}
		g_np.tcp_fd = socket(AF_INET, SOCK_STREAM, 0);
		if (g_np.tcp_fd < 0) { fail_error("tcp_failed"); return false; }
		set_nonblock(g_np.tcp_fd);
		set_nodelay(g_np.tcp_fd);
		rc = connect(g_np.tcp_fd, (struct sockaddr *)&sin, sizeof sin);
		if (rc < 0 && errno != EINPROGRESS) {
			fail_error("connect_failed");
			return false;
		}
		g_np.tcp_connected = (rc == 0);
		g_np.state = NP_CONNECTING;
		g_np.last_rx_us = 0;
		g_np.last_beat_tx_us = 0;
		fprintf(stderr, "netplay: guest connecting to %s:%d udp=%u core=%s crc=%08x delay=%d\n",
		        g_np.peer_ip, g_np.tcp_port, (unsigned)g_np.local_udp_port,
		        g_np.core_name, g_np.rom_crc32, g_np.delay);
		if (g_np.tcp_connected) {
			if (!send_tcp_hello()) { fail_error("send_failed"); return false; }
		}
		diatom_netplay_emit();
		return true;
	}
}

void diatom_netplay_stop(bool send_bye)
{
	if (send_bye && g_np.tcp_fd >= 0 && g_np.state != NP_OFF) {
		tcp_queue(NP_TCP_BYE, NULL, 0);
		tcp_tx_flush();
	}
	close_sockets();
	free_buffers();
	g_np.state = NP_OFF;
	g_np.local_player = -1;
	g_np.local_paused = false;
	g_np.peer_paused = false;
	g_np.err_code[0] = '\0';
}

bool     diatom_netplay_active(void)       { return g_np.state == NP_LINKED; }
bool     diatom_netplay_busy(void)         { return g_np.state != NP_OFF; }
np_state diatom_netplay_state(void)        { return g_np.state; }
bool     diatom_netplay_peer_paused(void)  { return g_np.peer_paused; }
int      diatom_netplay_local_player(void) { return g_np.local_player; }

int diatom_netplay_poll_fd(void)
{
	if (g_np.tcp_fd >= 0) return g_np.tcp_fd;
	if (g_np.listen_fd >= 0) return g_np.listen_fd;
	return -1;
}

uint16_t diatom_netplay_pad(unsigned port)
{
	if (port >= NP_MAX_PLAYERS) return 0;
	return g_np.active_pad[port];
}

void diatom_netplay_set_local_paused(bool paused)
{
	if (g_np.local_paused == paused) return;
	g_np.local_paused = paused;
	if (g_np.tcp_fd >= 0 && g_np.state == NP_LINKED)
		send_tcp_pause(paused);
}

void diatom_netplay_tick(const diatom_core *core, uint64_t now_us)
{
	if (g_np.state == NP_OFF || g_np.state == NP_LOST || g_np.state == NP_ERROR)
		return;

	if (g_np.last_rx_us == 0) g_np.last_rx_us = now_us;

	/* Finish non-blocking connect on guest (wait for POLLOUT first). */
	if (!g_np.is_host && g_np.state == NP_CONNECTING && g_np.tcp_fd >= 0 && !g_np.tcp_connected) {
		struct pollfd pfd = { .fd = g_np.tcp_fd, .events = POLLOUT, .revents = 0 };
		int pr = poll(&pfd, 1, 0);
		int err = 0;
		socklen_t elen = sizeof err;

		if (pr < 0) {
			if (errno != EINTR) fail_error("connect_failed");
			return;
		}
		if (pr == 0) {
			if (now_us - g_np.last_rx_us > (uint64_t)NP_LOST_MS * 1000ULL)
				fail_error("connect_failed");
			return;
		}
		if (getsockopt(g_np.tcp_fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err != 0) {
			fail_error("connect_failed");
			return;
		}
		g_np.tcp_connected = true;
		g_np.last_rx_us = now_us;
		g_np.last_beat_tx_us = now_us;
		fprintf(stderr, "netplay: guest TCP connected to %s:%d; sending HELLO\n",
		        g_np.peer_ip, g_np.tcp_port);
		if (!send_tcp_hello()) {
			fail_error("send_failed");
			return;
		}
	}

	if (g_np.is_host || g_np.tcp_connected) {
		drain_tcp(core, now_us);
		if (g_np.state == NP_OFF || g_np.state == NP_LOST || g_np.state == NP_ERROR)
			return;
	}
	drain_udp(now_us);

	if (g_np.tcp_fd >= 0 && g_np.tcp_connected && g_np.state != NP_WAITING &&
	    now_us - g_np.last_beat_tx_us >= (uint64_t)NP_KEEPALIVE_MS * 1000ULL) {
		if (!send_tcp_beat(now_us)) {
			enter_lost();
			return;
		}
	}

	if (g_np.state == NP_LINKED &&
	    now_us - g_np.last_rx_us > (uint64_t)NP_LOST_MS * 1000ULL) {
		enter_lost();
	}
}

static void apply_active_pads(uint32_t f, bool for_replay)
{
	np_hist_entry *h = &g_np.hist[f & (NP_HIST_SLOTS - 1)];
	uint16_t lp = (h->frame == f && h->local_set) ? h->local_pad : 0;
	uint16_t rp;

	if (h->frame == f && h->remote_confirmed) {
		rp = h->remote_pad;
	} else {
		rp = g_np.last_confirmed_remote_pad;
		h->frame = f;
		h->remote_pred = rp;
		if (for_replay && !h->remote_confirmed)
			h->remote_pred = rp;
	}
	g_np.active_pad[g_np.local_player] = lp;
	g_np.active_pad[g_np.remote_player] = rp;
}

static void check_pending_crcs(void)
{
	int i;

	if (g_np.is_host || g_np.state != NP_LINKED || g_np.resync_req_sent)
		return;
	if (g_np.earliest_dirty != UINT32_MAX)
		return;
	for (i = 0; i < NP_RX_CRC_SLOTS; i++) {
		np_rx_crc_entry *c = &g_np.rx_crc[i];
		np_ring_slot *s;
		uint32_t local_crc;

		if (!c->pending) continue;
		if (c->epoch != g_np.epoch) { c->pending = false; continue; }
		/* Wait until Guest has snapshotted c->frame AND all remote inputs
		 * prior to c->frame are confirmed (so no future rollback can touch it). */
		if (c->frame > g_np.cur_frame) continue;
		if (c->frame > 0 && (int64_t)(c->frame - 1) > g_np.confirmed_remote) continue;
		s = &g_np.ring[c->frame % NP_RING_SLOTS];
		if (c->frame == g_np.cur_frame && (!s->valid || s->frame != c->frame)) continue;

		c->pending = false;
		if (!s->valid || s->frame != c->frame) continue;
		local_crc = calc_crc32(s->data, s->size);
		if (local_crc != c->crc) {
			fprintf(stderr, "netplay: desync at frame %u epoch=%u (%08x != %08x); requesting resync\n",
			        c->frame, (unsigned)g_np.epoch, local_crc, c->crc);
			send_tcp_resync_req(c->frame, g_np.epoch);
			g_np.resync_req_sent = true;
			break;
		}
	}
}

np_action diatom_netplay_begin_frame(const diatom_core *core, uint16_t local_pad,
                                     uint64_t now_us, double *pace_adj_us,
                                     diatom_netplay_replay_fn replay_cb, void *replay_ctx)
{
	if (pace_adj_us) *pace_adj_us = 0.0;

	diatom_netplay_tick(core, now_us);
	if (g_np.state == NP_LOST) return NP_ACTION_LOST;
	if (g_np.state == NP_SYNCING) return NP_ACTION_STALL;
	if (g_np.state != NP_LINKED) return NP_ACTION_RUN;
	if (g_np.peer_paused) {
		g_np.stall_since_us = 0;
		return NP_ACTION_PEER_PAUSED;
	}

	/* Host responds to a desync resync request cleanly between frames. */
	if (g_np.is_host && g_np.resync_pending) {
		uint32_t f = g_np.cur_frame;
		uint16_t ep = next_epoch();
		g_np.resync_pending = false;
		if (send_tcp_state(core, f, ep)) {
			reset_hist(f, true);
		}
	}

	/* Rollback if a confirmed remote input differed from prediction. */
	if (g_np.earliest_dirty < g_np.cur_frame && replay_cb) {
		uint32_t k = g_np.earliest_dirty;
		np_ring_slot *s = &g_np.ring[k % NP_RING_SLOTS];

		g_np.earliest_dirty = UINT32_MAX;
		if (s->valid && s->frame == k && core->unserialize(s->data, s->size)) {
			uint32_t t;
			g_np.in_replay = true;
			for (t = k; t < g_np.cur_frame; t++) {
				if (t > k) {
					np_ring_slot *ts = &g_np.ring[t % NP_RING_SLOTS];
					if (core->serialize(ts->data, ts->size)) {
						ts->frame = t;
						ts->valid = true;
					}
				}
				apply_active_pads(t, true);
				replay_cb(replay_ctx);
			}
			g_np.in_replay = false;
			g_np.rollbacks++;
			g_np.rollback_frames += (g_np.cur_frame - k);
		} else if (g_np.is_host) {
			/* Ring slot evicted: force resync from current frame. */
			uint16_t ep = next_epoch();
			if (send_tcp_state(core, g_np.cur_frame, ep))
				reset_hist(g_np.cur_frame, true);
		} else if (!g_np.resync_req_sent) {
			send_tcp_resync_req(k, g_np.epoch);
			g_np.resync_req_sent = true;
		}
	}

	check_pending_crcs();

	/* Stall if too far ahead of confirmed remote input. */
	if ((int64_t)g_np.cur_frame - g_np.confirmed_remote >= NP_MAX_ROLLBACK) {
		if (g_np.stall_since_us == 0) {
			g_np.stall_since_us = now_us;
		} else if (now_us - g_np.stall_since_us > (uint64_t)NP_LOST_MS * 1000ULL) {
			fprintf(stderr, "netplay: UDP input stalled >%dms; entering lost\n", NP_LOST_MS);
			enter_lost();
			return NP_ACTION_LOST;
		}
		if (now_us - g_np.last_stall_tx_us >= 4000ULL) {
			uint32_t inp_f = g_np.cur_frame + (uint32_t)g_np.delay;
			np_hist_entry *ih = &g_np.hist[inp_f & (NP_HIST_SLOTS - 1)];
			if (ih->frame == inp_f && ih->local_set)
				send_udp_inputs(inp_f, false);
			else if (inp_f > 0)
				send_udp_inputs(inp_f - 1, false);
			g_np.last_stall_tx_us = now_us;
		}
		return NP_ACTION_STALL;
	}
	g_np.stall_since_us = 0;

	/* Snapshot pre-frame state for cur_frame. */
	{
		np_ring_slot *s = &g_np.ring[g_np.cur_frame % NP_RING_SLOTS];
		if (core->serialize(s->data, s->size)) {
			s->frame = g_np.cur_frame;
			s->valid = true;
		} else {
			s->valid = false;
		}
	}

	check_pending_crcs();

	/* Record local input at cur_frame + delay (never overwrite while stalled). */
	{
		uint32_t inp_f = g_np.cur_frame + (uint32_t)g_np.delay;
		np_hist_entry *ih = &g_np.hist[inp_f & (NP_HIST_SLOTS - 1)];
		if (ih->frame != inp_f) {
			ih->frame = inp_f;
			ih->remote_pad = 0;
			ih->remote_pred = 0;
			ih->remote_confirmed = false;
			ih->local_pad = local_pad;
			ih->local_set = true;
		} else if (!ih->local_set) {
			ih->local_pad = local_pad;
			ih->local_set = true;
		}
		send_udp_inputs(inp_f, true);
	}

	/* Populate active_pad[] for cur_frame. */
	apply_active_pads(g_np.cur_frame, false);

	/* GGPO-style drift pacing. */
	if (pace_adj_us) {
		int64_t adv = (int64_t)g_np.cur_frame - g_np.remote_head_frame;
		if (adv >= 2) *pace_adj_us = 1500.0;
		else if (adv <= -2) *pace_adj_us = -500.0;
		else *pace_adj_us = 0.0;
	}

	return NP_ACTION_RUN;
}

void diatom_netplay_end_frame(void)
{
	if (g_np.state == NP_LINKED)
		g_np.cur_frame++;
}

void diatom_netplay_stats(uint32_t *cur_frame, uint32_t *rollbacks, uint32_t *rollback_frames)
{
	if (cur_frame)       *cur_frame = g_np.cur_frame;
	if (rollbacks)       *rollbacks = g_np.rollbacks;
	if (rollback_frames) *rollback_frames = g_np.rollback_frames;
}
