#!/bin/sh
# A built gpSP core, loaded and run as Diatom runs it: tools/gpsp-check.c
# boots a cartridge it writes itself (tools/gpsp-check.s) and holds the
# core's name, its dynarec (the JIT cache mapped and holding code after a
# second of the game), a frame a call, SRAM as a frontend loads a battery
# save, the memory map achievements read, and a state saved and loaded.
#
#   sh mk/gpsp-check.sh [core.so]    default vendor/cores/gpsp_libretro.so
#
# mk/build-small-cores.sh runs it on the gpSP it builds, before installing
# it. Compiled and run in the image that builds the core
# (mk/flycast2021.Dockerfile, linux/arm64). A few seconds.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SO=${1:-${ZYPEROS_VENDOR:-$ROOT/vendor}/cores/gpsp_libretro.so}
IMAGE=zyperos-flycast2021

command -v docker >/dev/null || { echo "need docker" >&2; exit 1; }
[ -f "$SO" ] || { echo "no core at $SO" >&2; exit 1; }
docker image inspect $IMAGE >/dev/null 2>&1 ||
	docker build --platform linux/arm64 -q -f "$ROOT/mk/flycast2021.Dockerfile" -t $IMAGE "$ROOT/mk" >/dev/null

W=$(mktemp -d "${TMPDIR:-/tmp}/gpsp-check.XXXXXX")
trap 'rm -rf "$W"' EXIT
cp "$SO" "$W/core.so"
docker run --rm --platform linux/arm64 -v "$ROOT:/src:ro" -v "$W:/w" $IMAGE sh -c '
gcc -std=gnu11 -O1 -Wall -Wextra -Werror -I/src/diatom/src \
	-o /w/check /src/tools/gpsp-check.c -ldl &&
/w/check /w/core.so /w'
