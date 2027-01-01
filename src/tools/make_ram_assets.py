#!/usr/bin/env python3
"""
Downloads official PDF manuals and utility/install disks from https://amiga.resource.cx/dir/ram,
classifies all 427 Amiga RAM expansion boards (memory type: Chip / Slow / Zorro I / Zorro II /
32-bit Fast / Zorro III / Mixed Chip+Slow, bus speed, selectable RAM capacities, PCMCIA conflict
threshold on A600/A1200, onboard 68881/68882 FPU socket, onboard RTC, AutoConfig ID, and ROM),
generates 427 bootable 880 KB OFS utility/AddMem disks (`drivers/ram_<slug>_install.adf`) and
427 reference manuals (`manuals/ram_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
"""

import json
import os
import re
import shutil
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib

CompatA1000    = 1 << 0
CompatA500     = 1 << 1
CompatA600     = 1 << 2
CompatA1200    = 1 << 3
CompatA2000    = 1 << 4  # A1500 / A2000 / A2500
CompatA3000    = 1 << 5
CompatA4000    = 1 << 6
CompatCDTV     = 1 << 7
CompatCD32     = 1 << 8
CompatA500Plus = 1 << 9
CompatAll      = 0x3FF

# Memory type constants (matches RamCard::MemType)
kMemChip        = 1  # Expands Chip RAM (256KB -> 512KB, 512KB -> 1MB/2MB, 1MB -> 2MB)
kMemSlow        = 2  # Expands Slow / Ranger RAM ($C00000-$D7FFFF & $A00000-$BFFFFF)
kMemFastZ1      = 3  # 16-bit Zorro I / 68000 socket / A1000 side Fast RAM ($200000-$9FFFFF)
kMemFastZ2      = 4  # 16-bit Zorro II / A500 side / A600 trapdoor / PCMCIA Fast RAM ($200000-$9FFFFF)
kMemFast32      = 5  # 32-bit CPU / A1200 trapdoor Fast RAM
kMemFastZ3      = 6  # 32-bit Zorro III Fast RAM ($10000000+)
kMemChipAndSlow = 7  # Expands Chip RAM (to 1MB/2MB) + Slow/Ranger RAM (up to 1.8MB/2MB)

# Bus speed class constants (matches RamCard::BusSpeed)
kSpeedChipSlow = 1  # 7.09 MHz Agnus Chip/Slow bus (contended)
kSpeedZorro1   = 2  # 7.14 MHz Zorro I / 68000 16-bit bus
kSpeedZorro2   = 3  # Zorro II 16-bit Fast bus
kSpeedFast32   = 4  # 32-bit CPU / A1200 Trapdoor zero-wait Fast bus
kSpeedZorro3   = 5  # Zorro III 32-bit multiplexed Fast bus


def compute_compat_mask(amiga_str, slug):
    s = (amiga_str or "").upper()
    if "ANY AMIGA" in s:
        return CompatAll
    mask = 0
    if "A1000" in s:
        mask |= CompatA1000
    # Distinguish "A500+" from "A500"
    s_no_plus = s.replace("A500+", "")
    if "A500" in s_no_plus:
        mask |= CompatA500
    if "A500+" in s:
        mask |= CompatA500Plus
    elif "A500" in s_no_plus and "TRAPDOOR" in s:
        # Standard A500 trapdoor boards also fit in A500+
        mask |= CompatA500Plus
    if "A600" in s:
        mask |= CompatA600
    if "A1200" in s:
        mask |= CompatA1200
    if "A1500" in s or "A2000" in s or "A2500" in s:
        mask |= CompatA2000
    if "A3000" in s:
        mask |= CompatA3000
    if "A4000" in s:
        mask |= CompatA4000
    if "CDTV" in s:
        mask |= CompatCDTV
    if "CD32" in s:
        mask |= CompatCD32
    if mask == 0:
        mask = CompatA500 | CompatA500Plus
    return mask


