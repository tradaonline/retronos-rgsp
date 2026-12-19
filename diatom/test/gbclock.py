"""A Game Boy cartridge's clock in one layout on the card, whichever core runs
the game (src/gbclock.h), end to end against the stub core as each Game Boy
core hands an MBC3's battery and clock over (STUBCORE_MBC3): mGBA's clock is
the 48-byte footer VBA-M, BGB and SameBoy append to a .sav (the running and
the latched registers, then the Unix time of the latch); Gambatte's is an
8-byte base time, the moment its clock read day 0, 00:00:00. The stub changes
neither while it runs, so the .rtc written on the way out is the clock the
core was given, as the card keeps it:

  - a footer is read by Gambatte as its base time and written back as a
    footer, and by mGBA as it is;
  - a .rtc in Gambatte's layout, as Diatom wrote it before, is read by both;
  - the clock goes from mGBA to Gambatte and back with the same count;
  - a carry (Pokemon's "the clock's time may be wrong") goes with it;
  - a .sav with its footer at the end, and no .rtc, gives its clock;
  - a footer whose time is no clock's is not read;
  - another cartridge's clock stays the core's own bytes, as before.

Needs build/desktop (diatom and stubcore.so) and SKIPS without it, as
check-rtc does. SDL's dummy drivers: no window, no sound.

    python3 test/gbclock.py
"""
import os, shutil, struct, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = f"{ROOT}/build/desktop/diatom"
STUB = f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("skipped: no build/desktop/diatom and stubcore.so (make; make stub)")
    sys.exit(0)

TMP = tempfile.mkdtemp(prefix="diatom-gbclock-")
NAME = {"mgba": "mGBA", "gambatte": "Gambatte"}
DAY = 86400
WRAP = 0x1FF * DAY
fails = []


def check(name, ok, got=None):
    print(("  ok   " if ok else "  FAIL ") + name + ("" if ok else f"\n         got  {got}"))
    if not ok:
        fails.append(name)


def rom(stem, cart_type):
    """A 32 KB cartridge with its header's type (0x147) and 32 KB of RAM (0x149)"""
    data = bytearray(0x8000)
    data[0x147] = cart_type
    data[0x149] = 0x03
    path = f"{TMP}/{stem}.gbc"
    open(path, "wb").write(bytes(data))
    return path


GOLD = rom("Pokemon Gold", 0x10)     # MBC3 + timer + RAM + battery
OTHER = rom("Wario Land", 0x03)      # MBC1 + RAM + battery: no clock of its own


def run(core, game=GOLD, frames=10):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIODRIVER="dummy", STUBCORE_MBC3=core, STUBCORE_NAME=NAME[core])
    env.pop("STUBCORE_RTC", None)
    p = subprocess.run([BIN, "--core", STUB, "--rom", game, "--save", TMP, "--system", TMP,
                        "--frames", str(frames)], env=env, stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE, text=True, errors="replace", timeout=60)
    return p.stderr


def path(game, ext):
    return os.path.splitext(game)[0] + ext


def put(game, ext, data):
    open(path(game, ext), "wb").write(data)


def got(game=GOLD):
    p = path(game, ".rtc")
    return open(p, "rb").read() if os.path.exists(p) else None


def clean():
    for game in (GOLD, OTHER):
        for ext in (".rtc", ".srm"):
            if os.path.exists(path(game, ext)):
                os.remove(path(game, ext))


def footer(secs, at, carry=False):
    """The footer of a clock that reads `secs` past day 0 at Unix time `at`"""
    days, rest = divmod(secs, DAY)
    regs = [rest % 60, rest // 60 % 60, rest // 3600, days & 0xFF,
            (days >> 8 & 1) | (0x80 if carry else 0)]
    return struct.pack("<5I5IQ", *regs, *regs, at)


def base(data):
    """A footer's clock as (the moment it read day 0, its carry), from the
    latched registers and the time, as mGBA reads them; None if not one"""
    if data is None or len(data) != 48:
        return None
    r = struct.unpack("<5I5IQ", data)
    s, m, h, dl, dh, at = r[5] & 0xFF, r[6] & 0xFF, r[7] & 0xFF, r[8] & 0xFF, r[9] & 0xFF, r[10]
    return at - (s + 60 * m + 3600 * h + DAY * (dl | (dh & 1) << 8)), bool(dh & 0x80)


now = int(time.time())
COUNT = 3 * DAY + 4 * 3600 + 5 * 60 + 6        # day 3, 04:05:06
AT = now - 1000
GOLD_BASE = AT - COUNT

print("a Game Boy cartridge's clock, one layout whichever core runs it:")
try:
    clean()
    put(GOLD, ".rtc", footer(COUNT, AT))
    log = run("gambatte")
    check("a footer is read by Gambatte as its base time, written back as a footer",
          base(got()) == (GOLD_BASE, False) and "the cartridge's clock from" in log,
          (len(got() or b""), base(got()), GOLD_BASE))

    clean()
    put(GOLD, ".rtc", footer(COUNT, AT))
    run("mgba")
    check("mGBA reads the same footer as it is", got() == footer(COUNT, AT), base(got()))

    old_base = now - (10 * DAY + 7 * 3600 + 8 * 60 + 9)
    for core in ("mgba", "gambatte"):
        clean()
        put(GOLD, ".rtc", struct.pack("<Q", old_base))
        run(core)
        check(f"a .rtc in Gambatte's layout, as written before, is read by {NAME[core]}",
              base(got()) == (old_base, False), (len(got() or b""), base(got()), old_base))

    clean()
    put(GOLD, ".rtc", footer(COUNT, AT))
    for core in ("mgba", "gambatte", "mgba", "gambatte", "mgba"):
        run(core)
    check("the clock goes from mGBA to Gambatte and back with the same count",
          base(got()) == (GOLD_BASE, False), (len(got() or b""), base(got()), GOLD_BASE))

    clean()
    put(GOLD, ".rtc", footer(COUNT, AT, carry=True))
    run("gambatte")
    run("mgba")
    check("a carry goes with it", base(got()) == (GOLD_BASE, True), base(got()))

    for core in ("gambatte", "mgba"):
        clean()
        put(GOLD, ".srm", bytes(range(256)) * 128 + footer(COUNT, AT))
        log = run(core)
        check(f"a .sav with its footer at the end, and no .rtc, gives {NAME[core]} its clock",
              base(got()) == (GOLD_BASE, False) and "from the end of" in log,
              (len(got() or b""), base(got()), GOLD_BASE))

    clean()
    put(GOLD, ".rtc", footer(COUNT, 1000))
    log = run("gambatte")
    check("a footer whose time is no clock's (before 1997) is not read", "not read" in log,
          log[-400:])

    clean()
    put(OTHER, ".rtc", struct.pack("<Q", old_base))
    run("gambatte", game=OTHER)
    check("another cartridge's clock stays the core's own bytes",
          got(OTHER) == struct.pack("<Q", old_base), got(OTHER))
finally:
    shutil.rmtree(TMP, ignore_errors=True)

if fails:
    print(f"\n{len(fails)} gbclock check(s) failed")
    sys.exit(1)
print("\nok: the cartridge's clock is the same on the card whichever core runs the game")
