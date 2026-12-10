#!/bin/sh
# wlan0's DHCP client and its one owner (plastron's px2
# /usr/lib/zyperos/wifi-dhcp, wpa_cli's action script, on every handheld with
# Wi-Fi) against stand-ins for wpa_cli, start-stop-daemon and udhcpc: one
# client however many joins, a new lease on each join and the lease let go on
# each drop, nothing for an event from a wpa_cli that is no longer the owner,
# a dead client's PID file never taken for a running client, and stop ending
# both. Two joins at once start one client where the computer has flock
# (Linux); without it that one line is skipped. Runs with the computer's sh;
# the device's is busybox 1.37's ash.
set -u
DHCP=$(pwd)/plastron/buildroot/board/px2/rootfs-overlay/usr/lib/zyperos/wifi-dhcp
T=$(mktemp -d "${TMPDIR:-/tmp}/wifi-dhcp-check.XXXXXX")
fails=0
mkdir -p "$T/bin" "$T/run" "$T/names"

cleanup() {
	for f in "$T"/names/*; do
		[ -f "$f" ] && kill -9 "${f##*/}" 2> /dev/null
	done
	rm -rf "$T"
}
trap cleanup EXIT

ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails + 1)); }

# start-stop-daemon, the options the script uses with busybox's meaning: -K
# signals the process in the PID file only when it has that name (here, the
# name in names/PID); -S -b -m runs the stand-in client and has its PID
# file written before it returns. The client gets the descriptors it was
# given, the lock's among them unless the script closes it: busybox 1.37's
# -b closes only those up to the /dev/null it opens (3), checked with the
# Brick image's own busybox, 2026-12-03
cat > "$T/bin/start-stop-daemon" << EOF
#!/bin/sh
mode= sig=TERM pidf= name= exe= bg= mk=
while [ \$# -gt 0 ]; do
	case \$1 in
	-K) mode=K ;;
	-S) mode=S ;;
	-q) ;;
	-b) bg=1 ;;
	-m) mk=1 ;;
	-s) sig=\$2; shift ;;
	-p) pidf=\$2; shift ;;
	-n) name=\$2; shift ;;
	-x) exe=\$2; shift ;;
	--) shift; break ;;
	*) echo "start-stop-daemon: \$1?" >&2; exit 2 ;;
	esac
	shift
done
if [ "\$mode" = K ]; then
	p=\$(cat "\$pidf" 2> /dev/null)
	[ -n "\$p" ] && kill -0 "\$p" 2> /dev/null &&
		[ "\$(cat "$T/names/\$p" 2> /dev/null)" = "\$name" ] || exit 1
	kill -s "\$sig" "\$p"
	exit 0
fi
[ "\$bg" = 1 ] && [ "\$mk" = 1 ] || { echo "start-stop-daemon: -S without -b -m" >&2; exit 2; }
echo "\$exe \$*" >> "$T/started"
"$T/bin/udhcpc" "\$@" < /dev/null > /dev/null 2>&1 &
c=\$!
echo "\${exe##*/}" > "$T/names/\$c"
echo \$c > "\$pidf"
# Running once its handlers are set (busybox's -b returns after the exec,
# and udhcpc sets them first thing)
i=0
while ! grep -q "^\$c ready" "$T/dhcp.log" 2> /dev/null && [ \$i -lt 50 ]; do
	sleep 0.1
	i=\$((i + 1))
done
EOF
# udhcpc: how it found SIGUSR1 and SIGUSR2 (ignored or not), then a line
# for each signal it gets, once its handlers are set, as busybox udhcpc sets
# them first. In Python: a shell can't trap a signal it was started ignoring.
cat > "$T/bin/udhcpc" << EOF
#!/usr/bin/env python3
import os, signal, time
def note(s):
    with open("$T/dhcp.log", "a") as f:
        f.write("%d %s\\n" % (os.getpid(), s))
ign = all(signal.getsignal(s) == signal.SIG_IGN for s in (signal.SIGUSR1, signal.SIGUSR2))
signal.signal(signal.SIGUSR1, lambda *a: note("USR1"))
signal.signal(signal.SIGUSR2, lambda *a: note("USR2"))
def term(*a):
    note("TERM")
    os._exit(0)
signal.signal(signal.SIGTERM, term)
note("ready" + (" ignoring" if ign else ""))
while True:
    time.sleep(1)
EOF
# wpa_cli: its arguments, a line
cat > "$T/bin/wpa_cli" << EOF
#!/bin/sh
echo "\$*" >> "$T/cli.log"
EOF
have_flock=1
if ! command -v flock > /dev/null 2>&1; then
	have_flock=
	printf '#!/bin/sh\n' > "$T/bin/flock"
fi
chmod +x "$T/bin/"*
: > "$T/dhcp.log"
: > "$T/started"
: > "$T/cli.log"
PATH="$T/bin:$PATH"
export PATH
WIFI_RUN=$T/run
export WIFI_RUN
PIDF=$T/run/udhcpc.wlan0.pid
CLIF=$T/run/wpa_cli.wlan0.pid

# An event as wpa_cli runs it: this shell is the owner when its PID is in
# the wpa_cli PID file
ev() { sh "$DHCP" wlan0 "$@"; }
starts() { grep -c . "$T/started"; }
said() { grep -c -- "$1" "$T/dhcp.log"; }
# Wait up to 3 s for $1 lines of $2 in the stand-in client's log
wait_said() {
	i=0
	while [ "$(said "$2")" -lt "$1" ] && [ $i -lt 30 ]; do
		sleep 0.1
		i=$((i + 1))
	done
	[ "$(said "$2")" -ge "$1" ]
}
alive() { [ -n "$1" ] && kill -0 "$1" 2> /dev/null; }

