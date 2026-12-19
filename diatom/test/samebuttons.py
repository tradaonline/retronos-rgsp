# SPDX-License-Identifier: MPL-2.0
"""Same Buttons (diatom.h's diatom_input_set_same) end to end, against the
stub core: the handheld's own buttons are player 2's too, port 1 answering
as port 0, for a game played in turns on one handheld. What the core read is
written down by the stub (STUBCORE_INPUT_LOG: the frame, ports 0 to 3's
bits, then with STUBCORE_INPUT_ANALOG port 0's and port 1's left stick x),
the presses come from the desktop port's script (DIATOM_INPUT_SCRIPT).

  - Off for every game: between games SETSAME on=1 is answered SAME on=0, and
    after RUN, SAME says on=0 and port 1 never reads port 0's presses.
  - SETSAME on=1 while the game runs: SAME on=1, port 1 is given port 0's
    device (the joypad; the DualShock, 517, under RUN controller=517), once,
    and from then on port 1's buttons and left stick are port 0's, every
    frame, through the same map (SETMAP a:b: both ports read B for A).
  - SETSAME on=0: SAME on=0, and port 1 reads nothing again.
  - The phone wins: SETPLAYER2 on=1 turns it off (SAME on=0 asked after),
    port 1 is the guest's then (0 with no guest), and SETSAME on=1 while the
    guest's player 2 is on is refused, SAME on=0. Player 2 off again does not
    bring it back.
  - STOP: the next RUN starts with it off.
  - A core that says it has one port (STUBCORE_PORTS=1) cannot have it:
    SETSAME on=1 is answered on=0.

Needs build/desktop (diatom and stubcore.so) and SKIPS without it, as
check-player2 does. SDL's dummy drivers: no window, no sound. Every wait is
the wall clock's and only a wait: it ends as soon as what it waits for is
there, so a busy machine makes it longer, never a check different.

    python3 test/samebuttons.py
"""
import os, shutil, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = f"{ROOT}/build/desktop/diatom"
STUB = f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("skipped: no build/desktop/diatom and stubcore.so (make; make stub)")
    sys.exit(0)

TMP = tempfile.mkdtemp(prefix="diatom-same-")
# The stub reads RETRO_DEVICE_ID_JOYPAD_*: B 0, RIGHT 7, A 8
B, RIGHT, A = 1 << 0, 1 << 7, 1 << 8
JOYPAD, DUALSHOCK = 1, 517
FULL = 0x7fff

fails, procs = [], []
def check(name, ok, got=None):
    print(("  ok   " if ok else "  FAIL ") + name + ("" if ok else f"\n         got  {got}"))
    if not ok: fails.append(name)


