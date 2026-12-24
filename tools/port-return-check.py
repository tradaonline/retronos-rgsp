#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""check-port-return: out of a port, the launcher is back on Ports, on the
port, also where its own folder is the system image (src/place.c, P_STATE).

2026-12-24, on the Smart Pro S: out of a GBA game the launcher was on the GBA,
out of a port on the NES. A Diatom game leaves the launcher running; for a
port it exits, and the next one reads its place from .last. That was in
P_ROOT, which the Smart Pro S and the RG SP mount read-only (their root
squashfs): it was never written, and the start fell to the first system.

The real host launcher, on a card whose ZyperOS folder is read-only, its place
kept in the userdata folder (ZYPEROS_STATE, as those two handhelds'
P_STATE): started on a port, it exits with the request written; the next one
answers `status` on its socket with the Ports shelf's games. The same for a
port's shelf that is not the first, with another startup system chosen."""
import importlib.util
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('recents', HERE / 'recents-played-check.py')
R = importlib.util.module_from_spec(spec)
spec.loader.exec_module(R)


def status(env):
    """A launcher started as launch.sh does, and its answer to `status`"""
    sock = Path(env['ZYPEROS_CTL_DIR'], 'ctl.sock')
    sock.unlink(missing_ok=True)
    p = subprocess.Popen([str(R.BIN)], env=env, cwd=R.ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        end = time.monotonic() + 20
        while time.monotonic() < end and p.poll() is None:
            try:
                with socket.socket(socket.AF_UNIX) as s:
                    s.settimeout(5)
                    s.connect(str(sock))
                    s.sendall(b'status\n')
                    return s.recv(2000).decode().strip()
            except OSError:
                time.sleep(0.05)
        return f'no answer (exit {p.poll()})'
    finally:
        p.kill()
        p.wait()


def main():
    with tempfile.TemporaryDirectory(prefix='port-return-') as tmp:
        base, env, flags = R.make_card(Path(tmp) / 'card')
        root = Path(env['ZYPEROS_ROOT'])
        env['ZYPEROS_STATE'] = env['ZYPEROS_USERDATA']
        root.chmod(0o555)
        try:
            for start in ('', 'SNES'):
                R.run(env, '--set', f'startup_system={start}')
                Path(env['ZYPEROS_STATE'], '.last').unlink(missing_ok=True)
                before = status(env)
                R.check('Ports' not in before, f'startup_system={start!r}: not on Ports before ({before})')
                R.autolaunch(env, 'PRT', 'Stardew Valley.sh')
                R.check((flags / 'zyperos_port').exists(), 'the port handed over')
                got = status(env)
                R.check('screen=games' in got and 'name=Ports' in got, f'back on Ports ({got})')
                last = Path(env['ZYPEROS_STATE'], '.last')
                R.check(last.exists() and last.read_text().splitlines()[:2] == ['PRT', 'Stardew Valley.sh'],
                        'on the port itself')
        finally:
            root.chmod(0o755)
    if R.fails:
        print(f'check-port-return: {len(R.fails)} failed')
        return 1
    print('ok: out of a port, back on Ports, with the launcher\'s folder read-only')
    return 0


if __name__ == '__main__':
    sys.exit(main())
