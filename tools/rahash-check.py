#!/usr/bin/env python3
"""Do the C and Python hashers agree, over every ROM in the library?

    make check-rahash

Two implementations of RetroAchievements' per-console hash rules exist because
one has to run on the device and one has to run on a host. That is a
duplication, and this is what stops it being a drift: they are both run over
the same ROMs and every hash has to match.

Getting a rule wrong does not crash anything. It produces a hash RA has never
seen, which looks exactly like a game RA does not know - and there are twelve
of those in this library already, so the wrong answer hides among real ones.
"""
import hashlib
import importlib.util
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "build-native", "rahash-check")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def _rec(sector, size, name, flags=0):
    """One ISO 9660 directory record, as a disc writes it."""
    n = len(name)
    ln = 33 + n + (n + 1) % 2
    return (bytes([ln, 0]) + sector.to_bytes(4, "little") + sector.to_bytes(4, "big")
            + size.to_bytes(4, "little") + size.to_bytes(4, "big") + bytes(7)
            + bytes([flags, 0, 0]) + (1).to_bytes(2, "little") + (1).to_bytes(2, "big")
            + bytes([n]) + name + bytes(ln - 33 - n))


def _iso(path, root):
    """A 2048-byte-sector PlayStation image: a volume descriptor at 16, the
    root directory at 18, SYSTEM.CNF at 20 and a 4096-byte PS-X EXE at 21."""
    sec = [bytearray(2048) for _ in range(23)]
    pvd = sec[16]
    pvd[0:6] = b"\x01CD001"
    pvd[128:130] = (2048).to_bytes(2, "little")
    pvd[156:156 + 34] = _rec(18, 2048, b"\x00", flags=2)
    sec[18][:len(root)] = root
    sec[20][:29] = b"BOOT = cdrom:\\SLUS_000.01;1\r\n"
    exe = bytearray(4096)
    exe[0:8] = b"PS-X EXE"
    exe[28:32] = (2048).to_bytes(4, "little")
    exe[2048:] = bytes(range(256)) * 8
    sec[21], sec[22] = exe[:2048], exe[2048:]
    with open(path, "wb") as f:
        f.write(b"".join(sec))
    return b"SLUS_000.01" + bytes(exe)


def lzma_flags():
    """liblzma's flags from pkg-config (Homebrew's xz on a Mac), as the
    Makefile asks for them"""
    out = subprocess.run(["pkg-config", "--cflags", "--libs", "liblzma"],
                         capture_output=True, text=True)
    return out.stdout.split() if out.returncode == 0 else ["-llzma"]


HASH_SRC = ("rahash.c", "discimg.c", "chd.c", "flacdec.c")
# rahash-check.c builds rahashjob.c in itself (its job held until the second
# is asked), so it is a source to rebuild for, not one to link
HASH_DEPS = HASH_SRC + ("rahashjob.c", "rahashjob.h", "rahash.h")


def asan_build(out):
    """The C hasher under AddressSanitizer, once: the crafted images run
    there, so a read past a buffer fails here rather than on a card"""
    if os.path.exists(out) and os.path.getmtime(out) >= max(
            [os.path.getmtime(os.path.join(ROOT, "src", f)) for f in HASH_DEPS]
            + [os.path.getmtime(os.path.join(ROOT, "tools", "rahash-check.c"))]):
        return True
    cc = os.environ.get("CC", "cc")
    return subprocess.run([cc, "-std=gnu11", "-D_GNU_SOURCE", "-O1", "-g",
                           "-fsanitize=address", "-fno-omit-frame-pointer", "-o", out,
                           os.path.join(ROOT, "tools", "rahash-check.c")]
                          + [os.path.join(ROOT, "src", f) for f in HASH_SRC]
                          + ["-lz"] + lzma_flags() + ["-lpthread"],
                          capture_output=True).returncode == 0


