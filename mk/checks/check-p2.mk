CHECKS += check-p2
#| the launcher's side of NES Player 2 (`src/p2.c`), on fakes for every process and protocol
#| action: Player 2 offered on the NES's core (`fceumm`) alone, with its buttons (0x01FD) and two
#| players, and only on a device that has it; the cable when a computer is on it, else the Wi-Fi
#| network the handheld has joined, else the hotspot when an adapter is in; the page's address on
#| each link; Diatom's PLAYER2 answer read by its
#| pairs; on the hotspot `SETPLAYER2 on=1 buttons=0x01FD players=2`, the theme file and the
#| hotspot, and p2d (with `--dns`) only once the hotspot is up; on the cable the link,
#| retronosflip.local (asked again while it would not start) and p2d on the device's own cable
#| address (the Brick's 10.55.0.2 as well as the Pixel 2's 10.42.0.1; none is no p2d), at once when
#| that address is there and else once it is, the cable looked at in every tick meanwhile and the
#| page waiting with the cable's line, never the hotspot's start (p2d started before the address
#| could not bind it), one p2d, and none after a stop or the game's end that came first, a p2d that
#| will not start then said once over the game; a refusal starts nothing
#| and leaves no link to close, and no answer in time is told `on=0` too; the stop in the reverse
#| order after any end of a game (p2d's SIGTERM, SIGKILL a second later if it stays, `on=0`, the
#| share's file, then the hotspot or retronosflip.local and the cable's link), a second stop doing
#| nothing; the game's end saying nothing (no notice and nothing to Diatom from a tick after it,
#| nor when the share goes or p2d ends with 0); a notice as each guest's bit comes and goes, and
#| none for a bit past the system's players; a failure the tick meets (p2d or the hotspot gone)
#| said once and stopping only what stops at once; the theme file again on a theme change; on the
#| network the game's PIN (made before Diatom is asked, none and nothing starts), retronosflip.local on
#| its address and p2d there with `--pin`, no hotspot, no cable and no DNS, the stop leaving the
#| Wi-Fi as it is; the PIN the same after a stop and a start, never on the hotspot's p2d or code,
#| gone with the game and new in the next; p2d's count of wrong PINs (`--wrong`) taken away with
#| each new PIN before Diatom is asked, kept through a stop and a start, and a new PIN at the next
#| start once it reached ten, in the code too; one that cannot be taken away starts nothing; back
#| from the hotspot, p2d once the address comes, looked
#| at four times a second, and the failure after 30 s; the address gone or another one a failure
#| said once; the hotspot instead where it was chosen on that network, and the way last started on
#| each network kept, newest first, 8 at most; Same Buttons offered on exactly its list of systems by tag (NES, SNES, Genesis, Master
#| System, SG-1000, TurboGrafx-16, Atari 2600/5200/7800, ColecoVision, Neo Geo, Arcade, MAME, PS1,
#| Saturn, Sega CD, 32X, 3DO, Neo Geo CD, MSX2, Vectrex, TIC-80), every system in
#| `config/systems.cfg` in that list or in the one it is not offered on; `SETSAME` and its `SAME`
#| answer, an old answer read away first, a refusal and no answer said (and told off); the phone
#| wins: `SETSAME on=0` before `SETPLAYER2 on=1`, Same Buttons refused with nothing sent while
#| the phone is on, not back after its stop; off at the game's end; and what is said over the game
#| as it goes on after the menu (the row's words at each change, Same Buttons over Off when the
#| phone took it, the notice while the phone waits)
