/* Anbernic RG SP (Allwinner H700, 4.9.170 sunxi-disp fbdev) Diatom port.
 *
 * Uses raw /dev/fb0 with a 2-page tear-free FBIOPAN_DISPLAY flip thread
 * (or 3-page latest-wins mailbox when 3+ pages are available), alsa-lib for
 * the codec's sound (held open throughout) and SDL2 for a Bluetooth sink's
 * and for monotonic time, Linux evdev with ABS_HAT0X/Y D-pad translation and
 * MENU+VOL brightness chords, EV_FF rumble via rumble_evdev, /dev/disp
 * backlight + TCON gamma, and ALSA audiocodec ('lineout volume') + extcon0
 * headphone jack sense.
 *
 * This file does not include libretro.h and must never need to. */
#include <SDL.h>
#include <alsa/asoundlib.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "padmap.h"
#include "../../src/device/rgsp_extpad.h"
#include "../../src/device/rgsp_input.h"
#include "../../src/device/rgsp_jack.h"
#include "../../src/device/rgsp_levels.h"
#include "../../src/pcm_attach.h"
#include "pcm_holders.h"
#include <poll.h>
#include <sys/stat.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "diatom_port.h"
#include "ladder.h"
#include "hud.h"
#include "osdbar.h"
#include "panelgamma.h"
#include "panelgamma_sunxi.h"
#include "port_clock.h"
#include "port_cpufreq.h"
#include "port_power.h"
#include "rumble_evdev.h"
#include "themefile.h"

#define AUDIO_RATE          48000
#define AUDIO_BUFFER_FRAMES 4096
#define AUDIO_FRAME_BYTES   (2 * (int)sizeof(int16_t))

#define FB_PAGES 3

/* The GPU path's state, the Brick's and the Pixel 2's (port/gles_state.h):
 * the EGL objects, the frames' mailbox the presenting thread draws, the GL
 * objects, and a GPU core's frames. Its g_mx, g_presented ("anything
 * presented since the last stop") and g_present_debug are this file's CPU
 * path's too. */
#define PORT_NAME "rgsp"
#include "gles_state.h"

/* The GPU path's start and stop, from init and shutdown (the GPU path, below) */
static void gl_init(void);
static void gl_quit(void);
/* The GPU path can start (gl_init), and failed once (gl_ensure): then never
 * again in this process, so a driver that refuses costs one try */
static bool g_gl_possible, g_gl_failed;

static int                       g_fb_fd = -1;
static uint8_t                  *g_fb;
static size_t                    g_fb_size;
static struct fb_var_screeninfo  g_vinfo;
static struct fb_fix_screeninfo  g_finfo;
static uint32_t                  g_fb_stride;
static int                       g_pages;

static uint32_t fb_effective_stride(void)
{
	uint32_t vw = g_vinfo.xres_virtual > g_vinfo.xres ? g_vinfo.xres_virtual : g_vinfo.xres;
	uint32_t min_stride = vw * 4u;
	return g_finfo.line_length >= min_stride ? g_finfo.line_length : min_stride;
}
/* The page on glass when a session's first frame came: the launcher's
 * front (host_page_take), where the stop parks; -1 between sessions */
static int                       g_host_page = -1;
static bool                      g_pan_broken;

static pthread_t        g_flip_thread;
static pthread_mutex_t  g_flip_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t   g_flip_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t   g_flip_idle = PTHREAD_COND_INITIALIZER;
static int              g_page_front;
static int              g_page_inflight = -1;
static int              g_page_pending  = -1;
static bool             g_flip_stop;
static bool             g_flip_running;
static uint64_t         g_page_submit_us[FB_PAGES];
static volatile unsigned g_refreshes_missed;
static uint64_t         g_pan_prev;
static unsigned long    g_pans, g_pan_gap[5], g_pan_dropped;
static uint64_t         g_draw_us_sum, g_draw_us_max;
static unsigned long    g_draw_n;
static uint64_t         g_pan_us_sum, g_pan_us_max;
static unsigned         g_missed_session0;

/* Under g_flip_mx: track when a newer frame overwrites g_page_pending in the
 * 3-page latest-wins mailbox. A core running faster than the 59.569 Hz panel
 * (e.g. NES at 60.0998 Hz, unlocked) legitimately produces ~0.53 extra frames/s
 * that overwrite g_page_pending without missing any refresh; counting those as
 * missed refreshes falsely climbed light -> medium -> full -> HOLD on Mighty
 * Final Fight (43 drops in 79s with draw 2.48/5.51 ms and pan 16.58/17.80 ms). */
static void note_pending_drop(int pg)
{
	if (pg >= 0 && pg < FB_PAGES && g_page_submit_us[pg]) {
		g_page_submit_us[pg] = 0;
		g_pan_dropped++;
	}
}

static SDL_AudioDeviceID g_audio;
static int               g_pad_fd = -1;
static bool              g_quit;
static uint32_t          g_buttons;
static uint32_t          g_pressed;
static bool              g_input_debug;
static rgsp_extpad_mon   g_extpad = RGSP_EXTPAD_MON_INIT;
static int               g_ext_port = 1;
static int               g_ext_layout = RGSP_EXT_LAYOUT_NINTENDO;
static uint32_t          g_ext_p1_buttons;

/* Non-blocking worker thread for external/Bluetooth controller rumble, so cores
 * (e.g. flycast2021) never stall retro_run waiting on a BT HID write. */
static pthread_mutex_t   g_ext_rmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t    g_ext_rcv = PTHREAD_COND_INITIALIZER;
static pthread_t         g_ext_rthread;
static bool              g_ext_rrunning;
static bool              g_ext_rstop;
static bool              g_ext_rwant;
static uint16_t          g_ext_rs, g_ext_rw;
static uint16_t          g_ext_sent_s, g_ext_sent_w;
static int               g_ext_rfd = -1;
static int               g_ext_src_rfd = -1;
static rgsp_rumble_kind  g_ext_rkind = RGSP_RUMBLE_NONE;
static int               g_ext_ff_id = -1;
static bool              g_ext_rplaying;
static bool              g_ext_active;

static void *ext_rumble_worker(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&g_ext_rmx);
	while (!g_ext_rstop) {
		while (!g_ext_rstop && !g_ext_rwant)
			pthread_cond_wait(&g_ext_rcv, &g_ext_rmx);
		if (g_ext_rstop) break;
		g_ext_rwant = false;
		uint16_t s = g_ext_rs, w = g_ext_rw;
		int fd = g_ext_rfd;
		rgsp_rumble_kind kind = g_ext_rkind;
		int ff_id = g_ext_ff_id;
		bool playing = g_ext_rplaying;
		if (s == g_ext_sent_s && w == g_ext_sent_w) continue;
		pthread_mutex_unlock(&g_ext_rmx);
		bool ok = rgsp_extpad_rumble_write_fd(fd, kind, &ff_id, &playing, s, w, 0);
		pthread_mutex_lock(&g_ext_rmx);
		if (fd == g_ext_rfd) {
			g_ext_ff_id = ff_id;
			g_ext_rplaying = playing;
			if (ok) { g_ext_sent_s = s; g_ext_sent_w = w; }
		}
	}
	if (g_ext_rfd >= 0 && (g_ext_sent_s || g_ext_sent_w || g_ext_rplaying)) {
		int fd = g_ext_rfd, ff_id = g_ext_ff_id;
		rgsp_rumble_kind kind = g_ext_rkind;
		bool playing = g_ext_rplaying;
		pthread_mutex_unlock(&g_ext_rmx);
		rgsp_extpad_rumble_write_fd(fd, kind, &ff_id, &playing, 0, 0, 0);
		pthread_mutex_lock(&g_ext_rmx);
	}
	pthread_mutex_unlock(&g_ext_rmx);
	return NULL;
}

static void ext_rumble_sync(void)
{
	int want_src = rgsp_extpad_has_rumble(&g_extpad) ? g_extpad.rumble_fd : -1;

	if (want_src == g_ext_src_rfd) return;
	int dupfd = want_src >= 0 ? fcntl(want_src, F_DUPFD_CLOEXEC, 0) : -1;
	pthread_mutex_lock(&g_ext_rmx);
	if (g_ext_rfd >= 0) close(g_ext_rfd);
	g_ext_src_rfd = want_src;
	g_ext_rfd = dupfd;
	g_ext_rkind = dupfd >= 0 ? g_extpad.rumble_kind : RGSP_RUMBLE_NONE;
	g_ext_ff_id = -1;
	g_ext_rplaying = false;
	g_ext_sent_s = g_ext_sent_w = 0;
	g_ext_rwant = false;
	pthread_mutex_unlock(&g_ext_rmx);
}

static void ext_rumble_set(uint16_t strong, uint16_t weak)
{
	pthread_mutex_lock(&g_ext_rmx);
	if (!g_ext_rrunning && !g_ext_rstop) {
		if (pthread_create(&g_ext_rthread, NULL, ext_rumble_worker, NULL) == 0)
			g_ext_rrunning = true;
	}
	g_ext_rs = strong;
	g_ext_rw = weak;
	g_ext_rwant = true;
	pthread_cond_signal(&g_ext_rcv);
	pthread_mutex_unlock(&g_ext_rmx);
}

static void ext_rumble_stop(void)
{
	pthread_mutex_lock(&g_ext_rmx);
	g_ext_rstop = true;
	pthread_cond_signal(&g_ext_rcv);
	bool join = g_ext_rrunning;
	g_ext_rrunning = false;
	pthread_mutex_unlock(&g_ext_rmx);
	if (join) pthread_join(g_ext_rthread, NULL);
	if (g_ext_rfd >= 0) {
		close(g_ext_rfd);
		g_ext_rfd = -1;
	}
	g_ext_src_rfd = -1;
	g_ext_rkind = RGSP_RUMBLE_NONE;
}

static uint32_t g_opaque;

typedef struct { int idx; int w; } diatom_tap;
typedef struct { int r, g, b; }    diatom_rgb;

static diatom_tap   *g_colmap, *g_rowmap;
static int           g_map_src_w = -1, g_map_src_h = -1;
static diatom_rect   g_map_dst;
static diatom_filter g_map_filter;
static bool          g_map_valid;

/* Shared state for hud_host.h and osdbar (g_mx is port/gles_state.h's).
 * g_ov_dirty and g_osd_colors_seen are the GPU path's: the overlay's new
 * image and the level bar's colors handed over to its thread. */
static bool            g_ov_dirty;
static unsigned        g_osd_colors_seen;
static bool            g_hud_on, g_hud_dirty;
static char            g_hud_text[160];
static ds_theme        g_hud_colors;
static hud_style       g_hud_style;
static unsigned        g_osd_colors_gen;

/* ---- ALSA mixer & /dev/disp backlight ---- */

struct dm_ctl_elem_id {
	unsigned int numid; int iface; unsigned int device, subdevice;
	unsigned char name[44]; unsigned int index;
};
struct dm_aes_iec958 {
	unsigned char status[24], subcode[147], pad, dig_subframe[4];
};
struct dm_ctl_elem_value {
	struct dm_ctl_elem_id id;
	unsigned int indirect: 1;
	union {
		union { long value[128]; long *value_ptr; } integer;
		union { long long value[64]; long long *value_ptr; } integer64;
		union { unsigned int item[128]; unsigned int *item_ptr; } enumerated;
		union { unsigned char data[512]; unsigned char *data_ptr; } bytes;
		struct dm_aes_iec958 iec958;
	} value;
	unsigned char reserved[128];
};
#define DM_CTL_ELEM_READ   _IOWR('U', 0x12, struct dm_ctl_elem_value)
#define DM_CTL_ELEM_WRITE  _IOWR('U', 0x13, struct dm_ctl_elem_value)

#define GAIN_LEVELS             VOL_MAX
#define BRIGHT_LEVELS           BRIGHT_MAX
#define DISP_LCD_SET_BRIGHTNESS 0x102
#define DISP_LCD_GET_BRIGHTNESS 0x103

static int g_disp_fd = -1;
static int g_mixer_fd = -1;
static int g_level = -1;
static bool g_muted;
static bool g_hdmi_on;

static panelgamma_color g_gamma_color;
static panelgamma_night g_gamma_night;
static time_t           g_night_looked;
static int              g_gamma_lift;

static void port_logf(diatom_log_level lvl, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));
static void port_logf(diatom_log_level lvl, const char *fmt, ...)
{
	char msg[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	diatom_port_log(lvl, msg);
}

static void display_gamma(bool take)
{
	time_t now = time(NULL);

	if (take) {
		panelgamma_screen_read(PANELGAMMA_COLOR_FILE, &g_gamma_color, &g_gamma_night);
		g_gamma_color.night = panelgamma_night_at(&g_gamma_night, (long long)now);
		g_gamma_color.lift = g_gamma_lift;
	} else {
		int w;

		if (now == g_night_looked) return;
		w = panelgamma_night_at(&g_gamma_night, (long long)now);
		g_night_looked = now;
		if (w == g_gamma_color.night) return;
		g_gamma_color.night = w;
	}
	g_night_looked = now;
	if (g_hdmi_on || g_disp_fd < 0) return;
	panelgamma_sunxi_apply(g_disp_fd, &g_gamma_color);
}

static const uint8_t *g_ov;
static int            g_ov_w, g_ov_h;
static uint64_t       g_ov_until;

static const uint8_t *g_cov;
static int            g_cov_w, g_cov_h;
static uint64_t       g_cov_until;
static uint8_t       *g_cov_scaled;
static size_t         g_cov_scaled_cap;

static uint64_t    g_osd_shown, g_osd_changed;
static bool        g_osd_on;
static int         g_osd_level;
static int         g_osd_max = GAIN_LEVELS;
static int         g_osd_kind;
static bool        g_hold_on;
static uint64_t    g_hold_t0;
static unsigned    g_hold_ms;
static int         g_osd_theme;
static ds_theme    g_osd_colors;
static osdbar_look g_osd_look;

#define BITS_PER_LONG   (8 * (int)sizeof(long))
#define NLONGS(max)     (((max) + BITS_PER_LONG) / BITS_PER_LONG)
#define BIT_IS_SET(a,b) (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

static void quicken_pad_poll(const char *evname)
{
	char attr[64], buf[16];
	int fd;
	ssize_t n;

	snprintf(attr, sizeof attr, "/sys/class/input/%s/device/poll", evname);
	if ((fd = open(attr, O_RDWR | O_CLOEXEC)) < 0) return;
	n = read(fd, buf, sizeof buf - 1);
	if (n > 0) {
		buf[n] = '\0';
		if (atoi(buf) > 10) {
			if (write(fd, "10", 2) < 0) { /* ignore */ }
		}
	}
	close(fd);
}

static bool g_rumble_ok;

static void input_scan(void)
{
	unsigned long keys[NLONGS(KEY_MAX)];
	char path[32], evname[16];
	int i, fd;

	for (i = 0; i < 32; i++) {
		snprintf(evname, sizeof evname, "event%d", i);
		snprintf(path, sizeof path, "/dev/input/%s", evname);
		if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) continue;
		memset(keys, 0, sizeof keys);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
		if (g_pad_fd < 0 && BIT_IS_SET(keys, BTN_SOUTH)) {
			g_pad_fd = fd;
			quicken_pad_poll(evname);
			g_rumble_ok = evdev_rumble_open(fd, path);
		} else {
			close(fd);
		}
	}
}

static rgsp_jack_mon g_jack_mon = RGSP_JACK_MON_INIT;

static int jack_present(void)
{
	return rgsp_jack_poll(&g_jack_mon, (unsigned long long)(diatom_port_now_us() / 1000u));
}

static int att_top(void) { return jack_present() ? HP_ATT_TOP    : SPK_ATT_TOP; }
static int att_bot(void) { return jack_present() ? HP_ATT_BOTTOM : SPK_ATT_BOTTOM; }

static int level_to_raw(int lv)
{
	if (lv <= 0) return 0;
	int att = ladder_window_raw(lv, GAIN_LEVELS, att_top(), att_bot());
	int raw = GAIN_RAW_MAX - att;
	if (raw < 1) raw = 1;
	if (raw > GAIN_RAW_MAX) raw = GAIN_RAW_MAX;
	return raw;
}

static int raw_to_level(int raw)
{
	if (raw <= 0) return 0;
	int att = GAIN_RAW_MAX - raw;
	return ladder_window_pos(att, GAIN_LEVELS, att_top(), att_bot());
}

