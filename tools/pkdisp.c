/* SPDX-License-Identifier: GPL-3.0-only */
/* See pkdisp.h: sunxi disp2 hardware overlay layer + ION DMA-buf backend. */
#include "pkdisp.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif

/* Allwinner disp2 ioctl commands */
#define PKDISP_GET_SCN_WIDTH   0x07U
#define PKDISP_GET_SCN_HEIGHT  0x08U
#define PKDISP_LAYER_SET_CFG2  0x49U
#define PKDISP_LAYER_GET_CFG2  0x4aU

/* Linux 4.9 64-bit ION ioctl ABI (proven from rgsp-kernel-Image ion_ioctl) */
typedef struct {
	uint64_t len;
	uint64_t align;
	uint32_t heap_id_mask;
	uint32_t flags;
	int32_t  handle;
	uint32_t _pad;
} pkdisp_ion_alloc;

typedef struct {
	int32_t handle;
	int32_t fd;
} pkdisp_ion_fd;

typedef struct {
	int32_t handle;
} pkdisp_ion_handle;

_Static_assert(sizeof(pkdisp_ion_alloc) == 32, "ION_IOC_ALLOC struct size");
_Static_assert(sizeof(pkdisp_ion_fd) == 8, "ION_IOC_SHARE struct size");
_Static_assert(sizeof(pkdisp_ion_handle) == 4, "ION_IOC_FREE struct size");

#define PKDISP_ION_IOC_ALLOC  0xc0204900U
#define PKDISP_ION_IOC_FREE   0xc0044901U
#define PKDISP_ION_IOC_SHARE  0xc0084904U
#define PKDISP_ION_HEAP_SYS   (1u << 0)
#define PKDISP_ION_HEAP_CMA   (1u << 4)

bool pkdisp_clip_win(int px, int py, int w, int h, int pw, int ph, pkdisp_win *out)
{
	int sx = 0, sy = 0;

	if (!out || w <= 0 || h <= 0 || pw <= 0 || ph <= 0) return false;
	if (px < 0) { sx = -px; w += px; px = 0; }
	if (py < 0) { sy = -py; h += py; py = 0; }
	if (px >= pw || py >= ph) return false;
	if (px + w > pw) w = pw - px;
	if (py + h > ph) h = ph - py;
	if (w <= 0 || h <= 0) return false;
	*out = (pkdisp_win){ .sx = sx, .sy = sy, .cx = px, .cy = py, .cw = w, .ch = h };
	return true;
}

#ifdef __linux__

static bool read_screen_dims(int disp_fd, int *pw, int *ph)
{
	int fb = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
	unsigned long a[4] = { 0, 0, 0, 0 };
	int w = 0, h = 0;

	if (fb >= 0) {
		struct fb_var_screeninfo vi;

		memset(&vi, 0, sizeof vi);
		if (ioctl(fb, FBIOGET_VSCREENINFO, &vi) == 0 && vi.xres > 0 && vi.yres > 0) {
			w = (int)vi.xres;
			h = (int)vi.yres;
		}
		close(fb);
	}
	if ((w <= 0 || h <= 0) && disp_fd >= 0) {
		w = ioctl(disp_fd, PKDISP_GET_SCN_WIDTH, a);
		h = ioctl(disp_fd, PKDISP_GET_SCN_HEIGHT, a);
	}
	if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return false;
	*pw = w;
	*ph = h;
	return true;
}

bool pkdisp_probe_size(int *pw, int *ph)
{
	int disp_fd;
	bool ok;

	if (access("/dev/disp", R_OK | W_OK) != 0 || access("/dev/ion", R_OK | W_OK) != 0)
		return false;
	disp_fd = open("/dev/disp", O_RDWR | O_CLOEXEC);
	if (disp_fd < 0) return false;
	ok = read_screen_dims(disp_fd, pw, ph);
	close(disp_fd);
	return ok;
}

static bool get_layer_cfg(int disp_fd, uint32_t ch, uint32_t lid, pkdisp_layer_cfg2 *cfg)
{
	unsigned long a[4];

	memset(cfg, 0, sizeof *cfg);
	cfg->channel = ch;
	cfg->layer_id = lid;
	a[0] = 0;
	a[1] = (unsigned long)(uintptr_t)cfg;
	a[2] = 1;
	a[3] = 0;
	return ioctl(disp_fd, PKDISP_LAYER_GET_CFG2, a) >= 0;
}

