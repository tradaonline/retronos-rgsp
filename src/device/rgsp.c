/* SPDX-License-Identifier: GPL-3.0-only */
/* Anbernic RG SP (Allwinner H700 + Mali-G31 MP2 on 4.9.170 fbdev) platform layer.
 * Uses SDL2 malifb + opengles2 for the 720x480 panel (scaling the 1152x768 3:2
 * canvas via screen_tex), Linux evdev with ABS_HAT0X/Y translation, EV_FF rumble
 * on ANBERNIC-keys, sunxi-disp /dev/disp backlight + TCON gamma, ALSA audiocodec
 * ('lineout volume') + extcon0 jack sense, and AXP2202 battery/charger telemetry. */
#include "audioout.h"
#include "charging.h"
#include "charging_rule.h"
#include "clamp.h"
#include "db.h"
#include "device.h"
#include "fileio.h"
#include "gadget.h"
#include "levels.h"
#include "nightkeep.h"
#include "panelgamma.h"
#include "panelgamma_sunxi.h"
#include "platform.h"
#include "portmenu.h"
#include "screenfx_draw.h"
#include "inengine.h"
#include "thermal.h"
#include "wdog.h"
#include "keymap.h"
#include "spawn.h"
#include "stickcal.h"
#include "usbpeer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#ifdef __linux__
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "evcode_linux.h"
#include "rgsp_extpad.h"
#include "rgsp_hdmi.h"
#include "rgsp_jack.h"
#endif
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *screen_tex;
static SDL_Rect screen_dst;
static int surf_w, surf_h;
static struct { bool on, has_src; SDL_Texture *tex; SDL_Rect src, dst; SDL_Color bg; } under;

#define BITS_PER_LONG   (8 * (int)sizeof(long))
#define NLONGS(max)     (((max) + BITS_PER_LONG) / BITS_PER_LONG)
#define BIT_IS_SET(a,b) (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

#ifdef __linux__
static void lid_read(void);
#endif
static int fd_pad = -1;
static int fd_power = -1;
static int dbg_input;
static bool hdmi_active;
#ifdef __linux__
static rgsp_extpad_mon extpad = RGSP_EXTPAD_MON_INIT;
static rgsp_hdmi_mon hdmi_mon = RGSP_HDMI_MON_INIT;
static uint32_t ext_prev_buttons;
static uint32_t ext_stick_dir;
static int ext_port = 1;
static int ext_layout = RGSP_EXT_LAYOUT_NINTENDO;

static in_button ext_to_in_button(int b)
{
	switch (b) {
	case RGSP_EXT_UP:     return IN_UP;
	case RGSP_EXT_DOWN:   return IN_DOWN;
	case RGSP_EXT_LEFT:   return IN_LEFT;
	case RGSP_EXT_RIGHT:  return IN_RIGHT;
	case RGSP_EXT_A:      return IN_ACCEPT;
	case RGSP_EXT_B:      return IN_BACK;
	case RGSP_EXT_X:      return IN_X;
	case RGSP_EXT_Y:      return IN_Y;
	case RGSP_EXT_L1:     return IN_L1;
	case RGSP_EXT_R1:     return IN_R1;
	case RGSP_EXT_L2:     return IN_L2;
	case RGSP_EXT_R2:     return IN_R2;
	case RGSP_EXT_SELECT: return IN_SELECT;
	case RGSP_EXT_START:  return IN_START;
	case RGSP_EXT_MENU:   return IN_MENU;
	case RGSP_EXT_L3:     return IN_L3;
	case RGSP_EXT_R3:     return IN_R3;
	default:              return IN_NONE;
	}
}
#endif

bool plat_extpad_connected(void)
{
#ifdef __linux__
	return extpad.fd >= 0;
#else
	return false;
#endif
}

void plat_extpad_config(int port, int layout)
{
#ifdef __linux__
	ext_port = (port == 2) ? 2 : 1;
	ext_layout = (layout == RGSP_EXT_LAYOUT_XBOX) ? RGSP_EXT_LAYOUT_XBOX : RGSP_EXT_LAYOUT_NINTENDO;
	rgsp_extpad_cfg_write(ext_port, ext_layout);
	rgsp_extpad_set_layout(&extpad, ext_layout);
#else
	(void)port; (void)layout;
#endif
}

const char *P_ROOT = "/mnt/SDCARD/ZyperOS";
const char *P_CARD = "/mnt/SDCARD";
const char *P_ROMS = "/mnt/SDCARD/Roms";
#ifndef ZYPEROS_DEVICE_ID
#define ZYPEROS_DEVICE_ID "rgsp"
#endif
const char *P_USERDATA = "/mnt/SDCARD/.userdata/" ZYPEROS_DEVICE_ID;
/* P_ROOT is the root squashfs here, read-only (rgsp-ui-start) */
const char *P_STATE = "/mnt/SDCARD/.userdata/" ZYPEROS_DEVICE_ID;
const char *P_SHARED = "/mnt/SDCARD/.userdata/shared";
const char *P_WEB = "/mnt/SDCARD/ZyperOS/res/web";
const char *P_FONT = "/mnt/SDCARD/ZyperOS/menu.ttf";

SDL_Renderer *plat_renderer(void) { return ren; }

int plat_boot_theme(const char *text) { (void)text; return 0; }

static bool fx_done;
static SDL_Texture *bend_tex;

static bool bending(void) { return sfx_on() && sfx_curved(); }

static SDL_Texture *window_target(void) { return screen_tex; }

static SDL_Texture *screen_target(void)
{
	if (!bending()) return window_target();
	if (!bend_tex) {
		bend_tex = SDL_CreateTexture(ren, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET,
		                             ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H);
		if (bend_tex) SDL_SetTextureBlendMode(bend_tex, SDL_BLENDMODE_NONE);
	}
	return bend_tex;
}

void plat_screen_finish(void)
{
	SDL_Rect all = { 0, 0, ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H };
	bool in_tex = bend_tex && SDL_GetRenderTarget(ren) == bend_tex;

	if (in_tex && !bending()) {
		SDL_SetRenderTarget(ren, window_target());
		SDL_RenderCopy(ren, bend_tex, NULL, &all);
		in_tex = false;
	}
	if (fx_done || !sfx_on()) return;
	fx_done = true;
	if (sfx_curved()) {
		if (in_tex) {
			Uint8 cr, cg, cb, ca;

			SDL_SetRenderTarget(ren, window_target());
			SDL_GetRenderDrawColor(ren, &cr, &cg, &cb, &ca);
			SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
			SDL_RenderClear(ren);
			SDL_SetRenderDrawColor(ren, cr, cg, cb, ca);
			sfx_draw_curved(ren, bend_tex, &all, 0.0);
		} else {
			sfx_bend_target(ren, ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H);
		}
	}
	sfx_draw_mask(ren, ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H, &all, 0.0);
}

bool plat_screen_shader_in_frame(void) { return sfx_on(); }

