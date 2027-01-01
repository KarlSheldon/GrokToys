#!/usr/bin/env python3
"""Install Workbench 3.1 from 6 Amiga ADF floppy images + GrokToys Ai-AAA patches
onto a bootable RDB FFS hardfile (including 100 GB sparse HDFs).

Reads OFS/FFS AmigaDOS filesystems from the supplied Workbench 3.1 ADFs,
merges them onto the target HDF's first FFS partition following the standard
Commodore Workbench 3.1 hard-drive layout, installs LIBS:68060.library,
C/WBStartup AAAScreenModes & AAAMaryAudio, and configures S:User-Startup.
"""

import argparse
import os
import struct
import sys
from pathlib import Path


def bsum(words):
    return (-sum(words)) & 0xFFFFFFFF


def amiga_hash(name: str, intl: bool = False) -> int:
    h = len(name)
    for ch in name.encode("latin-1"):
        if 97 <= ch <= 122:
            ch -= 32
        elif intl and 224 <= ch <= 254 and ch != 247:
            ch -= 32
        h = ((h * 13) + ch) & 0x7FF
    return h % 72


def amiga_upper(name: str, intl: bool = False) -> str:
    out = []
    for ch in name.encode("latin-1"):
        if 97 <= ch <= 122:
            ch -= 32
        elif intl and 224 <= ch <= 254 and ch != 247:
            ch -= 32
        out.append(chr(ch))
    return "".join(out)


def read_bstr(blk: bytes, off: int, max_len: int) -> str:
    n = min(blk[off], max_len)
    return blk[off + 1 : off + 1 + n].decode("latin-1", errors="replace")


def write_bstr(blk: bytearray, off: int, text: str, max_len: int) -> None:
    raw = text.encode("latin-1", errors="replace")[:max_len]
    blk[off] = len(raw)
    blk[off + 1 : off + 1 + len(raw)] = raw


class AdfReader:
    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        self.total_blocks = len(self.data) // 512
        dostype = struct.unpack_from(">I", self.data, 0)[0]
        self.is_ffs = (dostype & 1) != 0
        self.is_intl = (dostype & 2) != 0
        self.root_blk = self.total_blocks // 2

    def blk(self, idx: int) -> bytes:
        return self.data[idx * 512 : (idx + 1) * 512]

    def read_file_bytes(self, hdr_blk: int) -> bytes:
        b = self.blk(hdr_blk)
        w = struct.unpack(">128I", b)
        size = w[81]
        if size == 0:
            return b""
        out = bytearray()
        cur_w = w
        seen = set()
        while True:
            high_seq = min(cur_w[2], 72)
            for i in range(high_seq):
                db_idx = cur_w[77 - i]
                if db_idx == 0 or db_idx >= self.total_blocks:
                    continue
                db = self.blk(db_idx)
                if self.is_ffs:
                    out.extend(db)
                else:
                    dsize = struct.unpack_from(">I", db, 12)[0]
                    out.extend(db[24 : 24 + min(dsize, 488)])
            ext = cur_w[126]
            if ext == 0 or ext >= self.total_blocks or ext in seen:
                break
            seen.add(ext)
            cur_w = struct.unpack(">128I", self.blk(ext))
        return bytes(out[:size])

    def walk(self, dir_blk=None, prefix=""):
        if dir_blk is None:
            dir_blk = self.root_blk
        w = struct.unpack(">128I", self.blk(dir_blk))
        for bucket in range(72):
            cur = w[6 + bucket]
            seen = set()
            while cur != 0 and cur < self.total_blocks and cur not in seen:
                seen.add(cur)
                eb = self.blk(cur)
                ew = struct.unpack(">128I", eb)
                sec_type = struct.unpack(">i", eb[508:512])[0]
                name = read_bstr(eb, 432, 30)
                prot = ew[80]
                comment = read_bstr(eb, 328, 79)
                date = (ew[108], ew[109], ew[110])
                rel = f"{prefix}/{name}" if prefix else name
                if sec_type == 2:  # ST_USERDIR
                    yield ("dir", rel, b"", prot, comment, date)
                    yield from self.walk(cur, rel)
                elif sec_type == -3:  # ST_FILE
                    yield ("file", rel, self.read_file_bytes(cur), prot, comment, date)
                cur = ew[124]