static int ctl_io(const char *name, long *val, int write)
{
	struct dm_ctl_elem_value v;

	if (g_mixer_fd < 0) return -1;
	memset(&v, 0, sizeof v);
	v.id.iface = 2;
	snprintf((char *)v.id.name, sizeof v.id.name, "%s", name);
	if (write) {
		v.value.integer.value[0] = *val;
		return ioctl(g_mixer_fd, DM_CTL_ELEM_WRITE, &v);
	}
	if (ioctl(g_mixer_fd, DM_CTL_ELEM_READ, &v) < 0) return -1;
	*val = v.value.integer.value[0];
	return 0;
}

static void ctl_set(const char *name, long val)
{
	if (ctl_io(name, &val, 1) < 0)
		fprintf(stderr, "rgsp: mixer rejected '%s' = %ld\n", name, val);
}

static void mixer_defaults(void)
{
	if (g_mixer_fd < 0) return;
	ctl_set("OutputL Mixer DACL Switch", 1);
	ctl_set("OutputR Mixer DACR Switch", 1);
	ctl_set("LINEOUT Switch", 1);
	ctl_set("SPK Switch", 1);
	ctl_set("digital volume", 63);
}

static int g_jack_was = -1;
static bool g_jack_moved;

static void gain_apply(void)
{
	bool cut = g_level <= 0 || g_muted;
	long v = cut ? 0 : level_to_raw(g_level);

	g_jack_was = jack_present();
	if (!g_hdmi_on) ctl_io(GAIN_CTL, &v, 1);
}

static void gain_jack_poll(void)
{
	if (jack_present() == g_jack_was || g_level < 0) return;
	if (g_jack_was >= 0) __atomic_store_n(&g_jack_moved, true, __ATOMIC_RELAXED);
	gain_apply();
}

static void hold_tick(uint64_t now)
{
	uint64_t t;
	int lit;

	if (!g_hold_on) return;
	t = (now - g_hold_t0) / 1000;
	lit = t >= g_hold_ms ? OSDBAR_POWER_STEPS
	                     : (int)(t * OSDBAR_POWER_STEPS / g_hold_ms);
	g_osd_on = true;
	g_osd_kind = 2;
	g_osd_max = OSDBAR_POWER_STEPS;
	g_osd_level = lit;
	g_osd_changed = now;
	if (lit >= OSDBAR_POWER_STEPS) g_hold_on = false;
}

static void osd_show(int kind, int level, int max)
{
	ds_theme colors;
	int theme = themefile_read_bar(THEME_FILE, &colors);
	uint64_t now = diatom_port_now_us();
	float a, rise;

	pthread_mutex_lock(&g_mx);
	if (!g_osd_on || !osdbar_envelope((uint32_t)((now - g_osd_shown) / 1000),
	                                  (uint32_t)((now - g_osd_changed) / 1000), &a, &rise))
		g_osd_shown = now;
	g_osd_on      = true;
	g_osd_kind    = kind;
	g_osd_level   = level;
	g_osd_max     = max;
	if (theme != g_osd_theme || memcmp(&colors.ground, &g_osd_colors.ground,
	                                   sizeof colors.ground * 18)) {
		g_osd_colors = colors;
		g_osd_colors_gen++;
	}
	g_osd_theme   = theme;
	g_osd_changed = now;
	pthread_mutex_unlock(&g_mx);
}

static void osd_look_now(osdbar_look *l)
{
	const int kind = g_osd_kind == 2 ? OSDBAR_POWER : g_osd_kind ? OSDBAR_BRIGHT : OSDBAR_VOLUME;

	if (g_osd_kind != 2 && g_osd_look.kind == kind) *l = g_osd_look;
	else osdbar_look_plain(l, kind, g_osd_level, g_osd_max);
	l->muted = kind == OSDBAR_VOLUME && g_muted;
}

static void bright_apply(int pos)
{
	unsigned long a[4] = { 0, 0, 0, 0 };

	if (g_hdmi_on || g_disp_fd < 0) return;
	if (pos < 0)             pos = 0;
	if (pos > BRIGHT_LEVELS) pos = BRIGHT_LEVELS;
	a[1] = bright_ladder[pos];
	ioctl(g_disp_fd, DISP_LCD_SET_BRIGHTNESS, a);
}

static int bright_read(void)
{
	unsigned long a[4] = { 0, 0, 0, 0 };
	int raw;

	if (g_disp_fd < 0) return -1;
	raw = ioctl(g_disp_fd, DISP_LCD_GET_BRIGHTNESS, a);
	if (raw < 0) return -1;
	return ladder_nearest(bright_ladder, BRIGHT_LEVELS + 1, raw);
}

#define DOT_R  9
#define DOT_IN 34
static bool g_lowbat, g_lowbat_blink;
static bool g_dot_painted[FB_PAGES];

static bool dot_visible(void)
{
	return g_lowbat && (!g_lowbat_blink || (diatom_port_now_us() / 1000000u) % 2 == 0);
}

static uint32_t *g_bd_px;
static bool      g_bd_repaint;

static inline uint32_t bd_px(int x, int y)
{
	return g_bd_px ? g_bd_px[(size_t)y * g_vinfo.xres + (size_t)x] : g_opaque;
}

static void dot_page(uint8_t *base, diatom_rect dst, bool draw)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const uint32_t red = (224u << ro) | (72u << go) | (72u << bo) | g_opaque;
	const int cx = (int)g_vinfo.xres - DOT_IN, cy = DOT_IN;
	int dy;

	for (dy = -DOT_R; dy <= DOT_R; dy++) {
		const int v = DOT_R * DOT_R - dy * dy, y = cy + dy;
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_fb_stride);
		bool covered = y >= dst.y && y < dst.y + dst.h;
		int dx = 0, x;

		while ((2 * (dx + 1) - 1) * (2 * (dx + 1) - 1) <= 4 * v) dx++;
		for (x = cx - dx; x <= cx + dx; x++) {
			if (draw)
				row[x] = red;
			else if (!covered || x < dst.x || x >= dst.x + dst.w)
				row[x] = bd_px(x, y);
		}
	}
}

void diatom_port_low_battery(bool on, bool blink)
{
	g_lowbat = on;
	g_lowbat_blink = blink;
}

static uint32_t *g_ov_under;
static size_t    g_ov_under_cap;
static bool      g_ov_live;

static int ov_x0(void) { return ((int)g_vinfo.xres - g_cov_w) / 2; }
static int ov_y0(void) { return (int)g_vinfo.yres - g_cov_h - (int)g_vinfo.yres / 24; }

static float cpu_ov_scale(void)
{
	return g_vinfo.yres > 0 && g_vinfo.yres < 768 ? (float)g_vinfo.yres / 768.0f : 1.0f;
}

/* Alpha-weighted bilinear downscale for straight-alpha BGRA notices so rounded
 * edges do not fringe toward transparent black. */
static void scale_bgra_straight(const uint8_t *src, int sw, int sh,
                                uint8_t *dst, int dw, int dh)
{
	int x, y;

	for (y = 0; y < dh; y++) {
		const float fy = ((float)y + 0.5f) * (float)sh / (float)dh - 0.5f;
		const int y0 = fy < 0 ? 0 : (int)fy;
		const int y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
		const float ty = fy < 0 ? 0 : fy - (float)y0;

		for (x = 0; x < dw; x++) {
			const float fx = ((float)x + 0.5f) * (float)sw / (float)dw - 0.5f;
			const int x0 = fx < 0 ? 0 : (int)fx;
			const int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
			const float tx = fx < 0 ? 0 : fx - (float)x0;
			const uint8_t *p00 = src + ((size_t)y0 * (size_t)sw + (size_t)x0) * 4;
			const uint8_t *p10 = src + ((size_t)y0 * (size_t)sw + (size_t)x1) * 4;
			const uint8_t *p01 = src + ((size_t)y1 * (size_t)sw + (size_t)x0) * 4;
			const uint8_t *p11 = src + ((size_t)y1 * (size_t)sw + (size_t)x1) * 4;
			const float w00 = (1.0f - tx) * (1.0f - ty);
			const float w10 = tx * (1.0f - ty);
			const float w01 = (1.0f - tx) * ty;
			const float w11 = tx * ty;
			const float a00 = w00 * p00[3], a10 = w10 * p10[3];
			const float a01 = w01 * p01[3], a11 = w11 * p11[3];
			const float a = a00 + a10 + a01 + a11;
			uint8_t *out = dst + ((size_t)y * (size_t)dw + (size_t)x) * 4;

			if (a <= 0.5f) {
				out[0] = out[1] = out[2] = out[3] = 0;
				continue;
			}
			for (int c = 0; c < 3; c++) {
				const float v = (p00[c] * a00 + p10[c] * a10 +
				                 p01[c] * a01 + p11[c] * a11) / a;
				out[c] = (uint8_t)(v > 255.0f ? 255.0f : v + 0.5f);
			}
			out[3] = (uint8_t)(a > 255.0f ? 255.0f : a + 0.5f);
		}
	}
}

static void cpu_overlay(const uint8_t *bgra, int w, int h, unsigned ms)
{
	const float s = cpu_ov_scale();
	const int ow = (int)roundf((float)w * s);
	const int oh = (int)roundf((float)h * s);
	size_t need;

	if (!bgra || ms == 0 || w <= 0 || h <= 0) {
		g_cov = NULL;
		g_cov_until = 0;
		return;
	}
	if (ow <= 0 || oh <= 0 || ow > (int)g_vinfo.xres || oh > (int)g_vinfo.yres) {
		diatom_port_log(DIATOM_LOG_WARN, "overlay larger than the panel; ignored");
		return;
	}
	need = (size_t)ow * (size_t)oh;
	if (need > g_ov_under_cap) {
		uint32_t *u = realloc(g_ov_under, need * sizeof *u);
		if (u) { g_ov_under = u; g_ov_under_cap = need; }
	}
	if (ow == w && oh == h) {
		g_cov = bgra;
	} else {
		size_t bytes = need * 4;
		if (bytes > g_cov_scaled_cap) {
			uint8_t *buf = realloc(g_cov_scaled, bytes);
			if (!buf) {
				diatom_port_log(DIATOM_LOG_WARN, "overlay buffer out of memory; ignored");
				return;
			}
			g_cov_scaled = buf;
			g_cov_scaled_cap = bytes;
		}
		scale_bgra_straight(bgra, w, h, g_cov_scaled, ow, oh);
		g_cov = g_cov_scaled;
	}
	g_cov_w = ow;
	g_cov_h = oh;
	g_cov_until = diatom_port_now_us() + (uint64_t)ms * 1000ull;
}

static void draw_overlay(uint8_t *base)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const int x0 = ov_x0();
	const int y0 = ov_y0();
	int y, x;

	if (!g_cov || y0 < 0 || x0 < 0) return;

	for (y = 0; y < g_cov_h; y++) {
		uint32_t *row = (uint32_t *)(base + (size_t)(y0 + y) * g_fb_stride);
		const uint8_t *src = g_cov + (size_t)y * (size_t)g_cov_w * 4;
		const uint32_t *under = g_ov_under ? g_ov_under + (size_t)y * (size_t)g_cov_w : NULL;

		for (x = 0; x < g_cov_w; x++) {
			const unsigned a = src[x * 4 + 3];
			uint32_t p;
			unsigned r, g, b;

			if (a == 0) continue;
			p = under ? under[x] : row[x0 + x];
			if (a == 255) {
				r = src[x * 4 + 2];
				g = src[x * 4 + 1];
				b = src[x * 4 + 0];
			} else {
				r = (src[x * 4 + 2] * a + ((p >> ro) & 0xff) * (255 - a) + 127) / 255;
				g = (src[x * 4 + 1] * a + ((p >> go) & 0xff) * (255 - a) + 127) / 255;
				b = (src[x * 4 + 0] * a + ((p >> bo) & 0xff) * (255 - a) + 127) / 255;
			}
			row[x0 + x] = (r << ro) | (g << go) | (b << bo) | g_opaque;
		}
	}
}

static diatom_rect g_ov_painted[FB_PAGES];

static void clear_overlay(uint8_t *base, diatom_rect r, diatom_rect dst)
{
	int y, x;

	for (y = r.y; y < r.y + r.h; y++) {
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_fb_stride);
		bool covered = y >= dst.y && y < dst.y + dst.h;

		for (x = r.x; x < r.x + r.w; x++) {
			if (covered && x >= dst.x && x < dst.x + dst.w) continue;
			row[x] = bd_px(x, y);
		}
	}
}

static void overlay_page(uint8_t *base, int page, diatom_rect dst)
{
	diatom_rect now = { ov_x0(), ov_y0(), g_cov_w, g_cov_h };
	diatom_rect *was = &g_ov_painted[page];

	if (was->w > 0 && (!g_ov_live || memcmp(was, &now, sizeof now) != 0)) {
		clear_overlay(base, *was, dst);
		was->w = 0;
	}
	if (g_ov_live && now.x >= 0 && now.y >= 0) {
		draw_overlay(base);
		*was = now;
	}
}

static uint32_t    g_bar_px[OSDBAR_W * OSDBAR_H];
static uint32_t    g_bar_under[OSDBAR_W * OSDBAR_H];
static int         g_bar_w, g_bar_h;
static int         g_bar_x, g_bar_y;
static bool        g_bar_live;
static diatom_rect g_bar_rect;
static diatom_rect g_bar_painted[FB_PAGES];

static void bar_frame(void)
{
	static osdbar_look drawn;
	static bool drawn_any;
	static int drawn_theme;
	static float drawn_alpha;
	static unsigned colors_seen;
	const float s = g_vinfo.yres > 0 && g_vinfo.yres < 768 ? (float)g_vinfo.yres / 768.0f : 1.0f;
	const uint64_t now = diatom_port_now_us();
	osdbar_look look;
	float alpha, rise;
	diatom_rect r;
	size_t i, n;

	g_bar_live = false;
	hold_tick(now);
	if (!g_osd_on) return;
	if (!osdbar_envelope((uint32_t)((now - g_osd_shown) / 1000),
	                     (uint32_t)((now - g_osd_changed) / 1000), &alpha, &rise)) {
		g_osd_on = false;
		return;
	}
	if (s <= 0) return;
	if (colors_seen != g_osd_colors_gen) {
		osdbar_colors(g_osd_theme, &g_osd_colors);
		colors_seen = g_osd_colors_gen;
		drawn_any = false;
	}
	osd_look_now(&look);
	if (!drawn_any || memcmp(&look, &drawn, sizeof look) ||
	    g_osd_theme != drawn_theme || alpha != drawn_alpha) {
		osdbar_size(s, &g_bar_w, &g_bar_h);
		osdbar_render_look(g_bar_px, g_bar_w, g_bar_h, g_bar_w, s, g_osd_theme, &look,
		                   alpha, true);
		drawn = look;
		drawn_any = true;
		drawn_theme = g_osd_theme;
		drawn_alpha = alpha;
	}
	g_bar_x = ((int)g_vinfo.xres - g_bar_w) / 2;
	g_bar_y = (int)roundf((OSDBAR_Y - rise) * s);
	r.x = g_bar_x > 0 ? g_bar_x : 0;
	r.y = g_bar_y > 0 ? g_bar_y : 0;
	r.w = (g_bar_x + g_bar_w < (int)g_vinfo.xres ? g_bar_x + g_bar_w : (int)g_vinfo.xres) - r.x;
	r.h = (g_bar_y + g_bar_h < (int)g_vinfo.yres ? g_bar_y + g_bar_h : (int)g_vinfo.yres) - r.y;
	if (r.w <= 0 || r.h <= 0) return;
	n = (size_t)r.w * (size_t)r.h;
	for (i = 0; i < n; i++) g_bar_under[i] = bd_px(r.x + (int)(i % (size_t)r.w), r.y + (int)(i / (size_t)r.w));
	g_bar_rect = r;
	g_bar_live = true;
}

static void draw_bar(uint8_t *base, diatom_rect dst)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const diatom_rect r = g_bar_rect;
	int y, x;

	for (y = r.y; y < r.y + r.h; y++) {
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_fb_stride) + r.x;
		const uint32_t *src = g_bar_px + (size_t)(y - g_bar_y) * (size_t)g_bar_w + (r.x - g_bar_x);
		const uint32_t *under = g_bar_under + (size_t)(y - r.y) * (size_t)r.w;
		const bool covered = y >= dst.y && y < dst.y + dst.h;
		const int in0 = covered ? dst.x - r.x : 0;
		const int in1 = covered ? dst.x + dst.w - r.x : 0;

		for (x = 0; x < r.w; x++) {
			const uint32_t p = src[x], u = under[x];
			const unsigned a = p >> 24, k = 255 - a;
			unsigned cr, cg, cb;

			if (a == 0 && x >= in0 && x < in1) continue;
			cr = ((p >> 16) & 0xff) + (((u >> ro) & 0xff) * k + 127) / 255;
			cg = ((p >>  8) & 0xff) + (((u >> go) & 0xff) * k + 127) / 255;
			cb = ( p        & 0xff) + (((u >> bo) & 0xff) * k + 127) / 255;
			if (cr > 255) cr = 255;
			if (cg > 255) cg = 255;
			if (cb > 255) cb = 255;
			row[x] = (cr << ro) | (cg << go) | (cb << bo) | g_opaque;
		}
	}
}

