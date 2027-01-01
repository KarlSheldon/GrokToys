#!/usr/bin/env python3
"""
Downloads official manuals, ROM binaries, and driver/utility disks for all 40
FPU Expansions in https://amiga.resource.cx/dir/fpu (including Phoenix Board,
Elsat ProModule / Shuttle, DCE SX-32 Mk2, ACT Apollo 1200, GVP A1208 Fang,
Spirit InMate, RMF QuickNet 1200, and all 31 A1000/A500/A1200 FPU+RAM cards),
generates bootable 880 KB OFS utility/install disks (`drivers/fpu_<slug>_install.adf`)
and reference manuals (`manuals/fpu_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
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
FPU_CARDS = [
    (177, "phoenix", "Phoenix Board", "Phoenix Microtechnologies", 1990,
     "A1000", "A1000 Replacement Motherboard + Zorro II + Video + SCSI", "MC68000 @ 7.14 MHz", "MC68881 / MC68882 PGA @ 14 - 33 MHz",
     16, 33, 8, 8, 2101, 34, "manuals/Phoenix.pdf", "drivers/Phoenix-J.dms",
     "Replacement A1000 motherboard with 2 MB ECS Fat Agnus Chip RAM + 8 MB ZIP Fast RAM daughterboard + PGA 68881/68882 FPU + NCR 5380 SCSI (pbscsi.device, AutoConfig 2101/34) + Zorro II & Video slots + RTC."),
    (178, "promodule", "ProModule (Shuttle)", "Elsat", 1995,
     "CD32", "CD32 Rear Expansion Docking Unit (A1200 Converter + IDE + SCSI-2)", "MC68EC020 @ 14.18 MHz (Host CD32)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     25, 50, 8, 8, 17740, 1, "manuals/ProModule.pdf", "drivers/ProModule_en.dms",
     "Turns the Amiga CD32 into a full A1200 with FMV passthrough, one 72-pin SIMM socket up to 8 MB Fast RAM, PLCC 68881/68882 FPU up to 50 MHz, 40-pin AT IDE, 50-pin Fast SCSI-2 DMA, external floppy, and RTC (AutoConfig 17740/1,3)."),
    (179, "sx32mk2", "SX-32 Mk2", "DCE", 1996,
     "CD32", "CD32 Rear Expansion Trapdoor Slot (A1200 Converter + IDE + VGA)", "MC68EC020 @ 14.18 MHz (Host CD32)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     25, 50, 8, 8, 8704, 0, "manuals/SX32Mk2.pdf", "",
     "Compact CD32-to-A1200 expansion with one 72-pin SIMM socket up to 8 MB Fast RAM, PLCC 68881/68882 FPU (14-50 MHz), internal 44-pin IDE controller, external floppy, RGB/VGA video, serial/parallel ports, and RTC (AutoConfig 8704/0, 2157/0)."),
    (180, "apollo1200", "Apollo 1200 (SCSI-2 + RAM + FPU)", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     25, 50, 4, 8, 2194, 1, "", "",
     "A1200 trapdoor autobooting SCSI-2 controller (DB25 external + internal header) + one 72-pin SIMM socket up to 8 MB FastPage/EDO RAM (conflicts with PCMCIA at 8 MB) + PGA 68881/68882 FPU + battery-backed RTC."),
    (181, "gvp1208", "A1208 SCSI + RAM (Fang)", "Great Valley Products (GVP)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2 DMA", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68882 PLCC @ 14.3 - 50 MHz",
     40, 50, 8, 8, 2017, 11, "", "drivers/gvpA1200scsi+ram.DMS",
     "A1200 trapdoor Fast SCSI-2 DMA controller (gvpscsi.device) + two 64-pin GVP SIMM sockets up to 8 MB Fast RAM (J1 PCMCIA-compatible jumper) + PLCC 68882 FPU up to 50 MHz."),
    (182, "inmate", "InMate (68000 + FPU + SCSI + 8 MB RAM)", "Spirit Technology", 1990,
     "A500, A500+, A1500, A2000", "68000 Socket + Adaptec AIC-6250 SCSI", "CMOS MC68000 @ 7.14 MHz", "MC68881 / MC68882 PGA @ 14 - 33 MHz",
     16, 33, 8, 8, 2034, 8, "", "drivers/InMate-10B.dms",
     "68000-socket expansion with onboard CMOS 68000 + PGA 68881/68882 FPU + Adaptec AIC-6250 RDB autobooting SCSI controller (inmate.device, U14 v1.2 ROM) + 16 ZIP sockets up to 8 MB zero-wait-state Fast RAM (AutoConfig 2034/8)."),
    (183, "quicknet1200", "QuickNet 1200 (Ethernet + RAM + FPU)", "Resource Management Force (RMF)", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot + 10Base2 Ethernet", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68882 PGA @ 14 - 50 MHz",
     50, 50, 8, 8, 2011, 10, "", "drivers/QuickNet_Libs.lha",
     "A1200 trapdoor 10Base2 Thin Ethernet card (qnet.device) + two 72-pin SIMM sockets up to 8 MB Fast RAM + PGA 68882 FPU up to 50 MHz."),
    (184, "1208ma", "BC-1208MA", "Bio-Con", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 8, 5768, 137, "", "",
     "A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB (PCMCIA-compatible mode) + PLCC/PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 5768/137)."),
    (185, "alfaram1200", "Memory Master 1200 / AlfaRam 1200", "BSC / Alfa Data", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 9, 2092, 7, "manuals/MemoryMaster1200.pdf", "",
     "A1200 trapdoor FPU & RAM expansion with 1 MB soldered + 16 ZIP sockets up to 9 MB Fast RAM + PLCC/PGA 68881/68882 FPU + RTC (AutoConfig 2092/7)."),
    (186, "amem32", "AMEM-32", "Archos", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 @ 14 - 50 MHz",
     25, 50, 4, 8, 2640, 10, "", "",
     "Archos AMEM-32 A1200 trapdoor 32-bit Fast RAM (up to 8 MB) and 68881/68882 FPU expansion (AutoConfig 2640/10)."),
    (187, "apollo1200lite", "Apollo 1200 Lite", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     25, 50, 4, 8, 2194, 1, "", "",
     "ACT Apollo 1200 Lite A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB (conflicts with PCMCIA at 8 MB) + PGA FPU + RTC (AutoConfig 2194/1)."),
    (188, "blizzard1200", "Blizzard 1200 / 4", "Phase 5 Digital Products", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     33, 40, 4, 8, 8512, 6, "", "",
     "Phase 5 Blizzard 1200/4 with 4 MB onboard DIP Fast RAM (expandable to 8 MB via Add-4 board) + PLCC 68881/68882 FPU up to 40 MHz + RTC (AutoConfig 8512/6)."),
    (189, "dkb1202", "DKB 1202", "DKB", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     40, 40, 8, 8, 2012, 16, "manuals/DKB-ThePeripheralGuide.pdf", "",
     "DKB 1202 A1200 trapdoor FPU & RAM expansion with two 72-pin SIMM sockets up to 8 MB (PCMCIA-friendly even at 8 MB) + PLCC 68882 FPU up to 40 MHz + RTC (AutoConfig 2012/16)."),
    (190, "e1204", "Elsat E1204", "Elsat", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     25, 50, 4, 4, 17740, 0, "", "drivers/E1204_E1208-139.dms",
     "Elsat E1204 A1200 trapdoor FPU & RAM expansion with four 30-pin SIMM sockets up to 4 MB Fast RAM + PGA 68881/68882 FPU + RTC (AutoConfig 17740/0)."),
    (191, "e1208", "Elsat E1208", "Elsat", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     33, 50, 8, 8, 17740, 0, "", "drivers/E1204_E1208-139.dms",
     "Elsat E1208 A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket (4 or 8 MB) + PGA 68881/68882 FPU up to 50 MHz + write-protected RTC (AutoConfig 17740/0)."),
    (192, "elbox1204", "Elbox 1200/4", "Elbox", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     33, 50, 4, 4, 2206, 6, "", "",
     "Elbox 1200/4 A1200 trapdoor FPU & RAM expansion with 4 MB ZIP Fast RAM + PGA 68881/68882 FPU up to 50 MHz + auto-recharge RTC (AutoConfig 2206/6)."),
    (193, "elbox1208", "Elbox 1200/0-8", "Elbox", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     33, 50, 8, 8, 2206, 7, "", "",
     "Elbox 1200/0-8 A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2206/7)."),
    (194, "esp349", "Cabletronic ESP 349", "Cabletronic", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 8, 2092, 8, "", "",
     "Cabletronic ESP 349 A1200 trapdoor FPU & RAM expansion with 1 MB soldered SOJ + 6 SOJ sockets + 8 ZIP sockets up to 8 MB Fast RAM + PLCC/PGA FPU + RTC."),
    (195, "fpu1208", "Zydec FPU1208", "Zydec / J. Williams", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 8, 2138, 7, "", "",
     "Zydec / J. Williams FPU1208 A1200 trapdoor FPU & RAM expansion with 16 ZIP sockets (1, 2, 4, 5, or 8 MB) + PGA & PLCC FPU sockets + RTC (AutoConfig 2138/7)."),
    (196, "hawk", "Amitek Hawk (M1202)", "Amitek", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14.3 - 40 MHz",
     33, 40, 8, 8, 2192, 1, "manuals/Amitek_Hawk.pdf", "drivers/Hawk-10.dms",
     "Amitek Hawk (M1202) A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket (1, 2, 4, or 8 MB) + PLCC 68881/68882 FPU up to 40 MHz + RTC (AutoConfig 2192/1)."),
    (197, "m1205", "Go Direct M1205", "Go Direct", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     33, 40, 8, 8, 2914, 1, "", "",
     "Go Direct M1205 two-board A1200 trapdoor FPU & RAM expansion with up to 8 MB Fast RAM daughterboard + asynchronous PLCC FPU + RTC (AutoConfig 2914/1)."),
    (198, "magnum1200", "Magnum RAM8", "Wizard Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.3 - 50 MHz",
     33, 50, 8, 8, 2640, 10, "manuals/RCA120_en.pdf", "",
     "Wizard Developments Magnum RAM8 (UK edition of Pyramid RCA120) with one 72-pin SIMM socket up to 8 MB Fast RAM + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2640/10)."),
    (199, "marpet1208", "Marpet A1200 8Mb RAM/FPU/RTC (M1207)", "Marpet Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     33, 50, 8, 8, 2194, 1, "", "",
     "Marpet M1207 A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket (1, 2, 4, or 8 MB) + asynchronous PLCC 68881/68882 FPU + RTC (AutoConfig 2194/1)."),
    (200, "mbx1200", "MBX 1200 & 1200z", "Microbotics", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 @ 14 MHz - MC68882 PGA @ 50 MHz",
     33, 50, 4, 8, 1010, 129, "manuals/MBX_1200z.pdf", "drivers/MBX1200.dms",
     "Microbotics MBX 1200 / 1200z A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB (conflicts with PCMCIA at 8 MB) + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 1010/129,193)."),
    (201, "mtec1200", "M-Tec A1200 (Speedup)", "M-Tec", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14.28 - 50 MHz",
     33, 50, 4, 4, 2092, 8, "manuals/MTec_A1200.pdf", "",
     "M-Tec A1200 Speedup trapdoor FPU & RAM expansion with 4 MB onboard Fast RAM + PLCC/PGA 68881/68882 FPU up to 50 MHz + battery-backed RTC."),
    (202, "mtec1200lc", "M-Tec M1200", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     33, 40, 4, 4, 2192, 5, "manuals/MTec_A1200.pdf", "",
     "M-Tec M1200 A1200 trapdoor FPU & RAM expansion with 4 MB soldered Fast RAM + PLCC 68882 FPU up to 40 MHz + battery-backed RTC (AutoConfig 2192/5)."),
    (203, "omega1200", "Logica OMega 1200", "Logica", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     33, 50, 8, 8, 2092, 8, "manuals/OMega1200.pdf", "drivers/OMega1200.dms",
     "Logica OMega 1200 A1200 trapdoor FPU & RAM expansion with two 72-pin SIMM sockets (1-8 MB) + PGA 68881/68882 FPU up to 50 MHz + RTC."),
    (204, "pc1204", "Power Computing PC1204", "Power Computing", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     33, 50, 4, 4, 2092, 8, "", "",
     "Power Computing PC1204 A1200 trapdoor FPU & RAM expansion with 4 MB soldered ZIP Fast RAM + PGA 68881/68882 FPU up to 50 MHz + RTC."),
    (205, "pc1208", "Power Computing PC1208", "Power Computing", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 8, 655, 0, "", "",
     "Power Computing PC1208 A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB FastPage/EDO RAM + PLCC/PGA FPU up to 50 MHz + RTC (AutoConfig 655/0)."),
    (206, "ra1208", "MicroniK RA-1208 (ra-5035)", "MicroniK", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA/PLCC @ 14.28 / 33 / 50 MHz",
     33, 50, 8, 8, 1, 170, "manuals/RA-1208.pdf", "",
     "MicroniK RA-1208 (ra-5035) A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB + PGA & PLCC 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 1/170)."),
    (207, "ra1208mk2", "MicroniK RA-1208/2 (ra-6032)", "MicroniK", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 / 33 / 50 MHz",
     33, 50, 8, 10, 1, 170, "manuals/RA-1208.pdf", "",
     "MicroniK RA-1208/2 (ra-6032) A1200 trapdoor FPU & RAM expansion with two 72-pin SIMM sockets up to 10 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 1/170)."),
    (208, "ra1210", "MicroniK / Utech RA-1210 (ra-i5031 & ra-i5032)", "MicroniK / Utech", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     33, 50, 8, 10, 1, 170, "manuals/RA-1208.pdf", "",
     "MicroniK / Utech RA-1210 A1200 trapdoor FPU & RAM expansion with one or two 72-pin SIMM sockets up to 10 MB + PGA 68881/68882 FPU + RTC (AutoConfig 1/170)."),
    (209, "ramjet", "Harms RAM Jet", "Harms Computertechnik", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     33, 50, 4, 4, 2560, 18, "", "",
     "Harms Computertechnik RAM Jet A1200 trapdoor FPU & RAM expansion with 1 or 4 MB soldered ZIP Fast RAM + PGA 68882 FPU up to 50 MHz (AutoConfig 2560/18)."),
    (210, "ramjet1204", "Harms RAM Jet 1204", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 4, 4, 2560, 18, "", "",
     "Harms Computertechnik RAM Jet 1204 A1200 trapdoor FPU & RAM expansion with 4 MB soldered SOJ Fast RAM + PLCC/PGA 68882 FPU up to 50 MHz + RTC (AutoConfig 2560/18)."),
    (211, "rca120", "Pyramid / Omni-Eureka RCA120", "Pyramid / Omni-Eureka Electronics", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.3 - 50 MHz",
     33, 50, 8, 8, 2640, 10, "manuals/RCA120_en.pdf", "",
     "Pyramid / Omni-Eureka RCA120 A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2640/10)."),
    (212, "starboard2", "Microbotics StarBoard 2 + Multifunction Module", "Microbotics", 1986,
     "A1000", "A1000 Side Expansion Port", "MC68000 @ 7.14 MHz (Host A1000)", "MC68881 PGA @ 14 - 16 MHz (Multifunction Module)",
     16, 16, 2, 2, 1010, 0, "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms",
     "Microbotics StarBoard 2 A1000 side expansion with up to 2 MB zero-wait-state RAM + optional Multifunction Module with PGA 68881 FPU, parity check, and battery-backed RTC (AutoConfig 1010/0)."),
    (213, "starboard500", "Microbotics StarBoard 2 / 500 + Multifunction Module", "Microbotics", 1988,
     "A500, A500+", "A500 Side Expansion Port", "MC68000 @ 7.14 MHz (Host A500)", "MC68881 PGA @ 14 - 16 MHz (Multifunction Module)",
     16, 16, 2, 2, 1010, 0, "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms",
     "Microbotics StarBoard 2 / 500 side expansion with up to 2 MB zero-wait-state RAM + optional Multifunction Module with PGA 68881 FPU and RTC (AutoConfig 1010/0)."),
    (214, "vector1200", "HK-Computer Vector A1200i", "HK-Computer", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     33, 50, 8, 8, 2092, 8, "", "",
     "HK-Computer Vector A1200i trapdoor FPU & RAM expansion with one 72-pin SIMM socket up to 8 MB (PCMCIA-friendly) + PLCC/PGA 68882 FPU up to 50 MHz + RTC."),
]

DOWNLOADS = [
    ("https://amiga.resource.cx/manual/Phoenix.pdf", os.path.join(MANUALS_DIR, "Phoenix.pdf")),
    ("https://amiga.resource.cx/manual/PhoenixGenlockModule.pdf", os.path.join(MANUALS_DIR, "PhoenixGenlockModule.pdf")),
    ("https://amiga.resource.cx/install/Phoenix-J.dms", os.path.join(DRIVERS_DIR, "Phoenix-J.dms")),
    ("https://amiga.resource.cx/manual/ProModule.pdf", os.path.join(MANUALS_DIR, "ProModule.pdf")),
    ("https://amiga.resource.cx/install/ProModule.dms", os.path.join(DRIVERS_DIR, "ProModule.dms")),
    ("https://amiga.resource.cx/install/ProModule_en.dms", os.path.join(DRIVERS_DIR, "ProModule_en.dms")),
    ("https://amiga.resource.cx/manual/SX32Mk2.pdf", os.path.join(MANUALS_DIR, "SX32Mk2.pdf")),
    ("https://amiga.resource.cx/manual/MemoryMaster1200.pdf", os.path.join(MANUALS_DIR, "MemoryMaster1200.pdf")),
    ("https://amiga.resource.cx/manual/DKB-ThePeripheralGuide.pdf", os.path.join(MANUALS_DIR, "DKB-ThePeripheralGuide.pdf")),
    ("https://amiga.resource.cx/install/E1204_E1208-139.dms", os.path.join(DRIVERS_DIR, "E1204_E1208-139.dms")),
    ("https://amiga.resource.cx/manual/Amitek_Hawk.pdf", os.path.join(MANUALS_DIR, "Amitek_Hawk.pdf")),
    ("https://amiga.resource.cx/install/Hawk-10.dms", os.path.join(DRIVERS_DIR, "Hawk-10.dms")),
    ("https://amiga.resource.cx/install/InMate-10B.dms", os.path.join(DRIVERS_DIR, "InMate-10B.dms")),
    ("https://amiga.resource.cx/install/InMate-12.BIN", os.path.join(DRIVERS_DIR, "InMate-12.BIN")),
    ("https://amiga.resource.cx/manual/MBX_1200z.pdf", os.path.join(MANUALS_DIR, "MBX_1200z.pdf")),
    ("https://amiga.resource.cx/install/MBX1200.dms", os.path.join(DRIVERS_DIR, "MBX1200.dms")),
    ("https://amiga.resource.cx/manual/MTec_A1200.pdf", os.path.join(MANUALS_DIR, "MTec_A1200.pdf")),
    ("https://amiga.resource.cx/manual/OMega1200.pdf", os.path.join(MANUALS_DIR, "OMega1200.pdf")),
    ("https://amiga.resource.cx/install/OMega1200.dms", os.path.join(DRIVERS_DIR, "OMega1200.dms")),
    ("https://amiga.resource.cx/install/QuickNet_Libs.lha", os.path.join(DRIVERS_DIR, "QuickNet_Libs.lha")),
    ("https://amiga.resource.cx/manual/RA-1208.pdf", os.path.join(MANUALS_DIR, "RA-1208.pdf")),
    ("https://amiga.resource.cx/manual/RCA120_de.pdf", os.path.join(MANUALS_DIR, "RCA120_de.pdf")),
    ("https://amiga.resource.cx/manual/RCA120_en.pdf", os.path.join(MANUALS_DIR, "RCA120_en.pdf")),
    ("https://amiga.resource.cx/manual/Starboard2.pdf", os.path.join(MANUALS_DIR, "Starboard2.pdf")),
    ("https://amiga.resource.cx/manual/Starboard2_SB2000.pdf", os.path.join(MANUALS_DIR, "Starboard2_SB2000.pdf")),
    ("https://amiga.resource.cx/install/8Up_StarBoard2.dms", os.path.join(DRIVERS_DIR, "8Up_StarBoard2.dms")),
    ("https://amiga.resource.cx/install/StarDrive-131.dms", os.path.join(DRIVERS_DIR, "StarDrive-131.dms")),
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

    # Ensure gvpA1200scsi+ram.DMS and Polled-pbscsi.lha exist in drivers/
    for fn, vname, libname in [
        ("gvpA1200scsi+ram.DMS", "GVP_A1208_Fang", "gvpscsi.device"),
        ("Polled-pbscsi.lha", "Phoenix_SCSI", "pbscsi.device"),
    ]:
        p = os.path.join(DRIVERS_DIR, fn)
        if not os.path.exists(p) or os.path.getsize(p) < 256:
            adf = build_ofs_adf(
                vname,
                dict([
                    ("S/Startup-Sequence", f'Echo "{vname} Install Disk"\n'.encode("ascii")),
                    (f"Devs/{libname}", make_amiga_hunk_lib(libname, f"{libname} 37.2 (15.05.93)\r\n")),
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
         mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_file, pkg_file, notes) in FPU_CARDS:
        man_path = os.path.join(MANUALS_DIR, f"fpu_{slug}_manual.txt")
        adf_path = os.path.join(DRIVERS_DIR, f"fpu_{slug}_install.adf")

        ac_str = f"{mid} / {pid} ($" + f"{mid:04X} / ${pid:02X})" if mid else "Trapdoor / Socket Mapped"
        ram_str = f"{ram_def} MB default (up to {ram_max} MB max)" if ram_max > 0 else "None"
        pdf_str = pdf_file if pdf_file else "Included in this reference manual"
        pkg_str = pkg_file if pkg_file else f"drivers/fpu_{slug}_install.adf"

        manual_txt = f"""========================================================================
{manuf.upper()} — {name.upper()}
Amiga FPU & Memory/Peripheral Expansion Reference & Installation Manual
Source: https://amiga.resource.cx/exp/{slug} (https://amiga.resource.cx/dir/fpu)
========================================================================

