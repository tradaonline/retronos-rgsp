/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RETRONOS_RETROEMBLEM_H
#define RETRONOS_RETROEMBLEM_H

/* The Retronos emblem: a classic pocket handheld, 16 x 20 cells. The one
 * definition every place that shows the mark draws from: the menus, the
 * song pop-up and the charging screen through src/zyperdraw.c's textures,
 * and the notice an unlock lays over a game through src/noticeart.c's
 * pixels. Plain C with no SDL, so both, and the checks, share it. */

#include <stdbool.h>
#include <stdint.h>

#define RETRO_EMBLEM_W 16
#define RETRO_EMBLEM_H 20

static const char *const retro_emblem_art[RETRO_EMBLEM_H] = {
	".OOOOOOOOOOOOOO.",
	"OCCCCCCCCCCCCCCO",
	"OCBBBBBBBBBBBBCO",
	"OCBGGGGGGGGGGGBO",
	"OCBGTTTTTTTTGGBO",
	"OCLGGUUUUUUGGGBO",
	"OCBGGUUUUUUGGGBO",
	"OCBGGGGGGGGGGGBO",
	"OCBTTTTTTTTTTGBO",
	"OCBBBBBBBBBBBBCO",
	"OCCCCCCCCCCCCCCO",
	"OCCDDCCCCCCCCCPO",
	"OCDDDDCCCCCCAACO",
	"OCCDDCCCCCCAACCO",
	"OCCCCCCCCCCCCCCO",
	"OCCCCCPOOPCCCCCO",
	"OCCCCCCCCCCCCSSO",
	"OCCCCCCCCCCCSSSO",
	"OSSSSSSSSSSSSSSO",
	".OOOOOOOOOOOOOO.",
};

/* A cell's color as 0xAARRGGBB, 0 for none. `asleep` dims the screen and
 * the LED (the charging screen); `blink` turns the visor teal (the runner). */
static inline uint32_t retro_emblem_color(char ch, bool asleep, bool blink)
{
	switch (ch) {
	case 'O': return 0xFF282C38u;                                 /* outline */
	case 'C': return 0xFFECE7DCu;                                 /* classic shell */
	case 'S': return 0xFFC4BDB0u;                                 /* bevel shade */
	case 'B': return 0xFF2C3240u;                                 /* dark bezel */
	case 'L': return asleep ? 0xFF5A5F6Eu : 0xFFE85D4Au;          /* power LED */
	case 'G': return asleep ? 0xFF1A2630u : 0xFF18343Eu;          /* LCD bg */
	case 'U': return asleep ? 0xFF2B4148u : (blink ? 0xFF4FB3A5u : 0xFFF4A259u); /* sun/visor */
	case 'T': return asleep ? 0xFF233940u : 0xFF4FB3A5u;          /* teal horizon */
	case 'D': return 0xFF30343Cu;                                 /* d-pad */
	case 'A': return 0xFFCC3E4Eu;                                 /* A/B buttons */
	case 'P': return 0xFF74706Cu;                                 /* start/select */
	default:  return 0u;
	}
}

#endif