static void bar_page(uint8_t *base, int page, diatom_rect dst)
{
	diatom_rect *was = &g_bar_painted[page];

	if (was->w > 0 && (!g_bar_live || memcmp(was, &g_bar_rect, sizeof g_bar_rect) != 0)) {
		clear_overlay(base, *was, dst);
		was->w = 0;
	}
	if (g_bar_live) {
		draw_bar(base, dst);
		*was = g_bar_rect;
	}
}

/* ---- HUD host ---- */

#define HUD_ZONE_A       "cpu_thermal_zone"
#define HUD_ZONE_B       "gpu_thermal_zone"
#define HUD_BATTERY_FILE "/sys/class/power_supply/axp2202-battery/capacity"
#include "hud_host.h"

static uint32_t    g_hudc_px[1024 * 128];
static diatom_rect g_hudc_rect;
static diatom_rect g_hudc_painted[FB_PAGES];
static char        g_hudc_text[sizeof g_hud_text];
static hud_style   g_hudc_style;
static ds_theme    g_hudc_colors;

static void hud_cpu_update(void)
{
	char text[sizeof g_hud_text];
	hud_style st;
	ds_theme colors;
	bool on;
	int w = 0, h = 0, x = 0, y = 0;

	pthread_mutex_lock(&g_mx);
	on = g_hud_on;
	if (on) {
		memcpy(text, g_hud_text, sizeof text);
		st = g_hud_style;
		colors = g_hud_colors;
	}
	pthread_mutex_unlock(&g_mx);
	if (!on) {
		g_hudc_rect.w = 0;
		g_hudc_text[0] = '\0';
		return;
	}
	if (g_hudc_rect.w > 0 && !strcmp(text, g_hudc_text) &&
	    !memcmp(&st, &g_hudc_style, sizeof st) && !memcmp(&colors, &g_hudc_colors, sizeof colors))
		return;
	memcpy(g_hudc_text, text, sizeof text);
	g_hudc_style = st;
	g_hudc_colors = colors;
	g_hudc_rect.w = 0;
	const float k = g_vinfo.yres < 768 ? (float)g_vinfo.yres / 768.0f : 1.0f;
	hud_size(text, k, &st, &w, &h);
	if (!w || w > 1024 || h > 128 || w > (int)g_vinfo.xres || h > (int)g_vinfo.yres) return;
	hud_render(g_hudc_px, w, h, w, k, text, &st, &colors, false);
	hud_place(&st, k, w, h, (int)g_vinfo.xres, (int)g_vinfo.yres, &x, &y);
	if (x < 0 || y < 0 || x + w > (int)g_vinfo.xres || y + h > (int)g_vinfo.yres) return;
	g_hudc_rect = (diatom_rect){ x, y, w, h };
}

static void hud_page(uint8_t *base, int page, diatom_rect dst)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	diatom_rect *was = &g_hudc_painted[page], r = g_hudc_rect;
	int yy, xx;

	if (was->w > 0 && (r.w == 0 || memcmp(was, &r, sizeof r) != 0)) {
		clear_overlay(base, *was, dst);
		was->w = 0;
	}
	if (r.w == 0) return;
	clear_overlay(base, r, dst);
	for (yy = 0; yy < r.h; yy++) {
		uint32_t *row = (uint32_t *)(base + (size_t)(r.y + yy) * g_fb_stride) + r.x;
		const uint32_t *src = g_hudc_px + (size_t)yy * (size_t)r.w;

		for (xx = 0; xx < r.w; xx++) {
			const uint32_t q = src[xx];
			const unsigned a = q >> 24;
			unsigned cr = (q >> 16) & 0xff, cg = (q >> 8) & 0xff, cb = q & 0xff;

			if (a == 0) continue;
			if (a < 255) {
				const uint32_t p = row[xx];

				cr = (cr * a + ((p >> ro) & 0xff) * (255 - a) + 127) / 255;
				cg = (cg * a + ((p >> go) & 0xff) * (255 - a) + 127) / 255;
				cb = (cb * a + ((p >> bo) & 0xff) * (255 - a) + 127) / 255;
			}
			row[xx] = (cr << ro) | (cg << go) | (cb << bo) | g_opaque;
		}
	}
	*was = r;
}

/* ---- Flip thread & page management ---- */

static uint8_t *page_base(int page)
{
	return g_fb + (size_t)page * g_vinfo.yres * g_fb_stride;
}

static int flip_drain(void)
{
	int front;

	pthread_mutex_lock(&g_flip_mx);
	while (g_flip_running && (g_page_pending >= 0 || g_page_inflight >= 0))
		pthread_cond_wait(&g_flip_idle, &g_flip_mx);
	front = g_page_front;
	pthread_mutex_unlock(&g_flip_mx);
	return front;
}

static int page_take(void)
{
	int page;

	pthread_mutex_lock(&g_flip_mx);
	if (g_pages == 2) {
		while (g_flip_running && (g_page_pending >= 0 || g_page_inflight >= 0))
			pthread_cond_wait(&g_flip_idle, &g_flip_mx);
		page = 1 - g_page_front;
		pthread_mutex_unlock(&g_flip_mx);
		return page;
	}
	for (page = 0; page < g_pages; page++)
		if (page != g_page_front && page != g_page_inflight && page != g_page_pending)
			break;
	if (page == g_pages) {
		note_pending_drop(g_page_pending);
		page = g_page_pending;
		g_page_pending = -1;
	}
	pthread_mutex_unlock(&g_flip_mx);
	return page;
}

static volatile uint64_t g_vbl_at;
static volatile double   g_vbl_period, g_vbl_nominal;

static void vbl_mark(uint64_t at)
{
	static uint64_t prev;

	if (prev && g_vbl_nominal > 0 && at > prev) {
		double d = (double)(at - prev);
		long k = lround(d / g_vbl_nominal);

		if (k >= 1 && k <= 4) {
			double one = d / (double)k;

			if (fabs(one - g_vbl_nominal) < g_vbl_nominal * 0.02)
				g_vbl_period += (one - g_vbl_period) / 32;
		}
	}
	prev = at;
	g_vbl_at = at;
}

/* The clock this board's LCD controller (TCON) divides its dot clock from.
 * fb0's pixclock is the rate the panel's timings ask for (lcd_dclk_freq,
 * 26 MHz), not the rate it gets: the TCON divides its parent clock by a
 * whole number. Read on the RG SP
 * (2026-12-11): tcon_lcd at 288000000 Hz (pll_video0x4, debugfs
 * clk_summary), TCON0_DCLK_REG (0x06511044) 0xF000000B, a divider of 11:
 * 288 MHz / 11 = 26.1818 MHz, and over HT 820 (0x0651104C, 0x333 + 1) by
 * VT 536 (0x06511050, 0x430 / 2), as fb0's timings say, 59.569 Hz. The
 * flip thread measures 59.572 Hz; fb0's 26 MHz gives 59.156, 0.70% slow,
 * and a display lock that took that resampled the sound for a rate the
 * panel does not run at: 0.70% more of it than the speaker played, past
 * rate control's 0.5%, dropped. Neither the clock nor the divider can be
 * read at run time without debugfs or /dev/mem, so the parent's rate is
 * this board's constant and the divider the whole number nearest the asked
 * rate (11 for 26 MHz, the one read back). */
#define RGSP_TCON_PARENT_HZ 288000000.0

/* The panel's refresh rate, Hz, from fb0's timings with the dot clock the
 * TCON really makes; 0 when they are missing or make no sense */
static double panel_refresh_hz(void)
{
	if (g_hdmi_on) {
		port_logf(DIATOM_LOG_INFO, "rgsp: HDMI output refreshes at 60.000 Hz");
		return 60.0;
	}
	const struct fb_var_screeninfo *v = &g_vinfo;
	double htotal = (double)v->xres + v->left_margin + v->right_margin + v->hsync_len;
	double vtotal = (double)v->yres + v->upper_margin + v->lower_margin + v->vsync_len;
	double asked, div, hz;

	if (!v->pixclock || !v->left_margin || !v->upper_margin) return 0;
	asked = 1e12 / (double)v->pixclock;
	div = round(RGSP_TCON_PARENT_HZ / asked);
	if (div < 1) return 0;
	hz = RGSP_TCON_PARENT_HZ / div / (htotal * vtotal);
	port_logf(DIATOM_LOG_INFO, "rgsp: the panel refreshes at %.3f Hz (%.0f Hz / %.0f over %.0fx%.0f; "
	          "fb0's timings ask %.0f Hz, %.3f Hz)", hz, RGSP_TCON_PARENT_HZ, div, htotal, vtotal,
	          asked, asked / (htotal * vtotal));
	return hz >= 30 && hz <= 120 ? hz : 0;
}

bool diatom_port_vblank(uint64_t *at_us, double *period_us)
{
	uint64_t at = g_vbl_at;

	if (!at || g_vbl_period <= 0) return false;
	*at_us = at;
	*period_us = g_vbl_period;
	return true;
}

/* The pans of a session (flip_worker) and the refreshes between one and
 * the next, 0 (the same refresh: one of them never shown) to 4 or more, for
 * the session's end line (diatom_port_present_stop): a steady 60 is all
 * ones, a 30 all twos, and a mix of ones and twos is uneven pictures.
 * Missed refreshes for flipwatch (diatom_port_refreshes_missed) come from
 * pan_us > 1.25 refreshes and draw_us > 1 refresh (not pending overwrites). */

/* Under g_flip_mx: time from frame submit to draw completion (CPU blit or
 * GPU upload+shader+fence). A draw that alone exceeds a full refresh
 * missed its refresh boundary. */
static void note_draw_done(int pg)
{
	uint64_t sub, now, d;
	double per;

	if (pg < 0 || pg >= FB_PAGES) return;
	sub = g_page_submit_us[pg];
	if (!sub) return;
	now = diatom_port_now_us();
	d = now > sub ? now - sub : 0;
	g_draw_us_sum += d;
	if (d > g_draw_us_max) g_draw_us_max = d;
	g_draw_n++;
	per = g_vbl_period > 0 ? g_vbl_period : g_vbl_nominal;
	if (per > 0 && (double)d > per)
		__atomic_add_fetch(&g_refreshes_missed, 1, __ATOMIC_RELAXED);
}

/* Under g_flip_mx */
static void pan_count(uint64_t at, uint64_t asked, uint64_t submit_us)
{
	double per = g_vbl_period > 0 ? g_vbl_period : g_vbl_nominal;
	uint64_t pan_us = at > asked ? at - asked : 0;

	g_pan_us_sum += pan_us;
	if (pan_us > g_pan_us_max) g_pan_us_max = pan_us;
	if (g_pans && g_pan_prev && per > 0 && at > g_pan_prev) {
		long k = lround((double)(at - g_pan_prev) / per);
		g_pan_gap[k < 0 ? 0 : k > 4 ? 4 : k]++;
	}
	/* A pan itself waiting more than 1.25 refreshes after ioctl entry
	 * missed the refresh it was queued for (same test as pixel2.c). */
	if (submit_us && per > 0 && (double)pan_us > per * 1.25)
		__atomic_add_fetch(&g_refreshes_missed, 1, __ATOMIC_RELAXED);
	g_pan_prev = at;
	g_pans++;
}

static void *flip_worker(void *arg)
{
	struct fb_var_screeninfo v = g_vinfo;

	pthread_mutex_lock(&g_flip_mx);
	while (!g_flip_stop) {
		int page;
		uint64_t at = 0, asked, submit_us;

		if (g_page_pending < 0) {
			pthread_cond_wait(&g_flip_cv, &g_flip_mx);
			continue;
		}
		page = g_page_pending;
		submit_us = g_page_submit_us[page];
		g_page_submit_us[page] = 0;
		g_page_pending  = -1;
		g_page_inflight = page;
		pthread_mutex_unlock(&g_flip_mx);

		v.yoffset  = (uint32_t)page * v.yres;
		v.activate = FB_ACTIVATE_VBL;
		asked = diatom_port_now_us();
		if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v) != 0)
			diatom_port_log(DIATOM_LOG_WARN, "pan failed in flip thread");
		else {
			at = diatom_port_now_us();
			vbl_mark(at);
		}

		pthread_mutex_lock(&g_flip_mx);
		if (at) pan_count(at, asked, submit_us);
		g_page_front    = page;
		g_page_inflight = -1;
		pthread_cond_broadcast(&g_flip_idle);
	}
	pthread_mutex_unlock(&g_flip_mx);
	return arg;
}

static void clear_pages(void)
{
	uint32_t *p = (uint32_t *)g_fb;
	size_t n = g_fb_size / sizeof *p, i;
	int pg, y;

	for (i = 0; i < n; i++) p[i] = g_opaque;
	if (!g_bd_px) return;
	for (pg = 0; pg < g_pages; pg++)
		for (y = 0; y < (int)g_vinfo.yres; y++)
			memcpy(page_base(pg) + (size_t)y * g_fb_stride,
			       g_bd_px + (size_t)y * g_vinfo.xres, (size_t)g_vinfo.xres * sizeof *p);
}

/* The launcher draws into the same pages through its Mali surface, whose
 * swap chain has as many buffers as fb0's pannable height had pages when
 * the surface was made: Diatom starts first at boot and asks for three
 * (diatom_port_init), so the launcher rotates through all three, 0, 480
 * and 960 measured (2026-12-11), and no page is the launcher's never.
 * What a swap chain does not draw into is its front, the buffer it last
 * showed, until its next swap. So the page on glass at a session's first
 * frame is noted, the first frame is drawn on another, and the stop parks
 * on it again: the launcher's next frame goes into one of its others, as it
 * would have, whatever its count of buffers. */
static void host_page_take(void)
{
	struct fb_var_screeninfo v;

	if (g_host_page >= 0 || g_fb_fd < 0 || g_pages < 2) return;
	if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &v) != 0 || v.yoffset % g_vinfo.yres ||
	    v.yoffset / g_vinfo.yres >= (uint32_t)g_pages) {
		port_logf(DIATOM_LOG_WARN, "rgsp: the launcher's page unknown (yoffset %u); parking on the top one",
		          v.yoffset);
		g_host_page = g_pages - 1;
		return;
	}
	g_host_page = (int)(v.yoffset / g_vinfo.yres);
	pthread_mutex_lock(&g_flip_mx);
	g_page_front = g_host_page;
	pthread_mutex_unlock(&g_flip_mx);
}

static void park(diatom_park park_mode, int front)
{
	int pg;
	struct fb_var_screeninfo v;

	if (g_pages < 2 || g_fb_fd < 0) return;
	pg = g_host_page >= 0 ? g_host_page : g_pages - 1;

	if (park_mode == DIATOM_PARK_BLANK) {
		uint32_t *q = (uint32_t *)page_base(pg);
		size_t n = (size_t)g_vinfo.yres * g_fb_stride / sizeof *q, i;

		for (i = 0; i < n; i++) q[i] = g_opaque;
	} else {
		if (front == pg) return;
		memcpy(page_base(pg), page_base(front),
		       (size_t)g_vinfo.yres * g_fb_stride);
	}

	v = g_vinfo;
	v.yoffset  = (uint32_t)pg * v.yres;
	v.activate = FB_ACTIVATE_VBL;
	if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v) != 0) return;
	pthread_mutex_lock(&g_flip_mx);
	g_page_front = pg;
	pthread_mutex_unlock(&g_flip_mx);
}

static void cpu_present_stop(diatom_park park_mode)
{
	int front;
	bool was_presenting;

	if (!g_fb) return;
	front = flip_drain();
	was_presenting = g_presented;
	g_presented = false;
	if (!was_presenting) return;
	park(park_mode, front);
}

/* ---- the GPU path ----
 *
 * A core that draws with the GPU (SET_HW_RENDER: flycast2021's Dreamcast,
 * the N64's, the PSP's, the Saturn's) draws here, and only such a core: every
 * other frame stays the CPU's blit below, as before. The Brick's GPU path
 * (port/brick.c), whose display is this one's: the Allwinner disp2 engine on
 * fb0, the launcher's EGL window surface on the same pages, kept while a game
 * runs. So no window surface here either. The fb driver gives its memory as a
 * dma-buf (FBIOGET_DMABUF, Allwinner's dev_fb.c), EGL makes an image of each
 * page (EGL_EXT_image_dma_buf_import), and the presenting thread draws into
 * the page's framebuffer object on a context with no surface
 * (EGL_KHR_surfaceless_context), waits for the GPU on a fence and hands the
 * page to the flip thread, as the CPU path does after its blit. The Mali-G31's
 * EGL names all four extensions, and the fences' (EGL_KHR_fence_sync,
 * EGL_KHR_wait_sync).
 *
 * The drawing is the Pixel 2's and the Brick's (port/gles_state.h,
 * gles_draw.h, gles_objects.h, gles_present.h, gles_gpu.h). DIATOM_PRESENT=cpu
 * never starts it; DIATOM_PRESENT=gpu draws every frame with it, to time the
 * two paths on the same game. */

