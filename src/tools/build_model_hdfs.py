#!/usr/bin/env python3
"""
Builds and verifies dedicated 40 MB RDB + OFS boot hard drive images (.hdf)
for every hard-drive Amiga model and expansion option, with the originally
supplied Workbench version and model-specific system drivers pre-installed,
and backs up all pristine .hdf images to backups/.
"""

import os
import shutil
import struct

ROOT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DISKS_DIR = os.path.join(ROOT_DIR, "disks")
DRIVERS_DIR = os.path.join(ROOT_DIR, "drivers")
BACKUPS_DIR = os.path.join(ROOT_DIR, "backups")
REL_DISKS_DIR = os.path.join(ROOT_DIR, "build", "x64", "Release", "disks")
REL_BACKUPS_DIR = os.path.join(ROOT_DIR, "build", "x64", "Release", "backups")

PART_START_BLK = 256
PART_OFF = PART_START_BLK * 512
PART_BLOCKS_40MB = 638 * 4 * 32  # 81,664 blocks
ROOT_REL_40MB = PART_BLOCKS_40MB // 2  # 40,832
BM_PAGES_40MB = 21  # blocks 40833..40853


def get_u32(b, off):
    return struct.unpack(">I", b[off : off + 4])[0]


def get_i32(b, off):
    return struct.unpack(">i", b[off : off + 4])[0]


def put_u32(b, off, v):
    struct.pack_into(">I", b, off, v & 0xFFFFFFFF)


def put_i32(b, off, v):
    struct.pack_into(">i", b, off, v)


def calc_bsum(blk, csum_word_idx=5):
    words = list(struct.unpack(">128I", blk[:512]))
    words[csum_word_idx] = 0
    s = sum(words) & 0xFFFFFFFF
    return (-s) & 0xFFFFFFFF


def update_block_csum(img, rel_blk, csum_word_idx=5):
    off = PART_OFF + rel_blk * 512
    csum = calc_bsum(img[off : off + 512], csum_word_idx)
    put_u32(img, off + csum_word_idx * 4, csum)


def amiga_hash(name):
    h = len(name)
    for ch in name.upper():
        h = (h * 13 + ord(ch)) & 0x7FF
    return (h % 72) + 6  # word index 6..77 (byte offset 24..311)


def read_ofs_file(data, part_off, fhdr_rel):
    out = bytearray()
    cur = fhdr_rel
    while cur != 0:
        off = part_off + cur * 512
        blk = data[off : off + 512]
        ptrs = []
        for i in range(72):
            p = get_u32(blk, 24 + (71 - i) * 4)
            if p != 0:
                ptrs.append(p)
        for p in ptrs:
            doff = part_off + p * 512
            dblk = data[doff : doff + 512]
            dsz = get_u32(dblk, 12)
            out.extend(dblk[24 : 24 + dsz])
        cur = get_u32(blk, 492)  # extension block
    fsize = get_u32(data, part_off + fhdr_rel * 512 + 324)
    return bytes(out[:fsize])


def extract_adf_files(adf_path):
    """Extract all files from an 880 KB OFS ADF into a dict of {'Dir/File': bytes}."""
    with open(adf_path, "rb") as f:
        data = f.read()
    files = {}

    def walk(dir_rel, prefix=""):
        off = dir_rel * 512
        blk = data[off : off + 512]
        for i in range(72):
            ptr = get_u32(blk, 24 + i * 4)
            while ptr != 0:
                eoff = ptr * 512
                eb = data[eoff : eoff + 512]
                nl = eb[432]
                nm = eb[433 : 433 + nl].decode("latin1", errors="replace")
                st = get_i32(eb, 508)
                full = f"{prefix}/{nm}" if prefix else nm
                if st == 2:
                    walk(ptr, full)
                elif st == -3:
                    files[full] = read_ofs_file(data, 0, ptr)
                ptr = get_u32(eb, 496)

    walk(880, "")
    return files


