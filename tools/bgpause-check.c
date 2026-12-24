/* SPDX-License-Identifier: GPL-3.0-only */
/* Verify background image workers (artshrink and texload) pause cleanly
 * during gameplay/Netplay, resume when unpaused, and stop promptly while
 * paused (no deadlock, no lost pre-start pause state). */
#include "artshrink.h"
#include "texload.h"

#include <SDL.h>
#include <SDL_image.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;

static void ck(int cond, const char *what)
{
	if (!cond) {
		printf("  FAIL %s\n", what);
		fails++;
	} else {
		printf("  ok   %s\n", what);
	}
}

static bool write_big_png(const char *path, int w, int h)
{
	SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	bool ok;

	if (!s) return false;
	SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, 0x33, 0x66, 0x99, 0xFF));
	ok = IMG_SavePNG(s, path) == 0;
	SDL_FreeSurface(s);
	return ok;
}

static bool png_dims(const char *path, int *w, int *h)
{
	SDL_Surface *s = IMG_Load(path);

	if (!s) return false;
	*w = s->w;
	*h = s->h;
	SDL_FreeSurface(s);
	return true;
}

int main(void)
{
	char art1[] = "/tmp/bgpause-art1-XXXXXX";
	char art2[] = "/tmp/bgpause-art2-XXXXXX";
	char p1[128], p2[128];
	int fd, w = 0, h = 0, i;
	texload_got got;

	if (SDL_Init(SDL_INIT_VIDEO) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 2;
	}
	if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) {
		fprintf(stderr, "IMG_Init: %s\n", IMG_GetError());
		SDL_Quit();
		return 2;
	}

	fd = mkstemp(art1);
	ck(fd >= 0, "temp file 1 created");
	if (fd >= 0) close(fd);
	fd = mkstemp(art2);
	ck(fd >= 0, "temp file 2 created");
	if (fd >= 0) close(fd);
	snprintf(p1, sizeof p1, "%s.png", art1);
	snprintf(p2, sizeof p2, "%s.png", art2);
	unlink(art1);
	unlink(art2);

	ck(write_big_png(p1, 640, 640), "write 640x640 test png 1");
	ck(write_big_png(p2, 640, 640), "write 640x640 test png 2");

	/* 1. art_shrink_game(true) before worker starts must pause immediately */
	art_shrink_game(true);
	art_shrink(p1);
	SDL_Delay(150);
	ck(png_dims(p1, &w, &h) && w == 640 && h == 640,
	   "art_shrink stays paused before resume (pre-start pause)");

	art_shrink_game(false);
	for (i = 0; i < 100; i++) {
		if (png_dims(p1, &w, &h) && w == 512 && h == 512) break;
		SDL_Delay(20);
	}
	ck(w == 512 && h == 512, "art_shrink resumes and shrinks to 512x512");

	/* 2. art_shrink_stop() while paused returns promptly and drops queued job */
	art_shrink_game(true);
	art_shrink(p2);
	SDL_Delay(50);
	art_shrink_stop();
	ck(png_dims(p2, &w, &h) && w == 640 && h == 640,
	   "art_shrink_stop while paused drops queued job cleanly");

	/* 3. texload_game(true) holds queued decode until resumed */
	ck(texload_start(), "texload_start");
	texload_game(true);
	ck(texload_want(0, 0, p1, NULL), "texload_want queued while paused");
	SDL_Delay(150);
	ck(!texload_ready(), "texload does not deliver while paused");
	ck(!texload_idle(), "texload reports not idle while request waits");

	texload_game(false);
	for (i = 0; i < 100 && !texload_ready(); i++) SDL_Delay(20);
	ck(texload_ready(), "texload resumes and finishes decode");
	memset(&got, 0, sizeof got);
	ck(texload_take(&got) && got.surf != NULL, "texload_take returns decoded surface");
	if (got.surf) SDL_FreeSurface(got.surf);

	/* 4. texload_stop() while paused returns promptly */
	texload_game(true);
	ck(texload_want(0, 1, p1, NULL), "texload_want queued before stop");
	SDL_Delay(30);
	texload_stop();
	ck(!texload_running(), "texload_stop while paused exits cleanly");

	unlink(p1);
	unlink(p2);
	IMG_Quit();
	SDL_Quit();
	printf("bgpause-check: %d failure(s)\n", fails);
	return fails ? 1 : 0;
}
