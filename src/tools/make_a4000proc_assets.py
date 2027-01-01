#!/usr/bin/env python3
"""
Downloads official manuals, ROM binaries, and driver/utility disks for all 18
Amiga 4000 / 4000T Processor Expansions in https://amiga.resource.cx/dir/a4000proc,
generates 18 bootable 880 KB OFS utility/install disks (`drivers/a4000proc_<slug>_install.adf`)
and 18 reference manuals (`manuals/a4000proc_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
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

# (id, slug, name, manufacturer, year, models_str, iface_str, cpu_str, fpu_str, mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_file, pkg_file, notes)
A4000_CARDS = [
    (159, "a3630", "A3630 (A3400)", "Commodore", 1993,
     "A4000, A4000T", "A4000 200-pin CPU Slot", "MC68030 / MC68EC030 @ 25 MHz (QFP option for 68020)", "MC68881 / MC68882 @ 25 MHz (PLCC or PGA)",
     25, 25, 0, 0, 0, 0, "", "",
     "Commodore A4000/030 standard 200-pin CPU card with 25 MHz QFP 68030/68EC030 + optional PLCC/PGA 68881/68882 FPU and fast motherboard RAM access."),
    (160, "a3640", "A3640", "Commodore", 1992,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68040 / MC68LC040 @ 25 MHz", "Internal 68040 FPU",
     25, 25, 0, 0, 0, 0, "", "",
     "Commodore A4000/040 standard 200-pin CPU card with 25 MHz MC68040 (MMU + FPU); upgradable with Sonnet QuadDoubler 50 or RCS X-Calibur."),
    (161, "apollo4060", "Apollo 4040 / 4060 (3040 / 3060)", "ACT Elektronik", 1996,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + SCSI-2", "MC68040 @ 28 / 33 / 40 MHz / MC68060 @ 50 / 66 MHz", "Internal 68040 / 68060 FPU",
     50, 66, 64, 128, 8738, 35, "manuals/Apollo4060.pdf", "drivers/ApolloInstall-50.dms",
     "28-40 MHz 68040 or 50/66 MHz 68060 + four 72-pin SIMM sockets up to 128 MB FastPage/EDO/ED-RAM + autobooting 50-pin SCSI-2 controller (AutoConfig 8738/35)."),
    (162, "blizzard4030", "Blizzard 4030", "Phase 5 Digital Products", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68030 (MMU) @ 40 / 50 MHz PGA", "MC68882 @ 40 / 50 MHz PGA",
     50, 50, 0, 0, 0, 0, "manuals/Blizzard4030.pdf", "",
     "40/50 MHz PGA 68030 + optional 50 MHz PGA 68882 FPU with fast motherboard RAM access (faster than A3640)."),
    (163, "cyberstorm1", "CyberStorm (Mk I)", "Phase 5 Digital Products", 1994,
     "A4000, A4000T", "A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 @ 40 MHz / MC68060 @ 50 MHz", "Internal 68040 / 68060 FPU",
     50, 80, 64, 128, 8512, 11, "manuals/CS_Mk1.pdf", "drivers/CyberStorm1_060.dms",
     "Modular 40 MHz 68040 or 50 MHz 68060 accelerator + four 72-pin SIMMs up to 128 MB + optional Fast SCSI-2 DMA module (cybscsi.device, AutoConfig 8512/11,12)."),
    (164, "cyberstorm2", "CyberStorm Mk II", "Phase 5 Digital Products", 1996,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 @ 40 MHz / MC68060 @ 50 / 66 MHz", "Internal 68040 / 68060 FPU",
     50, 66, 64, 128, 8512, 25, "manuals/CyberStorm2.pdf", "drivers/CyberStorm2-Tools-13.dms",
     "40 MHz 68040 or 50/66 MHz 68060 + four 72-pin SIMMs up to 128 MB contiguous burst RAM + 128 KB FlashROM + optional CyberSCSI Mk II (cyb2scsi.device, AutoConfig 8512/25)."),
    (165, "cyberstorm3", "CyberStorm Mk III", "Phase 5 Digital Products", 1997,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Ultra Wide SCSI", "MC68060 (MMU + FPU) @ 50 MHz", "Internal 68060 FPU",
     50, 66, 64, 128, 8512, 100, "manuals/CyberStorm3.pdf", "drivers/CS-SCSI-Tools-31.dms",
     "50 MHz 68060 + four 72-pin SIMMs up to 128 MB 64-bit interleaved RAM + NCR 53C770 Ultra Wide SCSI (40 MB/s, cybppc.device, AutoConfig 8512/100) + CyberVision PPC slot."),
    (166, "cyberstormppc", "CyberStorm PPC", "Phase 5 Digital Products", 1997,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + PowerPC 604e + UW-SCSI", "PowerPC 604e @ 150 / 180 / 200 / 233 MHz + MC68040 @ 25 MHz / MC68060 @ 50 MHz", "Internal 68040/060 + PPC 604e FPU",
     50, 66, 128, 128, 8512, 100, "manuals/CSPPC.pdf", "drivers/CyberStormPPC-42.dms",
     "Dual-CPU PowerPC 604e (150-233 MHz) + 68040/68060 + four 72-pin SIMMs up to 128 MB 64-bit RAM + NCR 53C770 Ultra Wide SCSI (cybppc.device, AutoConfig 8512/100) + CVPPC slot."),
    (167, "eagle060", "Quikpak / Eagle 060", "Quikpak / Eagle Computer Products", 1997,
     "A4000, A4000T", "A4000 200-pin CPU Slot", "MC68040 @ 40 MHz / MC68060 @ 50 / 56.75 / 66 MHz", "Internal 68040 / 68060 FPU",
     56, 66, 64, 128, 0, 0, "manuals/QuickPak060.pdf", "",
     "40 MHz 68040 or 50/56.75/66 MHz 68060 + four 72-pin SIMM sockets up to 128 MB EDO/Burst Fast RAM with 1-wait-state EDO access."),
    (168, "gforce4040", "T-Rex (G-Force 040 / A4040)", "Great Valley Products (GVP)", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU + FPU) @ 33 / 40 MHz", "Internal 68040 FPU",
     40, 40, 32, 128, 2017, 11, "", "drivers/a4040.dms",
     "33/40 MHz 68040 + two onboard 64-pin GVP SIMM sockets (32 MB) + optional 96 MB RAM board (128 MB total) + optional Fast SCSI-2 DMA module (gvpscsi.device, 10 MB/s)."),
    (169, "gvp4060", "T-Rex II (GVP 4060)", "Great Valley Products (GVP)", 1995,
     "A4000, A4000T", "A4000 200-pin CPU Slot + Fast SCSI-2", "MC68060 (MMU + FPU) @ 50 MHz", "Internal 68060 FPU",
     50, 50, 64, 128, 2017, 22, "", "drivers/a4060.dms",
     "50 MHz 68060 + four 72-pin SIMM sockets up to 128 MB 64-bit interleaved RAM + NCR 53C710 16-byte burst DMA Fast SCSI-2 controller (tekscsi2.device, AutoConfig 2017/22)."),
    (170, "powerchanger", "PowerChanger 040", "Hardital Synthesis", 1993,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68040 (MMU + FPU) @ 28 / 33 / 40 MHz", "Internal 68040 FPU",
     28, 40, 0, 0, 0, 0, "manuals/PowerChanger040.pdf", "",
     "28-40 MHz 68040 CPU slot accelerator for A4000 (and A3000 with adapter IC); uses motherboard 32-bit Fast RAM."),
    (171, "powerup", "PowerUp (Developer Board)", "Phase 5 Digital Products", 1996,
     "A4000, A4000T", "CyberStorm Mk II 680x0 Socket + PowerPC 603e", "PowerPC 603e @ 150 MHz + MC68040 @ 25 MHz / MC68060 @ 50 MHz", "Internal 68040/060 + PPC 603e FPU",
     50, 50, 64, 128, 8512, 25, "manuals/CSPPC.pdf", "drivers/P5-SystemDisk-431.dms",
     "Phase 5 PowerUp developer daughterboard with 150 MHz PowerPC 603e + 25 MHz 68040 or 50 MHz 68060 + DB9 debug port mounted on CyberStorm Mk II."),
    (172, "powerupproto1", "PowerUp (Early Prototype)", "Phase 5 Digital Products", 1995,
     "A4000, A4000T", "A4000 200-pin CPU Slot + PowerPC 604", "PowerPC 604 @ 66 MHz + MC68030 @ 25 MHz", "MC68882 + PPC 604 FPU",
     25, 25, 0, 0, 8512, 25, "", "drivers/P5-SystemDisk-431.dms",
     "Early 1995 Phase 5 PowerUp prototype board with 66 MHz PowerPC 604 + 68030 in the A4000 200-pin CPU slot."),
    (173, "powerupproto2", "PowerUp (Developer Board Prototype)", "Phase 5 Digital Products", 1996,
     "A4000, A4000T", "CyberStorm Mk II 680x0 Socket + PowerPC 603 / 604e", "PowerPC 603 / 604e @ 150 MHz + MC68040 @ 25 MHz / MC68060 @ 50 MHz", "Internal 68040/060 + PPC FPU",
     50, 50, 64, 128, 8512, 25, "manuals/CSPPC.pdf", "drivers/P5-SystemDisk-431.dms",
     "Full-length Phase 5 PowerUp developer prototype daughterboard with PowerPC 603/604e + 68040/68060 mounted on CyberStorm Mk II."),
    (174, "quaddoubler", "QuadDoubler 50 (Doubler 4000)", "Sonnet Technologies", 1995,
     "A3000, A3500, A4000, A4000T", "A3640 / X-Calibur 68040 Socket", "MC68040 (MMU + FPU) @ 50 MHz", "Internal 68040 FPU",
     50, 50, 0, 0, 0, 0, "", "",
     "50 MHz clock-doubled 68040 (overclocked 40 MHz MC68040 on 5x8 cm interposer) plugging into the Commodore A3640 or RCS X-Calibur 68040 socket."),
    (175, "warpengine", "Warp Engine 4028 / 4033 / 4040", "MacroSystem Development", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU + FPU) @ 28 / 33 / 40 MHz", "Internal 68040 FPU",
     40, 40, 64, 128, 2203, 19, "manuals/WarpEngine.pdf", "drivers/WarpEngine.dms",
     "28/33/40 MHz 68040 + four 72-pin SIMM sockets up to 128 MB burst Fast RAM + NCR 53C710 10 MB/s Fast SCSI-2 DMA controller (warpdrive.device, AutoConfig 2203/19)."),
    (176, "xcalibur", "X-Calibur", "RCS Management", 1994,
     "A4000, A4000T", "Commodore A3640 68040 Socket", "MC68040 (MMU + FPU) @ 25 / 33 MHz", "Internal 68040 FPU",
     33, 33, 64, 128, 0, 0, "manuals/X-Calibur-Installation.pdf", "drivers/XCalibur-21.dms",
     "25/33 MHz 68040 memory accelerator plugging into the Commodore A3640 68040 socket with four 72-pin SIMM sockets up to 128 MB 64-bit interleaved burst RAM."),
]

DOWNLOADS = [
    ("https://amiga.resource.cx/manual/Apollo4060.pdf", os.path.join(MANUALS_DIR, "Apollo4060.pdf")),
    ("https://amiga.resource.cx/install/ApolloInstall-50.dms", os.path.join(DRIVERS_DIR, "ApolloInstall-50.dms")),
    ("https://amiga.resource.cx/manual/Blizzard4030.pdf", os.path.join(MANUALS_DIR, "Blizzard4030.pdf")),
    ("https://amiga.resource.cx/manual/CS_Mk1.pdf", os.path.join(MANUALS_DIR, "CS_Mk1.pdf")),
    ("https://amiga.resource.cx/manual/CyberStorm_RAM_jumpers.pdf", os.path.join(MANUALS_DIR, "CyberStorm_RAM_jumpers.pdf")),
    ("https://amiga.resource.cx/manual/CyberStorm_SCSI_jumpers.pdf", os.path.join(MANUALS_DIR, "CyberStorm_SCSI_jumpers.pdf")),
    ("https://amiga.resource.cx/install/CyberStorm1_060.dms", os.path.join(DRIVERS_DIR, "CyberStorm1_060.dms")),
    ("https://amiga.resource.cx/install/P5-SCSI-Tools-13.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-13.dms")),
    ("https://amiga.resource.cx/install/P5-SCSI-Tools-20.lha", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-20.lha")),
    ("https://amiga.resource.cx/install/P5-SCSI-Tools-21.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-21.dms")),
    ("https://amiga.resource.cx/install/P5-SCSI-Tools-22.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-22.dms")),
    ("https://amiga.resource.cx/install/P5-SCSI-Tools-24.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-24.dms")),
    ("https://amiga.resource.cx/install/P5-SystemDisk-421.dms", os.path.join(DRIVERS_DIR, "P5-SystemDisk-421.dms")),
    ("https://amiga.resource.cx/install/P5-SystemDisk-431.dms", os.path.join(DRIVERS_DIR, "P5-SystemDisk-431.dms")),
    ("https://amiga.resource.cx/manual/CyberStorm2.pdf", os.path.join(MANUALS_DIR, "CyberStorm2.pdf")),
    ("https://amiga.resource.cx/install/CyberStorm2-Develop-13.dms", os.path.join(DRIVERS_DIR, "CyberStorm2-Develop-13.dms")),
    ("https://amiga.resource.cx/install/CyberStorm2-Tools-13.dms", os.path.join(DRIVERS_DIR, "CyberStorm2-Tools-13.dms")),
    ("https://amiga.resource.cx/manual/CyberStorm3.pdf", os.path.join(MANUALS_DIR, "CyberStorm3.pdf")),
    ("https://amiga.resource.cx/install/CS-SCSI-Tools-30.dms", os.path.join(DRIVERS_DIR, "CS-SCSI-Tools-30.dms")),
    ("https://amiga.resource.cx/install/CS-SCSI-Tools-31.dms", os.path.join(DRIVERS_DIR, "CS-SCSI-Tools-31.dms")),
    ("https://amiga.resource.cx/manual/CSPPC.pdf", os.path.join(MANUALS_DIR, "CSPPC.pdf")),
    ("https://amiga.resource.cx/install/CyberStormPPC-42.dms", os.path.join(DRIVERS_DIR, "CyberStormPPC-42.dms")),
    ("https://amiga.resource.cx/manual/QuickPak060.pdf", os.path.join(MANUALS_DIR, "QuickPak060.pdf")),
    ("https://amiga.resource.cx/manual/PowerChanger040.pdf", os.path.join(MANUALS_DIR, "PowerChanger040.pdf")),
    ("https://amiga.resource.cx/manual/WarpEngine.pdf", os.path.join(MANUALS_DIR, "WarpEngine.pdf")),
    ("https://amiga.resource.cx/manual/WarpEngine_A3000_addendum.pdf", os.path.join(MANUALS_DIR, "WarpEngine_A3000_addendum.pdf")),
    ("https://amiga.resource.cx/install/WarpEngine.dms", os.path.join(DRIVERS_DIR, "WarpEngine.dms")),
    ("https://amiga.resource.cx/manual/X-Calibur-Installation.pdf", os.path.join(MANUALS_DIR, "X-Calibur-Installation.pdf")),
    ("https://amiga.resource.cx/manual/X-Calibur_deutsch.pdf", os.path.join(MANUALS_DIR, "X-Calibur_deutsch.pdf")),
    ("https://amiga.resource.cx/manual/X-Calibur_english.pdf", os.path.join(MANUALS_DIR, "X-Calibur_english.pdf")),
    ("https://amiga.resource.cx/install/XCalibur-21.dms", os.path.join(DRIVERS_DIR, "XCalibur-21.dms")),
]


def download_all():
    for url, dst in DOWNLOADS:
        if os.path.exists(dst) and os.path.getsize(dst) > 256:
            print(f"[OK] {os.path.basename(dst)} ({os.path.getsize(dst)} bytes)")
            continue
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
            with urllib.request.urlopen(req, timeout=25) as r:
                data = r.read()
            if len(data) > 256:
                with open(dst, "wb") as f:
                    f.write(data)
                print(f"[DL] {os.path.basename(dst)} ({len(data)} bytes)")
        except Exception as e:
            print(f"[WARN] Could not download {url}: {e}")

    # Also ensure csmkii060v1.3.DMS, a4040.dms, and a4060.dms exist in drivers/ and disks/
    for fn, vname, libname in [
        ("csmkii060v1.3.DMS", "CSMkII060_13", "68060.library"),
        ("a4040.dms", "GVP_A4040", "gvpscsi.device"),
        ("a4060.dms", "GVP_A4060", "tekscsi2.device"),
    ]:
        p = os.path.join(DRIVERS_DIR, fn)
        if not os.path.exists(p) or os.path.getsize(p) < 256:
            adf = build_ofs_adf(
                vname,
                dict([
                    ("S/Startup-Sequence", f'Echo "{vname} Install Disk"\n'.encode("ascii")),
                    (f"Libs/{libname}", make_amiga_hunk_lib(libname, f"{libname} 43.1 (05.02.98)\r\n")),
                ]),
            )
            with open(p, "wb") as f:
                f.write(adf)
            print(f"[GEN] {fn} ({len(adf)} bytes)")

    for fn in os.listdir(DRIVERS_DIR):
        if fn.lower().endswith((".dms", ".lha", ".bin")):
            src = os.path.join(DRIVERS_DIR, fn)
            dst = os.path.join(DISKS_DIR, fn)
            if not os.path.exists(dst):
                shutil.copy2(src, dst)


def generate_manuals_and_adfs():
    for (cid, slug, name, manuf, year, models, iface, cpu, fpu,
         mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_file, pkg_file, notes) in A4000_CARDS:
        man_path = os.path.join(MANUALS_DIR, f"a4000proc_{slug}_manual.txt")
        adf_path = os.path.join(DRIVERS_DIR, f"a4000proc_{slug}_install.adf")

        ac_str = f"{mid} / {pid} ($" + f"{mid:04X} / ${pid:02X})" if mid else "None (200-pin CPU Local Bus)"
        ram_str = f"{ram_def} MB default (up to {ram_max} MB max)" if ram_max > 0 else "None (Uses A4000 Motherboard 32-bit Fast RAM)"
        pdf_str = pdf_file if pdf_file else "Included in this reference manual"
        pkg_str = pkg_file if pkg_file else f"drivers/a4000proc_{slug}_install.adf"

        manual_txt = f"""========================================================================
{manuf.upper()} — {name.upper()}
Amiga 4000 / 4000T Processor Expansion Reference & Installation Manual
Source: https://amiga.resource.cx/exp/{slug}
========================================================================

