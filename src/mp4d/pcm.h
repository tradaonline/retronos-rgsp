/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MP4D_PCM_H
#define MP4D_PCM_H

#include <stdbool.h>
#include <stdint.h>

/* The output: ALSA, opened by name, at 48 kHz S16 stereo.
 *
 * libasound directly rather than through SDL, because Diatom found SDL cannot
 * drive a bluealsa device string and a headset is a requirement.
 *
 * `default` goes through the Brick's dmix, which is what lets MP4 play over a
 * running game without either of them knowing. It NEVER touches the mixer:
 * the launcher owns the mute switch and cuts HpSpeaker Switch below the mix,
 * and a producer that writes that control to turn the speaker on is exactly
 * the bug that ownership exists to forbid. */

/* What MP4 asks the output to hold, in microseconds: long enough that a busy
 * frame in a running game, or the launcher drawing a tape, does not starve
 * it; short enough that a volume step is heard soon. A dmix gives no client
 * more than its own buffer_size (alsa-lib's pcm_direct.c), so the Pixel 2's
 * USB mix in plastron's asound.conf is sized to hold all of it, which
 * tools/usbmix-check.c checks. */
#define MP4D_LATENCY_US 200000

bool pcm_open(const char *device);   /* "default", or a bluealsa PCM name */

/* `device` opened for playback, as `mode` asks; the codec's "default" on an
 * unmixed codec (ZYPEROS_CODEC_UNMIXED, the launcher's word) joined where
 * Diatom keeps it open (src/pcm_attach.h). snd_pcm_open's 0 or -errno. */
struct _snd_pcm;
int pcm_open_codec(struct _snd_pcm **pcm, const char *device, int mode);
void pcm_close(void);

/* Into the half second decoded ahead (ahead.h), waiting while it is full; a
 * writer thread of its own takes it to the output, recovering from an
 * underrun on the way and saying each burst of them on stderr in one line
 * (src/xrunburst.h). False once the output has
 * failed with an error that would not recover. */
bool pcm_write(const int16_t *frames, int n);

/* Throw away what is queued. For pause and seek: what has been heard is where
 * the player IS, and anything still in the buffer would play a moment of the
 * old position after the new one had been asked for. */
void pcm_drop(void);

/* Frames queued but not yet heard, decoded ahead and in the output, so the
 * caller can say where the listener actually is rather than where the
 * decoder got to. */
long pcm_queued(void);
/* ...of them, the ones decoded ahead, not yet handed to the output */
long pcm_ahead(void);

const char *pcm_error(void);
/* Whether a device is open at all - pcm_open fails closed. */
bool pcm_is_open(void);
/* Whether the last open failed because another process holds the device -
 * the one failure worth waiting out. */
bool pcm_busy(void);

/* A line for the record of what was done to the output: the last 32 are kept
 * and written out by pcm_trail_dump, from a stall or a fatal signal. */
void pcm_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Write that record to `fd`. Only write(), so a signal handler may call it. */
void pcm_trail_dump(int fd);
/* How long the write in progress has been going, in ms, or 0 when none is:
 * a stall that never returns never gets noted, so the report asks. */
long pcm_in_write_ms(void);

#endif
