#!/bin/sh
# 1-tap Wi-Fi OTA updater for Retronos TG5050 without removing the microSD card.
# Usage: sh tools/tg5050-wifi-push.sh [HOST] [ROOTFS.squashfs]
# Env:   TG5050_P2=/path/to/tg5050-p2-fast.bin  (synced only if SHA-256 differs)
#        TG5050_P4=/path/to/tg5050-p4.ext4      (synced only if SHA-256 differs)
set -eu

HOST=${1:-retronosflip.local}
ROOTFS=${2:-plastron/out/tg5050-ui-rootfs.squashfs}
P2=${TG5050_P2:-}
P4=${TG5050_P4:-}

[ -f "$ROOTFS" ] || { echo "error: missing rootfs: $ROOTFS" >&2; exit 1; }

# Verify local SquashFS magic ('hsqs') before touching the handheld
MAGIC=$(dd if="$ROOTFS" bs=4 count=1 2>/dev/null || true)
[ "$MAGIC" = "hsqs" ] || { echo "error: $ROOTFS is not a valid SquashFS image" >&2; exit 1; }

WANT_SUM=$(sha256sum "$ROOTFS" | awk '{print $1}')
SIZE=$(wc -c < "$ROOTFS" | tr -d '[:space:]')
SSH_OPTS="-o BatchMode=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null"

echo "Waking Wi-Fi on $HOST..."
ping -c 2 -W 2 "$HOST" >/dev/null 2>&1 || true

# Verify passwordless dropbear SSH is reachable
ssh $SSH_OPTS "root@$HOST" 'echo SSH_READY >/dev/null' || {
	echo "error: cannot connect via SSH to root@$HOST (ensure Wi-Fi and Developer SSH are enabled)" >&2
	exit 1
}

if [ -n "$P2" ] && [ -f "$P2" ]; then
	P2_SUM=$(sha256sum "$P2" | awk '{print $1}')
	CUR_P2=$(ssh $SSH_OPTS "root@$HOST" 'dd if=/dev/mmcblk0p2 bs=131072 count=1 2>/dev/null | sha256sum | awk "{print \$1}"')
	if [ "$P2_SUM" != "$CUR_P2" ]; then
		echo "Updating U-Boot env (p2) on $HOST..."
		scp -O $SSH_OPTS "$P2" "root@$HOST:/tmp/p2-fast.bin"
		ssh $SSH_OPTS "root@$HOST" 'dd if=/tmp/p2-fast.bin of=/dev/mmcblk0p2 bs=65536 conv=fsync && rm -f /tmp/p2-fast.bin && sync'
		echo "p2 updated."
	else
		echo "p2 already up to date ($P2_SUM)."
	fi
fi

if [ -n "$P4" ] && [ -f "$P4" ]; then
	P4_BYTES=$(wc -c < "$P4" | tr -d '[:space:]')
	P4_SUM=$(sha256sum "$P4" | awk '{print $1}')
	CUR_P4=$(ssh $SSH_OPTS "root@$HOST" "head -c $P4_BYTES /dev/mmcblk0p4 2>/dev/null | sha256sum | awk '{print \$1}'")
	if [ "$P4_SUM" != "$CUR_P4" ]; then
		echo "Updating p4 bootstrap on $HOST..."
		scp -O $SSH_OPTS "$P4" "root@$HOST:/tmp/p4.ext4"
		ssh $SSH_OPTS "root@$HOST" 'dd if=/tmp/p4.ext4 of=/dev/mmcblk0p4 bs=1M conv=fsync && rm -f /tmp/p4.ext4 && sync'
		echo "p4 updated."
	else
		echo "p4 already up to date ($P4_SUM)."
	fi
fi

echo "Uploading $ROOTFS ($SIZE bytes, sha256 ${WANT_SUM%????????????????????????????????????????????????}...) to $HOST..."
ssh $SSH_OPTS "root@$HOST" 'mkdir -p /mnt/SDCARD/.dev'
scp -O $SSH_OPTS "$ROOTFS" "root@$HOST:/mnt/SDCARD/.dev/root-update.squashfs.part"

echo "Verifying SHA-256 and SquashFS header on $HOST..."
GOT_SUM=$(ssh $SSH_OPTS "root@$HOST" '
set -e
PART=/mnt/SDCARD/.dev/root-update.squashfs.part
[ "$(dd if="$PART" bs=4 count=1 2>/dev/null)" = "hsqs" ] || exit 2
sha256sum "$PART" | awk "{print \$1}"
')
if [ "$GOT_SUM" != "$WANT_SUM" ]; then
	ssh $SSH_OPTS "root@$HOST" 'rm -f /mnt/SDCARD/.dev/root-update.squashfs.part' || true
	echo "error: SHA-256 mismatch (want $WANT_SUM, got $GOT_SUM)" >&2
	exit 1
fi

echo "Staging OTA update and rebooting $HOST..."
ssh $SSH_OPTS "root@$HOST" 'mv -f /mnt/SDCARD/.dev/root-update.squashfs.part /mnt/SDCARD/.dev/root-update.squashfs && sync && reboot' || true
echo "OTA staged and verified ($WANT_SUM). $HOST is rebooting into the new system!"