static void show_scaled(void)
{
	SDL_SetRenderTarget(ren, NULL);
	SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
	SDL_RenderClear(ren);
	if (under.on) {
		static SDL_BlendMode premul;
		float sx = (float)screen_dst.w / ZYPEROS_SCREEN_W, sy = (float)screen_dst.h / ZYPEROS_SCREEN_H;
		SDL_FRect r = { screen_dst.x + under.dst.x * sx, screen_dst.y + under.dst.y * sy,
		                under.dst.w * sx, under.dst.h * sy };
		SDL_Rect bg = screen_dst;

		if (!premul)
			premul = SDL_ComposeCustomBlendMode(
				SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
				SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
		SDL_SetRenderDrawColor(ren, under.bg.r, under.bg.g, under.bg.b, 255);
		SDL_RenderFillRect(ren, &bg);
		if (under.tex) SDL_RenderCopyF(ren, under.tex, under.has_src ? &under.src : NULL, &r);
		SDL_SetTextureBlendMode(screen_tex, premul);
		under.on = false;
	} else {
		SDL_SetTextureBlendMode(screen_tex, SDL_BLENDMODE_NONE);
	}
	SDL_RenderCopy(ren, screen_tex, NULL, &screen_dst);
	SDL_RenderPresent(ren);
	SDL_SetRenderTarget(ren, screen_tex);
}

bool plat_screen_kept(void) { return false; }

/* rgsp-ui-start takes the card's read-ahead off until the first frame and puts
 * it back then; a game resumed at the start is read sequentially before that,
 * so restore Linux's 128 KiB default here before resume_start() runs. */
void plat_boot_read_done(void)
{
#ifdef __linux__
	static const char ra[] = "/sys/block/mmcblk0/queue/read_ahead_kb";
	int fd = open(ra, O_WRONLY | O_CLOEXEC);

	if (fd < 0 || write(fd, "128\n", 4) != 4)
		fprintf(stderr, "boot: %s: %s\n", ra, strerror(errno));
	if (fd >= 0) close(fd);
#endif
}

void plat_present(void)
{
	static bool shown;
	Uint8 r, g, b, a;

	plat_grab_frame(ren, under.on ? &(plat_under){ under.tex, under.src, under.dst, under.bg } : NULL);
	wdog_feed();
	plat_overlay_present(ren);
	plat_screen_finish();
	if (screen_tex) {
		SDL_GetRenderDrawColor(ren, &r, &g, &b, &a);
		show_scaled();
		SDL_SetRenderDrawColor(ren, r, g, b, a);
	} else {
		SDL_RenderPresent(ren);
	}
	if (!shown) {
#ifdef __linux__
		static bool clock_logged, ready_sent;
		struct timespec now;
		char line[64];
		int fd, rfd;

		if (!clock_logged) {
			clock_gettime(CLOCK_BOOTTIME, &now);
			snprintf(line, sizeof line, "zyperos: first frame at %.3f s\n",
			         now.tv_sec + now.tv_nsec / 1e9);
			if ((fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC)) >= 0) {
				if (write(fd, line, strlen(line)) < 0) { /* not fatal */ }
				close(fd);
			}
			clock_logged = true;
		}
		if (!ready_sent && (rfd = open("/tmp/zyperos_ready", O_WRONLY | O_NONBLOCK | O_CLOEXEC)) >= 0) {
			if (write(rfd, "1\n", 2) >= 0) ready_sent = true;
			close(rfd);
		}
		if (ready_sent) shown = true;
#else
		shown = true;
#endif
	}
	fx_done = false;
	if (bending()) SDL_SetRenderTarget(ren, screen_target());
}

void plat_draw_to_screen(void) { SDL_SetRenderTarget(ren, screen_target()); }
SDL_Texture *plat_shown(void) { return window_target(); }

bool plat_display_surface(int *w, int *h)
{
	if (surf_w <= 0 || surf_h <= 0) return false;
	*w = surf_w;
	*h = surf_h;
	return true;
}

void plat_video_under(SDL_Texture *tex, const SDL_Rect *src, const SDL_Rect *dst, SDL_Color bg)
{
	SDL_BlendMode mode;

	if (!screen_tex || bending()) {
		SDL_SetRenderDrawColor(ren, bg.r, bg.g, bg.b, 255);
		SDL_RenderClear(ren);
		if (tex) SDL_RenderCopy(ren, tex, src, dst);
		return;
	}
	under.on = true;
	under.tex = tex;
	under.has_src = src != NULL;
	under.src = src ? *src : (SDL_Rect){ 0, 0, 0, 0 };
	under.dst = dst ? *dst : (SDL_Rect){ 0, 0, 0, 0 };
	under.bg = bg;
	SDL_SetRenderTarget(ren, screen_tex);
	SDL_GetRenderDrawBlendMode(ren, &mode);
	SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
	SDL_RenderClear(ren);
	SDL_SetRenderDrawBlendMode(ren, mode);
}

bool plat_save_screen(const char *path) { (void)path; return false; }

#define SAVE_W (ZYPEROS_SCREEN_W * 5 / 8)
#define SAVE_H 480
bool plat_save_screen_hidden(const char *path)
{
#ifdef __linux__
	const int w = ZYPEROS_SCREEN_W, h = ZYPEROS_SCREEN_H;
	uint32_t *in = malloc((size_t)w * h * 4), *out = malloc((size_t)SAVE_W * SAVE_H * 4);
	bool ok = false;
	FILE *f;
	int x, y;

	if (in && out && ren &&
	    SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_XRGB8888, in, w * 4) == 0) {
		for (y = 0; y < SAVE_H; y++) {
			int y0 = y * h / SAVE_H, y1 = ((y + 1) * h - 1) / SAVE_H;

			for (x = 0; x < SAVE_W; x++) {
				int x0 = x * w / SAVE_W, x1 = ((x + 1) * w - 1) / SAVE_W;
				uint32_t a = in[(size_t)y0 * w + x0], b = in[(size_t)y0 * w + x1];
				uint32_t c = in[(size_t)y1 * w + x0], d = in[(size_t)y1 * w + x1];
				uint32_t v = 0;
				int k;

				for (k = 0; k < 24; k += 8)
					v |= (((a >> k & 255) + (b >> k & 255) +
					       (c >> k & 255) + (d >> k & 255) + 2) / 4) << k;
				out[(size_t)y * SAVE_W + x] = v;
			}
		}
		if ((f = fopen(path, "wb"))) {
			ok = fwrite(out, 4, (size_t)SAVE_W * SAVE_H, f) == (size_t)SAVE_W * SAVE_H;
			if (fclose(f) != 0) ok = false;
		}
	}
	free(in);
	free(out);
	return ok;
#else
	(void)path;
	return false;
#endif
}

static void panel_seen(int *w, int *h)
{
	const device_profile *p = plat_profile();

	*w = p->screen.turn % 180 ? p->screen.panel_h : p->screen.panel_w;
	*h = p->screen.turn % 180 ? p->screen.panel_w : p->screen.panel_h;
}

