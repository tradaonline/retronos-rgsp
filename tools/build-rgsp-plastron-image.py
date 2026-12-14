#!/usr/bin/env python3
"""Build a Stage-1/Stage-2 Retronos Anbernic RG SP (H700) SD image.

Preserves the verified H700 vendor boot chain from reference/:
  - bytes 2048..37748735: boot0 (at 8192), sunxi-package (at 16793600), and
    Allwinner private regions untouched; GPT uses table-length=8 (first-lba=4)
    so GPT entries end at byte 2048 and never overlap boot0 at byte 8192.
  - p1 (Roms, FAT32 RETRONOS, start=73728): RETROLOG.ID + user data.
  - p2 (boot-resource, FAT32 VOLUMN, 32 MiB): bootlogo.bmp.
  - p3 (env, 16 MiB): verbatim rgsp-env.bin (no U-Boot env edits).
  - p4 (boot, 64 MiB): Android v2 boot image keeping stock Linux 4.9.170 Image
    and rgsp.dtb verbatim, replacing only the vendor ramdisk with a minimal
    busybox initramfs that switch_roots into p5 SquashFS (and checks OTA).
  - p5 (rootfs, 512 MiB): SquashFS LZ4 rootfs.

Never opens a block device for writing.
"""
import argparse
import gzip
import hashlib
import os
import shutil
import stat
import struct
import subprocess
import tempfile
from pathlib import Path

SECTOR = 512
BOOT_AREA_END = 73728 * SECTOR  # 37,748,736 bytes

# Clean 6-partition GPT layout: hidden p1..p5 at start, visible FAT32 Roms last (p6)
# so first boot expands p6 to fill any SD card size (16 GB .. 512 GB+).
P1_START = 73728
P1_SECTORS = 2048       # 1 MiB special (hidden)
P2_SECTORS = 65536      # 32 MiB boot-resource
P3_SECTORS = 32768      # 16 MiB env (verbatim rgsp-env.bin)
P4_SECTORS = 131072     # 64 MiB boot (Android v2 kernel + custom initrd + DTB)
P5_SECTORS = 1048576    # 512 MiB rootfs (SquashFS LZ4)

# Android boot image v2 component size offsets and page size (BaseOS kernel_gzip.py)
ANDROID_PAGE = 2048
ANDROID_SIZES = (8, 16, 24, 0x660, 0x670)

MARKER_NAME = 'RETROLOG.ID'
MARKER_BODY = b'RETRONOS-RGSP-PLASTRON-BASE-1\n'

