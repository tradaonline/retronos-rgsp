/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Anbernic RG SP facts for usbdrive (package/usbdrive/src/device.h):
 *   - Games partition is p6 (FAT32 RETRONOS, expanded to fill the card).
 *   - USB gadget is /sys/kernel/config/usb_gadget/rgsp on 5100000.udc-controller.
 *   - USB VBUS sense is /sys/class/power_supply/axp2202-usb/online.
 *   - Panel is 720x480 landscape on sunxi-disp fb0 (never turned).
 *   - Input is ANBERNIC-keys (A=BTN_SOUTH, B=BTN_EAST, MENU=BTN_TL2).
 */
#define DEV_PART       "/dev/mmcblk0p6"
#define DEV_PART_STAT  "/sys/class/block/mmcblk0p6/stat"
#define DEV_GADGET     "/sys/kernel/config/usb_gadget/rgsp"
#define DEV_VBUS_IN    "/sys/class/power_supply/axp2202-usb/online"
#define DEV_INQUIRY    "Retronos RG SP card"
#define DEV_TURNED     false
#define DEV_KEY_A      BTN_SOUTH
#define DEV_KEY_B      BTN_EAST
#define DEV_KEY_FN     BTN_TL2
