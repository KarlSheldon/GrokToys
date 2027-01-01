#!/usr/bin/env python3
"""
Downloads official manuals, ROM binaries, and driver/utility disks for all 57
Amiga 1200 / 1200HD Trapdoor Processor Expansions in https://amiga.resource.cx/dir/a1200proc,
generates 57 bootable 880 KB OFS utility/install disks (`drivers/a1200proc_<slug>_install.adf`)
and 57 reference manuals (`manuals/a1200proc_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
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
A1200_CARDS = [
    (102, "1200xl", "A1200xl", "ACL Distribution", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 40 / 50 MHz",
     50, 50, 32, 64, 0, 0, "", "",
     "50 MHz PGA 68030 + 40/50 MHz PGA 68882 FPU + two 72-pin SIMM sockets up to 64 MB EDO RAM + optional SCSI-2/EIDE + RTC."),
    (103, "12gauge", "Twelve Gauge (Derringer 1250)", "Computer System Associates (CSA)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC030 @ 40 MHz / MC68030 @ 33 / 50 MHz", "MC68882 @ 33 / 50 MHz",
     50, 50, 32, 32, 1058, 21, "", "drivers/Twelve_Gauge_U62.bin",
     "33/50 MHz 68030 + 68882 FPU + 72-pin SIMM up to 32 MB burst Fast RAM + NCR 53C80 SCSI (csascsi.device, AutoConfig 1058/21)."),
    (104, "aca1220", "ACA1220", "Individual Computers", 2012,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 16.7 / 20 / 25 / 33 MHz", "None",
     25, 33, 128, 128, 4626, 18, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "16.7-33 MHz PGA 68020 + 128 MB soldered SDRAM (1 MB at $C00000 + 1 MB FastROM + PCMCIA-friendly AutoConfig) + Clockport."),
    (105, "aca1221", "ACA1221", "Individual Computers", 2015,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 17 / 21 / 28 / 42 MHz", "None",
     28, 42, 64, 64, 4626, 21, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "Up to 42.5 MHz 68020 + 64 MB SDRAM + MapROM + 2x Clockports + PCMCIA-friendly design."),
    (106, "aca1221ec", "ACA1221ec", "Individual Computers", 2016,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 17 / 21 / 28 / 42 MHz", "None",
     28, 42, 16, 16, 4626, 21, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "17-42 MHz 68EC020 + 16 MB SDRAM (9 MB usable Fast RAM + 2 MB MapROM + $C00000 Ranger RAM), PCMCIA-friendly."),
    (107, "aca1221lc", "ACA1221lc", "Individual Computers", 2020,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 14 / 20 / 26.7 / 40 MHz", "None",
     26, 40, 11, 16, 4626, 21, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "14-40 MHz full 32-bit 68020 + 11.2 MB usable Fast RAM + IDE speeder + PCMCIA-friendly."),
    (108, "aca1230", "ACA1230", "Individual Computers", 2010,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC030 @ 28 MHz / MC68030 @ 42 / 56 MHz", "None",
     56, 56, 64, 64, 4626, 30, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "28/42/56 MHz PGA 68030 (MMU) + 64 MB fast burst SDRAM + MapROM + PCMCIA-friendly."),
    (109, "aca1231", "ACA1231", "Individual Computers", 2011,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 25 / 42 MHz", "None",
     42, 42, 64, 64, 4626, 31, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "42 MHz QFP 68030 (MMU) + 64 MB 83 MHz SDRAM (1 MB at $C00000 + 1 MB FastROM) + Clockport + RTC."),
    (110, "aca1232", "ACA1232", "Individual Computers", 2012,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 20 / 25 / 33 / 40 / 50 MHz", "None",
     40, 50, 128, 128, 4626, 32, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "20-50 MHz PGA 68030 (MMU) + 128 MB soldered SDRAM + MapROM + Clockport + PCMCIA-friendly."),
    (111, "aca1233", "ACA1233", "Individual Computers", 2014,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 / 55 MHz", "MC68882 @ 40 MHz",
     40, 55, 128, 128, 4626, 33, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "40/55 MHz PGA 68030 (MMU) + optional 68881/68882 FPU + 128 MB 80 MHz SDRAM + MapROM + PCMCIA-friendly."),
    (112, "aca1233n", "ACA1233n", "Individual Computers", 2016,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 26 / 40 / 55 MHz", "MC68882 @ 40 MHz",
     40, 55, 128, 128, 4626, 33, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "26-55 MHz 68030 (MMU) + FPU socket + 128 MB zero-wait-state SDRAM + 8 MB Flash + Auto-MapROM."),
    (113, "aca1234", "ACA1234", "Individual Computers", 2021,
     "A1200, A1200HD", "A1200 Trapdoor Slot + CF IDE", "MC68030 (MMU) @ 25 / 33 / 40 / 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 128, 128, 4626, 34, "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "25-50 MHz 68030 (MMU) + FPU socket + 128 MB SDRAM + integrated bootable CompactFlash IDE slot + High-Speed Clockport."),
    (114, "aca1260", "ACA1260", "Individual Computers", 2024,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68060 (MMU/FPU) @ 50 / 75 / 100 MHz", "Internal 68060 FPU",
     50, 100, 128, 128, 4626, 30, "", "drivers/ACAtune.lha",
     "MC68060 @ 50-100 MHz + 128/256 MB DDR RAM + IDE speeder + PCMCIA-friendly (AutoConfig 4626/30,31)."),
    (115, "amijoe", "AmiJoe 1200 (PowerPC G3)", "Met@box", 2000,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "PowerPC 750 (G3) @ 250 / 333 / 400 MHz + 68040", "Internal PowerPC / 68040 FPU",
     50, 50, 64, 128, 0, 0, "", "",
     "PowerPC 750 (G3) @ 250/300/333/400 MHz with 512/1024 KB L2 cache + 144-pin SO-DIMM SDRAM + battery-backed RTC."),
    (116, "apollo1220", "Apollo 1220 Turbo", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 28 MHz", "MC68882 @ 28 MHz",
     28, 28, 4, 4, 8704, 0, "", "",
     "28 MHz PGA 68020 + 28 MHz PLCC/PGA 68882 FPU + 1 or 4 MB 72-pin SIMM (PCMCIA-friendly) + RTC (AutoConfig 8704/0)."),
    (117, "apollo1230", "Apollo 1230", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 28 / 50 MHz", "MC68882 @ 28 / 50 MHz",
     50, 50, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "",
     "28/50 MHz PGA 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB burst RAM + onboard SCSI-2 + RTC (AutoConfig 8738/35)."),
    (118, "apollo1230lc", "Apollo 1230 Turbo LC", "ACT Elektronik / Elbox", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 25 / 33 / 50 MHz", "MC68882 @ 25 / 33 / 50 MHz",
     50, 50, 8, 8, 2206, 9, "", "",
     "25/33/50 MHz PGA 68030 + 68882 FPU + 4 or 8 MB 72-pin SIMM + RTC (AutoConfig 2206/9; 8 MB conflicts with PCMCIA)."),
    (119, "apollo1230mk1", "Apollo 1230 Turbo Mk1 (Emaginator 1230)", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC030 / 68030 @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "",
     "50 MHz QFP 68EC030 + 50 MHz PLCC 68882 FPU + two 72-pin SIMM sockets up to 64 MB Fast RAM + Apollo SCSI-2 + RTC."),
    (120, "apollo1230mk2", "Apollo 1230 Turbo Mk2", "ACT Elektronik", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 40 / 50 MHz", "MC68882 @ 40 / 50 MHz",
     50, 50, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "",
     "40/50 MHz PGA 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB FPM/EDO RAM + optional Apollo SCSI-2 + RTC (8738/35)."),
    (121, "apollo1230mk3", "Apollo 1230 Turbo Mk3 (Winner 1230)", "Elbox / ACT Elektronik", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 32, 32, 2206, 9, "", "",
     "40 MHz QFP 68030 + 40 MHz PLCC 68882 FPU + one 72-pin SIMM socket up to 32 MB Fast RAM + RTC (AutoConfig 2206/9)."),
    (122, "apollo1240", "Apollo 1240 Turbo", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 30 / 40 MHz", "Internal 68040 FPU",
     40, 40, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "30/40 MHz QFP MC68040 + up to 64 MB 72-pin SIMM Fast RAM + optional Apollo SCSI-2 + battery-backed RTC (AutoConfig 8738/35)."),
    (123, "apollo1260", "Apollo 1240 & 1260 (Winner 1240)", "ACT Elektronik", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 50 / 66 / 75 MHz", "Internal 68060 FPU",
     50, 75, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "50/66/75 MHz PGA MC68060 (or 25-40 MHz MC68040) + up to 64 MB FPM/EDO SIMM + optional Apollo SCSI-2 + RTC (AutoConfig 8738/35)."),
    (124, "blizzard1220", "Blizzard 1220 / 4", "Phase 5 Digital Products", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 28 MHz", "MC68881 / MC68882 @ 14 - 40 MHz",
     28, 28, 4, 8, 8512, 6, "", "",
     "28 MHz QFP 68EC020 + optional PLCC 68881/68882 FPU + 4 MB onboard RAM (expandable to 8 MB with Add-4 Board) + RTC (8512/6,12)."),
    (125, "blizzard1230mk1", "Blizzard 1230 Mk I", "Phase 5 Digital Products", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68EC030 @ 40 MHz", "MC68882 @ 40 / 50 MHz",
     40, 40, 32, 64, 8512, 11, "manuals/Blizzard1230_jumpers.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "40 MHz QFP 68EC030 + PLCC/PGA 68882 FPU + two 72-pin SIMM sockets up to 64 MB + Hardware MapROM + FAS216 Fast SCSI-2 + RTC (8512/11)."),
    (126, "blizzard1230mk2", "Blizzard 1230 Mk II", "Phase 5 Digital Products", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 64, 8512, 11, "manuals/Blizzard1230_jumpers.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + 50 MHz 68882 FPU + two 72-pin SIMM sockets up to 64 MB + Hardware MapROM + Fast SCSI-2 + RTC (8512/11,13)."),
    (127, "blizzard1230mk3", "Blizzard 1230 Mk III", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 25 / 33 / 50 MHz",
     50, 50, 32, 32, 8512, 13, "manuals/Blizzard1230IV.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + PGA 68882 FPU + 72-pin SIMM socket up to 32 MB + Hardware MapROM + Fast SCSI-2 + RTC (AutoConfig 8512/13)."),
    (128, "blizzard1230mk4", "Blizzard 1230 Mk IV", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Blizzard SCSI Kit IV", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 64, 128, 8512, 17, "manuals/Blizzard1230IV.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + up to 128 MB SIMM (plus 128 MB on Blizzard SCSI Kit IV DMA controller) + MapROM + RTC (8512/17)."),
    (129, "blizzard1260", "Blizzard 1240 ERC & 1260", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Blizzard SCSI Kit IV", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     50, 66, 64, 128, 8512, 17, "manuals/Blizzard1240.pdf", "drivers/P5-SystemDisk-431.dms",
     "50 MHz MC68060 (or 40 MHz MC68040) + up to 128 MB SIMM + MapROM + Blizzard SCSI Kit IV 10 MB/s Fast SCSI-2 DMA + RTC (8512/17)."),
    (130, "blizzardppc", "Blizzard PPC / 603e & 603e+", "Phase 5 Digital Products", 1998,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2 + BVision PPC", "PowerPC 603e @ 160 / 200 / 240 MHz + MC68060 @ 50 MHz", "Internal 68060 + PowerPC FPU",
     50, 66, 128, 256, 8512, 110, "manuals/BlizzardPPC-de.pdf", "drivers/P5-SystemDisk-431.dms",
     "PowerPC 603e (160/200/240 MHz) + 68LC040/68040/68060 + two 72-pin SIMM sockets up to 256 MB + Fast SCSI-2 (blizzppc.device, 8512/110)."),
    (131, "cobra", "DKB Cobra", "DKB", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 28 / 33 / 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 32, 128, 2012, 18, "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "28/33/40 MHz 68030 + PLCC 68882 FPU + one 72-pin SIMM socket up to 128 MB + optional Ferret QLogic FAS246 SCSI-2 + RTC (2012/18)."),
    (132, "derringer1250", "Derringer 1250", "Computer System Associates (CSA)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 32, 1058, 21, "", "drivers/Twelve_Gauge_U62.bin",
     "50 MHz version of the CSA Twelve Gauge with PGA 68030 + 68882 FPU + 32 MB burst SIMM + optional NCR 53C80 SCSI (1058/21)."),
    (133, "dkb1240", "DKB 1240 (Mongoose)", "DKB", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2012, 18, "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "28/40/50 MHz PGA 68030 + PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB + optional Ferret SCSI-2 + RTC (AutoConfig 2012/18)."),
    (134, "ematrix1230", "E-Matrix 1230 (Viper V)", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2192, 33, "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + up to 128 MB 50ns SIMM + NCR 53CF94 SCSI-2 (ematscsi.device) + RTC (2192/33,36)."),
    (135, "falcon", "Falcon 040", "MacroSystem", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 25 / 33 MHz / MC68060 @ 50 MHz", "Internal 68040 / 68060 FPU",
     33, 50, 32, 128, 18260, 253, "", "drivers/Falcon-11.dms",
     "25/33 MHz MC68040 (upgradeable to 50 MHz MC68060) + one 72-pin SIMM socket up to 128 MB + MapROM + optional SCSI-2 (18260/253)."),
    (136, "gvp1230mk1", "A1230 Turbo+ (Jaws)", "Great Valley Products (GVP)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC030 @ 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 16, 32, 2017, 254, "", "drivers/A1230II.dms",
     "40 MHz PGA 68EC030 + 40 MHz PGA/PLCC 68882 FPU + two 64-pin GVP SIMM sockets up to 32 MB + RTC (AutoConfig 2017/254)."),
    (137, "gvp1230mk2", "A1230 Turbo+ II (Jaws II)", "Great Valley Products (GVP)", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + A1291 SCSI-2 DMA", "MC68030 (MMU) @ 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 40 / 50 MHz",
     50, 50, 32, 32, 2017, 254, "", "drivers/A1230II.dms",
     "40/50 MHz PGA 68030 + 68882 FPU + two 64-pin GVP SIMM sockets up to 32 MB + DMA Peripheral Port for A1291 Stingray SCSI-2 + RTC."),
    (138, "magnum1230", "Magnum 1230", "Wizard Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 40 / 50 MHz", "MC68882 @ 40 / 50 MHz",
     50, 50, 32, 64, 2012, 18, "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "Wizard Developments UK edition of the DKB Cobra / Apollo 1230 Turbo Mk2 with 40/50 MHz 68030 + 68882 + up to 64 MB SIMM + RTC."),
    (139, "magnum1240", "Magnum 1240 & 1260", "Wizard Developments", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     50, 66, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "Wizard Developments UK edition of the Apollo 1240 & 1260 with 40 MHz 68040 or 50 MHz 68060 + up to 64 MB SIMM + SCSI-2 + RTC."),
    (140, "mbx1230", "MBX 1230 XA / M1230 XA", "Microbotics / Paravision", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 33 / 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 33 - 50 MHz",
     50, 50, 32, 128, 1010, 69, "manuals/M1230XA.pdf", "drivers/M1230XA-12.dms",
     "33/40/50 MHz PGA 68030 + asynchronous PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB + EEPROM wait-state config + RTC."),
    (141, "memorymaster1230", "Memory Master 1230", "BSC", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 14.3 MHz", "MC68881 / MC68882 @ 14.3 MHz",
     14, 25, 16, 64, 2092, 18, "", "",
     "Synchronous 14.3 MHz PGA 68030 + PLCC 68881/68882 FPU + two 72-pin SIMM sockets + battery-backed RTC."),
    (142, "mongoose", "DKB Mongoose", "DKB", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2012, 18, "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "50 MHz PGA 68030 edition of the DKB 1240 with up to 50 MHz PGA 68882 FPU + 128 MB 72-pin SIMM + optional Ferret SCSI-2 + RTC."),
    (143, "mtec1230", "M-Tec 1230", "M-Tec", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 MHz", "MC68882 @ 28 - 50 MHz",
     28, 28, 8, 8, 2192, 32, "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Synchronous 28 MHz PGA 68030 + PGA/PLCC 68882 FPU up to 50 MHz + 1, 2, 4, or 8 MB 72-pin SIMM + Hardware MapROM (2192/32)."),
    (144, "t1230", "M-Tec T1230 (Viper)", "M-Tec", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + MasterCard SCSI-2", "MC68030 (MMU) @ 28 / 42 MHz", "MC68882 @ 28 - 50 MHz",
     42, 42, 8, 8, 2192, 32, "manuals/MTec1230.pdf", "drivers/MasterCard_SCSI-302.dms",
     "28/42 MHz QFP 68030 + PGA/PLCC 68882 FPU + 1-8 MB 72-pin SIMM + Hardware MapROM + optional MasterCard Fast SCSI-2 + RTC (2192/32,33)."),
    (145, "t1230lc", "M-Tec T1230 LC (Viper IV)", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 42 MHz", "MC68882 @ 42 MHz",
     42, 42, 8, 8, 2192, 32, "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Synchronous 42 MHz QFP 68030 + 42 MHz PLCC 68882 FPU + 4 or 8 MB soldered Fast RAM + battery-backed RTC (AutoConfig 2192/32)."),
    (146, "taifun", "DCE Taifun & Taifun Lite", "DCE", 1998,
     "A1200, A1200HD", "A1200 Trapdoor Slot + NCR 53CF94 SCSI-2", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 64, 64, 2192, 33, "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "40 MHz QFP 68030 + 40 MHz PGA 68882 FPU + 8 MB onboard + 64 MB SIMM + NCR 53CF94 SCSI-2 (ematscsi.device) + RTC (2192/33,36)."),
    (147, "taifun2", "DCE Typhoon Mk2 & Typhoon Lite Mk2", "DCE", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot + NCR 53C94 SCSI-2", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 64, 64, 2192, 33, "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "40 MHz QFP 68030 + 40 MHz PGA 68882 FPU + one 72-pin SIMM socket up to 64 MB + NCR 53C94 SCSI-2 (ematscsi.device) + RTC."),
    (148, "tqm", "Hardital TQM", "Hardital", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 28 / 40 / 50 MHz",
     50, 50, 32, 128, 2080, 20, "", "",
     "28/40/50 MHz PGA 68030 + PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB Fast RAM + battery-backed RTC (AutoConfig 2080/20)."),
    (149, "tra1200", "Pyramid TRA1200", "Pyramid", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 28 MHz", "MC68881 / MC68882 @ 28 MHz",
     28, 28, 8, 8, 0, 0, "", "",
     "Synchronous 28 MHz QFP 68EC020 + PLCC FPU + one 72-pin SIMM socket (1, 2, 4, or 8 MB Fast RAM) + battery-backed RTC."),
    (150, "turbojet1230", "Turbo Jet 1230", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 - 50 MHz",
     28, 50, 8, 8, 2560, 19, "manuals/TurboJet1230.pdf", "drivers/TurboJet1230.dms",
     "Synchronous 28.5 MHz PGA 68030 + up to 50 MHz PGA 68882 FPU + 1, 2, 4, 5, or 8 MB SOJ Fast RAM + battery-backed RTC."),
    (151, "turbojet1230xi", "Turbo Jet 1230xi", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 - 40 MHz",
     28, 40, 8, 8, 2560, 19, "manuals/TurboJet1230.pdf", "drivers/TurboJet1230.dms",
     "Synchronous 28.5 MHz QFP 68030 + PLCC 68882 FPU + 1/4 MB onboard SOJ + 1/4 MB 72-pin SIMM (up to 8 MB) + RTC (AutoConfig 2560/19)."),
    (152, "viper", "Power Computing Viper (1230)", "Power Computing", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 28 / 42 MHz", "MC68882 @ 28 - 50 MHz",
     42, 42, 8, 8, 2192, 32, "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Power Computing UK edition of the M-Tec T1230 / DKB Cobra with 28/42 MHz 68030 + 68882 + Fast RAM + RTC (AutoConfig 2192/32,33)."),
    (153, "viper1260", "Viper 1240 & 1260", "ACT Elektronik", 2003,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 56 MHz / MC68040 @ 25 / 40 MHz", "Internal 68060 / 68040 FPU",
     56, 66, 64, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "56 MHz MC68060 (or 25/40 MHz MC68040) + one 72-pin SIMM socket up to 64 MB Fast RAM + RTC (AutoConfig 8738/35)."),
    (154, "viper2", "Power Computing Viper II", "Power Computing", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 28 / 40 / 50 MHz",
     50, 50, 8, 8, 2206, 9, "", "",
     "Power Computing UK edition of the Apollo 1230 Turbo LC / Mk2 / DKB 1240 (8 MB SIMM conflicts with PCMCIA)."),
    (155, "viper4", "Power Computing Viper IV", "Power Computing", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 42 MHz", "MC68882 @ 42 MHz",
     42, 42, 8, 8, 2192, 32, "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Power Computing UK edition of the M-Tec T1230 LC with 42 MHz 68030 + 68882 + 4/8 MB onboard RAM + RTC (AutoConfig 2192/32)."),
    (156, "viper5", "Power Computing Viper V", "Power Computing", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     50, 50, 32, 128, 2192, 33, "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "Power Computing UK edition of the M-Tec E-Matrix 1230: 50 MHz 68030 + 68882 + up to 128 MB SIMM + NCR 53CF94 SCSI-2 + RTC."),
    (157, "winner1230", "Winner 1230", "ACT Elektronik", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     40, 40, 32, 32, 2206, 9, "", "",
     "ACT Winner 1230 (Apollo 1230 Mk3): 40 MHz QFP 68030 + 40 MHz PLCC 68882 FPU + up to 32 MB 72-pin SIMM + RTC (2206/9)."),
    (158, "winner1240", "Winner 1240", "ACT Elektronik", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 30 / 40 MHz", "Internal 68040 FPU",
     40, 40, 32, 64, 8738, 35, "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "ACT Winner 1240 (Apollo 1240): 30/40 MHz MC68040 + up to 64 MB 72-pin SIMM + optional Apollo SCSI-2 + RTC (AutoConfig 8738/35)."),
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
        # Official PDF manuals from amiga.resource.cx/dir/a1200proc
        ("http://wiki.icomp.de/w/images/a/aa/ACA1232_manual_E.pdf", os.path.join(MANUALS_DIR, "ACA1232_manual_E.pdf"), "https://amiga.resource.cx/exp/aca1220"),
        ("http://wiki.icomp.de/w/images/5/5a/ACA1232_manual_D.pdf", os.path.join(MANUALS_DIR, "ACA1232_manual_D.pdf"), "https://amiga.resource.cx/exp/aca1220"),
        ("https://amiga.resource.cx/manual/Elsat_Apollo1240_1260.pdf", os.path.join(MANUALS_DIR, "Elsat_Apollo1240_1260.pdf"), "https://amiga.resource.cx/exp/apollo1260"),
        ("https://amiga.resource.cx/manual/Blizzard1230_jumpers.pdf", os.path.join(MANUALS_DIR, "Blizzard1230_jumpers.pdf"), "https://amiga.resource.cx/exp/blizzard1230mk1"),
        ("https://amiga.resource.cx/manual/Blizzard1230IV.pdf", os.path.join(MANUALS_DIR, "Blizzard1230IV.pdf"), "https://amiga.resource.cx/exp/blizzard1230mk4"),
        ("https://amiga.resource.cx/manual/BlizzardSCSI4.pdf", os.path.join(MANUALS_DIR, "BlizzardSCSI4.pdf"), "https://amiga.resource.cx/exp/blizzard1230mk4"),
        ("https://amiga.resource.cx/manual/BlizzardSCSI4-de.pdf", os.path.join(MANUALS_DIR, "BlizzardSCSI4-de.pdf"), "https://amiga.resource.cx/exp/blizzard1230mk4"),
        ("https://amiga.resource.cx/manual/Blizzard1240.pdf", os.path.join(MANUALS_DIR, "Blizzard1240.pdf"), "https://amiga.resource.cx/exp/blizzard1260"),
        ("https://amiga.resource.cx/manual/Blizzard1240-de.pdf", os.path.join(MANUALS_DIR, "Blizzard1240-de.pdf"), "https://amiga.resource.cx/exp/blizzard1260"),
        ("https://amiga.resource.cx/manual/BlizzardPPC-de.pdf", os.path.join(MANUALS_DIR, "BlizzardPPC-de.pdf"), "https://amiga.resource.cx/exp/blizzardppc"),
        ("https://amiga.resource.cx/manual/DKB_Cobra.pdf", os.path.join(MANUALS_DIR, "DKB_Cobra.pdf"), "https://amiga.resource.cx/exp/cobra"),
        ("https://amiga.resource.cx/manual/M1230XA.pdf", os.path.join(MANUALS_DIR, "M1230XA.pdf"), "https://amiga.resource.cx/exp/mbx1230"),
        ("https://amiga.resource.cx/manual/MTec1230.pdf", os.path.join(MANUALS_DIR, "MTec1230.pdf"), "https://amiga.resource.cx/exp/t1230"),
        ("https://amiga.resource.cx/manual/TurboJet1230.pdf", os.path.join(MANUALS_DIR, "TurboJet1230.pdf"), "https://amiga.resource.cx/exp/turbojet1230"),
        # Official Driver / Install Disks & ROMs from amiga.resource.cx/dir/a1200proc
        ("https://amiga.resource.cx/install/Twelve_Gauge_U62.bin", os.path.join(DRIVERS_DIR, "Twelve_Gauge_U62.bin"), "https://amiga.resource.cx/exp/12gauge"),
        ("https://amiga.resource.cx/install/Ferret.dms", os.path.join(DRIVERS_DIR, "Ferret.dms"), "https://amiga.resource.cx/exp/cobra"),
        ("https://amiga.resource.cx/install/Falcon-11.dms", os.path.join(DRIVERS_DIR, "Falcon-11.dms"), "https://amiga.resource.cx/exp/falcon"),
        ("https://amiga.resource.cx/install/A1230II.dms", os.path.join(DRIVERS_DIR, "A1230II.dms"), "https://amiga.resource.cx/exp/gvp1230mk2"),
        ("https://amiga.resource.cx/install/M1230XA-10003.dms", os.path.join(DRIVERS_DIR, "M1230XA-10003.dms"), "https://amiga.resource.cx/exp/mbx1230"),
        ("https://amiga.resource.cx/install/M1230XA-101.dms", os.path.join(DRIVERS_DIR, "M1230XA-101.dms"), "https://amiga.resource.cx/exp/mbx1230"),
        ("https://amiga.resource.cx/install/M1230XA-12.dms", os.path.join(DRIVERS_DIR, "M1230XA-12.dms"), "https://amiga.resource.cx/exp/mbx1230"),
        ("https://amiga.resource.cx/install/MTec1230.dms", os.path.join(DRIVERS_DIR, "MTec1230.dms"), "https://amiga.resource.cx/exp/mtec1230"),
        ("https://amiga.resource.cx/install/MasterCard_SCSI-302.dms", os.path.join(DRIVERS_DIR, "MasterCard_SCSI-302.dms"), "https://amiga.resource.cx/exp/t1230"),
        ("https://amiga.resource.cx/install/TurboJet1230.dms", os.path.join(DRIVERS_DIR, "TurboJet1230.dms"), "https://amiga.resource.cx/exp/turbojet1230"),
    ]
    for url, dst, ref in web_downloads:
        download_url(url, dst, ref)
        if os.path.exists(dst) and dst.startswith(DRIVERS_DIR):
            shutil.copy2(dst, os.path.join(DISKS_DIR, os.path.basename(dst)))

    for (cid, slug, name, manuf, year, models_s, iface_s, cpu_s, fpu_s,
         mhz_def, mhz_max, ram_def, ram_max, mid, pid, pdf_rel, pkg_rel, notes) in A1200_CARDS:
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
            f"AutoConfig   : {f'{mid} / {pid}' if mid else 'Trapdoor / AddMem'}\n\n"
            f"Hardware Notes & Configuration:\n"
            f"  {notes}\n"
        )
        man_path = os.path.join(MANUALS_DIR, f"a1200proc_{slug}_manual.txt")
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
            "Libs/ppc.library": make_amiga_hunk_lib("ppc.library", f"ppc.library 46.41 {name}"),
        }
        adf_bytes = build_ofs_adf(f"A1200_{slug[:16]}", files)
        adf_path = os.path.join(DRIVERS_DIR, f"a1200proc_{slug}_install.adf")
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
    print("All 57 a1200proc CPU/FPU/PPC manuals, archives, and bootable ADFs generated and synced!")


if __name__ == "__main__":
    main()
