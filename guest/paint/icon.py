#!/usr/bin/env python3
"""Draw the Workbench icon of NyxPaint, NyxPlay or Nyx3D: icon.py OUTPUT [play|model|scene]. Four colours: grey, black, white, blue."""
import struct
import sys

W, H = 60, 30  # Workbench pixels are about twice as high as wide


def ellipse(rows, cx, cy, rx, ry, colour, edge=None):
    for y in range(H):
        for x in range(W):
            d = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
            if d < 1:
                inner = ((x - cx) / max(rx - 2, .1)) ** 2 + ((y - cy) / max(ry - 1, .1)) ** 2
                rows[y][x] = edge if edge is not None and inner >= 1 else colour


def brush(rows, tip_x, tip_y):
    """The bristles at the tip, then the metal, then the handle up to the right."""
    for y in range(H):
        for x in range(W):
            along = ((x - tip_x) * .5 * .8 - (y - tip_y) * .6 * 1.0)  # in lines, along the handle
            across = ((x - tip_x) * .5 * .6 + (y - tip_y) * .8)
            if not 0 <= along < 23:
                continue
            wide = min(.5 + along * .45, 1.9) if along < 6 else 2.0 if along < 9 else 1.5
            if abs(across) < wide + .7:
                inside = abs(across) < wide - .1
                rows[y][x] = 1 if not inside else 3 if along < 6 else 2 if along < 9 else 0 if across < 0 else 1


def image(selected):
    rows = [[0] * W for _ in range(H)]
    ellipse(rows, 27, 17, 26, 12, 1)
    ellipse(rows, 25.5, 16, 26, 12, 2, 1)
    ellipse(rows, 33, 22, 6, 2.8, 0, 1)  # the hole for the thumb
    ellipse(rows, 10, 14, 5, 2.4, 3, 1)
    ellipse(rows, 20, 8.5, 5, 2.4, 1)
    ellipse(rows, 15, 21, 5, 2.4, 0, 1)
    if selected:
        for x in range(15, 36):  # a stroke of paint
            y = 15 + (1 if x % 12 < 6 else 0)
            rows[y][x] = rows[y + 1][x] = 3
        brush(rows, 34, 15)
    else:
        brush(rows, 25, 15)
    return rows


def film(selected):
    """A strip of film, and the sign for play on it."""
    rows = [[0] * W for _ in range(H)]
    for y in range(1, 29):
        for x in range(2, 58):
            edge = y in (1, 28) or x in (2, 57)
            hole = y in (4, 5, 24, 25) and x % 7 in (3, 4, 5, 6) and 4 < x < 56
            rows[y][x] = 2 if hole else 1 if edge or y < 8 or y > 21 else 3
    for y in range(9, 21):
        for x in range(4, 56):
            if x in (17, 42):
                rows[y][x] = 1
    for y in range(6, 24):
        d = 9 - abs(y - 14.5)
        for x in range(22, 22 + int(d * 2.4)):
            rows[y][x] = 1 if x > 20 + int(d * 2.4) - 2 or x < 24 else (0 if selected else 2)
    return rows


def model(selected):
    """A ball and a cube on a chequered floor."""
    rows = [[0] * W for _ in range(H)]
    for y in range(17, 30):
        z = 60 / (y - 12)
        for x in range(W):
            if abs(x - 30) < 12 + (y - 12) * 1.5:
                rows[y][x] = 3 if (int((x - 30) * z / 30 + 100) + int(z * 1.6)) % 2 else 2
    for y in range(4, 21):  # the cube: top, front, side
        for x in range(31, 56):
            top = 4 <= y < 8 and 31 + (8 - y) * 2 <= x < 48 + (8 - y) * 2
            front = y >= 8 and x < 48
            side = x >= 48 and 8 - (x - 47) / 2 <= y < 21 - (x - 47) / 2
            if top or front or side:
                edge = x in (31, 47) and y >= 8 or y in (8, 20) and x < 48 or x == 55 and side or y == 4 and top
                rows[y][x] = 1 if edge else 2 if top else (0 if (x + y) % 2 or not side else 1) if side else 0
    ellipse(rows, 20 if not selected else 17, 15, 15, 9.5, 3, 1)
    ellipse(rows, 15 if not selected else 12, 11, 4, 2.2, 2)
    return rows


def scene(selected):
    """The same as a picture in a frame: a scene for Nyx3D."""
    rows = model(selected)
    for y in range(H):
        for x in range(W):
            edge = min(x // 2, y, (W - 1 - x) // 2, H - 1 - y)
            if edge < 2:
                rows[y][x] = 1 if edge == 0 else 2
            elif rows[y][x] == 0 and y < 17:
                rows[y][x] = 0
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
tool = b"SYS:Nyx3D\0" if sys.argv[2:] == ["scene"] else b""  # which opens this project
disk_object += struct.pack(">BBIIIIIII", 4 if tool else 3, 0, 1 if tool else 0, 1, 0x80000000, 0x80000000, 0, 0, 16384)
head = struct.pack(">5hIBBI", 0, 0, W, H, 2, 1, 3, 0, 0)
picture, what = {"play": (film, b"(GrokToys player for animations and pictures)"),
                 "model": (model, b"(GrokToys 3D program for ECS, AGA and AAA/Nyx)"),
                 "scene": (scene, b"(Scene for Nyx3D)")}.get(
    "".join(sys.argv[2:]), (image, b"(GrokToys paint program for ECS, AGA and AAA/Nyx)"))
tooltypes = [what]
data = disk_object + head + planes(picture(False)) + head + planes(picture(True))
if tool:
    data += struct.pack(">I", len(tool)) + tool
data += struct.pack(">I", (len(tooltypes) + 1) * 4)
for t in tooltypes:
    data += struct.pack(">I", len(t) + 1) + t + b"\0"
assert len(disk_object) == 78 and len(gadget) == 44
open(sys.argv[1], "wb").write(data)
