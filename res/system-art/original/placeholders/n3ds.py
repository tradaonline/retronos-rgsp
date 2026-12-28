#!/usr/bin/env python3
"""Nintendo 3DS system art renderer; Python 3.9+ and Pillow 9.1+.

Renders the Cosmo Black Nintendo 3DS animated startup inside the upper 5:3 and
lower 4:3 LCD rectangles of source/3DS.png while keeping every pixel of the
hardware shell and controls fixed.

    python3 res/system-art/original/placeholders/n3ds.py
"""
import hashlib
import io
import json
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

HERE = Path(__file__).resolve().parent
ART = HERE.parent
KEY, NAME = "3DS", "Nintendo 3DS"
CELL = 256

# Inner LCD rectangles on the 256x256 downsampled source (1px clear of bezels)
TOP_LCD = (72, 49, 183, 117)
BOT_LCD = (87, 154, 168, 212)

# Clean crisp 5x7 / 4x7 pixel glyphs for "NINTENDO" and bold 7x11 for "3DS"
SMALL_FONT = {
    "N": ("1001", "1101", "1011", "1001", "1001"),
    "I": ("111", "010", "010", "010", "111"),
    "T": ("111", "010", "010", "010", "010"),
    "E": ("111", "100", "110", "100", "111"),
    "D": ("110", "101", "101", "101", "110"),
    "O": ("010", "101", "101", "101", "010"),
    " ": ("00", "00", "00", "00", "00"),
}

BIG_FONT = {
    "3": (
        "0111110",
        "1100011",
        "0000011",
        "0011110",
        "0000011",
        "1100011",
        "0111110",
    ),
    "D": (
        "1111100",
        "1100110",
        "1100011",
        "1100011",
        "1100011",
        "1100110",
        "1111100",
    ),
    "S": (
        "0111110",
        "1100011",
        "1100000",
        "0111110",
        "0000011",
        "1100011",
        "0111110",
    ),
}

# Frame timeline: (pose_index, duration_ms)
# Pose 0: idle pale LCD
# Pose 1: backlight wake
# Pose 2..4: stereoscopic cyan/red 3D convergence sweep
# Pose 5: crisp still (NINTENDO 3DS + bottom HOME menu grid)
# Pose 6: subtle bottom tile pulse + bright red 3D
# Pose 7: fade back
FRAMES = [
    (0, 400),
    (1, 180),
    (2, 110),
    (3, 110),
    (4, 110),
    (5, 1800),
    (6, 450),
    (5, 900),
    (7, 240),
]
STILL_TIME_MS = 400 + 180 + 110 + 110 + 110  # lands exactly on pose 5


def draw_small(draw, x, y, text, color, scale=1):
    cx = x
    for ch in text:
        rows = SMALL_FONT[ch]
        for r, line in enumerate(rows):
            for c, bit in enumerate(line):
                if bit == "1":
                    draw.rectangle(
                        [cx + c * scale, y + r * scale,
                         cx + (c + 1) * scale - 1, y + (r + 1) * scale - 1],
                        fill=color,
                    )
        cx += (len(rows[0]) + 1) * scale


def draw_big(draw, x, y, text, color, scale=2):
    cx = x
    for ch in text:
        rows = BIG_FONT[ch]
        for r, line in enumerate(rows):
            for c, bit in enumerate(line):
                if bit == "1":
                    draw.rectangle(
                        [cx + c * scale, y + r * scale,
                         cx + (c + 1) * scale - 1, y + (r + 1) * scale - 1],
                        fill=color,
                    )
        cx += (len(rows[0]) + 1) * scale


def measure_small(text, scale=1):
    return sum((len(SMALL_FONT[ch][0]) + 1) * scale for ch in text) - scale


def measure_big(text, scale=2):
    return sum((len(BIG_FONT[ch][0]) + 1) * scale for ch in text) - scale


def blend_rgb(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3)) + (255,)