static bool set_layer_cfg(int disp_fd, const pkdisp_layer_cfg2 *cfg)
{
	pkdisp_layer_cfg2 local = *cfg;
	unsigned long a[4] = { 0, (unsigned long)(uintptr_t)&local, 1, 0 };

	return ioctl(disp_fd, PKDISP_LAYER_SET_CFG2, a) >= 0;
}

static bool find_overlay_layer(int disp_fd, uint32_t *out_ch, uint32_t *out_lid, uint8_t *out_z)
{
	uint32_t ch, lid;
	uint8_t max_z = 0;
	bool found = false;

	/* H700 DE2 chn_cfg_mode=1 has 3 channels on screen 0: ch0 (VI),
	 * ch1 (UI1, layer 0 = fb0), ch2 (UI2, 4 free UI layers). Scan all
	 * valid layers for highest active zorder, then claim free UI2 -> UI1. */
	for (ch = 0; ch < 3; ch++) {
		for (lid = 0; lid < 4; lid++) {
			pkdisp_layer_cfg2 cfg;

			if (!get_layer_cfg(disp_fd, ch, lid, &cfg)) continue;
			if (cfg.enable && cfg.zorder >= max_z)
				max_z = cfg.zorder < 15 ? (uint8_t)(cfg.zorder + 1) : 15;
		}
	}
	for (int c = 2; c >= 1 && !found; c--) {
		const int min_l = c == 1 ? 1 : 0; /* Never overwrite fb0 on ch=1, lid=0 */

		for (int l = 3; l >= min_l; l--) {
			pkdisp_layer_cfg2 cfg;

			if (get_layer_cfg(disp_fd, (uint32_t)c, (uint32_t)l, &cfg) && !cfg.enable) {
				*out_ch = (uint32_t)c;
				*out_lid = (uint32_t)l;
				found = true;
				break;
			}
		}
	}
	if (!found) return false;
	*out_z = max_z > 0 ? max_z : 15;
	return true;
}

static bool ion_alloc_buf(int ion_fd, size_t size, int32_t *out_handle, int *out_fd, uint32_t **out_map)
{
	static const uint32_t heaps[] = { PKDISP_ION_HEAP_CMA, PKDISP_ION_HEAP_SYS };
	pkdisp_ion_alloc al;
	pkdisp_ion_fd sh;
	void *p;
	size_t i;
	bool ok = false;

	for (i = 0; i < sizeof heaps / sizeof heaps[0]; i++) {
		memset(&al, 0, sizeof al);
		al.len = size;
		al.align = 4096;
		al.heap_id_mask = heaps[i];
		al.flags = 0; /* write-combined uncached for immediate DE2 scanout */
		if (ioctl(ion_fd, PKDISP_ION_IOC_ALLOC, &al) == 0) {
			ok = true;
			break;
		}
	}
	if (!ok) return false;
	memset(&sh, 0, sizeof sh);
	sh.handle = al.handle;
	if (ioctl(ion_fd, PKDISP_ION_IOC_SHARE, &sh) < 0 || sh.fd < 0) {
		pkdisp_ion_handle fr = { .handle = al.handle };
		ioctl(ion_fd, PKDISP_ION_IOC_FREE, &fr);
		return false;
	}
	p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, sh.fd, 0);
	if (p == MAP_FAILED) {
		pkdisp_ion_handle fr = { .handle = al.handle };
		close(sh.fd);
		ioctl(ion_fd, PKDISP_ION_IOC_FREE, &fr);
		return false;
	}
	memset(p, 0, size);
	*out_handle = al.handle;
	*out_fd = sh.fd;
	*out_map = p;
	return true;
}

bool pkdisp_open(pkdisp *d, size_t buf_bytes)
{
	int i;

	*d = (pkdisp)PKDISP_INIT;
	if (!buf_bytes) return false;
	buf_bytes = (buf_bytes + 4095u) & ~(size_t)4095u;
	d->disp_fd = open("/dev/disp", O_RDWR | O_CLOEXEC);
	d->ion_fd = open("/dev/ion", O_RDWR | O_CLOEXEC);
	if (d->disp_fd < 0 || d->ion_fd < 0) goto fail;
	if (!read_screen_dims(d->disp_fd, &d->pw, &d->ph)) goto fail;
	if (!find_overlay_layer(d->disp_fd, &d->ch, &d->layer, &d->zorder)) goto fail;
	d->size = buf_bytes;
	for (i = 0; i < 2; i++) {
		if (!ion_alloc_buf(d->ion_fd, d->size, &d->ion_handle[i], &d->dmabuf_fd[i], &d->map[i]))
			goto fail;
	}
	return true;

fail:
	pkdisp_close(d);
	return false;
}