/* Allwinner's fb driver's own command (drivers/video/fbdev/sunxi/disp2/disp/
 * dev_fb.c): the whole of fb0's memory as one dma-buf */
struct rgsp_fb_dmabuf { int fd; uint32_t flags; };
#define RGSP_FBIOGET_DMABUF _IOR('F', 0x21, struct rgsp_fb_dmabuf)

/* DRM's four-character codes, written out: no libdrm here */
#define RGSP_FOURCC(a, b, c, d) \
	((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

static bool        g_gl_all;            /* every frame by the GPU */
static bool        g_gl_last;           /* the last frame presented was the GPU's */
static int         g_dmabuf_fd = -1;
static EGLImageKHR g_page_img[FB_PAGES];
static GLuint      g_page_tex[FB_PAGES], g_page_fb[FB_PAGES];
static int         g_gl_page = -1;      /* the page the thread draws into; its own */
static PFNEGLCREATEIMAGEKHRPROC            p_create_image;
static PFNEGLDESTROYIMAGEKHRPROC           p_destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC p_image_target;

/* port/gles_present.h's, which the drawing needs first */
static float ov_scale(void);

/* A page's first row in memory is the panel's top: the dma-buf import makes
 * that byte the image's first texel, and GL draws a texture's first row at
 * y 0. So the drawing's y goes the other way here, as on the Brick (its issue
 * #419: without it every GPU frame reached the panel upside down). */
#define PRESENT_TOP_DOWN

#include "gles_draw.h"

/* Whether this EGL names an extension in its string */
static bool egl_has(const char *name)
{
	const char *ext = eglQueryString(g_egl_display, EGL_EXTENSIONS);
	size_t n = strlen(name);

	while (ext && (ext = strstr(ext, name))) {
		if (ext[n] == ' ' || ext[n] == '\0') return true;
		ext += n;
	}
	return false;
}

/* fb0's pixel layout as a DRM code */
static uint32_t page_fourcc(void)
{
	bool alpha = g_vinfo.transp.length > 0;

	if (g_vinfo.red.offset == 16 && g_vinfo.blue.offset == 0)
		return alpha ? RGSP_FOURCC('A', 'R', '2', '4') : RGSP_FOURCC('X', 'R', '2', '4');
	if (g_vinfo.red.offset == 0 && g_vinfo.blue.offset == 16)
		return alpha ? RGSP_FOURCC('A', 'B', '2', '4') : RGSP_FOURCC('X', 'B', '2', '4');
	return 0;
}

/* The pages as images, textures and framebuffer objects; false, logged, at
 * the first that fails */
static bool pages_start(void)
{
	struct rgsp_fb_dmabuf exp = { -1, 0 };
	uint32_t fourcc = page_fourcc();
	int i;

	if (!fourcc) {
		port_logf(DIATOM_LOG_WARN, "rgsp: GPU path off: fb0's layout (red at %u, blue at %u) "
		          "has no DRM code here", g_vinfo.red.offset, g_vinfo.blue.offset);
		return false;
	}
	if (ioctl(g_fb_fd, RGSP_FBIOGET_DMABUF, &exp) != 0 || exp.fd < 0) {
		port_logf(DIATOM_LOG_WARN, "rgsp: GPU path off: fb0 gave no dma-buf (%s)", strerror(errno));
		return false;
	}
	g_dmabuf_fd = exp.fd;
	glGenTextures(FB_PAGES, g_page_tex);
	glGenFramebuffers(FB_PAGES, g_page_fb);
	for (i = 0; i < g_pages; i++) {
		const EGLint attrs[] = {
			EGL_WIDTH, (EGLint)g_vinfo.xres,
			EGL_HEIGHT, (EGLint)g_vinfo.yres,
			EGL_LINUX_DRM_FOURCC_EXT, (EGLint)fourcc,
			EGL_DMA_BUF_PLANE0_FD_EXT, g_dmabuf_fd,
			EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)((size_t)i * g_vinfo.yres * g_fb_stride),
			EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)g_fb_stride,
			EGL_NONE
		};

		g_page_img[i] = p_create_image(g_egl_display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT,
		                               (EGLClientBuffer)NULL, attrs);
		if (g_page_img[i] == EGL_NO_IMAGE_KHR) {
			port_logf(DIATOM_LOG_WARN, "rgsp: GPU path off: page %d as an image (0x%x)",
			          i, eglGetError());
			return false;
		}
		glBindTexture(GL_TEXTURE_2D, g_page_tex[i]);
		p_image_target(GL_TEXTURE_2D, (GLeglImageOES)g_page_img[i]);
		glBindFramebuffer(GL_FRAMEBUFFER, g_page_fb[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_page_tex[i], 0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			port_logf(DIATOM_LOG_WARN, "rgsp: GPU path off: page %d cannot be drawn into", i);
			return false;
		}
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, 0);
	return true;
}

/* On the presenting thread: EGL with no surface, the pages, and the GL
 * objects the drawing needs (port/gles_objects.h) */
static bool gl_start(void)
{
	static const EGLint config_attribs[] = {
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
		EGL_NONE
	};
	static const EGLint context_attribs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
	EGLint n = 0;

	g_egl_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (g_egl_display == EGL_NO_DISPLAY || !eglInitialize(g_egl_display, NULL, NULL)) {
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: GPU path off: no EGL display");
		g_egl_display = EGL_NO_DISPLAY;
		return false;
	}
	port_logf(DIATOM_LOG_INFO, "rgsp: EGL %s, %s", eglQueryString(g_egl_display, EGL_VENDOR),
	          eglQueryString(g_egl_display, EGL_VERSION));
	if (!egl_has("EGL_EXT_image_dma_buf_import") || !egl_has("EGL_KHR_surfaceless_context") ||
	    !egl_has("EGL_KHR_image_base")) {
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: GPU path off: EGL lacks dma-buf images or "
		                "surfaceless contexts");
		return false;
	}
	eglBindAPI(EGL_OPENGL_ES_API);
	if (!eglChooseConfig(g_egl_display, config_attribs, &g_egl_config, 1, &n) || n < 1) {
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: GPU path off: no OpenGL ES 3 config");
		return false;
	}
	g_egl_context = eglCreateContext(g_egl_display, g_egl_config, EGL_NO_CONTEXT, context_attribs);
	g_egl_surface = EGL_NO_SURFACE;
	if (g_egl_context == EGL_NO_CONTEXT ||
	    !eglMakeCurrent(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, g_egl_context)) {
		port_logf(DIATOM_LOG_WARN, "rgsp: GPU path off: no OpenGL ES 3 context (0x%x)", eglGetError());
		return false;
	}
	port_logf(DIATOM_LOG_INFO, "rgsp: GL %s, %s", (const char *)glGetString(GL_RENDERER),
	          (const char *)glGetString(GL_VERSION));
	p_create_image  = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	p_destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
	p_image_target  = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
	if (!p_create_image || !p_destroy_image || !p_image_target || !sync_procs()) {
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: GPU path off: no image or fence calls");
		return false;
	}
	g_panel_w = g_surface_w = (int)g_vinfo.xres;
	g_panel_h = g_surface_h = (int)g_vinfo.yres;
	g_turned = false;
	if (!pages_start()) return false;
#include "gles_objects.h"
	diatom_port_log(DIATOM_LOG_INFO, "rgsp: GPU path ready, drawing into fb0's pages");
	return true;
}

static void gl_stop(void)
{
	int i;

	if (g_egl_display == EGL_NO_DISPLAY) return;
	if (g_egl_context != EGL_NO_CONTEXT) {
		glDeleteFramebuffers(FB_PAGES, g_page_fb);
		glDeleteTextures(FB_PAGES, g_page_tex);
	}
	for (i = 0; i < FB_PAGES; i++)
		if (g_page_img[i] != EGL_NO_IMAGE_KHR && p_destroy_image) {
			p_destroy_image(g_egl_display, g_page_img[i]);
			g_page_img[i] = EGL_NO_IMAGE_KHR;
		}
	if (g_dmabuf_fd >= 0) { close(g_dmabuf_fd); g_dmabuf_fd = -1; }
	eglMakeCurrent(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (g_egl_context != EGL_NO_CONTEXT) eglDestroyContext(g_egl_display, g_egl_context);
	g_egl_context = EGL_NO_CONTEXT;
	eglTerminate(g_egl_display);
	g_egl_display = EGL_NO_DISPLAY;
}

/* PRESENT_TARGET: the next frame into a free page's framebuffer object */
static void gl_target(void)
{
	/* A GPU session's frames come here, not through diatom_port_present */
	host_page_take();
	g_gl_page = page_take();
	g_page_submit_us[g_gl_page] = (g_inflight >= 0 && !g_frames[g_inflight].plain)
	                            ? g_frames[g_inflight].submit_us : 0;
	glBindFramebuffer(GL_FRAMEBUFFER, g_page_fb[g_gl_page]);
	glViewport(0, 0, g_panel_w, g_panel_h);
}

/* PRESENT_SWAP: every pixel's alpha opaque (the display engine shows a pixel
 * by its alpha byte, see g_opaque), then the GPU done before the page goes
 * to the flip thread, as the display reads memory, not the GPU */
static void gl_drawn(void)
{
	EGLSyncKHR s;

	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	s = p_create_sync(g_egl_display, EGL_SYNC_FENCE_KHR, NULL);
	if (s != EGL_NO_SYNC_KHR) {
		glFlush();
		wait_sync(s);
	} else {
		glFinish();
	}
}

/* The drawn page to the flip thread, latest wins */
static void show_frame(void)
{
	if (g_gl_page < 0) return;
	pthread_mutex_lock(&g_flip_mx);
	note_draw_done(g_gl_page);
	if (g_page_pending >= 0) note_pending_drop(g_page_pending);
	g_page_pending = g_gl_page;
	pthread_cond_signal(&g_flip_cv);
	pthread_mutex_unlock(&g_flip_mx);
	g_gl_page = -1;
}

/* At a stop, after the shared code drew black for BLANK: the last page parked
 * on the launcher's front (host_page_take, park) */
static void give_display(void)
{
	park(DIATOM_PARK_KEEP, flip_drain());
}

#define PRESENT_TARGET() gl_target()
#define PRESENT_SWAP()   gl_drawn()
#define PORT_FN(n)       gl_##n

/* port/gles_gpu.h's diatom_port_gpu_begin as gl_gpu_begin, so this file's
 * own can start the GPU path first, and its diatom_port_gpu_proc as
 * gl_gpu_proc, so this file's own can look further (both below) */
#define diatom_port_gpu_begin gl_gpu_begin
#define diatom_port_gpu_proc  gl_gpu_proc
bool gl_gpu_begin(const diatom_gpu_spec *spec);
void *gl_gpu_proc(const char *name);
#include "gles_present.h"
#undef diatom_port_gpu_begin
#undef diatom_port_gpu_proc

/* The presenting thread started at the first core that needs it, not at
 * Diatom's start: its EGL and its programs cost nothing to a boot or to the
 * games the CPU draws */
static bool gl_ensure(void)
{
	if (g_thread_running) return true;
	if (!g_gl_possible || g_gl_failed) return false;
	{
		pthread_condattr_t ca;

		pthread_condattr_init(&ca);
		pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
		pthread_cond_destroy(&g_idle);
		pthread_cond_init(&g_idle, &ca);
		pthread_condattr_destroy(&ca);
	}
	g_thread_ready = 0;
	g_thread_stop = false;
	if (pthread_create(&g_thread, NULL, present_thread, NULL) != 0) {
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: GPU path off: no presenting thread");
		g_gl_failed = true;
		return false;
	}
	pthread_mutex_lock(&g_mx);
	while (g_thread_ready == 0) pthread_cond_wait(&g_idle, &g_mx);
	pthread_mutex_unlock(&g_mx);
	if (g_thread_ready < 0) {
		pthread_join(g_thread, NULL);
		g_gl_failed = true;
		return false;
	}
	g_thread_running = true;
	return true;
}

/* A pixel frame wanted from the GPU: whenever a shader filter or multi-plane
 * layout (DS two-screen) is active, or when DIATOM_PRESENT=gpu. */
static bool gl_wanted(diatom_filter filter)
{
	return (g_gl_all || g_nplanes > 0 ||
	        (filter != DIATOM_FILTER_NEAREST && filter != DIATOM_FILTER_SHARP)) &&
	       gl_ensure();
}

/* A core that draws with the GPU: the GPU path first */
bool diatom_port_gpu_begin(const diatom_gpu_spec *spec)
{
	if (!gl_ensure()) {
		diatom_port_log(DIATOM_LOG_ERROR, "rgsp: no GPU for the core (the GPU path is off)");
		return false;
	}
	return gl_gpu_begin(spec);
}

/* A core's GL or EGL call by name: EGL's answer first, then the libraries'
 * own symbols, as on the Brick: a core's GL loader asks for core calls by
 * name too. On this device both names are libmali's. */
void *diatom_port_gpu_proc(const char *name)
{
	static void *gles, *egl;
	void *f = gl_gpu_proc(name);

	if (f || !name) return f;
	if (!gles) gles = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_GLOBAL);
	if (gles && (f = dlsym(gles, name))) return f;
	if (!egl) egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
	return egl ? dlsym(egl, name) : NULL;
}

/* Whether the last frame on the panel was the GPU's: a pixel frame drawn by
 * it, or a GPU core's (present_gpu, counted in g_gpu_seq), since the CPU's
 * last */
static unsigned g_gpu_seq_seen;
static bool gl_drew_last(void)
{
	return g_gl_last || g_gpu_seq != g_gpu_seq_seen;
}

/* Whether the GPU path may start, with why not in the log */
static void gl_init(void)
{
	const char *want = getenv("DIATOM_PRESENT");

	if (want && !strcmp(want, "cpu")) {
		diatom_port_log(DIATOM_LOG_INFO, "rgsp: GPU path off (DIATOM_PRESENT=cpu)");
		return;
	}
	if (g_pan_broken || !g_flip_running || g_pages < 2) {
		diatom_port_log(DIATOM_LOG_INFO, "rgsp: GPU path off: no flip thread or fewer than two pages");
		return;
	}
	g_gl_possible = true;
	g_gl_all = want && !strcmp(want, "gpu");
	if (g_gl_all) diatom_port_log(DIATOM_LOG_INFO, "rgsp: every frame by the GPU (DIATOM_PRESENT=gpu)");
}

static void gl_quit(void)
{
	if (!g_thread_running) return;
	drain();
	pthread_mutex_lock(&g_mx);
	g_thread_stop = true;
	pthread_cond_signal(&g_cv);
	pthread_mutex_unlock(&g_mx);
	pthread_join(g_thread, NULL);
	g_thread_running = false;
}

/* The planes and the strength are held for both paths: the CPU path reads
 * g_planes in present, the GPU path copies both into each frame */
void diatom_port_planes(const diatom_plane *planes, int n) { gl_planes(planes, n); }
void diatom_port_strength(int percent) { gl_strength(percent); }

/* A stop by the path that drew the last frame */
static void cpu_present_stop(diatom_park park_mode);
/* The CPU's clock and the heat's hold on it over a session, once a second
 * from the host's thread (diatom_port_present), said at its end: the clock
 * the CPU ran at on average, the lowest cap the thermal governor put on it
 * (scaling_max_freq), the highest step of each cooling device (CPU, GPU)
 * and the hottest the CPU's zone was */
static struct {
	uint64_t      next_us;
	unsigned long n, khz_sum, cap_min_khz;
	int           cool_max[2], temp_max;
} g_heat;

static const char *const g_heat_paths[5] = {
	"/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq",
	"/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq",
	"/sys/class/thermal/cooling_device0/cur_state",
	"/sys/class/thermal/cooling_device1/cur_state",
	"/sys/class/thermal/thermal_zone0/temp",
};
static int g_heat_fds[5] = { -1, -1, -1, -1, -1 };
static bool g_heat_opened;

static long sysfs_fd_long(int idx)
{
	char b[32];
	ssize_t n;

	if (g_heat_fds[idx] < 0) return -1;
	n = pread(g_heat_fds[idx], b, sizeof b - 1, 0);
	if (n <= 0) return -1;
	b[n] = '\0';
	return strtol(b, NULL, 10);
}

