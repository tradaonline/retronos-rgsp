#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# make check-portlibs: the libraries PortMaster's ports and their runtimes
# load from the system (plastron's buildroot/board/zyperos/ports-libs.txt),
# and the commands their scripts run from it (ports-cmds.txt beside it), are
# asked for in the image of every device whose ZyperOS runs ports.
#
# A library a port loads from the system and the image lacks stops the port
# at its start: every Westonpack port (PortMaster's Weston and Xwayland
# runtime, weston_pkg_0.2) did, "wp_weston: error while loading shared
# libraries: libevdev.so.2", on 1.1.0-rc.6, and libudev.so.1 on 1.1.0. A
# command missing stops a port where its script runs it: the GameMaker ports
# did at "zip -r -0 game.port ./assets/" on 1.1.0. So, for each device with
# HAS_PORTS=1 in its sd/<device>/device.sh (the Pixel 2, the R36S, the Brick
# and the Smart Pro), each line's option is set in the device's Buildroot
# config (its defconfig with the fragments plastron's scripts/build.sh merges
# over it, in its flavor's order: board/zyperos/zyperos.config on the Pixel 2
# and the R36S, board/zyperos/ports.config on all four, and the R36S's own
# board/r36s/r36s.config last), and
# each line's package is in the device's package list
# (board/<board>/third-party-packages.md, which plastron's make release holds
# to the build's own manifest). The board's own list of libraries goes with
# the shared one where it has one (board/px2/ports-libs.txt, the Pixel 2's
# GPU libraries). A line whose
# option is "-" is a library another package brings in; its package must
# still be listed. The same for each command. A busybox applet's option is
# BusyBox's own (CONFIG_PGREP), which no Buildroot config holds: it must be
# set in the BusyBox fragments the device's defconfig lists, the last word on
# it in their order "=y", as BusyBox's merge reads them. Buildroot's own
# BusyBox config is not here, so an applet counts only when a fragment asks
# for it: the Brick's image had no pgrep and pkill on 1.1.1-rc.7 (PortMaster
# stopped at its start, "No such file or directory: 'pgrep'"), because the
# Pixel 2's fragment asked for them and the Brick's did not. The Smart Pro's
# defconfig is the Brick's (make check-smartpro-board), and is held the same
# way.
#
# Then plastron's scripts/ports-libs.sh, which scripts/release.sh runs over
# the built image, over roots made here: every library there (files, and
# relative links as Buildroot makes them, in /usr/lib or /lib) passes; one
# missing, or a link to nothing, fails and names it; an empty list or no
# folder is an error, not a pass. The same for the commands: executables in
# /usr/bin, /bin, /usr/sbin or /sbin, files or relative links. No image is
# built: plastron's release checks the real one. GNU grep's options are asked
# for the same way (ports-cmds.txt's grep, BR2_PACKAGE_GREP): BusyBox's grep,
# which a link to busybox is, does not count for a command whose package is
# not busybox, and the ports' scripts need --line-buffered and -P.
set -u

P=plastron/buildroot
LIST=$P/board/zyperos/ports-libs.txt
CMDS=$P/board/zyperos/ports-cmds.txt
LIBS=plastron/scripts/ports-libs.sh
D=build-native/portlibs-check
fails=0
fail() { echo "  FAIL $*"; fails=$((fails + 1)); }
ok() { echo "  ok   $*"; }

[ -f "$LIST" ] || { echo "FAIL no $LIST"; exit 1; }
[ -f "$CMDS" ] || { echo "FAIL no $CMDS"; exit 1; }

# The list itself: four fields or more, a soname, an option or "-", once each
lines=$(grep -v '^[[:space:]]*#' "$LIST" | grep -c '[^[:space:]]')
[ "$lines" -gt 0 ] || fail "$LIST lists no library"
mkdir -p build-native
grep -v '^[[:space:]]*#' "$LIST" | while read -r so pkg opt who; do
	[ -n "$so" ] || continue
	case $so in lib*.so | lib*.so.*) ;; *) echo "  FAIL '$so' in $LIST is no soname" ;; esac
	case $opt in - | BR2_PACKAGE_*) ;; *) echo "  FAIL $so: '$opt' is neither an option nor -" ;; esac
	[ -n "$who" ] || echo "  FAIL $so: no word of what loads it"
