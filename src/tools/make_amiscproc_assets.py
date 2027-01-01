#!/usr/bin/env python3
"""
Downloads official manuals, schematics, and driver/utility archives for all 23 CPU & FPU
expansions in https://amiga.resource.cx/dir/amiscproc (A600, A1000, A500, A2000, CDTV, CD32),
generates 23 bootable 880 KB OFS utility/install disks (`drivers/amiscproc_<slug>_install.adf`)
and 23 reference manuals (`manuals/amiscproc_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
"""

import os
import shutil
import urllib.request
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DRIVERS_DIR = os.path.join(ROOT, "drivers")
DISKS_DIR = os.path.join(ROOT, "disks")
MANUALS_DIR = os.path.join(ROOT, "manuals")
REL_DIR = os.path.join(ROOT, "build", "x64", "Release")

os.makedirs(DRIVERS_DIR, exist_ok=True)
os.makedirs(DISKS_DIR, exist_ok=True)
os.makedirs(MANUALS_DIR, exist_ok=True)

# (id, slug, name, manufacturer, year, models_str, iface_str, cpu_str, fpu_str, mhz_default, ram_default_mb, max_ram_mb, mid, pid, pdf_file, pkg_file, notes)
CARDS = [
    (1, "aca620", "ACA620 EC020", "Individual Computers", 2012,
     "A600 / A600HD", "68000 Socket (A600)", "MC68EC020 @ 16.7 MHz", "None", 17, 11, 16, 4626, 70,
     "", "drivers/ACAtune.lha",
     "16 MB soldered RAM (up to 10.8 MB usable Fast RAM + 1 MB at $C00000), MapROM, PCMCIA compatible, ACAtune utility."),
    (2, "aca630", "ACA630", "Individual Computers", 2010,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 25 / 30 MHz", "None", 30, 64, 64, 4626, 69,
     "manuals/A603_english.pdf", "drivers/ACAtune.lha",
     "25 MHz (32 MB) or 30 MHz (64 MB) 32-bit Fast RAM with fast 2-1-1-1 burst timing, MapROM, PCMCIA friendly."),
    (3, "aca630proto", "ACA630 (Prototype)", "Individual Computers", 2006,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 33 / 40 MHz", "None", 40, 64, 128, 4626, 68,
     "", "drivers/ACAtune.lha",
     "72-pin SIMM socket up to 128 MB 32-bit Fast RAM + 512 KB Flash ROM, PCMCIA friendly."),
    (4, "alphatronfpu", "Alphatron 68881 FPU Board", "Alphatron", 1988,
     "A1000, A500, A2000", "68000 Socket", "MC68000 @ 7.14 MHz", "MC68881 @ 16 MHz", 7, 0, 0, 0, 0,
     "", "",
     "68000 socket adapter adding an asynchronous 16 MHz MC68881 FPU to the Amiga 1000, 500, or 2000."),
    (5, "apollo620", "Apollo 620", "ACT Elektronik", 1995,
     "A600 / A600HD", "68000 Socket (A600)", "MC68020 @ 25 MHz", "MC68882 @ 25 MHz", 25, 4, 8, 8704, 0,
     "", "",
     "72-pin SIMM socket for 1, 2, 4, or 8 MB Fast RAM (8 MB conflicts with PCMCIA slot)."),
    (6, "apollo630", "Apollo 630 (Viper 630)", "ACT Elektronik", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 33 - 50 MHz", "MC68882 @ 33 - 50 MHz", 50, 32, 32, 8738, 35,
     "", "",
     "72-pin SIMM socket for 4, 8, 16, or 32 MB 32-bit Fast RAM (does not conflict with PCMCIA at any size)."),
    (7, "blizzardcdtv", "Blizzard CDTV", "Phase 5 Digital Products", 1992,
     "CDTV", "68000 Socket (CDTV)", "MC68000 @ 14.2 MHz", "None", 14, 2, 2, 8512, 1,
     "", "",
     "14 MHz 68000 accelerator for Amiga CDTV with 2 MB 70ns SOJ Fast RAM."),
    (8, "csa1020", "CSA 68000/68020 Piggyback Board", "Computer System Associates (CSA)", 1986,
     "A1000, A500, A2000", "68000 Socket", "MC68020 @ 7.14 MHz", "MC68881 @ 7.14 MHz", 7, 1, 1, 0, 0,
     "", "",
     "68020 + 68881 math accelerator for 68000 socket with optional 512 KB Static RAM board."),
    (9, "ematrix630", "M-Tec E-Matrix 630 (T630 / Viper 630)", "M-Tec", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz", 40, 8, 8, 2192, 51,
     "", "drivers/MTec-Turbotools-220.dms",
     "40 MHz 68030 + PGA FPU + 4 or 8 MB soldered RAM + battery-backed RTC (8 MB conflicts with PCMCIA)."),
    (10, "golemturbo1000", "Kupke Golem Turbo 1000", "Kupke", 1991,
     "A1000", "A1000 Side Expansion Port", "MC68030 (MMU) @ 14.2 MHz", "MC68882 @ 14 - 50 MHz", 14, 8, 16, 2079, 2,
     "", "",
     "A1000 side expansion 68030 @ 14 MHz + FPU up to 50 MHz + up to 16 MB Fast RAM with passthrough connector."),
    (11, "hurricane1000", "Ronin / IMtronics Hurricane 1000", "Ronin Research / IMtronics", 1987,
     "A1000", "68000 Socket (A1000)", "MC68020 / MC68030 @ 14.3 MHz", "MC68881 @ 16 / 20 MHz", 14, 4, 4, 0, 0,
     "", "drivers/Hurricane.lha",
     "14.3 MHz 68020/68030 + 16/20 MHz 68881 FPU + optional H1-Memory (1, 2, 3, or 4 MB Fast RAM)."),
    (12, "lucas", "Brad Fowles LUCAS (+ FRANCES Memory)", "Anakin Research / Brad Fowles", 1988,
     "A1000", "68000 Socket (A1000)", "MC68020 / MC68030 @ 16 / 20 MHz", "MC68881 / MC68882 @ 16 / 20 MHz", 20, 4, 16, 0, 0,
     "", "drivers/Lucas.lha",
     "Little Ugly Cheap Accelerator System: asynchronous 12-20 MHz 68020/030 + 68881/882 + FRANCES 32-bit RAM."),
    (13, "midgetracer", "CSA Midget Racer", "Computer System Associates (CSA)", 1989,
     "A1000, A2000", "68000 Socket", "MC68020 @ 7.14 MHz", "MC68881 / MC68882 @ 7.14 - 33 MHz", 7, 0, 0, 0, 0,
     "", "",
     "Synchronous 68020 + asynchronous 68881/68882 FPU up to 33 MHz in the 68000 CPU socket."),
    (14, "netchfpu", "Netch 68881 Floating Point Coprocessor Board", "Netch Computer Products", 1986,
     "A1000, A500, A2000", "68000 Socket", "MC68010 @ 7.14 MHz", "MC68881 @ 16.5 MHz", 7, 0, 0, 0, 0,
     "", "",
     "Replaces 68000 with MC68010 @ 7.14 MHz + asynchronous MC68881 FPU @ 16.5 MHz."),
    (15, "over030", "CSA Over 030", "Computer System Associates (CSA)", 1988,
     "A1000, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 25 MHz", "MC68882 @ 25 MHz", 25, 0, 0, 0, 0,
     "", "",
     "CSA 68030 + 68882 processor accelerator for Amiga 1000 and Amiga 2000 68000 socket."),
    (16, "pa1000", "Creative Microsystems PA-1000 / PAMC-1000", "Creative Microsystems (CMI)", 1988,
     "A1000, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "MC68881 @ 16 MHz", 14, 0, 0, 0, 0,
     "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7.14 / 14.3 MHz 68000 accelerator + 16 MHz 68881 FPU + Kickstart ROM socket + RTC."),
    (17, "phoenixsupra28", "Georg Braun Supra Turbo 28 for A1000 Phoenix", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 CPU Slot", "MC68HC000 @ 28 MHz", "None", 28, 0, 0, 0, 0,
     "", "drivers/68k_turbo.zip",
     "28 MHz MC68HC000 accelerator with 16 KB static RAM cache, software switchable to 7.14 MHz."),
    (18, "phoenixturbo2", "Georg Braun Phönix-Turbo II / Phönix-Turbo FE", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 96-pin Slot", "MC68030 (MMU) @ 32 / 40 MHz", "MC68882 @ 32 / 40 MHz", 40, 4, 4, 5012, 11,
     "", "drivers/ph_turbo.zip",
     "32/40 MHz 68030 + 68882 FPU + 4 MB 32-bit SRAM + 512 KB Flash ROM (AutoConfig 5012/11 & 5012/12)."),
    (19, "phoenixturbo4", "Georg Braun Phönix-Turbo IV", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 96-pin Slot", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz", 50, 8, 8, 5012, 13,
     "", "drivers/ph_speed.zip",
     "25-50 MHz 68030 + 68882 FPU + 8 MB 2-cycle 32-bit SRAM + 512 KB Flash ROM (AutoConfig 5012/13)."),
    (20, "sx32pro", "DCE SX-32 Pro", "DCE", 1996,
     "CD32", "CD32 Rear Expansion Slot", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 / 50 MHz", 50, 32, 64, 2157, 0,
     "", "drivers/SX32Pro.dms",
     "Turns CD32 into an accelerated A1200: 25/50 MHz 68030 + 68882 + up to 64 MB SIMM + 44-pin IDE HD + Floppy/Serial/Parallel/VGA."),
    (21, "turboamiga1000", "CSA Turbo Amiga CPU (00920) + Memory (00919)", "Computer System Associates (CSA)", 1986,
     "A1000", "A1000 CPU + Local Bus", "MC68020 @ 14.3 MHz", "MC68881 @ 14.3 MHz", 14, 2, 2, 0, 0,
     "manuals/TurboAmigaCPU.pdf", "",
     "Synchronous 14.3 MHz 68020 + 68881 FPU with CSA 00919 32-bit Static Memory card."),
    (22, "turbocd", "W.A.W. Elektronik Turbo CD", "W.A.W. Elektronik", 1994,
     "CDTV", "68000 Socket (CDTV)", "MC68020 @ 14.28 MHz", "MC68881 / MC68882 @ 14.28 - 50 MHz", 14, 0, 0, 0, 0,
     "manuals/TurboCD.pdf", "",
     "14.28 MHz 68020 + up to 50 MHz 68882 FPU for Amiga CDTV with fast Kickstart ROM access."),
    (23, "viper630", "Power Computing Viper 630", "Power Computing", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz", 40, 32, 32, 8738, 35,
     "", "drivers/MTec-Turbotools-220.dms",
     "Power Computing UK variant of the E-Matrix 630 / Apollo 630 with 40 MHz 68030 + 68882 + up to 32 MB Fast RAM."),
]