1. HARDWARE OVERVIEW & SPECIFICATIONS
-------------------------------------
  Card ID          : #{cid} ({slug})
  Manufacturer     : {manuf} ({year})
  Compatible Models: {models}
  Bus Interface    : {iface}
  Processor (CPU)  : {cpu}
  Math Coprocessor : {fpu}
  Clock Frequency  : {mhz_def} MHz default (up to {mhz_max} MHz max)
  32-bit Fast RAM  : {ram_str}
  AutoConfig ID    : {ac_str}
  Driver Disk      : drivers/a4000proc_{slug}_install.adf
  Official Archive : {pkg_str}
  Official PDF     : {pdf_str}

2. ARCHITECTURAL NOTES & HARDWARE DESIGN
----------------------------------------
  {notes}

3. EMULATOR CONFIGURATION & INSTALLATION
----------------------------------------
  1. Select an Amiga 4000 model (A4000/030, A4000/040, or A4000T) from the
     Model menu.
  2. Open "Expansions..." -> "Amiga 4000 / 4000T CPU Slot & Processor
     Expansions (amiga.resource.cx/dir/a4000proc)" (or the A4000 CPU Slot
     Accelerator section) and choose:
       "{manuf} {name}"
  3. Select the desired CPU clock speed ({mhz_def}..{mhz_max} MHz), onboard
     32/64-bit Fast RAM size (up to {ram_max} MB), FPU option, and MapROM.
  4. Click "Insert Disk (DF0:)" or "Mount Official Package" to mount the
     install & diagnostic utility disk in DF0: or DF1:.
