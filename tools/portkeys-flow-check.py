#!/usr/bin/env python3
"""Compile the actual portkeys reader and loop, its menu's and lock's stop and go on a
framebuffer panel (menu_show_fb), and the menu over a port still starting (menu_waiting), with
deterministic syscall doubles."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / 'tools/portkeys.c').read_text()
# Fail loudly if these boundaries move. No copied production statements live here.
start = source.index('/* Devices:')
main = source.index('int main(int argc, char **argv)')
loop = source.index('\n\tfor (;;) {\n\t\tstatic pk_key keys[PK_PASS_MAX];', main)
# And the in-game menu's and MENU's lock's stop and go on a framebuffer panel,
# whole: from menu_show_fb to the comment over menu_show_as
fb = source.index('static int menu_show_fb(const char *extra)\n{')
fb_end = source.index('/* `extra` after the tag and the game', fb)
# And the menu over a port still starting, whole: menu_waiting, to the comment
# over proc_state
wait = source.index('static int menu_waiting(bool lock)\n{')
wait_end = source.index("/* A process's state letter", wait)
with tempfile.TemporaryDirectory(prefix='portkeys-flow-') as tmp:
    generated = Path(tmp) / 'portkeys-flow.inc'
    generated.write_text(
        f'#line {source[:start].count(chr(10)) + 1} "tools/portkeys.c"\n'
        + source[start:main]
        + '\nstatic int run_loop(void)\n{\n\tint i;\n'
        + f'#line {source[:loop].count(chr(10)) + 1} "tools/portkeys.c"\n'
        + source[loop:])
    (Path(tmp) / 'portkeys-menu-fb.inc').write_text(
        f'#line {source[:fb].count(chr(10)) + 1} "tools/portkeys.c"\n' + source[fb:fb_end])
    (Path(tmp) / 'portkeys-menu-waiting.inc').write_text(
        f'#line {source[:wait].count(chr(10)) + 1} "tools/portkeys.c"\n' + source[wait:wait_end])
    binary = str(Path(tmp) / 'check')
    command = shlex.split(os.environ.get('CC', 'cc'))
    command += shlex.split(os.environ.get('PK_FLOW_CFLAGS', '-O2 -Wall -Wextra -Werror'))
    command += ['-std=gnu11', '-I' + tmp, '-I' + str(root / 'src'),
                '-I' + str(root / 'tools'), '-I' + str(root / 'diatom/src'),
                '-I' + str(root / 'diatom/include'), str(root / 'tools/portkeys-flow-check.c'),
                str(root / 'tools/pkkeys.c'), str(root / 'src/powerhold.c'), str(root / 'src/battempty.c'),
                str(root / 'src/status.c'), str(root / 'src/look.c'), str(root / 'src/canvas.c'),
                str(root / 'tools/pkhot.c'), str(root / 'diatom/src/chord.c'), str(root / 'src/idle.c'),
                str(root / 'src/menukeys.c'), str(root / 'src/hotkeys.c'),
                '-lsqlite3', '-lm', '-o', binary]
    subprocess.run(command, check=True)
    subprocess.run([binary], check=True, timeout=15)
