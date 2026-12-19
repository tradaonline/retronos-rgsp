#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A game starts on a core that opens it.

    make check-core-takes

A shelf with more than one core can have a core that opens fewer kinds of
file than the shelf lists: the standalone Flycast, the Dreamcast's second
core, opens no .m3u, which flycast2021 does, and Beetle PCE Fast, the PC
Engine's first, has no SuperGrafx, which Beetle SuperGrafx has (their takes
lines in config/systems.cfg). A game whose kind the core chosen for it does not take,
the shelf's choice or its own, starts on the first of the shelf's cores that
takes it (src/main.c, core_game_get); a zipped game's kind is its game's, the
zip's largest file, as Diatom stages it.

The real host launcher, a card with the Dreamcast's and the PC Engine's
rows from config/systems.cfg and one test shelf of two stand-in cores, and a stand-in
Diatom that writes what it was given (as check-lateskip-launch's does): each
game started by ZYPEROS_AUTOLAUNCH, and the core read from the launcher's own
"launch: <folder>/<file> on <core>" line.

- Dreamcast, the shelf on flycast2021: the .cdi and the .m3u on flycast2021.
- The shelf on the standalone Flycast: the .cdi on it, the .m3u on
  flycast2021, whose discs the .m3u names stay off the shelf.
- The .m3u set to the standalone Flycast for itself: still flycast2021; the
  .cdi set so for itself, with the shelf on flycast2021: the standalone.
- PC Engine, the shelf on Beetle PCE Fast: a .pce and a zip of one on it,
  a SuperGrafx .sgx and a zip of one on Beetle SuperGrafx; the shelf on
  Beetle SuperGrafx: the .pce on it too.
- The test shelf: a .one on the core that takes it, a zip of a .two on the
  other, as the plain .two, and a zip of a .one on the shelf's.
"""
import os
import shutil
import sqlite3
import subprocess
import zipfile
from contextlib import closing
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build-native/core-takes'
BIN = Path(os.environ.get('ZYPEROS_BIN', ROOT / 'build-native/zyperos'))
FLYCAST = 'run:Emulators/Flycast/Flycast.sh'
DIATOM = '#!/bin/sh\nprintf "%s\\n" "$@" -- >> "$(dirname "$0")/diatom-args.txt"\nexit 0\n'
# A shelf of the check's own: two cores, the first opening .one alone
TEST = ['sys|Takes Test|Takes Test|takes_one,takes_two|TKS|TKS.png|808080|one,two,zip',
        'takes|TKS|takes_one|one']
fails = []


def check(name, ok, got=None):
    print(('  ok   ' if ok else '  FAIL ') + name + ('' if ok else f'\n         got  {got}'))
    if not ok:
        fails.append(name)


def zipped(path, inner, size):
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr(inner, b'\0' * size)
        z.writestr('readme.txt', b'a smaller file beside the game')


def card():
    if OUT.exists():
        shutil.rmtree(OUT)
    for d in ('root/cores', 'Roms', 'userdata', 'shared', 'flags', 'Bios/dc',
              'Emulators/Flycast'):
        (OUT / d).mkdir(parents=True)
    rows = []
    for line in (ROOT / 'config/systems.cfg').read_text().splitlines():
        f = line.split('|')
        if (line.startswith('sys|') and f[4] in ('DC', 'PCE')) or \
           (not line.startswith('sys|') and len(f) >= 3 and f[1] in ('DC', 'dc/dc_boot.bin', 'PCE')):
            rows.append(line)
    rows += TEST
    (OUT / 'root/systems.cfg').write_text('\n'.join(rows) + '\n')
    (OUT / 'root/system-icons').symlink_to(ROOT / 'res/system-icons', target_is_directory=True)
    (OUT / 'root/diatom').write_text(DIATOM)
    (OUT / 'root/diatom').chmod(0o755)
    for core in ('flycast2021', 'mednafen_pce_fast', 'mednafen_supergrafx', 'takes_one', 'takes_two'):
        (OUT / f'root/cores/{core}_libretro.so').write_bytes(b'\0' * 64)
    (OUT / 'Emulators/Flycast/Flycast.sh').write_text('#!/bin/sh\nexit 0\n')
    (OUT / 'Emulators/Flycast/Flycast.sh').chmod(0o755)
    (OUT / 'Bios/dc/dc_boot.bin').write_bytes(b'\0' * 2097152)
    dc = OUT / 'Roms/Dreamcast'
    dc.mkdir()
    (dc / 'Crazy Taxi 2 (USA).cdi').write_bytes(b'\0' * 65536)
    for n in (1, 2):
        (dc / f'Skies of Arcadia (USA) (Disc {n}).cdi').write_bytes(b'\0' * 65536)
    (dc / 'Skies of Arcadia (USA).m3u').write_text(
        'Skies of Arcadia (USA) (Disc 1).cdi\nSkies of Arcadia (USA) (Disc 2).cdi\n')
    pce = OUT / 'Roms/TurboGrafx-16'
    pce.mkdir()
    (pce / "Bonk's Adventure (USA).pce").write_bytes(b'\0' * 4096)
    (pce / 'Daimakaimura (Japan) (En).sgx').write_bytes(b'\0' * 4096)
    zipped(pce / '1941 - Counter Attack (Japan).zip', '1941 - Counter Attack (Japan).sgx', 4096)
    zipped(pce / 'Bonk zipped.zip', "Bonk's Revenge (USA).pce", 4096)
    tk = OUT / 'Roms/Takes Test'
    tk.mkdir()
    (tk / 'Plain One.one').write_bytes(b'\0' * 4096)
    (tk / 'Plain Two.two').write_bytes(b'\0' * 4096)
    zipped(tk / 'Zipped Two.zip', 'Zipped Two.two', 4096)
    zipped(tk / 'Zipped One.zip', 'Zipped One.one', 4096)
    env = os.environ | {'ZYPEROS_HEADLESS': '1', 'SDL_VIDEODRIVER': 'dummy',
                        'SDL_RENDER_DRIVER': 'software', 'ZYPEROS_ROOT': str(OUT / 'root'),
                        'ZYPEROS_CARD': str(OUT), 'ZYPEROS_ROMS': str(OUT / 'Roms'),
                        'ZYPEROS_USERDATA': str(OUT / 'userdata'), 'ZYPEROS_SHARED': str(OUT / 'shared'),
                        'ZYPEROS_WEB': str(OUT), 'ZYPEROS_FONT': str(ROOT / 'res/fonts/menu.ttf'),
                        'ZYPEROS_DIATOM_SOCKET': str(OUT / 'none.sock'),
                        'ZYPEROS_FLAG_DIR': str(OUT / 'flags')}
    env.pop('ZYPEROS_AUTOLAUNCH', None)
    return env


def setting(key, value):
    """The device database's setting `key`, as the launcher keeps a choice;
    None takes it away"""
    with closing(sqlite3.connect(OUT / 'userdata/zyperos.db')) as d, d:
        d.execute('CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY NOT NULL, value TEXT NOT NULL)')
        if value is None:
            d.execute('DELETE FROM settings WHERE key=?', (key,))
        else:
            d.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)', (key, value))


def start(env, tag, file, folder):
    """ZYPEROS_AUTOLAUNCH on `file`: the core the launcher started it on, by
    its launch line, or None, and the log"""
    r = subprocess.run([str(BIN)], env=env | {'ZYPEROS_AUTOLAUNCH': f'{tag}\t{file}'},
                       cwd=ROOT, capture_output=True, text=True, timeout=60)
    head = f'launch: {folder}/{file} on '
    cores = [ln[len(head):] for ln in r.stderr.splitlines() if ln.startswith(head)]
    return (cores[0] if len(cores) == 1 else None), r.stderr


def on(env, tag, folder, file, want, what):
    got, log = start(env, tag, file, folder)
    check(f'{what}: {file} on {want}', got == want, got if got else log[-600:])


if not BIN.exists():
    print(f'check-core-takes: no {BIN} (make native)')
    raise SystemExit(1)
env = card()
cdi, m3u = 'Crazy Taxi 2 (USA).cdi', 'Skies of Arcadia (USA).m3u'

on(env, 'DC', 'Dreamcast', cdi, 'flycast2021', 'the shelf on flycast2021')
on(env, 'DC', 'Dreamcast', m3u, 'flycast2021', 'the shelf on flycast2021')
got, log = start(env, 'DC', 'Skies of Arcadia (USA) (Disc 1).cdi', 'Dreamcast')
check('a disc the .m3u names is not on the shelf', got is None and 'no DC / Skies' in log, got)

setting('core.DC', FLYCAST)
on(env, 'DC', 'Dreamcast', cdi, FLYCAST, 'the shelf on the standalone Flycast')
on(env, 'DC', 'Dreamcast', m3u, 'flycast2021', 'the shelf on the standalone Flycast, which opens no .m3u')

setting('core.DC', None)
setting(f'core.DC.{m3u}', FLYCAST)
setting(f'core.DC.{cdi}', FLYCAST)
on(env, 'DC', 'Dreamcast', m3u, 'flycast2021', 'the .m3u set to the standalone Flycast for itself')
on(env, 'DC', 'Dreamcast', cdi, FLYCAST, 'the .cdi set to the standalone Flycast for itself')
setting(f'core.DC.{m3u}', None)
setting(f'core.DC.{cdi}', None)

PCE, SGX = 'mednafen_pce_fast', 'mednafen_supergrafx'
on(env, 'PCE', 'TurboGrafx-16', "Bonk's Adventure (USA).pce", PCE, 'the shelf on Beetle PCE Fast')
on(env, 'PCE', 'TurboGrafx-16', 'Bonk zipped.zip', PCE, 'the shelf on Beetle PCE Fast, a zipped .pce')
on(env, 'PCE', 'TurboGrafx-16', 'Daimakaimura (Japan) (En).sgx', SGX, 'a SuperGrafx game, which it does not play')
on(env, 'PCE', 'TurboGrafx-16', '1941 - Counter Attack (Japan).zip', SGX, 'a zipped SuperGrafx game, by its game')
setting('core.PCE', SGX)
on(env, 'PCE', 'TurboGrafx-16', "Bonk's Adventure (USA).pce", SGX, 'the shelf on Beetle SuperGrafx')
setting('core.PCE', None)

on(env, 'TKS', 'Takes Test', 'Plain One.one', 'takes_one', 'the test shelf on takes_one')
on(env, 'TKS', 'Takes Test', 'Plain Two.two', 'takes_two', 'a kind takes_one does not open')
on(env, 'TKS', 'Takes Test', 'Zipped Two.zip', 'takes_two', 'a zip of that kind, by its game')
on(env, 'TKS', 'Takes Test', 'Zipped One.zip', 'takes_one', 'a zip of the kind takes_one opens')
setting('core.TKS', 'takes_two')
on(env, 'TKS', 'Takes Test', 'Plain One.one', 'takes_two', 'the shelf on takes_two, which takes every kind')

if fails:
    print(f'check-core-takes: {len(fails)} FAILED')
    raise SystemExit(1)
print('check-core-takes: ok')
