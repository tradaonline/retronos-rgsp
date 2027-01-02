/* SPDX-License-Identifier: GPL-3.0-only */
/* What a handheld without the part does, for every hook platform.h and its
 * neighbours mark optional (make check-platform-hooks; docs/porting.md).
 *
 * Each one here is weak: a platform file, src/device/<backend>.c, that
 * defines the hook wins at the link, and one that leaves it out gets this.
 * So a new handheld links with only the hooks marked required, and adds the
 * rest as each part is brought up. Every answer here is the one the header's
 * comment gives for a handheld without the part: no motor, no jack, no mute
 * switch, no display table, no side lights, no cable network, no radio.
 *
 * Nothing here is reached on the Pixel 2, the R36S, the Brick, the Smart Pro
 * or the host but plat_stick_gains, which a handheld's sticks file defines
 * (src/device/build.h, `sticks`) and the Pixel 2 and the Brick have none of,
 * and plat_cable_way, whose answer is their link on every one of them but
 * the Brick's (and the Smart Pro's): their platform files define every
 * other hook, so the link takes theirs.
 * These are for a handheld being brought up, and keep one answer per hook
 * instead of one copy in each new platform file. */
#include "device.h"
#include "device/hwfacts.h"
#include "hwreport.h"
#include "stickcal.h"
#include "usbpeer.h"
#include "usbport.h"

#include <stddef.h>
#include <string.h>

#define PLAT_DEFAULT __attribute__((weak))

/* ---- the screen ---- */

/* No still for plastron's splash to hold while a port loads */
PLAT_DEFAULT bool plat_save_screen(const char *path) { (void)path; return false; }
PLAT_DEFAULT bool plat_save_screen_hidden(const char *path) { (void)path; return false; }
/* Nothing keeps the frame on the panel */
PLAT_DEFAULT SDL_Texture *plat_shown(void) { return NULL; }
/* No pictures of the panel to load */
PLAT_DEFAULT SDL_Texture *plat_load_screen(const char *path) { (void)path; return NULL; }
PLAT_DEFAULT bool plat_display_surface(int *w, int *h) { (void)w; (void)h; return false; }
PLAT_DEFAULT void plat_video_reclaim(void) { }

/* ---- the buttons ---- */

/* portkeys empties a stopped program's input queues after the menu over it */
PLAT_DEFAULT void plat_input_alone(void) { }

/* ---- the sticks: none to calibrate ---- */

/* No stick reader: a handheld whose build names no sticks file
 * (src/device/build.h, `sticks`), the Pixel 2's and the Brick's among them */
PLAT_DEFAULT const struct stickcal_gains *plat_stick_gains(void) { return NULL; }

/* ---- the motor ---- */

PLAT_DEFAULT bool plat_rumble_buzz(float scale, int ms) { (void)scale; (void)ms; return false; }

/* ---- the brightness past the backlight, and the display's table ---- */

PLAT_DEFAULT void plat_brightness_lift(int lift) { (void)lift; }
/* No backlight value to hand to another program */
PLAT_DEFAULT int plat_brightness_raw(int level) { (void)level; return -1; }
PLAT_DEFAULT void plat_display_plain(void) { }
PLAT_DEFAULT void plat_screen_colors(const screen_colors *c, bool keep) { (void)c; (void)keep; }
PLAT_DEFAULT void plat_screen_colors_tick(bool now) { (void)now; }
PLAT_DEFAULT bool plat_screen_saturation_here(void) { return false; }
PLAT_DEFAULT void plat_night(const struct night_cfg *n) { (void)n; }
PLAT_DEFAULT void plat_night_preview(int warmth) { (void)warmth; }
PLAT_DEFAULT bool plat_night_tick(void) { return false; }

/* ---- sound: no jack, no mute switch, no USB sound card ---- */

PLAT_DEFAULT void plat_audio_jack_poll(void) { }
PLAT_DEFAULT bool plat_mute_poll(bool own_volume) { (void)own_volume; return false; }
PLAT_DEFAULT bool plat_muted(void) { return false; }
PLAT_DEFAULT bool plat_headphones_present(void) { return false; }
PLAT_DEFAULT bool plat_extpad_connected(void) { return false; }
PLAT_DEFAULT void plat_extpad_config(int port, int layout) { (void)port; (void)layout; }
PLAT_DEFAULT bool plat_usb_audio_present(void) { return false; }
/* No clock of its own changes under its sound */
PLAT_DEFAULT void plat_sound_clocks(bool playing) { (void)playing; }
/* No memory clock of its own to lower */
PLAT_DEFAULT void plat_ram_idle(bool idle) { (void)idle; }

/* ---- the battery past its level ---- */

