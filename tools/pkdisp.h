/* SPDX-License-Identifier: GPL-3.0-only */
/* Sunxi disp2 hardware overlay layer + ION DMA-buf surface for portkeys.
 * Used when the handheld renders through /dev/fb0 on Allwinner DE2 instead of
 * DRM/KMS (e.g. Anbernic RG SP). Composites a premultiplied ARGB8888 overlay
 * layer in DE2 hardware above fb0 without touching fb0 or stalling its flips. */
#ifndef ZYPEROS_PKDISP_H
#define ZYPEROS_PKDISP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Exact 64-bit Linux 4.9 Allwinner disp2 ABI (proven from rgsp-kernel-Image
 * disp_lyr_get_config2 / disp_mgr_set_layer_config2). */
typedef struct { uint32_t width, height; } pkdisp_rectsz;
typedef struct { int32_t x, y; uint32_t width, height; } pkdisp_rect;
typedef struct { int64_t x, y, width, height; } pkdisp_rect64;

typedef struct {
	uint32_t      mode;
	uint8_t       zorder;
	uint8_t       alpha_mode;
	uint8_t       alpha_value;
	uint8_t       _pad7;
	pkdisp_rect   screen_win;
	uint8_t       b_trd_out;
	uint8_t       _pad25[3];
	uint32_t      out_trd_mode;
	int32_t       fb_fd;
	pkdisp_rectsz fb_size[3];
	uint32_t      fb_align[3];
	uint32_t      fb_format;
	uint32_t      fb_color_space;
	int32_t       fb_trd_right_fd;
	uint8_t       fb_pre_multiply;
	uint8_t       _pad85[3];
	pkdisp_rect64 fb_crop;
	uint32_t      fb_flags;
	uint32_t      fb_scan;
	uint32_t      fb_eotf;
	int32_t       fb_depth;
	uint32_t      fb_fbd_en;
	int32_t       fb_metadata_fd;
	uint32_t      fb_metadata_size;
	uint32_t      fb_metadata_flag;
	uint8_t       _atw_pre[24];
	uint32_t      id;
	uint8_t       _tail[28];
	uint8_t       enable;
	uint8_t       _pad209[3];
	uint32_t      channel;
	uint32_t      layer_id;
	uint32_t      _pad220;
} pkdisp_layer_cfg2;

_Static_assert(sizeof(pkdisp_layer_cfg2) == 224, "sunxi disp_layer_config2 ABI size");
_Static_assert(offsetof(pkdisp_layer_cfg2, zorder) == 4, "disp2 zorder offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, screen_win) == 8, "disp2 screen_win offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_fd) == 32, "disp2 fb_fd offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_size) == 36, "disp2 fb_size offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_align) == 60, "disp2 fb_align offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_format) == 72, "disp2 fb_format offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_pre_multiply) == 84, "disp2 fb_pre_multiply offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, fb_crop) == 88, "disp2 fb_crop offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, id) == 176, "disp2 info.id offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, enable) == 208, "disp2 enable offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, channel) == 212, "disp2 channel offset");
_Static_assert(offsetof(pkdisp_layer_cfg2, layer_id) == 216, "disp2 layer_id offset");

typedef struct {
	int      disp_fd;
	int      ion_fd;
	int      pw, ph;
	uint32_t ch, layer;
	uint8_t  zorder;
	int      dmabuf_fd[2];
	int32_t  ion_handle[2];
	uint32_t *map[2];
	size_t   size;
	bool     shown;
} pkdisp;

#define PKDISP_INIT { .disp_fd = -1, .ion_fd = -1, .dmabuf_fd = { -1, -1 } }

typedef struct {
	int sx, sy;
	int cx, cy;
	int cw, ch;
} pkdisp_win;

/* Clip an overlay rectangle `(px, py, w, h)` to panel bounds `pw x ph`.
 * Returns false if nothing remains inside the screen. */
bool pkdisp_clip_win(int px, int py, int w, int h, int pw, int ph, pkdisp_win *out);

/* Query live screen dimensions if /dev/disp and /dev/ion are present. */
bool pkdisp_probe_size(int *pw, int *ph);

/* Allocate double-buffered ION dma-bufs of at least `buf_bytes` and claim an
 * unused DE2 overlay layer above fb0. Zeroes `d` cleanly on failure. */
bool pkdisp_open(pkdisp *d, size_t buf_bytes);

/* Display `buf_idx` (0 or 1) containing `buf_w x buf_h` premultiplied ARGB8888
 * pixels at `(px, py)` cropped to `w x h` on screen. */
bool pkdisp_show(pkdisp *d, int buf_idx, int px, int py, int w, int h, int buf_w, int buf_h);

/* Turn the overlay layer off (keeps buffers mapped until pkdisp_close). */
void pkdisp_hide(pkdisp *d);

/* Hide layer, unmap/free ION buffers, and close disp/ion fds. */
void pkdisp_close(pkdisp *d);

#endif
