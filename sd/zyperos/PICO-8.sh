#!/bin/sh
# Your PICO-8: the PICO-8 shelf's first player, Lexaloffle's own PICO-8, the
# player's copy (config/systems.cfg's PICO-8 row and its brings line,
# src/pico8.h). launch.sh's run_port starts this with the cart as its
# argument, or with Splore's entry (Splore.splore), for Splore. POSIX sh, so
# a handheld whose image has no bash runs it too.
#
# ZyperOS never ships, downloads or keeps PICO-8: it is Lexaloffle's to sell.
# The player brings the PICO-8 for Raspberry Pi zip they bought. ZyperOS
# Installer copies its pico8_64 (the 64-bit ARM program) and pico8.dat (its
# data, which it looks for beside itself) into Bios/PICO-8, or the player
# copies them, or the zip, there by hand (the launcher takes the files out of
# a zip there: src/pico8.c).
#
# Where it keeps things, with -home: its settings (config.txt, which it writes
# on its way out), Splore's carts (bbs/), favourites and its log, in
# Saves/PICO-8. A cart's own saves (cartdata) are one set for both players
# (my pick, 2026-11-19): fake08's Saves/cdata, bound over its cdata/ for
# the run (launch.sh's port_unmount takes the bind off after). Its root, where
# its own file list looks, is the PICO-8 shelf's folder.
#
# The picture: the shelf's Display row, as launch.sh hands it over in
# ZYPEROS_DISPLAY (src/launch_screen.c), or the in-game menu's Display row,
# which starts this again with the new one (launch.sh's port_quit). Each mode
# is where Diatom puts a 128 x 128 picture in it, so the row means over your
# PICO-8 what it means over fake08 (src/p8draw.h has the table): PICO-8's own
# -draw_rect, the screen's place and size in its window, for every mode, and
# -pixel_perfect 1, unfiltered, where the size is a whole multiple of 128.
# SDL draws it with the GLES 2 renderer and turns it onto the Pixel 2's
# turned panel (launch.sh's SDL_RENDER_DRIVER and SDL_KMSDRM_ROTATION).
#
# Leaving it: MENU is ZyperOS's in-game menu over it (portkeys), X there
# Quit; MENU+START held a second goes home even when it hangs (zyhome); START
# is PICO-8's own pause menu. Quit and POWER send TERM, which SDL turns into
# a quit, so PICO-8 saves its settings as it ends: hence exec, below.
#
# MP4 plays on over it, as over a Diatom game, and SELECT in that menu opens
# it (DESIGN.md 11.55): launch.sh leaves MP4's daemon running for this
# script alone and starts its follower beside it (src/mp4hand.h). PICO-8's
# sound goes to its ALSA default, through the equalizer's plugin into the
# same dmix MP4 plays into (sd/zyperos/eq-port.sh), so the two mix.
CARD=/mnt/SDCARD
P8="$CARD/Bios/PICO-8"
HOME_DIR="$CARD/Saves/PICO-8"
CDATA="$CARD/Saves/cdata"

if [ ! -f "$P8/pico8_64" ] || [ ! -f "$P8/pico8.dat" ]; then
	echo "pico8: Bios/PICO-8 needs pico8_64 and pico8.dat from the PICO-8 for Raspberry Pi zip"
	exit 1
fi
# A copy by hand onto a card whose file system keeps no permissions can come
# without the program's: put back where it can be
[ -x "$P8/pico8_64" ] || chmod +x "$P8/pico8_64" 2> /dev/null

mkdir -p "$HOME_DIR/cdata" "$HOME_DIR/desktop" "$CDATA"
# One set of cart saves with fake08's: Saves/cdata seen as PICO-8's own
if ! grep -q " $HOME_DIR/cdata " /proc/mounts 2> /dev/null; then
	mount --bind "$CDATA" "$HOME_DIR/cdata" ||
		echo "pico8: could not bind Saves/cdata; its cart saves stay in Saves/PICO-8/cdata"
fi

VERSION=
[ -f "$P8/version.txt" ] && read -r VERSION < "$P8/version.txt"