def draw_logo(draw, x0, y0, x1, y1, offset_3d=0, alpha_t=1.0, red_bright=False):
    cx = (x0 + x1) // 2
    cy = (y0 + y1) // 2
    bg = (252, 253, 255)
    dark = blend_rgb(bg, (38, 42, 52), alpha_t)
    red_target = (232, 34, 46) if red_bright else (206, 24, 36)
    red = blend_rgb(bg, red_target, alpha_t)
    cyan = blend_rgb(bg, (32, 178, 226), alpha_t * 0.65)
    pink = blend_rgb(bg, (238, 62, 78), alpha_t * 0.65)

    # Top line: NINTENDO (small crisp)
    nw = measure_small("NINTENDO", scale=1)
    nx = cx - nw // 2
    ny = cy - 15
    draw_small(draw, nx, ny, "NINTENDO", dark, scale=1)

    # Thin subtle divider rule
    draw.rectangle([cx - 34, ny + 8, cx + 34, ny + 8], fill=blend_rgb(bg, (212, 218, 228), alpha_t))

    # Main 3DS wordmark: red "3D" + dark "S"
    w3d = measure_big("3D", scale=2)
    ws = measure_big("S", scale=2)
    total = w3d + 2 + ws
    bx = cx - total // 2
    by = ny + 12

    if offset_3d > 0:
        draw_big(draw, bx - offset_3d, by, "3D", cyan, scale=2)
        draw_big(draw, bx + offset_3d, by, "3D", pink, scale=2)
        draw_big(draw, bx + w3d + 2 - max(1, offset_3d // 2), by, "S", cyan, scale=2)
        draw_big(draw, bx + w3d + 2 + max(1, offset_3d // 2), by, "S", pink, scale=2)
    else:
        draw_big(draw, bx, by, "3D", red, scale=2)
        draw_big(draw, bx + w3d + 2, by, "S", dark, scale=2)


def draw_bottom_home(draw, x0, y0, x1, y1, alpha_t=1.0, active_tile=1):
    bg = (248, 250, 253)
    # Minimal 3DS HOME top bar
    bar = blend_rgb(bg, (224, 230, 238), alpha_t)
    draw.rectangle([x0, y0, x1, y0 + 7], fill=bar)
    # Tiny status dots in top bar
    draw.rectangle([x0 + 4, y0 + 2, x0 + 8, y0 + 5], fill=blend_rgb(bg, (76, 178, 96), alpha_t))
    draw.rectangle([x1 - 12, y0 + 2, x1 - 4, y0 + 5], fill=blend_rgb(bg, (88, 152, 226), alpha_t))

    # 3x2 icon tile grid (signature 3DS HOME Menu layout)
    cols, rows = 3, 2
    tw, th = 16, 14
    gx, gy = 6, 5
    grid_w = cols * tw + (cols - 1) * gx
    grid_h = rows * th + (rows - 1) * gy
    sx = (x0 + x1 + 1 - grid_w) // 2
    sy = y0 + 13
    colors = [
        (220, 74, 74),
        (56, 148, 228),
        (74, 184, 108),
        (232, 168, 56),
        (146, 106, 214),
        (178, 186, 198),
    ]
    for idx in range(cols * rows):
        c, r = idx % cols, idx // cols
        tx = sx + c * (tw + gx)
        ty = sy + r * (th + gy)
        frame_col = blend_rgb(bg, (64, 156, 238), alpha_t) if idx == active_tile else blend_rgb(bg, (206, 212, 222), alpha_t)
        draw.rectangle([tx - 1, ty - 1, tx + tw, ty + th], fill=frame_col)
        draw.rectangle([tx, ty, tx + tw - 1, ty + th - 1], fill=blend_rgb(bg, (255, 255, 255), alpha_t))
        fill_col = blend_rgb(bg, colors[idx], alpha_t * (0.95 if idx == active_tile else 0.72))
        draw.rectangle([tx + 2, ty + 2, tx + tw - 3, ty + th - 3], fill=fill_col)

    # Bottom Open bar hint
    draw.rectangle([x0 + 20, y1 - 7, x1 - 20, y1 - 3], fill=blend_rgb(bg, (200, 210, 224), alpha_t))


def render_pose(base, pose):
    img = base.copy()
    d = ImageDraw.Draw(img)
    tx0, ty0, tx1, ty1 = TOP_LCD
    bx0, by0, bx1, by1 = BOT_LCD

    if pose == 0:
        # Pale idle LCDs (slightly softer than lit)
        d.rectangle(TOP_LCD, fill=(202, 206, 214, 255))
        d.rectangle(BOT_LCD, fill=(202, 206, 214, 255))
    elif pose == 1:
        # Backlight turning on
        d.rectangle(TOP_LCD, fill=(236, 240, 246, 255))
        d.rectangle(BOT_LCD, fill=(236, 240, 246, 255))
    elif pose in (2, 3, 4):
        d.rectangle(TOP_LCD, fill=(252, 253, 255, 255))
        d.rectangle(BOT_LCD, fill=(248, 250, 253, 255))
        off = {2: 6, 3: 4, 4: 2}[pose]
        t = {2: 0.45, 3: 0.72, 4: 0.90}[pose]
        draw_logo(d, tx0, ty0, tx1, ty1, offset_3d=off, alpha_t=t)
        draw_bottom_home(d, bx0, by0, bx1, by1, alpha_t=t * 0.65, active_tile=1)
    elif pose == 5:
        # Crisp still pose
        d.rectangle(TOP_LCD, fill=(252, 253, 255, 255))
        d.rectangle(BOT_LCD, fill=(248, 250, 253, 255))
        draw_logo(d, tx0, ty0, tx1, ty1, offset_3d=0, alpha_t=1.0, red_bright=False)
        draw_bottom_home(d, bx0, by0, bx1, by1, alpha_t=1.0, active_tile=1)
    elif pose == 6:
        # Subtle highlight pulse on 3D and next HOME tile
        d.rectangle(TOP_LCD, fill=(252, 253, 255, 255))
        d.rectangle(BOT_LCD, fill=(248, 250, 253, 255))
        draw_logo(d, tx0, ty0, tx1, ty1, offset_3d=0, alpha_t=1.0, red_bright=True)
        draw_bottom_home(d, bx0, by0, bx1, by1, alpha_t=1.0, active_tile=2)
    elif pose == 7:
        # Soft dim before looping
        d.rectangle(TOP_LCD, fill=(230, 234, 242, 255))
        d.rectangle(BOT_LCD, fill=(230, 234, 242, 255))
        draw_logo(d, tx0, ty0, tx1, ty1, offset_3d=0, alpha_t=0.35)
        draw_bottom_home(d, bx0, by0, bx1, by1, alpha_t=0.35, active_tile=1)
    return img


def png_bytes(image):
    stream = io.BytesIO()
    image.save(stream, format="PNG", optimize=True, compress_level=9)
    return stream.getvalue()


def sha(data):
    return hashlib.sha256(data).hexdigest()


def motion_bounds(cells):
    box = None
    for cell in cells[1:]:
        diff = ImageChops.difference(cell, cells[0]).getbbox(alpha_only=False)
        if diff:
            box = diff if box is None else (
                min(box[0], diff[0]), min(box[1], diff[1]),
                max(box[2], diff[2]), max(box[3], diff[3]),
            )
    return [box[0], box[1], box[2] - box[0], box[3] - box[1]]


def main():
    source_name = f"source/{KEY}.png"
    renderer_name = f"placeholders/{Path(__file__).name}"
    source_path = ART / source_name
    source_raw = source_path.read_bytes()

    base = Image.open(io.BytesIO(source_raw)).convert("RGBA")
    if base.size != (CELL, CELL):
        base = base.resize((CELL, CELL), Image.Resampling.LANCZOS)
    # Clear hidden RGB under transparent pixels
    hidden = base.getchannel("A").point(lambda v: 255 if v == 0 else 0)
    base.paste((0, 0, 0, 0), mask=hidden)

    cells = [render_pose(base, i) for i in range(8)]
    cols, rows = 4, 2
    atlas = Image.new("RGBA", (cols * CELL, rows * CELL))
    for i, cell in enumerate(cells):
        atlas.paste(cell, ((i % cols) * CELL, (i // cols) * CELL))

    atlas_png = png_bytes(atlas)
    still_png = png_bytes(cells[5])

    animations = ART / "animations"
    (animations / f"{KEY}.png").write_bytes(atlas_png)
    (animations / f"{KEY}-still.png").write_bytes(still_png)

    meta = {
        "key": KEY,
        "name": NAME,
        "description": "Cosmo Black Nintendo 3DS: 3D stereoscopic convergence startup across both LCD screens",
        "cell": CELL,
        "cols": cols,
        "rows": rows,
        "unique": len(cells),
        "duration_ms": sum(ms for _, ms in FRAMES),
        "kind": "system",
        "static": False,
        "expected_poses": len(cells),
        "motion_bounds": motion_bounds(cells),
        "frames": [{"tile": t, "ms": ms} for t, ms in FRAMES],
        "still_time_ms": STILL_TIME_MS,
        "decoded_atlas_bytes": atlas.width * atlas.height * 4,
        "inputs": [source_name],
        "renderers": [renderer_name],
        "input_sha256": {source_name: sha(source_raw)},
        "renderer_sha256": {renderer_name: sha(Path(__file__).read_bytes())},
        "atlas": f"{KEY}.png",
        "still": f"{KEY}-still.png",
        "atlas_sha256": sha(atlas_png),
        "still_sha256": sha(still_png),
    }
    (animations / f"{KEY}.json").write_text(json.dumps(meta, indent=2) + "\n")

    assets = [json.loads(p.read_text()) for p in sorted(animations.glob("*.json")) if p.name != "catalogue.json"]
    catalogue = {
        "schema": 1,
        "cell": CELL,
        "assets": assets,
        "total_png_bytes": sum(p.stat().st_size for p in animations.glob("*.png")),
        "largest_decoded_atlas_bytes": max(a["decoded_atlas_bytes"] for a in assets),
    }
    (animations / "catalogue.json").write_text(json.dumps(catalogue, indent=2) + "\n")

    manifest_path = ART / "manifest.json"
    manifest = json.loads(manifest_path.read_text())
    manifest["selected_sources"][KEY] = source_name
    manifest["sources"] = sorted(
        [s for s in manifest["sources"] if s["file"] != source_name] +
        [{"file": source_name, "selected": True, "sha256": sha(source_raw), "bytes": len(source_raw)}],
        key=lambda s: s["file"],
    )
    shelves = sum(1 for a in assets if a["kind"] == "system")
    manifest["system_count"] = manifest["verification"]["systems"] = shelves
    manifest["design_count"] = manifest["verification"]["designs"] = len(assets)
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")

    index_path = ART / "source-index.json"
    index = [e for e in json.loads(index_path.read_text()) if e["key"] != KEY]
    index.append({"key": KEY, "name": NAME, "file": source_name})
    index_path.write_text(json.dumps(index, indent=2) + "\n")
    print(f"{KEY}: rendered {len(cells)} poses; motion_bounds={meta['motion_bounds']}")


if __name__ == "__main__":
    main()
