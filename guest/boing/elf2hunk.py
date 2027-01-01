#!/usr/bin/env python3
"""Turn a fully linked m68k ELF file (ld -q, linked at 0) into an AmigaDOS program."""
import struct
import sys

R_68K_32, SHT_RELA, SHT_NOBITS, SHF_ALLOC = 1, 4, 8, 2
elf = open(sys.argv[1], "rb").read()
shoff, = struct.unpack_from(">I", elf, 32)
shentsize, shnum = struct.unpack_from(">HH", elf, 46)
secs = [struct.unpack_from(">10I", elf, shoff + i * shentsize) for i in range(shnum)]
image, size = bytearray(), 0
for _, kind, flags, addr, off, length, *_ in secs:
    if not flags & SHF_ALLOC or not length:
        continue
    size = max(size, addr + length)
    if kind != SHT_NOBITS:
        image.extend(bytes(max(0, addr + length - len(image))))
        image[addr:addr + length] = elf[off:off + length]
relocs = []
for _, kind, _, _, off, length, _, target, *_ in secs:
    if kind == SHT_RELA and secs[target][2] & SHF_ALLOC:
        for o in range(off, off + length, 12):
            where, info, _ = struct.unpack_from(">IIi", elf, o)
            if info & 255 == R_68K_32:
                relocs.append(where)
            elif info & 255 not in (4, 5, 6, 0):  # PC-relative references need nothing
                sys.exit(f"unsupported relocation type {info & 255}")
image.extend(bytes(-len(image) % 4))
longs = lambda *v: struct.pack(f">{len(v)}I", *v)
out = longs(0x3F3, 0, 1, 0, 0, (size + 3) // 4, 0x3E9, len(image) // 4) + image
if relocs:
    out += longs(0x3EC, len(relocs), 0, *sorted(relocs), 0)
open(sys.argv[2], "wb").write(out + longs(0x3F2))
print(f"{sys.argv[2]}: {len(out) + 4} bytes, {size} in memory")
