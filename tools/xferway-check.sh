#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# make check-xferway: File Transfer's way in and heading put the address
# first and the name under it or beside the PIN, over the USB cable as over
# Wi-Fi (src/xfer_screen.c, xs_way_set and hare_head; DESIGN.md 11.35).
# Over the cable the name went first until 2026-11-23, and Windows does not
# resolve it there (Discord), while the address works on every computer.
#
# Read off the real launcher's shots (--hare-steps) through the lines it
# says it drew ("fit: drawn: ...", the host build's I18N_PSEUDO): the
# address is drawn before the name. The way in writes the cable's name with
# http://, the heading bare, as Wi-Fi's. With no name the address is alone.
# The cable's address and name are the handheld's own (src/cableid.h), desk
# mode's from its test serial: a Pixel 2 at 10.42.99.45, pixel2-4f2a.local
# (tools/cableid-check.c holds the scheme). Over Wi-Fi the name is
# retronosflip.local, never the own one (src/mdns.h).
# And Flash Drive's key (src/usbport.h, usbport_drive_key): Y "Flash Drive"
# in the legend over the cable where the port offers it (--hare-drive-key),
# under the loading bar, the way in and a stalled step's hint, before B
# "Close"; never without it, and never over Wi-Fi.
# Needs the launcher built, which needs SDL2, and skips cleanly without it.
set -u
CABLE=10.42.99.45
OWN=pixel2-4f2a.local
WIFI=retronosflip.local

BIN=build-native/zyperos
D=build-native/xferway-card

if ! pkg-config --exists sdl2 SDL2_image SDL2_ttf 2>/dev/null; then
	echo "skipped: no SDL2 here to build the launcher with"
	exit 0
fi
if [ ! -x "$BIN" ]; then
	echo "FAIL no $BIN: make native first" >&2
	exit 1
fi
rm -rf "$D"
mkdir -p "$D/root" "$D/Roms" "$D/userdata" "$D/shared" || exit 1
cp config/systems.cfg "$D/root/systems.cfg" || exit 1

drawn() {
	ZYPEROS_HEADLESS=1 SDL_VIDEODRIVER=dummy SDL_RENDER_DRIVER=software \
	ZYPEROS_ROOT="$D/root" ZYPEROS_CARD="$D" ZYPEROS_ROMS="$D/Roms" \
	ZYPEROS_USERDATA="$D/userdata" ZYPEROS_SHARED="$D/shared" ZYPEROS_WEB="$D" \
	ZYPEROS_FONT=res/fonts/menu.ttf "$BIN" --device pixel2 --shot "$D/shot.png" --hare-steps "$@" 2>&1 |
		sed -n 's/^fit: drawn: //p'
}

fails=0
# want WAY STATE [noname] -- ADDRESS SECOND: ADDRESS is drawn, then SECOND
# right after it (empty: nothing of the name drawn at all)
want() {
	what=$1
	addr=$2
	second=$3
	shift 3
	lines=$(drawn "$@")
	a=$(printf '%s\n' "$lines" | grep -n -F -x "$addr" | head -n 1 | cut -d: -f1)
	if [ -z "$a" ]; then
		echo "  FAIL $what: \"$addr\" never drawn"
		fails=$((fails + 1))
		return
	fi
	if [ -n "$second" ]; then
		got=$(printf '%s\n' "$lines" | sed -n "$((a + 1))p")
		if [ "$got" != "$second" ]; then
			echo "  FAIL $what: after \"$addr\" came \"$got\", not \"$second\""
			fails=$((fails + 1))
			return
		fi
	elif printf '%s\n' "$lines" | grep -q -F "$NAME"; then
		echo "  FAIL $what: the name drawn with no name to show"
		fails=$((fails + 1))
		return
	fi
	if [ "$NAME" != "$OWN" ] && printf '%s\n' "$lines" | grep -q -F "$OWN"; then
		echo "  FAIL $what: the own name drawn off the cable"
		fails=$((fails + 1))
		return
	fi
	n=$(printf '%s\n' "$lines" | grep -n -F "$NAME" | head -n 1 | cut -d: -f1)
	if [ -n "$n" ] && [ "$n" -lt "$a" ]; then
		echo "  FAIL $what: the name drawn before the address"
		fails=$((fails + 1))
		return
	fi
	echo "  ok   $what"
}

echo "the way in"
NAME=$OWN
want "USB: its own address, then http://$OWN" "$CABLE" "http://$OWN" usb browser
want "USB, a browser with the page: the same" "$CABLE" "http://$OWN" usb pin
want "USB with no name: the address alone" "$CABLE" "" usb browser noname
NAME=$WIFI
want "Wi-Fi: the address, then $WIFI, never the own name" "192.168.1.42" "$WIFI" wifi browser
echo "the heading, while a step stalls"
NAME=$OWN
want "USB: the address over the PIN and the own name" "$CABLE" "PIN 4071 · $OWN" usb noaddress
NAME=$WIFI
want "Wi-Fi: the same, with $WIFI" "192.168.1.42" "PIN 4071 · $WIFI" wifi noaddress

# key WHAT 1|0 WAY STATE [options]: "Flash Drive" drawn (1) and before
# "Close", or not drawn at all (0)
key() {
	what=$1
	want=$2
	shift 2
	lines=$(drawn "$@")
	f=$(printf '%s\n' "$lines" | grep -n -F -x "Flash Drive" | head -n 1 | cut -d: -f1)
	c=$(printf '%s\n' "$lines" | grep -n -F -x "Close" | head -n 1 | cut -d: -f1)
	if [ -z "$c" ]; then
		echo "  FAIL $what: no \"Close\" in the legend"
		fails=$((fails + 1))
	elif [ "$want" = 1 ] && { [ -z "$f" ] || [ "$f" -gt "$c" ]; }; then
		echo "  FAIL $what: \"Flash Drive\" not drawn before \"Close\""
		fails=$((fails + 1))
	elif [ "$want" = 0 ] && [ -n "$f" ]; then
		echo "  FAIL $what: \"Flash Drive\" drawn"
		fails=$((fails + 1))
	else
		echo "  ok   $what"
	fi
}

echo "Flash Drive's key"
key "USB, the loading bar: Y Flash Drive, then B Close" 1 usb taking --hare-drive-key
key "USB, the way in: the same" 1 usb browser --hare-drive-key
key "USB, a stalled step's hint: the same" 1 usb noaddress --hare-drive-key
key "USB on a port that does not offer it: B Close alone" 0 usb browser
key "Wi-Fi: never" 0 wifi browser --hare-drive-key

rm -rf "$D"
[ "$fails" = 0 ] && echo "ok: the address first and the name second, over the cable as over Wi-Fi; Flash Drive's key only where offered" && exit 0
exit 1
