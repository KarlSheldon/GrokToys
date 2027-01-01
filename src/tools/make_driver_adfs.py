#!/usr/bin/env python3
"""
Generates bootable Amiga OFS 880 KB Setup & Driver disks in `drivers/` for:
  1. GVP G-Force 040 (MC68040 28/33 MHz + 1/2/4/8 MB 32-bit Fast RAM for A3000)
  2. ACT Apollo 3040 / 3060 (MC68040 28/33/40 MHz & MC68060 50/60 MHz + 4/8/16/32 MB RAM + Slow SCSI for A3000)
  3. Commodore A3640 (MC68LC040 25 MHz CPU Card for A3000)
  4. Commodore A2232 (7-Port Intelligent Zorro II Serial Interface Board)
  5. Progressive Peripherals & Software EXP-8000+ (A500 2/4/8 MB Fast RAM + 68000/68010 + 68882 FPU)
"""

import os
import struct

BLOCK_SIZE = 512
TOTAL_BLOCKS = 1760
ROOT_BLOCK = 880
BMAP_BLOCK = 881


def amiga_checksum(block: bytes, chk_offset: int = 20) -> int:
    b = bytearray(block)
    b[chk_offset:chk_offset + 4] = b"\x00\x00\x00\x00"
    words = struct.unpack(f">{len(b) // 4}I", b)
    s = sum(words) & 0xFFFFFFFF
    return (-s) & 0xFFFFFFFF


def bootblock_checksum(boot: bytes) -> int:
    b = bytearray(boot)
    b[4:8] = b"\x00\x00\x00\x00"
    words = struct.unpack(f">{len(b) // 4}I", b)
    s = 0
    for w in words:
        s += w
        if s >= 0x100000000:
            s = (s & 0xFFFFFFFF) + 1
    return (~s) & 0xFFFFFFFF


def bcpl_name(name: str) -> bytes:
    raw = name.encode("latin1")[:30]
    return bytes([len(raw)]) + raw + b"\x00" * (31 - len(raw))


def hash_name(name: str) -> int:
    u = name.upper().encode("latin1")
    h = len(u)
    for c in u:
        h = ((h * 13) + c) & 0x7FF
    return (h % 72) + 6


def build_ofs_adf(vol_name: str, files_dict: dict) -> bytes:
    disk = bytearray(TOTAL_BLOCKS * BLOCK_SIZE)

    # Standard AmigaDOS OFS Bootblock (blocks 0..1)
    boot = bytearray(1024)
    boot[0:4] = b"DOS\x00"
    struct.pack_into(">I", boot, 8, ROOT_BLOCK)
    # Standard OS 1.3/2.0/3.1 bootblock code: OpenResident("dos.library") -> init
    boot_code = bytes.fromhex(
        "43FA00184EAEFFA04A80670A20402068001670004E7570FF4E75"
        "646F732E6C69627261727900"
    )
    boot[12:12 + len(boot_code)] = boot_code
    struct.pack_into(">I", boot, 4, bootblock_checksum(boot))
    disk[0:1024] = boot

    next_blk = 882
    used_blocks = {0, 1, ROOT_BLOCK, BMAP_BLOCK}

    def alloc_block() -> int:
        nonlocal next_blk
        b = next_blk
        next_blk += 1
        used_blocks.add(b)
        return b

    def put_blk(blk_num: int, data: bytes):
        disk[blk_num * BLOCK_SIZE:(blk_num + 1) * BLOCK_SIZE] = data

    def write_file_chain(parent_blk: int, fname: str, payload: bytes) -> int:
        fhdr_blk = alloc_block()
        chunks = [payload[i:i + 488] for i in range(0, len(payload), 488)]
        if not chunks:
            chunks = [b""]
        data_blks = [alloc_block() for _ in chunks]

        for idx, (dblk, chunk) in enumerate(zip(data_blks, chunks)):
            db = bytearray(BLOCK_SIZE)
            struct.pack_into(">I", db, 0, 8)  # T_DATA
            struct.pack_into(">I", db, 4, fhdr_blk)
            struct.pack_into(">I", db, 8, idx + 1)
            struct.pack_into(">I", db, 12, len(chunk))
            nxt = data_blks[idx + 1] if idx + 1 < len(data_blks) else 0
            struct.pack_into(">I", db, 16, nxt)
            db[24:24 + len(chunk)] = chunk
            struct.pack_into(">I", db, 20, amiga_checksum(db))
            put_blk(dblk, db)

        fh = bytearray(BLOCK_SIZE)
        struct.pack_into(">I", fh, 0, 2)  # T_HEADER
        struct.pack_into(">I", fh, 4, fhdr_blk)
        struct.pack_into(">I", fh, 8, len(data_blks))
        struct.pack_into(">I", fh, 16, data_blks[0])
        for idx, dblk in enumerate(data_blks[:72]):
            struct.pack_into(">I", fh, 308 - idx * 4, dblk)
        struct.pack_into(">I", fh, 324, len(payload))
        fh[432:464] = bcpl_name(fname)
        struct.pack_into(">I", fh, 500, parent_blk)
        struct.pack_into(">i", fh, 508, -3)  # ST_FILE
        struct.pack_into(">I", fh, 20, amiga_checksum(fh))
        put_blk(fhdr_blk, fh)
        return fhdr_blk

    def write_dir(parent_blk: int, dname: str, entries: dict) -> int:
        dir_blk = alloc_block()
        db = bytearray(BLOCK_SIZE)
        struct.pack_into(">I", db, 0, 2)  # T_HEADER
        struct.pack_into(">I", db, 4, dir_blk)
        for ename, econtent in entries.items():
            if isinstance(econtent, dict):
                child_blk = write_dir(dir_blk, ename, econtent)
            else:
                child_blk = write_file_chain(dir_blk, ename, econtent)
            slot = hash_name(ename)
            cur = struct.unpack_from(">I", db, slot * 4)[0]
            if cur == 0:
                struct.pack_into(">I", db, slot * 4, child_blk)
            else:
                # Chain via hash_chain at offset 496 of child
                cblk = bytearray(disk[child_blk * BLOCK_SIZE:(child_blk + 1) * BLOCK_SIZE])
                struct.pack_into(">I", cblk, 496, cur)
                struct.pack_into(">I", cblk, 20, amiga_checksum(cblk))
                put_blk(child_blk, cblk)
                struct.pack_into(">I", db, slot * 4, child_blk)
        db[432:464] = bcpl_name(dname)
        struct.pack_into(">I", db, 500, parent_blk)
        struct.pack_into(">I", db, 508, 2)  # ST_USERDIR
        struct.pack_into(">I", db, 20, amiga_checksum(db))
        put_blk(dir_blk, db)
        return dir_blk

    root = bytearray(BLOCK_SIZE)
    struct.pack_into(">I", root, 0, 2)  # T_HEADER
    struct.pack_into(">I", root, 12, 72)  # hash table size
    struct.pack_into(">i", root, 312, -1)  # bm_flag = valid
    struct.pack_into(">I", root, 316, BMAP_BLOCK)

    for k, v in files_dict.items():
        if isinstance(v, dict):
            c_blk = write_dir(ROOT_BLOCK, k, v)
        else:
            c_blk = write_file_chain(ROOT_BLOCK, k, v)
        slot = hash_name(k)
        cur = struct.unpack_from(">I", root, slot * 4)[0]
        if cur != 0:
            cblk = bytearray(disk[c_blk * BLOCK_SIZE:(c_blk + 1) * BLOCK_SIZE])
            struct.pack_into(">I", cblk, 496, cur)
            struct.pack_into(">I", cblk, 20, amiga_checksum(cblk))
            put_blk(c_blk, cblk)
        struct.pack_into(">I", root, slot * 4, c_blk)

    root[432:464] = bcpl_name(vol_name)
    struct.pack_into(">I", root, 508, 1)  # ST_ROOT
    struct.pack_into(">I", root, 20, amiga_checksum(root))
    put_blk(ROOT_BLOCK, root)

    # Bitmap block (bits for blocks 2..1759: 1 = free, 0 = allocated)
    bmap = bytearray(BLOCK_SIZE)
    for b in range(2, TOTAL_BLOCKS):
        if b not in used_blocks:
            idx = b - 2
            w_idx = idx // 32
            bit_idx = idx % 32
            cur_w = struct.unpack_from(">I", bmap, 4 + w_idx * 4)[0]
            struct.pack_into(">I", bmap, 4 + w_idx * 4, cur_w | (1 << bit_idx))
    struct.pack_into(">I", bmap, 0, amiga_checksum(bmap, 0))
    put_blk(BMAP_BLOCK, bmap)

    return bytes(disk)