# The cart's folder is PICO-8's root; Splore's, the shelf's
case $1 in
*.splore) ROOT=${1%/*}; RUN=-splore; echo "pico8: PICO-8 ${VERSION:-(no version.txt)}, Splore" ;;
"")       ROOT="$CARD/Roms/PICO-8"; RUN=; echo "pico8: PICO-8 ${VERSION:-(no version.txt)}, its own start" ;;
*)        ROOT=${1%/*}; RUN=-run; echo "pico8: PICO-8 ${VERSION:-(no version.txt)}, $1" ;;
esac
[ -d "$ROOT" ] || ROOT="$CARD/Roms/PICO-8"

# 1 while pico8_64 takes a -draw_rect that starts above or left of the
# panel: Sharp Pixels Zoomed and Fill Edges Cut do (y -80 on the Pixel 2).
# 0.2.7 hands the x and y to SDL as they are on its GPU path, by a reading of
# the program, but no device has shown it. If one shows PICO-8 refusing it,
# 0 turns those two into the nearest mode on the panel, Zoomed into Sharp
# Pixels and Edges Cut into Original Shape: src/p8draw.h's P8_NEG_OK goes with
# it, and make check-pico8 holds the two the same.
NEG_OK=1

# The window PICO-8 gets: the panel, landscape, as SDL turns a portrait panel
# (launch.sh). As the handheld's device.sh says it (ZYPEROS_PANEL, the
# Brick's and the Smart Pro's: a framebuffer is no DRM display; the Smart
# Pro's kernel turns its 1280 x 720 onto the panel), else the first mode of
# the DRM display, else 640 x 480
W=640 H=480
case ${ZYPEROS_PANEL:-} in
[0-9]*x[0-9]*) W=${ZYPEROS_PANEL%%x*} H=${ZYPEROS_PANEL#*x} ;;
*)
	for m in /sys/class/drm/card*-*/modes; do
		read -r m < "$m" 2> /dev/null || continue
		case $m in
		[0-9]*x[0-9]*) W=${m%%x*} H=${m#*x} H=${H%%[!0-9]*}; break ;;
		esac
	done ;;
esac
[ "$H" -gt "$W" ] && { m=$W; W=$H; H=$m; }

# The mode drawn, and its size: Diatom's arithmetic for a square 128-pixel
# picture (src/dmodefit.c). None, or a word it does not know, is Original
# Shape, the 480 x 480 it drew before its Display modes came: the launcher
# hands that for a shelf whose Display was never set (src/main.c's
# dmode_default), and only a pick of Full Screen stretches it
MODE=${ZYPEROS_DISPLAY:-aspect}
if [ "$NEG_OK" = 0 ]; then
	case $MODE in overscale) MODE=integer ;; fill) MODE=aspect ;; esac
fi
SMALL=$H BIG=$W
[ "$W" -lt "$H" ] && { SMALL=$W; BIG=$H; }
case $MODE in
native)
	DW=128 DH=128 ;;
integer|integer-vertical)
	F=$((SMALL / 128)); [ "$F" -lt 1 ] && F=1
	DW=$((128 * F)) DH=$DW ;;
overscale)
	F=$(((BIG + 127) / 128)); [ "$F" -lt 1 ] && F=1
	DW=$((128 * F)) DH=$DW ;;
aspect|square)
	DW=$SMALL DH=$SMALL ;;
fill)
	DW=$BIG DH=$BIG ;;
stretch)
	DW=$W DH=$H ;;
*)
	MODE=aspect DW=$SMALL DH=$SMALL ;;