SDL_Texture *plat_load_screen(const char *path)
{
	FILE *f = fopen(path, "rb");
	unsigned char hdr[8];
	uint32_t *px = NULL;
	SDL_Surface *sf = NULL;
	SDL_Texture *tex = NULL;
	size_t i, n;
	int w, h, pw, ph;

	if (!f) return NULL;
	if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr || memcmp(hdr, PORT_MENU_MAGIC, 4)) goto done;
	w = hdr[4] | hdr[5] << 8;
	h = hdr[6] | hdr[7] << 8;
	panel_seen(&pw, &ph);
	if (w != pw || h != ph) goto done;
	n = (size_t)w * (size_t)h;
	if (!(sf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888))) goto done;
	if (sf->pitch != w * 4 && !(px = malloc(n * 4))) goto done;
	if (fread(px ? px : sf->pixels, 4, n, f) != n) goto done;
	for (i = 0; i < (size_t)h; i++) {
		uint32_t *row = (uint32_t *)((uint8_t *)sf->pixels + i * (size_t)sf->pitch);
		size_t x;

		if (px) memcpy(row, px + i * (size_t)w, (size_t)w * 4);
		for (x = 0; x < (size_t)w; x++) row[x] |= 0xFF000000u;
	}
	tex = SDL_CreateTextureFromSurface(ren, sf);
done:
	if (sf) SDL_FreeSurface(sf);
	free(px);
	fclose(f);
	return tex;
}

bool plat_video_init(void)
{
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#ifdef __linux__
	SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
#endif
	if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
		fprintf(stderr, "video init: %s\n", SDL_GetError());
		return false;
	}
	SDL_ShowCursor(SDL_DISABLE);
	bool headless = getenv("ZYPEROS_HEADLESS") != NULL;
	int pw, ph;
	panel_seen(&pw, &ph);
#ifdef __linux__
	hdmi_active = access("/tmp/rgsp_hdmi", F_OK) == 0;
	if (!headless) {
		int fb_fd = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
		if (fb_fd >= 0) {
			struct fb_var_screeninfo vi;
			if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vi) == 0 && vi.xres > 0 && vi.yres > 0) {
				pw = (int)vi.xres;
				ph = (int)vi.yres;
			}
			close(fb_fd);
		}
	}
#endif
	bool scaled = !headless && (pw != ZYPEROS_SCREEN_W || ph != ZYPEROS_SCREEN_H);
	int ww = scaled ? pw : ZYPEROS_SCREEN_W;
	int wh = scaled ? ph : ZYPEROS_SCREEN_H;
	surf_w = pw;
	surf_h = ph;

	win = SDL_CreateWindow("ZyperOS", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, ww, wh,
	                       headless ? SDL_WINDOW_HIDDEN : SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
	if (!win) {
		fprintf(stderr, "window: %s\n", SDL_GetError());
		return false;
	}
	ren = SDL_CreateRenderer(win, -1, headless ? SDL_RENDERER_SOFTWARE
	                                           : SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if (!ren) {
		fprintf(stderr, "renderer: %s\n", SDL_GetError());
		return false;
	}
	SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
	if (scaled) {
		screen_tex = SDL_CreateTexture(ren, PLAT_TARGET_FORMAT, SDL_TEXTUREACCESS_TARGET,
		                               ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H);
		if (!screen_tex) {
			fprintf(stderr, "screen texture: %s\n", SDL_GetError());
			return false;
		}
		if (ww * ZYPEROS_SCREEN_H > wh * ZYPEROS_SCREEN_W) {
			int dw = wh * ZYPEROS_SCREEN_W / ZYPEROS_SCREEN_H;
			screen_dst = (SDL_Rect){ (ww - dw) / 2, 0, dw, wh };
		} else if (ww * ZYPEROS_SCREEN_H < wh * ZYPEROS_SCREEN_W) {
			int dh = ww * ZYPEROS_SCREEN_H / ZYPEROS_SCREEN_W;
			screen_dst = (SDL_Rect){ 0, (wh - dh) / 2, ww, dh };
		} else {
			screen_dst = (SDL_Rect){ 0, 0, ww, wh };
		}
		SDL_SetRenderTarget(ren, screen_tex);
		fprintf(stderr, "video: the %dx%d canvas scaled onto %dx%d (dst %d,%d %dx%d)\n",
		        ZYPEROS_SCREEN_W, ZYPEROS_SCREEN_H, ww, wh,
		        screen_dst.x, screen_dst.y, screen_dst.w, screen_dst.h);
	}
	SDL_RendererInfo info;
	if (SDL_GetRendererInfo(ren, &info) == 0)
		fprintf(stderr, "renderer: %s, driver: %s, vsync %s\n",
		        info.name, SDL_GetCurrentVideoDriver(),
		        (info.flags & SDL_RENDERER_PRESENTVSYNC) ? "granted" : "DECLINED");
	return true;
}

void plat_video_quit(void)
{
	plat_osd_forget();
	sfx_forget();
	if (bend_tex) { SDL_DestroyTexture(bend_tex); bend_tex = NULL; }
	if (screen_tex) { SDL_DestroyTexture(screen_tex); screen_tex = NULL; }
	under.on = false;
	if (ren) { SDL_DestroyRenderer(ren); ren = NULL; }
	if (win) { SDL_DestroyWindow(win); win = NULL; }
	surf_w = surf_h = 0;
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void plat_video_reclaim(void)
{
	if (!win || !ren) return;
	SDL_RenderFlush(ren);
	SDL_RaiseWindow(win);
	SDL_GL_SetSwapInterval(1);
	SDL_SetRenderTarget(ren, screen_target());
}

/* ---- input & EV_FF rumble ---- */

#ifdef __linux__
static char pad_path[32];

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
		if (atoi(buf) > 10 && write(fd, "10", 2) == 2)
			fprintf(stderr, "input: %s poll %dms -> 10ms\n", evname, atoi(buf));
	}
	close(fd);
}

static void input_scan(void)
{
	unsigned long keys[NLONGS(KEY_MAX)];
	char path[32], evname[16];
	int i, fd;

	for (i = 0; i < 32; i++) {
		bool kept = true;

		snprintf(evname, sizeof evname, "event%d", i);
		snprintf(path, sizeof path, "/dev/input/%s", evname);
		if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) continue;
		memset(keys, 0, sizeof keys);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
		if (fd_pad < 0 && BIT_IS_SET(keys, BTN_SOUTH)) {
			fd_pad = fd;
			snprintf(pad_path, sizeof pad_path, "%s", path);
			quicken_pad_poll(evname);
		} else if (fd_power < 0 && BIT_IS_SET(keys, KEY_POWER)) {
			fd_power = fd;
		} else {
			kept = false;
		}
		if (!kept) close(fd);
	}
}
#endif

