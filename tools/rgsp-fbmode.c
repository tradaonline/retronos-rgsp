/* SPDX-License-Identifier: GPL-3.0-only */
/* Switch /dev/fb0 resolution, virtual size, and zero pan offset atomically for
 * Allwinner H700 sunxi-disp2, clearing stale buffers and updating DE2 state. */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int parse_pos_int(const char *s, int *out)
{
	char *end = NULL;
	long v;

	if (!s || !*s) return -1;
	errno = 0;
	v = strtol(s, &end, 10);
	if (errno != 0 || !end || *end != '\0' || v <= 0 || v > 65535)
		return -1;
	*out = (int)v;
	return 0;
}

int main(int argc, char **argv)
{
	int w = 0, h = 0, max_pages = 3;
	int fd = -1;
	struct fb_fix_screeninfo fi;
	struct fb_var_screeninfo vi;
	size_t bytes_pp, stride, frame_bytes, map_len;
	int pages;
	void *fb = MAP_FAILED;

	if (argc < 3 || argc > 4 ||
	    parse_pos_int(argv[1], &w) != 0 ||
	    parse_pos_int(argv[2], &h) != 0 ||
	    (argc == 4 && parse_pos_int(argv[3], &max_pages) != 0)) {
		fprintf(stderr, "usage: %s <width> <height> [max_pages]\n",
		        argc > 0 ? argv[0] : "rgsp-fbmode");
		return 2;
	}
	if (max_pages < 1) max_pages = 1;

	fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("rgsp-fbmode: open /dev/fb0");
		return 1;
	}

	memset(&fi, 0, sizeof fi);
	memset(&vi, 0, sizeof vi);
	if (ioctl(fd, FBIOGET_FSCREENINFO, &fi) != 0 ||
	    ioctl(fd, FBIOGET_VSCREENINFO, &vi) != 0) {
		perror("rgsp-fbmode: FBIOGET_*SCREENINFO");
		close(fd);
		return 1;
	}

	bytes_pp = (vi.bits_per_pixel ? vi.bits_per_pixel : 32u) / 8u;
	if (bytes_pp == 0) bytes_pp = 4;
	stride = (size_t)w * bytes_pp;
	frame_bytes = (size_t)h * stride;
	pages = frame_bytes > 0 ? (int)(fi.smem_len / frame_bytes) : 0;
	if (pages > max_pages) pages = max_pages;
	if (pages < 1) {
		fprintf(stderr, "rgsp-fbmode: smem_len %u too small for %dx%d (%zu bytes/frame)\n",
		        fi.smem_len, w, h, frame_bytes);
		close(fd);
		return 1;
	}

	vi.xres = (uint32_t)w;
	vi.yres = (uint32_t)h;
	vi.xres_virtual = (uint32_t)w;
	vi.yres_virtual = (uint32_t)(h * pages);
	vi.xoffset = 0;
	vi.yoffset = 0;
	vi.activate = FB_ACTIVATE_NOW;

	if (ioctl(fd, FBIOPUT_VSCREENINFO, &vi) != 0) {
		perror("rgsp-fbmode: FBIOPUT_VSCREENINFO");
		close(fd);
		return 1;
	}
	if (ioctl(fd, FBIOPAN_DISPLAY, &vi) != 0) {
		perror("rgsp-fbmode: FBIOPAN_DISPLAY");
		close(fd);
		return 1;
	}

	map_len = fi.smem_len;
	if (map_len > 0) {
		fb = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (fb != MAP_FAILED) {
			memset(fb, 0, map_len);
			munmap(fb, map_len);
		}
	}

	close(fd);
	return 0;
}
