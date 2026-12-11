#!/bin/sh
# Wi-Fi system update for Retronos on the Anbernic RG SP, without taking the
# card out: stages a new p5 SquashFS on the card and reboots into it.
# Usage: sh tools/rgsp-wifi-push.sh [HOST] [ROOTFS.squashfs] [BOOT.img] [VERSION]
#        (make -C plastron rgsp-ota HOST=192.168.1.x)
#
# With BOOT.img (plastron's out/rgsp-boot.img: kernel, initramfs, device
# tree), the boot image too, only when p4 does not already hold it: staged
# the same way as .dev/boot-update.img and its .sha256, and written to p4 by
# the system from p5 as it starts (rgsp-boot-update in the rootfs overlay),
# used from the boot after. VERSION is the system's (config/rgsp-version, as
# the build writes it in /etc/zyperos/system): the boot image is written only
# under a system of that version, and is staged only after the system is.
#
# Needs a development image (SSH at boot, keys only) and this computer's key
# baked in (plastron/local/authorized_keys) or on the card (Developer/*.pub).
# Nothing is written to a partition from here. The file goes to
# .dev/root-update.squashfs.part, is checked there (SquashFS magic and
# SHA-256 against this side's), and only then is its .sha256 written and the
# file renamed into place. At the next boot the initramfs checks the SquashFS
# magic, the size against p5 and the SHA-256 once more, writes p5, reads p5
# back against the same SHA-256, and logs the outcome in .dev/root-update.log
# (tools/build-rgsp-plastron-image.py).
set -eu

HOST=${1:-retronosflip.local}
ROOTFS=${2:-plastron/out/rgsp-ui-rootfs.squashfs}
BOOTIMG=${3:-}
BVER=${4:-}
BMETA=/mnt/SDCARD/.dev/boot-update.meta
P4_MAX=$((64 * 1024 * 1024))
BUPD=/mnt/SDCARD/.dev/boot-update.img
P5_MAX=$((512 * 1024 * 1024))
DEV=/mnt/SDCARD/.dev
UPD=$DEV/root-update.squashfs

[ -f "$ROOTFS" ] || { echo "error: missing rootfs: $ROOTFS" >&2; exit 1; }

MAGIC=$(head -c 4 "$ROOTFS")
[ "$MAGIC" = "hsqs" ] || { echo "error: $ROOTFS is not a SquashFS image" >&2; exit 1; }
SIZE=$(wc -c < "$ROOTFS" | tr -d '[:space:]')
[ "$SIZE" -le "$P5_MAX" ] || { echo "error: $ROOTFS is $SIZE bytes, larger than p5 (512 MiB)" >&2; exit 1; }
WANT_SUM=$(sha256sum "$ROOTFS" | awk '{print $1}')

if [ -n "$BOOTIMG" ]; then
	[ -f "$BOOTIMG" ] || { echo "error: missing boot image: $BOOTIMG" >&2; exit 1; }
	[ "$(head -c 8 "$BOOTIMG")" = "ANDROID!" ] || { echo "error: $BOOTIMG is not an Android boot image" >&2; exit 1; }
	BSIZE=$(wc -c < "$BOOTIMG" | tr -d '[:space:]')
	[ "$BSIZE" -le "$P4_MAX" ] || { echo "error: $BOOTIMG is $BSIZE bytes, larger than p4 (64 MiB)" >&2; exit 1; }
	BSUM=$(sha256sum "$BOOTIMG" | awk '{print $1}')
	[ -n "$BVER" ] || { echo "error: a boot image needs the system's version (the fourth argument)" >&2; exit 1; }
fi

SSH_OPTS="-o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=accept-new"
ssh $SSH_OPTS "root@$HOST" true || {
	echo "error: no SSH to root@$HOST (a development image on Wi-Fi, with this computer's key?)" >&2
	exit 1
}
ssh $SSH_OPTS "root@$HOST" 'grep -q "^device rgsp" /etc/zyperos/system' || {
	echo "error: root@$HOST is not an RG SP running Retronos" >&2
	exit 1
}

echo "Uploading $ROOTFS ($SIZE bytes, sha256 $WANT_SUM) to $HOST..."
ssh $SSH_OPTS "root@$HOST" "mkdir -p $DEV && rm -f $UPD.part"
ssh $SSH_OPTS "root@$HOST" "cat > $UPD.part" < "$ROOTFS"

echo "Checking it on $HOST..."
GOT_SUM=$(ssh $SSH_OPTS "root@$HOST" "
[ \"\$(head -c 4 $UPD.part)\" = hsqs ] || exit 2
sha256sum $UPD.part | cut -d' ' -f1
") || GOT_SUM="(not a SquashFS)"
if [ "$GOT_SUM" != "$WANT_SUM" ]; then
	ssh $SSH_OPTS "root@$HOST" "rm -f $UPD.part" || true
	echo "error: SHA-256 on $HOST is $GOT_SUM, want $WANT_SUM; nothing staged" >&2
	exit 1
fi

# The SHA-256 first: the initramfs writes nothing without it
ssh $SSH_OPTS "root@$HOST" "echo $WANT_SUM > $UPD.sha256 && mv -f $UPD.part $UPD && sync"
echo "Staged ($WANT_SUM). Rebooting $HOST; p5 is written at boot (see .dev/root-update.log)."
# The boot image after the system, so it is never staged without one: a
# system refused above leaves p4 as it is
if [ -n "$BOOTIMG" ]; then
	ON_P4=$(ssh $SSH_OPTS "root@$HOST" "head -c $BSIZE /dev/mmcblk0p4 | sha256sum | cut -d' ' -f1")
	if [ "$ON_P4" = "$BSUM" ]; then
		echo "p4 already holds $BOOTIMG ($BSUM); not sent"
		ssh $SSH_OPTS "root@$HOST" "rm -f $BUPD $BUPD.sha256 $BUPD.part $BMETA"
	else
		echo "Uploading $BOOTIMG ($BSIZE bytes, sha256 $BSUM) to $HOST..."
		ssh $SSH_OPTS "root@$HOST" "mkdir -p $DEV && rm -f $BUPD.part"
		ssh $SSH_OPTS "root@$HOST" "cat > $BUPD.part" < "$BOOTIMG"
		GOT=$(ssh $SSH_OPTS "root@$HOST" "
[ \"\$(head -c 8 $BUPD.part)\" = ANDROID! ] || exit 2
sha256sum $BUPD.part | cut -d' ' -f1
") || GOT="(not a boot image)"
		if [ "$GOT" != "$BSUM" ]; then
			ssh $SSH_OPTS "root@$HOST" "rm -f $BUPD.part" || true
			echo "error: boot image SHA-256 on $HOST is $GOT, want $BSUM; nothing staged" >&2
			exit 1
		fi
		# Its meta names the system it is for (rgsp-boot-update writes it
		# only under that system): the meta and SHA-256 first, the image last
		ssh $SSH_OPTS "root@$HOST" "echo '$BVER $BSIZE $BSUM' > $BMETA && echo $BSUM > $BUPD.sha256 && mv -f $BUPD.part $BUPD && sync"
		echo "Boot image staged ($BSUM); written to p4 as the new system starts (see .dev/boot-update.log)."
	fi
fi

# The launcher's own way down where it runs (rgsp-ui-start's clean_halt: a
# game saved, Wi-Fi and 8821cs out, the card unmounted, then reboot -f), as
# its MENU's Restart does; a plain reboot where it does not
ssh $SSH_OPTS "root@$HOST" 'if pidof zyperos.elf >/dev/null; then : > /tmp/zyperos_reboot && killall zyperos.elf; else reboot; fi' || true