def disc_fixtures(rac):
    """The PlayStation walk on two images made here, so it is checked with no
    library present: one well formed, whose hash is known independently of
    both hashers, and one whose last directory record names SYSTEM.CNF;1 with
    only its first five bytes inside the sector, and one whose record is
    shorter than its own name. That one must be refused by
    both, and the C side runs under AddressSanitizer where the compiler has
    it, so an over-read past the sector fails here rather than on a card."""
    import tempfile
    bad = 0
    tmp = tempfile.mkdtemp(prefix="rahash-")
    good = os.path.join(tmp, "good.iso")
    root = (_rec(18, 2048, b"\x00", 2) + _rec(18, 2048, b"\x01", 2)
            + _rec(20, 29, b"SYSTEM.CNF;1") + _rec(21, 4096, b"SLUS_000.01;1"))
    want = hashlib.md5(_iso(good, root)).hexdigest()
    crafted = os.path.join(tmp, "crafted.iso")
    def filler(n):                        # a well-formed record n long
        r = bytearray(_rec(19, 0, b"X").ljust(n, b"\0"))
        r[0] = n
        return bytes(r)
    # Seven of 254 and one of 232 reach byte 2010, so the scan gets there.
    trunc = bytearray((filler(254) * 7 + filler(232)).ljust(2048, b"\0"))
    trunc[2010] = 34                      # the last record the scan reads,
    trunc[2010 + 32] = 12                 # naming 12 bytes of which 5 fit
    trunc[2043:2048] = b"SYSTE"           # the sector: a match running off
                                          # its end
    _iso(crafted, bytes(trunc))
    short = os.path.join(tmp, "short.iso")
    r = bytearray(_rec(20, 29, b"SYSTEM.CNF;1"))
    r[32] = 40                            # a name longer than its record;
    _iso(short, bytes(r) + _rec(21, 4096, b"SLUS_000.01;1"))  # read on past
                                          # it, the image would hash

    asan = os.path.join(ROOT, "build-native", "rahash-check-asan")
    built = asan_build(asan)
    binary = asan if built else BIN
    if not built:
        print("  note: no AddressSanitizer here; the crafted images run unsanitized")
    out = subprocess.run([binary, "PS1", good, crafted, short],
                         capture_output=True, text=True)
    got = dict(reversed(l.split("\t", 1)) for l in out.stdout.splitlines())
    if "AddressSanitizer" in out.stderr or out.returncode not in (0, 1):
        bad += 1
        print("    C hasher read out of bounds on a crafted image:\n" + out.stderr[-2000:])
    for path, expect in ((good, want), (crafted, None), (short, None)):
        py = rac.ra_md5("PS1", path)
        c = got.get(path)
        c = None if c in (None, "FAILED") else c
        name = os.path.basename(path)
        if py != expect or c != expect:
            bad += 1
            print(f"    {name}: want {expect}, C {c}, python {py}")
        else:
            print(f"  ok  {name:<12} {expect or 'refused by both'}")
    return bad


def named_and_refused(rac):
    """An arcade or Neo Geo set hashes as its name, md5("mslug") for
    mslug.zip, whatever is in it; a Sega CD or Neo Geo CD disc and a Saturn
    .mds are refused by both hashers without being read. A PSP .cso or a
    Dreamcast .cdi that is not one is refused once read; a PSP .pbp is
    hashed whole, whatever is in it (rc_hash_psp). Files made here, so this
    runs with no library."""
    import tempfile
    bad = 0
    tmp = tempfile.mkdtemp(prefix="rahash-")
    cases = []
    for tag, name, want in (("NEOGEO", "mslug.zip", hashlib.md5(b"mslug").hexdigest()),
                            ("ARCADE", "ssf2.7z", hashlib.md5(b"ssf2").hexdigest()),
                            ("SEGACD", "Sonic CD (USA).chd", None),
                            ("NEOCD", "Metal Slug.cue", None),
                            ("PSP", "LittleBigPlanet.cso", None),
                            ("PSP", "Patapon.pbp", hashlib.md5(b"not a set, not a disc").hexdigest()),
                            ("DC", "Shenmue.cdi", None),
                            ("SATURN", "Nights.mds", None)):
        p = os.path.join(tmp, name)
        with open(p, "wb") as f:
            f.write(b"not a set, not a disc")
        cases.append((tag, p, want))
    for tag, p, want in cases:
        out = subprocess.run([BIN, tag, p], capture_output=True, text=True)
        c = out.stdout.partition("\t")[0].strip() or None
        c = None if c == "FAILED" else c
        py = rac.ra_md5(tag, p)
        name = os.path.basename(p)
        if py != want or c != want:
            bad += 1
            print(f"    {tag} {name}: want {want}, C {c}, python {py}")
        else:
            print(f"  ok  {tag:<7} {name:<20} {want or 'refused by both'}")
    return bad