done > "$D.list"
if [ -s "$D.list" ]; then
	cat "$D.list"
	fails=$((fails + $(wc -l < "$D.list")))
fi
twice=$(grep -v '^[[:space:]]*#' "$LIST" | awk 'NF { print $1 }' | sort | uniq -d)
[ -z "$twice" ] || fail "listed twice in $LIST: $twice"

# The commands' list: a bare name, an option or "-", once each
cmds=$(grep -v '^[[:space:]]*#' "$CMDS" | grep -c '[^[:space:]]')
[ "$cmds" -gt 0 ] || fail "$CMDS lists no command"
grep -v '^[[:space:]]*#' "$CMDS" | while read -r cmd pkg opt who; do
	[ -n "$cmd" ] || continue
	case $cmd in */* | lib*.so*) echo "  FAIL '$cmd' in $CMDS is no command name" ;; esac
	case $opt in - | BR2_PACKAGE_*) ;;
	CONFIG_*) [ "$pkg" = busybox ] || echo "  FAIL $cmd: '$opt' is BusyBox's option, and its package is $pkg" ;;
	*) echo "  FAIL $cmd: '$opt' is neither an option nor -" ;;
	esac
	[ -n "$who" ] || echo "  FAIL $cmd: no word of what runs it"
done > "$D.cmds"
if [ -s "$D.cmds" ]; then
	cat "$D.cmds"
	fails=$((fails + $(wc -l < "$D.cmds")))
fi
twice=$(grep -v '^[[:space:]]*#' "$CMDS" | awk 'NF { print $1 }' | sort | uniq -d)
[ -z "$twice" ] || fail "listed twice in $CMDS: $twice"

# The BusyBox fragments CONFIGS list (the last word on
# BR2_PACKAGE_BUSYBOX_CONFIG_FRAGMENT_FILES), as paths here, one a line
bbfragments() {
	cat "$@" | grep '^BR2_PACKAGE_BUSYBOX_CONFIG_FRAGMENT_FILES=' | tail -n 1 |
		sed -e 's/^[^=]*="//' -e 's/"$//' -e "s#\$(BR2_EXTERNAL_PX2_PATH)#$P#g" | tr ' ' '\n' | grep -v '^$'
}

# applets NAME CONFIGS...: each busybox applet's option in $CMDS is "=y" as
# the last word on it in the fragments CONFIGS list, in their order
applets() {
	name=$1
	shift
	frags=$(bbfragments "$@")
	[ -n "$frags" ] || { echo "  FAIL $name: no BusyBox fragment in$*"; return; }
	for f in $frags; do [ -f "$f" ] || { echo "  FAIL $name: no $f"; return; }; done
	fl=$(printf '%s\n' "$frags" | tr '\n' ' ' | sed 's/ $//')
	grep -v '^[[:space:]]*#' "$CMDS" | while read -r cmd pkg opt who; do
		case $opt in CONFIG_*) ;; *) continue ;; esac
		# shellcheck disable=SC2086
		last=$(cat $frags | grep -E "^($opt=|# $opt is not set)" | tail -n 1)
		[ "$last" = "$opt=y" ] ||
			echo "  FAIL $name: $cmd needs $opt=y in its BusyBox fragments ($fl): $who"
	done
}

# device NAME CONFIGS... -- PACKAGES [BOARD_LIBS]: each line's option set,
# its package listed, the board's own libraries' lines with the rest
device() {
	name=$1
	shift
	configs=
	while [ "$1" != -- ]; do configs="$configs $1"; shift; done
	shift
	pkgs=$1
	board=${2:-}
	if ! grep -qx 'HAS_PORTS=1' "sd/$name/device.sh" &&
		! grep -q '^HAS_PORTS=1[[:space:]]' "sd/$name/device.sh"; then
		ok "$name runs no ports (sd/$name/device.sh), so its image is not held to the list"
		return
	fi
	for c in $configs; do [ -f "$c" ] || { fail "$name: no $c"; return; }; done
	[ -f "$pkgs" ] || { fail "$name: no $pkgs"; return; }
	[ -z "$board" ] || [ -f "$board" ] || { fail "$name: no $board"; return; }
	before=$fails
	all=$lines
	[ -n "$board" ] && all=$((lines + $(grep -v '^[[:space:]]*#' "$board" | grep -c '[^[:space:]]')))
	cat "$LIST" ${board:+"$board"} "$CMDS" | while read -r so pkg opt who; do
		case $so in '' | '#'*) continue ;; esac
		case $opt in CONFIG_*) opt=- ;; esac # BusyBox's, below
		if [ "$opt" != - ]; then
			# The last word on it wins, as in the merge: each fragment's
			# over the defconfig's, in build.sh's order
			# shellcheck disable=SC2086
			last=$(cat $configs | grep -E "^($opt=|# $opt is not set)" | tail -n 1)
			[ "$last" = "$opt=y" ] ||
				echo "  FAIL $name: $so needs $opt=y in$configs ($who)"
		fi
		grep -q "^| $pkg |" "$pkgs" ||
			echo "  FAIL $name: $so's package $pkg is not in $pkgs"
	done > "$D.dev"
	# shellcheck disable=SC2086
	applets "$name" $configs >> "$D.dev"
	if [ -s "$D.dev" ]; then
		cat "$D.dev"
		fails=$((fails + $(wc -l < "$D.dev")))
	fi
	[ "$fails" -eq "$before" ] &&
		ok "$name: every library the ports load ($all) and command they run ($cmds) is asked for, and its package listed"
}

# A board's own list, as the shared one: a soname, an option or "-", once each
# and none the shared list has too
for b in $P/board/*/ports-libs.txt; do
	[ "$b" = "$LIST" ] && continue
	grep -v '^[[:space:]]*#' "$b" | while read -r so pkg opt who; do
		[ -n "$so" ] || continue
		case $so in lib*.so | lib*.so.*) ;; *) echo "  FAIL '$so' in $b is no soname" ;; esac
		case $opt in - | BR2_PACKAGE_*) ;; *) echo "  FAIL $so: '$opt' is neither an option nor -" ;; esac
		[ -n "$who" ] || echo "  FAIL $so: no word of what loads it"
		grep -q "^$so " "$LIST" && echo "  FAIL $so is in both $LIST and $b"
	done > "$D.board"
	if [ -s "$D.board" ]; then
		cat "$D.board"
		fails=$((fails + $(wc -l < "$D.board")))
	fi
