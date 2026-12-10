/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZYPEROS_RGSP_LEVELS_H
#define ZYPEROS_RGSP_LEVELS_H

/* Anbernic RG SP (Allwinner H700) volume and brightness constants.
 *
 * Audio controls proven from PLAST1.LOG (amixer -c audiocodec contents) and
 * BaseOS startup playback:
 *   - 'digital volume' (0..63): kept at 63 (0 dB full digital scale).
 *   - 'lineout volume' (0..31): 0 is mute=1, 1..31 is -43.5 dB .. 0 dB in 1.5 dB steps
 *     (non-inverted: higher is louder). Expressed here as attenuation (31 - raw) so
 *     shared aout_level_to_raw() and diatom ladder_window_*() work directly.
 *   - 'OutputL Mixer DACL Switch', 'OutputR Mixer DACR Switch',
 *     'LINEOUT Switch', 'SPK Switch' enabled once at mixer_defaults().
 *
 * Backlight: driven through Allwinner disp2 /dev/disp ioctls
 * (0x102 DISP_LCD_SET_BRIGHTNESS, 0x103 DISP_LCD_GET_BRIGHTNESS,
 * 0x104 ENABLE, 0x105 DISABLE), verified in BaseOS charger-wait.c. */

#define GAIN_CTL       "lineout volume"
#define GAIN_RAW_MAX   31
#define SPK_ATT_TOP    0     /* raw 31 (0 dB) */
#define SPK_ATT_BOTTOM 22    /* raw 9 (-31.5 dB) */
#define HP_ATT_TOP     4     /* raw 27 (-6 dB) */
#define HP_ATT_BOTTOM  26    /* raw 5 (-37.5 dB) */

#define VOL_MAX        20    /* PLAT_VOL_MAX: 21 positions, 0..20 */

static const unsigned char bright_ladder[] __attribute__((unused)) = {
	2, 4, 8, 16, 32, 48, 72, 96, 128, 160, 192, 255
};
#define BRIGHT_MAX ((int)(sizeof bright_ladder / sizeof bright_ladder[0]) - 1)

#endif