def nds_cases(md5):
    """DS images made here, with what rcheevos's rc_hash_nintendo_ds hashes
    put together from their parts rather than by either hasher: the header's
    first 0x160 bytes, the ARM9 and ARM7 code and 0xA00 bytes of icon, where
    the header says; past a SuperCard's 512-byte header; a short icon filled
    with zeros; no hash for codes past 16 MB or a file under a header; and
    the image zipped beside a smaller file, hashed on the image."""
    import io
    import zipfile

    def image(icon_at=0x8000, size=0xA000, arm9_size=0x1000, arm7_size=0x800):
        # No period: a fill that repeats every 256 bytes reads the same past a
        # SuperCard's 512, and a hasher that forgot to skip it would pass
        import random
        d = bytearray(random.Random(1459).randbytes(size))
        for off, v in ((0x20, 0x4000), (0x2C, arm9_size), (0x30, 0x6000), (0x3C, arm7_size), (0x68, icon_at)):
            d[off:off + 4] = v.to_bytes(4, "little")
        return bytes(d)

    def parts(d, icon_at=0x8000):
        icon = d[icon_at:icon_at + 0xA00]
        return d[:0x160] + d[0x4000:0x5000] + d[0x6000:0x6800] + icon + bytes(0xA00 - len(icon))

    plain = image()
    sc = bytearray(512)
    sc[0:4] = b"\x2e\x00\x00\xea"
    sc[0xB0:0xB4] = b"\x44\x46\x96\x00"
    short = image(icon_at=0x9F00)
    zipped = io.BytesIO()
    with zipfile.ZipFile(zipped, "w") as z:
        z.writestr("readme.txt", b"a smaller file first")
        z.writestr("Plain.nds", plain)
    return (
        ("NDS", "Plain.nds", plain, md5(parts(plain))),
        ("NDS", "SuperCard.nds", bytes(sc) + plain, md5(parts(plain))),
        ("NDS", "Short Icon.nds", short, md5(parts(short, 0x9F00))),
        ("NDS", "Too Big.nds", image(arm9_size=0x1000000, arm7_size=1), None),
        ("NDS", "Tiny.nds", b"not a DS game", None),
        ("NDS", "Zipped.zip", zipped.getvalue(), md5(parts(plain))),
    )


def headers_and_orders(rac):
    """The container rules, on files made here: an A78 header, a Lynx header
    and an FDS header are not hashed; an N64 ROM is hashed in its .z64 order
    whichever of the three it is in, and a file that is none of them gets no
    hash; a MAME set hashes as its name; a DS game as its header, code and
    icon (nds_cases). Each case's hash is known without either hasher
    (rcheevos's rc_hash_7800, _lynx, _nes, _n64, _arcade, _nintendo_ds)."""
    import tempfile
    bad = 0
    tmp = tempfile.mkdtemp(prefix="rahash-")
    body = bytes(range(256)) * 16
    z64 = b"\x80\x37\x12\x40" + body
    v64 = bytearray(z64)
    v64[0::2], v64[1::2] = z64[1::2], z64[0::2]
    n64 = bytearray(z64)
    for k in range(4):
        n64[k::4] = z64[3 - k::4]
    md5 = lambda b: hashlib.md5(b).hexdigest()
    cases = (
        ("A7800", "Pole Position II.a78", b"\x01ATARI7800" + bytes(118) + body, md5(body)),
        ("A7800", "Headerless.a78", body, md5(body)),
        ("LYNX", "Chips Challenge.lnx", b"LYNX\0" + bytes(59) + body, md5(body)),
        ("NES", "Zelda no Densetsu.fds", b"FDS\x1a" + bytes(12) + body, md5(body)),
        ("N64", "Mario Kart 64.z64", z64, md5(z64)),
        ("N64", "Mario Kart 64.v64", bytes(v64), md5(z64)),
        ("N64", "Mario Kart 64.n64", bytes(n64), md5(z64)),
        ("N64", "Not a ROM.n64", b"\x00" + body, None),
        ("MAME", "mslug.zip", b"not read", md5(b"mslug")),
    ) + nds_cases(md5)
    for tag, name, data, want in cases:
        p = os.path.join(tmp, name)
        with open(p, "wb") as f:
            f.write(data)
        out = subprocess.run([BIN, tag, p], capture_output=True, text=True)
        c = out.stdout.partition("\t")[0].strip() or None
        c = None if c == "FAILED" else c
        py = rac.ra_md5(tag, p)
        if py != want or c != want:
            bad += 1
            print(f"    {tag} {name}: want {want}, C {c}, python {py}")
        else:
            print(f"  ok  {tag:<7} {name:<22} {want or 'refused by both'}")
    return bad