static void heat_fds_close(void)
{
	for (int i = 0; i < 5; i++) {
		if (g_heat_fds[i] >= 0) {
			close(g_heat_fds[i]);
			g_heat_fds[i] = -1;
		}
	}
	g_heat_opened = false;
}

static void heat_sample(void)
{
	uint64_t now = diatom_port_now_us();
	long khz, cap, c0, c1, t;

	if (now < g_heat.next_us) return;
	g_heat.next_us = now + 1000000;
	if (!g_heat_opened) {
		g_heat_opened = true;
		for (int i = 0; i < 5; i++)
			g_heat_fds[i] = open(g_heat_paths[i], O_RDONLY | O_CLOEXEC);
	}
	khz = sysfs_fd_long(0);
	cap = sysfs_fd_long(1);
	c0  = sysfs_fd_long(2);
	c1  = sysfs_fd_long(3);
	t   = sysfs_fd_long(4);
	if (khz < 0 || cap < 0) return;
	if (!g_heat.n || (unsigned long)cap < g_heat.cap_min_khz) g_heat.cap_min_khz = (unsigned long)cap;
	if (!g_heat.n) g_heat.cool_max[0] = g_heat.cool_max[1] = g_heat.temp_max = -1;
	g_heat.khz_sum += (unsigned long)khz;
	if (c0 > g_heat.cool_max[0]) g_heat.cool_max[0] = (int)c0;
	if (c1 > g_heat.cool_max[1]) g_heat.cool_max[1] = (int)c1;
	if (t > g_heat.temp_max) g_heat.temp_max = (int)t;
	g_heat.n++;
}

static void heat_line(void)
{
	if (g_heat.n)
		port_logf(DIATOM_LOG_INFO,
		          "rgsp: CPU over %lu s: %lu MHz on average, capped at %lu MHz at the lowest; "
		          "cooling steps CPU %d, GPU %d at the most; %.1f C at the hottest",
		          g_heat.n, g_heat.khz_sum / g_heat.n / 1000, g_heat.cap_min_khz / 1000,
		          g_heat.cool_max[0], g_heat.cool_max[1], g_heat.temp_max / 1000.0);
	memset(&g_heat, 0, sizeof g_heat);
}

/* A GPU session's frames from the core to the panel, said once at its end:
 * where pictures are lost (replaced before drawn, two pans in one refresh)
 * and where each side waited (gles_state.h's gpu_frame_stats) */
static void gpu_session_line(void)
{
	unsigned missed_now = __atomic_load_n(&g_refreshes_missed, __ATOMIC_RELAXED);
	unsigned missed_ses = missed_now - g_missed_session0;

	g_missed_session0 = missed_now;
	pthread_mutex_lock(&g_mx);
	if (g_gstat.core) {
		pthread_mutex_lock(&g_flip_mx);
		port_logf(DIATOM_LOG_INFO,
		          "rgsp: GPU frames: core %lu, drawn %lu, replaced unseen %lu, pans %lu "
		          "(refreshes between: 0:%lu 1:%lu 2:%lu 3:%lu 4+:%lu), dropped %lu, missed %u; "
		          "the core waited %.1f s for its turn and %.1f s for the GPU, the drawing "
		          "thread %.1f s for the core's frame",
		          g_gstat.core, g_gstat.drawn, g_gstat.replaced, g_pans,
		          g_pan_gap[0], g_pan_gap[1], g_pan_gap[2], g_pan_gap[3], g_pan_gap[4],
		          g_pan_dropped, missed_ses,
		          g_gstat.turn_us / 1e6, g_gstat.throttle_us / 1e6, g_gstat.ready_us / 1e6);
		pthread_mutex_unlock(&g_flip_mx);
	} else {
		pthread_mutex_lock(&g_flip_mx);
		if (g_pans || g_pan_dropped || missed_ses)
			port_logf(DIATOM_LOG_INFO,
			          "rgsp: pans %lu (refreshes between: 0:%lu 1:%lu 2:%lu 3:%lu 4+:%lu), "
			          "dropped %lu, missed %u; draw %.2f/%.2f ms, pan %.2f/%.2f ms (avg/max)",
			          g_pans, g_pan_gap[0], g_pan_gap[1], g_pan_gap[2], g_pan_gap[3],
			          g_pan_gap[4], g_pan_dropped, missed_ses,
			          g_draw_n ? (double)g_draw_us_sum / g_draw_n / 1000.0 : 0.0,
			          g_draw_us_max / 1000.0,
			          g_pans ? (double)g_pan_us_sum / g_pans / 1000.0 : 0.0,
			          g_pan_us_max / 1000.0);
		pthread_mutex_unlock(&g_flip_mx);
	}
	memset(&g_gstat, 0, sizeof g_gstat);
	pthread_mutex_unlock(&g_mx);
	pthread_mutex_lock(&g_flip_mx);
	g_pans = 0;
	g_pan_dropped = 0;
	g_pan_prev = 0;
	g_draw_us_sum = g_draw_us_max = 0;
	g_draw_n = 0;
	g_pan_us_sum = g_pan_us_max = 0;
	memset(g_pan_gap, 0, sizeof g_pan_gap);
	pthread_mutex_unlock(&g_flip_mx);
}

void diatom_port_present_stop(diatom_park park_mode)
{
	if (g_thread_running && gl_drew_last()) gl_present_stop(park_mode);
	else                                    cpu_present_stop(park_mode);
	gpu_session_line();
	heat_line();
	g_host_page = -1;
}

/* The notice to both: the CPU path keeps the picture under it, the GPU path
 * uploads it */
void diatom_port_overlay(const uint8_t *bgra, int w, int h, unsigned ms)
{
	cpu_overlay(bgra, w, h, ms);
	gl_overlay(bgra, w, h, ms);
}

/* The Border to both: the CPU path keeps it at the panel's size and paints
 * the pages with it at its next frame, the GPU path keeps it for its thread,
 * which uploads it, started or later (gles_objects.h) */
static void cpu_border(const uint8_t *bgra, int w, int h);
void diatom_port_border(const uint8_t *bgra, int w, int h)
{
	cpu_border(bgra, w, h);
	gl_border(bgra, w, h);
}

/* A capture of the last frame by the path that drew it: the GPU's draws it
 * again on its thread (port/gles_present.h's capture_front) */
static bool cpu_capture(const char *path);
bool diatom_port_capture(const char *path)
{
	bool ok;

	if (!g_thread_running || !gl_drew_last() || !path) return cpu_capture(path);
	drain();
	pthread_mutex_lock(&g_mx);
	g_capture_path = path;
	pthread_cond_signal(&g_cv);
	while (g_capture_path) pthread_cond_wait(&g_idle, &g_mx);
	ok = g_capture_ok;
	pthread_mutex_unlock(&g_mx);
	return ok;
}

/* ---- CPU scaling & blit ---- */

static diatom_tap *build_map(int src, int dst, diatom_filter filter)
{
	diatom_tap *m;
	double scale;
	int i;

	if (src <= 0 || dst <= 0) return NULL;
	m = malloc((size_t)dst * sizeof *m);
	if (!m) return NULL;
	scale = (double)dst / (double)src;

	for (i = 0; i < dst; i++) {
		double c  = ((double)i + 0.5) / scale - 0.5;
		int    p  = (int)floor(c);
		double fr = c - (double)p;

		if (filter >= DIATOM_FILTER_SHIMMERLESS) {
			int l = (int)floor((double)i / scale);
			int r = (int)floor((double)(i + 1) / scale);

			p  = r > l ? r - 1 : l;
			fr = r > l ? 1.0 - (scale * (double)r - (double)i) : 0.0;
			if (fr < 0.0) fr = 0.0;
			if (fr > 1.0) fr = 1.0;
			if (p >= src - 1) { p = src - 1; fr = 0.0; }
			if (p < 0) p = 0;
			m[i].idx = p;
			m[i].w   = (int)(fr * 256.0 + 0.5);
			continue;
		}

		fr = (fr - 0.5) * scale + 0.5;
		if (fr < 0.0) fr = 0.0;
		if (fr > 1.0) fr = 1.0;
		if (p < 0)        { p = 0;       fr = 0.0; }
		if (p >= src - 1) { p = src - 1; fr = 0.0; }

		if (filter == DIATOM_FILTER_NEAREST) {
			if (fr >= 0.5 && p + 1 < src) p++;
			fr = 0.0;
		}

		m[i].idx = p;
		m[i].w   = (int)(fr * 256.0 + 0.5);
		if (m[i].w > 256) m[i].w = 256;
	}

	for (i = 0; i < dst; i++)
		if (m[i].w != 0 && m[i].w != 256) return m;
	for (i = 0; i < dst; i++)
		if (m[i].w == 256) { m[i].idx++; m[i].w = 0; }
	return m;
}

static bool ensure_maps(int src_w, int src_h, diatom_rect dst, diatom_filter filter)
{
	if (g_map_valid && src_w == g_map_src_w && src_h == g_map_src_h &&
	    filter == g_map_filter && !memcmp(&dst, &g_map_dst, sizeof dst))
		return true;

	free(g_colmap);
	free(g_rowmap);
	g_colmap = build_map(src_w, dst.w, filter);
	g_rowmap = build_map(src_h, dst.h, filter);
	g_map_valid = g_colmap && g_rowmap;
	if (!g_map_valid) return false;

	g_map_src_w  = src_w;
	g_map_src_h  = src_h;
	g_map_dst    = dst;
	g_map_filter = filter;
	return true;
}

#define ROWCACHE_MAX 2048
static uint32_t g_rc[2][ROWCACHE_MAX];
static int      g_rc_row[2] = { -1, -1 };

static const uint32_t *cache_row(const void *src, size_t pitch, diatom_pixfmt fmt,
                                 int row, int src_w)
{
	const unsigned ro = g_vinfo.red.offset;
	const unsigned go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const uint32_t opaque = g_opaque;
	uint32_t *dst;
	int slot, x;

	if (g_rc_row[0] == row) return g_rc[0];
	if (g_rc_row[1] == row) return g_rc[1];

	slot = (g_rc_row[0] <= g_rc_row[1]) ? 0 : 1;
	dst  = g_rc[slot];

	if (fmt == DIATOM_PIX_RGB565) {
		const uint16_t *in = (const uint16_t *)((const uint8_t *)src + (size_t)row * pitch);
		for (x = 0; x < src_w; x++) {
			const uint16_t c = in[x];
			const uint32_t r = (c >> 11) & 0x1f, g = (c >> 5) & 0x3f, b = c & 0x1f;
			dst[x] = opaque
			       | (((r << 3) | (r >> 2)) << ro)
			       | (((g << 2) | (g >> 4)) << go)
			       | (((b << 3) | (b >> 2)) << bo);
		}
	} else {
		const uint32_t *in = (const uint32_t *)((const uint8_t *)src + (size_t)row * pitch);
		for (x = 0; x < src_w; x++) {
			const uint32_t c = in[x];
			dst[x] = opaque
			       | (((c >> 16) & 0xff) << ro)
			       | (((c >>  8) & 0xff) << go)
			       | (( c        & 0xff) << bo);
		}
	}
	g_rc_row[slot] = row;
	return dst;
}

static inline diatom_rgb unpack(uint32_t p)
{
	diatom_rgb v;
	v.r = (int)((p >> g_vinfo.red.offset)   & 0xff);
	v.g = (int)((p >> g_vinfo.green.offset) & 0xff);
	v.b = (int)((p >> g_vinfo.blue.offset)  & 0xff);
	return v;
}

static inline diatom_rgb mix(diatom_rgb a, diatom_rgb b, int w)
{
	diatom_rgb v;
	v.r = a.r + (((b.r - a.r) * w) >> 8);
	v.g = a.g + (((b.g - a.g) * w) >> 8);
	v.b = a.b + (((b.b - a.b) * w) >> 8);
	return v;
}

#define UNDER_ROW_MAX 4096
static uint32_t g_under_row[UNDER_ROW_MAX];

static void blit(uint8_t *page, const void *src, int w, int h, size_t pitch,
                 diatom_pixfmt fmt, diatom_rect dst)
{
	const unsigned ro = g_vinfo.red.offset;
	const unsigned go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const uint32_t opaque = g_opaque;
	int x0, x1, y0, y1, y, uy0 = 0, ux0 = 0;
	bool under, bar_under;

#define PACK(c) (opaque | ((uint32_t)(c).r << ro) \
                        | ((uint32_t)(c).g << go) \
                        | ((uint32_t)(c).b << bo))

#define BLIT_ROW_NEAREST() do {                                              \
	int x;                                                                   \
	for (x = x0; x < x1; x++) {                                              \
		diatom_tap tx = g_colmap[x - dst.x];                                 \
		if (!tx.w) out[x] = c0[tx.idx];                                      \
		else       out[x] = PACK(mix(unpack(c0[tx.idx]),                     \
		                             unpack(c0[tx.idx + 1]), tx.w));         \
	}                                                                        \
} while (0)

#define BLIT_ROW_BLEND() do {                                                \
	int x;                                                                   \
	for (x = x0; x < x1; x++) {                                              \
		diatom_tap tx = g_colmap[x - dst.x];                                 \
		diatom_rgb a = unpack(c0[tx.idx]);                                   \
		diatom_rgb b = unpack(c1[tx.idx]);                                   \
		if (tx.w) {                                                          \
			a = mix(a, unpack(c0[tx.idx + 1]), tx.w);                        \
			b = mix(b, unpack(c1[tx.idx + 1]), tx.w);                        \
		}                                                                    \
		out[x] = PACK(mix(a, b, ty.w));                                      \
	}                                                                        \
} while (0)

	if (!g_map_valid || w > ROWCACHE_MAX) return;

	y0 = dst.y > 0 ? dst.y : 0;
	x0 = dst.x > 0 ? dst.x : 0;
	y1 = dst.y + dst.h < (int)g_vinfo.yres ? dst.y + dst.h : (int)g_vinfo.yres;
	x1 = dst.x + dst.w < (int)g_vinfo.xres ? dst.x + dst.w : (int)g_vinfo.xres;
	if (x1 <= x0 || y1 <= y0) return;

	g_rc_row[0] = g_rc_row[1] = -1;

	under = g_ov_live && g_ov_under && g_cov && ov_x0() >= 0 && ov_y0() >= 0 &&
	        (int)g_vinfo.xres <= UNDER_ROW_MAX;
	if (under) {
		size_t i, n = (size_t)g_cov_w * (size_t)g_cov_h;

		uy0 = ov_y0();
		ux0 = ov_x0();
		for (i = 0; i < n; i++)
			g_ov_under[i] = g_bd_px ? bd_px(ux0 + (int)(i % (size_t)g_cov_w), uy0 + (int)(i / (size_t)g_cov_w))
			                        : opaque;
	}
	bar_under = g_bar_live && (int)g_vinfo.xres <= UNDER_ROW_MAX;

	for (y = y0; y < y1; y++) {
		diatom_tap ty = g_rowmap[y - dst.y];
		uint32_t *row = (uint32_t *)(page + (size_t)y * g_fb_stride);
		bool band = under && y >= uy0 && y < uy0 + g_cov_h;
		bool bar_band = bar_under && y >= g_bar_rect.y && y < g_bar_rect.y + g_bar_rect.h;
		uint32_t *out = band || bar_band ? g_under_row : row;
		const uint32_t *c0 = cache_row(src, pitch, fmt, ty.idx, w);
		const uint32_t *c1 = ty.w ? cache_row(src, pitch, fmt, ty.idx + 1, w) : NULL;

		if (ty.w) BLIT_ROW_BLEND();
		else      BLIT_ROW_NEAREST();

		if (band || bar_band)
			memcpy(row + x0, g_under_row + x0, (size_t)(x1 - x0) * sizeof *row);
		if (band) {
			int a = x0 > ux0 ? x0 : ux0;
			int b = x1 < ux0 + g_cov_w ? x1 : ux0 + g_cov_w;
			if (b > a)
				memcpy(g_ov_under + (size_t)(y - uy0) * (size_t)g_cov_w + (a - ux0),
				       g_under_row + a, (size_t)(b - a) * sizeof *row);
		}
		if (bar_band) {
			const diatom_rect r = g_bar_rect;
			int a = x0 > r.x ? x0 : r.x;
			int b = x1 < r.x + r.w ? x1 : r.x + r.w;
			if (b > a)
				memcpy(g_bar_under + (size_t)(y - r.y) * (size_t)r.w + (a - r.x),
				       g_under_row + a, (size_t)(b - a) * sizeof *row);
		}
	}

