#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""check-powerlock: POWER while music plays (src/powerhold.h, DESIGN.md 11.47
and 11.61), on the real launcher in desk mode's dummy window on the README's
media card, as the Pixel 2, against a stand-in MP4 daemon on its own socket
(check-pico8-mp4's) and, for a game, a stand-in Diatom (check-ingame-colors').
Hold to Unlock at 0.5 s, so each unlock is short.

With music playing, the same for every player, MENU > Power Button on Press
or on Hold:
- Now Playing, Press: a click of POWER locks the handheld (the one lock, over
  Now Playing drawn live), nothing turns it off, and the music goes on (no
  PAUSE or STOP to the daemon); the lock says how to turn off ("Hold POWER
  to turn off"); SELECT+START opens it and the song is still playing. Then
  POWER held on Now Playing: the hold's pill comes up, and only after it the
  power-off, and no lock.
- The home, the song behind it, Press: a click locks over the home as it
  was; POWER held under the lock: the pill, then the power-off through the
  lock.
- Now Playing, Hold: a click locks too.
- A video playing, Press: a click locks as over a song, and the video goes on
  (no PAUSE or STOP, no VIDEO show=0: its picture and sound stay); POWER held
  under the lock: the pill, then the power-off.
- A game, a song handed over behind it, Press: a click pauses the game
  (PAUSE) and the handheld locks over it, the song going on; POWER held under
  the lock: the game stopped (STOP), then the power-off.
- The lock over your PICO-8 (portkeys's, which a click there starts while MP4
  plays: check-portkeys-flow), MP4 heard behind it (the equalizer's shared
  file's cut): it says how to turn off, and POWER held is POWER to portkeys;
  with no cut, POWER is blocked as before.
With no music, the row as it was:
- Press, nothing played: a click turns it off at once, with no lock.
- Press, Now Playing paused: a click turns it off at once, with no lock.
- Press, a video paused: a click turns it off at once, with no lock.
- Hold, nothing played: a click does nothing (the home's cursor moves on
  after it, with no lock and no power-off); held, it turns off.

Every wait is for an event (a log line, a string drawn, the daemon or
Diatom sent a word, the desk's state), never a time; each has a ceiling
(CEILING) reached only when it never comes, or ends early when the launcher
has gone. --binary runs another launcher, such as one built from an older
tree, to show this check fails there (main: a click with music turns the
handheld off on Press and does nothing on Hold, and a click on a video playing
turns it off on Press).
build-native/zyperos must be built (make native)."""
import argparse
import importlib.machinery
import importlib.util
import json
import os
import shutil
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build-native/zyperos'
OFF = 'power: a power-off asked of launch.sh'
PILL = 'power: a hold under way, its pill up'
LOCKED = 'lock: locked ('
BY_POWER = 'lock: locked (POWER with music playing'
fails = []


def check(ok, what):
    print(f'  {"ok  " if ok else "FAIL"} {what}')
    if not ok:
        fails.append(what)


def module(name, path):
    loader = importlib.machinery.SourceFileLoader(name, str(path))
    spec = importlib.util.spec_from_loader(name, loader)
    mod = importlib.util.module_from_spec(spec)
    loader.exec_module(mod)
    return mod


walk = module('deskwalk', ROOT / 'tools/deskwalk.py')
p8 = module('pico8_mp4_check', ROOT / 'tools/pico8-mp4-check.py')
lg = module('lockground_check', ROOT / 'tools/lockground-check.py')
gm = module('ingame_colors_check', ROOT / 'tools/ingame-colors-check.py')
CEILING = walk.CEILING


def ask(sock, line, timeout=10):
    """One line to the desk socket and its answer. The answer ends the
    exchange: desk mode answers at the newline and closes, so this side
    never half-closes, which macOS refuses on a socket already closed."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        s.connect(str(sock))
        s.sendall((line + '\n').encode())
        out = b''
        while True:
            b = s.recv(4096)
            if not b:
                break
            out += b
    finally:
        s.close()
    return json.loads(out.decode() or '{}')


class Launcher:
    """One launcher on the media card as the Pixel 2, MENU > Power Button on
    `button` ("press" or "hold"), with its own daemon; `game` puts a game
    left running on the card and a song handed over (src/mp4hand.h), with a
    stand-in Diatom, so the start goes back into the game with the song
    playing behind it"""

    def __init__(self, binary, desk, tmp, name, button, game=False):
        short = Path(tempfile.gettempdir())
        self.name, self.tmp = name, tmp
        self.msock = short / f'zypl-m-{os.getpid()}-{name}.sock'
        self.sock = short / f'zypl-d-{os.getpid()}-{name}.sock'
        self.dsock = short / f'zypl-g-{os.getpid()}-{name}.sock'
        self.cdir = short / f'zypl-c-{os.getpid()}-{name}'
        self.cdir.mkdir(mode=0o700, exist_ok=True)
        for f in (self.sock, self.dsock):
            if f.exists():
                f.unlink()
        card = tmp / f'{name}-card'
        rs = module('readme_shots', ROOT / 'tools/readme-shots.py')
        rs.media_card(card)
        desk.card_sounds(card)
        env = desk.card_env(card, None)
        subprocess.run([str(binary), '--set', 'tour.done=1'], env=env, check=True, stdout=subprocess.DEVNULL)
        with sqlite3.connect(card / 'userdata/zyperos.db') as db:
            db.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)',
                       ('menukeys', '1;shot:l1,lock:l2,hold:500'))
            db.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)', ('power.button', button))
        self.flags = tmp / f'{name}-flags'
        self.flags.mkdir(exist_ok=True)
        self.diatom = None
        fb = tmp / f'{name}-deskfb'
        if game:
            gm.game_left_running(card)
            # The desk frame file a real Diatom shares (diatom/include/
            # diatom_deskfb.h), still: with it desk mode keeps its socket
            # and the keys going while the game runs, POWER to the
            # launcher's watch over the game (device_power_pressed)
            fb.write_bytes(struct.pack('<16I', 0x46445a44, 1, 640, 480, *([0] * 12)) + bytes(640 * 480 * 4))
            (self.flags / 'zyperos_mp4_queue').write_text(p8.hand_text(card, 0))
            self.daemon = lg.Daemon(str(self.msock), str(card / p8.TRACKS[0]))
            self.daemon.state = 'playing'
            self.diatom = gm.Diatom(self.dsock)
        else:
            self.daemon = lg.Daemon(str(self.msock), str(card / 'Music/none.mp3'))
            self.daemon.state = 'stopped'
        env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', ZYPEROS_DESK_FORCE='1',
                   ZYPEROS_DESK_SOCK=str(self.sock), ZYPEROS_FLAG_DIR=str(self.flags), ZYPEROS_CTL_DIR=str(self.cdir),
                   ZYPEROS_MP4_SOCKET=str(self.msock), ZYPEROS_EQ_FILE=str(tmp / f'{name}-eq'),
                   ZYPEROS_DIATOM_SOCKET=str(self.dsock), ZYPEROS_DIATOM_PIDFILE=str(tmp / f'{name}-diatom.pid'))
        if game:
            env.update(ZYPEROS_DESK_FB=str(fb))
        env.pop('ZYPEROS_HEADLESS', None)
        self.logp = tmp / f'{name}.log'
        self.out = open(self.logp, 'w')
        self.proc = subprocess.Popen([str(binary), '--device', 'pixel2'], env=env, stdout=self.out,
                                     stderr=subprocess.STDOUT)

    def log(self):
        return self.logp.read_text(errors='replace')

    def drawn(self, text):
        return text in walk.drawn_lines(self.log())

    def count(self, line):
        return self.log().count(line)

    def gone(self):
        return self.proc.poll() is not None

    def ask(self, line):
        return ask(self.sock, line)

    def state(self):
        try:
            return self.ask('state')
        except (OSError, ValueError):
            return {}

    def waited(self, ok, what):
        """True once ok() says so; False at the ceiling, or as soon as the
        launcher has gone without it"""
        if walk.until(lambda: ok() or self.gone()) and ok():
            return True
        check(False, f'{self.name}: {what}{" (the launcher had ended)" if self.gone() else f", within {CEILING} s"}')
        keep = [l for l in self.log().splitlines() if l.startswith(('lock:', 'power:', 'mp4', 'resident:'))]
        print('    ' + '\n    '.join(keep[-20:]))
        return False

    def key(self, k):
        self.ask(f'press {k}')
        self.ask(f'release {k}')

    def click(self):
        """POWER pressed and let go 40 ms later, timed by desk mode itself,
        well inside the hold's second"""
        self.ask('tap power 40')

    def held(self, k):
        return k in self.state().get('held', [])

    def at(self, line):
        """Where `line` first is in the log, or -1"""
        return self.log().find(line)

    def unlock(self):
        """SELECT+START held until the lock opens (Hold to Unlock 0.5 s)"""
        n = self.count('lock: unlocked')
        self.ask('press select+start')
        ok = self.waited(lambda: self.count('lock: unlocked') > n, 'SELECT+START held: unlocked')
        self.ask('release select+start')
        return ok

    def hold_off(self, pill=True):
        """POWER held until the handheld turns off, then let go: True when
        it did, and (`pill`) the hold's pill was up before it"""
        mark = len(self.log())
        self.ask('press power')
        ok = self.waited(lambda: OFF in self.log()[mark:], 'POWER held: the power-off')
        if not self.gone():
            try:
                self.ask('release power')
            except (OSError, ValueError):
                pass
        tail = self.log()[mark:]
        return ok and (not pill or 0 <= tail.find(PILL) < tail.find(OFF))

    def end(self):
        try:
            if not self.gone():
                self.ask('quit')
            self.proc.wait(timeout=CEILING)
        except (OSError, subprocess.TimeoutExpired, ValueError):
            pass
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        self.out.close()
        self.daemon.close()
        if self.diatom:
            self.diatom.close()
        for f in (self.sock, self.dsock):
            if f.exists():
                f.unlink()
        shutil.rmtree(self.cdir, ignore_errors=True)