def extract_ofs_tree(data, part_off, root_rel):
    """Extract full directory and file tree from an OFS partition."""
    items = []  # (rel_path, is_dir, content_bytes, protect, days, mins, ticks, comment)

    def walk(dir_rel, prefix=""):
        off = part_off + dir_rel * 512
        blk = data[off : off + 512]
        entries = []
        for i in range(72):
            ptr = get_u32(blk, 24 + i * 4)
            while ptr != 0:
                eoff = part_off + ptr * 512
                eb = data[eoff : eoff + 512]
                nl = eb[432]
                nm = eb[433 : 433 + nl].decode("latin1", errors="replace")
                st = get_i32(eb, 508)
                prot = get_u32(eb, 320)
                cl = eb[328]
                comm = eb[329 : 329 + cl].decode("latin1", errors="replace")
                days, mins, ticks = struct.unpack(">3I", eb[420:432])
                entries.append((nm, st, ptr, prot, days, mins, ticks, comm))
                ptr = get_u32(eb, 496)
        entries.sort(key=lambda x: x[0].lower())
        for nm, st, ptr, prot, days, mins, ticks, comm in entries:
            full = f"{prefix}/{nm}" if prefix else nm
            if st == 2:
                items.append((full, True, b"", prot, days, mins, ticks, comm))
                walk(ptr, full)
            elif st == -3:
                content = read_ofs_file(data, part_off, ptr)
                items.append((full, False, content, prot, days, mins, ticks, comm))

    walk(root_rel, "")
    return items


def collect_used_blocks(img, root_rel=ROOT_REL_40MB):
    """Walk the entire OFS tree starting at root_rel and return the set of all used relative blocks."""
    used = {0, 1, root_rel}
    for p in range(BM_PAGES_40MB):
        used.add(root_rel + 1 + p)

    def visit_dir(drel):
        used.add(drel)
        off = PART_OFF + drel * 512
        for i in range(72):
            ptr = get_u32(img, off + 24 + i * 4)
            while ptr != 0:
                used.add(ptr)
                eoff = PART_OFF + ptr * 512
                st = get_i32(img, eoff + 508)
                if st == 2:
                    visit_dir(ptr)
                elif st == -3:
                    cur = ptr
                    while cur != 0:
                        used.add(cur)
                        coff = PART_OFF + cur * 512
                        for j in range(72):
                            dp = get_u32(img, coff + 24 + j * 4)
                            if dp != 0:
                                used.add(dp)
                        cur = get_u32(img, coff + 492)
                ptr = get_u32(img, eoff + 496)

    visit_dir(root_rel)
    return used


