CHECKS += check-portkeys-flow
#| The actual portkeys reader and loop with fake syscalls: poll races, pending release, overflow,
#| removal, noise, and clocks; and over a port, the power key and an empty battery (two readings 5
#| s apart at 2%, or three under the Pixel 2's 3.45 V empty voltage at 50%, off the charger), each
#| one USR1 to launch.sh and never one to init; before that, "Battery almost empty" (DESIGN.md
#| 11.77) said over any port as over your PICO-8 at the first reading at the critical 5% off the
#| charger, once, the loop's next pass at once to put it up, before the empty battery's USR1:
#| never on the charger, at 10% or from no reading,
#| once however the gauge wobbles over the line, and again only after the charger came and went,
#| one not up yet let go of on it; every battery reading passed on for the low-battery
#| disc, the charger with it, and On-Screen Stats' vertical-blank file polled with the keys and
#| read only when ready; over your PICO-8, the joypad's events through the chord rule to one act
#| after the pass (none from another device, with no table, after the d-pad, for a SELECT a resync
#| found down, or for Quick Save), and Auto Off: its time with no key one USR1, the charger holding
#| it, a gap past IDLE_GAP_MS starting it again, the loop looking inside that gap, Never ending
#| nothing; and the pad PICO-8 reads, every joypad event handed to it in order and no other
#| device's, asked each pass, told of a resync and of the joypad gone, and no menu from a MENU let
#| go after MENU+START sent the port home; MENU+L2 the launcher's lock once, then the power key
#| drained and the keys resynced; and the real menu_show_fb, the menu's and the lock's stop and go:
#| the port's group stopped, its frame written for the launcher (`PORT_MENU_STILL`), the launcher
#| with `--lock` (over a port still starting too), then the
#| frame put back, the port's queues emptied and the group going on in that order, Auto Off's POWER
#| one USR1 to launch.sh after it, a killed launcher Continue; and the real menu_waiting, MENU and
#| MENU's lock over a port still starting: the launcher waited for to its end even when TERM lands
#| in that wait (launch.sh ending portkeys after the port ended under the menu), then the loading
#| screen back and the group going on.