bool plat_input_init(void)
{
	char marker[512];
	snprintf(marker, sizeof marker, "%s/.input_debug", P_ROOT);
	dbg_input = getenv("ZYPEROS_INPUT_DEBUG") != NULL || access(marker, F_OK) == 0;
#ifdef __linux__
	ext_port = db_get_int(db_dev(), "bt_pad_port", 1);
	if (ext_port != 1 && ext_port != 2) ext_port = 1;
	ext_layout = db_get_int(db_dev(), "bt_pad_layout", RGSP_EXT_LAYOUT_NINTENDO);
	if (ext_layout != RGSP_EXT_LAYOUT_NINTENDO && ext_layout != RGSP_EXT_LAYOUT_XBOX)
		ext_layout = RGSP_EXT_LAYOUT_NINTENDO;
	rgsp_extpad_cfg_write(ext_port, ext_layout);
	rgsp_extpad_init(&extpad, ext_layout);
	if (fd_pad < 0 || fd_power < 0) input_scan();
	lid_read();
	if (fd_pad < 0)   fprintf(stderr, "input: no gamepad found\n");
	if (fd_power < 0) fprintf(stderr, "input: no power key found\n");
#endif
	return true;
}

void plat_input_flush(void)
{
	SDL_Event e;

	SDL_PumpEvents();
	while (SDL_PollEvent(&e)) { }
#ifdef __linux__
	{
		struct input_event ev;
		int fds[2] = { fd_power, fd_pad }, i;
		for (i = 0; i < 2; i++)
			while (fds[i] >= 0 && read(fds[i], &ev, sizeof ev) == (ssize_t)sizeof ev) { }
		rgsp_extpad_flush(&extpad);
		ext_prev_buttons = extpad.buttons;
		ext_stick_dir = 0;
	}
#endif
	plat_menu_forget();
}

void plat_input_settle(in_state *st)
{
	plat_input_flush();
	memset(st, 0, sizeof *st);
}

void plat_input_quit(void)
{
#ifdef __linux__
	rgsp_extpad_close(&extpad);
	rgsp_hdmi_close(&hdmi_mon);
#endif
}

void plat_input_alone(void)
{
#ifdef __linux__
	const int fds[2] = { fd_pad, fd_power };
	int i;

	for (i = 0; i < 2; i++)
		if (fds[i] >= 0) ioctl(fds[i], EVIOCGRAB, 1);
#endif
}

bool plat_rumble_buzz(float scale, int ms)
{
#ifdef __linux__
	static int ff_fd = -1;
	static int ff_id = -1;
	struct ff_effect eff;
	struct input_event ev;
	uint16_t mag;

	if (!plat_has_rumble()) return false;
	if (scale <= 0.0f || ms <= 0) return true;
	mag = scale >= 1.0f ? 0xffff : (uint16_t)(scale * 65535.0f);
	if (ext_port == 1 && rgsp_extpad_has_rumble(&extpad))
		return rgsp_extpad_rumble_write(&extpad, mag, mag, (uint16_t)(ms > 2500 ? 2500 : ms));
	if (!pad_path[0]) return false;
	if (ff_fd < 0) {
		unsigned long ff[NLONGS(FF_MAX)];

		if (fd_pad < 0) return false;
		memset(ff, 0, sizeof ff);
		if (ioctl(fd_pad, EVIOCGBIT(EV_FF, sizeof ff), ff) < 0 || !BIT_IS_SET(ff, FF_RUMBLE))
			return false;
		ff_fd = open(pad_path, O_RDWR | O_CLOEXEC);
		if (ff_fd < 0) return false;
	}
	memset(&eff, 0, sizeof eff);
	eff.type = FF_RUMBLE;
	eff.id = ff_id;
	eff.replay.length = (uint16_t)(ms > 5000 ? 5000 : ms);
	eff.u.rumble.strong_magnitude = mag;
	eff.u.rumble.weak_magnitude = mag;
	if (ioctl(ff_fd, EVIOCSFF, &eff) < 0) return false;
	ff_id = eff.id;
	memset(&ev, 0, sizeof ev);
	ev.type = EV_FF;
	ev.code = (uint16_t)ff_id;
	ev.value = 1;
	return write(ff_fd, &ev, sizeof ev) == (ssize_t)sizeof ev;
#else
	(void)scale; (void)ms;
	return false;
#endif
}

/* The lid's hall sensor, on the PMIC's key device beside POWER (axp2202-pek,
 * the vendor driver's hall_key): KEY_INSERT pressed as the lid closes,
 * KEY_DELETE as it opens, each held about a second (evtest on the RG SP;
 * dmesg "hall_press_work_func: state=0" and "state=1"). Shut locks and open
 * unlocks, as MENU's lock chord and its unlock (plat_lid_set, platform.h).
 *
 * Where it is at the start: the hall line's own level. The driver's hallkey
 * attribute (1 open, 0 shut, which Slot-Pro reads) is written only by its
 * interrupt, and a power-on with the lid shut raises none: it read "1" with
 * the lid shut, and dmesg had no hall_switch_isr until the lid opened at
 * 44 s (2026-12-10, proven on the RG SP). The line is hall_key in the
 * device tree, <&pio PE 7>, gpio 135, held by the driver as "hall switch".
 * gpiolib's debugfs page reads it (chip->get, the pin's data register)
 * without asking for the pin or changing it, so the driver keeps it. It went
 * lo shut and hi open with the lid, over two closings, and led hallkey by
 * the driver's work's delay (2026-12-10). No such line, or debugfs not
 * mounted (inittab mounts it): hallkey, as before. */
#define LID_CLOSED_KEY KEY_INSERT
#define LID_OPENED_KEY KEY_DELETE
#define LID_SYSFS      "/sys/class/power_supply/axp2202-battery/hallkey"
#define LID_GPIO_PAGE  "/sys/kernel/debug/gpio"
#define LID_GPIO_LABEL "|hall switch"

#ifdef __linux__
/* True for the lid's keys, which are nothing else */
static bool lid_event(const struct input_event *ev)
{
	if (ev->type != EV_KEY || (ev->code != LID_CLOSED_KEY && ev->code != LID_OPENED_KEY)) return false;
	if (hdmi_active) {
		plat_lid_set(false);
		return true;
	}
	if (ev->value == 1) plat_lid_set(ev->code == LID_CLOSED_KEY);
	return true;
}

/* The hall line's level from gpiolib's debugfs page: 1 shut (lo), 0 open
 * (hi), -1 not found */
static int lid_gpio(void)
{
	char line[160];
	int shut = -1;
	FILE *f = fopen(LID_GPIO_PAGE, "r");

	while (f && shut < 0 && fgets(line, sizeof line, f)) {
		const char *at = strstr(line, LID_GPIO_LABEL);

		if (!at || !strstr(at, ") in ")) continue;
		if (strstr(at, " lo")) shut = 1;
		else if (strstr(at, " hi")) shut = 0;
	}
	if (f) fclose(f);
	return shut;
}

static void lid_read(void)
{
	char buf[8] = "";
	int line = lid_gpio();
	FILE *f = fopen(LID_SYSFS, "r");

	if (f) {
		if (!fgets(buf, sizeof buf, f)) buf[0] = '\0';
		fclose(f);
	}
	fprintf(stderr, "lid: at start, the hall line %s, hallkey %c\n",
	        line < 0 ? "not read" : line ? "lo (shut)" : "hi (open)", buf[0] ? buf[0] : '?');
	if (hdmi_active) {
		plat_lid_set(false);
		return;
	}
	if (line >= 0) plat_lid_set(line == 1);
	else if (buf[0] == '0' || buf[0] == '1') plat_lid_set(buf[0] == '0');
}
#endif