esac
DRAW_RECT=$(((W - DW) / 2)),$(((H - DH) / 2)),$DW,$DH
if [ $((DW % 128)) = 0 ] && [ $((DH % 128)) = 0 ]; then PIXEL_PERFECT=1; else PIXEL_PERFECT=0; fi
echo "pico8: Display ${ZYPEROS_DISPLAY:-(none)}, drawn $MODE at $DRAW_RECT on ${W}x${H}"
# SDL's video driver named, always: with -pixel_perfect 0, pico8_64 (0.2.7)
# sets SDL_VIDEODRIVER to "rpi", the Raspberry Pi's, when nothing has set it
# (its codo_init, setenv without overwrite), and SDL has no such driver here.
# The Pixel 2's SDL is KMS/DRM's; a device.sh that names its own (the Brick's
# pvrfb) keeps it
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}"
# O at the bottom and X beside it, as fake08 lays PICO-8 out (src/controls.c)
# and the Controls pages say. PICO-8 takes SDL's "a" as O, and SDL's own
# mapping of the joypad (the Pixel 2's log.txt) has "a" on BTN_SOUTH, which
# the pad sends from the A cap, on the right: so O was the A cap and X the B
# cap (device test, 2026-11-19). The same mapping with the two swapped, for
# this pad's id, which SDL reads before any mapping of PICO-8's own. The pad
# is the handheld's, as its device.sh exports it: ZYPEROS_SDL_PAD, its GUID
# and name as SDL knows them, ZYPEROS_SDL_PAD_CRC, the name's checksum, and
# ZYPEROS_SDL_PAD_DPAD, SDL's number for the d-pad's up, the four in a row
# (the Brick's pad has MENU and two front keys before them), and
# ZYPEROS_SDL_PAD_A, SDL's number for the A cap: 0 unset, as on the Pixel 2
# and the Brick, whose A cap sends BTN_SOUTH; 1 on the R36S, whose A cap
# sends BTN_EAST and its B cap BTN_SOUTH, so O is b0 there, still the B cap.
# Without them, no line for the joypad: SDL's own mapping, O and X as it
# lays them.
#
# And the player's buttons over that (DESIGN.md 11.45, src/p8pad.h): the
# launcher turns the PICO-8 shelf's remap rows for this cart into the same
# line, each button on what it gives, and leaves it in /tmp as it hands over
# (or again when the in-game menu changed a button, for PICO-8's next
# start). Two lines: the joypad's, and the pad portkeys gives PICO-8 while
# it holds the joypad for the player's hotkeys (tools/pkvpad.h), whose
# buttons SDL numbers as the joypad's. Only a line for one of these pads, of
# the characters a mapping has, is taken; with none, the lines of nothing
# changed
JOY=${ZYPEROS_SDL_PAD:-}
VPAD="06000000595a00000900000001000000,ZyperOS pad for PICO-8,"
case ${ZYPEROS_SDL_PAD_A:-0} in 1) PAD_A=1 ;; *) PAD_A=0 ;; esac
# The body for a pad whose d-pad starts at SDL's button $1, its A cap SDL's
# button PAD_A: O (SDL's a) on the B cap, X (b) on the A cap
body() {
	echo "a:b$((1 - PAD_A)),b:b$PAD_A,x:b2,y:b3,back:b8,start:b9,leftshoulder:b4,rightshoulder:b5,dpup:b$1,dpdown:b$(($1 + 1)),dpleft:b$(($1 + 2)),dpright:b$(($1 + 3)),lefttrigger:b6,righttrigger:b7,"
}
PAD=
case ${ZYPEROS_SDL_PAD_DPAD:-} in
'' | *[!0-9]*) JOY= ;;
*)
	if [ -n "$JOY" ]; then
		if [ -n "${ZYPEROS_SDL_PAD_BODY:-}" ]; then
			PAD="${JOY}${ZYPEROS_SDL_PAD_BODY}crc:${ZYPEROS_SDL_PAD_CRC:-0000},platform:Linux,"
		else
			PAD="${JOY}$(body "$ZYPEROS_SDL_PAD_DPAD")crc:${ZYPEROS_SDL_PAD_CRC:-0000},platform:Linux,"
		fi
	fi ;;
