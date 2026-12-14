/* SPDX-License-Identifier: GPL-3.0-only */
#include "bt_screen.h"

#include "aout_route.h"
#include "bt.h"
#include "bt_menu.h"
#include "design.h"
#include "menu.h"
#include "mp4c.h"
#include "panel.h"
#include "ui.h"
#include "uisound.h"
#include "zyperdraw.h"
#include "levels.h"
#include "wdog.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* Bluetooth: pair a headset, connect it, forget it.
 *
 * The three things this stack punishes you for getting wrong are all handled
 * in bt.c rather than here - the agent, judging by `info` instead of by the
 * return of `connect`, and where the bonds actually live. What is left here is
 * a list and four buttons.
 *
 * The list is refreshed on an INTERVAL, never per frame: every query is a fork
 * out of a 119 MB process, and this loop runs every frame. Same two seconds
 * the Wi-Fi row uses, for the same reason.
 */
#define BT_VISIBLE 7
#define BT_SCAN_S  20

/* After connecting `mac` from the Bluetooth screen: wait - five seconds at
 * most - until launch.sh has published it and the sound has reached it, so
 * the headset about to be bumped is not pulled out from under the song. Doing
 * that first sent every switch through the speaker: the old headset went,
 * MP4's write failed, it fell back, and only then was it moved - seen
 * 2026-09-26. Routing keeps running while it waits, which is what moves it. */
static void bt_await_route(const char *mac)
{
	char want[32];
	unsigned until = plat_now_ms() + 5000;
	int i;

	snprintf(want, sizeof want, "bt_%s", mac);
	for (i = 3; want[i]; i++) if (want[i] == ':') want[i] = '_';
	while ((int)(until - plat_now_ms()) > 0) {
		mp4_poll();
		aout_apply(false);
		if (!strcasecmp(aout_bt_sink(), want) &&
		    (!mp4c_heard() || !strcasecmp(mp4c_sink_now(), want)))
			return;
		SDL_Delay(50);
	}
}

/* The question before a paired headset is forgotten: true for Forget */
static bool bt_forget_asked(app *a, const bt_device *d)
{
	char q[256];

	cq_text(CQ_BT_FORGET, q, sizeof q, d->name[0] ? d->name : d->mac);
	return confirm_ask(a, CQ_BT_FORGET, q);
}