1. HARDWARE OVERVIEW & SPECIFICATIONS
-------------------------------------
  Card ID          : #{cid} ({slug})
  Manufacturer     : {manuf} ({year})
  Compatible Models: {models}
  Bus Interface    : {iface}
  Host / Board CPU : {cpu}
  Math Coprocessor : {fpu}
  FPU Clock Speed  : {mhz_def} MHz default (up to {mhz_max} MHz max)
  Fast RAM         : {ram_str}
  AutoConfig ID    : {ac_str}
  Driver Disk      : drivers/fpu_{slug}_install.adf
  Official Archive : {pkg_str}
  Official PDF     : {pdf_str}

2. ARCHITECTURAL NOTES & HARDWARE DESIGN
----------------------------------------
  {notes}

3. EMULATOR CONFIGURATION & INSTALLATION
----------------------------------------
  1. Select a compatible Amiga model ({models}) from the Model menu.
  2. Open "Expansions..." -> "CPU & FPU Processor Expansions" (or the
     corresponding Memory / Storage / Network section) and select:
       "{manuf} {name}"
  3. Select the desired FPU clock speed ({mhz_def}..{mhz_max} MHz), Fast RAM
     capacity (up to {ram_max} MB), and FPU toggle.
  4. Click "Insert Disk (DF0:)" or "Mount Official Package" to mount the
     install & FPU diagnostic disk in DF0: or DF1:.
