#!/bin/sh
# What the RG SP spends while it sits in one state (the home screen idle, a
# game running, Wi-Fi off/on), for comparing a change before and after.
# Run on the PC with the handheld on Wi-Fi and Developer Mode on:
#
#   sh tools/rgsp-perf-sample.sh HOST LABEL [SECONDS]
#
# It saves into reference/live-<date>/perf-baseline/<LABEL>/ (beside the repo):
#   start/ end/   the raw /proc and /sys files, read on the handheld SECONDS apart
#   summary.txt   per process: CPU ms used, context switches, RSS and PSS;
#                 interrupts that fired; memory; modules; cpufreq; battery draw
# Reads only. Busybox on the handheld, so nothing on it beyond sh and cat.
set -eu

HOST=${1:?usage: rgsp-perf-sample.sh HOST LABEL [SECONDS]}
LABEL=${2:?usage: rgsp-perf-sample.sh HOST LABEL [SECONDS]}
SECS=${3:-60}
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=$HERE/../reference/live-$(date +%Y-%m-%d)/perf-baseline/$LABEL
SSH=${PERF_SSH:-"ssh -o BatchMode=yes -o ConnectTimeout=5 root@$HOST"}
mkdir -p "$OUT"

# One snapshot, as a tar stream of plain text: the remote side copies the
# files it can read into a directory and tars it
snap() {
	$SSH 'D=/tmp/perf.$$; rm -rf $D; mkdir -p $D/p; cd /proc
		for f in stat meminfo interrupts loadavg uptime vmstat modules; do cat $f > $D/$f 2>/dev/null; done
		for p in [0-9]*; do
			[ -r $p/stat ] || continue
			mkdir -p $D/p/$p
			cat $p/stat $p/status $p/cmdline > /dev/null 2>&1 || continue
			cat $p/stat > $D/p/$p/stat 2>/dev/null
			cat $p/status > $D/p/$p/status 2>/dev/null
			tr "\0" " " < $p/cmdline > $D/p/$p/cmdline 2>/dev/null
			awk "/^Pss:/{s+=\$2} END{print s+0}" $p/smaps > $D/p/$p/pss 2>/dev/null
		done
		for c in /sys/devices/system/cpu/cpufreq/policy*; do
			[ -d $c ] && { cat $c/scaling_governor $c/scaling_cur_freq; cat $c/stats/time_in_state 2>/dev/null; } > $D/cpufreq.${c##*/} 2>/dev/null
		done
		for s in /sys/class/power_supply/*; do
			for k in current_now voltage_now capacity online status; do
				[ -r $s/$k ] && echo "${s##*/} $k $(cat $s/$k)"
			done
		done > $D/power 2>/dev/null
		cat /sys/class/thermal/thermal_zone*/temp > $D/temps 2>/dev/null
		cd $D && tar cf - . ; rm -rf $D'
}

rm -rf "$OUT/start" "$OUT/end"
mkdir -p "$OUT/start" "$OUT/end"
snap | tar xmf - -C "$OUT/start"
sleep "$SECS"
snap | tar xmf - -C "$OUT/end"

python3 - "$OUT" "$SECS" <<'PY'
import os, sys, re
out, secs = sys.argv[1], float(sys.argv[2])
hz = 100  # USER_HZ on the RG SP's 4.9 kernel (arm64 default)

def rd(*a):
    try: return open(os.path.join(*a)).read()
    except OSError: return ''

def procs(side):
    d = os.path.join(out, side, 'p'); r = {}
    for pid in os.listdir(d):
        st = rd(d, pid, 'stat')
        if not st: continue
        name = st[st.index('(')+1:st.rindex(')')]
        f = st[st.rindex(')')+2:].split()
        tick = int(f[11]) + int(f[12])
        stt = rd(d, pid, 'status')
        def g(k):
            m = re.search(r'^%s:\s+(\d+)' % k, stt, re.M); return int(m.group(1)) if m else 0
        pss = rd(d, pid, 'pss').strip()
        r[pid] = dict(name=name, cmd=rd(d, pid, 'cmdline').strip()[:60] or '['+name+']', tick=tick,
                      cs=g('voluntary_ctxt_switches') + g('nonvoluntary_ctxt_switches'),
                      rss=g('VmRSS'), pss=int(pss) if pss.isdigit() else 0)
    return r

a, b = procs('start'), procs('end')
rows = []
for pid, e in b.items():
    s = a.get(pid)
    if not s: continue
    rows.append(((e['tick']-s['tick'])*1000//hz, (e['cs']-s['cs'])/secs, e['rss'], e['pss'], pid, e['cmd']))
rows.sort(reverse=True)
L = []
L.append('over %.0f s' % secs)
L.append('%8s %8s %8s %8s %6s  %s' % ('cpu_ms', 'cs/s', 'rss_kB', 'pss_kB', 'pid', 'command'))
for r in rows:
    if r[0] or r[1] >= 0.05 or r[3] >= 500:
        L.append('%8d %8.2f %8d %8d %6s  %s' % r)
L.append('pss total of user processes: %d kB' % sum(r[3] for r in rows))

def cpu(side):
    l = rd(out, side, 'stat').split('\n')[0].split()[1:]
    return [int(x) for x in l]
ca, cb = cpu('start'), cpu('end')
tot = sum(cb) - sum(ca); idle = (cb[3]+cb[4]) - (ca[3]+ca[4])
L.append('cpu busy: %.2f %% of all cores' % (100.0*(tot-idle)/tot if tot else 0))
def ctxt(side):
    m = re.search(r'^ctxt (\d+)', rd(out, side, 'stat'), re.M); return int(m.group(1))
L.append('context switches: %.1f /s' % ((ctxt('end')-ctxt('start'))/secs))

def irqs(side):
    r = {}
    for line in rd(out, side, 'interrupts').split('\n')[1:]:
        p = line.split()
        if not p: continue
        n = 0; i = 1
        while i < len(p) and p[i].isdigit(): n += int(p[i]); i += 1
        r[p[0].rstrip(':')] = (n, ' '.join(p[i:])[-40:])
    return r
ia, ib = irqs('start'), irqs('end')
L.append('interrupts over the window (/s):')
for k in sorted(ib, key=lambda k: -(ib[k][0]-ia.get(k, (0,))[0])):
    d = ib[k][0]-ia.get(k, (0,))[0]
    if d: L.append('  %8.1f  %-6s %s' % (d/secs, k, ib[k][1]))

L.append('meminfo (end):')
for line in rd(out, 'end', 'meminfo').split('\n'):
    if re.match(r'(MemTotal|MemFree|MemAvailable|Buffers|Cached|Shmem|Slab|AnonPages|Mapped|SwapTotal):', line): L.append('  ' + line)
L.append('modules (end):')
L += ['  ' + ' '.join(l.split()[:3]) for l in rd(out, 'end', 'modules').split('\n') if l]
for f in sorted(os.listdir(os.path.join(out, 'end'))):
    if f.startswith('cpufreq.'):
        L.append('%s (end): %s' % (f, ' '.join(rd(out, 'end', f).split()[:2])))
L.append('power (start, end):')
L += ['  ' + l for l in rd(out, 'start', 'power').split('\n') if l]
L += ['  ' + l for l in rd(out, 'end', 'power').split('\n') if l]
L.append('temps (end): ' + ' '.join(rd(out, 'end', 'temps').split()))
open(os.path.join(out, 'summary.txt'), 'w').write('\n'.join(L) + '\n')
print('\n'.join(L))
PY