done

echo "the image of each device that runs ports asks for every library they load and command they run"
device pixel2 "$P/configs/px2_defconfig" "$P/board/zyperos/zyperos.config" "$P/board/zyperos/ports.config" -- \
	"$P/board/px2/third-party-packages.md" "$P/board/px2/ports-libs.txt"
# The R36S's system is the Pixel 2's with its own last fragment; its release
# reads no board list of its own (it has no board/r36s/ports-libs.txt)
device r36s "$P/configs/r36s_defconfig" "$P/board/zyperos/zyperos.config" "$P/board/zyperos/ports.config" \
	"$P/board/r36s/r36s.config" -- "$P/board/r36s/third-party-packages.md"
device brick "$P/configs/brick_defconfig" "$P/board/zyperos/ports.config" -- "$P/board/brick/third-party-packages.md"
device smartpro "$P/configs/smartpro_defconfig" "$P/board/zyperos/ports.config" -- \
	"$P/board/smartpro/third-party-packages.md"

# The fragments as 1.1.1-rc.7 had them: the Brick's alone, with no pgrep or
# pkill, fails on those two and names them; the Pixel 2's had both
mkdir -p "$D.rc7"
grep -v '^BR2_PACKAGE_BUSYBOX_CONFIG_FRAGMENT_FILES=' "$P/configs/brick_defconfig" > "$D.rc7/brick_defconfig"
# shellcheck disable=SC2016 # Buildroot's own $(...), written as it is
echo 'BR2_PACKAGE_BUSYBOX_CONFIG_FRAGMENT_FILES="$(BR2_EXTERNAL_PX2_PATH)/board/brick/busybox.fragment"' >> "$D.rc7/brick_defconfig"
out=$(applets brick "$D.rc7/brick_defconfig")
if printf '%s\n' "$out" | grep -q 'pgrep needs CONFIG_PGREP=y' &&
	printf '%s\n' "$out" | grep -q 'pkill needs CONFIG_PKILL=y'; then
	ok "the Brick's fragments as on 1.1.1-rc.7 (no ports-busybox.fragment): fails on pgrep and pkill"