def home(L):
    return L.waited(L.sock.exists, 'the launcher up') and L.waited(lambda: L.drawn('Open games'), 'the home drawn')


def music_goes_on(L, mark):
    """Nothing told the daemon to pause or stop since `mark`"""
    return not any(l.split('\t')[0] in ('PAUSE', 'STOP') for l in L.daemon.got[mark:])


def now_playing_press(binary, desk, tmp):
    print('Press, a song playing on Now Playing:')
    L = Launcher(binary, desk, tmp, 'np-press', 'press')
    try:
        if not (home(L) and lg.to_now_playing(L)):
            return
        mark, n = len(L.daemon.got), L.count(LOCKED)
        L.click()
        locked = L.waited(lambda: L.count(LOCKED) > n, 'a click of POWER: locked')
        check(locked and BY_POWER in L.log() and OFF not in L.log(),
              'a click of POWER locks the handheld, POWER\'s lock, and nothing turns it off')
        if not locked:
            return
        check(music_goes_on(L, mark) and L.daemon.state == 'playing',
              'the music goes on under the lock (no PAUSE or STOP to the daemon)')
        check(L.waited(lambda: L.drawn('to turn off'), 'how to turn off drawn on the lock'),
              'the lock says how to turn off: "Hold POWER to turn off"')
        check(L.unlock() and music_goes_on(L, mark) and L.daemon.state == 'playing',
              'SELECT+START opens it, the song still playing')
        n = L.count(LOCKED)
        check(L.hold_off(), 'POWER held on Now Playing: the hold\'s pill, then the power-off')
        check(L.count(LOCKED) == n, 'and no lock on the way')
    finally:
        L.end()


