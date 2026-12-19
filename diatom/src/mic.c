/* A microphone for a core that listens: see mic.h. */
#include "mic.h"

#include <stdio.h>
#include <string.h>

/* What a core gets with no rate of its own (params NULL or rate 0): the
 * rate dsperate-lr asks for anyway */
#define MIC_DEFAULT_RATE 48000

/* The one microphone, the handle a core holds. Open from open_mic to
 * close_mic, on from set_mic_state(true): a core's microphone is off until
 * it says, as libretro has it. */
struct retro_microphone {
	bool     open, on;
	unsigned rate;
};

static struct retro_microphone g_mic;
static bool                    g_held;
/* xorshift32's state, DSperate's frontend's seed (Input::noise_) */
static uint32_t                g_noise = 0x2545F491u;

unsigned diatom_mic_frame_samples(unsigned rate)
{
	return rate / 60 + 1;
}

static retro_microphone_t *RETRO_CALLCONV mic_open(const retro_microphone_params_t *params)
{
	if (g_mic.open) return NULL;
	g_mic.open = true;
	g_mic.on = false;
	g_mic.rate = params && params->rate ? params->rate : MIC_DEFAULT_RATE;
	printf("diatom: microphone open, %u Hz: SELECT's Microphone hotkey is a blow into it\n", g_mic.rate);
	fflush(stdout);
	return &g_mic;
}

static void RETRO_CALLCONV mic_close(retro_microphone_t *m)
{
	if (m == &g_mic) memset(&g_mic, 0, sizeof g_mic);
}

static bool RETRO_CALLCONV mic_params(const retro_microphone_t *m, retro_microphone_params_t *params)
{
	if (m != &g_mic || !g_mic.open || !params) return false;
	params->rate = g_mic.rate;
	return true;
}

static bool RETRO_CALLCONV mic_set_state(retro_microphone_t *m, bool state)
{
	if (m != &g_mic || !g_mic.open) return false;
	g_mic.on = state;
	return true;
}

static bool RETRO_CALLCONV mic_get_state(const retro_microphone_t *m)
{
	return m == &g_mic && g_mic.open && g_mic.on;
}

/* A frame of the microphone. Not held: no samples, and the core keeps its
 * own silence; nothing is written. Held: white noise at 80% of full scale,
 * DSperate's frontend's fake microphone sample for sample (xorshift32, 13,
 * 17, 5, its low 16 bits about the middle, times 4/5). */
static int RETRO_CALLCONV mic_read(retro_microphone_t *m, int16_t *samples, size_t num_samples)
{
	size_t n, i;

	if (m != &g_mic || !g_mic.open || !g_mic.on) return -1;
	if (!g_held || !samples) return 0;
	n = diatom_mic_frame_samples(g_mic.rate);
	if (n > num_samples) n = num_samples;
	for (i = 0; i < n; i++) {
		g_noise ^= g_noise << 13;
		g_noise ^= g_noise >> 17;
		g_noise ^= g_noise << 5;
		samples[i] = (int16_t)(((int)(g_noise & 0xFFFF) - 0x8000) * 4 / 5);
	}
	return (int)n;
}

bool diatom_mic_interface(struct retro_microphone_interface *mi)
{
	if (!mi || mi->interface_version != RETRO_MICROPHONE_INTERFACE_VERSION) return false;
	memset(mi, 0, sizeof *mi);
	mi->interface_version = RETRO_MICROPHONE_INTERFACE_VERSION;
	mi->open_mic      = mic_open;
	mi->close_mic     = mic_close;
	mi->get_params    = mic_params;
	mi->set_mic_state = mic_set_state;
	mi->get_mic_state = mic_get_state;
	mi->read_mic      = mic_read;
	return true;
}

void diatom_mic_hold(bool held)
{
	g_held = held;
}

bool diatom_mic_listening(void)
{
	return g_mic.open && g_mic.on;
}

void diatom_mic_reset(void)
{
	memset(&g_mic, 0, sizeof g_mic);
	g_held = false;
}
