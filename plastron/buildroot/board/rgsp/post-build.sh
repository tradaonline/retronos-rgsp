#!/bin/sh
# Retronos RGSP Plastron post-build hook.
set -eu

mkdir -p "$TARGET_DIR/boot" "$TARGET_DIR/mnt/SDCARD" "$TARGET_DIR/mnt/sdcard2"
ln -sf sbin/init "$TARGET_DIR/init"

for f in rgsp-bringup-audit rgsp-ui-start; do
	[ -f "$TARGET_DIR/usr/sbin/$f" ] && chmod 0755 "$TARGET_DIR/usr/sbin/$f"
done

# Wi-Fi scripts for ZyperOS Settings > Wi-Fi and hotspot
if [ -x "$TARGET_DIR/usr/sbin/wpa_supplicant" ]; then
	[ -f "$TARGET_DIR/etc/init.d/wpa_supplicant" ] && chmod 0755 "$TARGET_DIR/etc/init.d/wpa_supplicant"
	install -D -m 0755 "$BR2_EXTERNAL_PX2_PATH/board/px2/rootfs-overlay/usr/lib/zyperos/wifi-dhcp" \
		"$TARGET_DIR/usr/lib/zyperos/wifi-dhcp"
	install -D -m 0755 "$BR2_EXTERNAL_PX2_PATH/board/px2/rootfs-overlay/usr/lib/zyperos/wifi-watch" \
		"$TARGET_DIR/usr/lib/zyperos/wifi-watch"
	# The clock from the network on each Wi-Fi lease (busybox ntpd -q, then
	# hwclock -w -u), as on the Pixel 2 and the Brick: no daemon stays
	install -D -m 0755 "$BR2_EXTERNAL_PX2_PATH/board/px2/rootfs-overlay/usr/share/udhcpc/default.script.d/ntp" \
		"$TARGET_DIR/usr/share/udhcpc/default.script.d/ntp"
fi

# Clean up Stage-1 audit & unused Buildroot init scripts on Stage-2 UI
if [ -x "$TARGET_DIR/usr/sbin/rgsp-ui-start" ]; then
	rm -f "$TARGET_DIR/usr/sbin/rgsp-bringup-audit" \
	      "$TARGET_DIR/etc/init.d/S01syslogd" \
	      "$TARGET_DIR/etc/init.d/S02klogd" \
	      "$TARGET_DIR/etc/init.d/S02sysctl" \
	      "$TARGET_DIR/etc/init.d/S11modules" \
	      "$TARGET_DIR/etc/init.d/S30dbus-daemon" \
	      "$TARGET_DIR/etc/init.d/S40bluetoothd" \
	      "$TARGET_DIR/etc/init.d/S40network" \
	      "$TARGET_DIR/etc/init.d/S50crond"
fi

# Optional local developer SSH key.
KEYS=$BR2_EXTERNAL_PX2_PATH/../local/authorized_keys
[ -f "$KEYS" ] || KEYS=/plastron-keys/authorized_keys
# No init script for dropbear on any RG SP image: SSH is Developer Mode's
# (sshlink.c), which takes /etc/init.d/S50dropbear for an image whose own
# dropbear answers and would then start none (usblink_dev_image).
rm -f "$TARGET_DIR/etc/init.d/S50dropbear"
rm -rf "$TARGET_DIR/root/.ssh"
if [ "${PLASTRON_RELEASE:-0}" = 1 ]; then
	[ -f "$TARGET_DIR/etc/inittab" ] && sed -i '/^::respawn:-\/bin\/sh/d' "$TARGET_DIR/etc/inittab"
elif [ -f "$KEYS" ]; then
	# Dev images: the developer's keys, which Developer Mode's SSH takes
	# with the card's Developer/*.pub
	[ -L "$TARGET_DIR/etc/dropbear" ] && rm -f "$TARGET_DIR/etc/dropbear"
	install -d -m 755 "$TARGET_DIR/etc/dropbear"
	install -m 600 "$KEYS" "$TARGET_DIR/etc/dropbear/authorized_keys"
fi

# Strip DWARF debug info from vendor kernel modules if staged.
STRIP="$HOST_DIR/bin/aarch64-buildroot-linux-gnu-strip"
if [ -x "$STRIP" ] && [ -d "$TARGET_DIR/lib/modules/4.9.170" ]; then
	for ko in "$TARGET_DIR"/lib/modules/4.9.170/*.ko; do
		[ -f "$ko" ] && "$STRIP" --strip-debug "$ko" 2>/dev/null || true
	done
fi

if [ "${PLASTRON_RELEASE:-0}" != 1 ] && [ -x "$HOST_DIR/bin/dropbearkey" ]; then
	# Replace Buildroot's /etc/dropbear -> /var/run/dropbear symlink so the
	# baked host key survives /run tmpfs mount at boot.
	[ -L "$TARGET_DIR/etc/dropbear" ] && rm -f "$TARGET_DIR/etc/dropbear"
	mkdir -p "$TARGET_DIR/etc/dropbear"
	[ -f "$TARGET_DIR/etc/dropbear/dropbear_ed25519_host_key" ] || \
		"$HOST_DIR/bin/dropbearkey" -t ed25519 -f "$TARGET_DIR/etc/dropbear/dropbear_ed25519_host_key" >/dev/null 2>&1 || true
fi

find "$TARGET_DIR" -name .DS_Store -delete
