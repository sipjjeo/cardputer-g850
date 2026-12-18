#!/usr/bin/env python3
"""Compose the g850zero app icon.

Takes the AI-rendered hybrid device art (PC-G850V aluminium lid + Cardputer Zero
keyboard deck, blank phosphor screen) and burns a crisp dot-matrix "G850" into
the LCD panel using the app's own 5x7 font, with bloom and scanlines.
Output: assets/g850zero.png (256x256) + docs/icon previews.
"""
import os
import re
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
ZERO = os.path.dirname(HERE)
SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ZERO, "docs", "icon", "screen_blank.png")
OUT256 = os.path.join(ZERO, "assets", "g850zero.png")
PREVIEW = os.path.join(ZERO, "docs", "icon")

GREEN = (168, 255, 112)


def load_font():
    txt = open(os.path.join(ZERO, "src", "font5x7.h"), encoding="utf-8", errors="replace").read()
    rows = re.findall(r"\{\s*([0-9,\s]+)\s*\}\s*,\s*//\s*'(.)'", txt)
    table = {}
    for nums, ch in rows:
        vals = [int(v) for v in nums.split(",") if v.strip()]
        if len(vals) == 7:
            table[ch] = vals
    return table


def screen_box(im):
    """Bounding box of the phosphor panel: green-dominant pixels in the upper part."""
    w, h = im.size
    px = im.load()
    # coarse mask: green-dominant panel pixels
    sc = 4
    mw, mh = w // sc, h // sc
    mask = [[False] * mw for _ in range(mh)]
    for y in range(mh):
        for x in range(mw):
            r, g, b = px[x * sc, y * sc][:3]
            mask[y][x] = (g > 32 and g > r + 10 and g > b + 6)
    # close small gaps (scanlines, reflections) so the panel forms one blob
    for _ in range(3):
        grown = [row[:] for row in mask]
        for y in range(mh):
            for x in range(mw):
                if mask[y][x]:
                    for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                        if 0 <= nx < mw and 0 <= ny < mh:
                            grown[ny][nx] = True
        mask = grown
    # largest connected component (BFS, 4-neighbour)
    best, seen = None, [[False] * mw for _ in range(mh)]
    for sy in range(mh):
        for sx in range(mw):
            if not mask[sy][sx] or seen[sy][sx]:
                continue
            stack, comp, area = [(sx, sy)], [], 0
            seen[sy][sx] = True
            while stack:
                x, y = stack.pop()
                comp.append((x, y))
                area += 1
                for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if 0 <= nx < mw and 0 <= ny < mh and mask[ny][nx] and not seen[ny][nx]:
                        seen[ny][nx] = True
                        stack.append((nx, ny))
            if best is None or area > best[0]:
                best = (area, comp)
    if not best:
        raise SystemExit("no phosphor panel found")
    comp = best[1]
    xs = [p[0] * sc for p in comp]
    ys = [p[1] * sc for p in comp]
    return min(xs), min(ys), max(xs), max(ys)


def device_box(im, bg, tol=14):
    """Bounding box of everything that is not the flat background colour."""
    w, h = im.size
    px = im.load()
    minx, miny, maxx, maxy = w, h, -1, -1
    for y in range(0, h, 3):
        for x in range(0, w, 3):
            r, g, b = px[x, y][:3]
            if abs(r - bg[0]) + abs(g - bg[1]) + abs(b - bg[2]) > tol:
                minx = min(minx, x); maxx = max(maxx, x)
                miny = min(miny, y); maxy = max(maxy, y)
    return minx, miny, maxx, maxy


def render_text(size, text, table, gap_ratio=0.06):
    """Dot-matrix text on transparent RGBA; returns (img, advance)."""
    cw, ch = 5, 7
    n = len(text)
    unit = size / (n * (cw + 1) - 1)
    gap = max(2, int(round(unit * gap_ratio)))
    img = Image.new("RGBA", (int(unit * (n * (cw + 1) - 1)) + 4, int(unit * ch) + 4), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    for i, c in enumerate(text):
        glyph = table.get(c)
        if not glyph:
            continue
        for row in range(ch):
            bits = glyph[row]
            for col in range(cw):
                if bits & (1 << (cw - 1 - col)):
                    x0 = 2 + (i * (cw + 1) + col) * unit
                    y0 = 2 + row * unit
                    d.rounded_rectangle(
                        [x0 + gap / 2, y0 + gap / 2, x0 + unit - gap / 2, y0 + unit - gap / 2],
                        radius=max(1, int(unit * 0.18)), fill=(255, 255, 255, 255))
    return img


def main():
    src = Image.open(SRC).convert("RGB")
    W, H = src.size
    x0, y0, x1, y1 = screen_box(src)
    sw, sh = x1 - x0, y1 - y0
    print("screen box", (x0, y0, x1, y1), sw, sh)

    table = load_font()
    target_w = int(sw * 0.64)
    text = render_text(target_w, "G850", table)
    tx = x0 + (sw - text.width) // 2
    ty = y0 + int(sh * 0.5 - text.height * 0.50)

    # bloom: blurred copies of the glyphs only (no rectangle edges)
    glyph = text.split()[3]
    layer = Image.new("RGB", (W, H), (0, 0, 0))
    layer.paste(Image.new("RGB", text.size, GREEN), (tx, ty), glyph)
    bloom = Image.new("RGB", (W, H), (0, 0, 0))
    for radius, weight in ((text.height * 0.10, 0.90), (text.height * 0.28, 0.60), (text.height * 0.60, 0.40)):
        blur = layer.filter(ImageFilter.GaussianBlur(radius))
        bloom = ImageChops.add(bloom, blur.point(lambda v, w=weight: int(v * w)))
    out = ImageChops.add(src, bloom)

    lit = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    lit.paste(Image.new("RGBA", text.size, GREEN + (255,)), (tx, ty), glyph)
    out = Image.alpha_composite(out.convert("RGBA"), lit).convert("RGB")

    # phosphor scanlines: darken every other 3px band, only where the glyphs are lit
    mask = Image.new("L", (W, H), 0)
    mask.paste(glyph, (tx, ty))
    mask = mask.filter(ImageFilter.MaxFilter(5))
    sc = Image.new("RGB", (W, H), (0, 0, 0))
    d = ImageDraw.Draw(sc)
    for y in range(ty - 10, ty + text.height + 10):
        if (y // 3) % 2 == 0:
            d.line([(0, y), (W, y)], fill=(26, 34, 24))
    sc_masked = Image.composite(sc, Image.new("RGB", (W, H), (0, 0, 0)), mask)
    out = ImageChops.subtract(out, sc_masked)

    out.save(os.path.join(ZERO, "docs", "icon", "icon_composed.png"))

    # square tile: near full-bleed (launcher icons read better without dead margin)
    side = int(min(W, H) * 0.97)
    cx, cy = (x0 + x1) // 2, int(H * 0.50)
    left = min(max(0, cx - side // 2), W - side)
    top = min(max(0, cy - side // 2), H - side)
    tile = out.crop((left, top, left + side, top + side)).resize((256, 256), Image.LANCZOS)
    tile.save(OUT256)
    tile.save(os.path.join(PREVIEW, "icon_256.png"))

    sizes = [128, 96, 64, 48]
    strip = Image.new("RGB", (sum(sizes) + 8 * len(sizes), 128), (10, 12, 14))
    x = 0
    for s in sizes:
        strip.paste(tile.resize((s, s), Image.LANCZOS), (x, 0))
        x += s + 8
    strip.save(os.path.join(PREVIEW, "icon_scale_test.png"))
    print("wrote", OUT256)


if __name__ == "__main__":
    main()