class HdfFfsWriter:
    def __init__(self, path: Path):
        self.path = path
        self.fp = open(path, "r+b")
        rdb = self.read_blk(0)
        if rdb[:4] != b"RDSK":
            raise RuntimeError(f"{path} does not start with RDSK")
        pblk = struct.unpack_from(">I", rdb, 28)[0]
        part = self.read_blk(pblk)
        if part[:4] != b"PART":
            raise RuntimeError(f"{path} partition block {pblk} is not PART")
        self.heads = struct.unpack_from(">I", part, 128 + 3 * 4)[0]
        self.spt = struct.unpack_from(">I", part, 128 + 5 * 4)[0]
        self.res = struct.unpack_from(">I", part, 128 + 6 * 4)[0]
        self.low = struct.unpack_from(">I", part, 128 + 9 * 4)[0]
        self.high = struct.unpack_from(">I", part, 128 + 10 * 4)[0]
        self.dostype = struct.unpack_from(">I", part, 128 + 16 * 4)[0]
        self.is_ffs = (self.dostype & 1) != 0
        self.is_intl = (self.dostype & 2) != 0
        if not self.is_ffs:
            raise RuntimeError("Target HDF partition must be FFS (DOS\\1 or DOS\\3)")

        self.part_start = self.low * self.heads * self.spt
        self.part_blocks = (self.high - self.low + 1) * self.heads * self.spt
        self.root_rel = (self.part_blocks - 1 + self.res) // 2

        root = self.read_part_blk(self.root_rel)
        rw = struct.unpack(">128I", root)
        if rw[0] != 2 or rw[127] != 1:
            raise RuntimeError("Invalid FFS root block")

        # Load bitmap blocks from root + bm_ext chain
        self.bm_keys = []
        for i in range(25):
            if rw[79 + i] != 0:
                self.bm_keys.append(rw[79 + i])
        ext = rw[104]
        guard = 0
        while ext != 0 and ext < self.part_blocks and guard < 256:
            eb = self.read_part_blk(ext)
            ew = struct.unpack(">128I", eb)
            for i in range(127):
                if ew[i] != 0:
                    self.bm_keys.append(ew[i])
            ext = ew[127]
            guard += 1

        self.bms = [bytearray(self.read_part_blk(k)) for k in self.bm_keys]
        self.bm_dirty = [False] * len(self.bm_keys)
        self.alloc_cursor = 2
        # Cache of modified blocks for fast batching? Keep direct I/O + dir cache
        self.dir_cache = {"": self.root_rel}

    def close(self):
        self.flush_bitmaps()
        self.fp.close()

    def read_blk(self, lba: int) -> bytes:
        self.fp.seek(lba * 512)
        b = self.fp.read(512)
        if len(b) < 512:
            b = b.ljust(512, b"\x00")
        return b

    def write_blk(self, lba: int, data: bytes) -> None:
        self.fp.seek(lba * 512)
        self.fp.write(data[:512].ljust(512, b"\x00"))

    def read_part_blk(self, rel: int) -> bytes:
        return self.read_blk(self.part_start + rel)

    def write_part_blk(self, rel: int, data: bytes) -> None:
        self.write_blk(self.part_start + rel, data)

    def _set_bm_bit(self, rel: int, is_free: bool) -> None:
        if rel < 2 or rel >= self.part_blocks:
            return
        idx = rel - 2
        page = idx // 4064
        rem = idx % 4064
        lw = 1 + (rem // 32)
        bit = rem % 32
        if page >= len(self.bms):
            return
        v = struct.unpack_from(">I", self.bms[page], lw * 4)[0]
        if is_free:
            v |= 1 << bit
        else:
            v &= ~(1 << bit)
        struct.pack_into(">I", self.bms[page], lw * 4, v)
        self.bm_dirty[page] = True

    def alloc_blk(self) -> int:
        # Scan bitmap starting from alloc_cursor
        total_bits = min(self.part_blocks - 2, len(self.bms) * 4064)
        start_idx = max(0, self.alloc_cursor - 2)
        for pass_start, pass_end in ((start_idx, total_bits), (0, start_idx)):
            idx = pass_start
            while idx < pass_end:
                page = idx // 4064
                rem = idx % 4064
                lw = 1 + (rem // 32)
                bit = rem % 32
                v = struct.unpack_from(">I", self.bms[page], lw * 4)[0]
                if v == 0:
                    idx += 32 - bit
                    continue
                if v & (1 << bit):
                    rel = idx + 2
                    self._set_bm_bit(rel, False)
                    self.alloc_cursor = rel + 1
                    return rel
                idx += 1
        raise RuntimeError("FFS partition out of space")

    def flush_bitmaps(self) -> None:
        for i, dirty in enumerate(self.bm_dirty):
            if not dirty:
                continue
            w = list(struct.unpack(">128I", self.bms[i]))
            w[0] = bsum(w[1:])
            raw = struct.pack(">128I", *w)
            self.write_part_blk(self.bm_keys[i], raw)
            self.bms[i] = bytearray(raw)
            self.bm_dirty[i] = False

    def _finalize_hdr(self, buf: bytearray) -> bytes:
        w = list(struct.unpack(">128I", buf))
        w[5] = 0
        w[5] = bsum(w)
        return struct.pack(">128I", *w)

    def _find_in_dir(self, dir_rel: int, name: str):
        """Return (entry_rel, prev_rel, bucket, sec_type) or (0, 0, bucket, 0)."""
        bucket = amiga_hash(name, self.is_intl)
        target_u = amiga_upper(name, self.is_intl)
        dw = struct.unpack(">128I", self.read_part_blk(dir_rel))
        prev = 0
        cur = dw[6 + bucket]
        while cur != 0:
            eb = self.read_part_blk(cur)
            ew = struct.unpack(">128I", eb)
            ename = read_bstr(eb, 432, 30)
            if amiga_upper(ename, self.is_intl) == target_u:
                sec = struct.unpack(">i", eb[508:512])[0]
                return (cur, prev, bucket, sec)
            prev = cur
            cur = ew[124]
        return (0, 0, bucket, 0)

    def _unlink_file(self, dir_rel: int, entry_rel: int, prev_rel: int, bucket: int) -> None:
        eb = self.read_part_blk(entry_rel)
        ew = struct.unpack(">128I", eb)
        nxt = ew[124]
        # Free data blocks & ext blocks
        cur_w = ew
        cur_blk = entry_rel
        while True:
            high_seq = min(cur_w[2], 72)
            for i in range(high_seq):
                db = cur_w[77 - i]
                if db:
                    self._set_bm_bit(db, True)
            ext = cur_w[126]
            self._set_bm_bit(cur_blk, True)
            if ext == 0:
                break
            cur_blk = ext
            cur_w = struct.unpack(">128I", self.read_part_blk(ext))
        # Update parent or prev hash_chain
        if prev_rel == 0:
            pb = bytearray(self.read_part_blk(dir_rel))
            struct.pack_into(">I", pb, (6 + bucket) * 4, nxt)
            self.write_part_blk(dir_rel, self._finalize_hdr(pb))
        else:
            pb = bytearray(self.read_part_blk(prev_rel))
            struct.pack_into(">I", pb, 124 * 4, nxt)
            self.write_part_blk(prev_rel, self._finalize_hdr(pb))

    def ensure_dir(self, rel_path: str, prot: int = 0, comment: str = "", date=(6200, 0, 0)) -> int:
        norm = "/".join(p for p in rel_path.strip("/").split("/") if p)
        key_l = amiga_upper(norm, self.is_intl)
        if key_l in self.dir_cache:
            return self.dir_cache[key_l]
        parts = norm.split("/")
        parent_rel = self.root_rel
        built = []
        for part in parts:
            built.append(part)
            cur_path = "/".join(built)
            cur_key = amiga_upper(cur_path, self.is_intl)
            if cur_key in self.dir_cache:
                parent_rel = self.dir_cache[cur_key]
                continue
            found, _, bucket, sec = self._find_in_dir(parent_rel, part)
            if found != 0 and sec == 2:
                self.dir_cache[cur_key] = found
                parent_rel = found
                continue
            # Create new ST_USERDIR
            drel = self.alloc_blk()
            pb = bytearray(self.read_part_blk(parent_rel))
            old_head = struct.unpack_from(">I", pb, (6 + bucket) * 4)[0]
            struct.pack_into(">I", pb, (6 + bucket) * 4, drel)
            self.write_part_blk(parent_rel, self._finalize_hdr(pb))

            db = bytearray(512)
            struct.pack_into(">I", db, 0, 2)           # T_HEADER
            struct.pack_into(">I", db, 4, drel)        # own_key
            struct.pack_into(">I", db, 80 * 4, prot)
            write_bstr(db, 328, comment, 79)
            struct.pack_into(">III", db, 108 * 4, date[0], date[1], date[2])
            write_bstr(db, 432, part, 30)
            struct.pack_into(">I", db, 124 * 4, old_head)
            struct.pack_into(">I", db, 125 * 4, parent_rel)
            struct.pack_into(">I", db, 127 * 4, 2)     # ST_USERDIR
            self.write_part_blk(drel, self._finalize_hdr(db))
            self.dir_cache[cur_key] = drel
            parent_rel = drel
        return parent_rel

    def write_file(
        self,
        rel_path: str,
        data: bytes,
        prot: int = 0,
        comment: str = "",
        date=(6200, 0, 0),
    ) -> None:
        parts = [p for p in rel_path.strip("/").split("/") if p]
        if not parts:
            return
        fname = parts[-1][:30]
        dir_rel = self.ensure_dir("/".join(parts[:-1])) if len(parts) > 1 else self.root_rel

        found, prev, bucket, sec = self._find_in_dir(dir_rel, fname)
        if found != 0:
            if sec == -3:
                self._unlink_file(dir_rel, found, prev, bucket)
            else:
                return  # don't overwrite a directory with a file

        # Allocate data blocks
        n_data = (len(data) + 511) // 512 if data else 0
        data_blks = [self.alloc_blk() for _ in range(n_data)]
        for i, db_rel in enumerate(data_blks):
            chunk = data[i * 512 : (i + 1) * 512]
            self.write_part_blk(db_rel, chunk)

        hdr_rel = self.alloc_blk()
        # Allocate extension blocks if > 72 data blocks
        n_ext = max(0, (n_data - 72 + 71) // 72) if n_data > 72 else 0
        ext_blks = [self.alloc_blk() for _ in range(n_ext)]

        # Link header into parent directory hash bucket
        pb = bytearray(self.read_part_blk(dir_rel))
        old_head = struct.unpack_from(">I", pb, (6 + bucket) * 4)[0]
        struct.pack_into(">I", pb, (6 + bucket) * 4, hdr_rel)
        self.write_part_blk(dir_rel, self._finalize_hdr(pb))

        # Write file header block
        hb = bytearray(512)
        first_cnt = min(n_data, 72)
        struct.pack_into(">I", hb, 0, 2)                                     # T_HEADER
        struct.pack_into(">I", hb, 4, hdr_rel)                               # own_key
        struct.pack_into(">I", hb, 8, first_cnt)                             # high_seq
        struct.pack_into(">I", hb, 16, data_blks[0] if data_blks else 0)     # first_data
        for i in range(first_cnt):
            struct.pack_into(">I", hb, (77 - i) * 4, data_blks[i])
        struct.pack_into(">I", hb, 80 * 4, prot)
        struct.pack_into(">I", hb, 81 * 4, len(data))
        write_bstr(hb, 328, comment, 79)
        struct.pack_into(">III", hb, 108 * 4, date[0], date[1], date[2])
        write_bstr(hb, 432, fname, 30)
        struct.pack_into(">I", hb, 124 * 4, old_head)
        struct.pack_into(">I", hb, 125 * 4, dir_rel)
        struct.pack_into(">I", hb, 126 * 4, ext_blks[0] if ext_blks else 0)
        struct.pack_into(">I", hb, 127 * 4, 0xFFFFFFFD)                      # ST_FILE = -3
        self.write_part_blk(hdr_rel, self._finalize_hdr(hb))

        # Write extension blocks
        for ei, erel in enumerate(ext_blks):
            start = 72 + ei * 72
            chunk_blks = data_blks[start : start + 72]
            eb = bytearray(512)
            struct.pack_into(">I", eb, 0, 16)                                # T_LIST
            struct.pack_into(">I", eb, 4, erel)                              # own_key
            struct.pack_into(">I", eb, 8, len(chunk_blks))                   # high_seq
            for i, db_rel in enumerate(chunk_blks):
                struct.pack_into(">I", eb, (77 - i) * 4, db_rel)
            struct.pack_into(">I", eb, 125 * 4, hdr_rel)
            struct.pack_into(">I", eb, 126 * 4, ext_blks[ei + 1] if ei + 1 < n_ext else 0)
            struct.pack_into(">I", eb, 127 * 4, 0xFFFFFFFD)                  # ST_FILE = -3
            self.write_part_blk(erel, self._finalize_hdr(eb))


def copy_adf(writer: HdfFfsWriter, adf_path: Path, subdir: str = "", skip_root_files=()):
    reader = AdfReader(adf_path)
    skip_u = {s.upper() for s in skip_root_files}
    n_dirs = 0
    n_files = 0
    for kind, rel, payload, prot, comment, date in reader.walk():
        top = rel.split("/", 1)[0].upper()
        if top in skip_u:
            continue
        dst = f"{subdir}/{rel}" if subdir else rel
        if kind == "dir":
            writer.ensure_dir(dst, prot, comment, date)
            n_dirs += 1
        else:
            writer.write_file(dst, payload, prot, comment, date)
            n_files += 1
    print(f"  {adf_path.name}: {n_dirs} dirs, {n_files} files")
    return n_files


def main():
    ap = argparse.ArgumentParser(description="Install Workbench 3.1 + Ai-AAA patches onto an RDB FFS HDF")
    ap.add_argument("--hdf", required=True, help="Target RDB FFS hardfile (e.g. media/aaa_wb31_100gb.hdf)")
    ap.add_argument("--media-dir", default="media", help="Directory containing wb31_*.adf files")
    ap.add_argument("--patches-dir", default="build/aaa_patches", help="Directory containing AAA patch binaries")
    args = ap.parse_args()

    hdf = Path(args.hdf)
    mdir = Path(args.media_dir)
    pdir = Path(args.patches_dir)

    wb_adf = mdir / "wb31_workbench.adf"
    ex_adf = mdir / "wb31_extras.adf"
    fn_adf = mdir / "wb31_fonts.adf"
    lc_adf = mdir / "wb31_locale.adf"
    st_adf = mdir / "wb31_storage.adf"
    in_adf = mdir / "wb31_install.adf"

    for p in (hdf, wb_adf, ex_adf, fn_adf, lc_adf, st_adf, in_adf):
        if not p.exists():
            print(f"ERROR: missing {p}", file=sys.stderr)
            return 1

    writer = HdfFfsWriter(hdf)
    total = 0
    print(f"Installing Workbench 3.1 onto {hdf} (part_start={writer.part_start}, blocks={writer.part_blocks})...")

    # 1. Core Workbench 3.1 disk (root of SYS:)
    total += copy_adf(writer, wb_adf, "")
    # 2. Extras 3.1 (merge into SYS:, skip floppy Disk.info so Workbench Disk.info stays)
    total += copy_adf(writer, ex_adf, "", skip_root_files=("Disk.info",))
    # 3. Fonts (merge into SYS:Fonts/)
    total += copy_adf(writer, fn_adf, "Fonts", skip_root_files=("Disk.info",))
    # 4. Locale (merge into SYS:Locale/)
    total += copy_adf(writer, lc_adf, "Locale", skip_root_files=("Disk.info",))
    # 5. Storage 3.1 (merge into SYS:Storage/)
    total += copy_adf(writer, st_adf, "Storage", skip_root_files=("Disk.info",))
    # 6. Install 3.1 (copy HDTools & Update/Libs without clobbering Workbench S/Startup-Sequence)
    reader_in = AdfReader(in_adf)
    in_count = 0
    for kind, rel, payload, prot, comment, date in reader_in.walk():
        top = rel.split("/", 1)[0].upper()
        if top in ("HDTOOLS", "HDTOOLS.INFO", "UPDATE"):
            if kind == "dir":
                writer.ensure_dir(rel, prot, comment, date)
            else:
                writer.write_file(rel, payload, prot, comment, date)
                in_count += 1
    print(f"  {in_adf.name} (HDTools/Update): {in_count} files")
    total += in_count

    # 7. Install GrokToys Ai-AAA OS patches (68060.library, AAAScreenModes, AAAMaryAudio)
    lib60 = pdir / "68060.library"
    scr = pdir / "AAAScreenModes"
    mary = pdir / "AAAMaryAudio"
    readme = pdir / "README-PATCHES.txt"
    if lib60.exists():
        writer.write_file("Libs/68060.library", lib60.read_bytes(), prot=0)
        print(f"  installed LIBS:68060.library ({lib60.stat().st_size} bytes)")
    if scr.exists():
        raw = scr.read_bytes()
        writer.write_file("C/AAAScreenModes", raw, prot=0)
        writer.write_file("WBStartup/AAAScreenModes", raw, prot=0)
        print(f"  installed C:AAAScreenModes & WBStartup/AAAScreenModes ({len(raw)} bytes)")
    if mary.exists():
        raw = mary.read_bytes()
        writer.write_file("C/AAAMaryAudio", raw, prot=0)
        writer.write_file("WBStartup/AAAMaryAudio", raw, prot=0)
        print(f"  installed C:AAAMaryAudio & WBStartup/AAAMaryAudio ({len(raw)} bytes)")
    if readme.exists():
        writer.write_file("README-AiAAA.txt", readme.read_bytes(), prot=0)

    # 8. Configure S:User-Startup to invoke AAA ScreenModes & Mary Audio patches cleanly at boot
    user_startup = (
        b"; GrokToys Ai-AAA startup (68060-64 + AAA/Nyx Andrea/Linda/Monica/Mary)\n"
        b"If EXISTS C:AAAScreenModes\n"
        b"  C:AAAScreenModes\n"
        b"EndIf\n"
        b"If EXISTS C:AAAMaryAudio\n"
        b"  C:AAAMaryAudio\n"
        b"EndIf\n"
    )
    writer.write_file("S/User-Startup", user_startup, prot=0x40)  # +S script bit

    # Ensure standard SYS:T and SYS:Prefs/Env-Archive exist
    writer.ensure_dir("T")
    writer.ensure_dir("Prefs/Env-Archive")

    writer.close()
    print(f"Done! Installed {total} Workbench 3.1 files + Ai-AAA patches onto {hdf}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
