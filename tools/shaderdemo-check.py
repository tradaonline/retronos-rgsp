#!/usr/bin/env python3
"""The Shader list's pictures (src/shaderdemo.h) are Diatom's own filters.

    python3 tools/shaderdemo-check.py           check (make check-shaderdemo)
    python3 tools/shaderdemo-check.py --write   after make shaderdemo: record
                                                the filters' sources it was made from

res/shaderdemo/ holds, for each panel, every filter's picture and each old
screen's Strength steps, made by tools/shaderdemo.c from Diatom's filters in C.
The launcher reads a handheld's by its panel's size (dmode_surface: the
profile's panel, turned) and its payload carries that one folder alone
(ZYDEV_SHADERDEMO, mk/payload.sh). This fails when:
  - a handheld (config/handhelds) has a panel the tool makes no pictures for
    (a row in DEV, tools/shaderdemo.c), or its build carries another
    panel's (.shaderdemo in src/device/<id>_build.c, 1024x768 where it says
    none): its Shader list would show a black picture;
  - the pictures are not what tools/shaderdemo.c makes now (made again into a
    folder of its own and compared pixel for pixel);
  - a filter the Shader rows offer (SHADERS, src/app.h) has a picture missing;
  - Diatom's filters changed since the pictures were made: its GLSL
    (diatom/port/gles_shaders.h, Sharp-Shimmerless's pass through the CRT's) or the
    Brick's Sharp-Shimmerless on its CPU (diatom/port/brick.c). Port the change
    into tools/shaderdemo.c, run make shaderdemo, look at the pictures, set
    them beside a Pixel 2's (tools/shaderdemo-device.sh), and record them
    (--write).
"""
import hashlib
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEMO = ROOT / "res" / "shaderdemo"
SOURCES = DEMO / "SOURCES"
TOOL = ROOT / "build-native" / "shaderdemo"
# What a build carries where its .shaderdemo says none (mk/payload.sh)
DEFAULT_PANEL = "1024x768"
sys.path.insert(0, str(ROOT / "tools"))
from handhelds import ids  # noqa: E402


def panel_of(dev):
    """A handheld's panel as the launcher reads it: its profile's, turned"""
    text = (ROOT / ("src/device/%s_profile.c" % dev)).read_text(encoding="utf-8")
    m = re.search(r"\.panel_w\s*=\s*(\d+),\s*\.panel_h\s*=\s*(\d+),\s*\.turn\s*=\s*(\d+)", text)
    if not m:
        return None
    w, h, turn = (int(g) for g in m.groups())
    return "%dx%d" % ((h, w) if turn % 180 else (w, h))


def carried(dev):
    """The pictures its payload carries (ZYDEV_SHADERDEMO)"""
    text = (ROOT / ("config/device/%s.mk" % dev)).read_text(encoding="utf-8")
    m = re.search(r"^ZYDEV_SHADERDEMO\s*=\s*(\S+)", text, re.M)
    return m.group(1) if m else DEFAULT_PANEL


# Every panel a handheld has
PANELS = sorted({panel_of(d) for d in ids() if panel_of(d)}, key=lambda p: [int(n) for n in p.split("x")])


def between(path, start, end):
    """The text of `path` from the line with `start` to the line before `end`"""
    lines = path.read_text(encoding="utf-8").splitlines()
    a = next(i for i, l in enumerate(lines) if start in l)
    b = next(i for i, l in enumerate(lines) if i > a and end in l)
    return "\n".join(lines[a:b])


def brick_block(path):
    """The Brick's CPU Sharp-Shimmerless: its branch in the column map"""
    lines = path.read_text(encoding="utf-8").splitlines()
    a = next(i for i, l in enumerate(lines) if "if (filter >= DIATOM_FILTER_SHIMMERLESS) {" in l)
    b = next(i for i, l in enumerate(lines) if i > a and l.strip() == "continue;")
    return "\n".join(lines[a:b + 1])


def sources():
    """What the pictures stand for: each part's name and its text's sha256"""
    parts = {
        "diatom/port/gles_shaders.h (the filters' GLSL)":
            between(ROOT / "diatom/port/gles_shaders.h", "static const char *SHIMMERLESS_SHADER",
                    "/* Each filter's shader, in diatom_filter's order"),
        "res/shaders/dots.glsl": (ROOT / "res/shaders/dots.glsl").read_text(encoding="utf-8"),
        "res/shaders/colors.glsl": (ROOT / "res/shaders/colors.glsl").read_text(encoding="utf-8"),
        "diatom/port/brick.c (Sharp-Shimmerless on the CPU)": brick_block(ROOT / "diatom/port/brick.c"),
    }
    return {k: hashlib.sha256(v.encode("utf-8")).hexdigest() for k, v in parts.items()}


