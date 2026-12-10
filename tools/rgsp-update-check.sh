#!/bin/sh
# make check-rgsp-update: MENU > System Update's client for the RG SP
# (tools/rgsp-update.c) built for this computer and run against a local HTTP
# server standing in for the GitHub release (one that answers Range, as
# GitHub's does): a newer version is offered, downloaded and staged with
# its .sha256 beside it; the same version is up to date; a download cut
# short is resumed from where it stopped, not started again; a file whose
# SHA-256 is not the manifest's is never staged. The battery and the boot
# image (p4) read this computer's sysfs, so they are the device's to test.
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
import http.server, os, sys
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
        open(os.path.join(root, '.ranges'), 'a').write('%d\n' % start)
        self.wfile.write(body)
s = http.server.HTTPServer(('127.0.0.1', 0), H)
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

[ "$fail" = 0 ] && echo "rgsp-update: every case as designed" || { echo "rgsp-update: FAILED"; exit 1; }
