CHECKS += check-netplay
#| Rollback Netplay's launcher state machine (`src/netplay.c`), on fakes for every process,
#| network and protocol action: Phase 1 core gating (`fceumm`, `snes9x2010`, `snes9x`,
#| `genesis_plus_gx`, `picodrive`, `mednafen_pce_fast`, `mednafen_supergrafx`, `fbneo`),
#| device naming and Hotspot SSID/code/passphrase validation, LAN UDP beacon round-trip and
#| rejection of malformed beacons, LAN Host/Join discovery with self-filtering and expiry,
#| Hotspot Host/Join flow with 4-digit code validation and 10.42.1.x lease gating, Diatom
#| error mapping and radio cleanup, and `src/linknet.c`'s broadcast UDP socket on loopback

check-netplay: build-native/netplay-check
	@./build-native/netplay-check

build-native/netplay-check: tools/netplay-check.c src/netplay.c src/netplay.h \
                            src/linknet.c src/linknet.h src/hotspot.h FORCE
	@mkdir -p build-native
	$(CC) -std=gnu11 -Wall -Wextra -D_GNU_SOURCE -O1 -g \
	      -o $@ tools/netplay-check.c src/netplay.c src/linknet.c