def offered():
    """The SHADERS' filter names, and which have a Strength row (the gpu ones)"""
    text = (ROOT / "src/app.h").read_text(encoding="utf-8")
    return re.findall(r'\{\s*"([a-z-]+)",\s*S_[A-Z_]+,\s*(true|false)\s*\}', text)


def main():
    write = sys.argv[1:] == ["--write"]
    bad = []
    if write:
        SOURCES.write_text("# What res/shaderdemo was made from (tools/shaderdemo-check.py --write)\n" +
                           "".join("%s  %s\n" % (h, k) for k, h in sources().items()), encoding="utf-8")
        print("wrote %s" % SOURCES.relative_to(ROOT))
        return 0
    # Diatom's filters, as when the pictures were made
    kept = {}
    if SOURCES.exists():
        for line in SOURCES.read_text(encoding="utf-8").splitlines():
            if line and not line.startswith("#"):
                h, k = line.split("  ", 1)
                kept[k] = h
    for k, h in sources().items():
        if kept.get(k) != h:
            bad.append("%s changed since res/shaderdemo was made: port it into tools/shaderdemo.c, "
                       "make shaderdemo, look, compare on a Pixel 2 (tools/shaderdemo-device.sh), and record it "
                       "(tools/shaderdemo-check.py --write)" % k)
    # Every handheld's panel, and its build carrying that panel's pictures
    for dev in ids():
        size = panel_of(dev)
        if not size:
            bad.append("src/device/%s_profile.c: no .panel_w, .panel_h and .turn to read its panel from" % dev)
        elif carried(dev) != size:
            bad.append("%s's panel is %s, but its payload carries res/shaderdemo/%s: set .shaderdemo = \"%s\" in "
                       "src/device/%s_build.c and run make device-files" % (dev, size, carried(dev), size, dev))
    # Every offered filter's pictures
    for panel in PANELS:
        for name, gpu in offered():
            want = [name + ".png"] + ([name + "-%d.png" % s for s in range(10, 100, 10)] if gpu == "true" else [])
            for f in want:
                if not (DEMO / panel / f).exists():
                    bad.append("res/shaderdemo/%s/%s is missing" % (panel, f))
    # The pictures are what the tool makes now
    if TOOL.exists():
        from PIL import Image, ImageChops

        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([str(TOOL), tmp], check=True)
            made_panels = sorted(p.name for p in Path(tmp).iterdir() if p.is_dir())
            for size in sorted(set(PANELS) - set(made_panels)):
                bad.append("no handheld's panel may lack pictures, and tools/shaderdemo.c makes none for %s: add its "
                           "row to DEV there (the 4:3 picture on the panel, the close-up at its pixels), then make "
                           "shaderdemo" % size)
            for size in sorted(set(made_panels) - set(PANELS)):
                bad.append("tools/shaderdemo.c makes pictures for %s, which no handheld's panel is (config/handhelds): "
                           "drop its row in DEV" % size)
            for panel in PANELS:
                made = sorted(p.name for p in (Path(tmp) / panel).glob("*.png"))
                held = sorted(p.name for p in (DEMO / panel).glob("*.png"))
                if made != held:
                    bad.append("res/shaderdemo/%s holds %d pictures, the tool makes %d" % (panel, len(held), len(made)))
                for name in sorted(set(made) & set(held)):
                    a = Image.open(Path(tmp) / panel / name).convert("RGB")
                    b = Image.open(DEMO / panel / name).convert("RGB")
                    if a.size != b.size or ImageChops.difference(a, b).getbbox():
                        bad.append("res/shaderdemo/%s/%s is not what tools/shaderdemo.c makes: make shaderdemo"
                                   % (panel, name))
    else:
        bad.append("no build-native/shaderdemo to make the pictures again with")
    for b in bad:
        print("FAIL " + b)
    if bad:
        return 1
    print("shaderdemo: %d pictures, each what Diatom's filters make of the scene, for every filter offered"
          % sum(len(list((DEMO / p).glob("*.png"))) for p in PANELS))
    return 0


if __name__ == "__main__":
    sys.exit(main())
