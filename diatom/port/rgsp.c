/* Anbernic RG SP (Allwinner H700, 4.9.170 sunxi-disp fbdev) Diatom port.
 *
 * Uses raw /dev/fb0 with a 2-page tear-free FBIOPAN_DISPLAY flip thread
 * (or 3-page latest-wins mailbox when 3+ pages are available), SDL2 for audio
 * and monotonic time, Linux evdev with ABS_HAT0X/Y D-pad translation and
 * MENU+VOL brightness chords, EV_FF rumble via rumble_evdev, /dev/disp
 * backlight + TCON gamma, and ALSA audiocodec ('lineout volume') + extcon0
 * headphone jack sense.
 *
 * This file does not include libretro.h and must never need to. */
#include <SDL.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "padmap.h"
#include "../../src/device/rgsp_input.h"
#include "../../src/device/rgsp_levels.h"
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
#include "rumble_evdev.h"
#include "themefile.h"

#define AUDIO_RATE          48000
#define AUDIO_BUFFER_FRAMES 4096
#define AUDIO_FRAME_BYTES   (2 * (int)sizeof(int16_t))

#define FB_PAGES 3

static int                       g_fb_fd = -1;
static uint8_t                  *g_fb;
static size_t                    g_fb_size;
static struct fb_var_screeninfo  g_vinfo;
static struct fb_fix_screeninfo  g_finfo;
static int                       g_pages;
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
static bool             g_presented;

static SDL_AudioDeviceID g_audio;
static int               g_pad_fd = -1;
static bool              g_quit;
static uint32_t          g_buttons;
static uint32_t          g_pressed;
static bool              g_input_debug;
static bool              g_present_debug;

static uint32_t g_opaque;

typedef struct { int idx; int w; } diatom_tap;
typedef struct { int r, g, b; }    diatom_rgb;

static diatom_tap   *g_colmap, *g_rowmap;
static int           g_map_src_w = -1, g_map_src_h = -1;
static diatom_rect   g_map_dst;
static diatom_filter g_map_filter;
static bool          g_map_valid;

/* Shared state for hud_host.h and osdbar */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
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
	if (g_disp_fd < 0) return;
	panelgamma_sunxi_apply(g_disp_fd, &g_gamma_color);
}

static const uint8_t *g_ov;
static int            g_ov_w, g_ov_h;
static uint64_t       g_ov_until;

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

static int jack_present(void)
{
	char buf[64] = "";
	int fd = open("/sys/class/switch/extcon0/state", O_RDONLY | O_CLOEXEC);

	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			return strstr(buf, "HEADPHONE=1") != NULL ? 1 : 0;
		}
	}
	fd = open("/sys/module/snd_soc_sunxi_component_jack/parameters/jack_state", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			return atoi(buf) != 0 ? 1 : 0;
		}
	}
	return 0;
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
	ctl_io(GAIN_CTL, &v, 1);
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
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_finfo.line_length);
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

static int ov_x0(void) { return ((int)g_vinfo.xres - g_ov_w) / 2; }
static int ov_y0(void) { return (int)g_vinfo.yres - g_ov_h - (int)g_vinfo.yres / 24; }

static void cpu_overlay(const uint8_t *bgra, int w, int h, unsigned ms)
{
	if (!bgra || ms == 0 || w <= 0 || h <= 0) {
		g_ov = NULL;
		g_ov_until = 0;
		return;
	}
	if (w > (int)g_vinfo.xres || h > (int)g_vinfo.yres) {
		diatom_port_log(DIATOM_LOG_WARN, "overlay larger than the panel; ignored");
		return;
	}
	if ((size_t)w * (size_t)h > g_ov_under_cap) {
		uint32_t *u = realloc(g_ov_under, (size_t)w * (size_t)h * sizeof *u);
		if (u) { g_ov_under = u; g_ov_under_cap = (size_t)w * (size_t)h; }
	}
	g_ov = bgra;
	g_ov_w = w;
	g_ov_h = h;
	g_ov_until = diatom_port_now_us() + (uint64_t)ms * 1000ull;
}