else
	fail "the Brick's fragments as on 1.1.1-rc.7 did not fail on pgrep and pkill: $out"
fi
# A board's fragment after the ports' one, turning pgrep off: fails
printf '# CONFIG_PGREP is not set\n' > "$D.rc7/off.fragment"
sed 's#^\(BR2_PACKAGE_BUSYBOX_CONFIG_FRAGMENT_FILES=".*\)"$#\1 '"$D.rc7/off.fragment"'"#' \
	"$P/configs/brick_defconfig" > "$D.rc7/off_defconfig"
out=$(applets brick "$D.rc7/off_defconfig")
if printf '%s\n' "$out" | grep -q 'pgrep needs CONFIG_PGREP=y' &&
	[ "$(printf '%s\n' "$out" | grep -c FAIL)" -eq 1 ]; then
	ok "a fragment after the ports' one turning pgrep off: fails on pgrep alone"
else
	fail "a fragment turning pgrep off after the ports' one: $out"
fi
rm -rf "$D.rc7" "$D.sp"

echo "plastron's scripts/ports-libs.sh over made-up roots"
rm -rf "$D"
mkdir -p "$D/full/usr/lib" "$D/full/lib" || exit 1
# Each one a file, and every other one a relative link to a file, as
# Buildroot installs them; the util-linux one in /lib, as the image has it
i=0
grep -v '^[[:space:]]*#' "$LIST" | awk 'NF { print $1, $2 }' > "$D/names"
while read -r so pkg; do
	i=$((i + 1))
	dir=$D/full/usr/lib
	[ "$pkg" = util-linux ] && dir=$D/full/lib
	if [ $((i % 2)) -eq 0 ]; then
		: > "$dir/$so.real"
		ln -s "$so.real" "$dir/$so"
	else
		: > "$dir/$so"
	fi
done < "$D/names"
# The commands, the same way: in each of the four folders in turn, and every
# BusyBox applet a relative link to busybox, as Buildroot installs them
mkdir -p "$D/full/usr/bin" "$D/full/bin" "$D/full/usr/sbin" "$D/full/sbin"
printf '#!/bin/sh\n' > "$D/full/bin/busybox"
chmod 755 "$D/full/bin/busybox"
grep -v '^[[:space:]]*#' "$CMDS" | awk 'NF { print $1 }' > "$D/cmdnames"
grep -v '^[[:space:]]*#' "$CMDS" | awk 'NF { print $1, $2 }' > "$D/cmdpkgs"
i=0
while read -r cmd cpkg; do
	i=$((i + 1))
	case $((i % 4)) in
	0) dir=usr/bin up=../../bin ;;
	1) dir=bin up=. ;;
	2) dir=usr/sbin up=../../bin ;;
	*) dir=sbin up=../bin ;;
	esac
	# a BusyBox applet is a link to busybox; any other package's command a file
	if [ "$cpkg" = busybox ] && [ $((i % 2)) -eq 0 ]; then
		ln -s "$up/busybox" "$D/full/$dir/$cmd"
	else
		printf '#!/bin/sh\n' > "$D/full/$dir/$cmd"
		chmod 755 "$D/full/$dir/$cmd"
	fi
done < "$D/cmdpkgs"
# Where a made-up root keeps CMD (one folder only)
cmdpath() {
	for d in usr/bin bin usr/sbin sbin; do
		[ -e "$1/$d/$2" ] || [ -L "$1/$d/$2" ] && { echo "$1/$d/$2"; return; }
	done
}
if out=$(sh "$LIBS" "$D/full" 2>&1); then
	ok "all there: passes ($out)"
else
	fail "all there, and it failed: $out"
fi

first=$(awk 'NR == 1 { print $1 }' "$D/names")
last=$(awk 'END { print $1 }' "$D/names")
cp -R "$D/full" "$D/one-gone"
rm -f "$D/one-gone/usr/lib/$first" "$D/one-gone/lib/$first"
out=$(sh "$LIBS" "$D/one-gone" 2>&1)
s=$?
if [ "$s" -eq 1 ] && printf '%s\n' "$out" | grep -q "$first is not in the image"; then
	ok "$first gone: fails and names it"