def rebuild_bitmap_40mb(img, used_blocks):
    """Recompute all 21 bitmap blocks (40833..40853) from used_blocks and mask trailing bits."""
    root_off = PART_OFF + ROOT_REL_40MB * 512
    put_u32(img, root_off + 312, 0xFFFFFFFF)  # bm_flag valid
    for p in range(25):
        put_u32(img, root_off + 316 + p * 4, (ROOT_REL_40MB + 1 + p) if p < BM_PAGES_40MB else 0)
    put_u32(img, root_off + 416, 0)  # bm_ext = 0
    update_block_csum(img, ROOT_REL_40MB, 5)

    bm_bits = PART_BLOCKS_40MB - 2  # 81,662 valid bits (rel_blk 2..81663)
    for p in range(BM_PAGES_40MB):
        bm_rel = ROOT_REL_40MB + 1 + p
        bm_off = PART_OFF + bm_rel * 512
        # Start all bits as 1 (free)
        for w in range(1, 128):
            put_u32(img, bm_off + w * 4, 0xFFFFFFFF)
        for rem in range(4064):
            bit_idx = p * 4064 + rem
            rel_blk = bit_idx + 2
            if bit_idx >= bm_bits or rel_blk in used_blocks:
                lw = 1 + (rem // 32)
                bit = rem % 32
                v = get_u32(img, bm_off + lw * 4)
                v &= ~(1 << bit)
                put_u32(img, bm_off + lw * 4, v)
        update_block_csum(img, bm_rel, 0)


def find_entry_in_dir(img, dir_rel, name):
    """Return (entry_rel, prev_rel_or_0) if name exists in dir_rel, else (0, last_in_chain_or_0)."""
    h_slot = amiga_hash(name)
    off = PART_OFF + dir_rel * 512
    ptr = get_u32(img, off + h_slot * 4)
    prev = 0
    target_up = name.upper()
    while ptr != 0:
        eoff = PART_OFF + ptr * 512
        nl = img[eoff + 432]
        nm = img[eoff + 433 : eoff + 433 + nl].decode("latin1", errors="replace")
        if nm.upper() == target_up:
            return ptr, prev
        prev = ptr
        ptr = get_u32(img, eoff + 496)
    return 0, prev


def write_bstr(img, off, max_len, s):
    b = s.encode("latin1", errors="replace")[:max_len]
    img[off] = len(b)
    img[off + 1 : off + 1 + len(b)] = b


def alloc_block(used_blocks, start_hint=2):
    for blk in range(start_hint, PART_BLOCKS_40MB):
        if blk not in used_blocks:
            used_blocks.add(blk)
            return blk
    raise RuntimeError("Disk full")


def ensure_dir(img, used_blocks, parent_rel, name):
    existing, prev = find_entry_in_dir(img, parent_rel, name)
    if existing != 0:
        return existing
    drel = alloc_block(used_blocks, 2)
    doff = PART_OFF + drel * 512
    img[doff : doff + 512] = b"\x00" * 512
    put_u32(img, doff + 0, 2)  # T_HEADER
    put_u32(img, doff + 4, drel)  # header_key
    put_u32(img, doff + 420, 5000)  # days
    write_bstr(img, doff + 432, 30, name)
    put_u32(img, doff + 500, parent_rel)
    put_i32(img, doff + 508, 2)  # ST_USERDIR
    update_block_csum(img, drel, 5)

    h_slot = amiga_hash(name)
    if prev == 0:
        put_u32(img, PART_OFF + parent_rel * 512 + h_slot * 4, drel)
        update_block_csum(img, parent_rel, 5)
    else:
        put_u32(img, PART_OFF + prev * 512 + 496, drel)
        update_block_csum(img, prev, 5)
    return drel


def inject_file(img, used_blocks, rel_path, content, prot=0, days=5000, mins=0, ticks=0, comment=""):
    parts = [p for p in rel_path.split("/") if p]
    parent_rel = ROOT_REL_40MB
    for dname in parts[:-1]:
        parent_rel = ensure_dir(img, used_blocks, parent_rel, dname)
    fname = parts[-1]

    # If file already exists in parent_rel, unlink it from the hash chain first
    existing, prev = find_entry_in_dir(img, parent_rel, fname)
    h_slot = amiga_hash(fname)
    if existing != 0:
        next_chain = get_u32(img, PART_OFF + existing * 512 + 496)
        if prev == 0:
            put_u32(img, PART_OFF + parent_rel * 512 + h_slot * 4, next_chain)
            update_block_csum(img, parent_rel, 5)
        else:
            put_u32(img, PART_OFF + prev * 512 + 496, next_chain)
            update_block_csum(img, prev, 5)
        _, prev = find_entry_in_dir(img, parent_rel, fname)

    fhdr_rel = alloc_block(used_blocks, 2)
    # Split content into 488-byte OFS data chunks
    chunks = [content[i : i + 488] for i in range(0, len(content), 488)]
    data_blks = [alloc_block(used_blocks, fhdr_rel + 1) for _ in chunks]

    # Number of extension blocks needed (72 data block pointers per header/ext block)
    ext_groups = [data_blks[i : i + 72] for i in range(72, len(data_blks), 72)]
    ext_blks = [alloc_block(used_blocks, fhdr_rel + 1) for _ in ext_groups]

    # Write OFS data blocks
    for idx, (dblk_rel, chunk) in enumerate(zip(data_blks, chunks)):
        doff = PART_OFF + dblk_rel * 512
        img[doff : doff + 512] = b"\x00" * 512
        put_u32(img, doff + 0, 8)  # T_DATA
        put_u32(img, doff + 4, fhdr_rel)  # header_key
        put_u32(img, doff + 8, idx + 1)  # seq_num (1-based)
        put_u32(img, doff + 12, len(chunk))  # data_size
        next_d = data_blks[idx + 1] if (idx + 1) < len(data_blks) else 0
        put_u32(img, doff + 16, next_d)  # next_data
        img[doff + 24 : doff + 24 + len(chunk)] = chunk
        update_block_csum(img, dblk_rel, 5)

    # Write OFS extension blocks (T_LIST = 16, ST_FILE = -3)
    for e_idx, (eblk_rel, grp) in enumerate(zip(ext_blks, ext_groups)):
        eoff = PART_OFF + eblk_rel * 512
        img[eoff : eoff + 512] = b"\x00" * 512
        put_u32(img, eoff + 0, 16)  # T_LIST
        put_u32(img, eoff + 4, eblk_rel)  # header_key = self
        put_u32(img, eoff + 8, len(grp))  # high_seq
        for j, dptr in enumerate(grp):
            put_u32(img, eoff + 24 + (71 - j) * 4, dptr)
        next_ext = ext_blks[e_idx + 1] if (e_idx + 1) < len(ext_blks) else 0
        put_u32(img, eoff + 492, next_ext)
        put_u32(img, eoff + 500, fhdr_rel)  # parent = file header
        put_i32(img, eoff + 508, -3)  # ST_FILE
        update_block_csum(img, eblk_rel, 5)

    # Write file header block
    foff = PART_OFF + fhdr_rel * 512
    img[foff : foff + 512] = b"\x00" * 512
    first_grp = data_blks[:72]
    put_u32(img, foff + 0, 2)  # T_HEADER
    put_u32(img, foff + 4, fhdr_rel)  # header_key
    put_u32(img, foff + 8, len(first_grp))  # high_seq
    put_u32(img, foff + 16, data_blks[0] if data_blks else 0)  # first_data
    for j, dptr in enumerate(first_grp):
        put_u32(img, foff + 24 + (71 - j) * 4, dptr)
    put_u32(img, foff + 320, prot)
    put_u32(img, foff + 324, len(content))
    if comment:
        write_bstr(img, foff + 328, 79, comment)
    put_u32(img, foff + 420, days)
    put_u32(img, foff + 424, mins)
    put_u32(img, foff + 428, ticks)
    write_bstr(img, foff + 432, 30, fname)
    put_u32(img, foff + 492, ext_blks[0] if ext_blks else 0)
    put_u32(img, foff + 500, parent_rel)
    put_i32(img, foff + 508, -3)  # ST_FILE
    update_block_csum(img, fhdr_rel, 5)

    if prev == 0:
        put_u32(img, PART_OFF + parent_rel * 512 + h_slot * 4, fhdr_rel)
        update_block_csum(img, parent_rel, 5)
    else:
        put_u32(img, PART_OFF + prev * 512 + 496, fhdr_rel)
        update_block_csum(img, prev, 5)


def make_empty_40mb_hdf(vol_name, boot_block_1024):
    """Create a fresh formatted 40 MB RDB + OFS image with the given 1024-byte partition boot block."""
    total_bytes = 40 * 1024 * 1024
    img = bytearray(total_bytes)
    cyl, heads, spt = 640, 4, 32

    # Block 0: RDSK
    rdbw = [0] * 64
    rdbw[0] = 0x5244534B  # 'RDSK'
    rdbw[1] = 64
    rdbw[3] = 7
    rdbw[4] = 512
    rdbw[5] = 0x07
    rdbw[6] = 0xFFFFFFFF
    rdbw[7] = 1  # part_list = block 1
    rdbw[8] = 0xFFFFFFFF
    rdbw[16] = cyl
    rdbw[17] = spt
    rdbw[18] = heads
    rdbw[32] = 0
    rdbw[33] = 15
    rdbw[34] = 2
    rdbw[35] = cyl - 1
    rdbw[36] = heads * spt
    rdbw[38] = 1
    rdbw[2] = (-sum(rdbw)) & 0xFFFFFFFF
    for i, w in enumerate(rdbw):
        put_u32(img, i * 4, w)

    # Block 1: PART ('DH0')
    raw = bytearray(512)
    put_u32(raw, 0, 0x50415254)  # 'PART'
    put_u32(raw, 4, 64)
    put_u32(raw, 12, 7)
    put_u32(raw, 16, 0xFFFFFFFF)
    put_u32(raw, 20, 1)  # bootable
    write_bstr(raw, 36, 30, "DH0")
    env = [
        16, 128, 0, heads, 1, spt, 2, 0, 0,
        2, cyl - 1, 30, 0, 0x7FFFFFFE, 0x00FFFFFE, 0, 0x444F5300
    ]
    for i, w in enumerate(env):
        put_u32(raw, 128 + i * 4, w)
    pw = list(struct.unpack(">64I", raw[:256]))
    pw[2] = 0
    pw[2] = (-sum(pw)) & 0xFFFFFFFF
    put_u32(raw, 8, pw[2])
    img[512:1024] = raw

    # Partition Boot Block at PART_OFF (0x20000)
    assert len(boot_block_1024) == 1024
    img[PART_OFF : PART_OFF + 1024] = boot_block_1024

    # Root Block at ROOT_REL_40MB (40832)
    roff = PART_OFF + ROOT_REL_40MB * 512
    put_u32(img, roff + 0, 2)
    put_u32(img, roff + 12, 72)
    put_u32(img, roff + 312, 0xFFFFFFFF)
    for p in range(BM_PAGES_40MB):
        put_u32(img, roff + 316 + p * 4, ROOT_REL_40MB + 1 + p)
    put_u32(img, roff + 420, 5000)
    write_bstr(img, roff + 432, 30, vol_name)
    put_u32(img, roff + 472, 5000)
    put_u32(img, roff + 484, 5000)
    put_i32(img, roff + 508, 1)  # ST_ROOT
    update_block_csum(img, ROOT_REL_40MB, 5)
    return img


def clone_and_customize_40mb(base_img_bytes, boot_block_1024, extra_driver_adfs=None, extra_files=None):
    """
    Take a 40 MB RDB+OFS image, install the verified 1024-byte boot block,
    inject any model-specific driver files from extra_driver_adfs (excluding S/Startup-Sequence
     and ReadMe.txt so the OS Startup-Sequence is never clobbered), and rebuild the 21 bitmap
    blocks with proper masking.
    """
    img = bytearray(base_img_bytes)
    assert len(img) == 40 * 1024 * 1024
    img[PART_OFF : PART_OFF + 1024] = boot_block_1024
    used = collect_used_blocks(img, ROOT_REL_40MB)

    if extra_driver_adfs:
        for adf_name in extra_driver_adfs:
            adf_path = os.path.join(DRIVERS_DIR, adf_name)
            if not os.path.exists(adf_path):
                continue
            adf_files = extract_adf_files(adf_path)
            for rel_path, content in sorted(adf_files.items()):
                low = rel_path.lower()
                if low == "s/startup-sequence" or low == "readme.txt":
                    continue
                inject_file(img, used, rel_path, content)

    if extra_files:
        for rel_path, content in sorted(extra_files.items()):
            inject_file(img, used, rel_path, content)

    used = collect_used_blocks(img, ROOT_REL_40MB)
    rebuild_bitmap_40mb(img, used)
    return bytes(img)


def verify_40mb_hdf(path):
    """Strictly verify RDB, Boot Block ones'-complement checksum, Root Block, and all 21 Bitmap Blocks."""
    with open(path, "rb") as f:
        d = f.read()
    assert len(d) == 40 * 1024 * 1024, f"{path}: size {len(d)} != 40 MB"
    assert d[:4] == b"RDSK", f"{path}: missing RDSK"
    assert d[512:516] == b"PART", f"{path}: missing PART"

    # Verify Boot Block ones'-complement checksum and non-zero boot code
    bwords = struct.unpack(">256I", d[PART_OFF : PART_OFF + 1024])
    acc = 0
    for i, w in enumerate(bwords):
        if i == 1:
            continue
        acc += w
        if acc > 0xFFFFFFFF:
            acc = (acc & 0xFFFFFFFF) + 1
    expected_bcsum = (~acc) & 0xFFFFFFFF
    assert bwords[1] == expected_bcsum, f"{path}: boot checksum {bwords[1]:#x} != {expected_bcsum:#x}"
    assert any(bwords[3:20]), f"{path}: boot block code is empty!"

    # Verify Root Block at 40832
    roff = PART_OFF + ROOT_REL_40MB * 512
    assert get_u32(d, roff) == 2 and get_i32(d, roff + 508) == 1, f"{path}: invalid root block at {ROOT_REL_40MB}"
    assert calc_bsum(d[roff : roff + 512], 5) == get_u32(d, roff + 20), f"{path}: bad root checksum"

    # Verify all 21 Bitmap Blocks
    free_bits = 0
    for p in range(BM_PAGES_40MB):
        bm_rel = get_u32(d, roff + 316 + p * 4)
        assert bm_rel == ROOT_REL_40MB + 1 + p, f"{path}: bm_page[{p}]={bm_rel}"
        boff = PART_OFF + bm_rel * 512
        assert calc_bsum(d[boff : boff + 512], 0) == get_u32(d, boff), f"{path}: bad bitmap {p} checksum"
        bwords = struct.unpack(">127I", d[boff + 4 : boff + 512])
        free_bits += sum(bin(w).count("1") for w in bwords)
        if p == 20:
            # Check that bit 382..4063 in bm[20] are all 0
            for rem in range(382, 4064):
                w = bwords[rem // 32]
                assert (w & (1 << (rem % 32))) == 0, f"{path}: unmasked trailing bit {rem} in bm[20]"
    return free_bits


def main():
    os.makedirs(BACKUPS_DIR, exist_ok=True)
    os.makedirs(REL_DISKS_DIR, exist_ok=True)
    os.makedirs(REL_BACKUPS_DIR, exist_ok=True)

    # Load base images from disks/
    with open(os.path.join(DISKS_DIR, "hd8plus.hdf"), "rb") as f:
        raw_wb13 = f.read()
    with open(os.path.join(DISKS_DIR, "a530.hdf"), "rb") as f:
        raw_a530 = f.read()
    with open(os.path.join(DISKS_DIR, "a600hd-40mb.hdf"), "rb") as f:
        raw_wb20 = f.read()
    with open(os.path.join(DISKS_DIR, "a1200hd-40mb.hdf"), "rb") as f:
        raw_wb31 = f.read()

    boot_13 = raw_wb13[PART_OFF : PART_OFF + 1024]
    boot_20_31 = raw_wb20[PART_OFF : PART_OFF + 1024]

    # Rebuild 30 MB aros-wb.hdf into a 40 MB RDB+OFS image preserving all AROS files
    aros_src_path = os.path.join(DISKS_DIR, "aros-wb.hdf")
    with open(aros_src_path, "rb") as f:
        raw_aros = f.read()
    if len(raw_aros) != 40 * 1024 * 1024:
        aros_items = extract_ofs_tree(raw_aros, PART_OFF, 30592)
        aros_img = make_empty_40mb_hdf("AROS", boot_20_31)
        aros_used = collect_used_blocks(aros_img, ROOT_REL_40MB)
        for rel_path, is_dir, content, prot, days, mins, ticks, comm in aros_items:
            if is_dir:
                parts = [p for p in rel_path.split("/") if p]
                prel = ROOT_REL_40MB
                for dn in parts:
                    prel = ensure_dir(aros_img, aros_used, prel, dn)
            else:
                inject_file(aros_img, aros_used, rel_path, content, prot, days, mins, ticks, comm)
        aros_used = collect_used_blocks(aros_img, ROOT_REL_40MB)
        rebuild_bitmap_40mb(aros_img, aros_used)
        raw_aros_40mb = bytes(aros_img)
    else:
        raw_aros_40mb = clone_and_customize_40mb(raw_aros, boot_20_31)

    # Specifications for every model and expansion option's dedicated 40 MB boot HDF
    specs = {
        # Amiga 500 + GVP HD8+ (Workbench 1.3.3 + GVP & EXP8000 tools)
        "a500_hd8plus.hdf": (raw_wb13, boot_13, ["pps_exp8000_install.adf"]),
        "hd8plus.hdf": (raw_wb13, boot_13, ["pps_exp8000_install.adf"]),
        # Amiga 500 + GVP A530 Turbo (Workbench 2.05 + AddA530Mem + GVP tools)
        "a500_a530.hdf": (raw_a530, boot_20_31, []),
        "a530.hdf": (raw_a530, boot_20_31, []),
        # Amiga 2000HD (Workbench 1.3.3 + Commodore A2090/A2090A/A2090B/A2091 + A2232 drivers)
        "a2000hd.hdf": (
            raw_wb13,
            boot_13,
            [
                "commodore_a2090_install.adf",
                "commodore_a2090a_install.adf",
                "commodore_a2090b_install.adf",
                "commodore_a2091_install.adf",
                "commodore_a2232_install.adf",
            ],
        ),
        # Amiga 2500A (68020 & 68030, Workbench 1.3.3 + Commodore SCSI & A2232 drivers)
        "a2500a_020.hdf": (
            raw_wb13,
            boot_13,
            ["commodore_a2090a_install.adf", "commodore_a2091_install.adf", "commodore_a2232_install.adf"],
        ),
        "a2500a_030.hdf": (
            raw_wb13,
            boot_13,
            ["commodore_a2090a_install.adf", "commodore_a2091_install.adf", "commodore_a2232_install.adf"],
        ),
        # Amiga 2500B (68020 & 68030, Workbench 2.05 + Commodore SCSI & A2232 drivers)
        "a2500b_020.hdf": (
            raw_wb20,
            boot_20_31,
            ["commodore_a2090a_install.adf", "commodore_a2091_install.adf", "commodore_a2232_install.adf"],
        ),
        "a2500b_030.hdf": (
            raw_wb20,
            boot_20_31,
            ["commodore_a2090a_install.adf", "commodore_a2091_install.adf", "commodore_a2232_install.adf"],
        ),
        # Amiga 600HD (Workbench 2.05 + Apollo 68040/68060 libraries)
        "a600hd-40mb.hdf": (raw_wb20, boot_20_31, ["apollo_3040_3060_install.adf"]),
        # Amiga 1200HD (Workbench 3.1 + Phase 5 Blizzard PPC & 68040/68060 libraries)
        "a1200hd-40mb.hdf": (raw_wb31, boot_20_31, ["blizzard_ppc_install.adf"]),
        # Amiga 3000 range — Workbench 2.05 models (A3000, A3000T, A3500)
        "a3000_wb20.hdf": (
            raw_wb20,
            boot_20_31,
            [
                "commodore_a2090a_install.adf",
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
            ],
        ),
        "a3000t_wb20.hdf": (
            raw_wb20,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
            ],
        ),
        "a3500_wb20.hdf": (
            raw_wb20,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
            ],
        ),
        # Amiga 3000 range — Workbench 3.1 models (A3000 3.1, A3000T+40)
        "a3000_wb31.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
                "powerup_utilities_support.adf",
            ],
        ),
        "a3000t40_wb31.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
                "powerup_utilities_support.adf",
            ],
        ),
        # Legacy A3000 filenames rebuilt as 40 MB drives for backward compatibility
        "a3000_hd60.hdf": (
            raw_wb20,
            boot_20_31,
            ["commodore_a3640_install.adf", "gvp_gforce040_install.adf", "apollo_3040_3060_install.adf"],
        ),
        "a3000_wb31_hd60.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a3640_install.adf",
                "gvp_gforce040_install.adf",
                "apollo_3040_3060_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
            ],
        ),
        # Amiga 4000 range — Workbench 3.1 models (A4000/030, A4000/040, A4000T)
        "a4000_030_wb31.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_4040_install.adf",
                "gvp_4060_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
                "powerup_utilities_support.adf",
            ],
        ),
        "a4000_040_wb31.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_4040_install.adf",
                "gvp_4060_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
                "powerup_utilities_support.adf",
            ],
        ),
        "a4000t_wb31.hdf": (
            raw_wb31,
            boot_20_31,
            [
                "commodore_a2091_install.adf",
                "commodore_a4091_install.adf",
                "commodore_a3640_install.adf",
                "gvp_4040_install.adf",
                "gvp_4060_install.adf",
                "apollo_3040_3060_install.adf",
                "blizzard_4030_install.adf",
                "cyberstorm_mk1_install.adf",
                "cyberstorm_mk2_install.adf",
                "cyberstorm_mk3_install.adf",
                "cyberstorm_ppc_install.adf",
                "cybervision_ppc_install.adf",
                "powerup_utilities_support.adf",
            ],
        ),
    }

    built = {}
    for fname, (base_bytes, bblk, drv_adfs) in sorted(specs.items()):
        key = (id(base_bytes), id(bblk), tuple(drv_adfs))
        if key not in built:
            built[key] = clone_and_customize_40mb(base_bytes, bblk, drv_adfs)
        img_bytes = built[key]
        for target_dir in [DISKS_DIR, BACKUPS_DIR, REL_DISKS_DIR, REL_BACKUPS_DIR]:
            out_path = os.path.join(target_dir, fname)
            with open(out_path, "wb") as f:
                f.write(img_bytes)
        free_blks = verify_40mb_hdf(os.path.join(DISKS_DIR, fname))
        print(f"Built & verified {fname}: 40.00 MB ({free_blks * 512 / (1024*1024):.2f} MB free)")

    # Write 40 MB aros-wb.hdf as well
    for target_dir in [DISKS_DIR, BACKUPS_DIR, REL_DISKS_DIR, REL_BACKUPS_DIR]:
        out_path = os.path.join(target_dir, "aros-wb.hdf")
        with open(out_path, "wb") as f:
            f.write(raw_aros_40mb)
    free_blks = verify_40mb_hdf(os.path.join(DISKS_DIR, "aros-wb.hdf"))
    print(f"Built & verified aros-wb.hdf: 40.00 MB ({free_blks * 512 / (1024*1024):.2f} MB free)")


if __name__ == "__main__":
    main()
