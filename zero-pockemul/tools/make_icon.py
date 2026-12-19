#!/usr/bin/env python3
"""Build the 256x256 APPLaunch icon from the 1024x1024 master artwork.

Usage:  python3 tools/make_icon.py [master.png] [out.png]

Defaults:
  master = assets/pockemul-zero-master.png  (PockEmul Zero logo, "PZ" LCD + keypad)
  out    = assets/pockemul-zero.png         (256x256 RGB PNG, used by build_deb.sh)
"""
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ZERO = os.path.dirname(HERE)


def main():
    master = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ZERO, "assets", "pockemul-zero-master.png")
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ZERO, "assets", "pockemul-zero.png")
    if not os.path.isfile(master):
        sys.exit(f"master artwork missing: {master}")
    im = Image.open(master).convert("RGB")
    w, h = im.size
    if w != h:
        side = min(w, h)
        im = im.crop(((w - side) // 2, (h - side) // 2, (w + side) // 2, (h + side) // 2))
    im = im.resize((256, 256), Image.LANCZOS)
    im.save(out, optimize=True)
    print(f"icon: {out} (256x256 RGB)")


if __name__ == "__main__":
    main()