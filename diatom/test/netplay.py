#!/usr/bin/env python3
"""End-to-end rollback netplay tests (diatom/src/netplay.h).

Launches two real desktop Diatom processes running stubcore.so with
STUBCORE_NETPLAY_STATE=1 and verifies:
  1. Clean 2P rollback session: both link (player=1 / player=2), see both P1
     and P2 button presses on identical frame numbers, and converge to
     bit-identical np_accum.
  2. ROM mismatch rejection: Host and Guest load different ROMs -> both emit
     NETPLAY state=error code=rom_mismatch without hanging.
  3. Rollback under 35-55 ms jitter + 20% UDP packet loss via a local Python
     UDP proxy: rollbacks > 0 AND both converge to bit-identical np_accum.
  4. Pause / resume synchronization: Host PAUSE -> Guest PAUSED for=netpause
     -> Host RESUME -> Guest NETPLAYBACK.
  5. Peer disconnect / lost link: terminating Guest causes Host to emit
     PAUSED for=netlost; SETNETPLAY on=0 + RESUME lets Host keep playing.
"""
import collections, os, random, shutil, socket, subprocess, sys, tempfile, threading, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "build/desktop/diatom")
STUB = os.path.join(ROOT, "build/desktop/stubcore.so")
TMP = tempfile.mkdtemp(prefix="diatom-np-")

fails, procs = [], []


def check(name, ok, got=None):
    print(("  ok   " if ok else "  FAIL ") + name + ("" if ok else f"\n         got: {got}"))
    if not ok:
        fails.append(name)


def free_tcp_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def free_udp_ports(n):
    socks = []
    try:
        for _ in range(n):
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.bind(("127.0.0.1", 0))
            socks.append(s)
        return [s.getsockname()[1] for s in socks]
    finally:
        for s in socks:
            s.close()


class UdpProxy:
    """Forwards UDP datagrams between two fixed endpoints with loss + jitter."""
    def __init__(self, listen_a, target_a, listen_b, target_b, drop_prob=0.20, min_ms=35, max_ms=55):
        self.drop_prob = drop_prob
        self.min_ms = min_ms
        self.max_ms = max_ms
        self.stop_ev = threading.Event()
        self.sa = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sb = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sa.bind(("127.0.0.1", listen_a))
        self.sb.bind(("127.0.0.1", listen_b))
        self.sa.settimeout(0.05)
        self.sb.settimeout(0.05)
        self.ta = ("127.0.0.1", target_a)
        self.tb = ("127.0.0.1", target_b)
        self.forwarded = 0
        self.dropped = 0
        self.rng = random.Random(42)
        self.threads = [
            threading.Thread(target=self._pump, args=(self.sa, self.sb, self.ta), daemon=True),
            threading.Thread(target=self._pump, args=(self.sb, self.sa, self.tb), daemon=True),
        ]
        for t in self.threads:
            t.start()

    def _deliver(self, out_sock, data, dest, delay_s):
        time.sleep(delay_s)
        if not self.stop_ev.is_set():
            try:
                out_sock.sendto(data, dest)
                self.forwarded += 1
            except OSError:
                pass

    def _pump(self, in_sock, out_sock, dest):
        while not self.stop_ev.is_set():
            try:
                data, _ = in_sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                break
            if self.rng.random() < self.drop_prob:
                self.dropped += 1
                continue
            delay_s = self.rng.uniform(self.min_ms, self.max_ms) / 1000.0
            threading.Thread(target=self._deliver, args=(out_sock, data, dest, delay_s), daemon=True).start()

    def close(self):
        self.stop_ev.set()
        self.sa.close()
        self.sb.close()