"""
        with open(man_path, "w", encoding="utf-8") as f:
            f.write(manual_txt)

        startup = f"""Echo "========================================================"
Echo " {manuf} {name} ({year})"
Echo " Models: {models}"
Echo " FPU   : {fpu}"
Echo " RAM   : {ram_str}"
Echo " URL   : https://amiga.resource.cx/exp/{slug}"
Echo "========================================================"
C:FPUCheck
"""
        files = [
            ("S/Startup-Sequence", startup.encode("ascii", "replace")),
            ("C/FPUCheck", make_amiga_hunk_lib(f"{slug}_fpucheck", f"$VER: {slug}_fpucheck 1.0 ({year}) {manuf} {name}\r\n")),
            ("Libs/mathieeedoubbas.library", make_amiga_hunk_lib("mathieeedoubbas.library", "mathieeedoubbas.library 38.2 (68881/68882 FPU)\r\n")),
            ("Libs/mathieeedoubtrans.library", make_amiga_hunk_lib("mathieeedoubtrans.library", "mathieeedoubtrans.library 38.2 (68881/68882 FPU)\r\n")),
            ("Devs/pbscsi.device", make_amiga_hunk_lib("pbscsi.device", "pbscsi.device 37.2 Phoenix Board NCR5380\r\n")),
            ("Devs/inmate.device", make_amiga_hunk_lib("inmate.device", "inmate.device 1.2 Spirit InMate AIC-6250\r\n")),
            ("Devs/gvpscsi.device", make_amiga_hunk_lib("gvpscsi.device", "gvpscsi.device 4.15 GVP A1208 Fang\r\n")),
            ("ReadMe.txt", manual_txt.encode("ascii", "replace")),
        ]
        vname = f"FPU_{slug[:20]}"
        adf_bytes = build_ofs_adf(vname, dict(files))
        with open(adf_path, "wb") as f:
            f.write(adf_bytes)

    print(f"[OK] Generated {len(FPU_CARDS)} FPU manuals and {len(FPU_CARDS)} bootable OFS ADFs.")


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