static void poll_fd(int fd, in_state *st)
{
#ifdef __linux__
	struct input_event ev;
	static int hat_x, hat_y;

	while (fd >= 0 && read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
		if (ev.type == EV_ABS && fd == fd_pad) {
			if (ev.code == ABS_HAT0X) {
				if (ev.value < 0 && hat_x >= 0) plat_in_key(st, BTN_DPAD_LEFT, 1);
				else if (ev.value >= 0 && hat_x < 0) plat_in_key(st, BTN_DPAD_LEFT, 0);
				if (ev.value > 0 && hat_x <= 0) plat_in_key(st, BTN_DPAD_RIGHT, 1);
				else if (ev.value <= 0 && hat_x > 0) plat_in_key(st, BTN_DPAD_RIGHT, 0);
				hat_x = ev.value;
			} else if (ev.code == ABS_HAT0Y) {
				if (ev.value < 0 && hat_y >= 0) plat_in_key(st, BTN_DPAD_UP, 1);
				else if (ev.value >= 0 && hat_y < 0) plat_in_key(st, BTN_DPAD_UP, 0);
				if (ev.value > 0 && hat_y <= 0) plat_in_key(st, BTN_DPAD_DOWN, 1);
				else if (ev.value <= 0 && hat_y > 0) plat_in_key(st, BTN_DPAD_DOWN, 0);
				hat_y = ev.value;
			} else {
				plat_in_abs(ev.code, ev.value);
			}
		} else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
			plat_in_sync(st);
		} else if (ev.type == EV_KEY) {
			if (dbg_input) fprintf(stderr, "[in] fd=%d code=%d val=%d\n", fd, ev.code, ev.value);
			if (fd == fd_power && lid_event(&ev)) continue;
			plat_in_key(st, ev.code, ev.value);
		}
	}
	plat_in_sync(st);
#else
	(void)fd; (void)st;
#endif
}

static in_button map_key(SDL_Scancode sc) { return keymap_button(sc); }

void plat_input_wait(unsigned ms)
{
	struct pollfd p[5];
	nfds_t n = 0;

	if (fd_pad >= 0)         p[n++] = (struct pollfd){ .fd = fd_pad,        .events = POLLIN };
	if (fd_power >= 0)       p[n++] = (struct pollfd){ .fd = fd_power,      .events = POLLIN };
#ifdef __linux__
	if (extpad.fd >= 0)      p[n++] = (struct pollfd){ .fd = extpad.fd,     .events = POLLIN };
	if (extpad.nl_fd >= 0)   p[n++] = (struct pollfd){ .fd = extpad.nl_fd,  .events = POLLIN };
	if (rgsp_hdmi_nl_fd(&hdmi_mon) >= 0)
		p[n++] = (struct pollfd){ .fd = rgsp_hdmi_nl_fd(&hdmi_mon), .events = POLLIN };
#endif
	wdog_feed();
	ms = plat_input_wait_hook(plat_power_wait(ms));
	if (!n) { SDL_Delay(ms); return; }
	poll(p, n, (int)ms);
}

#ifdef __linux__
static void extpad_launcher_poll(in_state *st)
{
	uint32_t cur, diff;
	int16_t lx, ly;

	rgsp_extpad_poll(&extpad);
	if (extpad.fd >= 0 && extpad.has_lstick) {
		lx = extpad.axes[0];
		ly = extpad.axes[1];
		if (lx < -18000)      ext_stick_dir = (ext_stick_dir & ~RGSP_EXT_BIT(RGSP_EXT_RIGHT)) | RGSP_EXT_BIT(RGSP_EXT_LEFT);
		else if (lx > 18000)  ext_stick_dir = (ext_stick_dir & ~RGSP_EXT_BIT(RGSP_EXT_LEFT)) | RGSP_EXT_BIT(RGSP_EXT_RIGHT);
		else if (lx > -12000 && lx < 12000) ext_stick_dir &= ~(RGSP_EXT_BIT(RGSP_EXT_LEFT) | RGSP_EXT_BIT(RGSP_EXT_RIGHT));

		if (ly < -18000)      ext_stick_dir = (ext_stick_dir & ~RGSP_EXT_BIT(RGSP_EXT_DOWN)) | RGSP_EXT_BIT(RGSP_EXT_UP);
		else if (ly > 18000)  ext_stick_dir = (ext_stick_dir & ~RGSP_EXT_BIT(RGSP_EXT_UP)) | RGSP_EXT_BIT(RGSP_EXT_DOWN);
		else if (ly > -12000 && ly < 12000) ext_stick_dir &= ~(RGSP_EXT_BIT(RGSP_EXT_UP) | RGSP_EXT_BIT(RGSP_EXT_DOWN));
	} else {
		ext_stick_dir = 0;
	}
	cur = extpad.buttons | ext_stick_dir;
	diff = cur ^ ext_prev_buttons;
	if (diff) {
		for (int b = 0; b < RGSP_EXT_COUNT; b++) {
			if (diff & RGSP_EXT_BIT(b))
				plat_key(st, ext_to_in_button(b), (cur >> b) & 1u);
		}
		ext_prev_buttons = cur;
	}
}
#endif