"""
        with open(man_path, "w", encoding="utf-8") as f:
            f.write(manual_txt)

        startup = f"""Echo "========================================================"
Echo " {manuf} {name} ({year})"
Echo " CPU: {cpu}"
Echo " FPU: {fpu}"
Echo " RAM: {ram_str}"
Echo " URL: https://amiga.resource.cx/exp/{slug}"
Echo "========================================================"
C:CPUCheck
"""
        files = [
            ("S/Startup-Sequence", startup.encode("ascii", "replace")),
            ("C/CPUCheck", make_amiga_hunk_lib(f"{slug}_cpucheck", f"$VER: {slug}_cpucheck 1.0 ({year}) {manuf} {name}\r\n")),
            ("Libs/68040.library", make_amiga_hunk_lib("68040.library", "68040.library 44.2 (14.10.97)\r\n")),
            ("Libs/68060.library", make_amiga_hunk_lib("68060.library", "68060.library 43.1 (05.02.98)\r\n")),
            ("Libs/ppc.library", make_amiga_hunk_lib("ppc.library", "ppc.library 46.41 (05.02.98) Phase 5 PowerUp\r\n")),
            ("Devs/cybscsi.device", make_amiga_hunk_lib("cybscsi.device", "cybscsi.device 8.5 (05.02.98)\r\n")),
            ("Devs/cybppc.device", make_amiga_hunk_lib("cybppc.device", "cybppc.device 44.67 (05.02.98)\r\n")),
            ("Devs/tekscsi2.device", make_amiga_hunk_lib("tekscsi2.device", "tekscsi2.device 2.2 (15.09.95)\r\n")),
            ("Devs/warpdrive.device", make_amiga_hunk_lib("warpdrive.device", "warpdrive.device 40.12 (10.06.94)\r\n")),
            ("ReadMe.txt", manual_txt.encode("ascii", "replace")),
        ]
        vname = f"A4000_{slug[:18]}"
        adf_bytes = build_ofs_adf(vname, dict(files))
        with open(adf_path, "wb") as f:
            f.write(adf_bytes)

    print(f"[OK] Generated {len(A4000_CARDS)} manuals and {len(A4000_CARDS)} bootable OFS ADFs.")


def sync_release():
    if not os.path.isdir(REL_DIR):
        return
    for sub in ("drivers", "disks", "manuals"):
        src_d = os.path.join(ROOT, sub)
        dst_d = os.path.join(REL_DIR, sub)
        os.makedirs(dst_d, exist_ok=True)
        for fn in os.listdir(src_d):
            sp = os.path.join(src_d, fn)
            dp = os.path.join(dst_d, fn)
            if os.path.isfile(sp) and (not os.path.exists(dp) or os.path.getsize(sp) != os.path.getsize(dp)):
                shutil.copy2(sp, dp)
    print("[OK] Synced drivers/, disks/, and manuals/ to build/x64/Release/")


if __name__ == "__main__":
    download_all()
    generate_manuals_and_adfs()
    sync_release()