else
	fail "$first gone: exit $s, $out"
fi

cp -R "$D/full" "$D/dangling"
for d in usr/lib lib; do
	if [ -e "$D/dangling/$d/$last" ]; then
		rm -f "$D/dangling/$d/$last" "$D/dangling/$d/$last.real"
		ln -s "$last.gone" "$D/dangling/$d/$last"
	fi
done
out=$(sh "$LIBS" "$D/dangling" 2>&1)
s=$?
if [ "$s" -eq 1 ] && printf '%s\n' "$out" | grep -q "$last is not in the image"; then
	ok "$last a link to nothing: fails and names it"
else
	fail "$last a link to nothing: exit $s, $out"
fi

# A command gone, one that is a link to nothing (busybox gone under an
# applet), and one that is there but no program (not executable)
cfirst=$(awk 'NR == 1 { print $1 }' "$D/cmdnames")
clink=$(awk '$2 == "busybox" && NR % 2 == 0 { print $1; exit }' "$D/cmdpkgs")
clast=$(awk 'END { print $1 }' "$D/cmdnames")
cp -R "$D/full" "$D/cmd-gone"
rm -f "$(cmdpath "$D/cmd-gone" "$cfirst")"
out=$(sh "$LIBS" "$D/cmd-gone" 2>&1)
s=$?
if [ "$s" -eq 1 ] && printf '%s\n' "$out" | grep -q "the command $cfirst is not in the image" &&
	[ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 1 ]; then
	ok "the command $cfirst gone: fails and names it"
else
	fail "the command $cfirst gone: exit $s, $out"
fi
cp -R "$D/full" "$D/cmd-dangling"
rm -f "$D/cmd-dangling/bin/busybox"
out=$(sh "$LIBS" "$D/cmd-dangling" 2>&1)
s=$?
if [ -L "$(cmdpath "$D/cmd-dangling" "$clink")" ] && [ "$s" -eq 1 ] &&
	printf '%s\n' "$out" | grep -q "the command $clink is not in the image"; then
	ok "$clink a link to a busybox that is gone: fails and names it"
else
	fail "$clink a link to a busybox that is gone: exit $s, $out"
fi
cp -R "$D/full" "$D/cmd-noexec"
f=$(cmdpath "$D/cmd-noexec" "$clast")
rm -f "$f"
: > "$f"
out=$(sh "$LIBS" "$D/cmd-noexec" 2>&1)
s=$?
if [ "$s" -eq 1 ] && printf '%s\n' "$out" | grep -q "the command $clast is not in the image"; then
	ok "$clast there but not a program: fails and names it"
else
	fail "$clast not a program: exit $s, $out"
fi

# The two the Westonpack runtime lacked on 1.1.0-rc.6, the image without
# them: both named, nothing else
cp -R "$D/full" "$D/rc6"
for so in libevdev.so.2 libbz2.so.1.0; do
	grep -q "^$so " "$D/names" || fail "$so is not in $LIST: Westonpack's weston and Xwayland load it"
	rm -f "$D/rc6/usr/lib/$so" "$D/rc6/usr/lib/$so.real"
done
out=$(sh "$LIBS" "$D/rc6" 2>&1)
s=$?
if [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 2 ] &&
	printf '%s\n' "$out" | grep -q 'libevdev.so.2 is not in the image' &&
	printf '%s\n' "$out" | grep -q 'libbz2.so.1.0 is not in the image'; then
	ok "an image without libevdev.so.2 and libbz2.so.1.0 (1.1.0-rc.6's): fails on those two"
else
	fail "an image without libevdev.so.2 and libbz2.so.1.0: exit $s, $out"
fi