def containers(rac):
    """PlayStation, PSP and Dreamcast discs in every container ZyperOS
    reads, held to upstream rcheevos's hash of the plain image
    (tools/fixtures/rahash, tools/rahash-fixtures.py), and a Dreamcast
    .cdi to that same rcheevos through Flycast's own .cdi reader. The images
    are built again here (tools/discfix.py) and must be the bytes the
    fixtures were made from; the .chd files are chdman's, committed; the
    .cso, .pbp and .cdi files are made here from the images. Python has no
    CHD reader: it must give None for a .chd, and the C side the hash. Then
    broken containers - a CSO of version 2, a CHD cut short, a CHD with a
    byte of its map changed, a PBP whose index points past its end, a .cdi
    cut short or with a track's mark changed, a Dreamcast disc with no
    IP.BIN, no boot file or none named - which both must refuse, under
    AddressSanitizer where there is one."""
    import json
    import shutil
    import tempfile
    bad = 0
    fixdir = os.path.join(ROOT, "tools", "fixtures", "rahash")
    man = json.load(open(os.path.join(fixdir, "manifest.json")))
    fx = load("rahash_fixtures", os.path.join(ROOT, "tools", "rahash-fixtures.py"))
    dfx = sys.modules["discfix"]
    tmp = tempfile.mkdtemp(prefix="rahash-disc-")
    md5s = fx.sources(tmp)
    if md5s != man["sources"]:
        print(f"    tools/discfix.py builds other bytes than the fixtures were made from:\n"
              f"      now {md5s}\n      then {man['sources']}\n"
              f"    make them again: python3 tools/rahash-fixtures.py --ref ...")
        return 1
    H = man["hashes"]
    raw = open(os.path.join(tmp, "ps1.bin"), "rb").read()
    rawsub = open(os.path.join(tmp, "ps1sub.bin"), "rb").read()
    iso = open(os.path.join(tmp, "psp.iso"), "rb").read()

    def put(name, data):
        p = os.path.join(tmp, name)
        with open(p, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())
        return p

    cases = [  # (tag, path, want, python's want)
        ("PS1", os.path.join(tmp, "ps1.cue"), H["ps1"], H["ps1"]),
        ("PS1", os.path.join(tmp, "ps1sub.cue"), H["ps1sub"], H["ps1sub"]),
        ("PS1", put("ps1.pbp", dfx.pbp_psx(raw)), H["ps1"], H["ps1"]),
        ("PS1", put("ps1-stored.pbp", dfx.pbp_psx(raw, stored={0, 2})), H["ps1"], H["ps1"]),
        ("PS1", put("ps1-2discs.pbp", dfx.pbp_psx_multi([raw, rawsub])), H["ps1"], H["ps1"]),
        ("PS1", put("ps1-pbp.m3u", "#EXTM3U\nps1.pbp\nps1sub.cue\n"), H["ps1"], H["ps1"]),
        ("PSP", os.path.join(tmp, "psp.iso"), H["psp"], H["psp"]),
        ("PSP", put("psp.cso", dfx.cso(iso)), H["psp"], H["psp"]),
        ("PSP", put("psp-v0.cso", dfx.cso(iso, ver=0)), H["psp"], H["psp"]),
        ("PSP", put("psp-16k.cso", dfx.cso(iso, block=0x4000, align=2, plain_every=3)),
         H["psp"], H["psp"]),
        ("PSP", os.path.join(tmp, "psn.pbp"), H["psn"], H["psn"]),
    ]
    # The Dreamcast: a GD-ROM by its .gdi and its Redump-style .cue (track
    # 3 at 45000, which the .cue says only in its sectors' own headers), the
    # same with its boot file on track 5, past the end of track 3; and a
    # MIL-CD as each .cdi form. Each hash is also made here from its parts,
    # IP.BIN's 256 bytes and the boot file (rc_hash_dreamcast), so neither
    # hasher nor reference is the only word on it.
    for sub, split, key in (("dc", False, "dc"), ("dcsplit", True, "dcsplit")):
        parts = hashlib.md5(dfx.gdrom(split=split, small=True)[1]).hexdigest()
        if parts != H[key]:
            bad += 1
            print(f"    {sub}: rcheevos's hash {H[key]}, its parts' md5 {parts}")
        cases.append(("DC", os.path.join(tmp, sub, "disc.gdi"), H[key], H[key]))
        cases.append(("DC", os.path.join(tmp, sub, "disc.cue"), H[key], H[key]))
    # A game on two discs by its .m3u: its first disc's hash, whichever the
    # second is, a "#" line and a "|label" left out (rcheevos's playlist)
    cases.append(("DC", put("dc.m3u", "#EXTM3U\ndc/disc.gdi|Disc 1\ndcsplit/disc.cue\n"), H["dc"], H["dc"]))
    cases.append(("DC", put("dc-self.m3u", "dc-self.m3u\n"), None, None))
    if hashlib.md5(dfx.milcd()[1]).hexdigest() != H["dccdi"]:
        bad += 1
        print(f"    dc.cdi: the reference's hash {H['dccdi']} is not its parts' md5")
    for ss, v in fx.CDIS:
        cases.append(("DC", put(fx.cdi_name(ss, v), dfx.milcd(ss=ss, version=v)[0]),
                      H["dccdi"], H["dccdi"]))
    for name, info in sorted(man["chd"].items()):
        p = os.path.join(tmp, name)
        shutil.copy(os.path.join(fixdir, name), p)
        cases.append((info["system"], p, info["hash"], None))
    cases.append(("PS1", put("ps1-chd.m3u", "ps1-cd.chd\n"), H["ps1"], None))
    # Broken: each must be refused, and must not read out of bounds
    v2 = bytearray(dfx.cso(iso))
    v2[20] = 2
    chd = open(os.path.join(fixdir, "psp-dvd.chd"), "rb").read()
    mapat = int.from_bytes(chd[40:48], "big")
    badmap = bytearray(chd)
    badmap[mapat + 20] ^= 0x5a
    pbp = bytearray(dfx.pbp_psx(raw))
    psar = int.from_bytes(pbp[36:40], "little")
    # Block 1: sectors 16 to 31, the volume descriptor's (block 0 is never read)
    pbp[psar + 0x4020:psar + 0x4024] = (0x7ffffff0).to_bytes(4, "little")
    ps1chd = open(os.path.join(fixdir, "ps1-cd.chd"), "rb").read()
    cdi = dfx.milcd()[0]
    badmark = bytearray(cdi)
    descat = len(cdi) - int.from_bytes(cdi[-4:], "little")
    badmark[descat + 2 + 2 + 4 + 3] ^= 0xff        # session 1, track 1's mark
    dcbad = os.path.join(tmp, "dcbad")
    os.makedirs(dcbad, exist_ok=True)

    def dc_variant(name, ip_change=None, drop=None):
        """The GD-ROM again, IP.BIN changed or a track file left out"""
        files, _ = dfx.gdrom(small=True)
        for n, b in files.items():
            if n == drop:
                continue
            if ip_change and n == "track03.bin":
                raw = bytearray(b)
                ip = bytearray(raw[16:16 + 2048])
                ip_change(ip)
                raw[0:2352] = dfx.mode1(dfx.GD_HD, bytes(ip))
                b = bytes(raw)
            with open(os.path.join(dcbad, f"{name}-{n}"), "wb") as f:
                f.write(b)
        gdi = files["disc.gdi"].decode().replace("track0", f"{name}-track0")
        return put(os.path.join("dcbad", f"{name}.gdi"), gdi)

    def no_katana(ip):
        ip[0:16] = b"SEGA SEGASATURN "

    def no_boot(ip):
        ip[96:112] = b" " * 16

    def missing_boot(ip):
        ip[96:112] = b"2ND_READ.BIN    "
    # A Redump .cue whose last track holds only its boot file of 11
    # sectors: rcheevos's own reader looks for a sector header at the
    # track's sector 16, finds none, and falls back to the sheet's place for
    # the track, which is not the disc's, so it reads no file and gives no
    # hash (checked against upstream, 2026-11-19). Both hashers give none.
    short = os.path.join(tmp, "dcshort")
    os.makedirs(short, exist_ok=True)
    for n, b in dfx.gdrom(split=True, small=True, exe=0x5432)[0].items():
        with open(os.path.join(short, n), "wb") as f:
            f.write(b)
    cases += [
        ("DC", put("dc-cut.cdi", cdi[:-3]), None, None),
        ("DC", put("dc-cutdesc.cdi", cdi[:descat + 40] + cdi[-8:]), None, None),
        ("DC", put("dc-badmark.cdi", bytes(badmark)), None, None),
        ("DC", put("dc-notacdi.cdi", b"not a disc" * 30), None, None),
        ("DC", dc_variant("saturn", no_katana), None, None),
        ("DC", dc_variant("noboot", no_boot), None, None),
        ("DC", dc_variant("noexe", missing_boot), None, None),
        ("DC", dc_variant("notrack3", drop="track03.bin"), None, None),
        ("DC", os.path.join(short, "disc.cue"), None, None),
        ("DC", put("dc-cut.chd", open(os.path.join(fixdir, "dc-gd.chd"), "rb").read()[:60000]), None, None),
        ("DC", put("dc-ps1.chd", ps1chd), None, None),
    ]
    cases += [
        ("PSP", put("v2.cso", bytes(v2)), None, None),
        ("PSP", put("cut.chd", chd[:len(chd) // 2]), None, None),
        ("PSP", put("badmap.chd", bytes(badmap)), None, None),
        ("PS1", put("cut-ps1.chd", ps1chd[:len(ps1chd) * 2 // 3]), None, None),
        ("PS1", put("badindex.pbp", bytes(pbp)), None, None),
        ("PS1", put("notachd.chd", b"MComprHD" + bytes(200)), None, None),
    ]
    asan = os.path.join(ROOT, "build-native", "rahash-check-asan")
    binary = asan if asan_build(asan) else BIN
    # A first play's hash on its own thread (src/rahashjob.h): the same
    # hash, for the set it was started for; and a file with none says so
    for path, want in ((os.path.join(fixdir, "psp-dvd.chd"), H["psp"]),
                       (os.path.join(tmp, "v2.cso"), "none")):
        out = subprocess.run([binary, "--job", "PSP", path, "the.set"], capture_output=True, text=True)
        if out.returncode or out.stdout.strip() != f"{want}\tthe.set":
            bad += 1
            print(f"    --job {os.path.basename(path)}: want {want}, exit {out.returncode}: "
                  f"{out.stdout.strip()} {out.stderr[-500:]}")
        else:
            print(f"  ok  job  {os.path.basename(path):<16} {want}, on its own thread")
    for tag in ("PS1", "PSP", "DC"):
        mine = [c for c in cases if c[0] == tag]
        out = subprocess.run([binary, tag] + [c[1] for c in mine], capture_output=True, text=True)
        if "AddressSanitizer" in out.stderr or out.returncode not in (0, 1):
            bad += 1
            print("    C hasher crashed or read out of bounds:\n" + out.stderr[-3000:])
        got = {p: h for h, _, p in (l.partition("\t") for l in out.stdout.splitlines())}
        for _, path, want, pywant in mine:
            c = got.get(path)
            c = None if c in (None, "FAILED") else c
            py = rac.ra_md5(tag, path)
            name = os.path.basename(path)
            if c != want or py != pywant:
                bad += 1
                print(f"    {tag} {name}: want {want} (python {pywant}), C {c}, python {py}")
            else:
                print(f"  ok  {tag:<4} {name:<16} {want or 'refused by both'}")
    shutil.rmtree(tmp, ignore_errors=True)
    return bad


# The shelves whose every kind of file is a disc with no walk here: a game of
# one has no hash, so its Achievements rows say "not for this system" rather
# than "not checked yet" (src/rahash.h, ra_hash_support). A systems.cfg line
# that changes the list has to change it here, on purpose.
NO_SYSTEM = {"SEGACD", "3DO", "SATURN", "NEOCD"}


def support(rac):
    """ra_hash_support, which reads no file, against systems.cfg: which
    shelves have no hash at all, what a refused file on a shelf that has one
    is, and that each kind it refuses both hashers refuse as a real file, so
    a row never says no hash for a game one of them would hash."""
    import tempfile
    bad = 0
    systems = rac.systems_from_cfg(os.path.join(ROOT, "config", "systems.cfg"))
    tmp = tempfile.mkdtemp(prefix="rahash-")
    found = set()
    for folder, tag, exts in systems:
        names = [f"Game.{e}" for e in sorted(exts)]
        if not names:
            continue
        out = subprocess.run([BIN, "--support", tag, ",".join(sorted(exts))] + names,
                             capture_output=True, text=True)
        said = dict(reversed(l.split("\t", 1)) for l in out.stdout.splitlines())
        if set(said.values()) == {"system"}:
            found.add(tag)
        # Each name it said has no hash, as a real file: both must refuse it
        refused = [n for n in names if said.get(n) in ("file", "system")]
        files = []
        for n in refused:
            p = os.path.join(tmp, tag, n)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(b"neither a disc nor a cartridge")
            files.append(p)
        if not files:
            continue
        hashed = subprocess.run([BIN, tag] + files, capture_output=True, text=True)
        c = {pp: h for h, _, pp in (l.partition("\t") for l in hashed.stdout.splitlines())}
        for n, p in zip(refused, files):
            py = rac.ra_md5(tag, p)
            if c.get(p) != "FAILED" or py is not None:
                bad += 1
                print(f"    {tag} {n}: said {said[n]}, yet C {c.get(p)}, python {py}")
    if found != NO_SYSTEM:
        bad += 1
        print(f"    no hash for the shelf: {sorted(found)}, want {sorted(NO_SYSTEM)}")
    else:
        print(f"  ok  not for this system: {' '.join(sorted(found))}")
    cases = (("PSP", "iso,cso,chd,pbp", "LittleBigPlanet.chd", "ok"),
             ("PSP", "iso,cso,chd,pbp", "Patapon.cso", "ok"),
             ("PSP", "iso,cso,chd,pbp", "Patapon.pbp", "ok"),
             ("PSP", "iso,cso,chd,pbp", "Lumines.iso", "ok"),
             ("PS1", "cue,chd,pbp,m3u,ccd,toc,iso,mdf,cbn,exe", "Spyro.chd", "ok"),
             ("PS1", "cue,chd,pbp,m3u,ccd,toc,iso,mdf,cbn,exe", "Spyro.pbp", "ok"),
             ("PS1", "cue,chd,pbp,m3u,ccd,toc,iso,mdf,cbn,exe", "Spyro.ccd", "file"),
             ("PS1", "cue,chd,pbp,m3u,ccd,toc,iso,mdf,cbn,exe", "Spyro.cue", "ok"),
             ("PCE", "pce,sgx,cue,ccd,chd,toc,m3u,zip", "Ys I & II.cue", "file"),
             ("PCE", "pce,sgx,cue,ccd,chd,toc,m3u,zip", "Bonk.pce", "ok"),
             ("NES", "nes,fds,unf,unif,zip", "Contra.nes", "ok"),
             ("NEOGEO", "zip,7z", "mslug.zip", "ok"),
             ("DC", "chd,cdi,gdi,cue", "Crazy Taxi 2.chd", "ok"),
             ("DC", "chd,cdi,gdi,cue", "Sonic Adventure 2.cdi", "ok"),
             ("DC", "chd,cdi,gdi,cue", "Ikaruga.gdi", "ok"),
             ("DC", "chd,cdi,gdi,cue", "Ikaruga.cue", "ok"),
             ("DC", "chd,cdi,gdi,cue", "Shenmue.mds", "file"),
             ("DC", "chd,cdi,gdi,cue,m3u", "Shenmue.m3u", "ok"),
             ("SEGACD", "", "Sonic CD.chd", "file"))
    for tag, exts, name, want in cases:
        out = subprocess.run([BIN, "--support", tag, exts, name],
                             capture_output=True, text=True)
        got = out.stdout.partition("\t")[0]
        if got != want:
            bad += 1
            print(f"    {tag} {name} ({exts or 'any file'}): want {want}, got {got}")
        else:
            print(f"  ok  {tag:<7} {name:<20} {want}")
    return bad


def main():
    rac = load("ra_check", os.path.join(ROOT, "tools", "ra-check.py"))
    if headers_and_orders(rac):
        print("\nFAIL: cartridge headers, N64 byte orders and MAME names")
        return 1
    if disc_fixtures(rac):
        print("\nFAIL: the PlayStation disc walk")
        return 1
    if named_and_refused(rac):
        print("\nFAIL: arcade names and refused discs")
        return 1
    if support(rac):
        print("\nFAIL: which games have no hash, by name (ra_hash_support)")
        return 1
    if containers(rac):
        print("\nFAIL: PlayStation and PSP discs in .chd, .cso and .pbp")
        return 1
    roms = sys.argv[1] if len(sys.argv) > 1 else \
        os.path.join(ROOT, "ZyperOS-Test-Set", "Roms")
    if not os.path.isdir(roms):
        print(f"  skip: no ROM library at {roms}")
        return 0

    systems = rac.systems_from_cfg(os.path.join(ROOT, "config", "systems.cfg"))
    total = mismatched = failed = 0
    for folder, tag, exts in systems:
        d = os.path.join(roms, folder)
        if not os.path.isdir(d):
            continue
        files = [os.path.join(d, f) for f in sorted(os.listdir(d))
                 if not f.startswith(".")
                 and os.path.isfile(os.path.join(d, f))
                 and (not exts or os.path.splitext(f)[1][1:].lower() in exts)]
        if not files:
            continue

        out = subprocess.run([BIN, tag] + files, capture_output=True, text=True)
        got = {}
        for line in out.stdout.splitlines():
            h, _, p = line.partition("\t")
            got[p] = h

        n = 0
        for p in files:
            want = rac.ra_md5(tag, p)
            have = got.get(p)
            if want is None and p.lower().endswith(".chd") and tag in ("PS1", "PSP", "DC"):
                # Python has no CHD reader; containers() holds the C one to
                # rcheevos instead
                continue
            if want is None:
                # Nothing to hash. The C side has to agree there is
                # nothing, rather than hash something else.
                if have not in (None, "FAILED"):
                    mismatched += 1
                    print(f"    C hashed what Python cannot: {os.path.basename(p)}")
                continue
            total += 1
            n += 1
            if have is None or have == "FAILED":
                failed += 1
                print(f"    C hasher failed: {os.path.basename(p)}")
            elif have != want:
                mismatched += 1
                print(f"    MISMATCH {os.path.basename(p)}\n"
                      f"      C      {have}\n      python {want}")
        print(f"  {folder:<20} {n:>3}")

    print(f"\n  {total} ROMs, {mismatched} mismatched, {failed} unreadable")
    if mismatched or failed:
        return 1
    print("\nok: both hashers agree on every ROM")
    return 0


if __name__ == "__main__":
    sys.exit(main())
