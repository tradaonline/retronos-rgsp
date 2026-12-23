/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_NETPLAY_H
#define ZYPEROS_NETPLAY_H

/* Rollback Netplay (2-player peer-to-peer), the launcher's side.
 *
 * Pure state machine + LAN UDP discovery beacon/listener, with all platform,
 * Wi-Fi, socket, and Diatom IPC actions injected via netplay_ops so host unit
 * tests run without SDL, Wi-Fi, or a device. */
#include <stdbool.h>

#define NETPLAY_GAME_PORT     56410
#define NETPLAY_DISC_PORT     56409
#define NETPLAY_SSID_PREFIX   "Retronos-NP-"
#define NETPLAY_HOST_ADDR     "10.42.1.1"
#define NETPLAY_NAME_MAX      32
#define NETPLAY_MODEL_MAX     15
#define NETPLAY_SSID_MAX      33
#define NETPLAY_PASS_MAX      16
#define NETPLAY_ADDR_MAX      24
#define NETPLAY_GAME_MAX      64
#define NETPLAY_CORE_MAX      32
#define NETPLAY_HOSTS_MAX     8
#define NETPLAY_MAX_DELAY     3
#define NETPLAY_DEFAULT_DELAY 1

typedef enum {
	NETPLAY_MODE_LAN,
	NETPLAY_MODE_HOTSPOT
} netplay_mode;

typedef enum {
	NETPLAY_OFF,
	NETPLAY_HOST_STARTING,
	NETPLAY_HOST_WAITING,
	NETPLAY_JOIN_LOOKING,
	NETPLAY_JOIN_WIFI,
	NETPLAY_JOIN_CONNECTING,
	NETPLAY_SYNCING,
	NETPLAY_LINKED,
	NETPLAY_LOST,
	NETPLAY_FAILED
} netplay_state;

typedef enum {
	NETPLAY_FAIL_NONE,
	NETPLAY_FAIL_NETWORK,
	NETPLAY_FAIL_JOIN,
	NETPLAY_FAIL_CODE,
	NETPLAY_FAIL_CONNECT,
	NETPLAY_FAIL_ROM,
	NETPLAY_FAIL_CORE,
	NETPLAY_FAIL_VER,
	NETPLAY_FAIL_STATE
} netplay_failure;

typedef enum {
	NETPLAY_NEWS_LINKED,
	NETPLAY_NEWS_LOST
} netplay_news;

typedef struct {
	char     name[NETPLAY_NAME_MAX];
	char     ssid[NETPLAY_SSID_MAX];
	char     addr[NETPLAY_ADDR_MAX];
	char     core[NETPLAY_CORE_MAX];
	char     game[NETPLAY_GAME_MAX];
	int      port;
	unsigned seen_at;
} netplay_host_info;

typedef struct {
	bool     (*resident)(const char *line);
	void     (*poll_diatom)(void);
	bool     (*code)(char *out, unsigned n);
	bool     (*lan_ip)(char *out, unsigned n);
	bool     (*hotspot_start)(const char *ssid, const char *pass);
	int      (*hotspot_poll)(void);
	void     (*hotspot_stop)(void);
	bool     (*scan_start)(void);
	int      (*scan_poll)(void);
	int      (*scan_take)(char ssids[][NETPLAY_SSID_MAX], int max);
	bool     (*join_start)(const char *ssid, const char *pass);
	int      (*join_poll)(char *addr, unsigned n);
	void     (*join_end)(void);
	int      (*udp_open_bcast)(int port);
	bool     (*udp_send)(int sock, const char *addr, int port, const char *buf, unsigned len);
	int      (*udp_recv)(int sock, char *buf, unsigned n, char *from, unsigned fromn);
	void     (*udp_close)(int sock);
	unsigned (*now)(void);
	void     (*notice)(netplay_news what, int player, const char *peer);
} netplay_ops;

/* Pure helpers */
bool     netplay_offered(const char *core, bool device);
void     netplay_name(const char *model, const char *tail, char *out, unsigned n);
void     netplay_ssid(const char *name, char *out, unsigned n);
bool     netplay_name_of_ssid(const char *ssid, char *out, unsigned n);
bool     netplay_code_typed(const char *typed, char *out, unsigned n);
void     netplay_passphrase(const char *code, char *out, unsigned n);
bool     netplay_is_hotspot_ip(const char *ip);
unsigned netplay_beacon_write(const char *name, const char *core, const char *game, int port,
                              char *out, unsigned n);
bool     netplay_beacon_read(const char *buf, unsigned len, char *name, unsigned namen,
                             char *core, unsigned coren, char *game, unsigned gamen, int *port);

/* Setup & configuration */
void         netplay_use(const netplay_ops *ops, const char *mac);
void         netplay_use_model(const char *model);
int          netplay_delay(void);
void         netplay_delay_step(int delta);
bool         netplay_lan_available(char *ip_out, unsigned n);
netplay_mode netplay_mode_now(void);
void         netplay_mode_set(netplay_mode m);

/* Actions */
bool netplay_host(netplay_mode mode, const char *core, const char *game);
bool netplay_join_look(netplay_mode mode, const char *core, const char *game);
bool netplay_join_pick_lan(int index);
bool netplay_join_pick_hotspot(int index, const char *typed_code);
void netplay_on_diatom(const char *line);
void netplay_tick(unsigned now_ms);
void netplay_game_over(void);
void netplay_stop(void);

/* Accessors */
netplay_state       netplay_state_now(void);
netplay_failure     netplay_failure_now(void);
int                 netplay_player(void);
int                 netplay_rollbacks(void);
const char         *netplay_self_name(void);
const char         *netplay_peer_name(void);
const char         *netplay_lan_ip(void);
const char         *netplay_code(void);
int                 netplay_host_count(void);
const netplay_host_info *netplay_host_at(int i);
bool                netplay_scanned(void);
bool                netplay_owes_wifi(void);
bool                netplay_holds_radio(void);

#endif
