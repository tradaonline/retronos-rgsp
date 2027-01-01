#!/usr/bin/env python3
"""Developer Tools reads and does not write (src/devtools.h).

    make check-devtools

Nothing on its pages changes the handheld's state unless A asked first:
the files it writes are a snapshot, the page's text and picture in the
card's Developer folder, which Y asks for, the log pack beside it, which
START on Logs asks for, and a test's, which A starts and which ends as it
began (Hardware Check's lights). So every call that could write - a file
opened to write, a write, an ioctl, a mount that is not read-only, a sysfs
value set - is held here to those functions (SNAPSHOT, TESTED), and a
mount to MS_RDONLY.

A page that comes to write (a clock step, a GPIO level) does it through a
question, and that function joins ASKED with its question's row in
devtools_acts, which tools/devtools-check.c holds.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Every file of it: the rules, the shell and each page's (src/devtools_<id>.c)
FILES = sorted(str(p.relative_to(ROOT)) for p in (ROOT / "src").glob("devtools*.c"))
# The snapshot's text and picture, in the card's Developer folder: the
# shell's alone
SNAPSHOT = {"src/devtools_screen.c": {"snapshot", "snap_write", "snap_text", "mkdir_p"},
            # ...and the log pack, START on Logs, copied there from /tmp
            "src/devtools_logs.c": {"pack_save"}}
# Writes a question asked for first (none yet)
ASKED = set()
# A test's writes, which A alone starts and which end as they began
# (devtools_acts' DT_ACT_TEST): Hardware Check's lights, each LED's level
# through the LED class, every lit one back to 0 as the walk ends
TESTED = {"src/devtools_hwcheck.c": {"act"},
          # Memory and Card's A runs a 32 MB R/W + 4K sync benchmark on a
          # temporary .retronos-card-bench.tmp file, unlinked on exit/done.
          "src/devtools_memory.c": {"write_all", "card_bench", "leave"}}

WRITES = [
    (re.compile(r'\bfopen\s*\([^;]*?,\s*"[wa+]'), "a file opened to write"),
    (re.compile(r'\bfopen\s*\([^;]*?,\s*"r\+'), "a file opened to write"),
    (re.compile(r'\bopen\s*\([^;]*O_(WRONLY|RDWR|CREAT|TRUNC)'), "a file opened to write"),
    (re.compile(r'\b(write|pwrite|fwrite)\s*\('), "a write"),
    (re.compile(r'\bioctl\s*\('), "an ioctl"),
    (re.compile(r'\b(rename|unlink|remove|mkdir|rmdir|truncate|ftruncate)\s*\('), "a file changed"),
    (re.compile(r'\bIMG_SavePNG\s*\('), "a picture written"),
    (re.compile(r'\bsystem\s*\(|\bpopen\s*\(|\bexec[lv]p?e?\s*\('), "a program run"),
]
MOUNT = re.compile(r'\bmount\s*\(([^;]*)\)\s*[;=!<>&|)]')


def functions(text):
    """(name, body) of each function defined at the file's top level"""
    out, name, depth, start = [], None, 0, 0
    lines = text.split("\n")
    for i, line in enumerate(lines):
        if depth == 0:
            m = re.match(r'^(?:static\s+)?(?:inline\s+)?[A-Za-z_][\w\s\*]*?\b(\w+)\s*\(', line)
            if m and not line.rstrip().endswith(";"):
                name, start = m.group(1), i
        depth += line.count("{") - line.count("}")
        if depth == 0 and name and "}" in line and i > start:
            out.append((name, "\n".join(lines[start:i + 1])))
            name = None
    return out


def strip(text):
    """The code without its comments and strings' words (a string keeps its quotes)"""
    text = re.sub(r'/\*.*?\*/', lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r'//[^\n]*', "", text)


fails = 0
for rel in FILES:
    code = strip((ROOT / rel).read_text(encoding="utf-8"))
    for name, body in functions(code):
        for rx, what in WRITES:
            for m in rx.finditer(body):
                # fprintf(stderr, ...) is a log line, not a write
                if name in SNAPSHOT.get(rel, ()) or name in TESTED.get(rel, ()) or name in ASKED:
                    continue
                print("  FAIL %s: %s() has %s: %s" % (rel, name, what, m.group(0).strip()))
                fails += 1
        for m in MOUNT.finditer(body):
            if "MS_RDONLY" not in m.group(1):
                print("  FAIL %s: %s() mounts read-write" % (rel, name))
                fails += 1
if fails:
    print("devtools-ro-check: %d write%s outside the snapshot and the questions" % (fails, "" if fails == 1 else "s"))
    sys.exit(1)
print("devtools-ro-check: ok, nothing written but the snapshot, the log pack and a test, and every mount read-only")