#undef BLIT_ROW_NEAREST
#undef BLIT_ROW_BLEND
#undef PACK
}

static bool         g_plain;

static void cpu_border(const uint8_t *bgra, int w, int h)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset, bo = g_vinfo.blue.offset;
	const int W = (int)g_vinfo.xres, H = (int)g_vinfo.yres;
	uint32_t *px;
	int x, y;

	g_bd_repaint = true;
	if (!bgra || w <= 0 || h <= 0 || W <= 0 || H <= 0) {
		free(g_bd_px);
		g_bd_px = NULL;
		return;
	}
	px = g_bd_px ? g_bd_px : malloc((size_t)W * (size_t)H * sizeof *px);
	if (!px) return;
	for (y = 0; y < H; y++) {
		const float fy = ((float)y + 0.5f) * (float)h / (float)H - 0.5f;
		const int y0 = fy < 0 ? 0 : (int)fy, y1 = y0 + 1 < h ? y0 + 1 : h - 1;
		const float ty = fy < 0 ? 0 : fy - (float)y0;

		for (x = 0; x < W; x++) {
			const float fx = ((float)x + 0.5f) * (float)w / (float)W - 0.5f;
			const int x0 = fx < 0 ? 0 : (int)fx, x1 = x0 + 1 < w ? x0 + 1 : w - 1;
			const float tx = fx < 0 ? 0 : fx - (float)x0;
			const uint8_t *a = bgra + ((size_t)y0 * w + x0) * 4, *b = bgra + ((size_t)y0 * w + x1) * 4;
			const uint8_t *c = bgra + ((size_t)y1 * w + x0) * 4, *d = bgra + ((size_t)y1 * w + x1) * 4;
			unsigned ch[3];
			int k;

			for (k = 0; k < 3; k++) {
				const float top = a[k] + (b[k] - a[k]) * tx, bot = c[k] + (d[k] - c[k]) * tx;
				ch[k] = (unsigned)(top + (bot - top) * ty + 0.5f);
			}
			px[(size_t)y * W + x] = (ch[2] << ro) | (ch[1] << go) | (ch[0] << bo) | g_opaque;
		}
	}
	g_bd_px = px;
}

static void cpu_present(const void *src, int w, int h, size_t pitch,
                        diatom_pixfmt fmt, diatom_rect dst,
                        diatom_filter filter)
{
	bool rect_changed;
	int page;

	if (src && g_nplanes > 0) {
		const diatom_plane *p = &g_planes[0];
		size_t bpp = fmt == DIATOM_PIX_RGB565 ? 2 : 4;
		int i;

		for (i = 1; i < g_nplanes; i++)
			if ((long)g_planes[i].dst.w * g_planes[i].dst.h > (long)p->dst.w * p->dst.h)
				p = &g_planes[i];
		src = (const unsigned char *)src + (size_t)p->src.y * pitch + (size_t)p->src.x * bpp;
		w = p->src.w;
		h = p->src.h;
		dst = p->dst;
	}
	if (!src || w <= 0 || h <= 0) return;

	display_gamma(!g_presented);

	rect_changed = !g_map_valid || memcmp(&dst, &g_map_dst, sizeof dst) != 0;
	if (!ensure_maps(w, h, dst, filter)) return;

	if (rect_changed || g_bd_repaint) {
		g_bd_repaint = false;
		clear_pages();
		memset(g_bar_painted, 0, sizeof g_bar_painted);
		memset(g_dot_painted, 0, sizeof g_dot_painted);
		memset(g_ov_painted, 0, sizeof g_ov_painted);
		memset(g_hudc_painted, 0, sizeof g_hudc_painted);
	}

	g_ov_live = g_cov && diatom_port_now_us() < g_cov_until;
	bar_frame();

	if (g_pan_broken) {
		blit(page_base(g_page_front), src, w, h, pitch, fmt, dst);
		if (g_plain) return;
		bar_page(page_base(g_page_front), g_page_front, dst);
		{
			bool dot = dot_visible();
			if (dot || g_dot_painted[g_page_front]) {
				dot_page(page_base(g_page_front), dst, dot);
				g_dot_painted[g_page_front] = dot;
			}
		}
		overlay_page(page_base(g_page_front), g_page_front, dst);
		return;
	}

	uint64_t submit_us = g_plain ? 0 : diatom_port_now_us();

	page = page_take();
	g_page_submit_us[page] = submit_us;
	blit(page_base(page), src, w, h, pitch, fmt, dst);
	if (g_plain) {
		g_ov_painted[page] = (diatom_rect){ 0, 0, 0, 0 };
		g_bar_painted[page] = (diatom_rect){ 0, 0, 0, 0 };
		g_dot_painted[page] = false;
		g_hudc_painted[page] = (diatom_rect){ 0, 0, 0, 0 };
		goto publish;
	}
	hud_cpu_update();
	hud_page(page_base(page), page, dst);
	bar_page(page_base(page), page, dst);
	{
		bool dot = dot_visible();
		if (dot || g_dot_painted[page]) {
			dot_page(page_base(page), dst, dot);
			g_dot_painted[page] = dot;
		}
	}
	overlay_page(page_base(page), page, dst);

publish:
	pthread_mutex_lock(&g_flip_mx);
	note_draw_done(page);
	g_presented = true;
	if (g_page_pending >= 0) note_pending_drop(g_page_pending);
	g_page_pending = page;
	pthread_cond_signal(&g_flip_cv);
	pthread_mutex_unlock(&g_flip_mx);
}

/* A frame by the path that draws it: the CPU's blit, or the GPU's where
 * gl_wanted says (DIATOM_PRESENT=gpu); a GPU core's frames come through
 * diatom_port_present_gpu instead. A change of path clears what the other
 * left on the pages. */
void diatom_port_present(const void *src, int w, int h, size_t pitch,
                         diatom_pixfmt fmt, diatom_rect dst,
                         diatom_filter filter)
{
	bool gpu = gl_wanted(filter);

	host_page_take();
	if (!src || w <= 0 || h <= 0) {
		if (!gpu) cpu_present(src, w, h, pitch, fmt, dst, filter);
		return;
	}
	if (gpu != gl_drew_last()) {
		port_logf(DIATOM_LOG_INFO, "rgsp: frames now by the %s", gpu ? "GPU" : "CPU");
		if (gl_drew_last()) {
			drain();
			flip_drain();
			clear_pages();
			g_map_valid = false;
			memset(g_bar_painted, 0, sizeof g_bar_painted);
			memset(g_ov_painted, 0, sizeof g_ov_painted);
			memset(g_dot_painted, 0, sizeof g_dot_painted);
			memset(g_hudc_painted, 0, sizeof g_hudc_painted);
		}
		g_gl_last = gpu;
		g_gpu_seq_seen = g_gpu_seq;
	}
	if (gpu) {
		display_gamma(!g_presented);
		gl_present(src, w, h, pitch, fmt, dst, filter);
	} else {
		cpu_present(src, w, h, pitch, fmt, dst, filter);
	}
}

bool diatom_port_shown(void *xrgb, int w, int h)
{
	struct fb_var_screeninfo v;
	uint32_t *out = xrgb;
	int y;

	if (g_fb_fd < 0 || !g_fb || !xrgb || w != (int)g_vinfo.xres || h != (int)g_vinfo.yres ||
	    g_vinfo.bits_per_pixel != 32)
		return false;
	if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &v) != 0) return false;
	if ((size_t)(v.yoffset + (unsigned)h) * g_fb_stride > g_fb_size ||
	    (size_t)(v.xoffset + (unsigned)w) * 4 > g_fb_stride)
		return false;
	for (y = 0; y < h; y++)
		memcpy(out + (size_t)y * (size_t)w,
		       g_fb + (size_t)(v.yoffset + (unsigned)y) * g_fb_stride + (size_t)v.xoffset * 4,
		       (size_t)w * 4);
	return true;
}

void diatom_port_loading(const void *xrgb, int w, int h)
{
	diatom_rect all = { 0, 0, w, h };

	g_plain = true;
	diatom_port_present(xrgb, w, h, (size_t)w * 4, DIATOM_PIX_XRGB8888, all, DIATOM_FILTER_NEAREST);
	g_plain = false;
}

/* ---- Audio ---- */

/* The codec ("default", a plug over hw:0,0) is kept open from Diatom's start
 * to its end, and a session's sound goes into that same handle: the launcher's
 * mix and MP4 join it (src/pcm_attach.h), so its DAC keeps its power from one
 * program's sound to the next instead of popping the speaker at every game's
 * start and end. Played through alsa-lib here, since SDL opens a device only
 * whole. A named sink (a Bluetooth headset's PCM) is still SDL's, per session.
 *
 * Opening it does not power anything: ASoC powers a stream's path at its
 * prepare (soc_pcm_prepare), so the hold at init costs the launcher's start
 * nothing (diatom_port_audio_start's reason for waiting is the power-up). */
#define AUDIO_PERIOD_FRAMES 1024
/* What a session ends on: the DAC keeps the last sample it is given */
#define AUDIO_QUIET_FRAMES  (AUDIO_RATE / 50)

static pthread_mutex_t   g_audio_mx = PTHREAD_MUTEX_INITIALIZER;
static char              g_audio_dev[128];
static snd_pcm_t        *g_codec;
static bool              g_codec_live;   /* a session plays into it */
static snd_pcm_uframes_t g_codec_buffer;
static unsigned long     g_codec_xruns;
static char              g_codec_said[160];

/* Each line once, as the launcher's own (src/pcm_out.c): a failure would
 * otherwise be said at every write */
static void codec_say(diatom_log_level lvl, const char *fmt, ...)
{
	char msg[sizeof g_codec_said];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	if (!strcmp(msg, g_codec_said)) return;
	snprintf(g_codec_said, sizeof g_codec_said, "%s", msg);
	port_logf(lvl, "%s", msg);
}

static void codec_hold(void)
{
	bool joined;
	int r = pcm_attach_open(&g_codec, "default", SND_PCM_NONBLOCK, &joined);

	if (r < 0) {
		g_codec = NULL;
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec not held (%s); a session tries again",
		          snd_strerror(r));
		return;
	}
	codec_say(DIATOM_LOG_INFO, "rgsp: the codec held from here on, %s",
	          joined ? "joined (another program had it open)" : "its first holder");
}

/* The stream found running or run dry at a session's start, which only a
 * program still playing into it leaves (every close frees it): one that is
 * still alive is waited for as a busy device is, and one that died before
 * it let go (the launcher or MP4 killed mid-sound) left it so for good, the
 * kernel keeping it for this handle, and no session would have sound again.
 * Which it is, the kernel says: who else has the PCM node open
 * (port/pcm_holders.h). Nobody: the stream is stopped and freed from this
 * handle's own descriptor (the kernel's DROP and HW_FREE act on the stream,
 * whichever descriptor set it up; alsa-lib's own refuse a handle it has not
 * set up itself). True when it is free to set up. */
static bool codec_orphan_reset(snd_pcm_state_t st)
{
	struct pollfd pfd;
	struct stat node;
	int held, r;

	if (snd_pcm_poll_descriptors(g_codec, &pfd, 1) != 1 || fstat(pfd.fd, &node) != 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec is busy (%s), its node unknown; no sound this session",
		          snd_pcm_state_name(st));
		return false;
	}
	held = pcm_holders_other("/proc", node.st_rdev, getpid(), 0);
	if (held != 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec is busy (%s)%s; no sound this session",
		          snd_pcm_state_name(st), held < 0 ? ", /proc unreadable" : "");
		return false;
	}
	if ((r = pcm_holders_reset(pfd.fd)) != 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec's orphaned stream (%s) not reset (%s); no sound this session",
		          snd_pcm_state_name(st), strerror(-r));
		return false;
	}
	port_logf(DIATOM_LOG_INFO, "rgsp: orphaned stream reset (%s, nobody else had the codec open)",
	          snd_pcm_state_name(st));
	return true;
}

static bool codec_start(void)
{
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	snd_pcm_uframes_t buffer = AUDIO_BUFFER_FRAMES, period = AUDIO_PERIOD_FRAMES;
	snd_pcm_state_t st;
	int r;

	if (g_codec_live) return true;
	if (!g_codec) codec_hold();
	if (!g_codec) return false;
	/* Every other program's close leaves it OPEN (alsa-lib's close drops the
	 * stream and frees its parameters), and this one's session end too
	 * (codec_stop). Running, run dry, draining or paused, someone still
	 * plays into it, and taking it would cut them: busy, as a device held
	 * whole is to an open. */
	st = snd_pcm_state(g_codec);
	if (st != SND_PCM_STATE_OPEN && st != SND_PCM_STATE_SETUP && st != SND_PCM_STATE_PREPARED &&
	    !codec_orphan_reset(st))
		return false;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_sw_params_alloca(&sw);
	if ((r = snd_pcm_hw_params_any(g_codec, hw)) < 0 ||
	    (r = snd_pcm_hw_params_set_rate_resample(g_codec, hw, 0)) < 0 ||
	    (r = snd_pcm_hw_params_set_access(g_codec, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
	    (r = snd_pcm_hw_params_set_format(g_codec, hw, SND_PCM_FORMAT_S16_LE)) < 0 ||
	    (r = snd_pcm_hw_params_set_channels(g_codec, hw, 2)) < 0 ||
	    (r = snd_pcm_hw_params_set_rate(g_codec, hw, AUDIO_RATE, 0)) < 0 ||
	    (r = snd_pcm_hw_params_set_period_size_near(g_codec, hw, &period, NULL)) < 0 ||
	    (r = snd_pcm_hw_params_set_buffer_size_near(g_codec, hw, &buffer)) < 0 ||
	    (r = snd_pcm_hw_params(g_codec, hw)) < 0 ||
	    (r = snd_pcm_sw_params_current(g_codec, sw)) < 0 ||
	    /* Started at the rate control's target, which the session's priming
	     * fills it to (audio.c, prime) */
	    (r = snd_pcm_sw_params_set_start_threshold(g_codec, sw, buffer / 2)) < 0 ||
	    (r = snd_pcm_sw_params_set_avail_min(g_codec, sw, period)) < 0 ||
	    (r = snd_pcm_sw_params(g_codec, sw)) < 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec refused %d Hz S16 stereo (%s); no sound this session",
		          AUDIO_RATE, snd_strerror(r));
		return false;
	}
	g_codec_buffer = buffer;
	g_codec_xruns = 0;
	g_codec_live = true;
	codec_say(DIATOM_LOG_INFO, "rgsp: sound into the held codec at %d Hz, %lu frames in %lu-frame periods",
	          AUDIO_RATE, (unsigned long)buffer, (unsigned long)period);
	return true;
}

/* Frames written and not yet heard; none when it ran dry */
static size_t codec_queued(void)
{
	snd_pcm_sframes_t room = snd_pcm_avail(g_codec);

	if (room < 0 || (snd_pcm_uframes_t)room >= g_codec_buffer) return 0;
	return (size_t)(g_codec_buffer - (snd_pcm_uframes_t)room);
}

static size_t codec_write(const int16_t *frames, size_t n)
{
	snd_pcm_sframes_t room = snd_pcm_avail(g_codec), w;
	size_t queued, cap = g_codec_buffer < AUDIO_BUFFER_FRAMES ? g_codec_buffer : AUDIO_BUFFER_FRAMES;
	int r;

	/* Run dry (the core late, or the menu open): ready again, and started
	 * once the start threshold is back in it */
	if (room == -EPIPE) {
		g_codec_xruns++;
		if ((r = snd_pcm_prepare(g_codec)) < 0) {
			codec_say(DIATOM_LOG_WARN, "rgsp: the codec not ready again after running dry (%s)",
			          snd_strerror(r));
			return 0;
		}
	} else if (room < 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec's room unknown (%s)", snd_strerror((int)room));
		return 0;
	}
	queued = codec_queued();
	if (queued >= cap) return 0;
	if (n > cap - queued) n = cap - queued;
	w = snd_pcm_writei(g_codec, frames, n);
	/* Run dry after the room was read: the kernel marks the stream so only
	 * at a period's end, which can fall between the two calls. Ready again
	 * and written, as when the room says so (ALSA's own recovery, alsa-lib's
	 * snd_pcm_recover): returned as refused, the write's frames were dropped
	 * for good, and the drop raised the CPU's power for the rest of the game
	 * (diatom/src/main.c, power_trouble) - at the start of every game on the
	 * RG SP, where the stream runs dry once before the first frame's sound
	 * (2026-12-11). */
	if (w == -EPIPE) {
		g_codec_xruns++;
		if ((r = snd_pcm_prepare(g_codec)) < 0) {
			codec_say(DIATOM_LOG_WARN, "rgsp: the codec not ready again after running dry (%s)",
			          snd_strerror(r));
			return 0;
		}
		w = snd_pcm_writei(g_codec, frames, n);
	}
	if (w == -EAGAIN) return 0;
	if (w < 0) {
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec refused a write (%s)", snd_strerror((int)w));
		return 0;
	}
	return (size_t)w;
}

/* A session's end: a little silence after its last sound and that played out,
 * then the stream freed as a close would free it, the handle kept. The next
 * program's sound starts from silence, on a DAC that never lost its power. */
static void codec_stop(void)
{
	static const int16_t quiet[AUDIO_QUIET_FRAMES * 2];
	int r;

	if (!g_codec_live) return;
	g_codec_live = false;
	if ((r = snd_pcm_nonblock(g_codec, 0)) < 0 ||
	    (snd_pcm_state(g_codec) == SND_PCM_STATE_XRUN && (r = snd_pcm_prepare(g_codec)) < 0) ||
	    (r = (int)snd_pcm_writei(g_codec, quiet, AUDIO_QUIET_FRAMES)) < 0 ||
	    (r = snd_pcm_drain(g_codec)) < 0)
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec's last silence not played (%s)", snd_strerror(r));
	if ((r = snd_pcm_hw_free(g_codec)) < 0)
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec's stream not freed (%s)", snd_strerror(r));
	if ((r = snd_pcm_nonblock(g_codec, 1)) < 0)
		codec_say(DIATOM_LOG_WARN, "rgsp: the codec not back to non-blocking (%s)", snd_strerror(r));
	port_logf(DIATOM_LOG_INFO, "rgsp: the session's sound over, %lu time(s) run dry; the codec still held",
	          g_codec_xruns);
	g_codec_said[0] = '\0';
}

static void sdl_close(void)
{
	if (g_audio) { SDL_CloseAudioDevice(g_audio); g_audio = 0; }
}

/* A named sink, through SDL */
static bool sdl_open(const char *name)
{
	SDL_AudioSpec want, have;

	sdl_close();
	setenv("AUDIODEV", name, 1);
	SDL_memset(&want, 0, sizeof want);
	want.freq     = AUDIO_RATE;
	want.format   = AUDIO_S16SYS;
	want.channels = 2;
	want.samples  = AUDIO_PERIOD_FRAMES;

	if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		return false;
	g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!g_audio) return false;
	SDL_PauseAudioDevice(g_audio, 0);
	return true;
}