static void draw_overlay(uint8_t *base)
{
	const unsigned ro = g_vinfo.red.offset, go = g_vinfo.green.offset;
	const unsigned bo = g_vinfo.blue.offset;
	const int x0 = ov_x0();
	const int y0 = ov_y0();
	int y, x;

	if (!g_ov || y0 < 0 || x0 < 0) return;

	for (y = 0; y < g_ov_h; y++) {
		uint32_t *row = (uint32_t *)(base + (size_t)(y0 + y) * g_finfo.line_length);
		const uint8_t *src = g_ov + (size_t)y * (size_t)g_ov_w * 4;
		const uint32_t *under = g_ov_under ? g_ov_under + (size_t)y * (size_t)g_ov_w : NULL;

		for (x = 0; x < g_ov_w; x++) {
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
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_finfo.line_length);
		bool covered = y >= dst.y && y < dst.y + dst.h;

		for (x = r.x; x < r.x + r.w; x++) {
			if (covered && x >= dst.x && x < dst.x + dst.w) continue;
			row[x] = bd_px(x, y);
		}
	}
}

static void overlay_page(uint8_t *base, int page, diatom_rect dst)
{
	diatom_rect now = { ov_x0(), ov_y0(), g_ov_w, g_ov_h };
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
	const float s = (float)g_vinfo.yres / 768.0f;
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
	if (s <= 0 || s > 1) return;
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
		uint32_t *row = (uint32_t *)(base + (size_t)y * g_finfo.line_length) + r.x;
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
		uint32_t *row = (uint32_t *)(base + (size_t)(r.y + yy) * g_finfo.line_length) + r.x;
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
	return g_fb + (size_t)page * g_vinfo.yres * g_finfo.line_length;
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

static double panel_refresh_hz(void)
{
	const struct fb_var_screeninfo *v = &g_vinfo;
	double htotal = (double)v->xres + v->left_margin + v->right_margin + v->hsync_len;
	double vtotal = (double)v->yres + v->upper_margin + v->lower_margin + v->vsync_len;
	double hz;

	if (!v->pixclock || !v->left_margin || !v->upper_margin) return 0;
	hz = 1e12 / ((double)v->pixclock * htotal * vtotal);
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

static void *flip_worker(void *arg)
{
	struct fb_var_screeninfo v = g_vinfo;

	pthread_mutex_lock(&g_flip_mx);
	while (!g_flip_stop) {
		int page;

		if (g_page_pending < 0) {
			pthread_cond_wait(&g_flip_cv, &g_flip_mx);
			continue;
		}
		page = g_page_pending;
		g_page_pending  = -1;
		g_page_inflight = page;
		pthread_mutex_unlock(&g_flip_mx);

		v.yoffset  = (uint32_t)page * v.yres;
		v.activate = FB_ACTIVATE_VBL;
		if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v) != 0)
			diatom_port_log(DIATOM_LOG_WARN, "pan failed in flip thread");
		else
			vbl_mark(diatom_port_now_us());

		pthread_mutex_lock(&g_flip_mx);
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
			memcpy(page_base(pg) + (size_t)y * g_finfo.line_length,
			       g_bd_px + (size_t)y * g_vinfo.xres, (size_t)g_vinfo.xres * sizeof *p);
}

static void park(diatom_park park_mode, int front)
{
	int pg;
	struct fb_var_screeninfo v;

	if (g_pages < 2 || g_fb_fd < 0) return;
	pg = g_pages - 1;

	if (park_mode == DIATOM_PARK_BLANK) {
		uint32_t *q = (uint32_t *)page_base(pg);
		size_t n = (size_t)g_vinfo.yres * g_finfo.line_length / sizeof *q, i;

		for (i = 0; i < n; i++) q[i] = g_opaque;
	} else {
		if (front == pg) return;
		memcpy(page_base(pg), page_base(front),
		       (size_t)g_vinfo.yres * g_finfo.line_length);
	}

	v = g_vinfo;
	v.yoffset  = (uint32_t)pg * v.yres;
	v.activate = FB_ACTIVATE_VBL;
	if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &v) != 0) return;
	pthread_mutex_lock(&g_flip_mx);
	g_page_front = pg;
	pthread_mutex_unlock(&g_flip_mx);
}