def home_press(binary, desk, tmp):
    print('Press, a song playing behind the home:')
    L = Launcher(binary, desk, tmp, 'home-press', 'press')
    try:
        if not (home(L) and lg.to_now_playing(L)):
            return
        L.key('select')
        if not L.waited(lambda: L.state().get('screen') == 'systems', 'SELECT: MP4 closed, the home back'):
            return
        mark, n = len(L.daemon.got), L.count(LOCKED)
        L.click()
        locked = L.waited(lambda: L.count(LOCKED) > n, 'a click of POWER: locked')
        check(locked and BY_POWER in L.log() and OFF not in L.log() and
              'lock: over the screen as it was, blurred' in L.log(),
              'a click of POWER locks over the home as it was, and nothing turns it off')
        if not locked:
            return
        check(music_goes_on(L, mark), 'the music goes on under the lock')
        mark = len(L.log())
        off = L.hold_off()
        tail = L.log()[mark:]
        check(off and 0 <= tail.find('lock: POWER held with music playing: turning off') < tail.find(OFF),
              'POWER held under the lock: the pill, then the power-off through the lock')
    finally:
        L.end()


def now_playing_hold(binary, desk, tmp):
    print('Hold, a song playing on Now Playing:')
    L = Launcher(binary, desk, tmp, 'np-hold', 'hold')
    try:
        if not (home(L) and lg.to_now_playing(L)):
            return
        mark, n = len(L.daemon.got), L.count(LOCKED)
        L.click()
        locked = L.waited(lambda: L.count(LOCKED) > n, 'a click of POWER: locked')
        check(locked and BY_POWER in L.log() and OFF not in L.log() and music_goes_on(L, mark),
              'on Hold too a click of POWER locks, the music going on')
        if locked:
            check(L.unlock(), 'SELECT+START opens it')
    finally:
        L.end()


