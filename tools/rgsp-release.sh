#!/bin/sh
# The RG SP's release files, from a build (make -C plastron rgsp-stage2), for
# a GitHub release of tradaonline/retronos-rgsp: what MENU > System Update
# reads (tools/rgsp-update.c) and what a new card is flashed from. Publishes
# nothing. As the Trimui repo's build-tg5050-image.sh makes its own.
#
#   sh tools/rgsp-release.sh [OUT_DIR]      (make -C plastron rgsp-release)
#
# Into OUT_DIR (plastron/out/release):
#   rgsp-ui-rootfs.squashfs          the system (p5)
#   rgsp-boot.img                    the boot image (p4), as a release may carry it
#   retronos-rgsp-<version>.img.xz   a whole card
#   SHA256SUMS
#   retronos-rgsp-update.txt         the Stable channel's manifest
#   retronos-rgsp-test-update.txt    the Test channel's, the same until they differ
# The manifest's asset names are relative: the client takes them from beside
# the manifest, so every file goes up as an asset of the same release.
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=$HERE/plastron/out
REL=${1:-$OUT/release}
VER=$(tr -d '[:space:]' < "$HERE/config/rgsp-version")
P5=$OUT/rgsp-ui-rootfs.squashfs
P4=$OUT/rgsp-boot.img
IMG=$OUT/retronos-rgsp-ui.img

for f in "$P5" "$P4" "$IMG"; do
	[ -f "$f" ] || { echo "error: missing $f (make -C plastron rgsp-stage2)" >&2; exit 1; }
done
[ "$(head -c 4 "$P5")" = hsqs ] || { echo "error: $P5 is not a SquashFS" >&2; exit 1; }
[ "$(head -c 8 "$P4")" = "ANDROID!" ] || { echo "error: $P4 is not an Android boot image" >&2; exit 1; }
# The version the system reports must be the one the manifest offers, or a
# card that installed it is offered it again
GOT=$(unsquashfs -cat "$P5" usr/share/retronos/ZyperOS/VERSION 2>/dev/null | tr -d '[:space:]')
[ "$GOT" = "$VER" ] || { echo "error: $P5 says version '$GOT', config/rgsp-version says $VER" >&2; exit 1; }

rm -rf "$REL"
mkdir -p "$REL"
cp "$P5" "$P4" "$REL/"
xz -T0 -6 -c "$IMG" > "$REL/retronos-rgsp-$VER.img.xz"
(cd "$REL" && sha256sum rgsp-ui-rootfs.squashfs rgsp-boot.img "retronos-rgsp-$VER.img.xz" > SHA256SUMS)

{
	printf 'retronos-update 1\n'
	printf 'version %s\n' "$VER"
	printf 'size %s\n' "$(wc -c < "$P5" | tr -d '[:space:]')"
	printf 'sha256 %s\n' "$(sha256sum "$P5" | cut -d' ' -f1)"
	printf 'url rgsp-ui-rootfs.squashfs\n'
	printf 'kernel_size %s\n' "$(wc -c < "$P4" | tr -d '[:space:]')"
	printf 'kernel_sha256 %s\n' "$(sha256sum "$P4" | cut -d' ' -f1)"
	printf 'kernel_url rgsp-boot.img\n'
	printf 'note Retronos %s for the Anbernic RG SP\n' "$VER"
} > "$REL/retronos-rgsp-update.txt"
cp "$REL/retronos-rgsp-update.txt" "$REL/retronos-rgsp-test-update.txt"

ls -lh "$REL"
cat "$REL/SHA256SUMS"