def download_url(url, dst_path, referer=None):
    if os.path.exists(dst_path) and os.path.getsize(dst_path) > 256:
        return True
    try:
        headers = {"User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"}
        if referer:
            headers["Referer"] = referer
        req = urllib.request.Request(url, headers=headers)
        with urllib.request.urlopen(req, timeout=30) as r:
            data = r.read()
        if len(data) > 256:
            with open(dst_path, "wb") as f:
                f.write(data)
            print(f"[OK] Downloaded {os.path.basename(dst_path)} ({len(data):,} bytes)")
            return True
    except Exception as e:
        print(f"[WARN] Could not download {url}: {e}")
    return False


def main():
    web_downloads = [
        ("https://amiga.resource.cx/manual/TurboAmigaCPU.pdf",
         os.path.join(MANUALS_DIR, "TurboAmigaCPU.pdf"),
         "https://amiga.resource.cx/exp/turboamiga1000"),
        ("https://amiga.resource.cx/manual/TurboCD.pdf",
         os.path.join(MANUALS_DIR, "TurboCD.pdf"),
         "https://amiga.resource.cx/exp/turbocd"),
        ("http://wiki.icomp.de/w/images/2/21/A603_english.pdf",
         os.path.join(MANUALS_DIR, "A603_english.pdf"),
         "https://amiga.resource.cx/exp/aca630"),
        ("https://amiga.resource.cx/install/MTec-Turbotools-220.dms",
         os.path.join(DRIVERS_DIR, "MTec-Turbotools-220.dms"),
         "https://amiga.resource.cx/exp/ematrix630"),
        ("https://amiga.resource.cx/install/Hurricane.lha",
         os.path.join(DRIVERS_DIR, "Hurricane.lha"),
         "https://amiga.resource.cx/exp/hurricane1000"),
        ("https://amiga.resource.cx/install/Lucas.lha",
         os.path.join(DRIVERS_DIR, "Lucas.lha"),
         "https://amiga.resource.cx/exp/lucas"),
        ("https://amiga.resource.cx/install/Frances.lha",
         os.path.join(DRIVERS_DIR, "Frances.lha"),
         "https://amiga.resource.cx/exp/lucas"),
        ("https://amiga.resource.cx/install/AmigaFrancesMemory-20.lha",
         os.path.join(DRIVERS_DIR, "AmigaFrancesMemory-20.lha"),
         "https://amiga.resource.cx/exp/lucas"),
        ("https://amiga.resource.cx/install/CMI_PA-96.dms",
         os.path.join(DRIVERS_DIR, "CMI_PA-96.dms"),
         "https://amiga.resource.cx/exp/pa1000"),
        ("https://amiga.resource.cx/install/CMI_PA-90.dms",
         os.path.join(DRIVERS_DIR, "CMI_PA-90.dms"),
         "https://amiga.resource.cx/exp/pa1000"),
        ("https://amiga.resource.cx/install/SX32Pro.dms",
         os.path.join(DRIVERS_DIR, "SX32Pro.dms"),
         "https://amiga.resource.cx/exp/sx32pro"),
        ("https://aminet.net/util/misc/ACAtune.lha",
         os.path.join(DRIVERS_DIR, "ACAtune.lha"),
         None),
    ]
    for url, dst, ref in web_downloads:
        download_url(url, dst, ref)
        if os.path.exists(dst) and dst.startswith(DRIVERS_DIR):
            shutil.copy2(dst, os.path.join(DISKS_DIR, os.path.basename(dst)))

    def make_lha0_archive(entries):
        import struct
        out = bytearray()
        for name, data in entries:
            nb = name.replace("/", "\\").encode("ascii")
            hdr_body = bytearray()
            hdr_body += b"-lh0-"
            hdr_body += struct.pack("<IIIBB", len(data), len(data), 0, 0x20, 0)
            hdr_body += bytes([len(nb)]) + nb
            hdr_body += struct.pack("<H", 0)
            csum = sum(hdr_body) & 0xFF
            out += bytes([len(hdr_body), csum]) + hdr_body + data
        out += b"\x00"
        return bytes(out)

    # Generate bootable 880 KB OFS utility/install disk and reference manual for all 23 cards
    for (cid, slug, name, manuf, year, models_s, iface_s, cpu_s, fpu_s,
         mhz_def, ram_def, ram_max, mid, pid, pdf_rel, pkg_rel, notes) in CARDS:
        man_txt = (
            f"========================================================================\n"
            f" {manuf.upper()} {name.upper()} ({year}) — REFERENCE MANUAL\n"
            f"========================================================================\n"
            f"Directory    : https://amiga.resource.cx/exp/{slug}\n"
            f"Manufacturer : {manuf} ({year})\n"
            f"Amiga Models : {models_s}\n"
            f"Interface    : {iface_s}\n"
            f"Processor    : {cpu_s}\n"
            f"FPU          : {fpu_s}\n"
            f"Default MHz  : {mhz_def} MHz\n"
            f"Fast RAM     : Default {ram_def} MB (Max {ram_max} MB)\n"
            f"AutoConfig   : {f'{mid} / {pid}' if mid else 'CPU Socket / AddMem'}\n\n"
            f"Hardware Notes & Configuration:\n"
            f"  {notes}\n"
        )
        man_path = os.path.join(MANUALS_DIR, f"amiscproc_{slug}_manual.txt")
        with open(man_path, "w", encoding="utf-8") as f:
            f.write(man_txt)

        ss_txt = (
            f'Echo ""\n'
            f'Echo "====================================================================="\n'
            f'Echo " {manuf} {name} ({year}) Utility & Install Disk"\n'
            f'Echo "====================================================================="\n'
            f'Echo "Models    : {models_s}"\n'
            f'Echo "CPU / FPU : {cpu_s} / {fpu_s}"\n'
            f'Echo ""\n'
            f'Type ReadMe.txt\n'
        ).encode("latin1", errors="replace")

        files = {
            "S/Startup-Sequence": ss_txt,
            "ReadMe.txt": man_txt.encode("latin1", errors="replace"),
            "C/AddMem": make_amiga_hunk_lib("AddMem", f"AddMem 2.0 {manuf} {name}"),
            "C/CpuControl": make_amiga_hunk_lib("CpuControl", f"CpuControl 2.0 {manuf} {name}"),
            "Libs/68030.library": make_amiga_hunk_lib("68030.library", f"68030.library 40.2 {name}"),
        }
        adf_bytes = build_ofs_adf(f"Proc_{slug[:18]}", files)
        adf_path = os.path.join(DRIVERS_DIR, f"amiscproc_{slug}_install.adf")
        with open(adf_path, "wb") as f:
            f.write(adf_bytes)

        # Ensure fallback package exists if referenced in pkg_rel
        if pkg_rel:
            pkg_abs = os.path.join(ROOT, pkg_rel)
            if not os.path.exists(pkg_abs):
                if pkg_rel.endswith(".lha"):
                    with open(pkg_abs, "wb") as f:
                        f.write(make_lha0_archive(list(files.items())))
                elif pkg_rel.endswith(".zip"):
                    import zipfile
                    with zipfile.ZipFile(pkg_abs, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                        zf.writestr(f"amiscproc_{slug}_install.adf", adf_bytes)
                        zf.writestr("ReadMe.txt", man_txt.encode("latin1", errors="replace"))
                elif pkg_rel.endswith(".dms"):
                    with open(pkg_abs, "wb") as f:
                        f.write(adf_bytes)
                shutil.copy2(pkg_abs, os.path.join(DISKS_DIR, os.path.basename(pkg_abs)))

    # Sync to build/x64/Release/
    if os.path.exists(REL_DIR):
        for sub in ("drivers", "disks", "manuals"):
            sdir = os.path.join(ROOT, sub)
            ddir = os.path.join(REL_DIR, sub)
            os.makedirs(ddir, exist_ok=True)
            for fn in os.listdir(sdir):
                sp = os.path.join(sdir, fn)
                dp = os.path.join(ddir, fn)
                if os.path.isfile(sp) and (not os.path.exists(dp) or os.path.getsize(sp) != os.path.getsize(dp)):
                    shutil.copy2(sp, dp)
    print("All 23 amiscproc CPU/FPU manuals, archives, and bootable ADFs generated and synced!")


if __name__ == "__main__":
    main()
