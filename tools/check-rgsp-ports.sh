#!/bin/sh
set -eu
src=${1:-plastron/buildroot/board/rgsp/rootfs-overlay-ui/usr/sbin/rgsp-ui-start}
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
mkdir -p "$t/flags" "$t/card/Roms/Ports"
cat > "$t/launcher" <<'EOF'
#!/bin/sh
if [ "${1:-}" = --port-played ]; then exit 0; fi
if [ -e "$TEST/started" ]; then
    : > "$TEST/flags/zyperos_poweroff"
else
    : > "$TEST/started"
    case $CASE in
        port|success) printf '%s\t\tPORTS\tfull\n' "$TEST/card/Roms/Ports/Jini Games.sh" > "$TEST/flags/zyperos_port";;
        foreign) printf '%s\t\tPORTS\tfull\n' "$TEST/foreign.sh" > "$TEST/flags/zyperos_port";;
        blank) : > "$TEST/flags/zyperos_port";;
    esac
fi
EOF
printf '%s\n' 'test "$PWD" = "$TEST/card/Roms/Ports" || exit 99' 'echo ran >> "$TEST/trace"' '[ "$CASE" = success ] || exit 7' > "$t/card/Roms/Ports/Jini Games.sh"
printf '%s\n' 'echo unauthorized >> "$TEST/trace"' > "$t/foreign.sh"
chmod +x "$t/launcher"
# Execute the actual supervisor loop/functions; stub only device shutdown and resident startup.
awk '/^\t(run_port_request\(\)|while true; do)/ {body=1} body && /^\) &/ {exit} body {print}' "$src" |
    sed -e 's@/tmp/@$TEST/flags/@g' -e 's@/mnt/SDCARD@'$t'/card@g' -e 's@/usr/share/retronos/ZyperOS/zyperos.elf@"$TEST/launcher"@g' > "$t/loop"
for scenario in port success foreign blank none; do
    rm -f "$t/started" "$t/trace" "$t/flags/zyperos_poweroff"
    : > "$t/log"
    TEST="$t" LOG="$t/log" CASE="$scenario" timeout 10 sh -c '
        start_diatom() { :; }
        diatom_running() { return 1; }
        killall() { :; }
        sync() { :; }
        clean_halt() { test "$1" = poweroff && test -e "$TEST/flags/zyperos_poweroff" || exit 91; }
        . "$TEST/loop"
    ' || { echo "FAIL: $scenario did not return to launcher before explicit poweroff"; exit 1; }
    case $scenario in
        port|success) test "$(cat "$t/trace")" = ran;;
        *) test ! -e "$t/trace";;
    esac
    case $scenario in
        port) grep -qx '=== port exited rc=7 ===' "$t/log";;
        success) grep -qx '=== port exited rc=0 ===' "$t/log";;
    esac
    test ! -e "$t/flags/zyperos_port"
done
echo 'PASS: failed port returns, malformed requests rejected, explicit shutdown works'
