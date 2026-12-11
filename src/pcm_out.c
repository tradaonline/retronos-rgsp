/* SPDX-License-Identifier: GPL-3.0-only */
/* See pcm_out.h. */
#include "pcm_out.h"

#include <stdio.h>
#include <string.h>

/* Each line once: the output is opened again after every game and every
 * quiet spell, and the same line each time says nothing new. */
static void say(pcm_out *o, const char *msg)
{
	if (strcmp(msg, o->said)) fprintf(stderr, "%s\n", msg);
	snprintf(o->said, sizeof o->said, "%s", msg);
}

#ifdef __linux__
#include <alsa/asoundlib.h>
#include <errno.h>

#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pcm_attach.h"
#include "../diatom/port/pcm_holders.h"

/* A joined codec found running, run dry, draining or paused, which only a
 * program still playing into it leaves: every close frees it, alsa-lib's
 * (drop and hw_free) and Diatom's session end (port/rgsp.c, codec_stop).
 * One that died mid-sound - MP4 or the launcher itself killed - leaves it so
 * for good, the kernel refusing it to every joiner (hw_params in a running
 * stream: EBADFD), and the menu stayed silent until a game's session reset
 * it (port/rgsp.c, codec_orphan_reset).
 *
 * This rests on the launcher's turn on the codec: it joins only while it
 * holds the device by the rule (src/aout_route.c, exclusive_ours), MP4
 * answered that it let go and Diatom that its session's stream is stopped
 * and freed (SETAUDIO none: codec_stop drains and frees before it answers);
 * and pcm_share_hand_over, which gives the codec back to a game, waits for
 * an open in progress under the mix's lock (src/pcm_share.c) before anyone
 * is told to play. So nobody may play into it now, and whoever left it so
 * is gone - unless the kernel says someone besides this process and
 * Diatom's bare hold has the node open: then it is busy, as it always was,
 * and nothing is cut. Otherwise it is stopped and freed from this handle's
 * own descriptor (diatom/port/pcm_holders.h) and set up as usual.
 *
 * MP4 does not do this: its sink is told the codec while Diatom is still
 * letting a session's stream go (src/aout_route.c: it retries for a second
 * meanwhile), and that stream is Diatom's own, playing. A stream MP4 left
 * is reset at the launcher's next sound instead. True when it can be set
 * up. */
static bool orphan_reset(pcm_out *o, snd_pcm_t *pcm)
{
	snd_pcm_state_t st = snd_pcm_state(pcm);
	struct pollfd pfd;
	struct stat node;
	char msg[160];
	int held, r;

	if (st == SND_PCM_STATE_OPEN || st == SND_PCM_STATE_SETUP || st == SND_PCM_STATE_PREPARED)
		return true;
	if (snd_pcm_poll_descriptors(pcm, &pfd, 1) != 1 || fstat(pfd.fd, &node) != 0)
		held = -1;
	else
		held = pcm_holders_other("/proc", node.st_rdev, getpid(), (pid_t)o->resident);
	if (held != 0) {
		snprintf(msg, sizeof msg, "%s: the codec is busy (%s)%s", o->who, snd_pcm_state_name(st),
		         held < 0 ? ", who holds it unknown" : "");
		say(o, msg);
		return false;
	}
	if ((r = pcm_holders_reset(pfd.fd)) != 0) {
		snprintf(msg, sizeof msg, "%s: the codec's orphaned stream (%s) not reset: %s", o->who,
		         snd_pcm_state_name(st), snd_strerror(r));
		say(o, msg);
		return false;
	}
	snprintf(msg, sizeof msg, "%s: orphaned stream reset (%s, nobody but Diatom had the codec open)",
	         o->who, snd_pcm_state_name(st));
	say(o, msg);
	return true;
}

