#!/bin/sh
# make check-rgsp-update: MENU > System Update's client for the RG SP
# (tools/rgsp-update.c) built for this computer and run against a local HTTP
# server standing in for the GitHub release (one that answers Range, as
# GitHub's does): a newer version is offered, downloaded and staged with
# its .sha256 beside it; the same version is up to date; a download cut
# short is resumed from where it stopped, not started again; a file whose
# SHA-256 is not the manifest's is never staged. A release with a boot image:
# the boot image is never staged (boot-update.img, the name the p4 writer
# reads) before its system is, a download cut short or a restart in it
# included, and is staged beside the system once that is checked. A link
# that stalls ends the download as stopped (curl's low-speed limit), not
# waiting for good. Cancel stops the download at work and removes every file
# it left, a staged boot image too; a pid file a power cut left naming
# another process stops nothing. The battery reads this computer's sysfs;
# p4 is a stand-in (RGSP_UPDATE_P4, RGSP_UPDATE_P4_SYS).
set -u

HERE=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d)
SRV_PID=
trap '[ -n "$SRV_PID" ] && kill "$SRV_PID" 2>/dev/null; rm -rf "$W"' EXIT
fail=0
check() { what=$1; shift; if "$@"; then echo "  ok   $what"; else echo "  FAIL $what"; fail=1; fi; }

cc -O2 -Wall -Wextra -Werror -std=gnu11 -D_GNU_SOURCE "$HERE/tools/rgsp-update.c" \
	-o "$W/zyperos-update" -lcurl -lcrypto || { echo "rgsp-update: does not build"; exit 1; }

mkdir -p "$W/www" "$W/card/ZyperOS"
{ printf 'hsqs'; head -c 3000000 /dev/urandom; } > "$W/www/rgsp-ui-rootfs.squashfs"
SUM=$(sha256sum "$W/www/rgsp-ui-rootfs.squashfs" | cut -d' ' -f1)
SIZE=$(wc -c < "$W/www/rgsp-ui-rootfs.squashfs" | tr -d ' ')
manifest() {
	printf 'retronos-update 1\nversion %s\nsize %s\nsha256 %s\nurl rgsp-ui-rootfs.squashfs\nnote test\n' \
		"$1" "$SIZE" "$2" > "$W/www/retronos-rgsp-update.txt"
}