def to_video(L):
    """The stand-in daemon says its file has a picture (META's video=), so
    A on the first song opens the video player (VIDEO show=1)"""
    L.daemon.video = '640x360'
    L.key('select')
    ok = L.waited(lambda: L.drawn('MP4 / All'), 'SELECT: MP4\'s shelf drawn')
    if ok:
        L.key('a')
        ok = L.waited(lambda: L.drawn('Open Road'), 'A: the album\'s tracks drawn')
    if ok:
        L.key('a')
        ok = L.waited(lambda: 'VIDEO\tshow=1' in L.daemon.got, 'A on it: the video player up (VIDEO show=1)')
    return ok


def video_press(binary, desk, tmp):
    print('Press, a video playing:')
    L = Launcher(binary, desk, tmp, 'video-press', 'press')
    try:
        if not (home(L) and to_video(L)):
            return
        mark, n = len(L.daemon.got), L.count(LOCKED)
        L.click()
        locked = L.waited(lambda: L.count(LOCKED) > n, 'a click of POWER on a video: locked')
        check(locked and BY_POWER in L.log() and OFF not in L.log(),
              'a click of POWER locks the handheld over a video playing, and nothing turns it off')
        if not locked:
            return
        check(music_goes_on(L, mark) and L.daemon.state == 'playing' and
              'VIDEO\tshow=0' not in L.daemon.got[mark:],
              'the video goes on under the lock (no PAUSE, STOP or VIDEO show=0 to the daemon)')
        check(L.waited(lambda: L.drawn('to turn off'), 'how to turn off drawn on the lock'),
              'the lock says how to turn off: "Hold POWER to turn off"')
        check(L.state().get('lit') is not False, 'the screen is not dark over the video playing')
        mark = len(L.log())
        off = L.hold_off()
        tail = L.log()[mark:]
        check(off and 0 <= tail.find('lock: POWER held with music playing: turning off') < tail.find(OFF),
              'POWER held under the lock: the pill, then the power-off through the lock')
    finally:
        L.end()


def video_paused_press(binary, desk, tmp):
    print('Press, a video paused:')
    L = Launcher(binary, desk, tmp, 'video-paused', 'press')
    try:
        if not (home(L) and to_video(L)):
            return
        L.key('a')
        if not L.waited(lambda: L.daemon.state == 'paused', 'A: the video paused'):
            return
        if not L.waited(lambda: L.drawn('Play'), 'the video paused drawn'):
            return
        L.click()
        off = L.waited(lambda: OFF in L.log(), 'a click of POWER: the power-off')
        check(off and LOCKED not in L.log(), 'a paused video is no music: a click turns it off at once, with no lock')
    finally:
        L.end()


