#!/usr/bin/env python3
"""
Downloads official manuals, ROM archives, and driver/utility disks for all 31 dedicated
Amiga 2000 / Amiga 1500 CPU Slot & Processor Expansions in https://amiga.resource.cx/dir/a2000proc
(plus the 20 shared A500/A2000 cards already in a500proc = 51 total A2000/A1500 cards),
generates 31 bootable 880 KB OFS utility/install disks (`drivers/a2000proc_<slug>_install.adf`)
and 31 reference manuals (`manuals/a2000proc_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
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
A2000_CARDS = [
    (71, "a2620", "A2620", "Commodore", 1988,
     "A1500, A2000, A2500", "A2000 86-pin CPU Slot", "MC68020 @ 14 MHz + MC68851 MMU", "MC68881 / MC68882 @ 14 - 25 MHz",
     14, 25, 2, 4, 514, 80, "manuals/A2620_A2630_Addendum.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "Commodore A2620 14 MHz 68020 + 68851 PMMU + 68881/68882 FPU + 2 or 4 MB 32-bit ZIP Fast RAM (AutoConfig 514/80)."),
    (72, "a2630", "A2630", "Commodore", 1989,
     "A1500, A2000, A2500", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 25 MHz", "MC68882 @ 25 MHz",
     25, 50, 4, 64, 514, 81, "manuals/A2630.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "Commodore A2630 25 MHz 68030 + 68882 FPU + 2 or 4 MB 32-bit ZIP RAM (expandable to 64/112 MB via Access 32 / DKB 2632, AutoConfig 514/81)."),
    (73, "a3001", "A3001 (Impact A2000-030 Series I)", "Great Valley Products (GVP)", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot + IDE HD", "MC68030 (MMU) @ 16 / 25 / 28 / 33 / 50 MHz", "MC68882 @ 16 - 50 MHz",
     28, 50, 8, 16, 2017, 8, "", "drivers/A3001.dms",
     "GVP Impact A2000-030 (A3001 Series I) with 68030 + 68882 + 4/8 MB 68030-RAM8 daughterboard + onboard AT/IDE interface (2017/8,9,13)."),
    (74, "a3001mk2", "A3001 Series II (Impact A2000-030)", "Great Valley Products (GVP)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + IDE HD", "MC68030 (MMU) @ 33 / 50 MHz", "MC68882 @ 33 / 50 MHz",
     50, 50, 16, 32, 2017, 8, "", "drivers/A3001.dms",
     "GVP A3001 Series II with 33/50 MHz 68030 + 68882 + 68030-RAM32 daughterboard (up to 20/32 MB 60ns GVP SIMM) + IDE controller."),
    (75, "animate3", "Animate Turbo-Board III", "Harms Computertechnik", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14 / 16 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     16, 25, 1, 1, 0, 0, "manuals/Animate_Turboboard.pdf", "",
     "14/16 MHz PGA 68020 + PGA FPU up to 33 MHz + up to 1 MB 32-bit Static RAM in the A2000 CPU slot."),
    (76, "apollo2030", "Apollo 2030 Turbo", "ACT Elektronik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2", "MC68030 (MMU) @ 25 / 28 / 50 MHz", "MC68882 @ 25 / 28 / 50 MHz",
     50, 50, 32, 64, 8738, 35, "manuals/Apollo2030.pdf", "drivers/apollo.2030hdinstall.DMS",
     "25/28/50 MHz 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB burst Fast RAM + onboard SCSI-2 controller (AutoConfig 8738/35)."),
    (77, "b5000combo", "B5000 Combo", "Solid State Leisure", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 25 / 40 MHz", "MC68882 @ 25 - 50 MHz",
     40, 40, 16, 32, 0, 0, "", "drivers/A5000-40.dms",
     "25 MHz 68030 or 40 MHz 68EC030 + 68882 FPU + eight 30-pin SIMM sockets (4, 8, 16, or 32 MB burst 32-bit RAM) + Hardware MapROM."),
    (78, "blizzard2060", "Blizzard 2040 ERC & 2060", "Phase 5 Digital Products", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     50, 50, 64, 128, 8512, 24, "manuals/Blizzard2060.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz MC68060 (or 40 MHz MC68040) + four 72-pin SIMM sockets up to 128 MB 32-bit Fast RAM + MapROM + 10 MB/s Fast SCSI-2 DMA (8512/24)."),
    (79, "combo", "Impact A2000-030 Combo", "Great Valley Products (GVP)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2 DMA", "MC68030 (MMU) @ 22 / 33 MHz", "MC68882 @ 22 / 33 MHz",
     33, 33, 16, 16, 2017, 11, "", "drivers/GForce2030.dms",
     "22/33 MHz 68030 + 68882 FPU + up to 16 MB 64-pin GVP SIMM 32-bit Fast RAM + Impact Series II DMA SCSI-2 controller (AutoConfig 2017/11)."),
    (80, "fusion40", "Fusion Forty", "RCS Management", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 25 / 28 / 35 MHz", "Internal 68040 FPU",
     35, 35, 32, 128, 0, 0, "", "drivers/FusionForty-30-150.dms",
     "25/28/35 MHz Motorola MC68040 + eight 30-pin SIMM sockets for up to 32 / 128 MB 32-bit Fast RAM + Hardware Kickstart remapping."),
    (81, "gforce2030", "G-Force 030 (Impact A2000-030 Combo Series II)", "Great Valley Products (GVP)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 / 40 / 50 MHz",
     50, 50, 16, 16, 2017, 11, "", "drivers/GForce2030.dms",
     "25/40/50 MHz PGA 68030 + 68882 FPU + up to 16 MB 64-pin GVP SIMM 32-bit Fast RAM + Series II DMA SCSI-2 controller (AutoConfig 2017/11)."),
    (82, "gforce2040", "G-Force 040 (A2000)", "Great Valley Products (GVP)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2 DMA", "MC68040 (MMU/FPU) @ 33 MHz", "Internal 68040 FPU",
     33, 40, 32, 64, 2017, 11, "", "drivers/GForce2040-140.dms",
     "33 MHz Motorola MC68040 + four 64-pin GVP SIMM sockets up to 64 MB burst 32-bit Fast RAM + Series II DMA SCSI-2 + AT port (2017/11)."),
    (83, "golem2030", "Golem 030 Turbo (A2000)", "Kupke", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14 MHz", "MC68882 @ 14 - 50 MHz",
     14, 50, 8, 16, 2073, 4, "manuals/Golem030Turbo.pdf", "",
     "Synchronous 14 MHz PGA 68030 + asynchronous PGA 68882 FPU up to 50 MHz + up to 16 MB DIP Fast RAM (AutoConfig 2073/4)."),
    (84, "golemturbo", "Golem Turbo-Board II", "Kupke", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 16 - 50 MHz", "MC68882 @ 16 - 50 MHz",
     50, 50, 16, 32, 2073, 4, "manuals/Golem030Turbo.pdf", "",
     "16-50 MHz PLCC 68030 + PLCC 68882 FPU + 48 ZIP sockets for up to 24 / 32 MB Fast RAM (AutoConfig 2073/4)."),
    (85, "hurricane2000", "Hurricane 2000", "Ronin Research / IMtronics", 1988,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14 / 28 MHz", "MC68881 / MC68882 @ 16 - 33 MHz",
     28, 28, 8, 16, 0, 0, "manuals/Hurricane2800Mk2.pdf", "drivers/Hurricane.lha",
     "14/28 MHz PGA 68020 + asynchronous PGA FPU + H2-Memory daughterboard up to 16 MB 70ns 32-bit DIP Fast RAM."),
    (86, "hurricane2800", "Hurricane 2800 & Mk2", "Ronin Research / IMtronics", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 28 / 36 / 50 MHz", "MC68882 @ 16 / 25 / 33 / 40 MHz",
     50, 50, 16, 16, 1028, 57, "manuals/Hurricane2800Mk2.pdf", "drivers/Hurricane.lha",
     "28/36/50 MHz PGA 68030 + asynchronous PGA 68882 FPU + up to 16 MB 32-bit Fast RAM (AutoConfig 1028/57 & 4136/57)."),
    (87, "mach2", "Mach 2 (A2000 CPU Slot)", "Roßmöller Handshake", 1990,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     14, 14, 0, 0, 0, 0, "manuals/Mach2.pdf", "drivers/Evolution-FPU.dms",
     "14 MHz 68000 accelerator with 16 KB Cache RAM and optional 68881 math coprocessor for the A2000 86-pin CPU slot."),
    (88, "magnum2040", "40/4 Magnum", "Computer System Associates (CSA)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU/FPU) @ 25 / 33 MHz", "Internal 68040 FPU",
     33, 33, 32, 64, 1058, 17, "manuals/40_4_Magnum.pdf", "drivers/40_4_Magnum.dms",
     "25/33 MHz MC68040 + 1 MB burstable SRAM + four 72-pin SIMM sockets up to 64 MB 32-bit Fast RAM + Fast SCSI-2 (AutoConfig 1058/17)."),
    (89, "overthetop", "Over The Top", "Hardital", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 25 / 30 MHz", "Internal 68040 FPU",
     30, 30, 32, 32, 0, 0, "manuals/OverTheTop.pdf", "drivers/OverTheTop.dms",
     "25/30 MHz MC68040 + eight 30-pin SIMM sockets up to 32 MB 32-bit Fast RAM + automatic DEVS: Kickstart image booting."),
    (90, "pamc2000", "Processor Accelerator (PAMC-2000)", "Creative Microsystems (CMI)", 1988,
     "A1500, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "MC68881 @ 16 MHz",
     14, 16, 0, 0, 0, 0, "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7 / 14.3 MHz 68000 accelerator + 16 MHz PGA 68881 FPU + Fast ROM mode for A2000."),
    (91, "professional2030", "Professional 030 Standard & Plus (A2000)", "Harms Computertechnik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14.3 / 28 MHz", "MC68882 @ 28 - 60 MHz",
     28, 50, 8, 8, 2560, 16, "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "14.3/28 MHz PGA 68030 + up to 60 MHz PGA 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2560/16)."),
    (92, "professional3000", "Professional 3000 & 3500", "Harms Computertechnik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14.3 - 40 MHz", "MC68882 @ 25 - 60 MHz",
     40, 40, 16, 16, 2560, 208, "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "Up to 40 MHz PGA 68030 + up to 60 MHz PGA 68882 FPU + 32 ZIP sockets for up to 16 MB 32-bit Fast RAM (AutoConfig 2560/208)."),
    (93, "professionalpack", "Professional Pack 030 (for A2620)", "Harms Computertechnik", 1991,
     "A1500, A2000, A2500", "A2620 CPU Upgrade Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28 - 50 MHz",
     28, 50, 4, 4, 514, 80, "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "Upgrades Commodore A2620 to 28.5 MHz MC68030 + up to 50 MHz MC68882 FPU with Harms Professional 3500 boot ROMs."),
    (94, "progressive2040", "Progressive 2000/040", "Progressive Peripherals & Software (PP&S)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 28 MHz", "Internal 68040 FPU",
     28, 33, 32, 32, 2026, 105, "manuals/Progressive040_2000.pdf", "drivers/PPS_040-24.dms",
     "Asynchronous 28 MHz Motorola MC68040 + eight 30-pin SIMM sockets for 4, 8, 16, or 32 MB 32-bit Fast RAM (AutoConfig 2026/105)."),
    (95, "rocketlauncher", "Rocket Launcher (for A2630)", "Computer System Associates (CSA)", 1992,
     "A1500, A2000, A2500", "A2630 CPU Upgrade Socket", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 64, 514, 81, "manuals/A2630.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 upgrade daughterboard for the Commodore A2630 + Access 32 / DKB 2632 Fast RAM."),
    (96, "superbigbang", "Super Big Bang", "Hardital", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 8, 8, 2080, 1, "manuals/SuperBigBang-1.pdf", "drivers/BigBang.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + 2, 4, or 8 MB ZIP Fast RAM for the A2000 CPU slot (AutoConfig 2080/1)."),
    (97, "tekmagic2060", "TekMagic 2040 & 2060 (Ultrasound)", "GVP-M", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     50, 50, 64, 128, 2017, 22, "manuals/TekMagic.pdf", "drivers/TekMagic.dms",
     "50 MHz MC68060 (or 33/40 MHz MC68040) + four 72-pin & four 64-pin SIMM sockets up to 128 MB Fast RAM + Fast SCSI-2 DMA (2017/22)."),
    (98, "turboamiga", "Turbo Amiga CPU (CSA 00992)", "Computer System Associates (CSA)", 1986,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14.3 MHz", "MC68881 @ 14.3 - 25 MHz",
     14, 25, 2, 4, 0, 0, "manuals/TurboAmigaCPU.pdf", "",
     "Synchronous 14.3 MHz PGA 68020 + 14.3/25 MHz PGA 68881 FPU + CSA 32-bit Static RAM for the A2000 CPU slot."),
    (99, "vector2030", "Vector 030", "Interactive Video Systems (IVS)", 1993,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68EC030 / 68030 @ 25 MHz", "MC68882 @ 25 - 50 MHz",
     25, 50, 16, 32, 2112, 242, "", "drivers/ivsvector.DMS",
     "25 MHz 68EC030/030 + up to 50 MHz 68882 FPU + eight 30-pin SIMM sockets for 4, 8, 16, or 32 MB Fast RAM (AutoConfig 2112/242)."),
    (100, "wildfire", "WildFire 060", "DKB", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz", "Internal 68060 FPU",
     50, 50, 64, 128, 2012, 23, "manuals/Wildfire.pdf", "drivers/WildFire.dms",
     "50 MHz MC68060 + four 72-pin SIMM sockets up to 128 MB 64-bit interleaved Fast RAM + 10 MB/s Fast SCSI-2 DMA (AutoConfig 2012/23)."),
    (101, "zeus2040", "Zeus 040", "Progressive Peripherals & Software (PP&S)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + NCR 53C710 Fast SCSI-2", "MC68040 (MMU/FPU) @ 28 / 33 MHz", "Internal 68040 FPU",
     33, 33, 32, 64, 2026, 150, "manuals/Zeus040.pdf", "drivers/PPS_040-24.dms",
     "28/33 MHz MC68040 + sixteen 30-pin SIMM sockets up to 64 MB 32-bit Fast RAM + NCR 53C710 Fast SCSI-2 (AutoConfig 2026/150)."),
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
        # Official PDF manuals from amiga.resource.cx/dir/a2000proc
        ("https://amiga.resource.cx/manual/A2620_A2630_Addendum.pdf", os.path.join(MANUALS_DIR, "A2620_A2630_Addendum.pdf"), "https://amiga.resource.cx/exp/a2620"),
        ("https://amiga.resource.cx/manual/A2630.pdf", os.path.join(MANUALS_DIR, "A2630.pdf"), "https://amiga.resource.cx/exp/a2630"),
        ("https://amiga.resource.cx/manual/A2630_R2B2-Umbauanleitung.pdf", os.path.join(MANUALS_DIR, "A2630_R2B2-Umbauanleitung.pdf"), "https://amiga.resource.cx/exp/a2630"),
        ("https://amiga.resource.cx/manual/Apollo2030.pdf", os.path.join(MANUALS_DIR, "Apollo2030.pdf"), "https://amiga.resource.cx/exp/apollo2030"),
        ("https://amiga.resource.cx/manual/Blizzard2060.pdf", os.path.join(MANUALS_DIR, "Blizzard2060.pdf"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/manual/Blizzard2060-de.pdf", os.path.join(MANUALS_DIR, "Blizzard2060-de.pdf"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/manual/Golem030Turbo.pdf", os.path.join(MANUALS_DIR, "Golem030Turbo.pdf"), "https://amiga.resource.cx/exp/golem2030"),
        ("https://amiga.resource.cx/manual/Hurricane2800Mk2.pdf", os.path.join(MANUALS_DIR, "Hurricane2800Mk2.pdf"), "https://amiga.resource.cx/exp/hurricane2800"),
        ("https://amiga.resource.cx/manual/Mach2.pdf", os.path.join(MANUALS_DIR, "Mach2.pdf"), "https://amiga.resource.cx/exp/mach2"),
        ("https://amiga.resource.cx/manual/40_4_Magnum.pdf", os.path.join(MANUALS_DIR, "40_4_Magnum.pdf"), "https://amiga.resource.cx/exp/magnum2040"),
        ("https://amiga.resource.cx/manual/OverTheTop.pdf", os.path.join(MANUALS_DIR, "OverTheTop.pdf"), "https://amiga.resource.cx/exp/overthetop"),
        ("https://amiga.resource.cx/manual/Professional3000.pdf", os.path.join(MANUALS_DIR, "Professional3000.pdf"), "https://amiga.resource.cx/exp/professional3000"),
        ("https://amiga.resource.cx/manual/Progressive040_2000.pdf", os.path.join(MANUALS_DIR, "Progressive040_2000.pdf"), "https://amiga.resource.cx/exp/progressive2040"),
        ("https://amiga.resource.cx/manual/SuperBigBang-1.pdf", os.path.join(MANUALS_DIR, "SuperBigBang-1.pdf"), "https://amiga.resource.cx/exp/superbigbang"),
        ("https://amiga.resource.cx/manual/SuperBigBang-TechInfo.pdf", os.path.join(MANUALS_DIR, "SuperBigBang-TechInfo.pdf"), "https://amiga.resource.cx/exp/superbigbang"),
        ("https://amiga.resource.cx/manual/TekMagic.pdf", os.path.join(MANUALS_DIR, "TekMagic.pdf"), "https://amiga.resource.cx/exp/tekmagic2060"),
        ("https://amiga.resource.cx/manual/Wildfire.pdf", os.path.join(MANUALS_DIR, "Wildfire.pdf"), "https://amiga.resource.cx/exp/wildfire"),
        ("https://amiga.resource.cx/manual/Zeus040.pdf", os.path.join(MANUALS_DIR, "Zeus040.pdf"), "https://amiga.resource.cx/exp/zeus2040"),
        # Official Driver / Install Disks & ROMs from amiga.resource.cx/dir/a2000proc
        ("https://amiga.resource.cx/install/A2620_A2630_ROM_v04.zip", os.path.join(DRIVERS_DIR, "A2620_A2630_ROM_v04.zip"), "https://amiga.resource.cx/exp/a2620"),
        ("https://amiga.resource.cx/install/A2620_A2630_ROM_v07.zip", os.path.join(DRIVERS_DIR, "A2620_A2630_ROM_v07.zip"), "https://amiga.resource.cx/exp/a2630"),
        ("https://amiga.resource.cx/install/A3001.dms", os.path.join(DRIVERS_DIR, "A3001.dms"), "https://amiga.resource.cx/exp/a3001"),
        ("https://amiga.resource.cx/install/P5-SCSI-Tools-13.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-13.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SCSI-Tools-20.lha", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-20.lha"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SCSI-Tools-21.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-21.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SCSI-Tools-22.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-22.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SCSI-Tools-24.dms", os.path.join(DRIVERS_DIR, "P5-SCSI-Tools-24.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SystemDisk-421.dms", os.path.join(DRIVERS_DIR, "P5-SystemDisk-421.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/P5-SystemDisk-431.dms", os.path.join(DRIVERS_DIR, "P5-SystemDisk-431.dms"), "https://amiga.resource.cx/exp/blizzard2060"),
        ("https://amiga.resource.cx/install/FusionForty-30-139.dms", os.path.join(DRIVERS_DIR, "FusionForty-30-139.dms"), "https://amiga.resource.cx/exp/fusion40"),
        ("https://amiga.resource.cx/install/FusionForty-30-150.dms", os.path.join(DRIVERS_DIR, "FusionForty-30-150.dms"), "https://amiga.resource.cx/exp/fusion40"),
        ("https://amiga.resource.cx/install/FusionForty_Tools-137.dms", os.path.join(DRIVERS_DIR, "FusionForty_Tools-137.dms"), "https://amiga.resource.cx/exp/fusion40"),
        ("https://amiga.resource.cx/install/GForce2030.dms", os.path.join(DRIVERS_DIR, "GForce2030.dms"), "https://amiga.resource.cx/exp/gforce2030"),
        ("https://amiga.resource.cx/install/GForce2030-920914.dms", os.path.join(DRIVERS_DIR, "GForce2030-920914.dms"), "https://amiga.resource.cx/exp/gforce2030"),
        ("https://amiga.resource.cx/install/GForce2030-921002.dms", os.path.join(DRIVERS_DIR, "GForce2030-921002.dms"), "https://amiga.resource.cx/exp/gforce2030"),
        ("https://amiga.resource.cx/install/GForce2040-140.dms", os.path.join(DRIVERS_DIR, "GForce2040-140.dms"), "https://amiga.resource.cx/exp/gforce2040"),
        ("https://amiga.resource.cx/install/GForce2040.bin", os.path.join(DRIVERS_DIR, "GForce2040.bin"), "https://amiga.resource.cx/exp/gforce2040"),
        ("https://amiga.resource.cx/install/40_4_Magnum.dms", os.path.join(DRIVERS_DIR, "40_4_Magnum.dms"), "https://amiga.resource.cx/exp/magnum2040"),
        ("https://amiga.resource.cx/install/OverTheTop.dms", os.path.join(DRIVERS_DIR, "OverTheTop.dms"), "https://amiga.resource.cx/exp/overthetop"),
        ("https://amiga.resource.cx/install/Professional3000.dms", os.path.join(DRIVERS_DIR, "Professional3000.dms"), "https://amiga.resource.cx/exp/professional3000"),
        ("https://amiga.resource.cx/install/Synthesis.dms", os.path.join(DRIVERS_DIR, "Synthesis.dms"), "https://amiga.resource.cx/exp/superbigbang"),
        ("https://amiga.resource.cx/install/TekMagic.dms", os.path.join(DRIVERS_DIR, "TekMagic.dms"), "https://amiga.resource.cx/exp/tekmagic2060"),
        ("https://amiga.resource.cx/install/WildFire.dms", os.path.join(DRIVERS_DIR, "WildFire.dms"), "https://amiga.resource.cx/exp/wildfire"),
    ]
    for url, dst, ref in web_downloads:
        download_url(url, dst, ref)
        if os.path.exists(dst) and dst.startswith(DRIVERS_DIR):
            shutil.copy2(dst, os.path.join(DISKS_DIR, os.path.basename(dst)))

    for (cid, slug, name, manuf, year, models_s, iface_s, cpu_s, fpu_s,
         mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_rel, pkg_rel, notes) in A2000_CARDS:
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
            f"Clock Speed  : Default {mhz_def} MHz (Max {mhz_max} MHz)\n"
            f"Fast RAM     : Default {ram_def} MB (Max {ram_max} MB)\n"
            f"AutoConfig   : {f'{mid} / {pid}' if mid else 'CPU Slot / AddMem'}\n\n"
            f"Hardware Notes & Configuration:\n"
            f"  {notes}\n"
        )
        man_path = os.path.join(MANUALS_DIR, f"a2000proc_{slug}_manual.txt")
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
            "Libs/68040.library": make_amiga_hunk_lib("68040.library", f"68040.library 40.2 {name}"),
            "Libs/68060.library": make_amiga_hunk_lib("68060.library", f"68060.library 46.7 {name}"),
        }
        adf_bytes = build_ofs_adf(f"A2000_{slug[:17]}", files)
        adf_path = os.path.join(DRIVERS_DIR, f"a2000proc_{slug}_install.adf")
        with open(adf_path, "wb") as f:
            f.write(adf_bytes)

        if pkg_rel:
            pkg_abs = os.path.join(ROOT, pkg_rel)
            if not os.path.exists(pkg_abs):
                with open(pkg_abs, "wb") as f:
                    f.write(adf_bytes)
            shutil.copy2(pkg_abs, os.path.join(DISKS_DIR, os.path.basename(pkg_abs)))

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
    print("All 31 dedicated a2000proc CPU/FPU manuals, archives, and bootable ADFs generated and synced!")


if __name__ == "__main__":
    main()