INITRD_SCRIPT = b"""#!/bin/sh
export PATH=/bin:/sbin

mount -t proc proc /proc 2>/dev/null || true
mount -t sysfs sysfs /sys 2>/dev/null || true
mountpoint -q /dev || mount -t devtmpfs devtmpfs /dev 2>/dev/null || true
[ -c /dev/console ] || mknod -m 600 /dev/console c 5 1 2>/dev/null || true
[ -c /dev/null ] || mknod -m 666 /dev/null c 1 3 2>/dev/null || true

exec </dev/console >/dev/console 2>&1

WORK_LED=/sys/class/power_supply/axp2202-battery/work_led
LOWPWR_LED=/sys/class/power_supply/axp2202-battery/lowpwr_led

# Immediate proof Linux + initramfs started (no blocking blink sleep)
[ -w "$WORK_LED" ] && echo 1 > "$WORK_LED" 2>/dev/null || true

ROOT_DEV=/dev/mmcblk0p5
i=0
while [ ! -b "$ROOT_DEV" ] && [ "$i" -lt 50 ]; do
\tusleep 100000 2>/dev/null || sleep 1
\ti=$((i + 1))
done

# Optional OTA update from FAT data partition (p6, or legacy p1) before mounting p5.
# tools/rgsp-wifi-push.sh stages .dev/root-update.squashfs with its SHA-256 in
# .dev/root-update.squashfs.sha256. Written to p5 only when the file is a
# SquashFS that fits p5 and matches its SHA-256; p5 is read back and checked
# after the write. A file that fails the first check is set aside (.bad) and
# p5 is not touched; a write that fails the read-back keeps the file, so the
# next boot writes it again. Each outcome is a line in .dev/root-update.log.
ota_log() {
\techo "$1" >> /mnt/p1/.dev/root-update.log
\tsync
}
for data_dev in /dev/mmcblk0p6 /dev/mmcblk0p1; do
\t[ -b "$data_dev" ] || continue
\tif mount -t vfat -o ro "$data_dev" /mnt/p1 2>/dev/null; then
\t\tUPD=/mnt/p1/.dev/root-update.squashfs
\t\tif [ -f "$UPD" ] && [ -f /mnt/p1/RETROLOG.ID ]; then
\t\t\tread -r id < /mnt/p1/RETROLOG.ID 2>/dev/null || id=""
\t\t\tif [ "$id" = "RETRONOS-RGSP-PLASTRON-BASE-1" ] || [ "$id" = "RETRONOS-RGSP" ]; then
\t\t\t\t# A picture that says so on the panel: the check and the write
\t\t\t\t# take minutes, and the screen otherwise holds the last frame
\t\t\t\t# of the system before, which looks like a hang (2026-12-10)
\t\t\t\t[ -c /dev/fb0 ] && [ -f /updating.fb ] && cat /updating.fb > /dev/fb0 2>/dev/null
\t\t\t\twant=""
\t\t\t\t[ -f "$UPD.sha256" ] && read -r want _ < "$UPD.sha256"
\t\t\t\tsize=$(wc -c < "$UPD")
\t\t\t\tp5_bytes=$(( $(cat /sys/class/block/mmcblk0p5/size) * 512 ))
\t\t\t\twhy=""
\t\t\t\tif [ -z "$want" ]; then
\t\t\t\t\twhy="no SHA-256 beside it"
\t\t\t\telif [ "$(head -c 4 "$UPD")" != "hsqs" ]; then
\t\t\t\t\twhy="not a SquashFS"
\t\t\t\telif [ "$size" -gt "$p5_bytes" ]; then
\t\t\t\t\twhy="$size bytes, larger than p5 ($p5_bytes)"
\t\t\t\telif [ "$(sha256sum "$UPD" | cut -d' ' -f1)" != "$want" ]; then
\t\t\t\t\twhy="SHA-256 is not $want"
\t\t\t\tfi
\t\t\t\tumount /mnt/p1
\t\t\t\tmount -t vfat -o rw,sync "$data_dev" /mnt/p1
\t\t\t\tif [ -n "$why" ]; then
\t\t\t\t\tmv -f "$UPD" "$UPD.bad"
\t\t\t\t\tota_log "refused: $why; p5 untouched, file kept as root-update.squashfs.bad"
\t\t\t\telif ! dd if="$UPD" of="$ROOT_DEV" bs=1M conv=fsync 2>/dev/null; then
\t\t\t\t\tota_log "write to p5 failed; the file is kept and written again next boot"
\t\t\t\telif [ "$(head -c "$size" "$ROOT_DEV" | sha256sum | cut -d' ' -f1)" != "$want" ]; then
\t\t\t\t\tota_log "p5 read-back does not match $want; the file is kept and written again next boot"
\t\t\t\telse
\t\t\t\t\trm -f "$UPD" "$UPD.sha256"
\t\t\t\t\tota_log "p5 updated: $want ($size bytes)"
\t\t\t\tfi
\t\t\tfi
\t\tfi
\t\tmountpoint -q /mnt/p1 && umount /mnt/p1 2>/dev/null || true
\t\tbreak
\tfi
done

if mount -t squashfs -o ro "$ROOT_DEV" /new_root 2>/tmp/mount.err && [ -x /new_root/sbin/init ]; then
\trm -f /tmp/mount.err
\tumount /sys 2>/dev/null || true
\tumount /proc 2>/dev/null || true
\tmount -o move /dev /new_root/dev
\texec /sbin/switch_root /new_root /sbin/init
fi

if [ -b /dev/mmcblk0p1 ] && mount -t vfat -o rw,sync /dev/mmcblk0p1 /mnt/p1 2>/dev/null; then
\t{
\t\techo "RETRONOS_RGSP_INITRD_BOOT_FAILED"
\t\tcat /tmp/mount.err 2>/dev/null || true
\t\tcat /proc/cmdline 2>/dev/null || true
\t\tcat /proc/partitions 2>/dev/null || true
\t\tcat /proc/filesystems 2>/dev/null || true
\t\tls -l /dev/mmc* 2>/dev/null || true
\t} > /mnt/p1/INITRD.LOG 2>&1
\tsync
\tumount /mnt/p1 2>/dev/null || true
fi

while true; do
\t[ -w "$LOWPWR_LED" ] && echo 1 > "$LOWPWR_LED" 2>/dev/null || true
\t[ -w "$WORK_LED" ] && echo 0 > "$WORK_LED" 2>/dev/null || true
\tusleep 400000 2>/dev/null || sleep 1
\t[ -w "$LOWPWR_LED" ] && echo 0 > "$LOWPWR_LED" 2>/dev/null || true
\t[ -w "$WORK_LED" ] && echo 1 > "$WORK_LED" 2>/dev/null || true
\tusleep 400000 2>/dev/null || sleep 1
done
"""