bool pcm_out_open(pcm_out *o, const char *dev)
{
	snd_pcm_t *pcm;
	snd_pcm_uframes_t size = 0, period = 0, start;
	snd_pcm_sw_params_t *sw;
	char msg[160];
	bool joined = false;
	int r;

	/* Opened without blocking, so a device someone holds whole says so at
	 * once instead of keeping the player's thread - and the launcher's exit,
	 * which waits for it - until they let go; then blocking, for the writes.
	 * An unmixed codec is joined where Diatom holds it (pcm_attach.h). */
	if (o->join)
		r = pcm_attach_open(&pcm, dev, 0, &joined);
	else if ((r = snd_pcm_open(&pcm, dev, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK)) >= 0 &&
	         (r = snd_pcm_nonblock(pcm, 0)) < 0)
		snd_pcm_close(pcm);
	if (r < 0) {
		snprintf(msg, sizeof msg, "%s: open %s at %d Hz: %s", o->who, dev, o->rate,
		         snd_strerror(r));
		say(o, msg);
		return false;
	}
	if (joined && !orphan_reset(o, pcm)) {
		snd_pcm_close(pcm);
		return false;
	}
	/* Resampling allowed: "default" runs at 48 kHz and needs none, but a
	 * DAC's mixed device may run at the DAC's own rate. */
	r = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
	                       2, (unsigned)o->rate, 1, o->buffer_us);
	/* A Bluetooth headset's PCM is a bare `type bluealsa` (sd/zyperos/
	 * bt-alsa.sh), with no rate converter to allow: one running at 44.1 kHz
	 * refuses 48 here. Through `plug:` it converts, as MP4's own output
	 * does for the same headset (src/mp4d/pcm.c). Only on that refusal:
	 * busy stays busy. */
	if (r == -EINVAL && strcmp(dev, "default") && strncmp(dev, "plug:", 5)) {
		char plug[160];

		snd_pcm_close(pcm);
		snprintf(plug, sizeof plug, "plug:%s", dev);
		r = snd_pcm_open(&pcm, plug, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
		if (r >= 0 && (r = snd_pcm_nonblock(pcm, 0)) < 0) snd_pcm_close(pcm);
		if (r < 0)
			pcm = NULL;
		else
			r = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE,
			                       SND_PCM_ACCESS_RW_INTERLEAVED, 2, (unsigned)o->rate,
			                       1, o->buffer_us);
		if (r >= 0) {
			snprintf(msg, sizeof msg, "%s: %s is not at %d Hz; ALSA converts it",
			         o->who, dev, o->rate);
			say(o, msg);
		}
	}
	if (r >= 0) r = snd_pcm_get_params(pcm, &size, &period);
	/* set_params starts a stream only once its whole buffer is full, and a
	 * sound may be shorter than that: it would wait for the next one to be
	 * heard at all. */
	if (r >= 0 && o->start > 0) {
		start = (snd_pcm_uframes_t)o->start;
		snd_pcm_sw_params_alloca(&sw);
		r = snd_pcm_sw_params_current(pcm, sw);
		if (r >= 0)
			r = snd_pcm_sw_params_set_start_threshold(pcm, sw,
			        period < start ? period : start);
		if (r >= 0) r = snd_pcm_sw_params(pcm, sw);
	}
	if (r < 0) {
		snprintf(msg, sizeof msg, "%s: set up %s at %d Hz: %s", o->who, dev, o->rate,
		         snd_strerror(r));
		if (pcm) snd_pcm_close(pcm);
		say(o, msg);
		return false;
	}
	snprintf(msg, sizeof msg, "%s: %s open at %d Hz, %lu frames in %lu-frame periods%s",
	         o->who, dev, o->rate, (unsigned long)size, (unsigned long)period,
	         !o->join ? "" : joined ? ", joined" : ", its first holder");
	say(o, msg);
	o->pcm = pcm;
	o->held = size;
	return true;
}

bool pcm_out_write(pcm_out *o, const int16_t *buf, int frames)
{
	while (frames > 0) {
		snd_pcm_sframes_t w = snd_pcm_writei(o->pcm, buf, (snd_pcm_uframes_t)frames);

		/* Running dry is ordinary - between two sounds nothing is written -
		 * and recover starts the stream again. */
		if (w < 0) {
			if (snd_pcm_recover(o->pcm, (int)w, 1) < 0) return false;
			continue;
		}
		buf += w * 2;
		frames -= (int)w;
	}
	return true;
}

long pcm_out_delay(pcm_out *o)
{
	snd_pcm_sframes_t d;

	return o->pcm && snd_pcm_delay(o->pcm, &d) == 0 ? (long)d : -1;
}

void pcm_out_close(pcm_out *o, bool drain)
{
	if (o->pcm && drain) snd_pcm_drain(o->pcm);
	if (o->pcm) snd_pcm_close(o->pcm);
	o->pcm = NULL;
}

#else   /* not __linux__: the desktop build, through SDL */
#include <SDL.h>

bool pcm_out_open(pcm_out *o, const char *dev)
{
	SDL_AudioSpec want, have;
	char msg[160];

	(void)dev;
	memset(&want, 0, sizeof want);
	want.freq = o->rate;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = (Uint16)o->samples;
	if (!(o->dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0))) {
		snprintf(msg, sizeof msg, "%s: %s", o->who, SDL_GetError());
		say(o, msg);
		return false;
	}
	SDL_PauseAudioDevice(o->dev, 0);
	o->held = (unsigned long)o->ahead + have.samples;
	return true;
}

bool pcm_out_write(pcm_out *o, const int16_t *buf, int frames)
{
	while (SDL_GetQueuedAudioSize(o->dev) > (Uint32)o->ahead * 4)
		SDL_Delay((Uint32)o->poll_ms);
	return SDL_QueueAudio(o->dev, buf, (Uint32)frames * 4) == 0;
}

long pcm_out_delay(pcm_out *o)
{
	(void)o;
	return -1;
}

void pcm_out_close(pcm_out *o, bool drain)
{
	/* SDL has no drain: the queue waited out, then the device's own buffer. */
	if (o->dev && drain) {
		while (SDL_GetQueuedAudioSize(o->dev) > 0) SDL_Delay(5);
		SDL_Delay((Uint32)o->tail_ms);
	}
	if (o->dev) SDL_CloseAudioDevice(o->dev);
	o->dev = 0;
}

#endif