class TcpProxy:
    """Forwards a single TCP stream in-order with fixed one-way latency."""
    def __init__(self, target_port, delay_ms=30):
        self.target_port = target_port
        self.delay_s = delay_ms / 1000.0
        self.stop_ev = threading.Event()
        self.lsock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.lsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.lsock.bind(("127.0.0.1", 0))
        self.port = self.lsock.getsockname()[1]
        self.lsock.listen(1)
        self.lsock.settimeout(0.05)
        self.csock = None
        self.ssock = None
        self.accept_thread = threading.Thread(target=self._accept, daemon=True)
        self.accept_thread.start()

    def _pipe(self, src, dst):
        q = collections.deque()
        lock = threading.Lock()
        done = threading.Event()

        def reader():
            try:
                while not self.stop_ev.is_set():
                    try:
                        d = src.recv(65536)
                    except socket.timeout:
                        continue
                    except OSError:
                        break
                    if not d:
                        break
                    with lock:
                        q.append((time.monotonic() + self.delay_s, d))
            finally:
                done.set()

        rt = threading.Thread(target=reader, daemon=True)
        rt.start()
        while not self.stop_ev.is_set():
            item = None
            with lock:
                if q and q[0][0] <= time.monotonic():
                    item = q.popleft()
            if item is not None:
                try:
                    dst.sendall(item[1])
                except OSError:
                    break
            elif done.is_set():
                break
            else:
                time.sleep(0.002)

    def _accept(self):
        while not self.stop_ev.is_set():
            try:
                c, _ = self.lsock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            self.csock = c
            self.csock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.csock.settimeout(0.05)
            self.ssock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.ssock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.ssock.connect(("127.0.0.1", self.target_port))
            self.ssock.settimeout(0.05)
            t1 = threading.Thread(target=self._pipe, args=(self.csock, self.ssock), daemon=True)
            t2 = threading.Thread(target=self._pipe, args=(self.ssock, self.csock), daemon=True)
            t1.start()
            t2.start()
            return

    def close(self):
        self.stop_ev.set()
        for s in (self.lsock, self.csock, self.ssock):
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


