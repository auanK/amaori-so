#!/usr/bin/env python3
"""Generate a pure-black 640x480 24-bit BMP for U-Boot (/boot/logo.bmp)."""
import struct
import sys

out_path = sys.argv[1] if len(sys.argv) > 1 else "logo.bmp"
w, h = 640, 480
img_size = w * h * 3
hdr = struct.pack(
    "<2sIHHI IIIHHIIIIII",
    b"BM", 54 + img_size, 0, 0, 54,
    40, w, h, 1, 24, 0, img_size, 2835, 2835, 0, 0,
)
with open(out_path, "wb") as f:
    f.write(hdr)
    f.write(b"\x00" * img_size)