def require(ok, msg):
    if not ok:
        raise SystemExit(msg)


def align_up(n: int, step: int) -> int:
    return (n + step - 1) & ~(step - 1)


def cpio_entry(ino: int, name: str, mode: int, data: bytes = b'', rdev: tuple[int, int] = (0, 0)) -> bytes:
    name_b = name.encode('ascii') + b'\0'
    nlink = 2 if stat.S_ISDIR(mode) else 1
    hdr = (
        f'070701'
        f'{ino:08x}{mode:08x}{0:08x}{0:08x}{nlink:08x}{0:08x}'
        f'{len(data):08x}{0:08x}{0:08x}{rdev[0]:08x}{rdev[1]:08x}'
        f'{len(name_b):08x}{0:08x}'
    ).encode('ascii')
    out = bytearray(hdr + name_b)
    while len(out) % 4:
        out.append(0)
    if data:
        out.extend(data)
        while len(out) % 4:
            out.append(0)
    return bytes(out)


UPDATING_FONT = Path(__file__).resolve().parent.parent / 'res' / 'fonts' / 'menu.ttf'


def updating_fb(w: int = 720, h: int = 480) -> bytes:
    """The OTA write's picture, as /dev/fb0 takes it (720x480, 32-bit BGRA,
    stride 2880: rgsp.c's fb): a dark ground and two lines in Vietnamese and
    English. Raw, so the initramfs needs nothing but cat; gzip takes it to a
    few KiB in the initrd."""
    from PIL import Image, ImageDraw, ImageFont

    img = Image.new('RGB', (w, h), (18, 18, 24))
    d = ImageDraw.Draw(img)
    big = ImageFont.truetype(str(UPDATING_FONT), 34)
    small = ImageFont.truetype(str(UPDATING_FONT), 24)
    lines = [
        ('Đang cập nhật hệ thống', big, (240, 240, 240)),
        ('Không tắt máy', small, (200, 200, 200)),
        ('', small, (0, 0, 0)),
        ('Updating the system', big, (240, 240, 240)),
        ('Do not turn off', small, (200, 200, 200)),
    ]
    heights = [f.getbbox('Ay')[3] + 14 for _, f, _ in lines]
    y = (h - sum(heights)) // 2
    for (text, font, col), lh in zip(lines, heights):
        if text:
            tw = d.textlength(text, font=font)
            d.text(((w - tw) / 2, y), text, font=font, fill=col)
        y += lh
    r, g, b = img.split()
    a = Image.new('L', (w, h), 255)
    return Image.merge('RGBA', (b, g, r, a)).tobytes()


