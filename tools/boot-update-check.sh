#!/bin/sh
# make check-boot-update: the RG SP's p4 writer (rgsp-boot-update, rootfs
# overlay) run on this computer, against a 64 MiB file for p4, a folder for
# the card and a made-up sysfs. Every refusal, a boot image that is not the
# running system's (removed, never written later), the battery rule, a write cut
# short and written again at the next run, and p4 already holding the image.
# Needs no root: BOOT_DEV is a plain file (the page cache is not dropped, so
# the read-back reads the cache here, the card on the device).
set -u

HERE=$(cd "$(dirname "$0")/.." && pwd)
UPD_SH=$HERE/plastron/buildroot/board/rgsp/rootfs-overlay-ui/usr/sbin/rgsp-boot-update
IMG=${1:-$HERE/plastron/out/rgsp-boot.img}
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
fail=0

check() {  # check WHAT COND...
	what=$1; shift
	if "$@"; then echo "  ok   $what"; else echo "  FAIL $what"; fail=1; fi
}

mkdir -p "$W/card/.dev" "$W/sys/class/block/p4" "$W/sys/class/power_supply/bat" "$W/bin"
echo 131072 > "$W/sys/class/block/p4/size"
printf 'PARTNAME=boot\n' > "$W/sys/class/block/p4/uevent"
battery() { echo "$1" > "$W/sys/class/power_supply/bat/capacity"; echo "$2" > "$W/sys/class/power_supply/bat/online"; }
battery 80 0
P4=$W/p4
head -c $((64 * 1024 * 1024)) /dev/urandom > "$P4"
ORIG=$(sha256sum "$P4" | cut -d' ' -f1)

if [ ! -f "$IMG" ]; then
	# No build here: an Android v2 image of the same shape (header page,
	# kernel, ramdisk, dtb), made up
	IMG=$W/made-up-boot.img
	python3 - "$IMG" <<'PY'
import os, struct, sys
page = 2048
k, r, d = os.urandom(3 * 1024 * 1024 + 5), os.urandom(900 * 1024 + 7), os.urandom(70 * 1024 + 1)
h = bytearray(page)
h[0:8] = b'ANDROID!'
struct.pack_into('<I', h, 8, len(k)); struct.pack_into('<I', h, 16, len(r))
struct.pack_into('<I', h, 36, page); struct.pack_into('<I', h, 40, 2)
struct.pack_into('<I', h, 1648, len(d))
out = bytes(h)
for part in (k, r, d):
    out += part + bytes(-len(part) % page)
open(sys.argv[1], 'wb').write(out)
PY
fi
SUM=$(sha256sum "$IMG" | cut -d' ' -f1)
SIZE=$(wc -c < "$IMG" | tr -d ' ')
TAIL=$(tail -c +$((SIZE + 1)) "$P4" | sha256sum | cut -d' ' -f1)
printf 'version 1.0.2\nupdate 1.0.2\ndevice rgsp\n' > "$W/system"
run() { CARD=$W/card BOOT_DEV=$P4 SYS=$W/sys SYSTEM=$W/system PATH="$W/bin:$PATH" sh "$UPD_SH"; }
# stage FILE SHA [VERSION]: the image, its .sha256 and the meta naming the
# system it is for (the running one's version unless said)
stage() {
	cp "$1" "$W/card/.dev/boot-update.img"
	[ -n "$2" ] && echo "$2" > "$W/card/.dev/boot-update.img.sha256"
	echo "${3:-1.0.2} $(wc -c < "$1" | tr -d ' ') $2" > "$W/card/.dev/boot-update.meta"
}
log() { tail -1 "$W/card/.dev/boot-update.log"; }
p4sum() { head -c "$SIZE" "$P4" | sha256sum | cut -d' ' -f1; }
clean() { rm -f "$W"/card/.dev/boot-update.img* "$W/card/.dev/boot-update.meta"; }
# The image, its .sha256 and its meta gone, and p4 as it was
gone_untouched() {
	[ ! -f "$W/card/.dev/boot-update.img" ] && [ ! -f "$W/card/.dev/boot-update.img.sha256" ] &&
	[ ! -f "$W/card/.dev/boot-update.meta" ] && [ "$(sha256sum "$P4" | cut -d' ' -f1)" = "$ORIG" ]
}

echo "rgsp-boot-update:"
run; check "nothing staged: nothing done" [ ! -f "$W/card/.dev/boot-update.log" ]