# A server that answers Range and, once, stops a body halfway
cat > "$W/srv.py" <<'PY'
import http.server, os, sys, time
root, port_file = sys.argv[1], sys.argv[2]
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        path = os.path.join(root, self.path.lstrip('/'))
        if not os.path.isfile(path):
            self.send_response(404); self.end_headers(); return
        data = open(path, 'rb').read()
        start = 0
        rng = self.headers.get('Range')
        if rng and rng.startswith('bytes='):
            start = int(rng[6:].split('-')[0])
            self.send_response(206)
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, len(data) - 1, len(data)))
        else:
            self.send_response(200)
        body = data[start:]
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        cut = os.path.join(root, '.cut')
        if os.path.exists(cut) and path.endswith('.squashfs'):
            os.unlink(cut)
            self.wfile.write(body[:len(body) // 2]); self.wfile.flush()
            self.connection.close(); return
        stall = os.path.join(root, '.stall')
        if os.path.exists(stall) and path.endswith('.squashfs'):
            # Half, then nothing more and the connection kept open: a link
            # gone quiet, which only a timeout on the transfer ends
            os.unlink(stall)
            self.wfile.write(body[:len(body) // 2]); self.wfile.flush()
            time.sleep(60); return
        open(os.path.join(root, '.ranges'), 'a').write('%d\n' % start)
        if os.path.exists(os.path.join(root, '.slow')) and path.endswith('.squashfs'):
            for i in range(0, len(body), 65536):
                self.wfile.write(body[i:i + 65536]); self.wfile.flush(); time.sleep(0.2)
            return
        self.wfile.write(body)
s = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
open(port_file, 'w').write(str(s.server_address[1]))
s.serve_forever()
PY
python3 "$W/srv.py" "$W/www" "$W/port" & SRV_PID=$!
i=0; while [ ! -s "$W/port" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
URL="http://127.0.0.1:$(cat "$W/port")/retronos-rgsp-update.txt"
up() { "$W/zyperos-update" "$1" --card "$W/card" --source "$URL" >/dev/null 2>&1; }
status() { head -1 "$W/card/.userdata/rgsp/update/status" 2>/dev/null; }
DEV=$W/card/.dev

echo "rgsp-update:"
echo 1.0.0 > "$W/card/ZyperOS/VERSION"
manifest 1.0.0 "$SUM"; up check
check "the same version: up to date ($(status))" sh -c "head -1 '$W/card/.userdata/rgsp/update/status' | grep -q uptodate"

echo 0.9.0 > "$W/card/ZyperOS/VERSION"
mv "$W/www/retronos-rgsp-update.txt" "$W/www/held.txt"; up check
check "no manifest published (404): up to date, not an error ($(status))" sh -c "head -1 '$W/card/.userdata/rgsp/update/status' | grep -q uptodate && grep -q 'no release published' '$W/card/.userdata/rgsp/update/status'"
mv "$W/www/held.txt" "$W/www/retronos-rgsp-update.txt"
manifest 1.0.0 0000000000000000000000000000000000000000000000000000000000000000; up check; up download
check "a SHA-256 that does not match: nothing staged ($(status))" sh -c "[ ! -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/root-update.squashfs.sha256' ]"

manifest 1.0.0 "$SUM"; rm -f "$W/www/.ranges"
up check
check "a newer version: offered ($(status))" sh -c "head -1 '$W/card/.userdata/rgsp/update/status' | grep -q available"
: > "$W/www/.cut"; up download
check "a download cut short: stopped, nothing staged ($(status))" sh -c "[ ! -f '$DEV/root-update.squashfs' ] && [ -s '$DEV/root-update.squashfs.part' ]"
part=$(wc -c < "$DEV/root-update.squashfs.part" | tr -d ' ')
up download
check "  ...the next try resumes at byte $part" grep -qx "$part" "$W/www/.ranges"
check "  ...staged, its SHA-256 beside it ($(status))" sh -c "[ \"\$(sha256sum '$DEV/root-update.squashfs' | cut -d' ' -f1)\" = $SUM ] && [ \"\$(cat '$DEV/root-update.squashfs.sha256')\" = $SUM ]"
check "  ...no boot image without one in the release" [ ! -f "$DEV/boot-update.img" ]
up check
check "  ...a check after: ready ($(status))" sh -c "head -1 '$W/card/.userdata/rgsp/update/status' | grep -q ready"
up rollback
check "rollback: the staged files gone" sh -c "[ ! -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/root-update.squashfs.sha256' ]"

# A release with a boot image, p4 holding another
mkdir -p "$W/p4sys"
echo 131072 > "$W/p4sys/size"
printf 'PARTNAME=boot\n' > "$W/p4sys/uevent"
head -c 2097152 /dev/urandom > "$W/p4"
{ printf 'ANDROID!'; head -c 1000000 /dev/urandom; } > "$W/www/rgsp-boot.img"
KSUM=$(sha256sum "$W/www/rgsp-boot.img" | cut -d' ' -f1)
KSIZE=$(wc -c < "$W/www/rgsp-boot.img" | tr -d ' ')
kmanifest() {
	manifest "$1" "$SUM"
	printf 'kernel_size %s\nkernel_sha256 %s\nkernel_url rgsp-boot.img\n' "$KSIZE" "$KSUM" >> "$W/www/retronos-rgsp-update.txt"
}
export RGSP_UPDATE_P4="$W/p4" RGSP_UPDATE_P4_SYS="$W/p4sys"
kmanifest 1.0.0; up check
: > "$W/www/.cut"; up download
check "with a boot image, the system cut short: no boot image staged ($(status))" sh -c "[ ! -f '$DEV/boot-update.img' ] && [ ! -f '$DEV/boot-update.img.sha256' ] && [ ! -f '$DEV/boot-update.meta' ] && [ -f '$DEV/boot-update.img.next' ]"
up download
check "  ...the system done: the boot image beside it, its SHA-256 and its system's version" sh -c "[ \"\$(sha256sum '$DEV/boot-update.img' | cut -d' ' -f1)\" = $KSUM ] && [ \"\$(cat '$DEV/boot-update.img.sha256')\" = $KSUM ] && grep -qx '1.0.0 $KSIZE $KSUM' '$DEV/boot-update.meta' && [ -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/boot-update.img.next' ]"

# Cancel of a staged update: every file of it gone, the release offered again
up cancel
check "cancel, staged: system and boot image gone, offered again ($(status))" sh -c "[ ! -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/boot-update.img' ] && [ ! -f '$DEV/boot-update.meta' ] && [ ! -f '$DEV/boot-update.img.sha256' ] && head -1 '$W/card/.userdata/rgsp/update/status' | grep -q available"

# Cancel of the download at work
: > "$W/www/.slow"
"$W/zyperos-update" download --card "$W/card" --source "$URL" >/dev/null 2>&1 & DL=$!
i=0; while [ ! -s "$DEV/root-update.squashfs.part" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
check "a download at work: shown with a cancel" grep -qx 'cancel yes' "$W/card/.userdata/rgsp/update/status"
up cancel
check "cancel, at work: the download stopped" sh -c "! kill -0 $DL 2>/dev/null"
wait $DL 2>/dev/null
check "  ...its part files and the boot image gone ($(status))" sh -c "[ ! -f '$DEV/root-update.squashfs.part' ] && [ ! -f '$DEV/root-update.squashfs.part.meta' ] && [ ! -f '$DEV/boot-update.img.next' ] && [ ! -f '$DEV/boot-update.img' ] && head -1 '$W/card/.userdata/rgsp/update/status' | grep -q available"
rm -f "$W/www/.slow"

# A restart in the middle: the status still says downloading, the pid file
# names a process that is not this program, no lock held
: > "$W/www/.cut"; up download
sleep 30 & OTHER=$!
echo $OTHER > "$W/card/.userdata/rgsp/update/pid"
printf 'state downloading\nversion 1.0.0\ncancel yes\n' > "$W/card/.userdata/rgsp/update/status"
up download
check "after a restart in the middle: resumed and staged ($(status))" sh -c "[ -f '$DEV/root-update.squashfs' ] && [ -f '$DEV/boot-update.img' ] && head -1 '$W/card/.userdata/rgsp/update/status' | grep -q ready"
echo $OTHER > "$W/card/.userdata/rgsp/update/pid"
up cancel
check "cancel with a stale pid file: no other process stopped" kill -0 $OTHER
check "  ...the staged update gone" sh -c "[ ! -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/boot-update.img' ]"
kill $OTHER 2>/dev/null

# A link gone quiet in the middle: stopped by the transfer's timeout, and
# nothing staged
: > "$W/www/.stall"
t0=$(date +%s); up download; t1=$(date +%s)
check "a link gone quiet: the download ends stopped after $((t1 - t0)) s ($(status))" sh -c "head -1 '$W/card/.userdata/rgsp/update/status' | grep -q stopped && [ $((t1 - t0)) -lt 55 ] && [ ! -f '$DEV/root-update.squashfs' ] && [ ! -f '$DEV/boot-update.img' ]"
up download
check "  ...the next try finishes it ($(status))" sh -c "[ -f '$DEV/root-update.squashfs' ] && [ -f '$DEV/boot-update.img' ]"

[ "$fail" = 0 ] && echo "rgsp-update: every case as designed" || { echo "rgsp-update: FAILED"; exit 1; }