void bt_screen(app *a)
{
	bt_ui u = { 0 };
	menu_row rows[BT_VISIBLE + 6];
	unsigned next_refresh = 0, scan_until = 0, note_until = 0;
	int sel = 0;                  /* row cursor across header + devices */
	bool done = false, was_pad = false;
	int lv = panel_open();
	float k;

	u.pad_port = db_get_int(db_dev(), "bt_pad_port", 1);
	if (u.pad_port != 1 && u.pad_port != 2) u.pad_port = 1;
	u.pad_layout = db_get_int(db_dev(), "bt_pad_layout", 0);
	if (u.pad_layout != 0 && u.pad_layout != 1) u.pad_layout = 0;

	while (!done && !want_quit && a->running) {
		unsigned now = plat_now_ms();
		int nrows, i, dev_row0, total_sel, draw_sel;

		if (next_refresh == 0 || now >= next_refresh) {
			bool any_hid = false;
			u.state = bt_status();
			u.n = u.state == BT_READY ? bt_visible(u.dev, BT_MAX) : 0;
			for (i = 0; i < u.n; i++) {
				bt_label(&u.dev[i], u.vals[i], sizeof u.vals[0]);
				if (u.dev[i].hid && (u.dev[i].bonded || u.dev[i].connected))
					any_hid = true;
			}
			u.pad_shown = u.state == BT_READY && (plat_extpad_connected() || any_hid);
			if (u.pad_shown != was_pad) {
				if (u.pad_shown && sel >= 1) sel += 2;
				else if (!u.pad_shown && sel >= 3) sel -= 2;
				else if (!u.pad_shown && sel >= 1) sel = 0;
				was_pad = u.pad_shown;
			}
			next_refresh = now + 2000;
		}
		if (scan_until && now >= scan_until) scan_until = 0;
		/* A message says what just happened; it is not the state of anything,
		 * so it goes away on its own. "Forgotten" used to sit there until the
		 * screen was left and re-entered, which made it read as a condition
		 * rather than an event. */
		if (note_until && now >= note_until) { note_until = 0; u.note[0] = '\0'; }
		u.scanning = scan_until != 0;

		dev_row0 = u.pad_shown ? 3 : 1;
		total_sel = dev_row0 + u.n;
		if (sel >= total_sel) sel = total_sel - 1;
		if (sel < 0) sel = 0;
		if (sel == 0) u.cursor = BT_CURSOR_TOGGLE;
		else if (u.pad_shown && sel == 1) u.cursor = BT_CURSOR_PORT;
		else if (u.pad_shown && sel == 2) u.cursor = BT_CURSOR_LAYOUT;
		else u.cursor = sel - dev_row0;
		if (u.cursor >= 0) {
			if (u.cursor < u.top) u.top = u.cursor;
			if (u.cursor >= u.top + BT_VISIBLE) u.top = u.cursor - BT_VISIBLE + 1;
		} else if (u.top > 0 && u.top + BT_VISIBLE > u.n) {
			u.top = u.n > BT_VISIBLE ? u.n - BT_VISIBLE : 0;
		}
		draw_sel = sel < dev_row0 ? sel : dev_row0 + (u.cursor - u.top);
		nrows = bt_menu_build(&u, rows, (int)(sizeof rows / sizeof rows[0]),
		                      BT_VISIBLE);

		plat_input_poll(&a->in);
		mp4_poll();                        /* see menu_run_body */
		aout_apply(false);
		if (a->in.quit_requested) { a->running = false; return; }
		if (a->in.pressed[IN_POWER] || idle_due(a)) { power_off(a); return; }
		if (menu_leaving(a)) done = true;
		if (a->in.pressed[IN_SELECT]) mp4_open(a, NULL, NULL);

		if (in_repeat(&a->in, IN_DOWN)) sel = list_step_heard(a, IN_DOWN, total_sel, sel);
		if (in_repeat(&a->in, IN_UP))   sel = list_step_heard(a, IN_UP, total_sel, sel);
		if (u.cursor == BT_CURSOR_PORT &&
		    (a->in.pressed[IN_LEFT] || a->in.pressed[IN_RIGHT] || a->in.pressed[IN_ACCEPT])) {
			uisound_play(DS_SOUND_ACCEPT);
			u.pad_port = (u.pad_port == 1) ? 2 : 1;
			db_set_int(db_dev(), "bt_pad_port", u.pad_port);
			plat_extpad_config(u.pad_port, u.pad_layout);
			u.note[0] = '\0';
			note_until = 0;
		} else if (u.cursor == BT_CURSOR_LAYOUT &&
		           (a->in.pressed[IN_LEFT] || a->in.pressed[IN_RIGHT] || a->in.pressed[IN_ACCEPT])) {
			uisound_play(DS_SOUND_ACCEPT);
			u.pad_layout = (u.pad_layout == 0) ? 1 : 0;
			db_set_int(db_dev(), "bt_pad_layout", u.pad_layout);
			plat_extpad_config(u.pad_port, u.pad_layout);
			u.note[0] = '\0';
			note_until = 0;
		}

		if (a->in.pressed[IN_Y])
			uisound_play(u.state == BT_READY ? DS_SOUND_ACCEPT : DS_SOUND_DENY);
		if (a->in.pressed[IN_Y] && u.state == BT_READY) {
			/* TWENTY seconds, not ten. Classic inquiry runs in cycles of
			 * about 10.24 s and a device answers probabilistically within
			 * one, so a single cycle misses devices that are plainly there:
			 * measured 2026-09-06 with an OpenRun Pro in pairing mode, ten
			 * seconds found nothing twice and twenty found it first try.
			 *
			 * It costs nothing to wait. The list refreshes every two seconds
			 * while the scan runs, so results appear as they arrive rather
			 * than at the end - a longer window only means it keeps
			 * filling. */
			bt_scan(BT_SCAN_S);
			scan_until = now + BT_SCAN_S * 1000;
			next_refresh = now + 1500;
			u.note[0] = '\0';
			note_until = 0;
		}

		if (a->in.pressed[IN_ACCEPT] &&
		    u.cursor != BT_CURSOR_PORT && u.cursor != BT_CURSOR_LAYOUT) {
			char err[64];

			uisound_play(DS_SOUND_ACCEPT);
			if (u.cursor == BT_CURSOR_TOGGLE) {
				bool want = u.state != BT_READY;

				/* The preference either way: launch.sh reads it at boot and
				 * starts the stack or not. */
				db_set_int(db_dev(), "bluetooth", want ? 1 : 0);
				db_write_boot_env();

				wait_panel(a, "Bluetooth",
				           want ? T(S_BT_TURNING_ON) : T(S_BT_TURNING_OFF));
				/* The stack's start and the radio's power, a minute and
				 * more at worst (bt.c's waits): a long task (wdog.h) */
				wdog_hold("Bluetooth");
				/* On: the stack first when there is no adapter (Bluetooth
				 * was off at boot), so the switch works now rather than at
				 * the next boot. Never bt_power without one: bluetoothctl
				 * waits for a controller that is not coming. Off: the
				 * adapter, then the stack and the radio's power. */
				if (want && u.state == BT_NO_ADAPTER && !bt_up()) {
					snprintf(u.note, sizeof u.note, "%s", T(S_BT_NOT_UP));
				} else {
					/* The stack just started: the bonds are readable now
					 * (on the Brick they're on plastron's state partition,
					 * which bt_up mounts), so a PCM for each, as after a
					 * pair. The one written at boot had none to read */
					if (want && u.state == BT_NO_ADAPTER)
						bt_asoundrc(P_ROOT, P_USERDATA);
					bt_power(want);
					/* and the loop that says where the sound goes,
					 * which only a boot with Bluetooth on started:
					 * without it a headset connected now stayed off
					 * the sound until a restart. One of it at most
					 * (bt.h) */
					if (want) bt_loop_start(P_ROOT);
					if (!want) bt_down();
					snprintf(u.note, sizeof u.note, "%s", want ? T(S_BT_ON) : T(S_BT_OFF));
				}
				wdog_release();
				note_until = now + 4000;
				next_refresh = 0;
			} else if (u.cursor < u.n) {
				bt_device *d = &u.dev[u.cursor];

				/* A pair, a connect and the others let go: over a
				 * minute at worst (wdog.h) */
				wdog_hold("Bluetooth");
				if (d->connected) {
					wait_panel(a, "Bluetooth", T(S_BT_DISCONNECTING));
					/* Let go, and kept so: the reconnect loop dials no
					 * headset in the hold until it is connected here
					 * again (bt.h). Before the disconnect, so no pass
					 * between the two dials it back. */
					bt_hold_edit(BT_HOLD_FILE, d->mac, true);
					if (bt_disconnect(d->mac)) d->connected = false;
					snprintf(u.note, sizeof u.note, "%s", T(S_BT_DISCONNECTED)); note_until = now + 4000;
				} else {
					bool ok = true;

					if (!d->bonded) {
						wait_panel(a, "Bluetooth", T(S_BT_PAIRING));
						ok = bt_pair(d->mac, err, sizeof err);
						if (!ok) {
							snprintf(u.note, sizeof u.note, "%s", err);
							note_until = now + 4000;
						} else {
							/* A PCM for the new bond. The emulator and
							 * MP4 already running see it at their next
							 * open - see bt.h. */
							bt_asoundrc(P_ROOT, P_USERDATA);
						}
					}
					if (ok) {
						wait_panel(a, "Bluetooth", T(S_BT_CONNECTING));
						/* Chosen again: the loop may keep it connected */
						bt_hold_edit(BT_HOLD_FILE, d->mac, false);
						if (bt_connect(d->mac, err, sizeof err)) {
							int bumped = 0;

							if (bt_is_hid(d->mac)) {
								d->hid = true;
								u.pad_shown = true;
								if (!was_pad) {
									if (sel >= 1) sel += 2;
									was_pad = true;
								}
							} else {
								bt_await_route(d->mac);
								bumped = bt_disconnect_others(d->mac);
							}

							d->connected = true;
							snprintf(u.note, sizeof u.note, "%s",
							         bumped ? T(S_BT_CONNECTED_OTHER_PAIRED)
							                : T(S_BT_CONNECTED));
							note_until = now + 4000;
						} else {
							snprintf(u.note, sizeof u.note, "%s", err); note_until = now + 4000;
						}
					}
				}
				wdog_release();
				next_refresh = 0;
			}
		}

		/* X forgets a paired headset, and only that, after asking as Wi-Fi's
		 * Forget asks (CQ_BT_FORGET; my call, 2026-11-23): it has to be
		 * paired again to be used */
		if (a->in.pressed[IN_X])
			uisound_play(u.cursor >= 0 && u.cursor < u.n && u.dev[u.cursor].bonded
			             ? DS_SOUND_ACCEPT : DS_SOUND_DENY);
		if (a->in.pressed[IN_X] && u.cursor >= 0 && u.cursor < u.n &&
		    u.dev[u.cursor].bonded && bt_forget_asked(a, &u.dev[u.cursor])) {
			wait_panel(a, "Bluetooth", T(S_BT_FORGETTING));
			wdog_hold("Bluetooth");
			if (bt_forget(u.dev[u.cursor].mac)) {
				bt_hold_edit(BT_HOLD_FILE, u.dev[u.cursor].mac, false);
				bt_asoundrc(P_ROOT, P_USERDATA);
				snprintf(u.note, sizeof u.note, "%s", T(S_BT_FORGOTTEN)); note_until = now + 4000;
			} else {
				snprintf(u.note, sizeof u.note, "%s", T(S_BT_NOT_UNPAIRED)); note_until = now + 4000;
			}
			wdog_release();
			next_refresh = 0;
		}

		levels_keys(&a->in, BOOST_HIDE);

		if (!panel_frame(a, lv, &k)) continue;
		tick_tint(a);
		tick_theme(a);
		draw_shelf(a);
		ui_scrim_k(a->r, 0, k);
		menu_draw(a, "Bluetooth", rows, nrows, draw_sel, menu_std_width(a),
		          MENU_ZYPEROS);
		plat_draw_osd(a->r);
		plat_present();
		ui_frame_rest(8);
	}
	panel_close(a, lv, false);

	/* On the way out, not while the list is up: `bluetoothctl devices` reads
	 * the same cache, so sweeping mid-screen would empty the list the player
	 * is looking at. */
	bt_sweep_cache(NULL);
}