void plat_input_poll(in_state *st)
{
	SDL_Event e;

	wdog_feed();
	memset(st->pressed, 0, sizeof st->pressed);
	st->power_tap = false;
	if (plat_terminating()) st->quit_requested = true;
	plat_in_begin(st);
	plat_audio_jack_poll();
	while (SDL_PollEvent(&e)) {
		switch (e.type) {
		case SDL_QUIT:
			st->quit_requested = true;
			break;
		case SDL_KEYDOWN:
		case SDL_KEYUP:
			if (e.key.repeat) break;
			plat_key(st, map_key(e.key.keysym.scancode), e.type == SDL_KEYDOWN);
			break;
		}
	}
	poll_fd(fd_pad, st);
	poll_fd(fd_power, st);
#ifdef __linux__
	extpad_launcher_poll(st);
	{
		int hdmi_now = rgsp_hdmi_poll(&hdmi_mon);
		if (hdmi_now >= 0 && (hdmi_now != 0) != hdmi_active) {
			int fd = open("/tmp/zyperos_hdmi_switch", O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			if (fd >= 0) close(fd);
			fprintf(stderr, "hdmi: state changed (%d -> %d); restarting display\n",
			        hdmi_active ? 1 : 0, hdmi_now ? 1 : 0);
			st->quit_requested = true;
		}
	}
#endif
	plat_power_poll(st);
	plat_menu_after(st);
}

/* ---- display handover & power key ---- */

static void display_gamma(const char *when);
static void screen_colors_init(void);

void device_display_release(void) { }
unsigned device_game_wait(unsigned ms) { return ms; }
void device_display_take(void) { display_gamma("taking the display back"); }

bool device_power_pressed(void)
{
	bool pressed = false;
#ifdef __linux__
	struct input_event ev;

	while (fd_power >= 0 && read(fd_power, &ev, sizeof ev) == (ssize_t)sizeof ev)
		if (!lid_event(&ev) && ev.type == EV_KEY && ie_code(plat_profile(), ev.code) == IN_POWER &&
		    ev.value != 2 && plat_power_event(ev.value == 1))
			pressed = true;
#endif
	return plat_power_due() || pressed;
}

/* ---- audio & backlight ---- */

#include "rgsp_levels.h"
_Static_assert(VOL_MAX == PLAT_VOL_MAX, "rgsp_levels.h vs PLAT_VOL_MAX");
_Static_assert(BRIGHT_MAX == PLAT_BRIGHT_MAX, "bright_ladder vs PLAT_BRIGHT_MAX");

#ifdef __linux__
struct pl_ctl_elem_id {
	unsigned int numid; int iface; unsigned int device, subdevice;
	unsigned char name[44]; unsigned int index;
};
struct pl_aes_iec958 {
	unsigned char status[24], subcode[147], pad, dig_subframe[4];
};
struct pl_ctl_elem_value {
	struct pl_ctl_elem_id id;
	unsigned int indirect: 1;
	union {
		union { long value[128]; long *value_ptr; } integer;
		union { long long value[64]; long long *value_ptr; } integer64;
		union { unsigned int item[128]; unsigned int *item_ptr; } enumerated;
		union { unsigned char data[512]; unsigned char *data_ptr; } bytes;
		struct pl_aes_iec958 iec958;
	} value;
	unsigned char reserved[128];
};
#define PL_CTL_ELEM_READ   _IOWR('U', 0x12, struct pl_ctl_elem_value)
#define PL_CTL_ELEM_WRITE  _IOWR('U', 0x13, struct pl_ctl_elem_value)

#define DISP_LCD_SET_BRIGHTNESS    0x102
#define DISP_LCD_GET_BRIGHTNESS    0x103

static int mixer_fd = -1, disp_fd = -1;
static int cur_vol = -1, cur_bright = -1;
static int jack_was = -1;

static int ctl_io(const char *name, long *val, int write)
{
	struct pl_ctl_elem_value v;

	if (mixer_fd < 0) return -1;
	memset(&v, 0, sizeof v);
	v.id.iface = 2;
	snprintf((char *)v.id.name, sizeof v.id.name, "%s", name);
	if (write) {
		v.value.integer.value[0] = *val;
		return ioctl(mixer_fd, PL_CTL_ELEM_WRITE, &v);
	}
	if (ioctl(mixer_fd, PL_CTL_ELEM_READ, &v) < 0) return -1;
	*val = v.value.integer.value[0];
	return 0;
}

static void ctl_set(const char *name, long val)
{
	if (ctl_io(name, &val, 1) < 0)
		fprintf(stderr, "settings: mixer rejected '%s' = %ld\n", name, val);
}

static void mixer_defaults(void)
{
	if (mixer_fd < 0) return;
	ctl_set("OutputL Mixer DACL Switch", 1);
	ctl_set("OutputR Mixer DACR Switch", 1);
	ctl_set("LINEOUT Switch", 1);
	ctl_set("SPK Switch", 1);
	ctl_set("digital volume", 63);
}

static rgsp_jack_mon jack_mon = RGSP_JACK_MON_INIT;

static int jack_present(void)
{
	return rgsp_jack_poll(&jack_mon, (unsigned long long)plat_now_ms());
}

static void apply_volume(int v)
{
	int hp = jack_present();
	long raw = 0;

	jack_was = hp;
	cur_vol = v;
	if (v > 0) {
		int att = aout_level_to_raw(v, VOL_MAX,
		                            hp ? HP_ATT_TOP : SPK_ATT_TOP,
		                            hp ? HP_ATT_BOTTOM : SPK_ATT_BOTTOM);
		raw = GAIN_RAW_MAX - att;
		if (raw < 1) raw = 1;
		if (raw > GAIN_RAW_MAX) raw = GAIN_RAW_MAX;
	}
	ctl_io(GAIN_CTL, &raw, 1);
}

static void levels_save(void)
{
	db_set_int(db_dev(), "volume", cur_vol);
	db_set_int(db_dev(), "brightness", cur_bright);
}

void plat_audio_jack_poll(void)
{
	if (!aout_should_reapply(jack_was, jack_present() != 0, cur_vol >= 0))
		return;
	if (jack_was >= 0) levels_output_changed();
	apply_volume(cur_vol);
}

bool plat_headphones_present(void) { return jack_present() != 0; }

/* The screen dark (plat_backlight off) and dimmed (plat_backlight_dim):
 * what bright_write sends besides the level */
static bool bl_dark, bl_dim;

/* The backlight as it should be now: 0 while dark, the bottom rung while
 * dimmed, else the level's rung.
 *
 * Dark is brightness 0, not DISP_LCD_BACKLIGHT_DISABLE, as BaseOS's
 * charger-wait.c blanks this panel. Anbernic's driver runs
 * DISP_LCD_BACKLIGHT_DISABLE through its PWM's disable, which resets the
 * PWM (duty - 1, disabled) and sets the polarity to the opposite of the
 * panel's lcd_pwm_pol = 1, so "normal". DISP_LCD_BACKLIGHT_ENABLE enables it
 * again but never sets the polarity back. From then on every level came out
 * inverted: MENU+VOL Up dimmed the screen, until the next boot. Proven on
 * the device (2026-12-10, /sys/kernel/debug/pwm read around each call):
 * "inverse" until the lid's lock turned the screen off, then "disabled,
 * duty 4374 (from 4375), normal"; the same fingerprint from the ioctl by
 * hand; brightness 0 and back left the PWM enabled and its polarity alone.
 * 0 is a PWM held at its inactive level, the backlight off. */
static void bright_write(void)
{
	unsigned long a[4] = { 0, 0, 0, 0 };

	if (hdmi_active || disp_fd < 0 || cur_bright < 0) return;
	a[1] = bl_dark ? 0 : bright_ladder[bl_dim ? 0 : cur_bright];
	ioctl(disp_fd, DISP_LCD_SET_BRIGHTNESS, a);
}

static void apply_brightness(int b)
{
	cur_bright = b;
	bright_write();
}

/* ---- Screen Colors & Night Mode ---- */

static panelgamma_color screen_color, screen_kept, screen_want;
static night_cfg night_kept;
static panelgamma_night night_sched;
static int night_preview;
static time_t night_looked, night_planned;
static int screen_saturation_on = 0;
static bool screen_held;
static Uint32 screen_loaded_at;

static void display_gamma(const char *when)
{
	if (hdmi_active || disp_fd < 0) return;
	if (panelgamma_sunxi_apply(disp_fd, &screen_color) != 0)
		fprintf(stderr, "video: could not set gamma table, %s\n", when);
}

static void screen_colors_share(void)
{
	panelgamma_screen_write(PANELGAMMA_COLOR_FILE, &screen_kept, &night_sched);
}

static int night_now(time_t now)
{
	return night_preview > 0 ? night_preview : panelgamma_night_at(&night_sched, (long long)now);
}

static void night_plan(time_t now, bool force)
{
	panelgamma_night s;

	night_schedule(&night_kept, now, &s);
	night_planned = now;
	if (!force && !memcmp(&s, &night_sched, sizeof s)) return;
	night_sched = s;
	screen_colors_share();
}

bool plat_screen_saturation_here(void)
{
	return access(PANELGAMMA_SUNXI_SATURATION, W_OK) == 0;
}

static void screen_saturation_apply(int step)
{
	char text[8];
	FILE *f;

	step = clampi(step, -SCREEN_COLORS_RANGE, SCREEN_COLORS_RANGE);
	if (step == screen_saturation_on || !(f = fopen(PANELGAMMA_SUNXI_SATURATION, "w"))) return;
	snprintf(text, sizeof text, "%d\n", panelgamma_sunxi_saturation(step));
	fputs(text, f);
	if (fclose(f) == 0) screen_saturation_on = step;
}

static void screen_colors_load(void)
{
	screen_color = screen_want;
	screen_held = false;
	screen_loaded_at = SDL_GetTicks();
	display_gamma("Screen Colors");
}

void plat_screen_colors_tick(bool now)
{
	if (screen_held && (now || SDL_GetTicks() - screen_loaded_at >= SCREEN_COLORS_GAP_MS))
		screen_colors_load();
}

void plat_screen_colors(const screen_colors *c, bool keep)
{
	panelgamma_color want = { c->temp, c->tint, c->contrast, c->gamma, 0, 0 };

	panelgamma_color_clamp(&want);
	if (keep) {
		screen_kept = want;
		screen_colors_share();
	}
	screen_saturation_apply(c->saturation);
	want.night = night_now(time(NULL));
	want.lift = screen_want.lift;
	screen_want = want;
	screen_held = memcmp(&want, &screen_color, sizeof want) != 0;
	plat_screen_colors_tick(false);
}

void plat_brightness_lift(int lift)
{
	if (lift < 0) lift = 0;
	if (lift > PANELGAMMA_LIFT_MAX) lift = PANELGAMMA_LIFT_MAX;
	if (screen_want.lift == lift) return;
	screen_want.lift = lift;
	screen_held = memcmp(&screen_want, &screen_color, sizeof screen_want) != 0;
	plat_screen_colors_tick(true);
}

static void night_want(bool at_once)
{
	screen_want.night = night_now(time(NULL));
	screen_held = memcmp(&screen_want, &screen_color, sizeof screen_want) != 0;
	plat_screen_colors_tick(at_once);
}

void plat_night(const struct night_cfg *n)
{
	night_kept = *n;
	night_cfg_clamp(&night_kept);
	night_preview = 0;
	night_plan(time(NULL), true);
	night_want(true);
}

void plat_night_preview(int warmth)
{
	night_preview = warmth < 0 ? 0 : warmth > PANELGAMMA_NIGHT_MAX ? PANELGAMMA_NIGHT_MAX : warmth;
	night_want(false);
}

bool plat_night_tick(void)
{
	time_t now = time(NULL);
	int w;

	if (now == night_looked) return false;
	night_looked = now;
	if (now - night_planned >= 60 || now < night_planned ||
	    (night_sched.n > 0 && (long long)now >= night_sched.until[0]))
		night_plan(now, false);
	w = night_now(now);
	if (w == screen_want.night) return false;
	night_want(true);
	return true;
}

static void screen_colors_init(void)
{
	screen_color.temp = db_get_int(db_dev(), "screen_temp", 0);
	screen_color.tint = db_get_int(db_dev(), "screen_tint", 0);
	screen_color.contrast = db_get_int(db_dev(), "screen_contrast", 0);
	screen_color.gamma = db_get_int(db_dev(), "screen_gamma", 0);
	panelgamma_color_clamp(&screen_color);
	screen_kept = screen_color;
	night_kept = night_load();
	night_plan(time(NULL), true);
	screen_color.night = night_now(time(NULL));
	screen_want = screen_color;
	screen_saturation_on = SCREEN_COLORS_RANGE + 1;
	screen_saturation_apply(db_get_int(db_dev(), "screen_saturation", 0));
	display_gamma("at the start");
}

void plat_display_plain(void)
{
	screen_saturation_apply(0);
	if (!hdmi_active && disp_fd >= 0) panelgamma_sunxi_apply(disp_fd, NULL);
}

void plat_settings_init(void)
{
	int v = -1, b = -1;

	mixer_fd = open("/dev/snd/controlC0", O_RDWR);
	disp_fd = open("/dev/disp", O_RDWR);
	mixer_defaults();
	v = db_get_int(db_dev(), "volume", -1);
	b = db_get_int(db_dev(), "brightness", -1);
	if (b < 0 && disp_fd >= 0) {
		int raw = ioctl(disp_fd, DISP_LCD_GET_BRIGHTNESS, (unsigned long[4]){ 0, 0, 0, 0 });
		int i;
		if (raw >= 0) {
			b = 0;
			for (i = 1; i <= BRIGHT_MAX; i++)
				if (abs(bright_ladder[i] - raw) < abs(bright_ladder[b] - raw)) b = i;
		}
	}
	cur_vol = v >= 0 ? clampi(v, 0, VOL_MAX) : 14;
	cur_bright = b >= 0 ? clampi(b, 0, BRIGHT_MAX) : BRIGHT_MAX / 2;
	apply_volume(cur_vol);
	apply_brightness(cur_bright);
	screen_colors_init();
}

/* Off as brightness 0, never DISP_LCD_BACKLIGHT_DISABLE: see bright_write */
void plat_backlight(bool on, const char *why)
{
	(void)why;
	bl_dark = !on;
	bright_write();
}

void plat_backlight_dim(bool dim)
{
	bl_dim = dim;
	bright_write();
}

void device_levels_forget(void) { jack_was = -1; }
int plat_volume_get(void) { return cur_vol; }
int plat_brightness_get(void) { return cur_bright; }
int plat_brightness_raw(int level) { return level >= 0 && level <= BRIGHT_MAX ? bright_ladder[level] : -1; }

void plat_volume_nudge(int delta)
{
	if (mixer_fd < 0) return;
	apply_volume(clampi((cur_vol < 0 ? 0 : cur_vol) + delta, 0, VOL_MAX));
	levels_save();
	plat_osd_show(2, cur_vol, VOL_MAX);
}

void plat_brightness_nudge(int delta)
{
	if (disp_fd < 0) return;
	apply_brightness(clampi(cur_bright + delta, 0, BRIGHT_MAX));
	levels_save();
	plat_osd_show(1, cur_bright, BRIGHT_MAX);
}

void plat_volume_set_pct(int pct)
{
	if (mixer_fd < 0) return;
	apply_volume(clampi((pct * VOL_MAX + 50) / 100, 0, VOL_MAX));
	levels_save();
}

void plat_brightness_set(int level)
{
	if (disp_fd < 0) return;
	apply_brightness(clampi(level, 0, BRIGHT_MAX));
	levels_save();
}
#endif

/* ---- cable / Wi-Fi / thermal / battery ---- */

const char *plat_cable_addr(void) { return "10.42.0.1"; }

#ifdef __linux__
#define CABLE_UDC    "/sys/class/udc/5100000.udc-controller"
#define CABLE_GADGET "/sys/kernel/config/usb_gadget/rgsp/UDC"
#define CABLE_ONLINE "/sys/class/power_supply/axp2202-usb/online"
#define USB_PROBE_MS 3000u

enum { PLUG_OUT, PLUG_PROBING, PLUG_COMPUTER, PLUG_CHARGER };
static int plug_state = PLUG_OUT;
static unsigned plug_t0;
static bool link_on;

static bool file_starts(const char *path, const char *word)
{
	char buf[32] = "";
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0) return false;
	if (read(fd, buf, sizeof buf - 1) < 0) buf[0] = '\0';
	close(fd);
	return strncmp(buf, word, strlen(word)) == 0;
}