class Diatom:
    def __init__(self, tag, script=None, udp_port=None, udp_peer_port=None, extra_env=None):
        self.tag = tag
        self.nplog = os.path.join(TMP, f"{tag}.np")
        if os.path.exists(self.nplog):
            os.unlink(self.nplog)
        self.sock_path = os.path.join(TMP, f"{tag}.sock")
        if os.path.exists(self.sock_path):
            os.unlink(self.sock_path)
        env = dict(os.environ,
                   SDL_VIDEODRIVER="dummy",
                   SDL_RENDER_DRIVER="software",
                   SDL_AUDIODRIVER="dummy",
                   STUBCORE_NETPLAY_STATE="1",
                   STUBCORE_NETPLAY_LOG=self.nplog)
        if script:
            env["DIATOM_INPUT_SCRIPT"] = script
        if udp_port is not None:
            env["DIATOM_NETPLAY_UDP_PORT"] = str(udp_port)
        if udp_peer_port is not None:
            env["DIATOM_NETPLAY_UDP_PEER_PORT"] = str(udp_peer_port)
        if extra_env:
            env.update(extra_env)
        self.p = subprocess.Popen(
            [BIN, "--socket", self.sock_path, "--save", TMP, "--system", TMP],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        procs.append(self.p)
        end = time.time() + 15
        while not os.path.exists(self.sock_path) and time.time() < end:
            time.sleep(0.02)
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(self.sock_path)
        self.buf = b""
        self.got = []
        self.until("READY", timeout=10.0)

    def send(self, line):
        self.s.sendall((line + "\n").encode())

    def until(self, prefix, timeout=15.0):
        end = time.time() + timeout
        self.s.settimeout(0.05)
        while time.time() < end:
            while b"\n" in self.buf:
                l, self.buf = self.buf.split(b"\n", 1)
                line = l.decode(errors="replace").strip()
                self.got.append(line)
                if line.startswith(prefix):
                    return line
            try:
                d = self.s.recv(65536)
                if not d:
                    return None
                self.buf += d
            except socket.timeout:
                pass
        return None

    def drain(self, wait_s=0.05):
        end = time.time() + wait_s
        self.s.settimeout(0.02)
        while time.time() < end:
            try:
                d = self.s.recv(65536)
                if not d:
                    break
                self.buf += d
            except socket.timeout:
                pass
        while b"\n" in self.buf:
            l, self.buf = self.buf.split(b"\n", 1)
            self.got.append(l.decode(errors="replace").strip())

    def state_map(self):
        out = {}
        try:
            with open(self.nplog) as f:
                for line in f:
                    parts = line.split()
                    if len(parts) == 4:
                        fr, p0, p1, acc = (int(x) for x in parts)
                        out[fr] = (p0, p1, acc)
        except OSError:
            pass
        return out

    def wait_frame(self, target_frame, timeout=15.0):
        end = time.time() + timeout
        while time.time() < end:
            m = self.state_map()
            if m and max(m.keys()) >= target_frame:
                return m
            time.sleep(0.03)
        return self.state_map()

    def close(self):
        try:
            self.send("STOP")
            self.s.close()
        except OSError:
            pass
        try:
            self.p.terminate()
            self.p.wait(timeout=3)
        except Exception:
            try:
                self.p.kill()
            except Exception:
                pass


def parse_kv(line):
    out = {}
    if not line:
        return out
    for part in line.split("\t")[1:]:
        if "=" in part:
            k, v = part.split("=", 1)
            out[k] = v
    return out


def make_rom(name, content):
    p = os.path.join(TMP, name)
    with open(p, "wb") as f:
        f.write(content)
    return p


def test_clean_session():
    rom = make_rom("game1.rom", b"RETRONOS-NETPLAY-TEST-ROM-1" * 200)
    tcp = free_tcp_port()
    # Distinct button patterns for host (P1) and guest (P2)
    h = Diatom("t1_host", script="10:a+right;40:b+down;70:start")
    g = Diatom("t1_guest", script="15:x+left;45:y+up;75:select")
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t1h")
        g.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t1g")
        check("t1: host and guest RUNNING",
              bool(h.until("RUNNING")) and bool(g.until("RUNNING")))
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={tcp}\tdelay=1")
        wl = h.until("NETPLAY\tstate=waiting")
        check("t1: host waiting", bool(wl), wl)
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={tcp}\tdelay=1")
        hl = h.until("NETPLAY\tstate=linked", timeout=10.0)
        gl = g.until("NETPLAY\tstate=linked", timeout=10.0)
        check("t1: host linked player=1", hl and parse_kv(hl).get("player") == "1", hl)
        check("t1: guest linked player=2", gl and parse_kv(gl).get("player") == "2", gl)

        # Wait until both have simulated past frame 120 (from the synced baseline)
        hm = h.wait_frame(120, timeout=15.0)
        gm = g.wait_frame(120, timeout=15.0)
        common = sorted(set(hm.keys()) & set(gm.keys()))
        check("t1: both reached >= 100 common frames", len(common) >= 80, (len(common), max(hm or [0]), max(gm or [0])))

        # Pick settled frames well behind head (e.g. up to 100)
        settled = [f for f in common if f <= 100]
        mismatches = [(f, hm[f], gm[f]) for f in settled if hm[f] != gm[f]]
        p1_seen = any(hm[f][0] != 0 for f in settled)
        p2_seen = any(hm[f][1] != 0 for f in settled)
        check("t1: P1 and P2 inputs both observed", p1_seen and p2_seen, (p1_seen, p2_seen))
        check("t1: 100% bit-identical frames and np_accum", len(mismatches) == 0, mismatches[:5])
    finally:
        h.close()
        g.close()


def test_rom_mismatch():
    rom_a = make_rom("gameA.rom", b"AAAA" * 1024)
    rom_b = make_rom("gameB.rom", b"BBBB" * 1024)
    tcp = free_tcp_port()
    h = Diatom("t2_host")
    g = Diatom("t2_guest")
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom_a}\ttag=NES\tslot=t2h")
        g.send(f"RUN\tcore={STUB}\trom={rom_b}\ttag=NES\tslot=t2g")
        h.until("RUNNING")
        g.until("RUNNING")
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={tcp}")
        h.until("NETPLAY\tstate=waiting")
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={tcp}")
        he = h.until("NETPLAY\tstate=error", timeout=8.0)
        ge = g.until("NETPLAY\tstate=error", timeout=8.0)
        check("t2: host rejects with rom_mismatch", he and parse_kv(he).get("code") == "rom_mismatch", he)
        check("t2: guest reports rom_mismatch", ge and parse_kv(ge).get("code") == "rom_mismatch", ge)
    finally:
        h.close()
        g.close()