# And what 1.1.0's lacked: libudev.so.1 (Westonpack's weston) and zip (the
# GameMaker ports' patchscripts)
cp -R "$D/full" "$D/v110"
grep -q '^libudev.so.1 ' "$D/names" || fail "libudev.so.1 is not in $LIST: Westonpack's weston loads it"
grep -qx zip "$D/cmdnames" || fail "zip is not in $CMDS: the GameMaker ports pack their assets with it"
rm -f "$D/v110/usr/lib/libudev.so.1" "$D/v110/usr/lib/libudev.so.1.real"
rm -f "$(cmdpath "$D/v110" zip)"
out=$(sh "$LIBS" "$D/v110" 2>&1)
s=$?
if [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 2 ] &&
	printf '%s\n' "$out" | grep -q 'libudev.so.1 is not in the image' &&
	printf '%s\n' "$out" | grep -q 'the command zip is not in the image'; then
	ok "an image without libudev.so.1 and zip (1.1.0's): fails on those two"
else
	fail "an image without libudev.so.1 and zip: exit $s, $out"
fi

# And what the Brick's 1.1.1-rc.7 lacked: pgrep and pkill (PortMaster's
# window at its start, and its pm_finish)
cp -R "$D/full" "$D/rc7"
for c in pgrep pkill; do
	grep -qx "$c" "$D/cmdnames" || fail "$c is not in $CMDS: PortMaster runs it"
	rm -f "$(cmdpath "$D/rc7" "$c")"
done
out=$(sh "$LIBS" "$D/rc7" 2>&1)
s=$?
if [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 2 ] &&
	printf '%s\n' "$out" | grep -q 'the command pgrep is not in the image' &&
	printf '%s\n' "$out" | grep -q 'the command pkill is not in the image'; then
	ok "an image without pgrep and pkill (the Brick's 1.1.1-rc.7): fails on those two"
else
	fail "an image without pgrep and pkill: exit $s, $out"
fi

# And what 1.1.1-rc.11's lacked on every handheld: libwebp, whose demux
# library Blupimania loads ("bin/blupimania: error while loading shared
# libraries: libwebpdemux.so.2"), and the three that come with it; and
# libmodplug.so.1, which Dodgin Diamonds 2D loads (since 1.1.0)
cp -R "$D/full" "$D/rc11"
for so in libwebpdemux.so.2 libwebp.so.7 libsharpyuv.so.0 libwebpmux.so.3 libmodplug.so.1; do
	grep -q "^$so " "$D/names" || fail "$so is not in $LIST: a port loads it (libwebp's for Blupimania, libmodplug for Dodgin Diamonds 2D)"
	rm -f "$D/rc11/usr/lib/$so" "$D/rc11/usr/lib/$so.real"
done
out=$(sh "$LIBS" "$D/rc11" 2>&1)
s=$?
if [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 5 ] &&
	printf '%s\n' "$out" | grep -q 'libwebpdemux.so.2 is not in the image (webp, BR2_PACKAGE_WEBP_DEMUX): Blupimania' &&
	printf '%s\n' "$out" | grep -q 'libmodplug.so.1 is not in the image (libmodplug, BR2_PACKAGE_LIBMODPLUG): Dodgin Diamonds 2D'; then
	ok "an image without libwebp and libmodplug (1.1.1-rc.11's): fails on those five, libwebpdemux.so.2 (Blupimania) and libmodplug.so.1 (Dodgin Diamonds 2D) among them"
else
	fail "an image without libwebp and libmodplug: exit $s, $out"
fi

# And what 1.1.2-rc.1 lacked on every handheld: ICU, which PortMaster's .NET
# runtime loads (Stardew Valley Mainline: "Couldn't find a valid ICU package
# installed on the system"), all three libraries of it
cp -R "$D/full" "$D/rc1"
for so in libicuuc.so.78 libicui18n.so.78 libicudata.so.78; do
	grep -q "^$so " "$D/names" || fail "$so is not in $LIST: PortMaster's .NET runtime loads ICU"
	rm -f "$D/rc1/usr/lib/$so" "$D/rc1/usr/lib/$so.real"
done
out=$(sh "$LIBS" "$D/rc1" 2>&1)
s=$?
if [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 3 ] &&
	printf '%s\n' "$out" | grep -q 'libicuuc.so.78 is not in the image (icu, BR2_PACKAGE_ICU)'; then
	ok "an image without ICU (1.1.2-rc.1's): fails on its three libraries"
else
	fail "an image without ICU: exit $s, $out"