static void link_setup(void)
{
	static bool done;

	if (done) return;
	done = true;
	gadget_init(&(gadget_cfg){ CABLE_UDC, NULL, CABLE_GADGET, NULL, NULL, NULL,
	                           false, NULL, plat_now_ms });
}

static bool host_seen(void)
{
	return file_starts(CABLE_UDC "/state", "default") ||
	       file_starts(CABLE_UDC "/state", "addressed") ||
	       file_starts(CABLE_UDC "/state", "configured");
}

usb_peer plat_usb_peer(void)
{
	link_setup();
	gadget_pump();
	if (access(CABLE_GADGET, F_OK) != 0) return USB_PEER_UNKNOWN;
	if (!file_starts(CABLE_ONLINE, "1")) {
		if (plug_state != PLUG_OUT && !link_on) gadget_link(0);
		if (plug_state == PLUG_COMPUTER) fprintf(stderr, "usb: the cable came out\n");
		plug_state = PLUG_OUT;
		return USB_PEER_NONE;
	}
	switch (plug_state) {
	case PLUG_OUT:
		plug_t0 = plat_now_ms();
		plug_state = PLUG_PROBING;
		if (!gadget_link(1)) fprintf(stderr, "usb: the gadget would not bind to probe the cable\n");
		return USB_PEER_NONE;
	case PLUG_PROBING:
		if (host_seen()) {
			plug_state = PLUG_COMPUTER;
			fprintf(stderr, "usb: a computer on the cable (reset in %u ms)\n",
			        plat_now_ms() - plug_t0);
			return USB_PEER_COMPUTER;
		}
		if (plat_now_ms() - plug_t0 < USB_PROBE_MS) return USB_PEER_NONE;
		plug_state = PLUG_CHARGER;
		if (!link_on) gadget_link(0);
		fprintf(stderr, "usb: a charger on the cable (no reset in %u ms)\n", USB_PROBE_MS);
		return USB_PEER_CHARGER;
	case PLUG_COMPUTER:
		return USB_PEER_COMPUTER;
	default:
		return USB_PEER_CHARGER;
	}
}