def build_initrd_cpio_gz(rootfs: Path, work: Path) -> bytes:
    """Build deterministic busybox initramfs (.cpio.gz) from Stage-1 rootfs binaries."""
    sq_dir = work / 'sq-extract'
    subprocess.run(
        [
            'unsquashfs', '-no-xattrs', '-d', str(sq_dir), str(rootfs),
            'bin/busybox',
            'lib/ld-linux-aarch64.so.1',
            'lib/libc.so.6',
            'lib/libresolv.so.2',
        ],
        check=True,
    )

    chunks = []
    ino = 1

    def add(name: str, mode: int, data: bytes = b'', rdev: tuple[int, int] = (0, 0)):
        nonlocal ino
        chunks.append(cpio_entry(ino, name, mode, data, rdev))
        ino += 1

    for d in ('bin', 'sbin', 'lib', 'dev', 'proc', 'sys', 'mnt', 'mnt/p1', 'new_root', 'tmp'):
        add(d, 0o040755)
    add('lib64', 0o120777, b'lib')
    add('dev/console', 0o020600, rdev=(5, 1))
    add('dev/null', 0o020666, rdev=(1, 3))

    bb_bytes = (sq_dir / 'bin' / 'busybox').read_bytes()
    add('bin/busybox', 0o100755, bb_bytes)
    for lib_name in ('ld-linux-aarch64.so.1', 'libc.so.6', 'libresolv.so.2'):
        add(f'lib/{lib_name}', 0o100755, (sq_dir / 'lib' / lib_name).read_bytes())

    for app in (
        'sh', 'ash', 'mount', 'umount', 'mountpoint', 'mkdir', 'mknod', 'rm',
        'dd', 'sync', 'cat', 'echo', 'ls', 'sleep', 'usleep', 'true', 'test', '[',
        'mv', 'wc', 'head', 'cut', 'sha256sum',
    ):
        add(f'bin/{app}', 0o120777, b'busybox')
    add('sbin/switch_root', 0o120777, b'../bin/busybox')
    add('init', 0o100755, INITRD_SCRIPT)
    add('updating.fb', 0o100644, updating_fb())

    chunks.append(cpio_entry(0, 'TRAILER!!!', 0))
    raw_cpio = b''.join(chunks)
    if len(raw_cpio) % 512:
        raw_cpio += b'\0' * (512 - (len(raw_cpio) % 512))
    return gzip.compress(raw_cpio, compresslevel=6, mtime=0)


def android_image_id(parts: list[bytes]) -> bytes:
    d = hashlib.sha1()
    for part in parts:
        d.update(part)
        d.update(struct.pack('<I', len(part)))
    return d.digest() + bytes(12)


