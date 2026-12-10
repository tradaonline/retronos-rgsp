#!/usr/bin/env python3
"""Generate a native 720x480 24-bit BGR BMP bootlogo.bmp for Anbernic RG SP (H700)."""
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent


def write_bmp_24(img, out_path):
    w, h = img.size
    rgb = img.convert('RGB')
    raw = rgb.tobytes('raw', 'BGR', 0, -1)  # bottom-up BGR, row stride 720*3=2160 (4-byte aligned)
    off = 54
    file_sz = off + len(raw)
    file_hdr = struct.pack('<2sIHHI', b'BM', file_sz, 0, 0, off)
    info_hdr = struct.pack('<IIIHHIIIIII', 40, w, h, 1, 24, 0, len(raw), 2835, 2835, 0, 0)
    assert len(file_hdr) + len(info_hdr) == off
    Path(out_path).write_bytes(file_hdr + info_hdr + raw)


def make_background(w, h):
    bg = Image.new('RGBA', (w, h), (13, 15, 21, 255))
    glow = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    cx, cy = w // 2, h // 2 - 14
    gd.ellipse([cx - 320, cy - 190, cx + 320, cy + 190], fill=(38, 46, 68, 95))
    gd.ellipse([cx - 210, cy - 120, cx + 210, cy + 120], fill=(79, 179, 165, 38))
    glow = glow.filter(ImageFilter.GaussianBlur(radius=75))
    bg = Image.alpha_composite(bg, glow)

    sl = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sl)
    for y in range(0, h, 4):
        sd.line([(0, y), (w, y)], fill=(0, 0, 0, 28), width=1)
    return Image.alpha_composite(bg, sl)


def draw_retro_handheld(base, cx, cy, s=1.0):
    sh = Image.new('RGBA', base.size, (0, 0, 0, 0))
    sd = ImageDraw.Draw(sh)
    hw, hh = int(64 * s), int(96 * s)
    sd.rounded_rectangle([cx - hw + int(3 * s), cy - hh + int(8 * s),
                          cx + hw + int(3 * s), cy + hh + int(8 * s)],
                         radius=int(16 * s), fill=(0, 0, 0, 145))
    sh = sh.filter(ImageFilter.GaussianBlur(radius=int(10 * s)))
    base.alpha_composite(sh)

    d = ImageDraw.Draw(base)
    x0, y0, x1, y1 = cx - hw, cy - hh, cx + hw, cy + hh
    d.rounded_rectangle([x0, y0, x1, y1], radius=int(14 * s),
                        fill=(236, 231, 220, 255), outline=(196, 189, 176, 255), width=max(2, int(2 * s)))
    bx0, by0 = x0 + int(12 * s), y0 + int(18 * s)
    bx1, by1 = x1 - int(12 * s), y0 + int(102 * s)
    d.rounded_rectangle([bx0, by0, bx1, by1], radius=int(8 * s), fill=(44, 50, 64, 255))

    sx0, sy0 = bx0 + int(14 * s), by0 + int(10 * s)
    sx1, sy1 = bx1 - int(10 * s), by1 - int(12 * s)
    d.rounded_rectangle([sx0, sy0, sx1, sy1], radius=int(4 * s), fill=(24, 52, 62, 255))
    horizon = sy0 + int((sy1 - sy0) * 0.62)
    sun_r = int(12 * s)
    d.ellipse([(sx0 + sx1) // 2 - sun_r, horizon - int(2 * s) - sun_r,
               (sx0 + sx1) // 2 + sun_r, horizon - int(2 * s) + sun_r],
              fill=(244, 162, 89, 255))
    d.rectangle([sx0, horizon, sx1, sy1], fill=(18, 38, 48, 255))
    d.line([(sx0, horizon), (sx1, horizon)], fill=(79, 179, 165, 255), width=max(1, int(2 * s)))

    dx, dy = x0 + int(34 * s), y0 + int(134 * s)
    arm, thick = int(16 * s), int(6 * s)
    d.rounded_rectangle([dx - thick, dy - arm, dx + thick, dy + arm], radius=int(2 * s), fill=(48, 52, 60, 255))
    d.rounded_rectangle([dx - arm, dy - thick, dx + arm, dy + thick], radius=int(2 * s), fill=(48, 52, 60, 255))

    br = int(8 * s)
    for (bx, by) in ((x1 - int(40 * s), y0 + int(138 * s)), (x1 - int(20 * s), y0 + int(126 * s))):
        d.ellipse([bx - br, by - br, bx + br, by + br], fill=(204, 62, 78, 255))


def draw_tracked_text(draw, x, y, text, font, fill, tracking=0, anchor_center=False):
    widths = [draw.textbbox((0, 0), ch, font=font)[2] for ch in text]
    total_w = sum(widths) + tracking * max(0, len(text) - 1)
    cur_x = x - total_w // 2 if anchor_center else x
    for ch, cw in zip(text, widths):
        draw.text((cur_x, y), ch, font=font, fill=fill)
        cur_x += cw + tracking
    return total_w


def main(out_path):
    scale = 2
    w, h = 720 * scale, 480 * scale
    img = make_background(w, h)
    draw = ImageDraw.Draw(img)

    cx, cy = w // 2, h // 2 - int(16 * scale)
    draw_retro_handheld(img, cx - int(190 * scale), cy, s=0.95 * scale)

    tx = cx - int(95 * scale)
    title_font = ImageFont.truetype(str(ROOT / 'res/fonts/title.ttf'), int(56 * scale))
    sub_font = ImageFont.truetype(str(ROOT / 'res/fonts/menu.ttf'), int(15 * scale))
    load_font = ImageFont.truetype(str(ROOT / 'res/fonts/menu.ttf'), int(14 * scale))

    draw_tracked_text(draw, tx + 2 * scale, cy - int(44 * scale) + 2 * scale,
                      'RETRONOS', title_font, (0, 0, 0, 110), tracking=int(4 * scale))
    word_w = draw_tracked_text(draw, tx, cy - int(44 * scale),
                               'RETRONOS', title_font, (245, 242, 235, 255), tracking=int(4 * scale))

    stripe_y = cy + int(22 * scale)
    stripe_h = int(4 * scale)
    seg_w = word_w // 3
    for i, col in enumerate([(232, 93, 74, 255), (244, 162, 89, 255), (79, 179, 165, 255)]):
        sx0 = tx + i * seg_w
        sx1 = tx + (word_w if i == 2 else (i + 1) * seg_w - int(3 * scale))
        draw.rounded_rectangle([sx0, stripe_y, sx1, stripe_y + stripe_h], radius=int(2 * scale), fill=col)

    draw_tracked_text(draw, tx + int(2 * scale), cy + int(36 * scale),
                      'RG SP  ·  RETRO NOSTALGIA OS', sub_font, (158, 166, 186, 255), tracking=int(3 * scale))
    draw_tracked_text(draw, w // 2, h - int(54 * scale),
                      'LOADING...', load_font, (118, 126, 146, 255),
                      tracking=int(6 * scale), anchor_center=True)

    final_img = img.resize((720, 480), Image.Resampling.LANCZOS)
    write_bmp_24(final_img, out_path)
    print(f'Wrote {final_img.size[0]}x{final_img.size[1]} Retronos RGSP bootlogo: {out_path}')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit(f'Usage: {sys.argv[0]} OUTPUT.bmp')
    main(sys.argv[1])
