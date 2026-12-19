"""The Microphone hotkey end to end (src/mic.h, chord.h's CHORD_MIC), against
the stub core with a microphone asked for as dsperate-lr asks for the DS's
(STUBCORE_MIC: the interface at load, the microphone opened at a frame, as a
DS game's first read of it does, and read once a frame after the pad), the
pad driven by script (DIATOM_INPUT_SCRIPT), what the core read written down
(STUBCORE_INPUT_LOG, STUBCORE_MIC_LOG).

  - Before the game listens, SELECT+Y is the game's, both buttons: the key
    is a hotkey only while a microphone is open.
  - Once it listens, SELECT+Y held is a blow: every frame from the chord
    until Y is let go (SELECT let go first or not) reads a frame of noise,
    loud (at least 60% of full scale) and moving (nearly every sample
    differs from the one before), and the game never sees that SELECT or Y.
  - Every other frame reads no samples: silence, the core's own, as with no
    microphone at all.
  - Y alone is the game's, and silent.
  - RUN hotkeys= with mic:x moves it: SELECT+X blows, SELECT+Y is the
    game's again.
  - A core that never asks for one keeps SELECT+Y as the game's.

On Diatom's test clock (port/desktop.c, DIATOM_TEST_CLOCK), a frame a poll,
as test/hotkeys.py. Needs build/desktop (diatom and stubcore.so) and SKIPS
without it, as check-proto does. SDL's dummy drivers: no window, no sound.

    python3 test/mic.py
"""
import os, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = f"{ROOT}/build/desktop/diatom"
STUB = f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("skipped: no build/desktop/diatom and stubcore.so (make; make stub)")
    sys.exit(0)

TMP = tempfile.mkdtemp(prefix="diatom-mic-")
# The stub reads RETRO_DEVICE_ID_JOYPAD_*: Y 1, SELECT 2, X 9
Y, SEL, X = 1 << 1, 1 << 2, 1 << 9
LOUD = 32767 * 6 // 10

fails = []
def check(name, ok, got=None):
    print(("  ok   " if ok else "  FAIL ") + name + ("" if ok else f"\n         got  {got}"))
    if not ok: fails.append(name)

def lines(path):
    try:
        with open(path) as f: return f.read().splitlines()
    except OSError: return []