/* The device named, "" the codec; true when that is where the sound goes */
static bool audio_open(const char *name)
{
	if (!name[0]) {
		sdl_close();
		return codec_start();
	}
	codec_stop();
	return sdl_open(name);
}

static void audio_get(char *out, size_t cap)
{
	if (out && cap) snprintf(out, cap, "%s", g_audio_dev);
}

bool diatom_port_audio_set(const char *name, char *actual, size_t cap)
{
	const char *want = name ? name : "";
	bool ok, open;

	pthread_mutex_lock(&g_audio_mx);
	if (!strcmp(want, "none")) {
		sdl_close();
		codec_stop();
		snprintf(g_audio_dev, sizeof g_audio_dev, "none");
		audio_get(actual, cap);
		pthread_mutex_unlock(&g_audio_mx);
		return true;
	}
	open = want[0] ? g_audio != 0 : g_codec_live;
	if (open && !strcmp(want, g_audio_dev)) {
		audio_get(actual, cap);
		pthread_mutex_unlock(&g_audio_mx);
		return true;
	}
	ok = audio_open(want);
	if (!ok) {
		if (want[0] && audio_open("")) g_audio_dev[0] = '\0';
		else if (!g_audio && !g_codec_live) snprintf(g_audio_dev, sizeof g_audio_dev, "none");
	} else {
		snprintf(g_audio_dev, sizeof g_audio_dev, "%s", want);
	}
	audio_get(actual, cap);
	pthread_mutex_unlock(&g_audio_mx);
	return ok;
}

bool diatom_port_audio_start(void)
{
	bool ok = true;

	pthread_mutex_lock(&g_audio_mx);
	if (!g_audio && !g_codec_live) {
		ok = audio_open("");
		if (ok) g_audio_dev[0] = '\0';
	}
	pthread_mutex_unlock(&g_audio_mx);
	return ok;
}

void diatom_port_audio_get(char *out, size_t cap)
{
	pthread_mutex_lock(&g_audio_mx);
	audio_get(out, cap);
	pthread_mutex_unlock(&g_audio_mx);
}

static size_t audio_queued(void)
{
	if (g_audio) return SDL_GetQueuedAudioSize(g_audio) / AUDIO_FRAME_BYTES;
	return g_codec_live ? codec_queued() : 0;
}

size_t diatom_port_audio_write(const int16_t *frames, size_t n)
{
	size_t queued, room;

	pthread_mutex_lock(&g_audio_mx);
	if (g_audio && g_audio_dev[0] && SDL_GetAudioDeviceStatus(g_audio) == SDL_AUDIO_STOPPED) {
		g_audio_dev[0] = '\0';
		audio_open("");
	}
	if (!frames || !n) n = 0;
	else if (g_audio) {
		queued = audio_queued();
		room   = queued >= (size_t)AUDIO_BUFFER_FRAMES ? 0 : (size_t)AUDIO_BUFFER_FRAMES - queued;
		if (n > room) n = room;
		if (n) SDL_QueueAudio(g_audio, frames, (Uint32)(n * AUDIO_FRAME_BYTES));
	} else if (g_codec_live) {
		n = codec_write(frames, n);
	} else {
		n = 0;
	}
	pthread_mutex_unlock(&g_audio_mx);
	return n;
}

size_t diatom_port_audio_queued(void)
{
	size_t n;

	pthread_mutex_lock(&g_audio_mx);
	n = audio_queued();
	pthread_mutex_unlock(&g_audio_mx);
	return n;
}

/* ---- Input & level keys ---- */

static padmap_row keymap[sizeof RGSP_KEYS / sizeof RGSP_KEYS[0]];
static size_t keymap_n;
static int g_hat_x, g_hat_y;

static struct { bool down, pressed, bright; } g_vol_key[2];
static const int level_codes[2] = { KEY_VOLUMEUP, KEY_VOLUMEDOWN };

static void keymap_ready(void)
{
	if (keymap_n) return;
	keymap_n = padmap_build(RGSP_KEYS, sizeof RGSP_KEYS / sizeof RGSP_KEYS[0], keymap);
}

static void apply_hat(int axis, int val, bool record_pressed)
{
	if (axis == ABS_HAT0X) {
		if (val < 0 && g_hat_x >= 0) {
			g_buttons |= DIATOM_BIT(DIATOM_BTN_LEFT);
			if (record_pressed) g_pressed |= DIATOM_BIT(DIATOM_BTN_LEFT);
		} else if (val >= 0 && g_hat_x < 0) {
			g_buttons &= ~DIATOM_BIT(DIATOM_BTN_LEFT);
		}
		if (val > 0 && g_hat_x <= 0) {
			g_buttons |= DIATOM_BIT(DIATOM_BTN_RIGHT);
			if (record_pressed) g_pressed |= DIATOM_BIT(DIATOM_BTN_RIGHT);
		} else if (val <= 0 && g_hat_x > 0) {
			g_buttons &= ~DIATOM_BIT(DIATOM_BTN_RIGHT);
		}
		g_hat_x = val;
	} else if (axis == ABS_HAT0Y) {
		if (val < 0 && g_hat_y >= 0) {
			g_buttons |= DIATOM_BIT(DIATOM_BTN_UP);
			if (record_pressed) g_pressed |= DIATOM_BIT(DIATOM_BTN_UP);
		} else if (val >= 0 && g_hat_y < 0) {
			g_buttons &= ~DIATOM_BIT(DIATOM_BTN_UP);
		}
		if (val > 0 && g_hat_y <= 0) {
			g_buttons |= DIATOM_BIT(DIATOM_BTN_DOWN);
			if (record_pressed) g_pressed |= DIATOM_BIT(DIATOM_BTN_DOWN);
		} else if (val <= 0 && g_hat_y > 0) {
			g_buttons &= ~DIATOM_BIT(DIATOM_BTN_DOWN);
		}
		g_hat_y = val;
	}
}

static void pad_resync(void)
{
	unsigned long keys[NLONGS(KEY_MAX)];
	struct input_absinfo ax;
	size_t i;

	if (g_pad_fd < 0) return;
	memset(keys, 0, sizeof keys);
	if (ioctl(g_pad_fd, EVIOCGKEY(sizeof keys), keys) < 0) return;
	g_buttons = 0;
	g_hat_x = g_hat_y = 0;
	keymap_ready();
	for (i = 0; i < keymap_n; i++)
		if (BIT_IS_SET(keys, keymap[i].code))
			g_buttons |= DIATOM_BIT(keymap[i].btn);
	if (ioctl(g_pad_fd, EVIOCGABS(ABS_HAT0X), &ax) == 0) apply_hat(ABS_HAT0X, ax.value, false);
	if (ioctl(g_pad_fd, EVIOCGABS(ABS_HAT0Y), &ax) == 0) apply_hat(ABS_HAT0Y, ax.value, false);
}

static uint32_t ext_to_diatom_bits(uint32_t ext)
{
	static const int map[RGSP_EXT_COUNT] = {
		[RGSP_EXT_UP]     = DIATOM_BTN_UP,
		[RGSP_EXT_DOWN]   = DIATOM_BTN_DOWN,
		[RGSP_EXT_LEFT]   = DIATOM_BTN_LEFT,
		[RGSP_EXT_RIGHT]  = DIATOM_BTN_RIGHT,
		[RGSP_EXT_A]      = DIATOM_BTN_A,
		[RGSP_EXT_B]      = DIATOM_BTN_B,
		[RGSP_EXT_X]      = DIATOM_BTN_X,
		[RGSP_EXT_Y]      = DIATOM_BTN_Y,
		[RGSP_EXT_L1]     = DIATOM_BTN_L1,
		[RGSP_EXT_R1]     = DIATOM_BTN_R1,
		[RGSP_EXT_L2]     = DIATOM_BTN_L2,
		[RGSP_EXT_R2]     = DIATOM_BTN_R2,
		[RGSP_EXT_SELECT] = DIATOM_BTN_SELECT,
		[RGSP_EXT_START]  = DIATOM_BTN_START,
		[RGSP_EXT_MENU]   = DIATOM_BTN_MENU,
		[RGSP_EXT_L3]     = DIATOM_BTN_L3,
		[RGSP_EXT_R3]     = DIATOM_BTN_R3,
	};
	uint32_t out = 0;

	for (int b = 0; b < RGSP_EXT_COUNT; b++) {
		if (ext & RGSP_EXT_BIT(b))
			out |= DIATOM_BIT(map[b]);
	}
	return out;
}

static void extpad_reload_cfg(void)
{
	rgsp_extpad_cfg_read(&g_ext_port, &g_ext_layout);
	rgsp_extpad_set_layout(&g_extpad, g_ext_layout);
}

void diatom_port_input_poll(void)
{
	heat_sample();
	struct input_event ev[32];
	SDL_Event sev;
	const uint32_t before = g_buttons | g_ext_p1_buttons;
	int was_fd = g_extpad.fd;
	ssize_t n;
	size_t i, k;

	gain_jack_poll();
	while (SDL_PollEvent(&sev))
		if (sev.type == SDL_QUIT) g_quit = true;

	rgsp_extpad_poll(&g_extpad);
	if (was_fd < 0 && g_extpad.fd >= 0) extpad_reload_cfg();
	ext_rumble_sync();
	g_ext_p1_buttons = (g_extpad.fd >= 0 && g_ext_port == 1)
	                 ? ext_to_diatom_bits(g_extpad.buttons) : 0;

	g_pressed = 0;
	while (g_pad_fd >= 0 && (n = read(g_pad_fd, ev, sizeof ev)) > 0) {
		for (i = 0; i < (size_t)n / sizeof ev[0]; i++) {
			if (ev[i].type == EV_SYN && ev[i].code == SYN_DROPPED) {
				pad_resync();
				continue;
			}
			if (ev[i].type == EV_ABS) {
				apply_hat(ev[i].code, ev[i].value, true);
				continue;
			}
			if (ev[i].type != EV_KEY || ev[i].value == 2) continue;
			if (ev[i].code == KEY_VOLUMEUP || ev[i].code == KEY_VOLUMEDOWN) {
				int key = ev[i].code == KEY_VOLUMEUP ? 0 : 1;
				if (!ev[i].value) {
					g_vol_key[key].down = false;
				} else {
					g_vol_key[key].down    = true;
					g_vol_key[key].pressed = true;
					g_vol_key[key].bright  = (g_buttons & DIATOM_BIT(DIATOM_BTN_MENU)) != 0;
				}
				continue;
			}
			keymap_ready();
			for (k = 0; k < keymap_n; k++) {
				if (keymap[k].code != ev[i].code) continue;
				if (ev[i].value) {
					g_buttons |= DIATOM_BIT(keymap[k].btn);
					g_pressed |= DIATOM_BIT(keymap[k].btn);
				} else {
					g_buttons &= ~DIATOM_BIT(keymap[k].btn);
				}
			}
		}
	}
	g_pressed |= (g_buttons | g_ext_p1_buttons) & ~before;
}

uint32_t diatom_port_input_state(void)   { return g_buttons | g_ext_p1_buttons; }
uint32_t diatom_port_input_pressed(void) { return g_pressed; }

bool diatom_port_input_axes(int16_t axes[4])
{
	if (g_extpad.fd < 0 || g_ext_port != 1 || (!g_extpad.has_lstick && !g_extpad.has_rstick))
		return false;
	memcpy(axes, g_extpad.axes, sizeof g_extpad.axes);
	return true;
}

bool diatom_port_input_lstick(int16_t *x, int16_t *y)
{
	if (g_extpad.fd < 0 || g_ext_port != 1 || !g_extpad.has_lstick)
		return false;
	*x = g_extpad.axes[0];
	*y = g_extpad.axes[1];
	return true;
}

bool diatom_port_input_p2_present(void)
{
	return g_extpad.fd >= 0 && g_ext_port == 2;
}

uint32_t diatom_port_input_p2_state(void)
{
	if (g_extpad.fd < 0 || g_ext_port != 2) return 0;
	return ext_to_diatom_bits(g_extpad.buttons) & ~DIATOM_BIT(DIATOM_BTN_MENU);
}

bool diatom_port_input_p2_axes(int16_t axes[4])
{
	if (g_extpad.fd < 0 || g_ext_port != 2 || (!g_extpad.has_lstick && !g_extpad.has_rstick))
		return false;
	memcpy(axes, g_extpad.axes, sizeof g_extpad.axes);
	return true;
}

void diatom_port_input_reset(void)
{
	struct input_event ev[32];

	SDL_PumpEvents();
	SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
	while (g_pad_fd >= 0 && read(g_pad_fd, ev, sizeof ev) > 0) { }
	memset(g_vol_key, 0, sizeof g_vol_key);
	g_pressed = 0;
	pad_resync();
	extpad_reload_cfg();
	rgsp_extpad_flush(&g_extpad);
	g_ext_p1_buttons = (g_extpad.fd >= 0 && g_ext_port == 1)
	                 ? ext_to_diatom_bits(g_extpad.buttons) : 0;
}

/* ---- Rumble ---- */

bool diatom_port_rumble(uint16_t strong, uint16_t weak, float scale)
{
	uint16_t s, w;

	if (scale < 0.0f) scale = 0.0f;
	if (scale > 1.0f) scale = 1.0f;
	s = (uint16_t)lroundf((float)strong * scale);
	w = (uint16_t)lroundf((float)weak * scale);
	if (g_ext_port == 1 && rgsp_extpad_has_rumble(&g_extpad)) {
		if (g_rumble_ok) evdev_rumble_set(0, 0);
		g_ext_active = (s || w);
		ext_rumble_set(s, w);
		return true;
	}
	if (g_ext_active) {
		g_ext_active = false;
		ext_rumble_set(0, 0);
	}
	if (!g_rumble_ok) return false;
	return evdev_rumble_set(s, w);
}

/* ---- Levels ---- */

void diatom_port_level_invalidate(void)
{
	g_level = -1;
	g_jack_was = -1;
}

int diatom_port_level_positions(diatom_level_kind kind)
{
	switch (kind) {
	case DIATOM_LEVEL_VOLUME:     return g_mixer_fd >= 0 ? GAIN_LEVELS + 1 : 0;
	case DIATOM_LEVEL_BRIGHTNESS: return (!g_hdmi_on && g_disp_fd >= 0) ? BRIGHT_LEVELS + 1 : 0;
	default:                      return 0;
	}
}