def game_press(binary, desk, tmp):
    print('Press, a game with a song playing behind it:')
    L = Launcher(binary, desk, tmp, 'game-press', 'press', game=True)
    try:
        d = L.diatom
        if not (L.waited(L.sock.exists, 'the launcher up') and
                L.waited(lambda: 'PAUSE' in d.words(), 'the start back in the game, its menu up')):
            return
        if not L.waited(lambda: '<connect>' in L.daemon.got, 'the song handed over: the daemon reached'):
            return
        L.ask('tap b 40')
        if not L.waited(lambda: d.words().count('RESUME') >= 1, 'B: the game goes on (RESUME)'):
            return
        mark, pauses, n = len(L.daemon.got), d.words().count('PAUSE'), L.count(LOCKED)
        L.click()
        locked = L.waited(lambda: L.count(LOCKED) > n, 'a click of POWER in the game: locked')
        check(locked and d.words().count('PAUSE') > pauses and 'STOP' not in d.words() and OFF not in L.log()
              and 'lock: locked (POWER with music playing, over a game)' in L.log(),
              'a click of POWER pauses the game (PAUSE) and locks over it; the game is not stopped')
        if not locked:
            return
        check(music_goes_on(L, mark), 'the music goes on under the lock')
        check(L.hold_off() and 'STOP' in d.words(),
              'POWER held under the lock: the pill, the game stopped (STOP), and the power-off')
    finally:
        L.end()


def pico8_lock(binary, desk, tmp):
    """The lock over your PICO-8, as portkeys starts it (--port-menu TAG
    GAME --lock): MP4 heard behind it is the shared file's cut, which MP4's
    follower sets (src/eq.h). portkeys's own half, a click while it is cut
    starting this lock, is check-portkeys-flow's."""
    print('Press, the lock over your PICO-8, MP4 playing behind it, then not:')
    rs = module('readme_shots', ROOT / 'tools/readme-shots.py')
    card = tmp / 'p8-card'
    rs.media_card(card)
    desk.card_sounds(card)
    env = desk.card_env(card, None)
    subprocess.run([str(binary), '--set', 'tour.done=1'], env=env, check=True, stdout=subprocess.DEVNULL)
    with sqlite3.connect(card / 'userdata/zyperos.db') as db:
        db.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)',
                   ('menukeys', '1;shot:l1,lock:l2,hold:500'))
        db.execute('INSERT OR REPLACE INTO settings(key, value) VALUES(?, ?)', ('power.button', 'press'))
    (card / 'Roms/PICO-8').mkdir(parents=True, exist_ok=True)
    (card / 'Roms/PICO-8/celeste.p8').write_text('pico-8 cartridge\n')
    (card / 'Bios/PICO-8').mkdir(parents=True, exist_ok=True)
    for f in ('pico8_64', 'pico8.dat'):
        (card / 'Bios/PICO-8' / f).write_bytes(b'stand-in')
    sock = Path(tempfile.gettempdir()) / f'zypl-p-{os.getpid()}.sock'
    eq = tmp / 'p8-eq'
    env.update(SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', ZYPEROS_DESK_FORCE='1',
               ZYPEROS_DESK_SOCK=str(sock), ZYPEROS_FLAG_DIR=str(tmp), ZYPEROS_EQ_FILE=str(eq))
    env.pop('ZYPEROS_HEADLESS', None)
    for cut in (1, 0):
        # src/eqdsp.h's eq_share: magic, seq, five bands, the gain, the cut
        eq.write_bytes(b'ZEQ1' + bytes(4) + bytes(5) + bytes([0, cut, 0]))
        if sock.exists():
            sock.unlink()
        logp = tmp / f'p8-lock-{cut}.log'
        with open(logp, 'w') as out:
            proc = subprocess.Popen([str(binary), '--port-menu', 'PICO8', str(card / 'Roms/PICO-8/celeste.p8'),
                                     '--lock', '--device', 'pixel2'], env=env, stdout=out, stderr=subprocess.STDOUT)
            try:
                text = lambda: logp.read_text(errors='replace')
                up = walk.until(lambda: proc.poll() is not None or
                                (sock.exists() and "lock: locked (MENU's chord, over a port)" in text()))
                if not (up and proc.poll() is None):
                    check(False, f'the lock over PICO-8 up (cut {cut})')
                    print('    ' + '\n    '.join(text().splitlines()[-15:]))
                    continue
                if cut:
                    check(walk.until(lambda: 'to turn off' in walk.drawn_lines(text()) or proc.poll() is not None)
                          and 'to turn off' in walk.drawn_lines(text()),
                          'MP4 heard behind PICO-8: the lock says how to turn off')
                    ask(sock, 'press power')
                    ended = walk.until(lambda: proc.poll() is not None)
                    t = text()
                    check(ended and proc.returncode == 12 and 0 <= t.find(PILL) < t.find('port menu: POWER'),
                          'POWER held under it: the pill, then POWER said to portkeys (its program ends, '
                          f'the handheld turns off) (exit {proc.returncode})')
                else:
                    walk.until(lambda: 'to unlock' in walk.drawn_lines(text()) or proc.poll() is not None)
                    check('to unlock' in walk.drawn_lines(text()) and 'to turn off' not in walk.drawn_lines(text()),
                          'no MP4: the lock drawn, with no line of how to turn off')
                    ask(sock, 'tap power 40')
                    ask(sock, 'press select+start')
                    ended = walk.until(lambda: proc.poll() is not None)
                    t = text()
                    check(ended and 'port menu: Continue' in t and 'port menu: POWER' not in t,
                          'no MP4: POWER blocked under the lock as before, SELECT+START opens it (Continue)')
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.wait()
    if sock.exists():
        sock.unlink()