echo "wifi-dhcp:"
sh "$DHCP" > /dev/null 2>&1 && bad "no interface was taken" || ok "no interface: an error"

ev start
[ "$(cat "$T/cli.log")" = "-i wlan0 -a $DHCP -B -P $CLIF" ] &&
	ok "start: wpa_cli in action mode on this script, its PID file beside the client's" ||
	bad "start ran: $(cat "$T/cli.log")"

echo $$ > "$CLIF"
ev DISCONNECTED
[ "$(starts)" -eq 0 ] && ok "a drop with no client starts none" || bad "a drop started a client"

ev CONNECTED
c1=$(cat "$PIDF" 2> /dev/null)
[ "$(starts)" -eq 1 ] && alive "$c1" && ok "a join: one client, its PID file written" ||
	bad "a join: $(starts) started, PID file '$c1'"
[ "$(cat "$T/started")" = "/sbin/udhcpc -i wlan0 -S -t 5 -T 7 -a -f -p $PIDF" ] &&
	ok "the client stays (no -q), in the foreground, with its own PID file" ||
	bad "the client was started as: $(cat "$T/started")"
[ "$(said "$c1 ready ignoring")" -eq 1 ] &&
	ok "the client starts with SIGUSR1 and SIGUSR2 ignored, not ended by one" ||
	bad "the client started with SIGUSR1 or SIGUSR2 at its default, which ends it"

ev DISCONNECTED
wait_said 1 "$c1 USR2" && ok "a drop: the lease let go (SIGUSR2)" || bad "a drop sent no SIGUSR2"
ev CONNECTED
wait_said 1 "$c1 USR1" && [ "$(starts)" -eq 1 ] &&
	ok "a join again: a new lease from the same client (SIGUSR1), no second" ||
	bad "a join again: $(starts) started, $(said "$c1 USR1") SIGUSR1"

ev CTRL-EVENT-CHANNEL-SWITCH freq=2437
[ "$(starts)" -eq 1 ] && [ "$(said USR)" -eq 2 ] && ok "another event: nothing" ||
	bad "another event did something"

# Another wpa_cli's PID (one that has ended; never this shell's)
sh -c 'echo $$' > "$CLIF"
ev CONNECTED
ev DISCONNECTED
sleep 0.3
[ "$(starts)" -eq 1 ] && [ "$(said USR)" -eq 2 ] &&
	ok "events from a wpa_cli that is not the owner: nothing" ||
	bad "a wpa_cli that is not the owner moved the client"
echo $$ > "$CLIF"

kill -9 "$c1"
while alive "$c1"; do sleep 0.1; done
ev CONNECTED
c2=$(cat "$PIDF" 2> /dev/null)
[ "$(starts)" -eq 2 ] && [ "$c2" != "$c1" ] && alive "$c2" &&
	ok "a client that died, its PID file left: a new one" ||
	bad "after a client died: $(starts) started"

# Not a job of this shell, whose end it would report
other=$(sh -c 'sleep 30 > /dev/null 2>&1 & echo $!')
echo sleep > "$T/names/$other"
echo "$other" > "$PIDF"
ev CONNECTED
c3=$(cat "$PIDF" 2> /dev/null)
alive "$other" && [ "$(starts)" -eq 3 ] && [ "$c3" != "$other" ] &&
	ok "a PID file naming another program: not signalled, a client started" ||
	bad "a PID file naming another program: $(starts) started, it alive: $(alive "$other" && echo yes || echo no)"
kill "$other" 2> /dev/null

# Not a job of this shell, whose end it would report
cli=$(sh -c 'sleep 30 > /dev/null 2>&1 & echo $!')
echo wpa_cli > "$T/names/$cli"
echo "$cli" > "$CLIF"
# stop takes the lock first: a client holding it (its descriptor 9) left
# stop waiting for good. 5 s only end this check, not a time stop must meet
ev stop &
s=$!
i=0
while alive "$s" && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
if alive "$s"; then
	bad "stop still waiting 5 s in: the client holds the lock"
	kill "$s" 2> /dev/null
	kill "$c3" "$c2" 2> /dev/null
else
	ok "stop returns with a client running: the client holds no lock"
fi
wait "$s" 2> /dev/null
wait_said 1 "$c3 TERM" && ! alive "$cli" && [ ! -e "$CLIF" ] && [ ! -e "$PIDF" ] &&
	ok "stop: wpa_cli and the client ended, their PID files gone" ||
	bad "stop: client TERM $(said "$c3 TERM"), wpa_cli $(alive "$cli" && echo running || echo ended)"
ev CONNECTED
[ "$(starts)" -eq 3 ] && ok "an event its wpa_cli sent as it stopped: no client after stop" ||
	bad "a client started after stop"

if [ -n "$have_flock" ]; then
	kill "$c2" 2> /dev/null
	rm -f "$PIDF"
	echo $$ > "$CLIF"
	n=$(starts)
	sh "$DHCP" wlan0 CONNECTED &
	a=$!
	sh "$DHCP" wlan0 CONNECTED &
	b=$!
	wait "$a" "$b"
	[ "$(starts)" -eq $((n + 1)) ] && ok "two joins at once: one client" ||
		bad "two joins at once: $(($(starts) - n)) clients"
else
	echo "  skip two joins at once: no flock on this computer"
fi

if [ $fails -gt 0 ]; then
	echo "wifi-dhcp: $fails check(s) failed"
	exit 1
fi
echo "wifi-dhcp: every check passed"
