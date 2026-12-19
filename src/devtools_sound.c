/* SPDX-License-Identifier: GPL-3.0-only */
/* Developer Tools' Sound page (DESIGN.md 11.80): test tones on the left,
 * the right or both sides, where the sound goes now (the speaker, the jack,
 * a headset, a DAC), the volume's step and the boost's cells past it. A
 * plays the tone chosen, for TONE_MS, through an output of its own (the
 * system's mixed device, src/pcm_out.h, as the menu music and the interface
 * sounds are), at the volume the player set: a test, nothing kept. The
 * levels as it plays are the samples' own, a bar each side. */
#include "devtools_page.h"

#include "aout_route.h"
#include "audioout.h"
#include "boost.h"
#include "panel.h"
#include "pcm_out.h"
#include "uisound.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TONE_RATE 48000
#define TONE_MS   1200
#define TONE_LEVEL 0.25f   /* of full scale: a test, not a blast */

static const char *const TONE[] = { "440 Hz", "1 kHz", "Sweep", "Noise" };
static const char *const SIDE[] = { "Left", "Right", "Both" };
#define SD_TONES ((int)(sizeof TONE / sizeof TONE[0]))
#define SD_SIDES ((int)(sizeof SIDE / sizeof SIDE[0]))

static struct {
	int         sel;          /* 0 Tone, 1 Side */
	int         tone, side;
	SDL_Thread *th;
	SDL_atomic_t playing;     /* 1 while the tone's thread writes */
	SDL_atomic_t peak[2];     /* each side's last level, 0 to 1000 */
	int16_t     buf[TONE_RATE * TONE_MS / 1000 * 2];
} g_sd;

/* The tone's samples, both sides, the side not chosen silent: a sine, a
 * sweep from 40 Hz to 16 kHz, or white noise; 10 ms in and out */
static int tone_make(int16_t *out, int tone, int side)
{
	const int frames = TONE_RATE * TONE_MS / 1000, edge = TONE_RATE / 100;
	unsigned seed = 2463534242u;
	double ph = 0.0;
	int i;

	for (i = 0; i < frames; i++) {
		const double t = (double)i / TONE_RATE;
		double f = tone == 0 ? 440.0 : tone == 1 ? 1000.0 : 40.0 * pow(400.0, t / (TONE_MS / 1000.0));
		double v;
		float env = 1.0f;

		if (tone == 3) {
			seed ^= seed << 13;
			seed ^= seed >> 17;
			seed ^= seed << 5;
			v = (double)(seed & 0xffff) / 32768.0 - 1.0;
			v *= 0.5;
		} else {
			ph += 2.0 * M_PI * f / TONE_RATE;
			v = sin(ph);
		}
		if (i < edge) env = (float)i / edge;
		if (frames - i < edge) env = (float)(frames - i) / edge;
		v *= TONE_LEVEL * env * 32767.0;
		out[2 * i] = side != 1 ? (int16_t)v : 0;
		out[2 * i + 1] = side != 0 ? (int16_t)v : 0;
	}
	return frames;
}

static int tone_play(void *arg)
{
	const int frames = *(int *)arg, slice = TONE_RATE / 50;
	pcm_out o;
	int at;

	memset(&o, 0, sizeof o);
	o.who = "devtools";
	o.rate = TONE_RATE;
	o.buffer_us = 40000;
	o.start = slice;
	o.samples = 1024;
	o.ahead = 4096;
	o.poll_ms = 5;
	o.tail_ms = 60;
	if (pcm_out_open(&o, "default")) {
		for (at = 0; at < frames; at += slice) {
			const int n = frames - at < slice ? frames - at : slice;
			int i, pk[2] = { 0, 0 };

			for (i = 0; i < n; i++) {
				const int l = abs(g_sd.buf[2 * (at + i)]), r = abs(g_sd.buf[2 * (at + i) + 1]);

				if (l > pk[0]) pk[0] = l;
				if (r > pk[1]) pk[1] = r;
			}
			SDL_AtomicSet(&g_sd.peak[0], pk[0] * 1000 / 32768);
			SDL_AtomicSet(&g_sd.peak[1], pk[1] * 1000 / 32768);
			if (!pcm_out_write(&o, g_sd.buf + 2 * at, n)) break;
		}
		pcm_out_close(&o, true);
	} else {
		fprintf(stderr, "devtools: sound: no output\n");
	}
	SDL_AtomicSet(&g_sd.peak[0], 0);
	SDL_AtomicSet(&g_sd.peak[1], 0);
	SDL_AtomicSet(&g_sd.playing, 0);
	return 0;
}

static int rows_of(dt_row *rows, char (*v)[64])
{
	const aout_state s = aout_now();
	const int cells = plat_boost_vol_cells() ? plat_boost_vol_cells() : BOOST_VOL_CELLS;
	int n = 0;

	rows[n++] = (dt_row){ "Tone", TONE[g_sd.tone], false };
	rows[n++] = (dt_row){ "Side", SIDE[g_sd.side], false };
	snprintf(v[n], 64, "%s", aout_dest_name(aout_actual(&s)));
	rows[n] = (dt_row){ "Output", v[n], false };
	n++;
	snprintf(v[n], 64, "%d%%", plat_volume_get());
	rows[n] = (dt_row){ "Volume", v[n], false };
	n++;
	snprintf(v[n], 64, "%d Cells \xc2\xb7 %d dB Each", cells, BOOST_DB_CELL);
	rows[n] = (dt_row){ "Boost", v[n], false };
	n++;
	snprintf(v[n], 64, "%s", plat_speaker_mono() ? "One" : "Two");
	rows[n] = (dt_row){ "Speakers", v[n], false };
	return n + 1;
}