# Not the running system's: a download of a newer release cut short, its
# boot image staged with no system, or one left from a cancelled update
stage "$IMG" "$SUM" 1.0.3; run
check "for another version (1.0.3, 1.0.2 running): removed, p4 untouched" gone_untouched
echo "    $(log)"; clean
stage "$IMG" "$SUM"; rm -f "$W/card/.dev/boot-update.meta"; run
check "no meta naming its system: removed, p4 untouched" gone_untouched
echo "    $(log)"; clean
stage "$IMG" "$SUM"; echo "1.0.2 $SIZE 0000" > "$W/card/.dev/boot-update.meta"; run
check "meta names another SHA-256: removed, p4 untouched" gone_untouched
echo "    $(log)"; clean
run; check "  ...and at the next boot nothing more is done" gone_untouched

stage "$IMG" ""; run
check "no SHA-256: set aside, p4 untouched" sh -c "[ -f '$W/card/.dev/boot-update.img.bad' ] && [ \"\$(sha256sum '$P4' | cut -d' ' -f1)\" = $ORIG ]"
echo "    $(log)"; clean

stage "$IMG" 0000; run
check "wrong SHA-256: set aside" [ -f "$W/card/.dev/boot-update.img.bad" ]
echo "    $(log)"; clean

head -c 4096 /dev/urandom > "$W/junk"; stage "$W/junk" "$(sha256sum "$W/junk" | cut -d' ' -f1)"; run
check "not ANDROID!: set aside" [ -f "$W/card/.dev/boot-update.img.bad" ]
echo "    $(log)"; clean

head -c 1048576 "$IMG" > "$W/short"; stage "$W/short" "$(sha256sum "$W/short" | cut -d' ' -f1)"; run
check "truncated (header larger than the file): set aside" [ -f "$W/card/.dev/boot-update.img.bad" ]
echo "    $(log)"; clean

printf 'PARTNAME=rootfs\n' > "$W/sys/class/block/p4/uevent"; stage "$IMG" "$SUM"; run
check "not the boot partition: skipped, file kept" sh -c "[ -f '$W/card/.dev/boot-update.img' ] && [ \"\$(sha256sum '$P4' | cut -d' ' -f1)\" = $ORIG ]"
echo "    $(log)"
printf 'PARTNAME=boot\n' > "$W/sys/class/block/p4/uevent"

battery 30 0; run
check "battery 30%, no charger: waits, file kept, p4 untouched" sh -c "[ -f '$W/card/.dev/boot-update.img' ] && [ \"\$(sha256sum '$P4' | cut -d' ' -f1)\" = $ORIG ]"
echo "    $(log)"

# A write cut short: dd writes the first half, then dies as a reset would
battery 30 1
cat > "$W/bin/dd" <<'EOF'
#!/bin/sh
for a; do case "$a" in if=*) i=${a#if=} ;; of=*) o=${a#of=} ;; esac; done
head -c $(( $(wc -c < "$i") / 2 )) "$i" | /usr/bin/dd of="$o" conv=notrunc 2>/dev/null
kill -9 $$
EOF
chmod +x "$W/bin/dd"
run
check "write cut short (charger in): file kept for the next boot" [ -f "$W/card/.dev/boot-update.img" ]
check "  ...p4 does not match (half written)" [ "$(p4sum)" != "$SUM" ]
echo "    $(log)"
rm -f "$W/bin/dd"

run
check "next boot: written again, read back, file removed" sh -c "[ ! -f '$W/card/.dev/boot-update.img' ] && [ ! -f '$W/card/.dev/boot-update.img.sha256' ] && [ ! -f '$W/card/.dev/boot-update.meta' ]"
check "  ...p4 holds the image" [ "$(p4sum)" = "$SUM" ]
check "  ...nothing past the image touched" [ "$(tail -c +$((SIZE + 1)) "$P4" | sha256sum | cut -d' ' -f1)" = "$TAIL" ]
echo "    $(log)"

stage "$IMG" "$SUM"; before=$(stat -c %Y "$P4"); sleep 1; run
check "already on p4: nothing written, file removed" sh -c "[ ! -f '$W/card/.dev/boot-update.img' ] && [ $before = \$(stat -c %Y '$P4') ]"
echo "    $(log)"

[ "$fail" = 0 ] && echo "boot-update: every case as designed" || { echo "boot-update: FAILED"; exit 1; }