esac
[ -n "$JOY" ] || echo "pico8: no pad named (ZYPEROS_SDL_PAD); SDL's own mapping of the joypad"
# portkeys's pad numbers its buttons as the Pixel 2's joypad does
# (tools/pkvpad.c). With no pad named, no line is taken for one: "/" starts
# no line a mapping has (BAD, below)
VPADLINE="${VPAD}$(body 10)platform:Linux,"
PADFILE=${ZYPEROS_FLAG_DIR:-/tmp}/zyperos-pico8-pad
BAD='*[!A-Za-z0-9:,_.+~ -]*'
if [ -f "$PADFILE" ]; then
	while IFS= read -r LINE || [ -n "$LINE" ]; do
		case $LINE in
		"") ;;
		$BAD) echo "pico8: $PADFILE has a line that is no mapping; the buttons as they ship for it" ;;
		"$VPAD"*) VPADLINE=$LINE ;;
		"${JOY:-/}"*) PAD=$LINE; echo "pico8: the player's buttons: ${LINE#"$JOY"}" ;;
		*) echo "pico8: $PADFILE has a line for another pad; the buttons as they ship for it" ;;
		esac
	done < "$PADFILE"
fi
if [ -n "$PAD" ]; then
	export SDL_GAMECONTROLLERCONFIG="$PAD
$VPADLINE"
else
	export SDL_GAMECONTROLLERCONFIG="$VPADLINE"
fi
# PICO-8's first two controllers as one player 1 (its merge_joysticks, a
# setting of config.txt with no flag): the joypad, and portkeys's pad when
# there is one, which PICO-8 may count first or second. Silent while
# portkeys holds the joypad, the joypad takes over from its pad if portkeys
# ends, so the player has a pad either way. With the one joypad it changes
# nothing. Every other line of config.txt as PICO-8 left it
CFG="$HOME_DIR/config.txt"
{ grep -v '^merge_joysticks ' "$CFG" 2> /dev/null; echo "merge_joysticks 2"; } > "$CFG.tmp" &&
	mv -f "$CFG.tmp" "$CFG"
# Splore's downloads: pico8_64 runs `wget` for every list and cart, and the
# system's wget (busybox's) has no HTTPS, which every cart is. Ours, in bin/
# beside this script, hands them to curl (PICO-8-wget.sh says how), so it
# goes first on PICO-8's PATH
case $0 in */*) HERE=$(cd "${0%/*}" 2> /dev/null && pwd) ;; *) HERE=$(pwd) ;; esac
if [ -n "$HERE" ] && [ -x "$HERE/bin/wget" ]; then
	export PATH="$HERE/bin:$PATH"
else
	echo "pico8: no bin/wget beside this script; Splore downloads with the system's wget, which has no HTTPS"
fi
# The shelf's Shader and Border (src/p8fx.h): ZyperOS's library beside this
# script, loaded before the system's SDL in PICO-8's process, draws its
# screen through the shader with the border round it, as the launcher and
# the in-game menu write them in /tmp/zyperos-pico8fx. Wherever it cannot
# (no file, no OpenGL ES 3, anything it does not know), PICO-8 draws as it
# always did, and a library that will not load is passed over by the loader.
# The programs PICO-8 runs (Splore's wget) load it too and never call it: it
# does anything only inside SDL's calls
if [ -n "$HERE" ] && [ -f "$HERE/p8fx.so" ]; then
	export LD_PRELOAD="$HERE/p8fx.so${LD_PRELOAD:+ $LD_PRELOAD}"
else
	echo "pico8: no p8fx.so beside this script; no Shader or Border over PICO-8"
fi

cd "$HOME_DIR" || exit 1
if [ "$RUN" = -run ]; then
	exec "$P8/pico8_64" -home "$HOME_DIR" -root_path "$ROOT" -desktop "$HOME_DIR/desktop" \
		-windowed 0 -pixel_perfect "$PIXEL_PERFECT" -draw_rect "$DRAW_RECT" -run "$1"
elif [ -n "$RUN" ]; then
	exec "$P8/pico8_64" -home "$HOME_DIR" -root_path "$ROOT" -desktop "$HOME_DIR/desktop" \
		-windowed 0 -pixel_perfect "$PIXEL_PERFECT" -draw_rect "$DRAW_RECT" -splore
else
	exec "$P8/pico8_64" -home "$HOME_DIR" -root_path "$ROOT" -desktop "$HOME_DIR/desktop" \
		-windowed 0 -pixel_perfect "$PIXEL_PERFECT" -draw_rect "$DRAW_RECT"
fi
