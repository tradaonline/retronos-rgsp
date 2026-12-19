/* SPDX-License-Identifier: GPL-3.0-only */
/* Whether a Nintendo DS game's resume loads with the BIOS this card gives
 * DSperate, or the game starts from its own save, said.
 *
 * DSperate (v3.4.1, src/core/nds.cpp) keeps in each save state which BIOS
 * it was made with: an FNV-1a hash of the ARM9 BIOS's 4 KB then the ARM7's
 * 16 KB as the machine saw them, dumps from Bios/ (bios9.bin and bios7.bin,
 * both or neither) or its own free BIOS when they are not there. A state
 * made with another pair is refused ("save state was made with a different
 * BIOS"): the ARM7 would go on inside code that is not there. Diatom then
 * starts the game from its battery save, and nothing said why: a Pixel 2
 * with dumps, a Mario Kart DS resume made on an R36S with none (2026-12-12),
 * which read as progress lost.
 *
 * So the launcher reads the hash a state was made with and works out the
 * one this card gives, as DSperate does, before the start: a state that
 * would be refused is not handed to Diatom, and the start says why over the
 * game (src/launch_screen.c), with the device that made it when Sync knows
 * (src/syncd.h, syncd_state_by). Sync's BIOS group shares Bios/ so the two
 * cards have the same files (src/syncbios.h).
 *
 * The state's file is Diatom's (diatom/src/statefile.h): its header, then
 * the core's bytes, an LZ4 block since 2026-11-12; DSperate's own come
 * after the wrapper's four-byte length: "DSST", its format version, then
 * the HEAD chunk ("HEAD", its length, the game code, the ROM's identity, the
 * BIOS's, the firmware's). Only the first 48 bytes are unpacked.
 *
 * A firmware.bin that differs is not refused (DSperate only logs it), so
 * it is not looked at here.
 *
 * Plain C, no SDL: tools/dsbios-check.c holds it, and
 * mk/dsperate-bios-check.sh holds DSB_FREEBIOS and the refusal to a built
 * core. */
#ifndef ZYPEROS_DSBIOS_H
#define ZYPEROS_DSBIOS_H

#include <stdbool.h>
#include <stdint.h>

/* The hash of DSperate v3.4.1's free BIOS (its kFreeBios9 and kFreeBios7,
 * zero-filled to 4 KB and 16 KB), the BIOS of a run with no dumps */
#define DSB_FREEBIOS 0xc0622551e48e68c9ull

/* The DS's files in Bios/, for Sync's wait before a start (src/syncd.h) */
#define DSB_NAMES "bios7.bin,bios9.bin,firmware.bin"

/* The BIOS a DSperate state in a Diatom state file was made with. False
 * when it is not one, or cannot be read. */
bool dsb_state_bios(const char *state_path, uint64_t *id);

/* The BIOS DSperate has with the card's Bios/ (`dir`): the dumps' hash when
 * bios9.bin (4 KB) and bios7.bin (16 KB) are both there, DSB_FREEBIOS when
 * neither is; `dumps` says which. False when the core would not start
 * (one of the two alone, or one of another size). */
bool dsb_card_bios(const char *dir, uint64_t *id, bool *dumps);

#endif