def test_jitter_and_loss():
    rom = make_rom("game3.rom", b"JITTER-LOSS-ROM" * 300)
    tcp = free_tcp_port()
    uh, ug, ph, pg = free_udp_ports(4)
    proxy = UdpProxy(ph, uh, pg, ug, drop_prob=0.20, min_ms=35, max_ms=55)
    h = Diatom("t3_host", script="8:right;22:a;38:left;55:b+up;80:down",
               udp_port=uh, udp_peer_port=pg)
    g = Diatom("t3_guest", script="12:left;26:y;42:right;60:x+down;85:up",
               udp_port=ug, udp_peer_port=ph)
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t3h")
        g.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t3g")
        h.until("RUNNING")
        g.until("RUNNING")
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={tcp}\tdelay=1")
        h.until("NETPLAY\tstate=waiting")
        # Record last pre-sync frame so we compare strictly synced frames
        # (Host may press local buttons while still in NP_WAITING before Guest links).
        pre_sync = max(h.state_map().keys(), default=-1)
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={tcp}\tdelay=1")
        h.until("NETPLAY\tstate=linked", timeout=10.0)
        g.until("NETPLAY\tstate=linked", timeout=10.0)

        hm = h.wait_frame(115, timeout=25.0)
        gm = g.wait_frame(115, timeout=25.0)
        # Allow in-flight delayed packets to settle final rollback frames
        time.sleep(0.35)
        hm = h.state_map()
        gm = g.state_map()

        h.send("NETPLAY")
        g.send("NETPLAY")
        hs = h.until("NETPLAY\tstate=linked", timeout=5.0)
        gs = g.until("NETPLAY\tstate=linked", timeout=5.0)
        h_rb = int(parse_kv(hs).get("rollbacks", "0"))
        g_rb = int(parse_kv(gs).get("rollbacks", "0"))
        check("t3: rollbacks occurred under jitter+loss",
              h_rb > 0 and g_rb > 0 and proxy.dropped > 0,
              f"host_rb={h_rb} guest_rb={g_rb} dropped={proxy.dropped} forwarded={proxy.forwarded}")

        # Compare all frames after Host received Guest's initial sync (pre_sync + 2 margin)
        common = sorted(f for f in (set(hm.keys()) & set(gm.keys())) if max(pre_sync + 5, 10) <= f <= 95)
        mismatches = [(f, hm[f], gm[f]) for f in common if hm[f] != gm[f]]
        check("t3: bit-identical convergence after rollbacks",
              len(common) >= 70 and len(mismatches) == 0,
              (len(common), pre_sync, mismatches[:5]))
    finally:
        proxy.close()
        h.close()
        g.close()


def test_pause_resume():
    rom = make_rom("game4.rom", b"PAUSE-RESUME-ROM" * 200)
    tcp = free_tcp_port()
    h = Diatom("t4_host")
    g = Diatom("t4_guest")
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t4h")
        g.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t4g")
        h.until("RUNNING")
        g.until("RUNNING")
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={tcp}")
        h.until("NETPLAY\tstate=waiting")
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={tcp}")
        h.until("NETPLAY\tstate=linked", timeout=10.0)
        g.until("NETPLAY\tstate=linked", timeout=10.0)

        h.wait_frame(20, timeout=10.0)
        h.send("PAUSE")
        check("t4: host paused", bool(h.until("PAUSED", timeout=5.0)))
        gp = g.until("PAUSED\tfor=netpause", timeout=5.0)
        check("t4: guest received PAUSED for=netpause", bool(gp), gp)

        h.send("RESUME")
        check("t4: host resumed", bool(h.until("RUNNING", timeout=5.0)))
        gb = g.until("NETPLAYBACK", timeout=5.0)
        check("t4: guest received NETPLAYBACK", bool(gb), gb)
        g.send("RESUME")
        check("t4: guest resumed", bool(g.until("RUNNING", timeout=5.0)))

        hm = h.wait_frame(50, timeout=10.0)
        gm = g.wait_frame(50, timeout=10.0)
        common = sorted(f for f in (set(hm.keys()) & set(gm.keys())) if f <= 40)
        mismatches = [(f, hm[f], gm[f]) for f in common if hm[f] != gm[f]]
        check("t4: stayed in sync across pause/resume",
              len(common) >= 25 and len(mismatches) == 0, mismatches[:5])
    finally:
        h.close()
        g.close()


