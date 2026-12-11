CHECKS += check-link
#| the Link Cable's launcher side (`src/link.c`), on fakes for every process, network and protocol
#| action: offered on a shelf with Gambatte (the Game Boys', on mgba too) and only on a device that
#| has it; the handheld's model from its profile and the adapter's last two bytes as its name
#| (`Pixel 2 7F2A`, `Brick 0C11`, a model that cannot be one `ZyperOS`) and the network's
#| (`Retronos-Link-Pixel 2 7F2A`, within WPA2's 32 for the longest model), with no adapter (the
#| cable) the serial's last four digits (`Pixel 2 1C2D`, never 0000), a scan's names read back to
#| hosts, a Pixel 2's and a Brick's (not File Transfer's, a home's, one with no model or its own);
#| the host's code four digits from the kernel's random (the real maker's 20000 draws even), new
#| each time it hosts under the same name, the WPA2 password made from it alone, a typed code read
#| as four digits or refused, and a wrong one joining nothing; an address as Gambatte's twelve
#| digits, and nothing that is not one; the sixteen SETOPT lines for the server and the client (the
#| pause enabled only when the other one's hello or welcome says "pause", the numbered transfers
#| only when it says "numbers") and the one for off; the datagrams read back, tabs flattened, a
#| fifth field of words that an older four-field reader ignores, anything else none; an older peer
#| (no words) linked with the pause and the numbers disabled, one notice in the log, and one that
#| says "pause" alone with the numbers disabled; the core's connection cut once on every lost link, its link left on (the core holds
#| its game) until the stop turns it off; the
#| cable out at either end the link lost at the next tick, never asked over Wi-Fi; the host's network
#| before its socket, nothing to Diatom before a hello, the server's options, the welcome and one
#| notice on it, a beat every half second, a stranger told busy, six seconds with no beat a lost
#| link (said once, the core's link left on); the joiner's scan again while it is looked at, its join
#| with the typed code, no hello before an address, its socket on that address and 56399 (where the
#| host answers), and one every half second until the welcome, a welcome or busy from any address
#| but the host's ignored, then the client's options; once linked, nothing from a third address
#| heard; a bye said as left; each failure (no hotspot, no scan, no join, no answer, busy, Diatom
#| refusing); the game's end quiet; the beat's socket on 10.42.1.1 alone; the stop's bye twice with
#| nothing to Diatom; the USB-C cable (the adapter's Wi-Fi before it, which end gives the power and
#| joins and which is fed and hosts, the other choice refused, no code, no hotspot, the gadget and
#| the beat on the unit's own cable address (another unit's on its own, none refused), its socket
#| tried again until the address comes and the cable failed after ten seconds without it, the
#| joiner's port the host, its lease and the host as the lease's other end (learned at each join,
#| another unit's too, a welcome from anyone else ignored, desk mode's stand-in over it), its wait
#| for the host's Host with no limit and hellos past ten seconds until the cable comes out, the
#| client's address the host's, no hotspot to lose, each failure); and `src/linknet.c`'s socket on
#| the loopback

check-link: build-native/link-check
	@./build-native/link-check

build-native/link-check: tools/link-check.c src/link.c src/link.h src/linknet.c src/linknet.h \
                         src/hotspot.h FORCE
	@mkdir -p build-native
	$(CC) -std=gnu11 -Wall -Wextra -D_GNU_SOURCE -O1 -g \
	      -o $@ tools/link-check.c src/link.c src/linknet.c