def play(tag, script, nframes, mic_at=None, run_extra=""):
    """One game of the stub, `nframes` polls of `script`: the pad as the
    game read it a frame, and the microphone's frames {frame: (n, peak,
    moves, sum)}, None before it is open"""
    sock, log, mlog = f"{TMP}/{tag}.sock", f"{TMP}/{tag}.log", f"{TMP}/{tag}.mic"
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIODRIVER="dummy", DIATOM_TEST_CLOCK="0", DIATOM_INPUT_SCRIPT=script,
               STUBCORE_INPUT_LOG=log, STUBCORE_MIC_LOG=mlog)
    if mic_at is not None: env["STUBCORE_MIC"] = str(mic_at)
    p = subprocess.Popen([BIN, "--socket", sock, "--save", TMP, "--system", TMP], env=env,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    end = time.time() + 30
    while not os.path.exists(sock) and time.time() < end:
        time.sleep(0.05)
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(sock)
    s.settimeout(0.05)
    got, buf = [], b""
    def pump(seconds, until=None):
        nonlocal buf
        end = time.time() + seconds
        while time.time() < end and not (until and any(l.startswith(until) for l in got)):
            try:
                d = s.recv(65536)
                if not d: return
                buf += d
            except socket.timeout:
                pass
            while b"\n" in buf:
                l, buf = buf.split(b"\n", 1)
                got.append(l.decode().strip())
                if got[-1].startswith("PAUSED"): s.sendall(b"RESUME\n")
    pump(30, "READY")
    s.sendall(f"RUN\tcore={STUB}{run_extra}\n".encode())
    end = time.time() + 90
    while len(lines(log)) < nframes and time.time() < end:
        pump(0.2)
    s.sendall(b"STOP\n")
    pump(30, "EXIT")
    s.sendall(b"QUIT\n")
    try: p.wait(30)
    except subprocess.TimeoutExpired: p.kill()
    pad = [int(l.split()[1]) for l in lines(log)]
    mic = {}
    for l in lines(mlog):
        f = l.split()
        mic[int(f[0])] = None if f[1] == "-" else tuple(map(int, f[1:]))
    return pad, mic

def heard(mic):
    """The frames that read samples"""
    return sorted(f for f, m in mic.items() if m and m[0] > 0)

# SELECT+Y at 40 (before the game listens, at 100), held at 150 with SELECT
# let go at 158 and Y at 170, Y alone at 200, a quick SELECT+Y at 230
SCRIPT = ";".join(["40:select", "43:select+y", "49:select", "52:",
                   "150:select", "153:select+y", "158:y", "170:",
                   "200:y", "206:",
                   "230:select", "232:select+y", "233:select", "235:"])
pad, mic = play("mic", SCRIPT, 280, mic_at=100)
check("the core read the pad and the microphone", len(pad) >= 270 and len(mic) >= 270, (len(pad), len(mic)))
check("before the game listens, no microphone is open", all(mic.get(f) is None for f in range(0, 98)),
      [(f, mic.get(f)) for f in range(0, 100) if mic.get(f) is not None][:3])
check("and SELECT+Y is the game's, both buttons", any(pad[f] & SEL and pad[f] & Y for f in range(43, 49)),
      pad[40:52])
h = heard(mic)
blow = [f for f in h if 140 <= f < 190]
check("once it listens, SELECT+Y held is heard from the chord until Y is let go, SELECT let go "
      "on the way (17 frames, 153 to 169, give or take a frame)",
      blow and 15 <= len(blow) <= 19 and blow == list(range(blow[0], blow[-1] + 1)) and
      abs(blow[0] - 153) <= 2 and abs(blow[-1] - 169) <= 2, blow)
check("each of those frames a frame of samples at 48 kHz (801), loud and moving",
      blow and all(mic[f][0] == 801 and mic[f][1] >= LOUD and mic[f][2] >= mic[f][0] * 9 // 10 for f in blow),
      [mic[f] for f in blow][:4])
check("and never the same frame twice", len({mic[f] for f in blow}) == len(blow), [mic[f] for f in blow][:4])
check("the game never sees that SELECT or Y", blow and not any(pad[f] & (SEL | Y) for f in range(150, 171)),
      pad[148:172])
quiet = [f for f, m in mic.items() if m is not None and f not in h]
check("every other frame, from the open on, reads no samples: silence",
      quiet and all(mic[f] == (0, 0, 0, 0) for f in quiet) and len(quiet) + len(h) >= 170, quiet[:5])
check("Y alone is the game's, and silent", any(pad[f] & Y and not pad[f] & SEL for f in range(200, 206)) and
      not any(f in h for f in range(198, 210)), pad[198:208])
tap = [f for f in h if 225 <= f < 245]
check("a quick SELECT+Y is heard for as long as Y was down", 1 <= len(tap) <= 3, tap)
check("nothing heard but those", set(h) == set(blow) | set(tap), h)

# mic:x from the launcher: SELECT+X blows, SELECT+Y the game's again
SCRIPT_X = ";".join(["60:select", "63:select+x", "70:", "100:select", "103:select+y", "108:"])
pad, mic = play("micx", SCRIPT_X, 130, mic_at=20, run_extra="\thotkeys=save:r1,load:l1,mic:x")
h = heard(mic)
check("hotkeys= mic:x: SELECT+X is heard", h and all(60 <= f <= 72 for f in h) and len(h) >= 5, h)
check("and the game never sees that X", not any(pad[f] & X for f in range(60, 72)), pad[58:72])
check("SELECT+Y is the game's again, both, and silent",
      any(pad[f] & SEL and pad[f] & Y for f in range(103, 108)) and not any(f in h for f in range(100, 110)),
      pad[100:110])

# A core that never asks for a microphone: SELECT+Y the game's, as ever
pad, mic = play("nomic", "40:select;43:select+y;49:", 70)
check("a core with no microphone: SELECT+Y is the game's, both", any(pad[f] & SEL and pad[f] & Y for f in range(43, 49)),
      pad[40:50])

if fails:
    print(f"FAIL: {len(fails)} microphone check(s)")
    sys.exit(1)
print("ok: the Microphone hotkey, held, is a blow a listening core hears, and silence otherwise")