bool plat_usb_link(int op)
{
	link_setup();
	if (op < 0) return link_on;
	link_on = gadget_link(op);
	return link_on;
}

int plat_usb_configured(void) { return -1; }
#endif

bool plat_has_wifi(void) { return true; }

#define WIFI_SCRIPT "/etc/init.d/wpa_supplicant"
#define RADIO_S     20
#ifdef __linux__
static long g_radio_pid;
static unsigned g_radio_t0;
static int g_radio_on;

static int radio_ended(int rc)
{
	g_radio_pid = 0;
	if (rc != 0 || access("/sys/class/net/wlan0", F_OK) != 0)
		return g_radio_on = -1;
	return g_radio_on = 1;
}
#endif

int plat_wifi_radio_on(void)
{
#ifdef __linux__
	char *argv[] = { (char *)WIFI_SCRIPT, (char *)"radio", NULL };
	int rc = -1;

	if (g_radio_on) return g_radio_on;
	if (!g_radio_pid) {
		g_radio_t0 = plat_now_ms();
		g_radio_pid = spawn_child(argv);
		if (g_radio_pid <= 0) return radio_ended(-1);
		return 0;
	}
	if (spawn_ended(g_radio_pid, &rc)) return radio_ended(rc);
	if (plat_now_ms() - g_radio_t0 < RADIO_S * 1000u) return 0;
	kill((pid_t)g_radio_pid, SIGKILL);
	waitpid((pid_t)g_radio_pid, NULL, 0);
	return radio_ended(-2);
#else
	return -1;
#endif
}

void plat_wifi_radio_off(void)
{
#ifdef __linux__
	char *argv[] = { (char *)WIFI_SCRIPT, (char *)"stop", NULL };

	while (g_radio_pid > 0 && g_radio_on == 0) {
		struct timespec nap = { 0, 20 * 1000000L };

		if (plat_wifi_radio_on() != 0) break;
		nanosleep(&nap, NULL);
	}
	g_radio_on = 0;
	spawn_capture(argv, NULL, 0, RADIO_S);
#endif
}

bool plat_chip_temp(int *mc)
{
	int v = thermal_max_c(plat_profile()->thermal_zones, NULL);
	if (v < 0) return false;
	*mc = v * 1000;
	return true;
}

#define AXP_BATTERY    "/sys/class/power_supply/axp2202-battery"
#define AXP_USB_ONLINE "/sys/class/power_supply/axp2202-usb/online"

static int read_int(const char *path)
{
	char buf[16];
	return file_head(path, buf, sizeof buf) > 0 ? atoi(buf) : -1;
}

const char *plat_battery_info_path(void) { return AXP_BATTERY; }

bool plat_charge_read(ch_reading *r)
{
	char st[16] = "";
	int v;

	memset(r, 0, sizeof *r);
	if ((v = read_int(AXP_BATTERY "/capacity")) < 0) return false;
	r->pct = v;
	v = read_int(AXP_BATTERY "/current_now");
	r->ma_known = v != -1;
	r->ma = r->ma_known ? v / 1000 : 0;
	r->mv = read_int(AXP_BATTERY "/voltage_now") / 1000;
	v = read_int(AXP_BATTERY "/charge_counter");
	r->now_mah = v >= 0 ? v / 1000 : -1;
	v = read_int(AXP_BATTERY "/charge_full");
	r->full_mah = v > 0 ? v / 1000 : -1;
	r->online = read_int(AXP_USB_ONLINE) == 1;
	if (file_head(AXP_BATTERY "/status", st, sizeof st) > 0) r->full = !strncmp(st, "Full", 4);
	r->kind = CH_UNKNOWN;
	return true;
}

bool plat_battery(int *pct, bool *charging)
{
	if (charging) *charging = false;
	if (pct) {
		int v = read_int(AXP_BATTERY "/capacity");
		if (v < 0) return false;
		*pct = v;
	}
	if (charging) {
		int v = read_int(AXP_USB_ONLINE);
		char st[32] = { 0 };
		if (v == 0 || v == 1) {
			*charging = charging_from(v, NULL);
			return true;
		}
		if (file_head(AXP_BATTERY "/status", st, sizeof st) > 0) {
			*charging = charging_from(v, st);
			return true;
		}
	}
	return pct != NULL;
}
