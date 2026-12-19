/* A microphone for a core that listens, on a handheld that has none: the
 * Microphone hotkey (chord.h's CHORD_MIC, SELECT+Y from the start) held is a
 * blow into it, and silence otherwise.
 *
 * A DS game asks the player to blow or shout (Nintendogs, Phantom
 * Hourglass's candles) and reads its microphone through the touchscreen
 * controller's AUX channel. DSperate keeps that channel at its middle,
 * silence, while it has no samples (Io::mic_sample's 0x800), and dsperate-lr
 * takes samples from the frontend through libretro's own microphone
 * (RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE): it asks for the interface as
 * a game loads, opens the microphone the first time the game reads the
 * channel (Io::mic_used) and reads it once a frame, before the frame runs.
 * Diatom answers that interface with this one microphone and no device
 * under it:
 *
 *   - while the hotkey is held, each read is a frame of white noise at 80%
 *     of full scale, the fake microphone DSperate's own frontend gives a
 *     device with none (its `mic` key held, Input::fake_mic_frame): loud
 *     for a game that checks the level, never the same twice for one that
 *     checks that the signal moves;
 *   - otherwise a read gives no samples, and the core has silence, as it
 *     had with no microphone at all: nothing is filled and nothing changes
 *     for a game nobody blows into.
 *
 * One microphone at a time, as RetroArch has. The core's frame thread opens,
 * reads and closes it, and main.c says held on the same thread, at the
 * core's poll, so nothing here is shared between threads. */
#ifndef DIATOM_MIC_H
#define DIATOM_MIC_H

#include <stdbool.h>

#include "libretro.h"

/* The interface, for GET_MICROPHONE_INTERFACE: false for a version other
 * than RETRO_MICROPHONE_INTERFACE_VERSION, as RetroArch answers one */
bool diatom_mic_interface(struct retro_microphone_interface *mi);

/* Whether the Microphone hotkey is held now (chord_holding) */
void diatom_mic_hold(bool held);

/* A core has the microphone open and on: a game listens, and the hotkey is
 * one (main.c's live keys) */
bool diatom_mic_listening(void);

/* As a game ends: a microphone its core left open is closed (dsperate-lr
 * closes its own in retro_unload_game), and the hotkey let go */
void diatom_mic_reset(void);

/* The samples a read gives for `rate`, a frame's at 60 a second and one
 * more, as DSperate's frontend sizes its fake microphone's frame */
unsigned diatom_mic_frame_samples(unsigned rate);

#endif
