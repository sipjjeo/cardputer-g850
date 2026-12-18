#!/usr/bin/env python3
"""Convert a raw /dev/fb0 RGB565-LE dump (320x170, stride 640) to PNG."""
import struct
import sys
import zlib

W, H = 320, 170


def convert(raw_path, png_path):
    data = open(raw_path, "rb").read()
    assert len(data) >= W * H * 2, len(data)
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        row = data[y * W * 2:(y + 1) * W * 2]
        for x in range(W):
            v = row[x * 2] | (row[x * 2 + 1] << 8)
            r = ((v >> 11) & 31) * 255 // 31
            g = ((v >> 5) & 63) * 255 // 63
            b = (v & 31) * 255 // 31
            raw += bytes((r, g, b))

    def chunk(tag, payload):
        c = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", c)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + \
          chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    open(png_path, "wb").write(png)
    print("wrote", png_path)


if __name__ == "__main__":
    convert(sys.argv[1], sys.argv[2])