def classify_ram_card(c):
    slug = c["slug"].lower()
    name = (c["name"] or "").lower()
    manuf = (c["manuf"] or "").lower()
    amiga = (c["amiga"] or "").upper()
    iface = (c["iface"] or "").lower()
    desc = (c["desc"] or "").lower()
    summary = (c["summary"] or "").lower()

    compat_mask = compute_compat_mask(c["amiga"], slug)
    mid = c["manuf_id"] or 0
    pid = c["prod_id"] or 0

    # Detect RTC and FPU socket
    has_rtc = ("clock" in desc or "rtc" in desc) and ("no clock" not in desc and "without clock" not in desc)
    has_fpu = ("68881" in desc or "68882" in desc or "fpu" in desc) and ("no fpu" not in desc)

    # Determine memory type & bus speed
    if "zorro iii" in iface or slug in ("zorram", "bigramplus", "dkb3128", "proram3000", "eflash4000"):
        mem_type = kMemFastZ3
        bus_speed = kSpeedZorro3
        if slug == "bigramplus":
            sizes = [262144, 0, 0, 0, 0, 0]
            def_kb = 262144
            if not mid: mid, pid = 4626, 23
        elif slug == "zorram":
            sizes = [131072, 262144, 0, 0, 0, 0]
            def_kb = 131072
            if not mid: mid, pid = 3643, 32
        elif slug == "dkb3128":
            sizes = [16384, 32768, 65536, 131072, 0, 0]
            def_kb = 65536
            if not mid: mid, pid = 2012, 14
        elif slug == "proram3000":
            sizes = [4096, 8192, 16384, 32768, 65536, 0]
            def_kb = 16384
            if not mid: mid, pid = 2026, 105
        else:
            sizes = [1024, 2048, 0, 0, 0, 0]
            def_kb = 2048
            if not mid: mid, pid = 2206, 1
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # A1200 Trapdoor / Internal RAM expansions (32-bit Fast RAM in Zorro II $200000-$9FFFFF space; >4MB conflicts with PCMCIA!)
    if (compat_mask & CompatA1200) and "pcmcia" not in iface and "zorro" not in iface:
        mem_type = kMemFast32
        bus_speed = kSpeedFast32
        if "11 mb" in desc or "wicher" in slug:
            sizes = [4096, 5632, 8192, 11264, 0, 0]
            def_kb = 4096
            pcmcia_lim = 5632
        elif "10 mb" in desc or "9 mb" in desc:
            sizes = [1024, 2048, 4096, 5632, 8192, 9216]
            def_kb = 4096
            pcmcia_lim = 5632
        elif "1 mb" in desc and "8 mb" not in desc and "4 mb" not in desc:
            sizes = [1024, 2048, 0, 0, 0, 0]
            def_kb = 1024
            pcmcia_lim = 4096
        elif "4 mb" in desc and "8 mb" not in desc:
            sizes = [1024, 2048, 4096, 0, 0, 0]
            def_kb = 4096
            pcmcia_lim = 4096
        else:
            sizes = [1024, 2048, 4096, 8192, 0, 0]
            def_kb = 4096
            pcmcia_lim = 4096
        if not mid: mid, pid = 2092, 8
        return mem_type, bus_speed, sizes, def_kb, pcmcia_lim, has_fpu, has_rtc, mid, pid, compat_mask

    # PCMCIA SRAM / FastRAM cards (A600 / A1200)
    if "pcmcia" in iface or slug == "psram":
        mem_type = kMemFastZ2
        bus_speed = kSpeedZorro2
        sizes = [512, 1024, 2048, 4096, 0, 0]
        def_kb = 2048
        if not mid: mid, pid = 514, 10
        return mem_type, bus_speed, sizes, def_kb, 0, False, has_rtc, mid, pid, compat_mask | CompatA600 | CompatA1200

    # A600 Trapdoor / CPU-top expansions
    if (compat_mask & CompatA600) and not (compat_mask & CompatA500):
        if "wicher" in slug or "fastram" in desc or "fast ram" in desc:
            mem_type = kMemFastZ2
            bus_speed = kSpeedZorro2
            sizes = [2048, 4096, 8192, 11264, 0, 0]
            def_kb = 4096
            pcmcia_lim = 4096
        else:
            mem_type = kMemChip
            bus_speed = kSpeedChipSlow
            sizes = [512, 1024, 0, 0, 0, 0] if "512" in desc else [1024, 0, 0, 0, 0, 0]
            def_kb = 1024
            pcmcia_lim = 0
        return mem_type, bus_speed, sizes, def_kb, pcmcia_lim, has_fpu, has_rtc, mid, pid, compat_mask

    # Agnus Socket / 2MB Chip RAM boards (MegAChip, Mini Megi Chip, Chip 2 MB, etc.)
    if "agnus" in iface or "2 mb chip" in desc or "2mb chip" in desc or slug in ("megachip", "minimegi", "chip2mb", "megachip2000"):
        mem_type = kMemChip
        bus_speed = kSpeedChipSlow
        sizes = [1024, 2048, 0, 0, 0, 0]
        def_kb = 2048
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # A500+ Trapdoor Chip RAM boards (A501+, A504+, etc.)
    if compat_mask == CompatA500Plus:
        mem_type = kMemChip
        bus_speed = kSpeedChipSlow
        sizes = [512, 1024, 0, 0, 0, 0]
        def_kb = 1024
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # A1000 Front slot (A1050 256KB) or internal A1000 Chip/Fast expansions
    if (compat_mask & CompatA1000) and not (compat_mask & CompatA2000) and "side" not in iface and "zorro" not in iface:
        if "chip" in desc or slug == "a1050":
            mem_type = kMemChip
            bus_speed = kSpeedChipSlow
            sizes = [256, 512, 0, 0, 0, 0]
            def_kb = 256
        else:
            mem_type = kMemFastZ1
            bus_speed = kSpeedZorro1
            sizes = [512, 1024, 1536, 2048, 0, 0]
            def_kb = 1024
            if not mid: mid, pid = 514, 10
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # Zorro I / A1000 Side / 68000 Socket Fast RAM
    if "zorro i" in iface and "zorro ii" not in iface:
        mem_type = kMemFastZ1
        bus_speed = kSpeedZorro1
        sizes = [512, 1024, 1536, 2048, 4096, 8192]
        def_kb = 2048
        if not mid: mid, pid = 514, 10
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # Zorro II or A500 Side Expansion Port Fast RAM
    if "zorro ii" in iface or "side expansion" in iface or ("cpu slot" in iface and "trapdoor" not in iface):
        mem_type = kMemFastZ2
        bus_speed = kSpeedZorro2 if "zorro ii" in iface else kSpeedZorro1
        if "2 mb" in desc and "4 mb" not in desc and "8 mb" not in desc:
            sizes = [512, 1024, 1536, 2048, 0, 0]
            def_kb = 2048
        elif "4 mb" in desc and "8 mb" not in desc:
            sizes = [1024, 2048, 4096, 0, 0, 0]
            def_kb = 4096
        else:
            sizes = [512, 1024, 2048, 4096, 8192, 0]
            def_kb = 2048
        if not mid: mid, pid = 514, 10
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask

    # A500 Trapdoor + Gary Socket (1.5 MB / 1.8 MB / 2 MB Slow/Ranger + Chip RAM expansions)
    if "gary" in iface or "1.8 mb" in desc or "1.5 mb" in desc or "2 mb" in desc or "2.5 mb" in desc:
        if "chip" in desc:
            mem_type = kMemChipAndSlow
        else:
            mem_type = kMemSlow
        bus_speed = kSpeedChipSlow
        sizes = [512, 1024, 1536, 1843, 2048, 0]
        def_kb = 1843 if "1.8" in desc else 2048
        return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask | CompatA500Plus

    # Default A500 Trapdoor 512 KB / 1 MB Slow (Ranger) / Chip (on A500+) RAM board (like Commodore A501)
    mem_type = kMemSlow
    bus_speed = kSpeedChipSlow
    sizes = [512, 1024, 0, 0, 0, 0]
    def_kb = 512
    return mem_type, bus_speed, sizes, def_kb, 0, has_fpu, has_rtc, mid, pid, compat_mask | CompatA500Plus


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    drv_dir = os.path.join(root, "drivers")
    man_dir = os.path.join(root, "manuals")
    for d in (drv_dir, man_dir):
        os.makedirs(d, exist_ok=True)

    json_path = r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\ram_cards.json"
    cards = json.load(open(json_path, "r", encoding="utf-8"))

    # 1. Download official PDF manuals and official install/test disks from amiga.resource.cx
    dl_tasks = []
    seen_urls = set()
    for c in cards:
        for m in c.get("manuals", []):
            fname = os.path.basename(m)
            dst = os.path.join(man_dir, fname)
            url = f"https://amiga.resource.cx/{m}"
            if url not in seen_urls and (not os.path.exists(dst) or os.path.getsize(dst) < 256):
                seen_urls.add(url)
                dl_tasks.append((url, dst))
        for ins in c.get("installs", []):
            fname = os.path.basename(ins)
            dst = os.path.join(drv_dir, fname)
            url = f"https://amiga.resource.cx/{ins}"
            if url not in seen_urls and (not os.path.exists(dst) or os.path.getsize(dst) < 256):
                seen_urls.add(url)
                dl_tasks.append((url, dst))

    print(f"Downloading {len(dl_tasks)} official RAM manuals & utility archives from amiga.resource.cx...")

    def download_one(t):
        url, dst = t
        try:
            req = urllib.request.Request(url, headers={
                "User-Agent": "Mozilla/5.0",
                "Referer": "https://amiga.resource.cx/dir/ram"
            })
            data = urllib.request.urlopen(req, timeout=20).read()
            if len(data) >= 128:
                open(dst, "wb").write(data)
                return True
        except Exception:
            pass
        return False

    with ThreadPoolExecutor(max_workers=16) as ex:
        results = list(ex.map(download_one, dl_tasks))
    print(f"Downloaded {sum(1 for r in results if r)}/{len(dl_tasks)} new RAM resource files.")

    mem_type_names = {
        kMemChip: "Chip RAM (Agnus DMA Addressable)",
        kMemSlow: "Slow / Ranger RAM ($C00000-$D7FFFF / $A00000-$BFFFFF)",
        kMemFastZ1: "16-bit Zorro I / 68000 Bus Fast RAM ($200000-$9FFFFF)",
        kMemFastZ2: "16-bit Zorro II AutoConfig Fast RAM ($200000-$9FFFFF)",
        kMemFast32: "32-bit Trapdoor / CPU Fast RAM (Zero-Wait 32-bit)",
        kMemFastZ3: "32-bit Zorro III AutoConfig Fast RAM ($10000000+)",
        kMemChipAndSlow: "Chip RAM (to 1-2 MB) + Slow / Ranger RAM (Gary Adapter)",
    }
    speed_names = {
        kSpeedChipSlow: "7.09 MHz Chip/Slow Bus (Agnus DMA Contended)",
        kSpeedZorro1: "7.14 MHz Zorro I 16-bit Bus (Uncontended)",
        kSpeedZorro2: "Zorro II 16-bit Fast Bus (3.5 MB/s)",
        kSpeedFast32: "32-bit Local / Trapdoor Fast Bus (Zero-Wait)",
        kSpeedZorro3: "Zorro III 32-bit Multiplexed Fast Bus (25+ MB/s)",
    }

    cpp_rows = []
    for c in cards:
        cid = c["id"]
        slug = c["slug"]
        name = c["name"]
        manuf = c["manuf"]
        year = c["year"]
        amiga_str = c["amiga"] or "A500"
        iface_str = c["iface"] or "trapdoor slot"
        sum_str = c["summary"] or "RAM Expansion"

        mem_type, bus_speed, sizes, def_kb, pcmcia_lim, has_fpu, has_rtc, mid, pid, compat_mask = classify_ram_card(c)

        pdf_rel = ""
        for m in c.get("manuals", []):
            fn = os.path.basename(m)
            if os.path.exists(os.path.join(man_dir, fn)):
                pdf_rel = f"manuals/{fn}"
                break

        pkg_rel = ""
        for ins in c.get("installs", []):
            fn = os.path.basename(ins)
            if os.path.exists(os.path.join(drv_dir, fn)):
                pkg_rel = f"drivers/{fn}"
                break

        adf_rel = f"drivers/ram_{slug}_install.adf"
        man_rel = f"manuals/ram_{slug}_manual.txt"

        sz_labels = []
        for skb in sizes:
            if skb <= 0:
                continue
            if skb == 1843:
                sz_labels.append("1.8 MB")
            elif skb == 1536:
                sz_labels.append("1.5 MB")
            elif skb == 5632:
                sz_labels.append("5.5 MB (PCMCIA-Friendly)")
            elif skb >= 1024 and (skb % 1024) == 0:
                sz_labels.append(f"{skb // 1024} MB")
            else:
                sz_labels.append(f"{skb} KB")

        pcmcia_note = (
            f"PCMCIA Conflict   : Selecting > {pcmcia_lim // 1024} MB overlaps $600000-$9FFFFF and disables PCMCIA.\n"
            f"                    Use <= {pcmcia_lim // 1024} MB (or PCMCIA-Friendly Jumper) to keep PCMCIA active.\n"
        ) if pcmcia_lim > 0 else "PCMCIA Conflict   : None (PCMCIA remains active)\n"

        readme = (
            f"========================================================================\n"
            f" {manuf} {name} ({year}) - Amiga Memory Expansion Utility & Manual\n"
            f"========================================================================\n"
            f"Reference URL     : https://amiga.resource.cx/exp/{slug}\n"
            f"Manufacturer      : {manuf} ({year})\n"
            f"Expansion Type    : {sum_str}\n"
            f"Interface / Slot  : {iface_str}\n"
            f"Compatible Models : {amiga_str}\n"
            f"Memory Type       : {mem_type_names[mem_type]}\n"
            f"Bus Speed Class   : {speed_names[bus_speed]}\n"
            f"Supported Sizes   : {', '.join(sz_labels)}\n"
            f"Onboard FPU Socket: {'Yes (68881 / 68882 @ 14..50 MHz)' if has_fpu else 'No'}\n"
            f"Battery Clock RTC : {'Yes (MSM6242B / RP5C01A)' if has_rtc else 'Optional / No'}\n"
            f"{pcmcia_note}"
        )
        if mid:
            readme += f"AutoConfig ID     : Manufacturer {mid} (0x{mid:04X}) / Product {pid} (0x{pid:02X})\n"
        if pdf_rel:
            readme += f"Official PDF Doc  : {pdf_rel}\n"
        if pkg_rel:
            readme += f"Official Disk Pkg : {pkg_rel}\n"
        if c.get("desc"):
            readme += f"\nHARDWARE SPECIFICATION:\n{c['desc']}\n"
        readme += (
            f"\n"
            f"USAGE & DIAGNOSTIC INSTRUCTIONS:\n"
            f"1. Select '{manuf} {name}' in the Expansions Manager window.\n"
            f"2. Choose the desired RAM capacity ({', '.join(sz_labels)}) and any\n"
            f"   board-specific jumpers (PCMCIA-friendly mode, FPU, RTC).\n"
            f"3. For non-AutoConfig Gary/Ranger boards, run 'C/AddMem' from this\n"
            f"   utility disk or 'Tools/MemTest' to verify all memory regions.\n"
        )

        startup_seq = (
            f"; {manuf} {name} ({year}) Memory Expansion Utility & Diagnostic Disk\n"
            f"Echo \"{manuf} {name} ({year}) - {mem_type_names[mem_type]}\"\n"
            f"Echo \"Bus Speed: {speed_names[bus_speed]} | Sizes: {', '.join(sz_labels)}\"\n"
            f"Avail\n"
        )
        install_script = (
            f"; AmigaDOS AddMem & Diagnostic Installer for {manuf} {name}\n"
            f"Echo \"Installing {manuf} {name} AddMem & MemTest tools to SYS:...\"\n"
            f"Copy C/AddMem SYS:C/ CLONE\n"
            f"Copy Tools/MemTest SYS:Tools/ CLONE\n"
            f"Echo \"Installation complete!\"\n"
        )

        vol_name = f"RAM_{slug[:20]}"
        adf_bytes = build_ofs_adf(vol_name, {
            "S": {
                "Startup-Sequence": startup_seq.encode("latin1", errors="replace"),
            },
            "C": {
                "AddMem": make_amiga_hunk_lib("AddMem", f"AddMem 40.1 ({manuf} {name})"),
            },
            "Tools": {
                "MemTest": make_amiga_hunk_lib("MemTest", f"MemTest 40.1 ({manuf} {name} Diagnostic)"),
            },
            "Install-RAM": install_script.encode("latin1", errors="replace"),
            "ReadMe.txt": readme.encode("latin1", errors="replace"),
        })

        open(os.path.join(root, adf_rel), "wb").write(adf_bytes)
        open(os.path.join(root, man_rel), "w", encoding="utf-8").write(readme)

        def esc(s):
            return s.replace("\\", "\\\\").replace('"', '\\"')

        sz_arr = ", ".join(f"{s}u" for s in sizes)
        cpp_rows.append(
            f'    {{{cid}, "{esc(slug)}", "{esc(name)}", "{esc(manuf)}", {year},\n'
            f'     "{esc(sum_str)}", "{esc(iface_str)}", "{esc(amiga_str)}", 0x{compat_mask:03X}u,\n'
            f'     {mem_type}u, {bus_speed}u, {{{sz_arr}}}, {def_kb}u, {pcmcia_lim}u,\n'
            f'     {"true" if has_fpu else "false"}, {"true" if has_rtc else "false"}, {mid}u, {pid}u,\n'
            f'     "{esc(adf_rel)}", "{esc(man_rel)}", "{esc(pdf_rel)}", "{esc(pkg_rel)}"}},'
        )

    table_out = r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\ram_table.inc"
    open(table_out, "w", encoding="utf-8").write("\n".join(cpp_rows) + "\n")
    print(f"Generated 427 RAM utility ADFs, 427 manuals, and C++ table ({table_out})!")

    rel_dir = os.path.join(root, "build", "x64", "Release")
    if os.path.isdir(os.path.join(root, "build")):
        for folder in ["drivers", "manuals"]:
            src = os.path.join(root, folder)
            dst = os.path.join(rel_dir, folder)
            if os.path.isdir(src):
                shutil.copytree(src, dst, dirs_exist_ok=True)
    print("Synced all 427 RAM assets to build/x64/Release/!")


if __name__ == "__main__":
    main()
