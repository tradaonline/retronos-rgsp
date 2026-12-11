/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_PCM_ATTACH_H
#define ZYPEROS_PCM_ATTACH_H

/* The codec of a device whose kernel has no dmix (a profile's codec_unmixed:
 * the RG SP's 4.9 is built without CONFIG_SYSVIPC, which dmix needs) is a
 * single PCM substream that the launcher's mix, MP4 and Diatom take in turn.
 * Its last close powers the DAC down at once (ASoC's soc_pcm_close issues
 * SND_SOC_DAPM_STREAM_STOP; the vendor driver ignores pmdown_time) and the
 * next prepare powers it up again, and the speaker amplifier, which the
 * vendor driver leaves on, plays both steps: a pop each time a game starts
 * or ends (measured on the RG SP, 2026-12-11).
 *
 * ALSA lets a second open join a substream that is open already: the device
 * node opened with O_APPEND counts one more on it (snd_pcm_attach_substream,
 * sound/core/pcm.c) and only the last close releases it
 * (snd_pcm_release_substream). So Diatom, which runs from the launcher's
 * start to its end, keeps the codec open, and every other opener joins it:
 * a program that lets go then frees only its own handle (alsa-lib's close
 * drops and frees the hardware parameters, which mutes the codec digitally
 * and stops its DMA) and the DAC keeps its power.
 *
 * alsa-lib has the mode, SND_PCM_APPEND in its src/pcm/pcm_local.h, and its
 * hw plugin opens the node with O_APPEND for it (pcm_hw.c), through a plug
 * too (the slave is opened with the caller's mode); but its public pcm.h
 * does not export it. */
#include <alsa/asoundlib.h>
#include <errno.h>
#include <stdbool.h>

#ifndef SND_PCM_APPEND
#define SND_PCM_APPEND (1 << 8)
#endif

/* `dev` for playback: joined when someone has it open, opened as its first
 * holder when nobody has (the kernel's -EBADFD to a join: nothing to join).
 * Without blocking either way, so a device that is busy says so instead of
 * waiting for its holder; `mode` without SND_PCM_NONBLOCK is then set back
 * to blocking writes. *joined says which it was. 0 or a negative errno. */
static inline int pcm_attach_open(snd_pcm_t **pcm, const char *dev, int mode, bool *joined)
{
	int r = snd_pcm_open(pcm, dev, SND_PCM_STREAM_PLAYBACK,
	                     mode | SND_PCM_NONBLOCK | SND_PCM_APPEND);

	*joined = r >= 0;
	if (r == -EBADFD) r = snd_pcm_open(pcm, dev, SND_PCM_STREAM_PLAYBACK, mode | SND_PCM_NONBLOCK);
	if (r >= 0 && !(mode & SND_PCM_NONBLOCK) && (r = snd_pcm_nonblock(*pcm, 0)) < 0)
		snd_pcm_close(*pcm);
	return r;
}

#endif
