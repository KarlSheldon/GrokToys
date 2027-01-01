#!/usr/bin/env python3
"""Draw the Workbench icon of the demo: icon.py OUTPUT. Four colours: grey, black, white, blue."""
import math
import struct
import sys

W, H = 56, 27  # Workbench pixels are about twice as high as wide


def image(turn):
    rows = []
    for y in range(H):
        row = []
        for x in range(W):
            nx, ny = (x - 25) / 23.5, (y - 12) / 12.2
            r = nx * nx + ny * ny
            if r >= 1:
                sx, sy = (x - 31) / 23.5, (y - 14.5) / 12.2
                row.append(1 if sx * sx + sy * sy < 1 and (x + y) % 2 == 0 else 0)
                continue
            u, v = nx * .96 + ny * .28, ny * .96 - nx * .28
            lat = math.asin(max(-1, min(1, v)))
            lon = math.asin(max(-1, min(1, u / max(1e-6, math.cos(lat)))))
            check = math.floor(lat / (math.pi / 6)) + math.floor((lon + turn) / (math.pi / 6))
            row.append(1 if r > .93 else 3 if check % 2 else 2)
        rows.append(row)
    return rows


def planes(rows):
    out = bytearray()
    for bit in (0, 1):
        for row in rows:
            n = 0
            for c in row:
                n = n << 1 | (c >> bit & 1)
            words = (W + 15) // 16
            out += (n << (words * 16 - W)).to_bytes(words * 2, "big")
    return bytes(out)


gadget = struct.pack(">I4h3H5IHI", 0, 0, 0, W, H, 6, 3, 1, 1, 1, 0, 0, 0, 0, 1)  # two images
disk_object = struct.pack(">HH", 0xE310, 1) + gadget
disk_object += struct.pack(">BBIIIIIII", 3, 0, 0, 1, 0x80000000, 0x80000000, 0, 0, 16384)  # a tool
head = struct.pack(">5hIBBI", 0, 0, W, H, 2, 1, 3, 0, 0)
tooltypes = [b"(GrokToys AAA/Nyx demo)"]
data = disk_object + head + planes(image(0)) + head + planes(image(math.pi / 6))
data += struct.pack(">I", (len(tooltypes) + 1) * 4)
for t in tooltypes:
    data += struct.pack(">I", len(t) + 1) + t + b"\0"
assert len(disk_object) == 78 and len(gadget) == 44
open(sys.argv[1], "wb").write(data)