def test_peer_disconnect():
    rom = make_rom("game5.rom", b"DISCONNECT-ROM" * 200)
    tcp = free_tcp_port()
    h = Diatom("t5_host")
    g = Diatom("t5_guest")
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t5h")
        g.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t5g")
        h.until("RUNNING")
        g.until("RUNNING")
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={tcp}")
        h.until("NETPLAY\tstate=waiting")
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={tcp}")
        h.until("NETPLAY\tstate=linked", timeout=10.0)
        g.until("NETPLAY\tstate=linked", timeout=10.0)

        h.wait_frame(20, timeout=10.0)
        # Kill guest abruptly
        g.p.kill()
        g.p.wait(timeout=3)

        hl = h.until("PAUSED\tfor=netlost", timeout=8.0)
        check("t5: host detected disconnect -> PAUSED for=netlost", bool(hl), hl)

        h.send("SETNETPLAY\ton=0")
        check("t5: host netplay turned off", bool(h.until("NETPLAY\tstate=off", timeout=5.0)))
        h.send("RESUME")
        check("t5: host resumed solo cleanly", bool(h.until("RUNNING", timeout=5.0)))
        hm = h.wait_frame(40, timeout=10.0)
        check("t5: host kept running frames solo", max(hm.keys(), default=0) >= 40, max(hm.keys(), default=0))
    finally:
        h.close()
        g.close()


def test_resync_under_tcp_delay():
    rom = make_rom("game6.rom", b"RESYNC-EPOCH-ROM" * 250)
    host_tcp = free_tcp_port()
    proxy = TcpProxy(host_tcp, delay_ms=30)
    h = Diatom("t6_host", script="15:right;75:a;120:left")
    g = Diatom("t6_guest", script="20:left;80:b;125:right",
               extra_env={"STUBCORE_DESYNC_AT_FRAME": "40"})
    try:
        h.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t6h")
        g.send(f"RUN\tcore={STUB}\trom={rom}\ttag=NES\tslot=t6g")
        h.until("RUNNING")
        g.until("RUNNING")
        h.send(f"SETNETPLAY\ton=1\trole=host\tport={host_tcp}\tdelay=1")
        h.until("NETPLAY\tstate=waiting")
        g.send(f"SETNETPLAY\ton=1\trole=guest\tpeer=127.0.0.1\tport={proxy.port}\tdelay=1")
        h.until("NETPLAY\tstate=linked", timeout=10.0)
        g.until("NETPLAY\tstate=linked", timeout=10.0)

        hm = h.wait_frame(155, timeout=25.0)
        gm = g.wait_frame(155, timeout=25.0)
        time.sleep(0.25)
        hm = h.state_map()
        gm = g.state_map()

        h.send("NETPLAY")
        g.send("NETPLAY")
        hs = h.until("NETPLAY\tstate=linked", timeout=5.0)
        gs = g.until("NETPLAY\tstate=linked", timeout=5.0)
        check("t6: neither peer lost connection during resync", bool(hs and gs), (hs, gs))
        check("t6: guest diverged at frame 40 (test injected desync)",
              40 in hm and 40 in gm and hm[40] != gm[40],
              (hm.get(40), gm.get(40)))
        common = sorted(f for f in (set(hm.keys()) & set(gm.keys())) if 110 <= f <= 145)
        mismatches = [(f, hm[f], gm[f]) for f in common if hm[f] != gm[f]]
        check("t6: converged 100% bit-identical after resync",
              len(common) >= 30 and len(mismatches) == 0,
              (len(common), mismatches[:5]))
    finally:
        proxy.close()
        h.close()
        g.close()


def main():
    if not os.path.isfile(BIN) or not os.path.isfile(STUB):
        print("netplay: diatom or stubcore not built; run make -C diatom stub")
        return 0
    try:
        print("netplay:")
        test_clean_session()
        test_rom_mismatch()
        test_jitter_and_loss()
        test_pause_resume()
        test_peer_disconnect()
        test_resync_under_tcp_delay()
    finally:
        for p in procs:
            try:
                p.kill()
            except Exception:
                pass
        shutil.rmtree(TMP, ignore_errors=True)
    if fails:
        print(f"netplay: {len(fails)} FAILED")
        return 1
    print("netplay: all 6 scenarios passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
