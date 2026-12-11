#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""check-tour-chords: MENU's two chords in the tutorial (src/tour.c, src/
menukeys.h) as a player meets them, on every handheld, in desk mode (src/
device/desk.h) in SDL's dummy window, over its control socket.

Settings says "Press MENU for settings" and, in its note, that MENU+L1
takes a screenshot. MENU+L1 there is MENU pressed too: the screenshot is
saved on the card and the step lands, as MENU alone does (the Brick test of
1.1.1-rc.3: the shot was taken and the tutorial stayed on Settings, as a
chord leaves no MENU press of its own). MENU alone still lands it. Lock the
Screen's MENU+L2 is its press and locks only the stage, and SELECT+START
held opens it. build-native/zyperos must be built (make native)."""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build-native/zyperos'
# Every handheld in config/handhelds (tools/handhelds.py)
sys.path.insert(0, str(ROOT / 'tools'))
from handhelds import ids  # noqa: E402
DEVICES = tuple(ids())


def ask(sock, line, timeout=10):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(str(sock))
    s.sendall((line + '\n').encode())
    s.shutdown(socket.SHUT_WR)
    out = b''
    while True:
        b = s.recv(4096)
        if not b:
            break
        out += b
    return json.loads(out.decode() or '{}')


def until(get, ok, secs=5.0):
    end = time.time() + secs
    got = get()
    while not ok(got) and time.time() < end:
        time.sleep(0.1)
        got = get()
    return got


def card(base):
    for d in ('ZyperOS', 'Roms', 'userdata', 'shared', 'web'):
        (base / d).mkdir(parents=True)
    sfc = [l for l in (ROOT / 'config/systems.cfg').read_text().splitlines()
           if l.startswith('sys|') and l.split('|')[4] == 'SFC']
    (base / 'ZyperOS/systems.cfg').write_text(sfc[0] + '\n')
    (base / 'ZyperOS/system-icons').symlink_to(ROOT / 'res/system-icons', target_is_directory=True)
    folder = base / 'Roms' / sfc[0].split('|')[2]
    folder.mkdir(parents=True)
    (folder / 'Alpha.sfc').touch()
    return dict(os.environ, ZYPEROS_ROOT=str(base / 'ZyperOS'), ZYPEROS_CARD=str(base),
                ZYPEROS_ROMS=str(base / 'Roms'), ZYPEROS_USERDATA=str(base / 'userdata'),
                ZYPEROS_SHARED=str(base / 'shared'), ZYPEROS_WEB=str(base / 'web'),
                ZYPEROS_FONT=str(ROOT / 'res/fonts/menu.ttf'))


def chord(sock, key):
    """MENU held, `key` tapped under it, MENU let go"""
    ask(sock, 'press menu')
    time.sleep(0.2)
    ask(sock, f'tap {key} 40')
    time.sleep(0.2)
    ask(sock, 'release menu')


def run(device, tmp, menu_alone):
    """The tutorial on `device` from its start to Select, its results as
    (ok, what) pairs. `menu_alone`: Settings landed with MENU alone, not
    with its screenshot's chord."""
    res = []

    def check(ok, what):
        res.append((bool(ok), f'{device}: {what}'))

    base = tmp / f'{device}-{"menu" if menu_alone else "chord"}'
    env = card(base)
    subprocess.run([str(BINARY), '--set', 'tour.done=0'], env=env, check=True, stdout=subprocess.DEVNULL)
    sock = Path(tempfile.gettempdir()) / f'zyperos-tchk-{os.getpid()}-{device[:3]}{int(menu_alone)}.sock'
    if sock.exists():
        sock.unlink()
    (tmp / f'{base.name}-flags').mkdir()
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', ZYPEROS_DESK_FORCE='1',
               ZYPEROS_DESK_SOCK=str(sock), ZYPEROS_FLAG_DIR=str(tmp / f'{base.name}-flags'),
               ZYPEROS_CTL_DIR=str(tmp / f'{base.name}-ctl'))
    env.pop('ZYPEROS_HEADLESS', None)
    logfile = tmp / f'{base.name}.log'
    log = open(logfile, 'w')
    p = subprocess.Popen([str(BINARY), '--device', device], env=env, stdout=log, stderr=subprocess.STDOUT)
    shots = base / 'Screenshots/Retronos'

    def step():
        said = [l for l in logfile.read_text().splitlines() if l.startswith('tour: the ') and l.endswith(' step')]
        return said[-1][len('tour: the '):-len(' step')] if said else None

    def to(name, secs=4.0):
        return until(step, lambda s: s == name, secs)

    try:
        for _ in range(200):
            if sock.exists() or p.poll() is not None:
                break
            time.sleep(0.05)
        check(sock.exists(), 'the tutorial\'s control socket is up')
        if not sock.exists():
            return res, logfile.read_text()
        time.sleep(1.0)
        for key, then in (('a', 'welcome'), ('a', 'move'), ('right', None), ('left', 'a'), ('a', 'b'),
                          ('b', 'x'), ('x', 'y'), ('y', 'menu')):
            ask(sock, f'tap {key} 40')
            if then:
                to(then)
            time.sleep(0.35)
        check(step() == 'menu', f'pressed through to Settings ({step()})')
        time.sleep(0.4)
        if menu_alone:
            ask(sock, 'tap menu 40')
            check(to('quit') == 'quit', f'MENU alone lands Settings ({step()})')
            check(not shots.is_dir() or not list(shots.glob('*.png')), 'and takes no screenshot')
            return res, logfile.read_text()
        chord(sock, 'l1')
        got = until(lambda: sorted(shots.glob('ZyperOS *.png')) if shots.is_dir() else [], lambda l: l, 6.0)
        check(len(got) == 1, f'MENU+L1 in Settings saves the screenshot ({[g.name for g in got]})')
        check(to('quit') == 'quit', f'and lands Settings, as MENU is pressed with it ({step()})')
        if step() == 'menu':
            # on to the lock's lesson all the same, to see it
            ask(sock, 'tap menu 40')
            to('quit')
        time.sleep(0.4)
        ask(sock, 'tap menu 40')
        time.sleep(0.4)
        ask(sock, 'tap x 40')
        check(to('lock') == 'lock', f'Leave a Game, MENU and X, then Lock the Screen ({step()})')
        time.sleep(0.4)
        chord(sock, 'l2')
        check(to('unlock') == 'unlock', f'MENU+L2 is Lock the Screen\'s press ({step()})')
        check(not any(l.startswith('lock: ') for l in logfile.read_text().splitlines()),
              'and locks only the stage: the launcher\'s lock never comes')
        time.sleep(0.5)
        ask(sock, 'press select+start')
        time.sleep(2.4)
        ask(sock, 'release select+start')
        check(to('select') == 'select', f'SELECT+START held opens it, Select comes ({step()})')
        return res, logfile.read_text()
    finally:
        try:
            ask(sock, 'quit')
            p.wait(timeout=10)
        except Exception:
            pass
        if p.poll() is None:
            p.kill()
            p.wait()
        log.close()
        if sock.exists():
            sock.unlink()


def main():
    if not BINARY.is_file():
        print('check-tour-chords: build-native/zyperos missing (make native)')
        return 1
    tmp = Path(tempfile.mkdtemp(prefix='zyperos-tchk-'))
    runs = [(d, False) for d in DEVICES] + [('brick', True)]
    fails = 0
    try:
        with ThreadPoolExecutor(max_workers=len(runs)) as ex:
            done = list(ex.map(lambda r: run(r[0], tmp, r[1]), runs))
        for res, log in done:
            bad = [w for ok, w in res if not ok]
            for ok, what in res:
                print(f'  {"ok  " if ok else "FAIL"} {what}')
            if bad:
                fails += len(bad)
                print(log[-2000:])
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f'tour-chords: {"all passed" if not fails else f"{fails} failed"}')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