static void body(app *a, const SDL_Rect *r)
{
	const ds_theme *t = theme();
	SDL_Rect ro, rw;
	dt_row rows[8];
	char v[8][64];
	const int n = rows_of(rows, v), bw = 7 * DS_GRID;
	int i, k;

	dt_split(r, DT_READOUT_W, 0, &ro, &rw);
	/* the two sides' levels: the readout on a wide screen, the rows'
	 * right on the others */
	if (!dt_wide(r)) rw.w -= 2 * bw + 6 * DS_GRID;
	for (k = 0; k < 2; k++) {
		const int x0 = dt_wide(r) ? ro.x + DT_ROW_IN - 3 * DS_GRID : rw.x + rw.w;
		const int x = x0 + 3 * DS_GRID + k * (bw + 2 * DS_GRID), h = 5 * DT_ROW_H;
		const int lit = SDL_AtomicGet(&g_sd.peak[k]) * h / 1000;

		const int y = dt_wide(r) ? ro.y : rw.y;

		ui_round_rect(a->r, &(SDL_Rect){ x, y, bw, h }, DS_RADIUS_ROW, dt_col(t->track));
		if (lit > 0)
			ui_round_rect(a->r, &(SDL_Rect){ x, y + h - lit, bw, lit }, DS_RADIUS_ROW, dt_col(t->accent_ink));
		dt_line_draw(a, x + bw / 2, y + h + DS_GRID, k ? "R" : "L", t->text_soft, 0);
	}
	for (i = 0; i < n && rw.y + (i + 1) * DT_ROW_H <= rw.y + rw.h; i++)
		dt_row_draw(a, rw.x, rw.y + i * DT_ROW_H, rw.w, &rows[i], i == g_sd.sel);
	dt_foot(a, r, (key_hint[]){ { "A", "Play" }, { KEYHINT_LEFT_RIGHT, "Change" }, { "Y", "Snapshot" },
	                            { "L1/R1", "Page" }, { "B", "Back" } }, 5);
}

static void enter(void) { g_sd.sel = 0; }

static void leave(void)
{
	if (g_sd.th) {
		SDL_WaitThread(g_sd.th, NULL);
		g_sd.th = NULL;
	}
}

static void keys(app *a)
{
	const int dir = in_repeat(&a->in, IN_LEFT) ? -1 : in_repeat(&a->in, IN_RIGHT) ? 1 : 0;

	if (in_repeat(&a->in, IN_UP)) g_sd.sel = list_step_heard(a, IN_UP, 2, g_sd.sel);
	if (in_repeat(&a->in, IN_DOWN)) g_sd.sel = list_step_heard(a, IN_DOWN, 2, g_sd.sel);
	if (dir) {
		if (g_sd.sel == 0) g_sd.tone = (g_sd.tone + dir + SD_TONES) % SD_TONES;
		else g_sd.side = (g_sd.side + dir + SD_SIDES) % SD_SIDES;
		moved_sound(a, dir < 0 ? IN_LEFT : IN_RIGHT);
	}
	if (!a->in.pressed[IN_ACCEPT]) return;
	if (SDL_AtomicGet(&g_sd.playing)) {
		uisound_play(DS_SOUND_DENY);
		return;
	}
	leave();
	{
		static int frames;

		frames = tone_make(g_sd.buf, g_sd.tone, g_sd.side);
		SDL_AtomicSet(&g_sd.playing, 1);
		fprintf(stderr, "devtools: sound: %s, %s\n", TONE[g_sd.tone], SIDE[g_sd.side]);
		if (!(g_sd.th = SDL_CreateThread(tone_play, "devtools-tone", &frames))) SDL_AtomicSet(&g_sd.playing, 0);
	}
}

static bool back(app *a) { (void)a; return false; }

static void snap(FILE *f)
{
	dt_row rows[8];
	char v[8][64];
	const int n = rows_of(rows, v);
	int i;

	for (i = 0; i < n; i++) fprintf(f, "%s: %s\n", rows[i].l, rows[i].v);
}

static void line(char *out, size_t n)
{
	const aout_state s = aout_now();

	snprintf(out, n, "%s \xc2\xb7 %d%%", aout_dest_name(aout_actual(&s)), plat_volume_get());
}

/* While a tone plays its levels move: a frame each pass */
static unsigned tick(unsigned now)
{
	if (SDL_AtomicGet(&g_sd.playing)) redraw_at(now + 16);
	return (unsigned)(g_sd.sel * 16 + g_sd.tone * 4 + g_sd.side) * 2048u +
	       (unsigned)SDL_AtomicGet(&g_sd.peak[0]) + (unsigned)SDL_AtomicGet(&g_sd.peak[1]);
}

static bool no_run(void) { return false; }

static bool shot(app *a, const char *what)
{
	if (strcmp(what, "sound")) return false;
	g_sd.sel = 0;
	SDL_AtomicSet(&g_sd.peak[0], 620);
	SDL_AtomicSet(&g_sd.peak[1], 0);
	dt_page_draw(a);
	SDL_AtomicSet(&g_sd.peak[0], 0);
	return true;
}

const dt_page_ops devtools_sound_ops = {
	.enter = enter, .leave = leave, .keys = keys, .back = back, .body = body, .snap = snap,
	.line = line, .tick = tick, .wants_run = no_run, .run = NULL, .shot = shot,
};
