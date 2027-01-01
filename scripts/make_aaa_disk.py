#!/usr/bin/env python3
"""Make an empty 100 GB hard disk image for the A4091, with two partitions:

  DH0   2 GB, bootable, 512-byte blocks: the Workbench partition
  Data  all the rest, 4 KB blocks. It is marked "do not mount", because a system without
        64-bit disk access would write over DH0. The emulator lifts the mark (Gvp::set_large_disks).

The file only holds the partition table. The disk ends where its Rigid Disk Block says, and the
emulator lets the file grow. Partitions are formatted by AmigaOS, or by the emulator when new.
"""
import struct
import sys

HEADS, SECTORS, CYLINDERS = 16, 256, 51200  # 2 MB cylinders; FFS needs each number below 65536
BOOT_CYLINDERS = 1024
NONE = 0xFFFFFFFF


def block(words):
    words[2] = -sum(words) & NONE
    return struct.pack(f">{len(words)}I", *words).ljust(512, b"\0")


def partition(name, after, low, high, sectors_per_block, bootable, flags):
    w = [0] * 64
    w[0:6] = 0x50415254, 64, 0, 7, after, flags  # PART
    raw = (bytes([len(name)]) + name.encode()).ljust(32, b"\0")
    w[9:17] = struct.unpack(">8I", raw)
    w[32:52] = (19, 128, 0, HEADS, sectors_per_block, SECTORS, 2, 0, 0, low, high, 200, 0,
                0x7FFFFFFF, 0x7FFFFFFE, 0 if bootable else NONE - 127, 0x444F5303, 0, 0, 0)
    return block(w)


def disk():
    w = [0] * 64
    w[0:10] = 0x5244534B, 64, 0, 7, 512, 0x12, NONE, 1, NONE, NONE  # RDSK
    w[10:16] = [NONE] * 6
    w[16:20] = CYLINDERS, SECTORS, HEADS, 1
    w[20] = CYLINDERS
    w[32:40] = 0, HEADS * SECTORS - 1, 1, CYLINDERS - 1, HEADS * SECTORS, 0, 2, 0
    ids = b"GROKTOYS" + b"AAA DISK 100GB".ljust(16) + b"1.0 "
    w[40:47] = struct.unpack(">7I", ids)
    return (block(w)
            + partition("DH0", 2, 1, BOOT_CYLINDERS, 1, True, 1)
            + partition("Data", NONE, BOOT_CYLINDERS + 1, CYLINDERS - 1, 8, False, 2))


if __name__ == "__main__":
    with open(sys.argv[1], "xb") as f:
        f.write(disk())
