#!/bin/sh
# A built Beetle SuperGrafx core, loaded and run as Diatom runs it:
# tools/sgx-check.c boots a HuCard it writes itself and holds the core's
# name, the card named .sgx run as a SuperGrafx game (its 32 KB of RAM) and
# named .pce as a PC Engine one (8 KB), its CPU running, a frame a call, and
# a state saved and loaded.
#
#   sh mk/mednafen_supergrafx-check.sh [core.so]
#       default vendor/cores/mednafen_supergrafx_libretro.so
#
# mk/build-small-cores.sh runs it on the core it builds, before installing
# it. Compiled and run in the image that builds the core
# (mk/flycast2021.Dockerfile, linux/arm64). A few seconds.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SO=${1:-${ZYPEROS_VENDOR:-$ROOT/vendor}/cores/mednafen_supergrafx_libretro.so}
IMAGE=zyperos-flycast2021

command -v docker >/dev/null || { echo "need docker" >&2; exit 1; }
[ -f "$SO" ] || { echo "no core at $SO" >&2; exit 1; }
docker image inspect $IMAGE >/dev/null 2>&1 ||
	docker build --platform linux/arm64 -q -f "$ROOT/mk/flycast2021.Dockerfile" -t $IMAGE "$ROOT/mk" >/dev/null

W=$(mktemp -d "${TMPDIR:-/tmp}/sgx-check.XXXXXX")
trap 'rm -rf "$W"' EXIT
cp "$SO" "$W/core.so"
mkdir "$W/sgx" "$W/pce"
docker run --rm --platform linux/arm64 -v "$ROOT:/src:ro" -v "$W:/w" $IMAGE sh -c '
gcc -std=gnu11 -O1 -Wall -Wextra -Werror -I/src/diatom/src \
	-o /w/check /src/tools/sgx-check.c -ldl &&
/w/check /w/core.so /w/sgx sgx && /w/check /w/core.so /w/pce pce'