void diatom_port_present_stop(diatom_park park_mode)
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

	under = g_ov_live && g_ov_under && g_ov && ov_x0() >= 0 && ov_y0() >= 0 &&
	        (int)g_vinfo.xres <= UNDER_ROW_MAX;
	if (under) {
		size_t i, n = (size_t)g_ov_w * (size_t)g_ov_h;

		uy0 = ov_y0();
		ux0 = ov_x0();
		for (i = 0; i < n; i++)
			g_ov_under[i] = g_bd_px ? bd_px(ux0 + (int)(i % (size_t)g_ov_w), uy0 + (int)(i / (size_t)g_ov_w))
			                        : opaque;
	}
	bar_under = g_bar_live && (int)g_vinfo.xres <= UNDER_ROW_MAX;

	for (y = y0; y < y1; y++) {
		diatom_tap ty = g_rowmap[y - dst.y];
		uint32_t *row = (uint32_t *)(page + (size_t)y * g_finfo.line_length);
		bool band = under && y >= uy0 && y < uy0 + g_ov_h;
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
			int b = x1 < ux0 + g_ov_w ? x1 : ux0 + g_ov_w;
			if (b > a)
				memcpy(g_ov_under + (size_t)(y - uy0) * (size_t)g_ov_w + (a - ux0),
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

static diatom_plane g_planes[DIATOM_PLANES_MAX];
static int          g_nplanes;
static bool         g_plain;

void diatom_port_planes(const diatom_plane *planes, int n)
{
	if (!planes || n <= 0) { g_nplanes = 0; return; }
	if (n > DIATOM_PLANES_MAX) n = DIATOM_PLANES_MAX;
	memcpy(g_planes, planes, (size_t)n * sizeof *planes);
	g_nplanes = n;
}

void diatom_port_strength(int percent) { (void)percent; }
void diatom_port_overlay(const uint8_t *bgra, int w, int h, unsigned ms) { cpu_overlay(bgra, w, h, ms); }

void diatom_port_border(const uint8_t *bgra, int w, int h)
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

void diatom_port_present(const void *src, int w, int h, size_t pitch,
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

	g_ov_live = g_ov && diatom_port_now_us() < g_ov_until;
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

	page = page_take();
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
	g_presented = true;
	g_page_pending = page;
	pthread_cond_signal(&g_flip_cv);
	pthread_mutex_unlock(&g_flip_mx);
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
	if ((size_t)(v.yoffset + (unsigned)h) * g_finfo.line_length > g_fb_size ||
	    (size_t)(v.xoffset + (unsigned)w) * 4 > g_finfo.line_length)
		return false;
	for (y = 0; y < h; y++)
		memcpy(out + (size_t)y * (size_t)w,
		       g_fb + (size_t)(v.yoffset + (unsigned)y) * g_finfo.line_length + (size_t)v.xoffset * 4,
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

static char g_audio_dev[128];

static bool audio_open(const char *name)
{
	SDL_AudioSpec want, have;

	if (g_audio) { SDL_CloseAudioDevice(g_audio); g_audio = 0; }
	if (name && *name) setenv("AUDIODEV", name, 1);
	else               unsetenv("AUDIODEV");

	SDL_memset(&want, 0, sizeof want);
	want.freq     = AUDIO_RATE;
	want.format   = AUDIO_S16SYS;
	want.channels = 2;
	want.samples  = 1024;

	if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		return false;
	g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!g_audio) return false;
	SDL_PauseAudioDevice(g_audio, 0);
	return true;
}

bool diatom_port_audio_set(const char *name, char *actual, size_t cap)
{
	const char *want = name ? name : "";
	bool ok;

	if (!strcmp(want, "none")) {
		if (g_audio) { SDL_CloseAudioDevice(g_audio); g_audio = 0; }
		snprintf(g_audio_dev, sizeof g_audio_dev, "none");
		diatom_port_audio_get(actual, cap);
		return true;
	}
	if (g_audio && !strcmp(want, g_audio_dev)) {
		diatom_port_audio_get(actual, cap);
		return true;
	}
	ok = audio_open(want);
	if (!ok) {
		if (want[0] && audio_open(NULL)) g_audio_dev[0] = '\0';
		else if (!g_audio) snprintf(g_audio_dev, sizeof g_audio_dev, "none");
	} else {
		snprintf(g_audio_dev, sizeof g_audio_dev, "%s", want);
	}
	diatom_port_audio_get(actual, cap);
	return ok;
}

bool diatom_port_audio_start(void)
{
	if (g_audio) return true;
	if (audio_open(NULL)) {
		g_audio_dev[0] = '\0';
		return true;
	}
	return false;
}

void diatom_port_audio_get(char *out, size_t cap)
{
	if (out && cap) snprintf(out, cap, "%s", g_audio_dev);
}

size_t diatom_port_audio_write(const int16_t *frames, size_t n)
{
	size_t queued, room;

	if (g_audio && g_audio_dev[0] && SDL_GetAudioDeviceStatus(g_audio) == SDL_AUDIO_STOPPED) {
		g_audio_dev[0] = '\0';
		audio_open(NULL);
	}
	if (!g_audio || !frames || !n) return 0;
	queued = diatom_port_audio_queued();
	room   = queued >= (size_t)AUDIO_BUFFER_FRAMES ? 0 : (size_t)AUDIO_BUFFER_FRAMES - queued;
	if (n > room) n = room;
	if (!n) return 0;
	SDL_QueueAudio(g_audio, frames, (Uint32)(n * AUDIO_FRAME_BYTES));
	return n;
}

size_t diatom_port_audio_queued(void)
{
	if (!g_audio) return 0;
	return SDL_GetQueuedAudioSize(g_audio) / AUDIO_FRAME_BYTES;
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

void diatom_port_input_poll(void)
{
	struct input_event ev[32];
	SDL_Event sev;
	const uint32_t before = g_buttons;
	ssize_t n;
	size_t i, k;

	gain_jack_poll();
	while (SDL_PollEvent(&sev))
		if (sev.type == SDL_QUIT) g_quit = true;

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
	g_pressed |= g_buttons & ~before;
}

uint32_t diatom_port_input_state(void)   { return g_buttons; }
uint32_t diatom_port_input_pressed(void) { return g_pressed; }
bool diatom_port_input_axes(int16_t axes[4]) { (void)axes; return false; }
bool diatom_port_input_lstick(int16_t *x, int16_t *y) { (void)x; (void)y; return false; }

void diatom_port_input_reset(void)
{
	struct input_event ev[32];

	SDL_PumpEvents();
	SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
	while (g_pad_fd >= 0 && read(g_pad_fd, ev, sizeof ev) > 0) { }
	memset(g_vol_key, 0, sizeof g_vol_key);
	g_pressed = 0;
	pad_resync();
}

/* ---- Rumble ---- */

bool diatom_port_rumble(uint16_t strong, uint16_t weak, float scale)
{
	if (!g_rumble_ok) return false;
	if (scale < 0.0f) scale = 0.0f;
	if (scale > 1.0f) scale = 1.0f;
	return evdev_rumble_set((uint16_t)lroundf((float)strong * scale),
	                        (uint16_t)lroundf((float)weak * scale));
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
	case DIATOM_LEVEL_BRIGHTNESS: return g_disp_fd >= 0 ? BRIGHT_LEVELS + 1 : 0;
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
	if (g_disp_fd < 0 || !g_presented) return;
	panelgamma_sunxi_apply(g_disp_fd, &g_gamma_color);
}

bool diatom_port_level_plugged(void) { return __atomic_exchange_n(&g_jack_moved, false, __ATOMIC_RELAXED); }
int  diatom_port_level_boost_cells(void) { return 0; }

void diatom_port_power_hold(bool on, unsigned ms, unsigned at, bool done)
{
	ds_theme colors;
	int theme = themefile_read_bar(THEME_FILE, &colors);
	uint64_t now = diatom_port_now_us();
	float a, rise;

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
}

bool diatom_port_should_quit(void) { return g_quit; }

bool diatom_port_capture(const char *path)
{
	SDL_Surface *s, *rgb;
	bool ok;
	int front;

	if (!g_fb || !path) return false;
	front = flip_drain();
	s = SDL_CreateRGBSurfaceFrom(page_base(front),
	                             (int)g_vinfo.xres, (int)g_vinfo.yres, 32,
	                             (int)g_finfo.line_length,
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
unsigned diatom_port_refreshes_missed(void) { return 0; }

void diatom_port_fast_clock(bool cpu, bool gpu)
{
	(void)gpu;
	diatom_cpufreq_hold_top(cpu);
}

void diatom_port_power(int level) { (void)level; }
void diatom_port_power_invalidate(void) { }

/* CPU-only port initially (2-page fb0); GPU core stubs */
bool      diatom_port_gpu_begin(const diatom_gpu_spec *spec) { (void)spec; return false; }
void      diatom_port_gpu_end(void) { }
uintptr_t diatom_port_gpu_target(void) { return 0; }
void     *diatom_port_gpu_proc(const char *name) { (void)name; return NULL; }
void      diatom_port_present_gpu(int w, int h, diatom_rect dst, diatom_filter filter) { (void)w; (void)h; (void)dst; (void)filter; }
bool      diatom_port_gpu_read(void *xrgb, int *w, int *h, size_t cap) { (void)xrgb; (void)w; (void)h; (void)cap; return false; }

/* ---- Init & Shutdown ---- */

bool diatom_port_init(diatom_port_caps *out)
{
	g_mixer_fd = open("/dev/snd/controlC0", O_RDWR);
	g_disp_fd  = open("/dev/disp", O_RDWR);
	mixer_defaults();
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

	g_pages = (int)(g_finfo.smem_len / ((size_t)g_vinfo.yres * g_finfo.line_length));
	if (g_pages > FB_PAGES) g_pages = FB_PAGES;
	if (g_pages < 1) { fprintf(stderr, "fb0 too small for one page\n"); return false; }

	g_fb_size = (size_t)g_pages * g_vinfo.yres * g_finfo.line_length;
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

	port_logf(DIATOM_LOG_INFO,
	          "rgsp: fb %ux%u stride %u, %d page(s), audio %d Hz, gamepad %s, rumble %s",
	          g_vinfo.xres, g_vinfo.yres, g_finfo.line_length, g_pages,
	          AUDIO_RATE, g_pad_fd >= 0 ? "found" : "none", g_rumble_ok ? "ok" : "none");

	out->surface_w           = (int)g_vinfo.xres;
	out->surface_h           = (int)g_vinfo.yres;
	out->audio_rate          = AUDIO_RATE;
	out->audio_buffer_frames = AUDIO_BUFFER_FRAMES;
	out->present_blocks      = false;
	out->gpu                 = false;
	out->audio_on_demand     = true;
	out->refresh_hz          = panel_refresh_hz();
	if (out->refresh_hz > 0) g_vbl_nominal = g_vbl_period = 1e6 / out->refresh_hz;
	out->rumble              = g_rumble_ok;
	return true;
}

void diatom_port_shutdown(void)
{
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
	free(g_bd_px);
	g_ov_under = NULL;
	g_ov_under_cap = 0;
	g_bd_px = NULL;
	if (g_mixer_fd >= 0) { close(g_mixer_fd); g_mixer_fd = -1; }
	if (g_disp_fd >= 0)  { close(g_disp_fd);  g_disp_fd = -1; }
	if (g_fb)            munmap(g_fb, g_fb_size);
	if (g_fb_fd >= 0)    close(g_fb_fd);
	if (g_pad_fd >= 0)   close(g_pad_fd);
	if (g_audio)         SDL_CloseAudioDevice(g_audio);
	SDL_Quit();
}
