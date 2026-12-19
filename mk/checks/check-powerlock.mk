CHECKS += check-powerlock
#| POWER while music plays (src/powerhold.h, DESIGN.md 11.47 and 11.61), the same for every player on
#| Press or Hold: the real launcher in desk mode's dummy window on the README's media card as a Pixel
#| 2, against a stand-in daemon (check-pico8-mp4's) and, for a game, a stand-in Diatom. With a song
#| playing a click of POWER locks the handheld and the song goes on (no PAUSE or STOP to the daemon)
#| on Now Playing (Press and Hold), behind the home and over a game (PAUSE, then the lock), and the
#| lock says how to turn off; POWER held shows the hold's pill and then turns the handheld off, on Now
#| Playing and through the lock (over a game the game stopped first). The lock over your PICO-8
#| reads MP4 heard from the equalizer's shared file's cut: it says how to turn off, and POWER held
#| is POWER to portkeys (portkeys's click is check-portkeys-flow's). A video playing locks the same,
#| the video going on and the screen lit. With no song, or a song or a video
#| paused, a click turns it off at once on Press and does nothing on Hold, as before. Every wait is for an
#| event (a log line, a string drawn, a word to the daemon or Diatom, the desk's state), never a time

# Asked for on the Discord: a short press of POWER as a lock screen, the music going on
check-powerlock: native
	@python3 tools/powerlock-check.py