class Diatom:
    """One Diatom on a socket, read a line at a time; the pad held from poll
    40 on as `script` says (each step holds its buttons from that poll)"""
    def __init__(self, tag, script, ports=None):
        self.log = f"{TMP}/{tag}.log"
        self.devlog = f"{TMP}/{tag}.devices"
        sock = f"{TMP}/{tag}.sock"
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
                   SDL_AUDIODRIVER="dummy", STUBCORE_INPUT_LOG=self.log,
                   STUBCORE_DEVICE_LOG=self.devlog, STUBCORE_INPUT_ANALOG="1",
                   DIATOM_INPUT_SCRIPT=script, DIATOM_P2_SHARE=f"{TMP}/{tag}.p2")
        env.pop("DIATOM_TEST_CLOCK", None)
        if ports is not None: env["STUBCORE_PORTS"] = str(ports)
        self.p = subprocess.Popen([BIN, "--socket", sock, "--save", TMP, "--system", TMP],
                                  env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        procs.append(self.p)
        end = time.time() + 30
        while not os.path.exists(sock) and time.time() < end:
            time.sleep(0.05)
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(sock)
        self.buf, self.got = b"", []

    def send(self, line):
        self.s.sendall((line + "\n").encode())

    def until(self, prefix, timeout=30.0):
        """The first line from now on that starts with prefix, or None"""
        end = time.time() + timeout
        self.s.settimeout(0.05)
        while time.time() < end:
            while b"\n" in self.buf:
                l, self.buf = self.buf.split(b"\n", 1)
                l = l.decode().strip()
                self.got.append(l)
                if l.startswith(prefix): return l
            try:
                d = self.s.recv(65536)
                if not d: return None
                self.buf += d
            except socket.timeout:
                pass
        return None

    def ask(self, line, prefix):
        self.send(line)
        return self.until(prefix)

    def rows(self):
        """What the core read, a frame a row: ports 0 to 3's bits, then
        port 0's and port 1's left stick x"""
        try:
            with open(self.log) as f: text = f.read()
        except OSError:
            return []
        return [tuple(int(v) for v in l.split()[1:]) for l in text.split("\n")[:-1]]

    def devices(self):
        try:
            with open(self.devlog) as f: text = f.read()
        except OSError:
            return []
        return [tuple(int(v) for v in l.split()) for l in text.split("\n") if l.strip()]

    def frames_after(self, n, count, limit=30.0):
        """Wait until the core has read the pad `count` times past row n"""
        end = time.time() + limit
        while len(self.rows()) < n + count and time.time() < end:
            time.sleep(0.02)
        return self.rows()[n:]

    def quit(self):
        try: self.send("QUIT")
        except OSError: pass
        try: self.p.wait(30)
        except subprocess.TimeoutExpired: self.p.kill()


def held_rows(rows):
    """The rows from the first that reads A on port 0 on"""
    for i, r in enumerate(rows):
        if r[0] & A: return rows[i:]
    return []


try:
    # A and RIGHT held from poll 40 on, the stick full right from poll 40
    HOLD = "40:a+right+lx=32767"
    d = Diatom("main", HOLD)
    check("READY", d.until("READY") is not None, d.got)
    check("between games SETSAME on=1 is refused: SAME on=0",
          d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=0", d.got[-3:])
    d.send(f"RUN\tcore={STUB}")
    check("the game runs", d.until("RUNNING") is not None, d.got)
    check("off by default: after RUN, SAME says on=0", d.ask("SAME", "SAME") == "SAME\ton=0", d.got[-3:])
    rows = held_rows(d.frames_after(0, 60))
    check("off, port 0 reads A and RIGHT and port 1 reads nothing",
          len(rows) > 5 and all(r[0] & (A | RIGHT) == A | RIGHT and r[1] == 0 and r[5] == 0 for r in rows),
          rows[:4])

    check("SETSAME on=1 while the game runs is answered SAME on=1",
          d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=1", d.got[-3:])
    n = len(d.rows())
    check("and gives port 1 port 0's device, the joypad", d.devices() == [(0, JOYPAD), (1, JOYPAD)],
          d.devices())
    rows = d.frames_after(n + 1, 30)
    check("from then on port 1's buttons are port 0's, every frame",
          len(rows) >= 30 and all(r[1] == r[0] and r[0] & A for r in rows), rows[:4])
    check("and its left stick is port 0's (full right)",
          len(rows) >= 30 and all(r[5] == r[4] == FULL for r in rows), [r[4:] for r in rows[:4]])
    check("ports 2 and 3 stay 0", all(r[2] == 0 and r[3] == 0 for r in rows), rows[:4])
    check("SETSAME on=1 again keeps it on", d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=1", d.got[-3:])
    check("and gives port 1 nothing more", d.devices() == [(0, JOYPAD), (1, JOYPAD)], d.devices())

    # Through the same map: A read as B on both ports
    d.send("SETMAP\tmap=a:b")
    d.ask("SAME", "SAME")
    n = len(d.rows())
    rows = d.frames_after(n + 1, 20)
    check("SETMAP a:b: both ports read B for the held A, neither A",
          len(rows) >= 20 and all(r[0] & B and r[1] & B and not r[0] & A and not r[1] & A for r in rows),
          rows[:4])
    d.send("SETMAP\tmap=")
    d.ask("SAME", "SAME")

    check("SETSAME on=0 is answered SAME on=0", d.ask("SETSAME\ton=0", "SAME") == "SAME\ton=0", d.got[-3:])
    n = len(d.rows())
    rows = d.frames_after(n + 1, 20)
    check("and port 1 reads nothing again while port 0 holds A",
          len(rows) >= 20 and all(r[0] & A and r[1] == 0 and r[5] == 0 for r in rows), rows[:4])

    # The phone wins
    check("on again", d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=1", d.got[-3:])
    check("SETPLAYER2 on=1 is taken", d.ask("SETPLAYER2\ton=1", "PLAYER2").startswith("PLAYER2\ton=1"),
          d.got[-3:])
    check("and turns Same Buttons off: SAME says on=0", d.ask("SAME", "SAME") == "SAME\ton=0", d.got[-3:])
    n = len(d.rows())
    rows = d.frames_after(n + 1, 20)
    check("port 1 is the guest's then (0, no guest), not port 0's A",
          len(rows) >= 20 and all(r[0] & A and r[1] == 0 for r in rows), rows[:4])
    check("SETSAME on=1 while the guest's player 2 is on is refused: SAME on=0",
          d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=0", d.got[-3:])
    check("player 2 off", d.ask("SETPLAYER2\ton=0", "PLAYER2") == "PLAYER2\ton=0", d.got[-3:])
    check("does not bring Same Buttons back: SAME on=0", d.ask("SAME", "SAME") == "SAME\ton=0", d.got[-3:])
    n = len(d.rows())
    rows = d.frames_after(n + 1, 20)
    check("and port 1 reads nothing", len(rows) >= 20 and all(r[1] == 0 for r in rows), rows[:4])

    # Off at every start
    check("on again before the end", d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=1", d.got[-3:])
    d.send("STOP")
    check("STOP ends the game", d.until("EXIT") is not None, d.got[-3:])
    check("between games SAME says on=0", d.ask("SAME", "SAME") == "SAME\ton=0", d.got[-3:])
    d.send(f"RUN\tcore={STUB}\tcontroller={DUALSHOCK}")
    check("the next game runs", d.until("RUNNING") is not None, d.got[-3:])
    check("and starts with it off: SAME on=0", d.ask("SAME", "SAME") == "SAME\ton=0", d.got[-3:])
    dev = len(d.devices())
    check("SETSAME on=1 under RUN controller=517", d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=1",
          d.got[-3:])
    check("gives port 1 port 0's DualShock (517), as the load gave port 0",
          d.devices()[dev - 1:] == [(0, DUALSHOCK), (1, DUALSHOCK)], d.devices())
    d.quit()

    # A core with one port
    d = Diatom("one", HOLD, ports=1)
    d.until("READY")
    d.send(f"RUN\tcore={STUB}")
    check("one port: the game runs", d.until("RUNNING") is not None, d.got)
    check("SETSAME on=1 on a core that says it has one port is refused: SAME on=0",
          d.ask("SETSAME\ton=1", "SAME") == "SAME\ton=0", d.got[-3:])
    check("and gives it no port 1", all(p != 1 for p, _ in d.devices()), d.devices())
    d.quit()
finally:
    for p in procs:
        if p.poll() is None: p.kill()
    shutil.rmtree(TMP, ignore_errors=True)

if fails:
    print(f"samebuttons: {len(fails)} FAILED")
    sys.exit(1)
print("samebuttons: all passed")