def repack_boot_img(
    boot_img: bytes,
    new_ramdisk: bytes,
    cmdline: bytes = b'loglevel=1 rcupdate.rcu_expedited=1 rcupdate.rcu_normal_after_boot=1',
) -> bytes:
    """Replace only the ramdisk inside Android v2 boot.img, keeping kernel & DTB untouched."""
    require(len(boot_img) >= ANDROID_PAGE and boot_img[:8] == b'ANDROID!', 'rgsp-boot.img is not ANDROID!')
    require(struct.unpack_from('<I', boot_img, 36)[0] == ANDROID_PAGE, 'Unexpected Android page size')
    require(struct.unpack_from('<I', boot_img, 40)[0] == 2, 'Expected Android v2 header')

    parts = []
    pos = ANDROID_PAGE
    for at in ANDROID_SIZES:
        size = struct.unpack_from('<I', boot_img, at)[0]
        require(pos + size <= len(boot_img), 'Truncated Android boot.img component')
        parts.append(boot_img[pos:pos + size])
        pos = align_up(pos + size, ANDROID_PAGE)
    require(boot_img[0x240:0x260] == android_image_id(parts), 'Input boot.img SHA-1 ID mismatch')

    parts[1] = new_ramdisk
    head = bytearray(boot_img[:ANDROID_PAGE])
    for at, part in zip(ANDROID_SIZES, parts):
        struct.pack_into('<I', head, at, len(part))
    require(len(cmdline) < 512 and b'\0' not in cmdline, 'Android cmdline too long')
    head[0x40:0x240] = cmdline.ljust(512, b'\0')
    head[0x240:0x260] = android_image_id(parts)

    rebuilt = bytearray(head)
    for part in parts:
        rebuilt.extend(part)
        pad = align_up(len(part), ANDROID_PAGE) - len(part)
        if pad:
            rebuilt.extend(bytes(pad))
    require(len(rebuilt) <= P4_SECTORS * SECTOR, 'Repacked boot.img exceeds 64 MiB')
    return bytes(rebuilt)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('ref_dir', type=Path, help='Directory containing RGSP reference dumps')
    ap.add_argument('rootfs', type=Path, help='Plastron rootfs.squashfs')
    ap.add_argument('output', type=Path, help='Output .img path')
    ap.add_argument('--data-mib', type=int, default=64, help='Initial size of trailing FAT32 p6 Roms (MiB)')
    ap.add_argument('--p1-mib', type=int, default=None, help=argparse.SUPPRESS)
    ap.add_argument('--bootlogo', type=Path, default=None, help='Optional bootlogo.bmp for p2')
    ap.add_argument('--boot-out', type=Path, default=None,
                    help='Also write the p4 boot image here, for the OTA (tools/rgsp-wifi-push.sh)')
    args = ap.parse_args()

    ref_dir = args.ref_dir.resolve(strict=True)
    rootfs = args.rootfs.resolve(strict=True)
    output = args.output.resolve()
    require(not output.exists() and not output.is_symlink(), f'Output already exists: {output}')
    require(stat.S_ISREG(rootfs.stat().st_mode), 'rootfs must be a regular file')

    boot_area_path = ref_dir / 'rgsp-boot-area-36m.bin'
    env_path = ref_dir / 'rgsp-env.bin'
    boot_img_path = ref_dir / 'rgsp-boot.img'
    for p in (boot_area_path, env_path, boot_img_path):
        require(p.is_file(), f'Missing reference file: {p}')

    boot_area = boot_area_path.read_bytes()
    require(len(boot_area) == BOOT_AREA_END, 'Unexpected rgsp-boot-area-36m.bin size')
    require(boot_area[8196:8204] == b'eGON.BT0', 'Missing eGON.BT0 at 8196')
    require(boot_area[16793600:16793613] == b'sunxi-package', 'Missing sunxi-package at 16793600')

    env_bytes = env_path.read_bytes()
    require(len(env_bytes) == P3_SECTORS * SECTOR, 'Unexpected rgsp-env.bin size')
    orig_boot_img = boot_img_path.read_bytes()

    rootfs_bytes = rootfs.read_bytes()
    require(rootfs_bytes[:4] == b'hsqs', 'rootfs is not a valid SquashFS image')
    require(len(rootfs_bytes) <= P5_SECTORS * SECTOR, 'rootfs exceeds 512 MiB p5 slot')

    data_mib = args.p1_mib if args.p1_mib is not None else args.data_mib
    p6_sectors = data_mib * 2048
    p1_start = P1_START
    p2_start = p1_start + P1_SECTORS
    p3_start = p2_start + P2_SECTORS
    p4_start = p3_start + P3_SECTORS
    p5_start = p4_start + P4_SECTORS
    p6_start = p5_start + P5_SECTORS
    total_sectors = p6_start + p6_sectors + 2048  # tail margin for backup GPT
    total_bytes = total_sectors * SECTOR

    sfdisk_script = f"""label: gpt
first-lba: 4
table-length: 8
unit: sectors

1 : start={p1_start}, size={P1_SECTORS}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="special", attrs="GUID:62,63"
2 : start={p2_start}, size={P2_SECTORS}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="boot-resource", attrs="GUID:62,63"
3 : start={p3_start}, size={P3_SECTORS}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="env", attrs="GUID:62,63"
4 : start={p4_start}, size={P4_SECTORS}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="boot", attrs="GUID:62,63"
5 : start={p5_start}, size={P5_SECTORS}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="rootfs", attrs="GUID:62,63"
6 : start={p6_start}, size={p6_sectors}, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="Roms"
"""

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        work_dir = Path(work)
        initrd_gz = build_initrd_cpio_gz(rootfs, work_dir)
        patched_boot = repack_boot_img(orig_boot_img, initrd_gz)
        if args.boot_out:
            args.boot_out.write_bytes(patched_boot)

        stage = work_dir / 'stage.img'
        with stage.open('xb') as f:
            f.truncate(total_bytes)

        # Write 8-entry GPT first (only touches sectors 0..3 + backup GPT at end)
        subprocess.run(['sfdisk', '--no-reread', str(stage)], input=sfdisk_script, text=True, check=True)

        # Write boot0, sunxi-package, and Allwinner boot area starting AFTER sector 3 (byte 2048)
        with stage.open('r+b') as f:
            f.seek(2048)
            f.write(boot_area[2048:])
            f.seek(p3_start * SECTOR)
            f.write(env_bytes)
            f.seek(p4_start * SECTOR)
            f.write(patched_boot)
            f.seek(p5_start * SECTOR)
            f.write(rootfs_bytes)

        # Format p2 (boot-resource) and p6 (Roms) as FAT32
        subprocess.run(
            ['mkfs.vfat', '-F', '32', '-s', '1', '-n', 'VOLUMN', '--offset', str(p2_start), str(stage), str(P2_SECTORS // 2)],
            check=True,
        )
        subprocess.run(
            ['mkfs.vfat', '-F', '32', '-s', '1', '-n', 'RETRONOS', '--offset', str(p6_start), str(stage), str(p6_sectors // 2)],
            check=True,
        )

        marker_file = work_dir / MARKER_NAME
        marker_file.write_bytes(MARKER_BODY)
        subprocess.run(['mcopy', '-i', f'{stage}@@{p6_start * SECTOR}', str(marker_file), f'::{MARKER_NAME}'], check=True)

        if args.bootlogo and args.bootlogo.is_file():
            subprocess.run(
                ['mcopy', '-i', f'{stage}@@{p2_start * SECTOR}', str(args.bootlogo), '::bootlogo.bmp'],
                check=True,
            )

        subprocess.run(['sgdisk', '-v', str(stage)], check=True)
        with stage.open('rb') as check:
            check.seek(8196)
            require(check.read(8) == b'eGON.BT0', 'Verification failed: eGON.BT0 overwritten!')
            check.seek(16793600)
            require(check.read(13) == b'sunxi-package', 'Verification failed: sunxi-package missing!')
            check.seek(p4_start * SECTOR)
            require(check.read(8) == b'ANDROID!', 'Verification failed: p4 ANDROID! boot header missing!')
            check.seek(p5_start * SECTOR)
            require(check.read(4) == b'hsqs', 'Verification failed: p5 SquashFS missing!')

        os.link(stage, output)

    sha = hashlib.sha256(output.read_bytes()).hexdigest()
    print(f'Wrote {output} ({total_bytes / (1024*1024):.1f} MiB), initrd={len(initrd_gz)} B, sha256={sha}')


if __name__ == '__main__':
    main()