/* No capacity files: About says the health is unknown */
PLAT_DEFAULT const char *plat_battery_info_path(void) { return NULL; }
/* No temperature read: no "Getting hot" */
PLAT_DEFAULT bool plat_chip_temp(int *mc) { (void)mc; return false; }
/* No gauge for the charging screen to read */
PLAT_DEFAULT bool plat_charge_read(struct ch_reading *r) { (void)r; return false; }
PLAT_DEFAULT bool plat_charge_limit_supported(void) { return false; }
PLAT_DEFAULT void plat_charge_limit_set(int pct) { (void)pct; }

/* ---- the radio ---- */

/* No radio: everything that needs one is hidden */
PLAT_DEFAULT bool plat_has_wifi(void) { return false; }
/* On never comes; off is where it already is */
PLAT_DEFAULT int  plat_wifi_radio_on(void) { return -1; }
PLAT_DEFAULT void plat_wifi_radio_off(void) { }

/* ---- side lights ---- */

PLAT_DEFAULT side_lights plat_side_lights(void) { return LIGHTS_DEFAULT; }
PLAT_DEFAULT void plat_side_lights_set(side_lights on) { (void)on; }
PLAT_DEFAULT void plat_side_lights_say(const char *line) { (void)line; }

/* ---- the boot screen ---- */

/* Its boot has no theme screen */
PLAT_DEFAULT int plat_boot_theme(const char *text) { (void)text; return 0; }

/* ---- the USB cable (usbpeer.h, usbport.h) ---- */

/* Files move over Wi-Fi: no network over the cable */
PLAT_DEFAULT bool plat_cable_link(char *addr, size_t n) { (void)addr; (void)n; return false; }
/* The way is the link: false with no cable network. The Pixel 2 and the
 * R36S take this one, their link being the port's role. */
PLAT_DEFAULT bool plat_cable_way(char *addr, size_t n) { return plat_cable_link(addr, n); }
PLAT_DEFAULT void plat_cable_reconnect(void) { }
/* The link is not the launcher's to bind, so it keeps its own */
PLAT_DEFAULT usb_peer plat_usb_peer(void) { return USB_PEER_UNKNOWN; }
/* A link that is always on */
PLAT_DEFAULT bool plat_usb_link(int op) { (void)op; return true; }
PLAT_DEFAULT int plat_usb_configured(void) { return -1; }
/* File Transfer shows no steps */
PLAT_DEFAULT bool plat_cable_sense(link_sense *out) { (void)out; return false; }
/* No plastron usbrole */
PLAT_DEFAULT bool plat_usb_power(usb_power *out) { (void)out; return false; }
PLAT_DEFAULT bool plat_usb_power_grant(unsigned plug) { (void)plug; return false; }
PLAT_DEFAULT bool plat_usb_power_mode(bool automatic) { (void)automatic; return false; }
/* A port that is never a host */
PLAT_DEFAULT bool plat_phone_link(bool act, char *ifname, size_t in, char *ip, size_t n)
{
	(void)act; (void)ifname; (void)in; (void)ip; (void)n;
	return false;
}
PLAT_DEFAULT bool plat_usb_iphone(void) { return false; }
PLAT_DEFAULT bool plat_usb_handheld(void) { return false; }
/* No cable address of its own to take off */
PLAT_DEFAULT void plat_cable_join(bool on) { (void)on; }
/* A USB device first, as every port was before host_default: its PHY tells
 * a computer by itself, and the computer question comes at a plug */
PLAT_DEFAULT const usb_port *plat_usb_port(void)
{
	static const usb_port def = { false, NULL, 0 };

	return &def;
}

/* ---- the log pack's hardware report (hwreport.h) ---- */

/* What every device reads the same way (src/device/hwfacts.h: the GL
 * renderer, the inputs, the Wi-Fi driver, the start's marks), and nothing of
 * its own: no panel line, no closed files */
PLAT_DEFAULT void plat_hw_facts(hw_facts *f)
{
	memset(f, 0, sizeof *f);
	f->closed_total = -1;
	hwf_common(f);
}

/* A boot that reads as everything after it does */
PLAT_DEFAULT void plat_boot_read_done(void) { }

/* ---- the seam inside the platform layer (device.h) ---- */

/* Nothing remembered about a jack or a switch */
PLAT_DEFAULT void device_levels_forget(void) { }
/* Diatom and the launcher draw on one framebuffer by turns: nothing to pass */
PLAT_DEFAULT void device_display_release(void) { }
PLAT_DEFAULT void device_display_take(void) { }
/* Diatom draws on the panel: the wait is as asked */
PLAT_DEFAULT unsigned device_game_wait(unsigned ms) { return ms; }