bool pkdisp_show(pkdisp *d, int buf_idx, int px, int py, int w, int h, int buf_w, int buf_h)
{
	pkdisp_win win;
	pkdisp_layer_cfg2 cfg;

	if (!d || d->disp_fd < 0 || (unsigned)buf_idx > 1u || d->dmabuf_fd[buf_idx] < 0)
		return false;
	if (buf_w <= 0 || buf_h <= 0 || (size_t)buf_w * 4u * (size_t)buf_h > d->size)
		return false;
	if (!pkdisp_clip_win(px, py, w, h, d->pw, d->ph, &win)) {
		pkdisp_hide(d);
		return true;
	}
	memset(&cfg, 0, sizeof cfg);
	cfg.enable = 1;
	cfg.channel = d->ch;
	cfg.layer_id = d->layer;
	cfg.mode = 0; /* LAYER_MODE_BUFFER */
	cfg.zorder = d->zorder;
	cfg.alpha_mode = 0; /* DISP_ALPHA_MODE_PIXEL */
	cfg.alpha_value = 0xff;
	cfg.screen_win = (pkdisp_rect){ win.cx, win.cy, (uint32_t)win.cw, (uint32_t)win.ch };
	cfg.fb_fd = d->dmabuf_fd[buf_idx];
	cfg.fb_size[0] = (pkdisp_rectsz){ (uint32_t)buf_w, (uint32_t)buf_h };
	cfg.fb_format = 0; /* DISP_FORMAT_ARGB_8888 */
	cfg.fb_trd_right_fd = -1;
	cfg.fb_pre_multiply = 1;
	cfg.fb_metadata_fd = -1;
	cfg.fb_crop = (pkdisp_rect64){
		(int64_t)win.sx << 32,
		(int64_t)win.sy << 32,
		(int64_t)win.cw << 32,
		(int64_t)win.ch << 32,
	};
	if (!set_layer_cfg(d->disp_fd, &cfg)) return false;
	d->shown = true;
	return true;
}

void pkdisp_hide(pkdisp *d)
{
	pkdisp_layer_cfg2 cfg;

	if (!d || d->disp_fd < 0 || !d->shown) return;
	memset(&cfg, 0, sizeof cfg);
	cfg.channel = d->ch;
	cfg.layer_id = d->layer;
	cfg.enable = 0;
	set_layer_cfg(d->disp_fd, &cfg);
	d->shown = false;
}

void pkdisp_close(pkdisp *d)
{
	int i;

	if (!d) return;
	pkdisp_hide(d);
	for (i = 0; i < 2; i++) {
		if (d->map[i]) munmap(d->map[i], d->size);
		if (d->dmabuf_fd[i] >= 0) close(d->dmabuf_fd[i]);
		if (d->ion_handle[i] > 0 && d->ion_fd >= 0) {
			pkdisp_ion_handle fr = { .handle = d->ion_handle[i] };
			ioctl(d->ion_fd, PKDISP_ION_IOC_FREE, &fr);
		}
	}
	if (d->disp_fd >= 0) close(d->disp_fd);
	if (d->ion_fd >= 0) close(d->ion_fd);
	*d = (pkdisp)PKDISP_INIT;
}

#else

bool pkdisp_probe_size(int *pw, int *ph) { (void)pw; (void)ph; return false; }
bool pkdisp_open(pkdisp *d, size_t buf_bytes) { *d = (pkdisp)PKDISP_INIT; (void)buf_bytes; return false; }
bool pkdisp_show(pkdisp *d, int buf_idx, int px, int py, int w, int h, int buf_w, int buf_h)
{
	(void)d; (void)buf_idx; (void)px; (void)py; (void)w; (void)h; (void)buf_w; (void)buf_h;
	return false;
}
void pkdisp_hide(pkdisp *d) { (void)d; }
void pkdisp_close(pkdisp *d) { if (d) *d = (pkdisp)PKDISP_INIT; }

#endif