fi
# And the grep it had: BusyBox's applet, a link to busybox, where the ports
# need GNU grep's options (--line-buffered, -P). It is a program and in the
# right folder, so only its being BusyBox's fails; GNU grep's own file passes
cp -R "$D/full" "$D/bbgrep"
grep -qx 'grep grep' "$D/cmdpkgs" || fail "grep is not in $CMDS as GNU grep's (package grep): LCEReborn's launch script needs --line-buffered"
f=$(cmdpath "$D/bbgrep" grep)
rm -f "$f"
ln -s "$(dirname "$f" | sed -e "s#^$D/bbgrep/##" -e 's#[^/]*#..#g')/bin/busybox" "$f"
out=$(sh "$LIBS" "$D/bbgrep" 2>&1)
s=$?
if [ -L "$f" ] && [ "$s" -eq 1 ] && [ "$(printf '%s\n' "$out" | grep -c 'BusyBox')" -eq 1 ] &&
	printf '%s\n' "$out" | grep -q "the command grep in the image is BusyBox's, not grep's (BR2_PACKAGE_GREP)"; then
	ok "an image whose grep is BusyBox's (1.1.2-rc.1's): fails on grep alone"
else
	fail "an image whose grep is BusyBox's: exit $s, $out"
fi
# A BusyBox applet of BusyBox's own (pgrep) stays a link and passes
if [ -L "$(cmdpath "$D/full" "$clink")" ] && sh "$LIBS" "$D/full" > /dev/null 2>&1; then
	ok "a BusyBox applet ($clink) that is a link to busybox: passes, as BusyBox's own"
else
	fail "a BusyBox applet ($clink) as a link to busybox did not pass"
fi

# A board's own list (the Pixel 2's GPU libraries) read after the shared
# one: all there passes, counting both; one of its own gone fails and names it
BL=$P/board/px2/ports-libs.txt
cp -R "$D/full" "$D/board"
grep -v '^[[:space:]]*#' "$BL" | awk 'NF { print $1 }' > "$D/boardnames"
while read -r so; do : > "$D/board/usr/lib/$so"; done < "$D/boardnames"
nb=$(($(wc -l < "$D/names") + $(wc -l < "$D/boardnames")))
if out=$(sh "$LIBS" "$D/board" "$BL" 2>&1) && printf '%s\n' "$out" | grep -q "all $nb libraries"; then
	ok "with the Pixel 2's own list: all $nb there passes"
else
	fail "with the Pixel 2's own list, all there: $out"
fi
bfirst=$(head -n 1 "$D/boardnames")
rm -f "$D/board/usr/lib/$bfirst"
out=$(sh "$LIBS" "$D/board" "$BL" 2>&1)
s=$?
if [ "$s" -eq 1 ] && printf '%s\n' "$out" | grep -q "$bfirst is not in the image" &&
	[ "$(printf '%s\n' "$out" | grep -c 'is not in the image')" -eq 1 ]; then
	ok "$bfirst, of the Pixel 2's own list, gone: fails and names it"
else
	fail "$bfirst of the board's list gone: exit $s, $out"
fi
out=$(sh "$LIBS" "$D/full" "$D/no-such-list" 2>&1)
s=$?
if [ "$s" -eq 2 ]; then ok "a board list that is not there: an error"; else fail "a board list not there: exit $s, $out"; fi

mkdir -p "$D/empty-list"
printf '# nothing\n' > "$D/empty-list/list.txt"
out=$(PORTS_LIBS=$D/empty-list/list.txt sh "$LIBS" "$D/full" 2>&1)
s=$?
if [ "$s" -eq 2 ]; then ok "a list of no library: an error"; else fail "a list of no library: exit $s, $out"; fi
out=$(PORTS_CMDS=$D/empty-list/list.txt sh "$LIBS" "$D/full" 2>&1)
s=$?
if [ "$s" -eq 2 ]; then ok "a list of no command: an error"; else fail "a list of no command: exit $s, $out"; fi
out=$(sh "$LIBS" "$D/no-such-root" 2>&1)
s=$?
if [ "$s" -eq 2 ]; then ok "no root folder: an error"; else fail "no root folder: exit $s, $out"; fi

rm -rf "$D" "$D.list" "$D.cmds" "$D.dev" "$D.board"
if [ "$fails" -gt 0 ]; then
	echo "check-portlibs: $fails failed"
	exit 1
fi
echo "check-portlibs: ok"