def none_press(binary, desk, tmp):
    print('Press, nothing played:')
    L = Launcher(binary, desk, tmp, 'none-press', 'press')
    try:
        if not home(L):
            return
        L.click()
        off = L.waited(lambda: OFF in L.log(), 'a click of POWER: the power-off')
        check(off and LOCKED not in L.log(), 'a click of POWER turns it off at once, with no lock')
    finally:
        L.end()


def paused_press(binary, desk, tmp):
    print('Press, Now Playing paused:')
    L = Launcher(binary, desk, tmp, 'paused-press', 'press')
    try:
        if not (home(L) and lg.to_now_playing(L)):
            return
        L.key('a')
        if not L.waited(lambda: L.daemon.state == 'paused', 'A: the song paused'):
            return
        # the launcher has heard it once it has drawn the paused song's key
        if not L.waited(lambda: L.drawn('Play'), 'Now Playing drawn paused'):
            return
        L.click()
        off = L.waited(lambda: OFF in L.log(), 'a click of POWER: the power-off')
        check(off and LOCKED not in L.log(), 'paused is no music: a click turns it off at once, with no lock')
    finally:
        L.end()


def none_hold(binary, desk, tmp):
    print('Hold, nothing played:')
    L = Launcher(binary, desk, tmp, 'none-hold', 'hold')
    try:
        if not home(L):
            return
        L.click()
        # a key after it, and what it does: the click went by before it
        was = L.state().get('focus')
        L.key('right')
        moved = L.waited(lambda: L.state().get('focus') not in (None, was), 'Right after it: the cursor moved')
        check(moved and LOCKED not in L.log() and OFF not in L.log(),
              'a click of POWER does nothing: no lock, no power-off')
        check(moved and L.hold_off(pill=False), 'POWER held turns it off')
    finally:
        L.end()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--binary', default=str(BINARY), help='the launcher to walk (build-native/zyperos)')
    ap.add_argument('--only', help='one walk by name (np-press, home-press, np-hold, game-press, '
                                   'pico8-lock, none-press, paused-press, video-press, video-paused, none-hold)')
    args = ap.parse_args()
    binary = Path(args.binary)
    if not binary.is_file():
        print(f'check-powerlock: {binary} missing (make native)')
        return 1
    desk = module('desk', ROOT / 'tools/desk')
    tmp = Path(tempfile.mkdtemp(prefix='zyperos-powerlock-'))
    walks = {'np-press': now_playing_press, 'home-press': home_press, 'np-hold': now_playing_hold,
             'game-press': game_press, 'pico8-lock': pico8_lock, 'none-press': none_press, 'paused-press': paused_press,
             'video-press': video_press, 'video-paused': video_paused_press, 'none-hold': none_hold}
    try:
        for name, fn in walks.items():
            if not args.only or args.only == name:
                fn(binary, desk, tmp)
    finally:
        if fails:
            print(f'check-powerlock: the walks\' logs and shots kept in {tmp}')
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    if fails:
        print(f'check-powerlock: {len(fails)} failed')
        return 1
    print('check-powerlock: ok')
    return 0


if __name__ == '__main__':
    sys.exit(main())
