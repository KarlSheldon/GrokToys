#!/usr/bin/env python3
"""Fetch Ralph Babel's personal-use GVP ROMs. Do not redistribute the images.

Guru ROM 6.14 (GVP build) and gvpscsi.device 4.15 are published by the author
at http://babel.de/amiga.html for personal use. Commercial use needs his
permission. This script only downloads them into roms/guru and roms/gvp,
which are gitignored.

The Guru image is a raw binary (pad to the EPROM size if you burn one).
gvpscsi 4.15 is Intel HEX; this script converts it to a binary. If you have
split even/odd EPROM dumps, pass --even and --odd.
"""

import argparse
import pathlib
import sys
import urllib.request

GURU_URLS = [
    "https://web.archive.org/web/20130117062712id_/http://babel.de/download/gururomgvp.bin.bz2",
    "http://babel.de/download/gururomgvp.bin.bz2",
]
GVPSCSI_URLS = [
    "https://web.archive.org/web/20130117062753id_/http://babel.de/download/gvpscsi4.hex.bz2",
    "http://babel.de/download/gvpscsi4.hex.bz2",
]


def fetch(urls, dest: pathlib.Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    last = None
    for url in urls:
        try:
            print("GET", url)
            urllib.request.urlretrieve(url, dest)
            print("saved", dest)
            return
        except Exception as exc:  # noqa: BLE001 - report every mirror
            last = exc
            print("failed:", exc)
    raise SystemExit(f"could not download {dest.name}: {last}")


def intel_hex_to_bin(text: str) -> bytes:
    mem = {}
    upper = 0
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith(":"):
            continue
        count = int(line[1:3], 16)
        addr = int(line[3:7], 16)
        kind = int(line[7:9], 16)
        data = bytes.fromhex(line[9 : 9 + count * 2])
        if kind == 0:
            for i, b in enumerate(data):
                mem[upper + addr + i] = b
        elif kind == 4 and data:
            upper = int.from_bytes(data, "big") << 16
        elif kind == 1:
            break
    if not mem:
        raise SystemExit("Intel HEX contained no data")
    size = max(mem) + 1
    out = bytearray(size)
    for a, b in mem.items():
        out[a] = b
    return bytes(out)


def interleave(even: bytes, odd: bytes) -> bytes:
    n = max(len(even), len(odd))
    out = bytearray(n * 2)
    for i in range(n):
        if i < len(even):
            out[i * 2] = even[i]
        if i < len(odd):
            out[i * 2 + 1] = odd[i]
    return bytes(out)


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--even", type=pathlib.Path)
    p.add_argument("--odd", type=pathlib.Path)
    args = p.parse_args()
    if args.even and args.odd:
        data = interleave(args.even.read_bytes(), args.odd.read_bytes())
        dest = pathlib.Path("roms/gvp/interleaved.bin")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        print("wrote", dest, len(data))
        return
    import bz2

    guru = pathlib.Path("roms/guru/gururomgvp.bin.bz2")
    fetch(GURU_URLS, guru)
    raw = bz2.decompress(guru.read_bytes())
    pathlib.Path("roms/guru/gururomgvp.bin").write_bytes(raw)
    print("Guru ROM", len(raw), "bytes (personal use only; not for redistribution)")
    hexbz = pathlib.Path("roms/gvp/gvpscsi4.hex.bz2")
    fetch(GVPSCSI_URLS, hexbz)
    text = bz2.decompress(hexbz.read_bytes()).decode("ascii", "replace")
    binary = intel_hex_to_bin(text)
    pathlib.Path("roms/gvp/gvpscsi4.bin").write_bytes(binary)
    print("gvpscsi 4.15", len(binary), "bytes (personal use only)")


if __name__ == "__main__":
    main()