int diatom_port_level_read(diatom_level_kind kind)
{
	long v;

	switch (kind) {
	case DIATOM_LEVEL_VOLUME:
		if (ctl_io(GAIN_CTL, &v, 0) < 0) return -1;
		g_level = raw_to_level((int)v);
		return g_level;
	case DIATOM_LEVEL_BRIGHTNESS:
		return bright_read();
	default:
		return -1;
	}
}

void diatom_port_level_write(diatom_level_kind kind, int pos)
{
	switch (kind) {
	case DIATOM_LEVEL_VOLUME:
		if (g_mixer_fd < 0) return;
		g_level = pos;
		gain_apply();
		break;
	case DIATOM_LEVEL_BRIGHTNESS:
		if (g_disp_fd < 0) return;
		bright_apply(pos);
		break;
	default:
		break;
	}
}

uint32_t diatom_port_level_keys(void)
{
	unsigned long keys[NLONGS(KEY_MAX)];
	uint32_t out = 0;
	size_t k;

	if (g_vol_key[0].down || g_vol_key[1].down) {
		memset(keys, 0, sizeof keys);
		if (g_pad_fd < 0 || ioctl(g_pad_fd, EVIOCGKEY(sizeof keys), keys) < 0)
			memset(keys, 0, sizeof keys);
	}
	for (k = 0; k < 2; k++) {
		static const uint32_t as_volume[2] = { DIATOM_LEVEL_KEY_VOLUME_UP, DIATOM_LEVEL_KEY_VOLUME_DOWN };
		static const uint32_t as_bright[2] = { DIATOM_LEVEL_KEY_BRIGHTNESS_UP,
		                                       DIATOM_LEVEL_KEY_BRIGHTNESS_DOWN };

		if (g_vol_key[k].down && !BIT_IS_SET(keys, level_codes[k])) g_vol_key[k].down = false;
		if (g_vol_key[k].down || g_vol_key[k].pressed)
			out |= g_vol_key[k].bright ? as_bright[k] : as_volume[k];
		g_vol_key[k].pressed = false;
	}
	return out;
}

void diatom_port_level_shown(diatom_level_kind kind, int pos, int positions)
{
	osd_show(kind == DIATOM_LEVEL_BRIGHTNESS ? 1 : 0, pos, positions - 1);
}

void diatom_port_level_look(const osdbar_look *look)
{
	pthread_mutex_lock(&g_mx);
	if (look) g_osd_look = *look;
	else memset(&g_osd_look, 0, sizeof g_osd_look);
	pthread_mutex_unlock(&g_mx);
}

void diatom_port_level_lift(int lift)
{
	if (lift < 0) lift = 0;
	if (lift > PANELGAMMA_LIFT_MAX) lift = PANELGAMMA_LIFT_MAX;
	if (lift == g_gamma_lift) return;
	g_gamma_lift = lift;
	g_gamma_color.lift = lift;
	if (g_hdmi_on || g_disp_fd < 0 || !g_presented) return;
	panelgamma_sunxi_apply(g_disp_fd, &g_gamma_color);
}

bool diatom_port_level_plugged(void) { return __atomic_exchange_n(&g_jack_moved, false, __ATOMIC_RELAXED); }
int  diatom_port_level_boost_cells(void) { return 0; }

void diatom_port_power_hold(bool on, unsigned ms, unsigned at, bool done)
{
	ds_theme colors;
	int theme = themefile_read_bar(THEME_FILE, &colors);
	uint64_t now;
	float a, rise;

	pthread_mutex_lock(&g_mx);
	now = diatom_port_now_us();
	if (on) {
		if (theme != g_osd_theme || memcmp(&colors.ground, &g_osd_colors.ground,
		                                   sizeof colors.ground * 18)) {
			g_osd_colors = colors;
			g_osd_colors_gen++;
		}
		if (!g_osd_on || !osdbar_envelope((uint32_t)((now - g_osd_shown) / 1000),
		                                  (uint32_t)((now - g_osd_changed) / 1000), &a, &rise))
			g_osd_shown = now;
		g_osd_theme = theme;
		g_hold_ms = ms ? ms : 2000;
		g_hold_t0 = now - (uint64_t)(at < g_hold_ms ? at : g_hold_ms) * 1000;
		g_hold_on = true;
		hold_tick(now);
	} else {
		g_hold_on = false;
		if (g_osd_on && g_osd_kind == 2) {
			if (done) {
				g_osd_level = g_osd_max;
				g_osd_changed = now;
			} else if (now - g_osd_changed < (uint64_t)OSDBAR_HOLD_MS * 1000) {
				g_osd_changed = now - (uint64_t)OSDBAR_HOLD_MS * 1000;
			}
		}
	}
	pthread_mutex_unlock(&g_mx);
}

bool diatom_port_should_quit(void) { return g_quit; }

static bool cpu_capture(const char *path)
{
	SDL_Surface *s, *rgb;
	bool ok;
	int front;

	if (!g_fb || !path) return false;
	front = flip_drain();
	s = SDL_CreateRGBSurfaceFrom(page_base(front),
	                             (int)g_vinfo.xres, (int)g_vinfo.yres, 32,
	                             (int)g_fb_stride,
	                             0xffu << g_vinfo.red.offset,
	                             0xffu << g_vinfo.green.offset,
	                             0xffu << g_vinfo.blue.offset, 0);
	if (!s) return false;
	rgb = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_RGB24, 0);
	SDL_FreeSurface(s);
	if (!rgb) return false;
	ok = SDL_SaveBMP(rgb, path) == 0;
	SDL_FreeSurface(rgb);
	return ok;
}

uint64_t diatom_port_now_us(void)
{
	return diatom_ticks_to_us(SDL_GetPerformanceCounter(),
	                          SDL_GetPerformanceFrequency());
}

void diatom_port_sleep_us(double us) { diatom_nanosleep_us(us); }

void diatom_port_log(diatom_log_level lvl, const char *msg)
{
	static const char *tag[] = { "debug", "info", "warn", "error" };
	fprintf(stderr, "[%s] %s\n", tag[lvl], msg);
}

void diatom_port_mute_set(bool on)
{
	if (on == g_muted) return;
	g_muted = on;
	if (g_mixer_fd >= 0 && g_level >= 0) gain_apply();
}

bool     diatom_port_mute_get(void) { return g_muted; }
unsigned diatom_port_refreshes_missed(void)
{
	return __atomic_load_n(&g_refreshes_missed, __ATOMIC_RELAXED);
}

/* The CPU held at its top while the host says; the Mali-G31 left to its
 * governor. Its floor held at the top step (648 of 420..648 MHz) was tried
 * and measured, and brought nothing: Virtua Tennis 2 drew 29.1 pictures a
 * second held and 33.7 not; at 320x240 the same attract mode, held and not
 * in turns, emulated at full speed either way, its drawing thread at the
 * same share of a core; Virtua Tennis at 320x240 unheld drew 34 a second,
 * as held (2026-12-11). The time goes to the CPU (the emulation thread at
 * 96% of a core, the drawing thread's in the Mali driver), so a held GPU
 * was heat and battery for nothing. */
void diatom_port_fast_clock(bool cpu, bool gpu)
{
	(void)gpu;
	diatom_cpufreq_hold_top(cpu);
}

/* Allwinner H700 CPU OPPs proven across all speedbins in reference/rgsp.dts:
 * 1008 MHz (LIGHT) exists in every speedbin mask and is ample for NES/GB/GBC
 * (NES 6.1 ms/frame @ 760 MHz avg). MEDIUM (GBA/SNES/PS1) and FULL both copy
 * cpuinfo_max_freq (1512 MHz) so medium cores do not hit a 1200 MHz ceiling
 * before stalling (Dragon Ball: Advanced Adventure at 1200 MHz cap averaged
 * 9.45-11.7 ms and stalled into full, while 1512 MHz averaged 6.97 ms with
 * 4998/4998 steady 1-refresh pans and 0 thermal throttling; ondemand scales
 * down naturally during light scenes). GPU floor stays NULL (79d22dbf). */
static const diatom_power_profile RGSP_POWER = {
	.clock = {
		{
			.path = "/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq",
			.at   = { NULL, NULL, "1008000" },
			.top  = "/sys/devices/system/cpu/cpufreq/policy0/cpuinfo_max_freq",
		},
	},
	.n             = 1,
	.gpu_floor     = NULL,
	.gpu_floor_top = NULL,
};

static diatom_power_memo g_power_memo = { -1 };

void diatom_port_power(int level)
{
	if (!diatom_power_say(&g_power_memo, &RGSP_POWER, level))
		diatom_port_log(DIATOM_LOG_WARN, "rgsp: power ceiling write failed");
}

void diatom_port_power_invalidate(void) { diatom_power_forget(&g_power_memo); }


/* ---- Init & Shutdown ---- */

bool diatom_port_init(diatom_port_caps *out)
{
	g_hdmi_on  = access("/tmp/rgsp_hdmi", F_OK) == 0;
	g_mixer_fd = open("/dev/snd/controlC0", O_RDWR);
	g_disp_fd  = open("/dev/disp", O_RDWR);
	mixer_defaults();
	codec_hold();
	g_input_debug   = getenv("DIATOM_INPUT_DEBUG") != NULL;
	g_present_debug = getenv("DIATOM_PRESENT_DEBUG") != NULL;

	if (SDL_Init(SDL_INIT_EVENTS) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return false;
	}

	g_fb_fd = open("/dev/fb0", O_RDWR);
	if (g_fb_fd < 0) { perror("open /dev/fb0"); return false; }
	if (ioctl(g_fb_fd, FBIOGET_FSCREENINFO, &g_finfo) != 0 ||
	    ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &g_vinfo) != 0) {
		perror("FBIOGET_SCREENINFO");
		return false;
	}
	if (g_vinfo.bits_per_pixel != 32) {
		fprintf(stderr, "fb0 is %ubpp, port expects 32\n", g_vinfo.bits_per_pixel);
		return false;
	}
	/* Allwinner H700 sunxi-disp2 has no fb_set_par, so fix.line_length
	 * stays at boot's LCD stride after HDMI resize while DE2 and libmali
	 * use xres_virtual * 4. */
	g_fb_stride = fb_effective_stride();

	/* The pages a pan can reach are yres_virtual's, not the memory's. The
	 * disp2 driver gives fb0 two (720x960) in memory for more than five
	 * (smem_len: 1280x720 x2), and a pan past yres_virtual fails: counting
	 * the memory's three pages put every frame drawn into the third on no
	 * panel ("pan failed in flip thread", ~3 a second on the GPU path,
	 * 2026-12-11) and the next one into the page on glass. So the pages are
	 * asked for (fbdev's own way: FBIOPUT_VSCREENINFO with the virtual
	 * height), as many as the memory holds up to FB_PAGES, and then counted
	 * as the driver has them. The launcher's Mali surface, made after,
	 * takes all of them (host_page_take). */
	g_pages = (int)(g_finfo.smem_len / ((size_t)g_vinfo.yres * g_fb_stride));
	if (g_pages > FB_PAGES) g_pages = FB_PAGES;
	if (g_pages < 1) { fprintf(stderr, "fb0 too small for one page\n"); return false; }
	if (g_vinfo.yres_virtual < (uint32_t)g_pages * g_vinfo.yres) {
		struct fb_var_screeninfo want = g_vinfo;
		uint32_t was = g_vinfo.yres_virtual;

		want.yres_virtual = (uint32_t)g_pages * g_vinfo.yres;
		want.activate = FB_ACTIVATE_NOW;
		if (ioctl(g_fb_fd, FBIOPUT_VSCREENINFO, &want) != 0)
			port_logf(DIATOM_LOG_WARN, "rgsp: fb0 kept %u lines, not %u (%s)",
			          was, want.yres_virtual, strerror(errno));
		if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &g_vinfo) != 0 ||
		    ioctl(g_fb_fd, FBIOGET_FSCREENINFO, &g_finfo) != 0) {
			perror("FBIOGET_SCREENINFO");
			return false;
		}
		g_fb_stride = fb_effective_stride();
		port_logf(DIATOM_LOG_INFO, "rgsp: fb0's pannable height %u -> %u lines",
		          was, g_vinfo.yres_virtual);
	}
	if ((uint32_t)g_pages * g_vinfo.yres > g_vinfo.yres_virtual)
		g_pages = (int)(g_vinfo.yres_virtual / g_vinfo.yres);
	if (g_pages < 1) { fprintf(stderr, "fb0 pans over no whole page\n"); return false; }

	g_fb_size = (size_t)g_pages * g_vinfo.yres * g_fb_stride;
	g_fb = mmap(NULL, g_fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb_fd, 0);
	if (g_fb == MAP_FAILED) { perror("mmap fb0"); g_fb = NULL; return false; }

	if (g_vinfo.transp.length > 0)
		g_opaque = ((1u << g_vinfo.transp.length) - 1) << g_vinfo.transp.offset;

	/* fb0 is the launcher's until a game presents: its Mali EGL surface is
	 * these same pages, and this process starts again in the background
	 * (the resident emulator, restarted on a language change). Pages
	 * written black and the display panned here, behind the GPU's back, left
	 * the launcher's screen black wherever its next frames did not change
	 * (the GPU writes only the tiles that changed): the welcome screen as
	 * light patches on black. The first present clears the pages itself
	 * (its rect is new) and the flip thread pans, so nothing is done here. */
	if (g_pages < 2) {
		g_pan_broken = true;
		diatom_port_log(DIATOM_LOG_WARN, "fb0 pan or pages unavailable; single-buffered");
	} else if (pthread_create(&g_flip_thread, NULL, flip_worker, NULL) != 0) {
		g_pan_broken = true;
		diatom_port_log(DIATOM_LOG_WARN, "no flip thread; single-buffered");
	} else {
		g_flip_running = true;
	}
	g_page_front = 0;

	input_scan();
	pad_resync();
	extpad_reload_cfg();
	rgsp_extpad_init(&g_extpad, g_ext_layout);
	ext_rumble_sync();
	g_ext_p1_buttons = (g_extpad.fd >= 0 && g_ext_port == 1)
	                 ? ext_to_diatom_bits(g_extpad.buttons) : 0;
	/* The GPU path last: it needs the pages and the flip thread */
	gl_init();

	port_logf(DIATOM_LOG_INFO,
	          "rgsp: fb %ux%u stride %u, %d page(s), audio %d Hz, gamepad %s, rumble %s",
	          g_vinfo.xres, g_vinfo.yres, g_fb_stride, g_pages,
	          AUDIO_RATE, g_pad_fd >= 0 ? "found" : "none", g_rumble_ok ? "ok" : "none");

	out->surface_w           = (int)g_vinfo.xres;
	out->surface_h           = (int)g_vinfo.yres;
	out->audio_rate          = AUDIO_RATE;
	out->audio_buffer_frames = AUDIO_BUFFER_FRAMES;
	out->present_blocks      = false;
	out->gpu                 = g_gl_possible;
	out->audio_on_demand     = true;
	out->refresh_hz          = panel_refresh_hz();
	if (out->refresh_hz > 0) g_vbl_nominal = g_vbl_period = 1e6 / out->refresh_hz;
	out->rumble              = g_rumble_ok;
	return true;
}

void diatom_port_shutdown(void)
{
	gl_quit();
	evdev_rumble_close();
	if (g_flip_running) {
		pthread_mutex_lock(&g_flip_mx);
		g_flip_stop = true;
		pthread_cond_signal(&g_flip_cv);
		pthread_mutex_unlock(&g_flip_mx);
		pthread_join(g_flip_thread, NULL);
	}
	free(g_colmap);
	free(g_rowmap);
	free(g_ov_under);
	free(g_cov_scaled);
	free(g_bd_px);
	g_ov_under = NULL;
	g_ov_under_cap = 0;
	g_cov_scaled = NULL;
	g_cov_scaled_cap = 0;
	g_bd_px = NULL;
	if (g_mixer_fd >= 0) { close(g_mixer_fd); g_mixer_fd = -1; }
	if (g_disp_fd >= 0)  { close(g_disp_fd);  g_disp_fd = -1; }
	if (g_fb)            munmap(g_fb, g_fb_size);
	if (g_fb_fd >= 0)    close(g_fb_fd);
	if (g_pad_fd >= 0)   close(g_pad_fd);
	ext_rumble_stop();
	rgsp_extpad_close(&g_extpad);
	rgsp_jack_close(&g_jack_mon);
	heat_fds_close();
	pthread_mutex_lock(&g_audio_mx);
	sdl_close();
	codec_stop();
	if (g_codec) snd_pcm_close(g_codec);
	g_codec = NULL;
	pthread_mutex_unlock(&g_audio_mx);
	SDL_Quit();
}
