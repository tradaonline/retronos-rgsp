/* SPDX-License-Identifier: GPL-3.0-only */
/* Anbernic RG SP (Allwinner H700, 4x Cortex-A53 @ 1.512 GHz, 720x480 3:2)
 * core options. Keeps conservative 1x native / dynamic-recompiler defaults
 * matching Brick/Pixel2 until per-core frame budgets are measured on RG SP. */
#include "profile.h"

const dev_default dev_coreopts_rgsp[] = {
	/* Dreamcast (flycast2021): its native 640x480, which this 720x480 panel
	 * shows 1:1 at Original Shape. Measured on the same build, Virtua Tennis
	 * 2: 38.5 pictures a second at 640x480 against 33.4 at 320x240, which
	 * also loses the court's thin lines (2026-12-11). Either way the core,
	 * not the panel's path, holds the pictures to 30 to 40 a second, and its
	 * heaviest close-ups at 640x480 slow the game. 320x240 is still the
	 * player's in Core Settings (the core says it needs a restart). */
	{ "coreopt..reicast_internal_resolution", "640x480" },
	/* Dreamcast only: flycast2021 waits for its drawing thread to finish the
	 * last picture instead of dropping the new one. Measured, Virtua Tennis 2
	 * at 640x480 (2026-12-11): 57% of pictures held two refreshes, an even
	 * 30 a second, against 31% with it off, at about the same rate (35.4
	 * pictures a second against 37.2). The cost: in heavy scenes the game
	 * itself runs about 4 to 8% slow, the sound's rate control at its limit.
	 * Chosen by the maintainer, who found it smoother by eye. Off again in
	 * Core Settings. */
	{ "coreopt.DC.reicast_synchronous_rendering", "enabled" },
	{ "coreopt..mupen64plus-43screensize", "320x240" },
	{ "coreopt.N64.mupen64plus-EnableFBEmulation", "False" },
	{ "coreopt.N64.mupen64plus-pak1", "rumble" },
	{ "coreopt.N64.parallel-n64-gfxplugin", "glide64" },
	{ "coreopt.N64.parallel-n64-gfxplugin-accuracy", "medium" },
	{ "coreopt.N64.parallel-n64-framerate", "fullspeed" },
	{ "coreopt.N64.parallel-n64-rspplugin", "hle" },
	{ "coreopt.N64.parallel-n64-cpucore", "dynamic_recompiler" },
	{ "coreopt.N64.parallel-n64-screensize", "320x240" },
	{ "coreopt.N64.parallel-n64-pak1", "rumble" },
	{ "coreopt.PS1.pcsx_rearmed_analog_combo", "l3+r3" },
	{ "coreopt..opera_dsp_threaded", "enabled" },
	{ "coreopt.PSP.ppsspp_backend",                       "opengl" },
	{ "coreopt.PSP.ppsspp_cpu_core",                      "JIT" },
	{ "coreopt.PSP.ppsspp_fast_memory",                   "enabled" },
	{ "coreopt.PSP.ppsspp_internal_resolution",           "480x272" },
	{ "coreopt.PSP.ppsspp_auto_frameskip",                "disabled" },
	{ "coreopt.PSP.ppsspp_frameskip",                     "disabled" },
	{ "coreopt.PSP.ppsspp_frame_duplication",             "disabled" },
	{ "coreopt.PSP.ppsspp_gpu_hardware_transform",        "enabled" },
	{ "coreopt.PSP.ppsspp_software_skinning",             "enabled" },
	{ "coreopt.PSP.ppsspp_lazy_texture_caching",          "enabled" },
	{ "coreopt.PSP.ppsspp_spline_quality",                "Low" },
	{ "coreopt.PSP.ppsspp_skip_gpu_readbacks",            "enabled" },
	{ "coreopt.PSP.ppsspp_texture_anisotropic_filtering", "disabled" },
	{ "coreopt.PSP.ppsspp_texture_scaling_level",         "disabled" },
	{ "coreopt.DOOM.prboom-rumble",                       "enabled" },
	{ NULL, NULL },
};
