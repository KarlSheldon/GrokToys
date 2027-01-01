#!/usr/bin/env python3
"""Build a 30 MB RDB hardfile with one OFS boot partition.

The geometry and block layouts follow the Rigid Disk Block and AmigaDOS
Old File System descriptions in the Amiga ROM Kernel Reference Manual:
Devices, and the AmigaDOS manual. This script does not copy any emulator.
"""

import struct
import sys
from pathlib import Path

CYL, HEADS, SPT = 480, 4, 32
SECTORS = CYL * HEADS * SPT
LOW, HIGH = 2, 479
PART_BLOCKS = (HIGH - LOW + 1) * HEADS * SPT
ROOT = PART_BLOCKS // 2


def bsum(words):
    total = sum(words) & 0xFFFFFFFF
    return (-total) & 0xFFFFFFFF


def put(img, block, data):
    img[block * 512 : (block + 1) * 512] = data[:512].ljust(512, b"\x00")


def hash_name(name: str) -> int:
    h = len(name)
    for ch in name.upper():
        h = (h * 13 + ord(ch)) & 0x7FF
    return h % 72


def ofs_block(words):
    words = list(words) + [0] * (128 - len(words))
    words = words[:128]
    words[5] = 0
    words[5] = bsum(words)
    return struct.pack(">128I", *words)


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "disks/aros-wb.hdf")
    img = bytearray(SECTORS * 512)
    # RigidDiskBlock
    rdb = [0] * 128
    rdb[0] = 0x5244534B
    rdb[1] = 64
    rdb[3] = 7
    rdb[4] = 512
    rdb[5] = 0x07
    rdb[6] = 0xFFFFFFFF
    rdb[7] = 1  # partition list
    rdb[8] = 0xFFFFFFFF
    rdb[16] = CYL
    rdb[17] = SPT
    rdb[18] = HEADS
    rdb[32] = 0
    rdb[33] = 15
    rdb[34] = LOW
    rdb[35] = HIGH
    rdb[36] = HEADS * SPT
    rdb[38] = 1
    rdb[2] = 0
    rdb[2] = bsum(rdb[:64])
    put(img, 0, struct.pack(">128I", *rdb))

    # PartitionBlock
    part = [0] * 128
    part[0] = 0x50415254
    part[1] = 64
    part[3] = 7
    part[4] = 0xFFFFFFFF
    part[5] = 1  # bootable
    name = b"DH0"
    nb = bytes([len(name)]) + name
    # drive name at byte 36
    raw = bytearray(struct.pack(">128I", *part))
    raw[36 : 36 + len(nb)] = nb
    env_off = 128
    env = [
        16, 128, 0, HEADS, 1, SPT, 2, 0, 0, LOW, HIGH, 20, 0, 0x7FFFFFFE, 0x00FFFFFE, 0,
        0x444F5300,
    ]
    for i, v in enumerate(env):
        struct.pack_into(">I", raw, env_off + i * 4, v & 0xFFFFFFFF)
    words = list(struct.unpack(">128I", raw[:512]))
    words[2] = 0
    words[2] = bsum(words[:64])
    put(img, 1, struct.pack(">128I", *words))

    # OFS boot block
    base = LOW * HEADS * SPT
    boot = bytearray(1024)
    struct.pack_into(">I", boot, 0, 0x444F5300)
    # checksum of the first 1024 bytes so the sum of the 256 longs is 0
    longs = list(struct.unpack(">256I", boot))
    longs[1] = 0
    longs[1] = bsum(longs)
    boot = struct.pack(">256I", *longs)
    img[base * 512 : base * 512 + 1024] = boot

    # bitmap: one page has 127 data longs (4064 blocks) after its checksum long
    bm_count = (PART_BLOCKS - 2 + 4063) // 4064
    bm_blocks = list(range(2, 2 + bm_count))
    used = set([0, 1, ROOT] + bm_blocks)
    # directory "S" and file
    dir_block = 2 + bm_count
    file_block = dir_block + 1
    text = b'Echo "AROS"\n'
    data_blocks = []
    # 488 bytes per OFS data block
    payload = text
    blk = file_block + 1
    chunks = [payload[i : i + 488] for i in range(0, max(len(payload), 1), 488)]
    for chunk in chunks:
        data_blocks.append(blk)
        used.add(blk)
        blk += 1
    used.add(dir_block)
    used.add(file_block)

    def ht(words, name, block):
        h = hash_name(name)
        words[6 + h] = block

    # file header
    fw = [0] * 128
    fw[0] = 2
    fw[1] = file_block
    fw[2] = len(data_blocks)
    fw[4] = data_blocks[0]
    # data block list is stored at the end of the table, last entry first
    for i, db in enumerate(data_blocks):
        fw[77 - i] = db
    fw[81] = len(payload)
    fw[127] = 0xFFFFFFFD  # ST_FILE = -3
    file_raw = bytearray(ofs_block(fw))
    # overwrite name at offset 432
    nm = b"Startup-Sequence"
    file_raw[432] = len(nm)
    file_raw[433 : 433 + len(nm)] = nm
    # parent directory pointer at long 125 (offset 500)
    struct.pack_into(">I", file_raw, 125 * 4, dir_block)
    fw2 = list(struct.unpack(">128I", file_raw))
    fw2[5] = 0
    fw2[5] = bsum(fw2)
    put(img, base + file_block, struct.pack(">128I", *fw2))

    # data blocks
    for db, chunk in zip(data_blocks, chunks):
        dw = [0] * 128
        dw[0] = 8
        dw[1] = file_block
        dw[2] = data_blocks.index(db) + 1
        dw[3] = len(chunk)
        dw[4] = data_blocks[data_blocks.index(db) + 1] if data_blocks.index(db) + 1 < len(data_blocks) else 0
        rawd = bytearray(struct.pack(">128I", *dw))
        rawd[24 : 24 + len(chunk)] = chunk
        dw = list(struct.unpack(">128I", rawd))
        dw[5] = 0
        dw[5] = bsum(dw)
        put(img, base + db, struct.pack(">128I", *dw))

    # directory S
    dw = [0] * 128
    dw[0] = 2
    dw[1] = dir_block
    dw[3] = 72
    dw[127] = 2  # ST_USERDIR
    ht(dw, "Startup-Sequence", file_block)
    draw = bytearray(ofs_block(dw))
    dname = b"S"
    draw[432] = len(dname)
    draw[433 : 433 + len(dname)] = dname
    struct.pack_into(">I", draw, 125 * 4, ROOT)
    dw = list(struct.unpack(">128I", draw))
    dw[5] = 0
    dw[5] = bsum(dw)
    put(img, base + dir_block, struct.pack(">128I", *dw))

    # root
    rw = [0] * 128
    rw[0] = 2
    rw[3] = 72
    rw[127] = 1  # ST_ROOT
    ht(rw, "S", dir_block)
    rw[78] = 0xFFFFFFFF
    for i, b in enumerate(bm_blocks):
        rw[79 + i] = b
    rraw = bytearray(ofs_block(rw))
    rname = b"AROS"
    rraw[432] = len(rname)
    rraw[433 : 433 + len(rname)] = rname
    rw = list(struct.unpack(">128I", rraw))
    rw[5] = 0
    rw[5] = bsum(rw)
    put(img, base + ROOT, struct.pack(">128I", *rw))

    # bitmap blocks: long 0 is checksum, longs 1..127 hold bits (bit 0 = LSB = block 2 + bit_index)
    for page, bblk in enumerate(bm_blocks):
        bw = [0] * 128
        for bit in range(127 * 32):
            blkno = 2 + page * (127 * 32) + bit
            if blkno >= PART_BLOCKS or blkno in used:
                continue
            word = 1 + (bit // 32)
            bw[word] |= 1 << (bit % 32)
        bw[0] = bsum(bw[1:])
        put(img, base + bblk, struct.pack(">128I", *bw))

    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(img)
    print(f"wrote {out} {len(img)} bytes root={ROOT} part_base={base}")


if __name__ == "__main__":
    main()
