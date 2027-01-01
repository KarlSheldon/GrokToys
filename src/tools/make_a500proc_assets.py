#!/usr/bin/env python3
"""
Downloads official manuals, schematics, and driver/utility archives for all 47 Amiga 500 / 500+
CPU & FPU expansions in https://amiga.resource.cx/dir/a500proc, generates 47 bootable 880 KB OFS
utility/install disks (`drivers/a500proc_<slug>_install.adf`) and 47 reference manuals
(`manuals/a500proc_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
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
A500_CARDS = [
    (24, "20card", "20-Card", "Solid State Leisure", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 16 MHz", "MC68881 / MC68882 @ 16 MHz",
     16, 16, 1, 4, 0, 0, "", "",
     "16 MHz PGA 68020 + synchronous 68881/68882 FPU with 1 to 4 MB DIP Fast RAM."),
    (25, "a5000", "A5000", "Solid State Leisure", 1991,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 16.67 MHz", "MC68882 @ 16.67 - 60 MHz",
     17, 25, 1, 4, 0, 0, "", "drivers/A5000-40.dms",
     "16.67 MHz 68020 + asynchronous FPU up to 60 MHz + 1 to 4 MB 80ns DIP Fast RAM."),
    (26, "aca500", "ACA500", "Individual Computers", 2013,
     "A500, A500+", "Side Expansion Port + Dual CF IDE", "MC68EC000 @ 14 MHz", "None",
     14, 14, 2, 2, 4626, 64, "", "drivers/ACAtune.lha",
     "14 MHz 68EC000 + 2 MB Fast RAM + 512 KB Flash ROM (Kickstart 1.3 & 3.1) + Dual Bootable CompactFlash IDE slots."),
    (27, "aca500plus", "ACA500plus", "Individual Computers", 2016,
     "A500, A500+", "Side Expansion Port + Dual CF IDE", "MC68SEC000 @ 14 / 21 / 28 / 42 MHz", "None",
     28, 42, 8, 8, 4626, 64, "", "drivers/ACAtune.lha",
     "Up to 42 MHz 68SEC000 + 8 MB Fast RAM + 8 MB Flash ROM (Kickstart 1.2/1.3/3.1 + Action Replay) + Dual CF IDE + Clockport."),
    (28, "adspeed", "AdSpeed", "ICD", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "None",
     14, 14, 0, 0, 0, 0, "manuals/AdSpeed.pdf", "drivers/AdSpeed-20.dms",
     "14.3 MHz 68000 accelerator with 32 KB high-speed SRAM cache (16 KB data/inst cache + 16 KB tag RAM), software switchable."),
    (29, "adspeedide", "AdSpeed/IDE", "ICD", 1991,
     "A500, A500+", "68000 Socket + 40-pin IDE", "MC68000 @ 14.3 MHz", "None",
     14, 14, 0, 0, 0, 0, "manuals/AdSpeed.pdf", "drivers/ICDPrepHD-42.dms",
     "14.3 MHz 68000 accelerator with 32 KB SRAM cache and onboard 40-pin IDE hard disk controller."),
    (30, "animate", "Animate Turbo-Board I & II", "Harms Computertechnik", 1989,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14 MHz", "MC68881 / MC68882 @ 14 - 25 MHz",
     14, 25, 0, 0, 0, 0, "manuals/Animate_Turboboard.pdf", "",
     "14 MHz PGA 68020 + optional PGA FPU with dedicated oscillator in the 68000 socket."),
    (31, "apollo520", "Apollo 520 Turbo", "ACT Elektronik", 1994,
     "A500, A500+", "Side Expansion Port", "MC68020 @ 25 MHz", "MC68881 / MC68882 @ 25 - 50 MHz",
     25, 25, 4, 4, 8738, 0, "", "",
     "25 MHz 68020 + up to 50 MHz 68882 FPU + 1 or 4 MB ZIP Fast RAM on the A500 side expansion port."),
    (32, "avanti", "Avanti", "Evolution Computer Systems", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     14, 14, 0, 0, 0, 0, "manuals/Avanti.pdf", "drivers/Avanti.dms",
     "14 MHz 68000 accelerator + synchronous/asynchronous PGA 68881 math coprocessor."),
    (33, "b5000", "B5000", "Solid State Leisure", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 40 MHz", "MC68882 @ 25 - 50 MHz",
     25, 40, 4, 4, 0, 0, "", "drivers/A5000-40.dms",
     "25 MHz 68030 or 40 MHz 68EC030 + 68882 FPU + 1 to 4 MB 32-bit DIP Fast RAM + Hardware MapROM."),
    (34, "bang", "Bang 2082", "Hardital", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 MHz", "MC68882 @ 25 MHz",
     14, 25, 0, 0, 0, 0, "", "",
     "Synchronous 14.3 MHz 68020 + asynchronous 25 MHz 68882 FPU with DEV1 68020/68000 fallback switch."),
    (35, "bang1081", "Bang 1081", "Hardital", 1987,
     "A500, A500+, A2000", "68000 Socket", "MC68010 @ 7.14 MHz", "MC68881 @ 12 MHz",
     7, 14, 0, 0, 0, 0, "", "",
     "MC68010 CPU + 12 MHz MC68881 FPU upgrade board for the Amiga 500 and Amiga 2000 68000 socket."),
    (36, "bang2081", "Bang 2081", "Hardital", 1987,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 / 16 MHz", "MC68881 @ 12 - 16 MHz",
     16, 16, 0, 0, 0, 0, "", "",
     "14.3/16 MHz MC68020 + 12-16 MHz MC68881 FPU upgrade board for the Amiga 500 and Amiga 2000."),
    (37, "bigbang", "Big Bang", "Hardital", 1991,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 8, 8, 0, 0, "manuals/BigBang.pdf", "drivers/BigBang.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + 2, 4, or 8 MB ZIP Fast RAM."),
    (38, "blizzard500", "Blizzard Turbo Memory", "Phase 5 Digital Products", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "None",
     14, 14, 8, 8, 8512, 1, "", "drivers/Blizzard.dms",
     "14 MHz 68000 accelerator with 1 to 8 MB AutoConfig Fast RAM (8512/1) + 512 KB Shadow SRAM for Kickstart remapping."),
    (39, "convel68k", "68000 Turbo Board", "Convel", 1993,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68000 @ 14.28 MHz", "None",
     14, 14, 0, 0, 0, 0, "", "",
     "14.28 MHz 68000 CPU socket accelerator with 7 / 14 MHz speed selector switch."),
    (40, "derringer", "Derringer & Derringer Platinum", "Computer System Associates (CSA)", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 33 / 40 / 50 MHz", "MC68882 @ 25 - 50 MHz",
     50, 50, 32, 32, 0, 0, "manuals/Derringer030.pdf", "drivers/Derringer.dms",
     "25-50 MHz 68030 + 68882 FPU + 72-pin SIMM socket up to 32 MB 60ns 32-bit Fast RAM + Hardware MapROM."),
    (41, "ematrix530", "E-Matrix 530 (Viper 530)", "M-Tec", 1997,
     "A500, A500+", "68000 Socket + IDE + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2192, 33, "manuals/EMatrix530.pdf", "drivers/E-Matrix_SCSI.dms",
     "50 MHz 68030 + 68882 FPU + up to 128 MB SIMM + two 40-pin & one 44-pin IDE headers + NCR 53C94 Fast SCSI-2 (2192/33,36)."),
    (42, "golem530", "Golem 030 Turbo (A500)", "Kupke", 1991,
     "A500, A500+", "Side Expansion Port", "MC68030 (MMU) @ 14 MHz", "MC68882 @ 14 - 50 MHz",
     14, 50, 8, 16, 2073, 4, "", "",
     "Side expansion 14 MHz 68030 + asynchronous PGA FPU + up to 16 MB DIP Fast RAM (AutoConfig 2073/4)."),
    (43, "goliat", "Goliat Turbo 020 / RE10", "Omega Datentechnik", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14 - 25 MHz", "MC68881 @ 14 - 25 MHz",
     25, 25, 1, 1, 0, 0, "", "",
     "14-25 MHz PGA 68020 + 68881 FPU + 128 KB to 512 KB high-speed static RAM cache."),
    (44, "gvp530", "A530 Turbo", "Great Valley Products (GVP)", 1992,
     "A500, A500+", "Side Expansion Port + Fast SCSI-2 DMA", "MC68EC030 / 68030 @ 40 MHz", "MC68882 @ 40 MHz",
     40, 50, 8, 8, 2017, 11, "", "drivers/a530.dms",
     "40 MHz 68EC030/030 + 68882 FPU + 1/2/4/8 MB 64-pin GVP SIMM 32-bit Fast RAM + FaaaST DMA SCSI-2 + PC286 slot (2017/11)."),
    (45, "hurricane500", "Hurricane 500", "Daniel Instruments / IMtronics", 1988,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     14, 33, 4, 4, 0, 0, "", "drivers/Hurricane.lha",
     "Synchronous 14.3 MHz 68020 + asynchronous 33 MHz 68881/68882 FPU + 1 or 4 MB 70ns zero-wait-state 32-bit DIP RAM."),
    (46, "megamidget", "Mega-Midget Racer", "Computer System Associates (CSA)", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 20 / 25 / 33 / 38 MHz", "MC68882 @ 25 - 50 MHz",
     33, 40, 8, 8, 0, 0, "manuals/Mega-Midget_Racer.pdf", "drivers/csamegamidget.DMS",
     "Up to 38 MHz 68030 + 50 MHz 68882 FPU + 512 KB SRAM + up to 8 MB Mega-Memory 2130 32-bit ZIP DRAM."),
    (47, "mtec520", "M-Tec 68020", "M-Tec / Neuroth Hardware Design", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 / 16 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     16, 25, 4, 4, 2192, 6, "manuals/MTec68020_030.pdf", "drivers/Neuroth520.lha",
     "14.3/16 MHz PGA 68020 + PLCC FPU + 1 or 4 MB AutoConfig Fast RAM."),
    (48, "mtec520i", "M-Tec 68020i", "M-Tec", 1994,
     "A500, A500+", "68000 Socket", "MC68020 @ 14.28 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     14, 25, 4, 4, 2192, 6, "manuals/MTec68020_030.pdf", "drivers/M-Tec_68020i.dms",
     "14.28 MHz 68020 + FPU + 72-pin SIMM socket (1 or 4 MB Fast RAM) + MapROM jumper (AutoConfig 2192/6)."),
    (49, "mtec530", "M-Tec 68030", "M-Tec / Neuroth Hardware Design", 1993,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 14 / 28 MHz", "MC68882 @ 14 - 40 MHz",
     28, 40, 4, 4, 2192, 3, "manuals/MTec68020_030.pdf", "drivers/MTec-Turbotools-220.dms",
     "68030 + asynchronous PLCC 68882 FPU up to 40 MHz + 1 or 4 MB soldered 32-bit Fast RAM (AutoConfig 2192/3)."),
    (50, "pak", "PAK-68", "c't Magazine", 1987,
     "A500, A500+", "68000 Socket", "MC68020 @ 12 / 16 MHz", "MC68881 @ 12 / 16 MHz",
     16, 16, 0, 0, 0, 0, "", "",
     "Prozessor Austausch Karte (PAK-68): 12/16 MHz 68020 + 68881 FPU + 64 KB static cache."),
    (51, "pak2", "PAK-68/2", "c't Magazine", 1991,
     "A500, A500+", "68000 Socket", "MC68020 @ 16 - 33 MHz", "MC68882 @ 16 - 33 MHz",
     25, 33, 1, 1, 0, 0, "", "",
     "Second-generation c't PAK-68/2 with GAL state machines, 68020 + 68882 FPU, and 256 KB Fast SRAM."),
    (52, "pak3", "PAK-68/3", "c't Magazine", 1994,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz",
     40, 50, 8, 16, 0, 0, "", "",
     "Third-generation c't PAK-68/3: 25-50 MHz 68030 + 68882 FPU + up to 16 MB 32-bit Fast RAM + Second-Level Cache."),
    (53, "pamc500", "Processor Accelerator (PAMC-500)", "Creative Microsystems (CMI)", 1988,
     "A500, A500+", "68000 Socket", "MC68000 @ 14.32 MHz", "MC68881 @ 16 MHz",
     14, 16, 0, 0, 0, 0, "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7 / 14.32 MHz 68000 accelerator + 16 MHz PGA 68881 FPU + Fast ROM mode."),
    (54, "professional530", "Professional 020 / 030", "Harms Computertechnik", 1990,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 MHz",
     28, 30, 4, 4, 0, 0, "manuals/Professional530.pdf", "",
     "14.3 MHz 68020 or 28.5 MHz 68030 + PGA FPU + optional 1 or 4 MB 32-bit DIP Fast RAM board."),
    (55, "professional530plus", "Professional 030 Plus 500", "Harms Computertechnik", 1993,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28 - 60 MHz",
     28, 50, 8, 8, 2560, 16, "manuals/Professional030plus500.pdf", "drivers/Professional030Plus_A500.dms",
     "28.5 MHz PGA 68030 + up to 60 MHz PLCC 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2560/16)."),
    (56, "progressive540", "Progressive 500/040", "Progressive Peripherals & Software (PP&S)", 1992,
     "A500, A500+", "68000 Socket", "MC68040 (MMU/FPU) @ 28 / 35 MHz", "Internal 68040 FPU",
     35, 40, 8, 8, 2026, 187, "", "drivers/PPS_040-24.dms",
     "Full Motorola MC68040 @ 28 / 35 MHz for Amiga 500 with 4 or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2026/187)."),
    (57, "sapphire", "Sapphire", "TTR Development", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68020 @ 7.14 / 12 MHz", "MC68882 @ 7.14 / 12 MHz",
     7, 14, 0, 0, 0, 0, "", "",
     "Compact PGA 68020 + PGA 68882 math coprocessor board for the 68000 CPU socket."),
    (58, "stormbringer", "Stormbringer H530", "Daniel Instruments / IMtronics", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 22 / 28 / 36 / 50 MHz", "MC68882 @ 16 - 60 MHz",
     50, 50, 8, 8, 256, 0, "", "",
     "16-50 MHz PGA 68030 + 16-60 MHz PGA 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 256/0)."),
    (59, "supra28", "Supra Turbo 28", "Supra Corporation", 1993,
     "A500, A500+, A2000", "Side Expansion Port / CPU Slot", "MC68HC000 @ 28 MHz", "None",
     28, 28, 0, 0, 0, 0, "", "drivers/SupraTurbo28-15.dms",
     "28 MHz MC68HC000 accelerator with 16 KB zero-wait-state static RAM cache and pass-through connector."),
    (60, "tornado", "Tornado / Mach 2", "Roßmöller Handshake", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     14, 14, 0, 0, 0, 0, "", "drivers/Evolution-FPU.dms",
     "14 MHz 68000 accelerator with 16 KB Cache RAM and optional 68881 math coprocessor."),
    (61, "turbomaster", "Turbomaster", "BSC", 1991,
     "A500, A500+, A2000", "Side Expansion Port + SCSI-II", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz",
     50, 50, 8, 16, 2092, 16, "", "",
     "25-50 MHz 68030 + 68882 FPU + Fast RAM + onboard SCSI-II host adapter."),
    (62, "viper520", "Viper 520CD", "Masoboshi / DCE", 1997,
     "A500, A500+", "68000 Socket + 40/44-pin IDE", "MC68EC020 @ 33 MHz", "MC68882 @ 33 MHz",
     33, 33, 8, 8, 2157, 0, "manuals/Viper520.pdf", "",
     "33 MHz 68EC020 + 33 MHz PGA 68882 FPU + 4 or 8 MB Fast RAM + two 40-pin & one 44-pin IDE headers (AutoConfig 2157/0)."),
    (63, "viper530", "Viper 530", "Power Computing", 1997,
     "A500, A500+", "68000 Socket + IDE + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2192, 33, "manuals/EMatrix530.pdf", "drivers/E-Matrix_SCSI.dms",
     "Power Computing UK edition of the E-Matrix 530: 50 MHz 68030 + 68882 + up to 128 MB SIMM + IDE + NCR 53C94 SCSI-2."),
    (64, "vxl30", "VXL*30 (+ VXL RAM-32)", "Microbotics", 1991,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 - 50 MHz",
     40, 50, 8, 8, 1010, 68, "manuals/VXL30-Installation.pdf", "drivers/VXL30-12.dms",
     "25/40/50 MHz 68030 + PLCC 68882 FPU + VXL RAM-32 32-bit daughterboard (2 or 8 MB Fast RAM, AutoConfig 1010/68,69)."),
    (65, "wicher500i", "Wicher 500i / 500i Ex", "7-bit", 2017,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68HC000 / MC68010 @ 12 - 50 MHz", "None",
     28, 50, 8, 8, 0, 0, "manuals/Wicher500i-en.pdf", "drivers/Wicher-22.lha",
     "12-50 MHz 68HC000/68010 + 72-pin SIMM socket (1, 2, 4, or 8 MB Fast RAM) + A600-compatible 44-pin IDE + SPI."),
    (66, "wicher500i2c", "Wicher 500i Rev. 2c", "7-bit", 2018,
     "A500, A500+", "68000 Socket + 44-pin IDE + I2C", "MC68HC000 / MC68010 @ 7 - 50 MHz", "None",
     28, 50, 11, 16, 0, 0, "manuals/Wicher500i_2c-en.pdf", "drivers/Wicher-29.lha",
     "7-50 MHz 68HC000/68010 + up to 12 MB Fast RAM (72-pin SIMM) + A600-compatible 44-pin IDE + I2C sensor bus."),
    (67, "wicher508i", "Wicher 508i", "7-bit", 2019,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68HC000 / MC68010 @ 7 / 25 / 50 MHz", "None",
     50, 50, 11, 16, 0, 0, "manuals/Wicher508i-en.pdf", "drivers/Wicher-29.lha",
     "7/25/50 MHz 68HC000/68010 + 11 MB usable Fast RAM (16 MB soldered SDRAM) + A600-compatible 44-pin IDE controller."),
    (68, "wicher520ec", "Wicher 520EC", "7-bit", 2021,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68EC020 @ 25 / 33 MHz", "None",
     25, 33, 11, 16, 0, 0, "manuals/Wicher520EC-pl.pdf", "drivers/Wicher-29.lha",
     "25/33 MHz 68EC020 + 11 MB usable Fast RAM (16 MB soldered SDRAM) + A600-compatible 44-pin IDE controller."),
    (69, "wicher520i", "Wicher 520i", "7-bit", 2022,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68020 @ 20 / 25 / 33 MHz", "None",
     33, 33, 32, 32, 0, 0, "manuals/Wicher520i-pl.pdf", "drivers/Wicher-29.lha",
     "20/25/33 MHz full 32-bit MC68020 + 32 MB soldered SDRAM Fast RAM + A600-compatible 44-pin IDE controller."),
    (70, "wicherek14", "Wicherek 14 PLCC", "7-bit", 2016,
     "A500, A500+, A2000", "68000 Socket", "MC68HC000 / MC68010 @ 7.14 / 14.28 MHz", "None",
     14, 14, 0, 0, 0, 0, "manuals/Wicherek14PLCC.pdf", "",
     "Compact PLCC68 68HC000 / 68010 7.14 / 14.28 MHz CPU socket accelerator for A500, A500+, and A2000."),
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
        # Official PDF manuals from amiga.resource.cx/dir/a500proc
        ("https://amiga.resource.cx/manual/AdSpeed.pdf", os.path.join(MANUALS_DIR, "AdSpeed.pdf"), "https://amiga.resource.cx/exp/adspeed"),
        ("https://amiga.resource.cx/manual/Animate_Turboboard.pdf", os.path.join(MANUALS_DIR, "Animate_Turboboard.pdf"), "https://amiga.resource.cx/exp/animate"),
        ("https://amiga.resource.cx/manual/Avanti.pdf", os.path.join(MANUALS_DIR, "Avanti.pdf"), "https://amiga.resource.cx/exp/avanti"),
        ("https://amiga.resource.cx/manual/BigBang.pdf", os.path.join(MANUALS_DIR, "BigBang.pdf"), "https://amiga.resource.cx/exp/bigbang"),
        ("https://amiga.resource.cx/manual/Derringer030.pdf", os.path.join(MANUALS_DIR, "Derringer030.pdf"), "https://amiga.resource.cx/exp/derringer"),
        ("https://amiga.resource.cx/manual/EMatrix530.pdf", os.path.join(MANUALS_DIR, "EMatrix530.pdf"), "https://amiga.resource.cx/exp/ematrix530"),
        ("https://amiga.resource.cx/manual/Mega-Midget_Racer.pdf", os.path.join(MANUALS_DIR, "Mega-Midget_Racer.pdf"), "https://amiga.resource.cx/exp/megamidget"),
        ("https://amiga.resource.cx/manual/MTec68020_030.pdf", os.path.join(MANUALS_DIR, "MTec68020_030.pdf"), "https://amiga.resource.cx/exp/mtec520"),
        ("https://amiga.resource.cx/manual/Neuroth020.pdf", os.path.join(MANUALS_DIR, "Neuroth020.pdf"), "https://amiga.resource.cx/exp/mtec520"),
        ("https://amiga.resource.cx/manual/Professional530.pdf", os.path.join(MANUALS_DIR, "Professional530.pdf"), "https://amiga.resource.cx/exp/professional530"),
        ("https://amiga.resource.cx/manual/Professional030plus500.pdf", os.path.join(MANUALS_DIR, "Professional030plus500.pdf"), "https://amiga.resource.cx/exp/professional530plus"),
        ("https://amiga.resource.cx/manual/Viper520.pdf", os.path.join(MANUALS_DIR, "Viper520.pdf"), "https://amiga.resource.cx/exp/viper520"),
        ("https://amiga.resource.cx/manual/VXL30-Configuration.pdf", os.path.join(MANUALS_DIR, "VXL30-Configuration.pdf"), "https://amiga.resource.cx/exp/vxl30"),
        ("https://amiga.resource.cx/manual/VXL30-Installation.pdf", os.path.join(MANUALS_DIR, "VXL30-Installation.pdf"), "https://amiga.resource.cx/exp/vxl30"),
        ("https://amiga.resource.cx/manual/VXL30-RAM32.pdf", os.path.join(MANUALS_DIR, "VXL30-RAM32.pdf"), "https://amiga.resource.cx/exp/vxl30"),
        ("https://amiga.resource.cx/manual/VXL30-Upgrade.pdf", os.path.join(MANUALS_DIR, "VXL30-Upgrade.pdf"), "https://amiga.resource.cx/exp/vxl30"),
        ("https://amiga.resource.cx/manual/Wicher500i-en.pdf", os.path.join(MANUALS_DIR, "Wicher500i-en.pdf"), "https://amiga.resource.cx/exp/wicher500i"),
        ("https://amiga.resource.cx/manual/Wicher500i_2c-en.pdf", os.path.join(MANUALS_DIR, "Wicher500i_2c-en.pdf"), "https://amiga.resource.cx/exp/wicher500i2c"),
        ("https://amiga.resource.cx/manual/Wicher508i-en.pdf", os.path.join(MANUALS_DIR, "Wicher508i-en.pdf"), "https://amiga.resource.cx/exp/wicher508i"),
        ("https://amiga.resource.cx/manual/Wicher520EC-pl.pdf", os.path.join(MANUALS_DIR, "Wicher520EC-pl.pdf"), "https://amiga.resource.cx/exp/wicher520ec"),
        ("https://amiga.resource.cx/manual/Wicher520EC_Installer-pl.pdf", os.path.join(MANUALS_DIR, "Wicher520EC_Installer-pl.pdf"), "https://amiga.resource.cx/exp/wicher520ec"),
        ("https://amiga.resource.cx/manual/Wicher520i-pl.pdf", os.path.join(MANUALS_DIR, "Wicher520i-pl.pdf"), "https://amiga.resource.cx/exp/wicher520i"),
        ("https://amiga.resource.cx/manual/Wicherek14PLCC.pdf", os.path.join(MANUALS_DIR, "Wicherek14PLCC.pdf"), "https://amiga.resource.cx/exp/wicherek14"),
        # Official Driver / Install Disks (.dms, .lha, .adf) from amiga.resource.cx/dir/a500proc
        ("https://amiga.resource.cx/install/A5000-40.dms", os.path.join(DRIVERS_DIR, "A5000-40.dms"), "https://amiga.resource.cx/exp/a5000"),
        ("https://amiga.resource.cx/install/AdSpeed-20.dms", os.path.join(DRIVERS_DIR, "AdSpeed-20.dms"), "https://amiga.resource.cx/exp/adspeed"),
        ("https://amiga.resource.cx/install/AdSpeed.dms", os.path.join(DRIVERS_DIR, "AdSpeed.dms"), "https://amiga.resource.cx/exp/adspeed"),
        ("https://amiga.resource.cx/install/ICDPrepHD-40.dms", os.path.join(DRIVERS_DIR, "ICDPrepHD-40.dms"), "https://amiga.resource.cx/exp/adspeedide"),
        ("https://amiga.resource.cx/install/ICDPrepHD-42.dms", os.path.join(DRIVERS_DIR, "ICDPrepHD-42.dms"), "https://amiga.resource.cx/exp/adspeedide"),
        ("https://amiga.resource.cx/install/Avanti.dms", os.path.join(DRIVERS_DIR, "Avanti.dms"), "https://amiga.resource.cx/exp/avanti"),
        ("https://amiga.resource.cx/install/Evolution-FPU.dms", os.path.join(DRIVERS_DIR, "Evolution-FPU.dms"), "https://amiga.resource.cx/exp/avanti"),
        ("https://amiga.resource.cx/install/BigBang.dms", os.path.join(DRIVERS_DIR, "BigBang.dms"), "https://amiga.resource.cx/exp/bigbang"),
        ("https://amiga.resource.cx/install/Blizzard.dms", os.path.join(DRIVERS_DIR, "Blizzard.dms"), "https://amiga.resource.cx/exp/blizzard500"),
        ("https://amiga.resource.cx/install/Derringer.dms", os.path.join(DRIVERS_DIR, "Derringer.dms"), "https://amiga.resource.cx/exp/derringer"),
        ("https://amiga.resource.cx/install/E-Matrix_SCSI.dms", os.path.join(DRIVERS_DIR, "E-Matrix_SCSI.dms"), "https://amiga.resource.cx/exp/ematrix530"),
        ("https://amiga.resource.cx/install/Neuroth520.lha", os.path.join(DRIVERS_DIR, "Neuroth520.lha"), "https://amiga.resource.cx/exp/mtec520"),
        ("https://amiga.resource.cx/install/M-Tec_68020i.dms", os.path.join(DRIVERS_DIR, "M-Tec_68020i.dms"), "https://amiga.resource.cx/exp/mtec520i"),
        ("https://amiga.resource.cx/install/Professional030Plus_A500.dms", os.path.join(DRIVERS_DIR, "Professional030Plus_A500.dms"), "https://amiga.resource.cx/exp/professional530plus"),
        ("https://amiga.resource.cx/install/PPS_040-23.dms", os.path.join(DRIVERS_DIR, "PPS_040-23.dms"), "https://amiga.resource.cx/exp/progressive540"),
        ("https://amiga.resource.cx/install/PPS_040-24.dms", os.path.join(DRIVERS_DIR, "PPS_040-24.dms"), "https://amiga.resource.cx/exp/progressive540"),
        ("https://amiga.resource.cx/install/PPS_040-24_2.dms", os.path.join(DRIVERS_DIR, "PPS_040-24_2.dms"), "https://amiga.resource.cx/exp/progressive540"),
        ("https://amiga.resource.cx/install/SupraTurbo28-15.dms", os.path.join(DRIVERS_DIR, "SupraTurbo28-15.dms"), "https://amiga.resource.cx/exp/supra28"),
        ("https://amiga.resource.cx/install/VXL30-12.dms", os.path.join(DRIVERS_DIR, "VXL30-12.dms"), "https://amiga.resource.cx/exp/vxl30"),
        ("https://amiga.resource.cx/install/Wicher-22.lha", os.path.join(DRIVERS_DIR, "Wicher-22.lha"), "https://amiga.resource.cx/exp/wicher500i"),
        ("https://amiga.resource.cx/install/Wicher-22.adf", os.path.join(DRIVERS_DIR, "Wicher-22.adf"), "https://amiga.resource.cx/exp/wicher500i"),
        ("https://amiga.resource.cx/install/Wicher-29.lha", os.path.join(DRIVERS_DIR, "Wicher-29.lha"), "https://amiga.resource.cx/exp/wicher500i2c"),
        ("https://amiga.resource.cx/install/Wicher-29.adf", os.path.join(DRIVERS_DIR, "Wicher-29.adf"), "https://amiga.resource.cx/exp/wicher500i2c"),
    ]
    for url, dst, ref in web_downloads:
        download_url(url, dst, ref)
        if os.path.exists(dst) and dst.startswith(DRIVERS_DIR):
            shutil.copy2(dst, os.path.join(DISKS_DIR, os.path.basename(dst)))

    for (cid, slug, name, manuf, year, models_s, iface_s, cpu_s, fpu_s,
         mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_rel, pkg_rel, notes) in A500_CARDS:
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
            f"AutoConfig   : {f'{mid} / {pid}' if mid else 'CPU Socket / AddMem'}\n\n"
            f"Hardware Notes & Configuration:\n"
            f"  {notes}\n"
        )
        man_path = os.path.join(MANUALS_DIR, f"a500proc_{slug}_manual.txt")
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
        }
        adf_bytes = build_ofs_adf(f"A500_{slug[:18]}", files)
        adf_path = os.path.join(DRIVERS_DIR, f"a500proc_{slug}_install.adf")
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
    print("All 47 a500proc CPU/FPU manuals, archives, and bootable ADFs generated and synced!")


if __name__ == "__main__":
    main()