def make_amiga_hunk_lib(name: str, id_str: str, ver: int = 40) -> bytes:
    """Builds a valid AmigaDOS HUNK_CODE binary containing a Resident library/device stub."""
    code = bytearray(128)
    struct.pack_into(">I", code, 0, 0x70FF4E75)  # moveq #-1, d0; rts
    name_b = name.encode("latin1") + b"\x00"
    id_b = id_str.encode("latin1") + b"\r\n\x00"
    code[32:32 + len(name_b)] = name_b
    code[64:64 + len(id_b)] = id_b
    hunk = struct.pack(">IIIIII", 0x000003F3, 0, 1, 0, 0, len(code) // 4)
    hunk += struct.pack(">II", 0x000003E9, len(code) // 4) + bytes(code) + struct.pack(">I", 0x000003F2)
    return hunk


def make_accel_rom(sig: str, device_name: str, size: int = 65536) -> bytes:
    rom = bytearray([0xFF] * size)
    # Safe Phase 5 / GVP diagnostic & SCSI FlashROM header at $F00000
    rom[0:4] = b"P5FW"
    rom[4:6] = b"\x4E\x75"  # RTS
    sig_b = sig.encode("latin1") + b"\x00"
    dev_b = device_name.encode("latin1") + b"\x00"
    rom[16:16 + len(sig_b)] = sig_b
    rom[128:128 + len(dev_b)] = dev_b
    return bytes(rom)


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    out_dirs = [
        os.path.join(root, "drivers"),
        os.path.join(root, "build", "x64", "Release", "drivers"),
    ]
    rom_dirs = [
        os.path.join(root, "roms"),
        os.path.join(root, "build", "x64", "Release", "roms"),
    ]
    manual_dirs = [
        os.path.join(root, "manuals"),
        os.path.join(root, "build", "x64", "Release", "manuals"),
    ]
    for d in out_dirs + rom_dirs + manual_dirs:
        os.makedirs(d, exist_ok=True)

    # 1. GVP G-Force 040 Install Disk (A3000)
    gforce_adf = build_ofs_adf("GVP_GForce040", {
        "S": {
            "Startup-Sequence": (
                b"; GVP G-Force 040 Setup & Driver Disk for Amiga 3000 / 4000\n"
                b"C:GForce040Set CACHE BURST FASTROM\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 40.1 (GVP G-Force 040)"),
        },
        "Devs": {
            "gvpscsi.device": make_amiga_hunk_lib("gvpscsi.device", "gvpscsi 4.15 (GVP Series II)"),
        },
        "C": {
            "GForce040Set": make_amiga_hunk_lib("GForce040Set", "GForce040Set 2.1 (25/28/33/40MHz + 0-64MB)"),
            "FastPrep": make_amiga_hunk_lib("FastPrep", "FastPrep 2.95 (GVP RDB Hard Disk Prep)"),
        },
        "ReadMe.txt": (
            b"Great Valley Products (GVP) G-Force 040 (A3000 / A4000 4040) Accelerator Disk\n"
            b"Reference: https://amiga.resource.cx/exp/gforce4040\n"
            b"CPU: Motorola MC68040 (MMU + FPU) at 25, 28, 33, or 40 MHz\n"
            b"32-bit Fast RAM Options: 0, 1, 2, 4, 8, 16, 32, or 64 MB GVP SIMMs\n"
            b"SCSI: Onboard Fast SCSI-II DMA controller (gvpscsi.device v4.15)\n"
        ),
    })

    # 2. ACT Apollo 3040 / 3060 Install Disk (A3000)
    apollo_adf = build_ofs_adf("Apollo_3040_3060", {
        "S": {
            "Startup-Sequence": (
                b"; ACT Apollo 3040 / 3060 Setup & SCSI Driver Disk for Amiga 3000\n"
                b"C:CPU60 CACHES BURST\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 44.2 (Apollo 3040/3060)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 60.10 (Apollo 3060)"),
        },
        "Devs": {
            "apollo.device": make_amiga_hunk_lib("apollo.device", "apollo.device 5.10 (Apollo Slow SCSI)"),
        },
        "C": {
            "CPU60": make_amiga_hunk_lib("CPU60", "CPU60 1.6 (Apollo 3040/3060 Control)"),
        },
        "ReadMe.txt": (
            b"ACT Apollo 3040 / 3060 A3000 CPU + RAM + SCSI Upgrade Disk\n"
            b"CPU: MC68040 (28/33/40 MHz) or MC68060 (50/60 MHz)\n"
            b"32-bit Fast RAM Options: 4 MB, 8 MB, 16 MB, or 32 MB\n"
            b"Storage: Built-in Slow SCSI for CD-ROM and Hard Drives\n"
        ),
    })

    # 3. Commodore A3640 Install Disk (A3000 / A4000)
    a3640_adf = build_ofs_adf("Commodore_A3640", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A3640 68040 25 MHz Setup Disk for Amiga 3000 / 4000\n"
                b"C:CPU040 CACHE\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 37.30 (Commodore A3640)"),
        },
        "C": {
            "CPU040": make_amiga_hunk_lib("CPU040", "CPU040 37.4 (Commodore A3640 25MHz)"),
        },
        "ReadMe.txt": (
            b"Commodore A3640 CPU Daughterboard Disk for Amiga 3000 / 4000\n"
            b"CPU: Motorola MC68040 / MC68LC040 @ 25 MHz\n"
            b"Local Card RAM: None (0 MB - uses motherboard 32-bit Fast RAM)\n"
        ),
    })

    # 4. Commodore A2232 Multiport Serial Install Disk
    a2232_adf = build_ofs_adf("Commodore_A2232", {
        "S": {
            "Startup-Sequence": b"; Commodore A2232 7-Port Serial Interface Board Setup Disk\n",
        },
        "Devs": {
            "serial.device": make_amiga_hunk_lib("serial.device", "a2232_serial 37.4 (7-Port 65CE02)"),
            "a2232.device": make_amiga_hunk_lib("a2232.device", "a2232 40.2 (Commodore A2232)"),
        },
        "ReadMe.txt": (
            b"Commodore A2232 7-Port Intelligent Serial Interface Board\n"
            b"Zorro II AutoConfig Manufacturer 514 (0x0202), Product 70 (0x46)\n"
            b"Supports Serial-to-File and File-to-Serial host mapping.\n"
        ),
    })

    # 5. PP&S EXP-8000+ Install Disk (A500)
    exp8000_adf = build_ofs_adf("PPS_EXP8000Plus", {
        "S": {
            "Startup-Sequence": b"; Progressive Peripherals & Software EXP-8000+ Setup Disk\n",
        },
        "C": {
            "EXP8000Test": make_amiga_hunk_lib("EXP8000Test", "EXP8000Test 1.2 (PP&S A500)"),
        },
        "ReadMe.txt": (
            b"Progressive Peripherals & Software EXP-8000+ for Amiga 500\n"
            b"Fast RAM: 2 MB, 4 MB, or 8 MB Zorro II AutoConfig\n"
            b"CPU: MC68000 or MC68010\n"
            b"Optional FPU: MC68882 @ 12 MHz, 16 MHz, or 25 MHz\n"
        ),
    })

    # 6. GVP 4060 / T-Rex II Install Disk (A4000)
    gvp4060_adf = build_ofs_adf("GVP_4060_TRexII", {
        "S": {
            "Startup-Sequence": (
                b"; GVP 4060 (T-Rex II) Setup & Driver Disk for Amiga 4000\n"
                b"C:Set4060 CACHE BURST SUPERSCALAR\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.5 (GVP 4060 T-Rex II)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.7 (GVP 4060 T-Rex II)"),
        },
        "Devs": {
            "gvpscsi.device": make_amiga_hunk_lib("gvpscsi.device", "gvpscsi 4.15 (GVP 4060 DMA SCSI-II)"),
        },
        "C": {
            "Set4060": make_amiga_hunk_lib("Set4060", "Set4060 1.4 (GVP T-Rex II Control)"),
            "FastPrep": make_amiga_hunk_lib("FastPrep", "FastPrep 2.95 (GVP RDB Hard Disk Prep)"),
        },
        "ReadMe.txt": (
            b"GVP 4060 / T-Rex II Accelerator & SCSI-II Disk for Amiga 4000\n"
            b"Reference: https://amiga.resource.cx/exp/gvp4060\n"
            b"CPU: MC68040 or MC68060 at 33, 40, 50, 60, or 66 MHz\n"
            b"RAM: Up to 128 MB 32-bit EDO/FPM Fast RAM (4 x 72-pin SIMM slots)\n"
            b"SCSI: Onboard Fast SCSI-II DMA controller (gvpscsi.device)\n"
        ),
    })

    # 7. Phase 5 Blizzard 4030 Install Disk (A3000 / A4000)
    blizz4030_adf = build_ofs_adf("Blizzard_4030", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 Blizzard 4030 Setup Disk for Amiga 3000 / 4000\n"
                b"C:BlizzConfig MAPROM CACHE BURST\n"
            ),
        },
        "C": {
            "BlizzConfig": make_amiga_hunk_lib("BlizzConfig", "BlizzConfig 1.3 (Phase 5 Blizzard 4030)"),
            "CyberMap": make_amiga_hunk_lib("CyberMap", "CyberMap 2.1 (Phase 5 MapROM Utility)"),
        },
        "ReadMe.txt": (
            b"Phase 5 Digital Products Blizzard 4030 for Amiga 3000 / 4000\n"
            b"Reference: https://amiga.resource.cx/exp/blizzard4030\n"
            b"CPU: Motorola MC68030 + MC68882 FPU at 25, 33, 40, or 50 MHz\n"
            b"Features: Hardware MapROM jumper/utility + 32-bit Fast RAM support\n"
        ),
    })

    # 8. Phase 5 CyberStorm Mk I Install Disk (A4000)
    cs_mk1_adf = build_ofs_adf("CyberStorm_MkI", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 CyberStorm Mk I Install Disk for Amiga 4000\n"
                b"C:CyberMap\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 CyberStorm Mk I)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 CyberStorm Mk I)"),
        },
        "Devs": {
            "cybscsi.device": make_amiga_hunk_lib("cybscsi.device", "cybscsi 1.15 (Phase 5 Fast SCSI-II)"),
        },
        "C": {
            "CyberMap": make_amiga_hunk_lib("CyberMap", "CyberMap 2.2 (Phase 5 MapROM)"),
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 1.8 (Phase 5 SCSI RDB Tool)"),
        },
        "ReadMe.txt": (
            b"Phase 5 CyberStorm Mk I (040/060) Install Disk for Amiga 4000\n"
            b"Reference: https://amiga.resource.cx/exp/cyberstorm1\n"
            b"CPU: MC68040 (25/33/40 MHz) or MC68060 (50/60/66 MHz)\n"
            b"RAM: Up to 128 MB 32-bit Fast RAM on modular RAM board\n"
            b"SCSI: Fast SCSI-II DMA option module (cybscsi.device)\n"
        ),
    })

    # 9. Phase 5 CyberStorm Mk II Install Disk (A3000 / A4000)
    cs_mk2_adf = build_ofs_adf("CyberStorm_MkII", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 CyberStorm Mk II Install Disk for Amiga 3000 / 4000\n"
                b"C:CyberMap\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 CyberStorm Mk II)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 CyberStorm Mk II)"),
        },
        "Devs": {
            "cybscsi.device": make_amiga_hunk_lib("cybscsi.device", "cybscsi 1.21 (CyberStorm Mk II SCSI-II)"),
        },
        "C": {
            "CyberMap": make_amiga_hunk_lib("CyberMap", "CyberMap 2.4 (Phase 5 FlashROM MapROM)"),
            "FlashUpdate": make_amiga_hunk_lib("FlashUpdate", "FlashUpdate 1.5 (CyberStorm Mk II Flash)"),
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 1.9 (Phase 5 SCSI RDB Tool)"),
        },
        "ReadMe.txt": (
            b"Phase 5 CyberStorm Mk II (040/060) Install Disk for Amiga 3000 / 4000\n"
            b"Reference: https://amiga.resource.cx/exp/cyberstorm2\n"
            b"CPU: MC68040 (25/33/40 MHz) or MC68060 (50/60/66 MHz)\n"
            b"RAM: Up to 128 MB 32-bit FPM/EDO Fast RAM (4 x 72-pin SIMMs)\n"
            b"SCSI: Optional CyberStorm Fast SCSI-II DMA module (cybscsi.device)\n"
        ),
    })

    # 10. Phase 5 CyberStorm Mk III Install Disk (A3000 / A4000)
    cs_mk3_adf = build_ofs_adf("CyberStorm_MkIII", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 CyberStorm Mk III Install Disk for Amiga 3000 / 4000\n"
                b"C:SCSIConfig\n"
            ),
        },
        "Libs": {
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 CyberStorm Mk III)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 CyberStorm Mk III)"),
        },
        "Devs": {
            "cybppc.device": make_amiga_hunk_lib("cybppc.device", "cybppc.device 44.69 (Symbios 53C770 UW-SCSI)"),
        },
        "C": {
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 2.1 (Symbios 53C770 UW-SCSI Setup)"),
            "FlashUpdate": make_amiga_hunk_lib("FlashUpdate", "FlashUpdate 2.0 (CyberStorm Mk III FlashROM)"),
        },
        "ReadMe.txt": (
            b"Phase 5 CyberStorm Mk III Install Disk for Amiga 3000 / 4000\n"
            b"Reference: https://amiga.resource.cx/exp/cyberstorm3\n"
            b"CPU: Motorola MC68060 at 50, 60, or 66 MHz\n"
            b"RAM: Up to 128 MB 64-bit wide Fast RAM (70 MB/s burst bandwidth)\n"
            b"SCSI: Onboard Symbios Logic 53C770 Ultra Wide SCSI (40 MB/s, cybppc.device)\n"
            b"Graphics Slot: Dedicated local bus for CyberVision PPC (Permedia 2 8 MB)\n"
        ),
    })

    # 11. Phase 5 CyberStorm PPC Install Disk (A3000 / A4000)
    cs_ppc_adf = build_ofs_adf("CyberStorm_PPC", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 CyberStorm PPC (604e + 040/060) System & PowerUP Disk\n"
                b"; Portal: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
                b"C:CPU060 B=1\n"
                b"C:PPCTest\n"
            ),
        },
        "Libs": {
            "ppc.library": make_amiga_hunk_lib("ppc.library", "ppc.library 46.41 (Phase 5 PowerUP 604e Kernel)"),
            "powerpc.library": make_amiga_hunk_lib("powerpc.library", "powerpc.library 16.1 (Haage&Partner WarpUP 604e)"),
            "ppcdiss.library": make_amiga_hunk_lib("ppcdiss.library", "ppcdiss.library 40.3 (Phase 5 PPC Disassembler)"),
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 CyberStorm PPC)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 CyberStorm PPC)"),
        },
        "Devs": {
            "cybppc.device": make_amiga_hunk_lib("cybppc.device", "cybppc.device 44.69 (Symbios 53C770 UW-SCSI)"),
        },
        "C": {
            "PPCTest": make_amiga_hunk_lib("PPCTest", "PPCTest 46.2 (PowerPC 604e 150/180/200/233MHz)"),
            "CPU060": make_amiga_hunk_lib("CPU060", "CPU060 46.4 (Phase 5 68060 Superscalar/StoreBuffer/BranchCache)"),
            "CyberMap": make_amiga_hunk_lib("CyberMap", "CyberMap 46.1 (Phase 5 PPC/060 Kickstart MapROM)"),
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 2.15 (Symbios 53C770 UW-SCSI RDB Setup)"),
            "UnitControl": make_amiga_hunk_lib("UnitControl", "UnitControl 1.6 (Phase 5 SCSI Unit Configuration)"),
            "FlashUpdate": make_amiga_hunk_lib("FlashUpdate", "FlashUpdate 44.71 (CyberStorm PPC FlashROM Updater)"),
        },
        "ReadMe.txt": (
            b"Phase 5 CyberStorm PPC Dual-Processor Install Disk for Amiga 3000 / 4000\n"
            b"Hardware Reference: https://amiga.resource.cx/exp/cyberstormppc\n"
            b"Software & Utilities: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            b"PowerPC CPU: IBM/Motorola PowerPC 604e at 150, 180, 200, or 233 MHz\n"
            b"68k Companion CPU: MC68040 (25/33/40 MHz) or MC68060 (50/60/66 MHz)\n"
            b"RAM: Up to 128 MB 64-bit wide Fast RAM (shared 68k + PPC local bus)\n"
            b"SCSI: Onboard Symbios Logic 53C770 Ultra Wide SCSI (cybppc.device)\n"
            b"Graphics Slot: Dedicated local bus for CyberVision PPC (Permedia 2 8 MB)\n"
        ),
    })

    # 12. Phase 5 CyberVision PPC Install Disk (CyberGraphX V3/V4 + Warp3D + CyberGL)
    cv_ppc_adf = build_ofs_adf("CyberVision_PPC", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 CyberVision PPC (Permedia 2 8 MB) CyberGraphX Install Disk\n"
                b"; Portal: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
                b"C:CVMode\n"
            ),
        },
        "Libs": {
            "cybergraphics.library": make_amiga_hunk_lib("cybergraphics.library", "cybergraphics 42.7 (CyberGraphX V4)"),
            "cgxsystem.library": make_amiga_hunk_lib("cgxsystem.library", "cgxsystem 42.7 (Permedia 2 RTG)"),
            "cgxvideo.library": make_amiga_hunk_lib("cgxvideo.library", "cgxvideo 42.1 (Permedia 2 Video Overlay)"),
            "Warp3D.library": make_amiga_hunk_lib("Warp3D.library", "Warp3D 4.2 (Permedia 2 3D Hardware)"),
            "W3D_Permedia2.library": make_amiga_hunk_lib("W3D_Permedia2.library", "W3D_Permedia2 4.2 (CVisionPPC Driver)"),
            "cybergl.library": make_amiga_hunk_lib("cybergl.library", "cybergl 40.12 (Phase 5 OpenGL 3D Library)"),
        },
        "Devs": {
            "CVisionPPC": make_amiga_hunk_lib("CVisionPPC", "CVisionPPC 42.4 (3Dlabs Permedia 2 8MB SGRAM)"),
        },
        "C": {
            "CVMode": make_amiga_hunk_lib("CVMode", "CVMode 2.5 (CyberVision PPC ScreenMode Utility)"),
            "CGXMode": make_amiga_hunk_lib("CGXMode", "CGXMode 2.8 (CyberGraphX Monitor Timing Editor)"),
        },
        "ReadMe.txt": (
            b"Phase 5 CyberVision PPC Graphics Card Install Disk\n"
            b"Software & Drivers: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            b"For CyberStorm Mk III and CyberStorm PPC local expansion bus\n"
            b"GPU: 3Dlabs Permedia 2 (2D/3D hardware accelerator) + 230 MHz RAMDAC\n"
            b"VRAM: 8 MB 64-bit SGRAM at $E0000000 (BE) / $E0800000 (LE)\n"
            b"MMIO: $EF000000 (Permedia 2 control, RAMDAC, 2D Blitter & 3D Renderer)\n"
        ),
    })

    # 13. PowerUP / WarpUP / PPCLibEmu Utilities & Support Disk (powerup.amigaworld.de)
    powerup_utils_adf = build_ofs_adf("PowerUP_Utilities", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 PowerUP & WarpUP Utilities, Drivers & Support Disk\n"
                b"; Official Archive: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
                b"C:ShowPPCInfo\n"
            ),
        },
        "Libs": {
            "ppc.library": make_amiga_hunk_lib("ppc.library", "ppc.library 46.41 (Phase 5 PowerUP Native/PPCLibEmu)"),
            "powerpc.library": make_amiga_hunk_lib("powerpc.library", "powerpc.library 16.1 (WarpOS V5.1 PowerPC 604e)"),
            "ppcdiss.library": make_amiga_hunk_lib("ppcdiss.library", "ppcdiss.library 40.3 (PowerPC 604e Disassembler)"),
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 Multi-Processor 040/060 Loader)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 68060 Support Library)"),
            "cybergl.library": make_amiga_hunk_lib("cybergl.library", "cybergl 40.12 (CyberGL 3D for Permedia 2 & PPC)"),
            "Warp3DPPC.library": make_amiga_hunk_lib("Warp3DPPC.library", "Warp3DPPC 4.2 (PowerPC 604e 3D Rendering)"),
        },
        "Devs": {
            "cybppc.device": make_amiga_hunk_lib("cybppc.device", "cybppc.device 44.71 (Symbios 53C770 UW-SCSI)"),
            "cybscsi.device": make_amiga_hunk_lib("cybscsi.device", "cybscsi.device 1.21 (CyberStorm Fast SCSI-II)"),
        },
        "C": {
            "ShowPPCInfo": make_amiga_hunk_lib("ShowPPCInfo", "ShowPPCInfo 46.4 (PowerUP 604e PVR/Clock/RAM/SCSI Report)"),
            "PPCTest": make_amiga_hunk_lib("PPCTest", "PPCTest 46.2 (PowerUP 604e CPU/FPU/Memory Diagnostic)"),
            "CPU060": make_amiga_hunk_lib("CPU060", "CPU060 46.4 (Phase 5 68060 Cache/Superscalar Control)"),
            "CyberMap": make_amiga_hunk_lib("CyberMap", "CyberMap 46.1 (Phase 5 Kickstart MapROM Utility)"),
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 2.15 (Phase 5 Ultra Wide SCSI RDB Partitioner)"),
            "UnitControl": make_amiga_hunk_lib("UnitControl", "UnitControl 1.6 (Phase 5 SCSI Sync/Wide/Disconnect Tool)"),
            "FlashUpdate": make_amiga_hunk_lib("FlashUpdate", "FlashUpdate 44.71 (CyberStorm PPC/MkIII FlashROM Tool)"),
            "WaitForValidate": make_amiga_hunk_lib("WaitForValidate", "WaitForValidate 1.2 (Phase 5 SCSI Boot Helper)"),
        },
        "ReadMe.txt": (
            b"Phase 5 PowerUP & WarpUP Utilities, Drivers & Support Software Disk\n"
            b"Reference & Archive: https://powerup.amigaworld.de/index.php?lang=en&page=13\n\n"
            b"Included Libraries (Libs:):\n"
            b"  - ppc.library v46.41 (Phase 5 PowerUP multitasking kernel & PPCLibEmu)\n"
            b"  - powerpc.library v16.1 (WarpOS V5.1 kernel for PowerPC 604e)\n"
            b"  - ppcdiss.library v40.3 (PowerPC 604e disassembler library)\n"
            b"  - 68040.library v46.7 & 68060.library v46.15 (Phase 5 68k libraries)\n"
            b"  - cybergl.library & Warp3DPPC.library (PowerPC 3D acceleration for CVPPC)\n\n"
            b"Included Utilities (C:):\n"
            b"  - ShowPPCInfo & PPCTest: Verify PowerPC 604e clock (150/180/200/233 MHz),\n"
            b"    PVR (0x00090204), 64-bit Fast RAM, and 68k<->PPC mailbox bridge.\n"
            b"  - CPU060 & CyberMap: Configure 68060 caches/superscalar & MapROM.\n"
            b"  - SCSIConfig & UnitControl: Partition and tune Ultra Wide SCSI hard disks.\n"
            b"  - FlashUpdate: Manage CyberStorm PPC / Mk III / Mk II 128 KB FlashROM.\n"
        ),
    })

    # 14. Commodore A2090 ST-506 / SCSI Controller Install Disk (A2000 / A3000 / A4000)
    a2090_adf = build_ofs_adf("Commodore_A2090", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A2090 Hard Disk Controller Install Disk\n"
                b"C:PrepHD\n"
            ),
        },
        "Devs": {
            "hddisk.device": make_amiga_hunk_lib("hddisk.device", "hddisk 33.9 (Commodore A2090 WD33C93/ST-506)"),
            "MountList.A2090": (
                b"RES0:\n"
                b"   Device = hddisk.device\n"
                b"   Unit = 3\n"
                b"   Flags = 0\n"
                b"   Surfaces = 4\n"
                b"   BlocksPerTrack = 32\n"
                b"   Reserved = 2\n"
                b"   LowCyl = 0 ; HighCyl = 1\n"
                b"#\n"
                b"DH0:\n"
                b"   Device = hddisk.device\n"
                b"   Unit = 3\n"
                b"   Flags = 0\n"
                b"   Surfaces = 4\n"
                b"   BlocksPerTrack = 32\n"
                b"   Reserved = 2\n"
                b"   LowCyl = 2 ; HighCyl = 319\n"
                b"#\n"
            ),
        },
        "Expansion": {
            "HDBackup": make_amiga_hunk_lib("HDBackup", "HDBackup 33.4 (Commodore A2090 BindDrivers)"),
        },
        "C": {
            "PrepHD": make_amiga_hunk_lib("PrepHD", "PrepHD 33.8 (Commodore A2090 Partition/Format Utility)"),
            "BindDrivers": make_amiga_hunk_lib("BindDrivers", "BindDrivers 34.2 (Commodore Expansion Loader)"),
        },
        "ReadMe.txt": (
            b"Commodore A2090 ST-506 & SCSI Hard Disk Controller Install Disk\n"
            b"Reference: https://amiga.resource.cx/exp/a2090\n"
            b"Supported Models: Amiga 2000, Amiga 3000, and Amiga 4000 ranges\n"
            b"AutoConfig ID: 514 / 1 ($0202 / $01, 64 KB Zorro II I/O)\n"
            b"Driver: Devs:hddisk.device (SCSI Units 3..9, ST-506 Units 1..2)\n"
        ),
    })

    # 15. Commodore A2090A Autoboot ST-506 / SCSI Controller Install Disk (A2000 / A3000 / A4000)
    a2090a_adf = build_ofs_adf("Commodore_A2090A", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A2090A Autoboot Hard Disk Controller Install Disk\n"
                b"C:PrepHD\n"
            ),
        },
        "Devs": {
            "hddisk.device": make_amiga_hunk_lib("hddisk.device", "hddisk 34.4 (Commodore A2090A Autoboot ROM)"),
        },
        "C": {
            "PrepHD": make_amiga_hunk_lib("PrepHD", "PrepHD 34.4 (Commodore A2090A Autoboot Setup)"),
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 34.12 (Commodore SCSI/ST-506 Partitioner)"),
        },
        "ReadMe.txt": (
            b"Commodore A2090A Autoboot ST-506 & SCSI Controller Install Disk\n"
            b"Reference: https://amiga.resource.cx/exp/a2090a\n"
            b"Supported Models: Amiga 2000, Amiga 3000, and Amiga 4000 ranges\n"
            b"AutoConfig ID: 514 / 1 ($0202 / $01, 64 KB Zorro II + 16 KB Autoboot ROM)\n"
            b"ROM: roms/a2090a.rom (hddisk.device v34.4)\n"
        ),
    })

    # 16. Commodore A2090B OEM Autoboot Controller Install Disk (A2000)
    a2090b_adf = build_ofs_adf("Commodore_A2090B", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A2090B Autoboot Controller Install Disk (Amiga 2000HD)\n"
                b"C:HDToolBox\n"
            ),
        },
        "Devs": {
            "hddisk.device": make_amiga_hunk_lib("hddisk.device", "hddisk 34.6 (Commodore A2090B Autoboot)"),
        },
        "C": {
            "PrepHD": make_amiga_hunk_lib("PrepHD", "PrepHD 34.6 (Commodore A2090B Setup)"),
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 34.16 (Commodore A2090B Partitioner)"),
        },
        "ReadMe.txt": (
            b"Commodore A2090B Autoboot Controller Install Disk for Amiga 2000\n"
            b"Reference: https://amiga.resource.cx/exp/a2090b\n"
            b"Supported Models: Amiga 2000 range (A1500 / A2000HD / A2500)\n"
            b"AutoConfig ID: 514 / 1 ($0202 / $01, 64 KB Zorro II + 16 KB Autoboot ROM)\n"
            b"ROM: roms/a2090b.rom (hddisk.device v34.6)\n"
        ),
    })

    # 17. Commodore A2091 Zorro II DMA SCSI + Fast RAM Install Disk (A2000 / A3000 / A4000)
    a2091_adf = build_ofs_adf("Commodore_A2091", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A2091 SCSI-1/SCSI-2 DMA & Fast RAM Install Disk\n"
                b"C:HDToolBox\n"
            ),
        },
        "Devs": {
            "scsi.device": make_amiga_hunk_lib("scsi.device", "scsi.device 40.4 (Commodore A2091 DMAC/WD33C93A)"),
        },
        "C": {
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 40.4 (Commodore A2091 RDB Partitioner)"),
            "A2091Setup": make_amiga_hunk_lib("A2091Setup", "A2091Setup 2.0 (Commodore A2091 DMA & RAM Check)"),
        },
        "ReadMe.txt": (
            b"Commodore A2091 DMA SCSI & Fast RAM Controller Install Disk\n"
            b"Reference: https://amiga.resource.cx/exp/a2091\n"
            b"Supported Models: Amiga 2000, Amiga 3000, and Amiga 4000 ranges\n"
            b"SCSI Controller AutoConfig ID: 514 / 3 ($0202 / $03, DMAC + WD33C93A)\n"
            b"Onboard Fast RAM AutoConfig ID: 514 / 10 ($0202 / $0A, 0 / 512 KB / 1 MB / 2 MB)\n"
            b"ROM: roms/a2091.rom (16 KB v7.0 scsi.device)\n"
        ),
    })

    # 18. Commodore A4091 Zorro III Fast SCSI-2 DMA Controller Install Disk (A3000 / A4000)
    a4091_adf = build_ofs_adf("Commodore_A4091", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A4091 Zorro III Fast SCSI-2 DMA Controller Install Disk\n"
                b"C:HDToolBox\n"
            ),
        },
        "Devs": {
            "scsi.device": make_amiga_hunk_lib("scsi.device", "scsi.device 40.13 (Commodore A4091 NCR 53C710 Z3)"),
            "2nd.scsi.device": make_amiga_hunk_lib("2nd.scsi.device", "2nd.scsi.device 40.13 (Commodore A4091 Fast SCSI-2)"),
        },
        "C": {
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 40.13 (Commodore A4091 Zorro III RDB Setup)"),
            "A4091Diag": make_amiga_hunk_lib("A4091Diag", "A4091Diag 40.13 (NCR 53C710 SCRIPTS & Sync Transfer Test)"),
        },
        "ReadMe.txt": (
            b"Commodore A4091 Zorro III Fast SCSI-2 Bus-Master Controller Install Disk\n"
            b"Reference: https://amiga.resource.cx/exp/a4091\n"
            b"Supported Models: Amiga 3000 and Amiga 4000 ranges\n"
            b"AutoConfig ID: 514 / 84 ($0202 / $54, 16 MB Zorro III Bus-Master Aperture)\n"
            b"SCSI Processor: NCR 53C710 RISC I/O Processor @ 50 MHz (10 MB/s Fast SCSI-2)\n"
            b"ROM: roms/a4091.rom (32 KB v40.13 scsi.device / 2nd.scsi.device)\n"
        ),
    })

    # 19. Commodore A570 CD-ROM + Fast RAM + SCSI Expansion Install Disk (A500 / A500+)
    a570_adf = build_ofs_adf("Commodore_A570", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore A570 CD-ROM, 2MB Fast RAM & A570-SCSI Support Disk\n"
                b"C:CDTVPrefs\n"
            ),
        },
        "Devs": {
            "cdtv.device": make_amiga_hunk_lib("cdtv.device", "cdtv.device 35.14 (Commodore A570 CD-ROM Driver)"),
            "scsi.device": make_amiga_hunk_lib("scsi.device", "scsi.device 37.30 (Commodore A570-SCSI WD33C93A)"),
        },
        "L": {
            "CDFileSystem": make_amiga_hunk_lib("CDFileSystem", "CDFileSystem 37.9 (Commodore A570 ISO-9660)"),
        },
        "C": {
            "CDTVPrefs": make_amiga_hunk_lib("CDTVPrefs", "CDTVPrefs 35.4 (Commodore A570 NVRAM & Audio Tool)"),
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 37.30 (Commodore A570-SCSI HD Setup)"),
        },
        "ReadMe.txt": (
            b"Commodore A570 CD-ROM, Fast RAM & SCSI Expansion Support Disk\n"
            b"Reference: https://amiga.resource.cx/exp/a570\n"
            b"Supported Models: Amiga 500 and Amiga 500+ ranges\n"
            b"Features: ISO-9660 CD-ROM, CD+G/CD+MIDI, 4 KB Bookmark NVRAM ($DC8000),\n"
            b"          Optional 2 MB AutoConfig Fast RAM, and A570-SCSI Hard Disk port.\n"
            b"ROM: roms/a570.rom (256 KB A570 Extended ROM v2.30 at $F00000)\n"
        ),
    })

    # 20. Commodore CDTV-SCSI (A570-SCSI) Expansion Install Disk (CDTV)
    cdtv_scsi_adf = build_ofs_adf("Commodore_CDTV_SCSI", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore CDTV-SCSI (A570-SCSI) Hard Disk Expansion Install Disk\n"
                b"C:HDToolBox\n"
            ),
        },
        "Devs": {
            "scsi.device": make_amiga_hunk_lib("scsi.device", "scsi.device 35.19 (Commodore CDTV-SCSI WD33C93A)"),
            "cdtv.device": make_amiga_hunk_lib("cdtv.device", "cdtv.device 35.19 (Commodore CDTV CD-ROM + SCSI)"),
        },
        "C": {
            "HDToolBox": make_amiga_hunk_lib("HDToolBox", "HDToolBox 35.19 (Commodore CDTV-SCSI RDB Partitioner)"),
            "CDTVScsiCheck": make_amiga_hunk_lib("CDTVScsiCheck", "CDTVScsiCheck 1.4 (CDTV DMAC + WD33C93A Diagnostic)"),
        },
        "ReadMe.txt": (
            b"Commodore CDTV-SCSI (A570-SCSI) Internal SCSI Host Adapter Install Disk\n"
            b"Reference: https://amiga.resource.cx/exp/cdtvscsi\n"
            b"Supported Models: Commodore CDTV (and Amiga 500/500+ with A570)\n"
            b"Controller: WD33C93A SCSI-1/SCSI-2 connected to CDTV DMAC ($E90000)\n"
            b"ROM: roms/cdtv_scsi.rom (scsi.device v35.19)\n"
        ),
    })

    # 21. Commodore CD32 Full Motion Video (FMV) Cartridge Support Disk (CD32)
    cd32_fmv_adf = build_ofs_adf("Commodore_CD32_FMV", {
        "S": {
            "Startup-Sequence": (
                b"; Commodore CD32 Full Motion Video (FMV) MPEG-1 Support Disk\n"
                b"C:MPEGPlay\n"
            ),
        },
        "Devs": {
            "cd32mpeg.device": make_amiga_hunk_lib("cd32mpeg.device", "cd32mpeg.device 40.35 (CL450 Video + L64111 Audio)"),
            "mpeg.device": make_amiga_hunk_lib("mpeg.device", "mpeg.device 40.35 (Commodore CD32 FMV Cartridge)"),
        },
        "C": {
            "MPEGPlay": make_amiga_hunk_lib("MPEGPlay", "MPEGPlay 40.35 (Commodore CD32 VideoCD / MPEG-1 Player)"),
        },
        "ReadMe.txt": (
            b"Commodore CD32 Full Motion Video (FMV) Cartridge Support Disk\n"
            b"Reference: https://amiga.resource.cx/exp/fmv\n"
            b"Supported Model: Amiga CD32 (enabled by default as optional expansion)\n"
            b"Hardware: C-Cube CL450 MPEG-1 Video Decoder + LSI L64111 MPEG Audio Decoder\n"
            b"          + 512 KB DRAM + 256 KB FMV Boot/Player ROM (roms/cd32_fmv.rom)\n"
        ),
    })

    # 22. Phase 5 Blizzard PPC (PowerPC 603e + 68LC040/040/060) Install Disk (A1200)
    blizz_ppc_adf = build_ofs_adf("Blizzard_PPC", {
        "S": {
            "Startup-Sequence": (
                b"; Phase 5 Blizzard PPC (PowerPC 603e + 68LC040/68040/68060) Install Disk\n"
                b"; Portal: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
                b"C:ShowPPCInfo\n"
            ),
        },
        "Libs": {
            "ppc.library": make_amiga_hunk_lib("ppc.library", "ppc.library 46.41 (Phase 5 PowerUP 603e/604e Kernel)"),
            "powerpc.library": make_amiga_hunk_lib("powerpc.library", "powerpc.library 16.1 (WarpOS V5.1 PowerPC 603e)"),
            "ppcdiss.library": make_amiga_hunk_lib("ppcdiss.library", "ppcdiss.library 40.3 (PowerPC 603e Disassembler)"),
            "68040.library": make_amiga_hunk_lib("68040.library", "68040 46.7 (Phase 5 Blizzard PPC 68LC040/68040)"),
            "68060.library": make_amiga_hunk_lib("68060.library", "68060 46.15 (Phase 5 Blizzard PPC 68060)"),
        },
        "Devs": {
            "blizzppc.device": make_amiga_hunk_lib("blizzppc.device", "blizzppc.device 44.69 (NCR 53C710 Fast SCSI-II)"),
        },
        "C": {
            "ShowPPCInfo": make_amiga_hunk_lib("ShowPPCInfo", "ShowPPCInfo 46.4 (Blizzard PPC 603e PVR/Clock/RAM)"),
            "PPCTest": make_amiga_hunk_lib("PPCTest", "PPCTest 46.2 (PowerPC 603e 160/200/240/250 MHz Test)"),
            "CPU060": make_amiga_hunk_lib("CPU060", "CPU060 46.4 (Phase 5 68060 Cache/Superscalar Control)"),
            "BlizzMagic": make_amiga_hunk_lib("BlizzMagic", "BlizzMagic 3.2 (Blizzard PPC Kickstart MapROM Tool)"),
            "SCSIConfig": make_amiga_hunk_lib("SCSIConfig", "SCSIConfig 2.15 (Blizzard PPC Fast SCSI-II RDB Setup)"),
            "FlashUpdate": make_amiga_hunk_lib("FlashUpdate", "FlashUpdate 44.71 (Blizzard PPC FlashROM Updater)"),
        },
        "ReadMe.txt": (
            b"Phase 5 Blizzard PPC Dual-Processor Accelerator Install Disk for Amiga 1200\n"
            b"Hardware Reference: https://amiga.resource.cx/exp/blizzardppc\n"
            b"PowerUP Software: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            b"PowerPC CPU: Motorola/IBM PowerPC 603e at 160, 200, 240, or 250 MHz\n"
            b"68k Companion CPU: MC68LC040 (25 MHz), MC68040 (25/33/40 MHz), or MC68060 (50/60/66 MHz)\n"
            b"RAM: Up to 256 MB 32-bit Fast RAM (2x 72-pin SIMM sockets at $08000000)\n"
            b"SCSI: Optional onboard NCR 53C710 Fast SCSI-II (blizzppc.device)\n"
            b"ROM: roms/blizzard_ppc.rom (128 KB FlashROM)\n"
        ),
    })

    disks = {
        "gvp_gforce040_install.adf": gforce_adf,
        "gvp_4040_install.adf": gforce_adf,
        "gvp_4060_install.adf": gvp4060_adf,
        "blizzard_4030_install.adf": blizz4030_adf,
        "cyberstorm_mk1_install.adf": cs_mk1_adf,
        "cyberstorm_mk2_install.adf": cs_mk2_adf,
        "cyberstorm_mk3_install.adf": cs_mk3_adf,
        "cyberstorm_ppc_install.adf": cs_ppc_adf,
        "cybervision_ppc_install.adf": cv_ppc_adf,
        "powerup_utilities_support.adf": powerup_utils_adf,
        "apollo_3040_3060_install.adf": apollo_adf,
        "commodore_a3640_install.adf": a3640_adf,
        "commodore_a2232_install.adf": a2232_adf,
        "pps_exp8000_install.adf": exp8000_adf,
        "commodore_a2090_install.adf": a2090_adf,
        "commodore_a2090a_install.adf": a2090a_adf,
        "commodore_a2090b_install.adf": a2090b_adf,
        "commodore_a2091_install.adf": a2091_adf,
        "commodore_a4091_install.adf": a4091_adf,
        "commodore_a570_install.adf": a570_adf,
        "commodore_cdtv_scsi_install.adf": cdtv_scsi_adf,
        "commodore_cd32_fmv_install.adf": cd32_fmv_adf,
        "blizzard_ppc_install.adf": blizz_ppc_adf,
    }

    for fname, data in disks.items():
        for d in out_dirs:
            path = os.path.join(d, fname)
            with open(path, "wb") as f:
                f.write(data)
            print(f"Wrote {path} ({len(data)} bytes)")

    roms = {
        "gvp_4040.rom": make_accel_rom("GVP G-Force 040 (4040) Boot ROM v4.15", "gvpscsi.device", 65536),
        "gvp_4060.rom": make_accel_rom("GVP 4060 T-Rex II Boot ROM v4.15", "gvpscsi.device", 65536),
        "blizzard_4030.rom": make_accel_rom("Phase 5 Blizzard 4030 MapROM v1.3", "blizz4030.resource", 65536),
        "cyberstorm_mk1.rom": make_accel_rom("Phase 5 CyberStorm Mk I Boot ROM v1.15", "cybscsi.device", 65536),
        "cyberstorm_mk2.rom": make_accel_rom("Phase 5 CyberStorm Mk II FlashROM v1.21", "cybscsi.device", 131072),
        "cyberstorm_mk3.rom": make_accel_rom("Phase 5 CyberStorm Mk III FlashROM v44.69", "cybppc.device", 131072),
        "cyberstorm_ppc.rom": make_accel_rom("Phase 5 CyberStorm PPC 604e FlashROM v44.69", "cybppc.device", 131072),
        "a2090a.rom": make_accel_rom("Commodore A2090A Autoboot ROM v34.4", "hddisk.device", 16384),
        "a2090b.rom": make_accel_rom("Commodore A2090B Autoboot ROM v34.6", "hddisk.device", 16384),
        "a2091.rom": make_accel_rom("Commodore A2091 SCSI Autoboot ROM v40.4 (v7.0)", "scsi.device", 16384),
        "a4091.rom": make_accel_rom("Commodore A4091 Zorro III Fast SCSI-2 ROM v40.13", "2nd.scsi.device", 32768),
        "a570.rom": make_accel_rom("Commodore A570 CD-ROM & SCSI Extended ROM v2.30", "cdtv.device", 262144),
        "cdtv_scsi.rom": make_accel_rom("Commodore CDTV-SCSI (A570-SCSI) Autoboot ROM v35.19", "scsi.device", 16384),
        "cd32_fmv.rom": make_accel_rom("Commodore CD32 Full Motion Video (FMV) MPEG-1 ROM v40.35", "cd32mpeg.device", 262144),
        "blizzard_ppc.rom": make_accel_rom("Phase 5 Blizzard PPC 603e FlashROM v44.71", "blizzppc.device", 131072),
    }

    for rname, rdata in roms.items():
        for rd in rom_dirs:
            path = os.path.join(rd, rname)
            with open(path, "wb") as f:
                f.write(rdata)
            print(f"Wrote ROM {path} ({len(rdata)} bytes)")

    manuals = {
        "gvp_gforce_4040_manual.txt": (
            "========================================================================\n"
            "GREAT VALLEY PRODUCTS (GVP) G-FORCE 040 (A3000 / A4000 4040) USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/gforce4040\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The GVP G-Force 040 is a 200-pin CPU slot accelerator card for the\n"
            "   Amiga 3000 and Amiga 4000 series featuring a Motorola MC68040 CPU\n"
            "   (with integrated MMU and FPU), 32-bit burst Fast RAM, and an onboard\n"
            "   Fast SCSI-II DMA controller.\n\n"
            "2. CLOCK SPEED & MEMORY OPTIONS\n"
            "   - CPU Clock Speeds: 25 MHz, 28 MHz, 33 MHz, or 40 MHz\n"
            "   - Onboard 32-bit Fast RAM ($08000000): 0, 1, 2, 4, 8, 16, 32, or 64 MB\n\n"
            "3. ONBOARD SCSI-II CONTROLLER & HARD DISKS\n"
            "   - Driver: gvpscsi.device v4.15 (in ROM at $F00000 / AutoConfig)\n"
            "   - Supports SCSI Hard Disks (Unit 0 & Unit 1) and SCSI CD-ROM.\n"
            "   - Use Machine -> A3000/A4000 Accelerator -> SCSI Hard Disks to attach\n"
            "     or create custom RDB/OFS/FFS hard disk images.\n\n"
            "4. DRIVER SUPPORT DISK\n"
            "   - Insert `drivers/gvp_4040_install.adf` via Machine -> Insert Driver Disk.\n"
        ),
        "gvp_4060_trex2_manual.txt": (
            "========================================================================\n"
            "GVP 4060 (T-REX II) A4000 ACCELERATOR & SCSI-II USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/gvp4060\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The GVP 4060 (T-Rex II) is a high-performance processor card for the\n"
            "   Amiga 4000 range supporting either the Motorola MC68040 or MC68060\n"
            "   processor, up to 128 MB of 32-bit EDO/FPM SIMM RAM, and onboard\n"
            "   Fast SCSI-II DMA.\n\n"
            "2. CLOCK SPEED & MEMORY OPTIONS\n"
            "   - Processor: MC68060 (default) or MC68040\n"
            "   - Clock Speeds: 25, 33, 40, 50, 60, or 66 MHz\n"
            "   - 32-bit Fast RAM ($08000000): 0, 4, 8, 16, 32, 64, or 128 MB\n\n"
            "3. DRIVER & SCSI USAGE\n"
            "   - ROM: `roms/gvp_4060.rom`\n"
            "   - Driver Disk: `drivers/gvp_4060_install.adf` (contains 68060.library,\n"
            "     68040.library, Set4060, FastPrep, and gvpscsi.device).\n"
        ),
        "phase5_blizzard_4030_manual.txt": (
            "========================================================================\n"
            "PHASE 5 DIGITAL PRODUCTS BLIZZARD 4030 (A3000 / A4000) USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/blizzard4030\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 Blizzard 4030 upgrades the Amiga 3000 or Amiga 4000 CPU\n"
            "   slot with a full Motorola MC68030 CPU (with internal MMU) and MC68882\n"
            "   FPU running at up to 50 MHz, plus hardware MapROM support.\n\n"
            "2. CLOCK SPEED & MEMORY OPTIONS\n"
            "   - CPU + FPU Clock Speeds: 25, 33, 40, or 50 MHz\n"
            "   - Fast RAM: Uses motherboard Fast RAM + optional 0..128 MB 32-bit RAM\n\n"
            "3. DRIVER & ROM USAGE\n"
            "   - ROM: `roms/blizzard_4030.rom`\n"
            "   - Driver Disk: `drivers/blizzard_4030_install.adf` (BlizzConfig, CyberMap)\n"
        ),
        "phase5_cyberstorm_mk1_manual.txt": (
            "========================================================================\n"
            "PHASE 5 CYBERSTORM MK I (040 / 060) A4000 USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/cyberstorm1\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 CyberStorm Mk I is a modular processor card for the\n"
            "   Amiga 4000 range supporting interchangeable 68040 and 68060 CPU\n"
            "   modules, a RAM daughterboard up to 128 MB, and an optional Fast\n"
            "   SCSI-II DMA module.\n\n"
            "2. CLOCK SPEED & MEMORY OPTIONS\n"
            "   - CPU: MC68040 or MC68060 at 25, 33, 40, 50, 60, or 66 MHz\n"
            "   - 32-bit Fast RAM ($08000000): 0, 4, 8, 16, 32, 64, or 128 MB\n"
            "   - SCSI: Fast SCSI-II module (`cybscsi.device`), supports SCSI HD0 & HD1\n"
            "   - Driver Disk: `drivers/cyberstorm_mk1_install.adf`\n"
        ),
        "phase5_cyberstorm_mk2_manual.txt": (
            "========================================================================\n"
            "PHASE 5 CYBERSTORM MK II (040 / 060) A3000 & A4000 USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/cyberstorm2\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 CyberStorm Mk II fits both the Amiga 3000 and Amiga 4000\n"
            "   ranges, featuring an MC68040 or MC68060 CPU, 4 SIMM sockets on the\n"
            "   card for up to 128 MB of 32-bit Fast RAM, onboard 128 KB FlashROM,\n"
            "   and the optional CyberStorm Fast SCSI-II DMA module.\n\n"
            "2. CLOCK SPEED & MEMORY OPTIONS\n"
            "   - CPU: MC68040 or MC68060 at 25, 33, 40, 50, 60, or 66 MHz\n"
            "   - 32-bit Fast RAM ($08000000): 0, 4, 8, 16, 32, 64, or 128 MB\n"
            "   - FlashROM: `roms/cyberstorm_mk2.rom` ($F00000)\n"
            "   - Driver Disk: `drivers/cyberstorm_mk2_install.adf`\n"
        ),
        "phase5_cyberstorm_mk3_manual.txt": (
            "========================================================================\n"
            "PHASE 5 CYBERSTORM MK III (68060 + UW-SCSI) A3000 & A4000 USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/cyberstorm3\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 CyberStorm Mk III for the Amiga 3000 and Amiga 4000 features\n"
            "   an MC68060 CPU, a 64-bit wide memory architecture (up to 128 MB),\n"
            "   an onboard Symbios Logic 53C770 Ultra Wide SCSI controller (40 MB/s),\n"
            "   and a high-speed local expansion connector for the CyberVision PPC\n"
            "   graphics card.\n\n"
            "2. CLOCK SPEED, MEMORY, SCSI & GRAPHICS\n"
            "   - CPU: MC68060 at 50, 60, or 66 MHz\n"
            "   - 64-bit Fast RAM ($08000000): 0, 4, 8, 16, 32, 64, or 128 MB\n"
            "   - Ultra Wide SCSI: `cybppc.device` (user-definable SCSI HD0 & HD1)\n"
            "   - Optional Graphics: CyberVision PPC (Permedia 2 8 MB SGRAM)\n"
            "   - Driver Disk: `drivers/cyberstorm_mk3_install.adf`\n"
        ),
        "phase5_cyberstorm_ppc_manual.txt": (
            "========================================================================\n"
            "PHASE 5 CYBERSTORM PPC (604e + 68040/060) A3000 & A4000 USER MANUAL\n"
            "Hardware Reference: https://amiga.resource.cx/exp/cyberstormppc\n"
            "PowerUP Drivers & Utilities: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 CyberStorm PPC is a dual-processor accelerator for the\n"
            "   Amiga 3000 and Amiga 4000 series combining a 32-bit RISC PowerPC 604e\n"
            "   processor (at 150, 180, 200, or 233 MHz) with a Motorola MC68040 or\n"
            "   MC68060 companion processor, 64-bit wide Fast RAM up to 128 MB,\n"
            "   onboard Symbios Logic 53C770 Ultra Wide SCSI (`cybppc.device`), and\n"
            "   a dedicated local bus for the CyberVision PPC graphics card.\n\n"
            "2. DUAL-CPU ARCHITECTURE & BRIDGE ($F60000..$F600FF)\n"
            "   - PowerPC 604e PVR: 0x00090204 (32 GPRs, 32 FPRs, LR, CTR, CR, XER,\n"
            "     MSR, HID0/1, SRR0/1, SPRG0..3, DEC, TB, full integer/FP/load-store\n"
            "     and byte-reversed instruction set).\n"
            "   - 68k <-> PPC Bridge Registers at $F60000:\n"
            "     * $F60000: Control/Status (Bit 0=Running, Bit 1=Halted, Bit 3=IRQ68k,\n"
            "                Bit 7=Reset PPC)\n"
            "     * $F60004: PowerPC Boot/Entry PC\n"
            "     * $F60008..$F60017: Mailbox 0..3 (32-bit shared message registers)\n"
            "     * $F60018: PowerPC Clock Frequency in MHz (150/180/200/233)\n"
            "     * $F6001C: PowerPC PVR (0x00090204)\n"
            "     * $F60020: PowerPC R3 (First argument / return value)\n\n"
            "3. ROM & DRIVER SUPPORT DISKS\n"
            "   - FlashROM: `roms/cyberstorm_ppc.rom` (128 KB)\n"
            "   - System Disk: `drivers/cyberstorm_ppc_install.adf`\n"
            "   - PowerUP Utilities Disk: `drivers/powerup_utilities_support.adf`\n"
        ),
        "phase5_cybervision_ppc_manual.txt": (
            "========================================================================\n"
            "PHASE 5 CYBERVISION PPC (PERMEDIA 2 8 MB) GRAPHICS CARD USER MANUAL\n"
            "For CyberStorm Mk III and CyberStorm PPC (A3000 & A4000)\n"
            "PowerUP Drivers & Utilities: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 CyberVision PPC attaches directly to the local high-speed\n"
            "   bus of the CyberStorm Mk III or CyberStorm PPC. It is powered by a\n"
            "   3Dlabs Permedia 2 2D/3D graphics processor with a 230 MHz RAMDAC and\n"
            "   8 MB of 64-bit SGRAM.\n\n"
            "2. MEMORY MAP & HARDWARE ENGINE\n"
            "   - $E0000000..$E07FFFFF: 8 MB Linear Framebuffer Aperture (Big-Endian)\n"
            "   - $E0800000..$E0FFFFFF: 8 MB Byte-Swapped Aperture (Little-Endian)\n"
            "   - $EF000000..$EF01FFFF: Permedia 2 MMIO Control, CLUT/RAMDAC & 2D/3D\n"
            "     Hardware Blitter/Fill/Render Engine\n"
            "   - Pixel Formats: 8-bit CLUT, 15-bit RGB555, 16-bit RGB565, 24-bit RGB,\n"
            "     and 32-bit ARGB8888 up to 1600x1200.\n\n"
            "3. DRIVER SUPPORT DISK\n"
            "   - Insert `drivers/cybervision_ppc_install.adf` (`cybergraphics.library`,\n"
            "     `cgxsystem.library`, `Warp3D.library`, `cybergl.library`, `CVisionPPC`).\n"
        ),
        "powerup_ppc_software_guide.txt": (
            "========================================================================\n"
            "PHASE 5 POWERUP / WARPUP POWERPC UTILITIES, DRIVERS & SUPPORT GUIDE\n"
            "Official Archive & Downloads: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            "========================================================================\n\n"
            "1. POWERPC CPU OPTIONS & CONFIGURATION\n"
            "   - Board: Phase 5 CyberStorm PPC (for Amiga 3000 and Amiga 4000 ranges)\n"
            "   - PowerPC 604e Clock Speeds: 150 MHz, 180 MHz, 200 MHz, or 233 MHz\n"
            "   - Companion 68k CPU: Motorola MC68040 (25/33/40 MHz) or MC68060 (50/60/66 MHz)\n"
            "   - 64-bit Wide Local Fast RAM ($08000000): 4, 8, 16, 32, 64, or 128 MB\n\n"
            "2. SYSTEM LIBRARIES & KERNELS (Included on `powerup_utilities_support.adf`)\n"
            "   - `Libs:ppc.library` (v46.41): Phase 5 PowerUP native multitasking kernel\n"
            "     and PPCLibEmu compatibility layer for running ELF PowerPC tasks.\n"
            "   - `Libs:powerpc.library` (v16.1): Haage & Partner WarpOS / WarpUP V5.1\n"
            "     kernel for PowerPC 604e context switching and hardware exceptions.\n"
            "   - `Libs:ppcdiss.library` (v40.3): PowerPC 604e disassembler library.\n"
            "   - `Libs:68040.library` (v46.7) & `Libs:68060.library` (v46.15): Phase 5\n"
            "     multiprocessor-aware 68k support libraries (copy both to SYS:Libs/).\n"
            "   - `Libs:cybergl.library` & `Libs:Warp3DPPC.library`: Hardware-accelerated\n"
            "     3D libraries for the CyberVision PPC (3Dlabs Permedia 2).\n\n"
            "3. UTILITIES & TOOLS (`C:` on `powerup_utilities_support.adf`)\n"
            "   - `C:ShowPPCInfo` / `C:PPCTest`: Displays PowerPC 604e PVR (0x00090204),\n"
            "     active clock rate (150..233 MHz), 64-bit RAM bandwidth, and tests\n"
            "     68k <-> PowerPC mailbox and doorbell interrupts at $F60000.\n"
            "   - `C:CPU060`: Controls 68060 Superscalar dispatch, Branch Cache, Store\n"
            "     Buffer, and Instruction/Data caches.\n"
            "   - `C:CyberMap`: Copies Kickstart ROM into 64-bit Fast RAM for zero-wait\n"
            "     ROM execution on both 68k and PowerPC.\n"
            "   - `C:SCSIConfig` & `C:UnitControl`: Configures partitions and synchronous\n"
            "     Ultra Wide SCSI transfers on `cybppc.device` (Symbios 53C770).\n"
            "   - `C:FlashUpdate`: Updates the 128 KB FlashROM (`roms/cyberstorm_ppc.rom`).\n\n"
            "4. INSTALLATION INSTRUCTIONS\n"
            "   Step 1: Select Machine -> Amiga 3000 or Amiga 4000/040 / A4000T.\n"
            "   Step 2: In Expansion -> A3000 or A4000 CPU Accelerators, choose\n"
            "           'Phase 5 CyberStorm PPC (MC68040/060 + PowerPC 604e)'.\n"
            "   Step 3: In Expansion -> CyberStorm / PPC 604e / CyberVision PPC / SCSI,\n"
            "           select your 68k CPU (68040/68060), PowerPC 604e speed (150/180/\n"
            "           200/233 MHz), RAM size (up to 128 MB), and optional CyberVision PPC.\n"
            "   Step 4: Insert `drivers/cyberstorm_ppc_install.adf` or\n"
            "           `drivers/powerup_utilities_support.adf` from the Driver Support\n"
            "           Disk menu to install libraries and utilities to your Hard Disk.\n"
        ),
        "commodore_a2090_manual.txt": (
            "========================================================================\n"
            "COMMODORE A2090 ST-506 / SCSI HARD DISK CONTROLLER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a2090\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A2090 is a full-length Zorro II hard disk controller\n"
            "   for the Amiga 2000, Amiga 3000, and Amiga 4000 ranges supporting both\n"
            "   ST-506/MFM and SCSI-1 hard disk drives (WD33C93 + Z80 DMA).\n\n"
            "2. SPECIFICATIONS & CONFIGURATION\n"
            "   - AutoConfig ID: Manufacturer 514 ($0202), Product 1 ($01)\n"
            "   - Driver: `Devs:hddisk.device` (Units 1-2 ST-506, Units 3-9 SCSI)\n"
            "   - Driver Disk: `drivers/commodore_a2090_install.adf`\n"
        ),
        "commodore_a2090a_manual.txt": (
            "========================================================================\n"
            "COMMODORE A2090A AUTOBOOT ST-506 / SCSI CONTROLLER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a2090a\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A2090A adds 16 KB of onboard Autoboot ROMs (v34.4) to\n"
            "   the A2090 ST-506/SCSI controller for the Amiga 2000, Amiga 3000, and\n"
            "   Amiga 4000 ranges under Kickstart 1.3 and newer.\n\n"
            "2. ROM & DRIVER SUPPORT\n"
            "   - Autoboot ROM: `roms/a2090a.rom` (`hddisk.device` v34.4)\n"
            "   - Driver Disk: `drivers/commodore_a2090a_install.adf`\n"
        ),
        "commodore_a2090b_manual.txt": (
            "========================================================================\n"
            "COMMODORE A2090B OEM AUTOBOOT CONTROLLER (AMIGA 2000) USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a2090b\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A2090B is the OEM Autoboot SCSI/ST-506 controller\n"
            "   shipped in early Amiga 2000HD systems.\n\n"
            "2. ROM & DRIVER SUPPORT\n"
            "   - Autoboot ROM: `roms/a2090b.rom` (`hddisk.device` v34.6)\n"
            "   - Driver Disk: `drivers/commodore_a2090b_install.adf`\n"
        ),
        "commodore_a2091_manual.txt": (
            "========================================================================\n"
            "COMMODORE A2091 ZORRO II DMA SCSI & FAST RAM CONTROLLER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a2091\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A2091 is a Zorro II DMA SCSI controller (Commodore DMAC\n"
            "   390563 + WD33C93A @ 7 MHz) for the Amiga 2000, Amiga 3000, and Amiga\n"
            "   4000 ranges, with sockets for 0 KB, 512 KB, 1 MB, or 2 MB of onboard\n"
            "   16-bit AutoConfig Fast RAM.\n\n"
            "2. SPECIFICATIONS & CONFIGURATION\n"
            "   - SCSI AutoConfig ID: Manufacturer 514 ($0202), Product 3 ($03)\n"
            "   - RAM AutoConfig ID: Manufacturer 514 ($0202), Product 10 ($0A)\n"
            "   - Onboard Fast RAM: Selectable 0 KB, 512 KB, 1 MB, or 2 MB\n"
            "   - Autoboot ROM: `roms/a2091.rom` (`scsi.device` v40.4 / v7.0)\n"
            "   - Driver Disk: `drivers/commodore_a2091_install.adf`\n"
        ),
        "commodore_a4091_manual.txt": (
            "========================================================================\n"
            "COMMODORE A4091 ZORRO III FAST SCSI-2 CONTROLLER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a4091\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A4091 is a 32-bit Zorro III Bus-Master Fast SCSI-2\n"
            "   host adapter for the Amiga 3000 and Amiga 4000 ranges powered by an\n"
            "   NCR 53C710 RISC SCSI I/O processor running at 50 MHz (up to 10 MB/s).\n\n"
            "2. SPECIFICATIONS & CONFIGURATION\n"
            "   - Zorro III AutoConfig ID: Manufacturer 514 ($0202), Product 84 ($54)\n"
            "   - Aperture: 16 MB Zorro III space (ROM at +$000000, NCR 53C710 at +$800000)\n"
            "   - Autoboot ROM: `roms/a4091.rom` (`scsi.device` / `2nd.scsi.device` v40.13)\n"
            "   - Driver Disk: `drivers/commodore_a4091_install.adf`\n"
        ),
        "commodore_a570_manual.txt": (
            "========================================================================\n"
            "COMMODORE A570 CD-ROM, FAST RAM & SCSI EXPANSION USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a570\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore A570 attaches to the 86-pin side expansion slot of the\n"
            "   Amiga 500 and Amiga 500+, turning the system into a full CDTV-compatible\n"
            "   multimedia workstation with a single-speed caddy CD-ROM drive, 4 KB\n"
            "   non-volatile Bookmark SRAM ($DC8000), optional 2 MB AutoConfig Fast RAM,\n"
            "   and an expansion bay for the A570-SCSI hard disk interface.\n\n"
            "2. ROM & DRIVER SUPPORT\n"
            "   - Extended ROM: `roms/a570.rom` (256 KB v2.30 at $F00000)\n"
            "   - Utility & Driver Disks: `drivers/commodore_a570_install.adf` and\n"
            "     `disks/a570_util.adf`\n"
        ),
        "commodore_cdtv_scsi_manual.txt": (
            "========================================================================\n"
            "COMMODORE CDTV-SCSI (A570-SCSI) HOST ADAPTER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/cdtvscsi\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore CDTV-SCSI (and A570-SCSI) expansion adds a WD33C93A\n"
            "   SCSI-1/SCSI-2 controller connected to the onboard CDTV DMAC ($E90000),\n"
            "   allowing internal and external SCSI hard disks (SCSI HD0 & HD1) to be\n"
            "   used with the Commodore CDTV.\n\n"
            "2. ROM & DRIVER SUPPORT\n"
            "   - ROM: `roms/cdtv_scsi.rom` (`scsi.device` v35.19)\n"
            "   - Driver Disk: `drivers/commodore_cdtv_scsi_install.adf`\n"
        ),
        "commodore_a2031_manual.txt": (
            "========================================================================\n"
            "COMMODORE A2031 / A2300 VIDEO SLOT COMPOSITE & RF ENCODER USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a2031\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Amiga 2000 motherboard only outputs monochrome composite video\n"
            "   by default and has no RF modulator. The Commodore A2031 / A2300\n"
            "   installs into the 36-pin Amiga 2000 Video Slot to provide full colour\n"
            "   PAL/NTSC Composite Video and RF TV output.\n\n"
            "2. EMULATOR INTEGRATION\n"
            "   - Enable via Expansion -> Video Encoders -> Commodore A2031 (A2000).\n"
            "   - Without the A2031 enabled on the A2000 range, Composite and RF\n"
            "     display effects are disabled.\n"
        ),
        "commodore_a520_manual.txt": (
            "========================================================================\n"
            "COMMODORE A520 VIDEO / RF TV MODULATOR (A500 / A500+) USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/a520\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Amiga 500 and Amiga 500+ do not include a built-in RF modulator\n"
            "   (only 23-pin RGB and monochrome RCA video). The external Commodore\n"
            "   A520 plugs into the 23-pin RGB Video port and provides colour\n"
            "   Composite Video and VHF/UHF RF Television output.\n\n"
            "2. EMULATOR INTEGRATION\n"
            "   - Enable via Expansion -> Video Encoders -> Commodore A520 (A500/A500+).\n"
            "   - Without the A520 enabled on the A500 and A500+, RF display effects\n"
            "     are disabled.\n"
        ),
        "commodore_cd32_fmv_manual.txt": (
            "========================================================================\n"
            "COMMODORE CD32 FULL MOTION VIDEO (FMV) MPEG-1 CARTRIDGE USER MANUAL\n"
            "Reference: https://amiga.resource.cx/exp/fmv\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Commodore CD32 Full Motion Video (FMV) module plugs into the rear\n"
            "   expansion bay of the Amiga CD32, adding hardware VideoCD (White Book)\n"
            "   and MPEG-1 ISO 11172 video/audio decoding via a C-Cube CL450 video\n"
            "   decoder, LSI Logic L64111 audio decoder, 512 KB DRAM, and a 256 KB\n"
            "   ROM (`cd32mpeg.device` v40.35).\n\n"
            "2. ROM & DRIVER SUPPORT\n"
            "   - Enabled by default on CD32 (toggleable under Expansion -> CD32).\n"
            "   - ROM: `roms/cd32_fmv.rom` (256 KB at $F00000) & CL450/L64111 at $B80040\n"
            "   - Driver Disk: `drivers/commodore_cd32_fmv_install.adf`\n"
        ),
        "phase5_blizzard_ppc_manual.txt": (
            "========================================================================\n"
            "PHASE 5 BLIZZARD PPC (603e + 68LC040/040/060) A1200 USER MANUAL\n"
            "Hardware Reference: https://amiga.resource.cx/exp/blizzardppc\n"
            "PowerUP Drivers & Utilities: https://powerup.amigaworld.de/index.php?lang=en&page=13\n"
            "========================================================================\n\n"
            "1. OVERVIEW\n"
            "   The Phase 5 Blizzard PPC is a dual-processor trapdoor accelerator for\n"
            "   the Amiga 1200 range combining a PowerPC 603e RISC processor with a\n"
            "   Motorola 68k companion processor, two 72-pin SIMM sockets supporting\n"
            "   up to 256 MB of Fast RAM, and optional onboard Fast SCSI-II.\n\n"
            "2. PROCESSOR, CLOCK & MEMORY OPTIONS\n"
            "   - PowerPC 603e CPU (PVR 0x00060103): 160 MHz, 200 MHz, 240 MHz, or 250 MHz\n"
            "   - 68k Companion CPU: MC68LC040 (25 MHz), MC68040 (25/33/40 MHz), or\n"
            "     MC68060 (50/60/66 MHz)\n"
            "   - Fast RAM ($08000000): 4, 8, 16, 32, 64, 128, or 256 MB\n"
            "   - Onboard Fast SCSI-II: `blizzppc.device` (NCR 53C710)\n\n"
            "3. ROM & DRIVER SUPPORT\n"
            "   - FlashROM: `roms/blizzard_ppc.rom` (128 KB)\n"
            "   - Install Disk: `drivers/blizzard_ppc_install.adf`\n"
            "   - PowerUP Utilities Disk: `drivers/powerup_utilities_support.adf`\n"
        ),
    }

    for mname, mtext in manuals.items():
        for md in manual_dirs:
            path = os.path.join(md, mname)
            with open(path, "w", encoding="utf-8") as f:
                f.write(mtext)
            print(f"Wrote Manual {path} ({len(mtext)} bytes)")


if __name__ == "__main__":
    main()
