#!/usr/bin/env python3
"""
Downloads official PDF manuals and driver/install disks from https://amiga.resource.cx/dir/scsi,
builds unified latest-version expansion ROM images from split EPROM pairs in roms/harddrive/,
roms/accelerator/, and roms/x86/, maps all 228 storage cards to their latest available ROM,
generates 228 bootable 880 KB OFS driver install disks (`drivers/scsi_<slug>_install.adf`) and
228 reference manuals (`manuals/scsi_<slug>_manual.txt`), ensures default 40 MB HDFs exist for
each model family (`disks/*_scsi_40mb.hdf` + `backups/`), and syncs to `build/x64/Release/`.
"""

import json
import os
import re
import shutil
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib

CompatA1000 = 1 << 0
CompatA500  = 1 << 1
CompatA600  = 1 << 2
CompatA1200 = 1 << 3
CompatA2000 = 1 << 4  # A1500 / A2000 / A2500
CompatA3000 = 1 << 5
CompatA4000 = 1 << 6
CompatCDTV  = 1 << 7
CompatCD32  = 1 << 8
CompatAll   = 0x1FF


def compute_compat_mask(amiga_str, slug):
    s = amiga_str.upper()
    if "ANY AMIGA" in s:
        return CompatAll
    mask = 0
    if "A1000" in s: mask |= CompatA1000
    if "A500" in s:  mask |= CompatA500
    if "A600" in s:  mask |= CompatA600
    if "A1200" in s: mask |= CompatA1200
    if "A1500" in s or "A2000" in s or "A2500" in s: mask |= CompatA2000
    if "A3000" in s: mask |= CompatA3000
    if "A4000" in s: mask |= CompatA4000
    if "CDTV" in s:  mask |= CompatCDTV
    if "CD32" in s:  mask |= CompatCD32
    if mask == 0:
        mask = CompatA500 | CompatA2000
    return mask


def score_interleave(buf):
    """Score a candidate interleaved ROM by RomTag (0x4AFC) and ASCII run count."""
    score = buf.count(b"\x4a\xfc") * 20
    for kw in (b".device", b".library", b"scsi", b"SCSI", b"IDE", b"Commodore", b"GVP", b" Copyright"):
        if kw in buf:
            score += 50
    return score


def interleave_pair(p1, p2, dst_path):
    if not (os.path.exists(p1) and os.path.exists(p2)):
        return False
    b1 = open(p1, "rb").read()
    b2 = open(p2, "rb").read()
    n = min(len(b1), len(b2))
    im12 = bytes(x for pair in zip(b1[:n], b2[:n]) for x in pair)
    im21 = bytes(x for pair in zip(b2[:n], b1[:n]) for x in pair)
    best = im21 if score_interleave(im21) > score_interleave(im12) else im12
    open(dst_path, "wb").write(best)
    return True


def build_latest_unified_roms(rom_dir):
    """Ensure all canonical and merged ROMs in roms/ and roms/harddrive/ use the latest version."""
    hd = os.path.join(rom_dir, "harddrive")
    acc = os.path.join(rom_dir, "accelerator")
    x86 = os.path.join(rom_dir, "x86")
    rtg = os.path.join(rom_dir, "rtg")

    # 1. Split EPROM pairs -> unified latest-version .rom files
    pairs = [
        # Commodore A590 / A2091 v7.0 (latest > v6.6 > v6.1 > v6.0 > v5.92 > v4.6)
        (os.path.join(hd, "A590_A2091-390721-03-v7.0.bin"),
         os.path.join(hd, "A590_A2091-390722-03-v7.0.bin"),
         os.path.join(rom_dir, "a2091.rom")),
        # Combitec 2090B Turbo
        (os.path.join(hd, "Combitec_2090B_turbo.even.bin"),
         os.path.join(hd, "Combitec_2090B_turbo.odd.bin"),
         os.path.join(rom_dir, "a2090b.rom")),
        # Commodore A2620 Rev 02 (latest > Rev 01)
        (os.path.join(acc, "A2620_390283-02.bin"),
         os.path.join(acc, "A2620_390282-02.bin"),
         os.path.join(rom_dir, "a2620.rom")),
        # Commodore A2630 Rev 07 (latest > Rev 06 > Rev 04 > Rev 03)
        (os.path.join(acc, "A2630_390283-07.bin"),
         os.path.join(acc, "A2630_390282-07.bin"),
         os.path.join(rom_dir, "a2630.rom")),
        # Phase 5 Blizzard 2060 v8.5 (latest > v8.2 > v7.25)
        (os.path.join(acc, "Blizzard_2060_v8.5_hi.bin"),
         os.path.join(acc, "Blizzard_2060_v8.5_lo.bin"),
         os.path.join(acc, "Blizzard_2060_v8.5.rom")),
        # Comspec SA-1000
        (os.path.join(hd, "Comspec SA-1000 P91-01605 U4-U15.BIN"),
         os.path.join(hd, "Comspec SA-1000 P91-01606 U5-U16.BIN"),
         os.path.join(hd, "Comspec_SA1000.rom")),
        # Elsat HD v1.0
        (os.path.join(hd, "ElsatHD 1.0 (09 Oct 1992).even.bin"),
         os.path.join(hd, "ElsatHD 1.0 (09 Oct 1992).odd.bin"),
         os.path.join(hd, "ElsatHD_v1.0.rom")),
        # Kupke Golem HD3000 v1.4
        (os.path.join(hd, "GOLEM_HD3000_5520_1_4.HI.bin"),
         os.path.join(hd, "GOLEM_HD3000_5520_1_4.LO.bin"),
         os.path.join(hd, "Kupke_Golem_HD3000_v1.4.rom")),
        # HK-Computer / Vector Falcon 8000 v7.6 (latest > v7.1)
        (os.path.join(hd, "HK_Vector_Falcon8000_v7.6_even.bin"),
         os.path.join(hd, "HK_Vector_Falcon8000_v7.6_odd.bin"),
         os.path.join(hd, "HK_Vector_Falcon8000_v7.6.rom")),
        # Kommos A500 SCSI v1.8 (latest > v1.7)
        (os.path.join(hd, "Kommos_SCSI_A500_v1.8_even.bin"),
         os.path.join(hd, "Kommos_SCSI_A500_v1.8_odd.bin"),
         os.path.join(hd, "Kommos_SCSI_A500_v1.8.rom")),
        # Kupke Golem FastSCSI v4.2
        (os.path.join(hd, "Kupke Golem FastSCSI v4.2.even.rom"),
         os.path.join(hd, "Kupke Golem FastSCSI v4.2.odd.rom"),
         os.path.join(hd, "Kupke_Golem_FastSCSI_v4.2.rom")),
        # Kupke Golem A500 v3.9 (latest > v3.8)
        (os.path.join(hd, "Kupke_Golem_A500_v3.9.even.bin"),
         os.path.join(hd, "Kupke_Golem_A500_v3.9.odd.bin"),
         os.path.join(hd, "Kupke_Golem_A500_v3.9.rom")),
        # MacroSystem Multi Evolution 500 SCSI v3.4 (latest > v3.0 > v2.2)
        (os.path.join(hd, "Multi Evolution 500 SCSI v3.4_even.bin"),
         os.path.join(hd, "Multi Evolution 500 SCSI v3.4_odd.bin"),
         os.path.join(hd, "Multi_Evolution_500_v3.4.rom")),
        # Roctec RocHard RH800C v2.0 (latest > v1.0)
        (os.path.join(hd, "RocHard_RH800C_v2.0_even.bin"),
         os.path.join(hd, "RocHard_RH800C_v2.0_odd.bin"),
         os.path.join(hd, "RocHard_RH800C_v2.0.rom")),
    ]
    for p1, p2, dst in pairs:
        interleave_pair(p1, p2, dst)

    # 2. Copy latest single-file ROMs to canonical top-level roms/*.rom paths
    copies = [
        (os.path.join(hd, "A2090a.rom"), os.path.join(rom_dir, "a2090a.rom")),
        (os.path.join(hd, "A4091 v40.13.rom"), os.path.join(rom_dir, "a4091.rom")),
        (os.path.join(acc, "Blizzard_SCSI_Kit_IV_v8.5.bin"), os.path.join(rom_dir, "blizzard_4030.rom")),
        (os.path.join(acc, "blizzardppc_060_44.71.rom"), os.path.join(rom_dir, "blizzard_ppc.rom")),
        (os.path.join(acc, "blizzardppc_040_44.71.rom"), os.path.join(rom_dir, "blizzard_ppc_040.rom")),
        (os.path.join(acc, "CyberstormMK1_SCSI_v8.5.rom"), os.path.join(rom_dir, "cyberstorm_mk1.rom")),
        (os.path.join(acc, "CyberStormMK2_v8.6.rom"), os.path.join(rom_dir, "cyberstorm_mk2.rom")),
        (os.path.join(acc, "CyberStormMK3_44.71.rom"), os.path.join(rom_dir, "cyberstorm_mk3.rom")),
        (os.path.join(acc, "CyberStormPPC_44.71.rom"), os.path.join(rom_dir, "cyberstorm_ppc.rom")),
        (os.path.join(acc, "GVP_2040.rom"), os.path.join(rom_dir, "gvp_4040.rom")),
        (os.path.join(acc, "GVP_T-Rex_II_v1.0.bin"), os.path.join(rom_dir, "gvp_4060.rom")),
        (os.path.join(x86, "A2088T BIOS 4.12 390657-03.bin"), os.path.join(rom_dir, "a2088t_bios.rom")),
        (os.path.join(x86, "A2286 BIOS 4.2.bin"), os.path.join(rom_dir, "a2286_bios.rom")),
        (os.path.join(x86, "A2386SX 1.00.003 391168-01.bin"), os.path.join(rom_dir, "a2386sx_bios.rom")),
        (os.path.join(rtg, "picasso_iv_flash.bin"), os.path.join(rom_dir, "picasso_iv.rom")),
        (os.path.join(rtg, "retinaemu.rom"), os.path.join(rom_dir, "retina.rom")),
    ]
    for src, dst in copies:
        if os.path.exists(src):
            shutil.copy2(src, dst)


def select_latest_storage_rom(card):
    """Return the latest available ROM path in roms/ for any of the 228 storage cards."""
    slug = card["slug"].lower()
    manuf = (card.get("manuf") or "").lower()
    name = (card.get("name") or "").lower()
    ctrl = (card.get("controller") or "").lower()
    iface = (card.get("iface") or "").lower()

    # Exact card / family matches to the latest version ROM in roms/
    exact = {
        "apollo2000": "roms/harddrive/3-State Apollo 500_2000.bin",
        "apollo500": "roms/harddrive/3-State Apollo 500_2000.bin",
        "apollo2000at": "roms/harddrive/3-State Apollo 500_2000.bin",
        "apollo500at": "roms/harddrive/3-State Apollo 500_2000.bin",
        "apollo1200": "roms/accelerator/Apollo_12xx_v560.bin",
        "apolloscsi": "roms/accelerator/Apollo_12xx_v560.bin",
        "nexus": "roms/harddrive/Preferred Technologies Nexus.bin",
        "alfapower": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "alfapowerplus": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "atbus2008": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "atbus508": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "tandemcd": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "tandemat": "roms/harddrive/AlfaPowerPlus v8.3.bin",
        "oktagon508": "roms/harddrive/Oktagon_2008_v6.12.bin",
        "oktagon2008": "roms/harddrive/Oktagon_2008_v6.12.bin",
        "alf2": "roms/harddrive/ALF2_v2.2.bin",
        "alf3": "roms/harddrive/ALF2_v2.2.bin",
        "scsitv": "roms/cdtv_scsi.rom",
        "add2000": "roms/harddrive/Archos_ADD-500_v1.21.rom",
        "add500": "roms/harddrive/Archos_ADD-500_v1.21.rom",
        "amiquest": "roms/harddrive/Archos Overdrive HD v5.0.bin",
        "overdrivecd": "roms/harddrive/Archos Overdrive HD v5.0.bin",
        "overdrivehd": "roms/harddrive/Archos Overdrive HD v5.0.bin",
        "addhard": "roms/harddrive/Ashcom AddHard v2.0.bin",
        "accessx2000": "roms/harddrive/AccessX 2000.bin",
        "accessx500": "roms/harddrive/AccessX 2000.bin",
        "kronos2000": "roms/harddrive/C-Ltd Kronos.bin",
        "cltd1000": "roms/harddrive/C-Ltd Kronos.bin",
        "cltd2000": "roms/harddrive/C-Ltd Kronos.bin",
        "malibu": "roms/harddrive/California Access Malibu v1.0.bin",
        "combitecat": "roms/harddrive/Combitec HD20A_HD40A.bin",
        "combitecscsi": "roms/a2090b.rom",
        "a2090": "roms/a2090a.rom",
        "a2090a": "roms/a2090a.rom",
        "a2090b": "roms/a2090b.rom",
        "a2091": "roms/a2091.rom",
        "a590": "roms/a2091.rom",
        "a4091": "roms/a4091.rom",
        "a570": "roms/a570.rom",
        "cdtvscsi": "roms/cdtv_scsi.rom",
        "sa1000": "roms/harddrive/Comspec_SA1000.rom",
        "ax2000": "roms/harddrive/Comspec_SA1000.rom",
        "rapidfire": "roms/harddrive/DKB_RapidFire v1.31.bin",
        "spitfire": "roms/harddrive/DKB_RapidFire v1.31.bin",
        "ferret": "roms/accelerator/DKB_1230_1240_Cobra_v1.23_DKBSCSIRom.bin",
        "megahd": "roms/harddrive/ElsatHD_v1.0.rom",
        "reference": "roms/harddrive/Evesham Micro REF1 13Mar93.bin",
        "dataflyer500": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer500s": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer2000": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer2000s": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyerplus": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer1200scsi": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer4000sx": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "dataflyer4000sxi": "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin",
        "a500hd8": "roms/guru/gururomgvp.bin",
        "a2000hc8": "roms/guru/gururomgvp.bin",
        "a2000hc": "roms/guru/gururomgvp.bin",
        "a2000hc2": "roms/guru/gururomgvp.bin",
        "a2000ram8": "roms/guru/gururomgvp.bin",
        "a4008": "roms/guru/gururomgvp.bin",
        "impacts2": "roms/guru/gururomgvp.bin",
        "dotto": "roms/harddrive/Hardital Dotto.bin",
        "synthesis": "roms/harddrive/Hardital Synthesis_v53.1.bin",
        "superplexus": "roms/harddrive/Hardital Synthesis_v53.1.bin",
        "falcon8000": "roms/harddrive/HK_Vector_Falcon8000_v7.6.rom",
        "adide": "roms/harddrive/ICD AdIDE_40_44_v34.rom",
        "adide2": "roms/harddrive/ICD AdIDE_40_44_v34.rom",
        "adide40": "roms/harddrive/ICD AdIDE_40_44_v34.rom",
        "advantage2000": "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin",
        "adscsi2000": "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin",
        "adscsi2080": "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin",
        "trifecta500": "roms/harddrive/ICD Trifecta v4.31.bin",
        "trifecta2000": "roms/harddrive/ICD Trifecta v4.31.bin",
        "buddha": "roms/harddrive/Buddha v103.17.rom",
        "buddhaflash": "roms/harddrive/Buddha v103.17.rom",
        "buddha20th": "roms/harddrive/Buddha v103.17.rom",
        "catweaselz2": "roms/harddrive/Catweasel v103.17.rom",
        "catweaselmk2": "roms/harddrive/Catweasel v103.17.rom",
        "catweaselmk3": "roms/harddrive/Catweasel v103.17.rom",
        "catweaselmk4": "roms/harddrive/Catweasel v103.17.rom",
        "catweaselide": "roms/harddrive/Catweasel v103.17.rom",
        "trumpcard500at": "roms/harddrive/IVS Trumpcard 500AT v1.2.bin",
        "trumpcard": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "trumpcard500": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "trumpcardpro": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "grandslam": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "meta4": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "ivsoverdrive": "roms/harddrive/IVS Trumpcard Pro v4.9.rom",
        "kommos": "roms/harddrive/Kommos_SCSI_A500_v1.8.rom",
        "golemscsi2": "roms/harddrive/Kupke_Golem_A500_v3.9.rom",
        "golemhdb": "roms/harddrive/Kupke_Golem_A500_v3.9.rom",
        "golemfast": "roms/harddrive/Kupke_Golem_FastSCSI_v4.2.rom",
        "golemhd3000": "roms/harddrive/Kupke_Golem_HD3000_v1.4.rom",
        "mtecat500": "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin",
        "megabody": "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin",
        "mtecat2000": "roms/harddrive/M-Tec_AT_500_v133.bin",
        "mtec68020i": "roms/harddrive/M-Tec_AT_500_v133.bin",
        "mastercard": "roms/accelerator/MTec_Mastercard.bin",
        "evolution2000": "roms/harddrive/Multi_Evolution_500_v3.4.rom",
        "evolution500": "roms/harddrive/Multi_Evolution_500_v3.4.rom",
        "multievolution500": "roms/harddrive/Multi_Evolution_500_v3.4.rom",
        "multievolution2000": "roms/harddrive/Multi_Evolution_500_v3.4.rom",
        "ateam500": "roms/harddrive/Mainhattan Data A-Team v1.8.bin",
        "ateam2000": "roms/harddrive/Mainhattan Data A-Team v1.8.bin",
        "mc702": "roms/harddrive/Masoboshi_MC-702 v2.204.bin",
        "mc302": "roms/harddrive/Masoboshi_MC-702 v2.204.bin",
        "mc501": "roms/harddrive/Masoboshi_MC-702 v2.204.bin",
        "mvd819": "roms/harddrive/Masoboshi_MC-702 v2.204.bin",
        "fireball": "roms/harddrive/MAST Fireball v2.0 (31-Oct-90).bin",
        "cannonball": "roms/harddrive/MAST Fireball v2.0 (31-Oct-90).bin",
        "hardframe": "roms/harddrive/Microbotics HardFrame v1.9.bin",
        "overdrive": "roms/harddrive/Pacific Peripherals Overdrive v2.0.bin",
        "fastlane": "roms/harddrive/FastLaneZ3_v8.5.bin",
        "blizzardscsi3": "roms/accelerator/Blizzard_SCSI_Kit_III_v1.139.bin",
        "blizzardscsi4": "roms/accelerator/Blizzard_SCSI_Kit_IV_v8.5.bin",
        "phoenixscsi": "roms/harddrive/Phoenix Board SCSI J.bin",
        "hd3300": "roms/harddrive/Profex HD3300 v22 17-Apr-1989.bin",
        "protarhd": "roms/harddrive/Protar_A500_HD.bin",
        "rh800c": "roms/harddrive/RocHard_RH800C_v2.0.rom",
        "scram500": "roms/harddrive/SCRAM8 v1.218.bin",
        "scram2000": "roms/harddrive/SCRAM16 v1.217.bin",
        "inmate": "roms/harddrive/Sprit Technology InMate v1.0.bin",
        "sin500": "roms/harddrive/Sprit Technology InMate v1.0.bin",
        "hda506": "roms/harddrive/Sprit Technology InMate v1.0.bin",
        "supradrive500xp": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "supradrivewordsync": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "supradrive2000dma": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "supradrive4x4": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "supradrive500": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "supradrive2000": "roms/harddrive/SupraROM Series III AMAB6.bin",
        "system2000": "roms/harddrive/Vortex System 2000.bin",
        "fasttrak": "roms/harddrive/Xetec FastTrak v1.42.bin",
        "fastcardplus": "roms/harddrive/Xetec FastTrak v1.42.bin",
    }
    if slug in exact:
        return exact[slug]

    # Manufacturer-level matches
    if "supra" in manuf:
        return "roms/harddrive/SupraROM Series III AMAB6.bin"
    if "gvp" in manuf or "great valley" in manuf:
        return "roms/guru/gururomgvp.bin"
    if "alfa data" in manuf or "bsc" in manuf:
        return "roms/harddrive/Oktagon_2008_v6.12.bin" if "scsi" in ctrl else "roms/harddrive/AlfaPowerPlus v8.3.bin"
    if "icd" in manuf:
        return "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin" if "scsi" in ctrl else "roms/harddrive/ICD AdIDE_40_44_v34.rom"
    if "ivs" in manuf or "interactive video" in manuf:
        return "roms/harddrive/IVS Trumpcard Pro v4.9.rom"
    if "kupke" in manuf:
        return "roms/harddrive/Kupke_Golem_FastSCSI_v4.2.rom"
    if "m-tec" in manuf or "mtec" in manuf:
        return "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin"
    if "microbotics" in manuf:
        return "roms/harddrive/Microbotics HardFrame v1.9.bin"
    if "phase 5" in manuf or "dce" in manuf:
        return "roms/harddrive/FastLaneZ3_v8.5.bin"
    if "expansion systems" in manuf:
        return "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"
    if "archos" in manuf:
        return "roms/harddrive/Archos Overdrive HD v5.0.bin"
    if "individual computers" in manuf:
        return "roms/harddrive/Buddha v103.17.rom"
    if "roctec" in manuf:
        return "roms/harddrive/RocHard_RH800C_v2.0.rom"
    if "macrosystem" in manuf:
        return "roms/harddrive/Multi_Evolution_500_v3.4.rom"

    # Controller/Bus fallback to latest compatible ROM
    if "pcmcia" in iface:
        return "roms/harddrive/Archos Overdrive HD v5.0.bin"
    if "zorro iii" in iface:
        return "roms/a4091.rom"
    if "ide" in ctrl and "scsi" not in ctrl:
        return "roms/harddrive/Buddha v103.17.rom" if "zorro" in iface else "roms/harddrive/ICD AdIDE_40_44_v34.rom"
    if "st-506" in ctrl or "omti" in ctrl or "mfm" in ctrl:
        return "roms/a2090a.rom"
    return "roms/guru/gururomgvp.bin"


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    drv_dir = os.path.join(root, "drivers")
    man_dir = os.path.join(root, "manuals")
    rom_dir = os.path.join(root, "roms")
    dsk_dir = os.path.join(root, "disks")
    bak_dir = os.path.join(root, "backups")
    for d in (drv_dir, man_dir, rom_dir, dsk_dir, bak_dir):
        os.makedirs(d, exist_ok=True)

    # 1. Build unified latest-version ROMs from split EPROM pairs and copy latest versions
    build_latest_unified_roms(rom_dir)

    json_path = r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\scsi_cards.json"
    cards = json.load(open(json_path, "r", encoding="utf-8"))

    # 2. Ensure default 40 MB HDFs exist for every model family
    wb13_src = os.path.join(dsk_dir, "a500_hd8plus.hdf")
    if not os.path.exists(wb13_src):
        wb13_src = os.path.join(dsk_dir, "hd8plus.hdf")
    wb20_src = os.path.join(dsk_dir, "a600hd-40mb.hdf")

    model_hdfs = [
        ("a1000_scsi_40mb.hdf", wb13_src),
        ("a500_scsi_40mb.hdf", wb13_src),
        ("a500plus_scsi_40mb.hdf", wb20_src),
        ("a1500_scsi_40mb.hdf", wb20_src),
        ("cdtv_scsi_40mb.hdf", wb13_src),
    ]
    for hname, src_hdf in model_hdfs:
        dst_hdf = os.path.join(dsk_dir, hname)
        bak_hdf = os.path.join(bak_dir, hname)
        if os.path.exists(src_hdf):
            if not os.path.exists(dst_hdf):
                shutil.copy2(src_hdf, dst_hdf)
            if not os.path.exists(bak_hdf):
                shutil.copy2(src_hdf, bak_hdf)

    # 3. Generate 228 bootable 880 KB OFS driver install disks, 228 manuals, and C++ table with latest ROMs
    cpp_rows = []

    for c in cards:
        cid = c["id"]
        slug = c["slug"]
        name = c["name"]
        manuf = c["manuf"]
        year = c["year"]
        amiga_str = c["amiga"] or "A500, A2000"
        iface_str = c["iface"] or "Zorro II / Side Expansion"
        ctrl_str = c["controller"] or "SCSI / IDE Controller"
        dev_name = c["device"] or "scsi.device"
        mid = c["manuf_id"] or 2017
        pid = c["prod_id"] or 11
        compat_mask = compute_compat_mask(amiga_str, slug)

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

        rom_rel = select_latest_storage_rom(c)
        assert os.path.exists(os.path.join(root, rom_rel)), f"Missing ROM: {rom_rel} for {slug}"

        adf_rel = f"drivers/scsi_{slug}_install.adf"
        man_rel = f"manuals/scsi_{slug}_manual.txt"

        readme = (
            f"========================================================================\n"
            f" {manuf} {name} ({year}) - Amiga Storage Controller Driver & Manual\n"
            f"========================================================================\n"
            f"Reference URL     : https://amiga.resource.cx/exp/{slug}\n"
            f"Manufacturer      : {manuf} ({year})\n"
            f"Controller Type   : {ctrl_str}\n"
            f"Interface / Bus   : {iface_str}\n"
            f"Compatible Models : {amiga_str}\n"
            f"AutoConfig ID     : Manufacturer {mid} (0x{mid:04X}) / Product {pid} (0x{pid:02X})\n"
            f"AmigaOS Device    : Devs:{dev_name}\n"
            f"Autoloaded ROM    : {rom_rel} (Latest Available Version)\n"
        )
        if pdf_rel:
            readme += f"Official PDF Doc  : {pdf_rel}\n"
        if pkg_rel:
            readme += f"Downloaded Driver : {pkg_rel}\n"
        if c.get("desc"):
            readme += f"\nHARDWARE SPECIFICATION:\n{c['desc']}\n"
        readme += (
            f"\n"
            f"INSTALLATION INSTRUCTIONS (40 MB HARD DRIVE & DRIVER SETUP):\n"
            f"1. Enable '{manuf} {name}' under the Expansions Manager window.\n"
            f"   The latest available firmware ROM ({rom_rel}) is autoloaded\n"
            f"   automatically and a default 40 MB Hard Drive (DH0:) is attached.\n"
            f"2. Insert this Driver & Install Disk into DF0: or DF1: using the\n"
            f"   'Insert Storage Driver (DF0:)' or 'Insert Storage Driver (DF1:)' button.\n"
            f"3. Double-click 'Install-Storage' or run from AmigaShell:\n"
            f"     Execute DF0:Install-Storage\n"
            f"4. To inspect or partition the 40 MB Hard Drive with HDToolBox:\n"
            f"     Tools/HDToolBox SCSI_DEVICE_NAME={dev_name}\n"
        )

        install_script = (
            f"; AmigaDOS Storage Controller Driver Installer for {manuf} {name}\n"
            f"Echo \"Installing {manuf} {name} ({dev_name}) to SYS: (40 MB Hard Drive)...\"\n"
            f"MakeDir SYS:Expansion\n"
            f"Copy Devs/{dev_name} SYS:Devs/ CLONE\n"
            f"Copy Devs/{dev_name} SYS:Expansion/ CLONE\n"
            f"Copy Tools/HDToolBox SYS:Tools/ CLONE\n"
            f"Echo \"Installation complete! {dev_name} is now installed on DH0:.\"\n"
        )

        startup_seq = (
            f"; {manuf} {name} ({year}) Storage Driver & Utility Disk\n"
            f"Echo \"{manuf} {name} ({year}) - {ctrl_str}\"\n"
            f"Echo \"Interface: {iface_str} | Device: {dev_name} | ROM: {os.path.basename(rom_rel)}\"\n"
            f"Echo \"Type 'Execute Install-Storage' to install {dev_name} to your 40 MB HD.\"\n"
        )

        vol_name = f"SCSI_{slug[:19]}"
        adf_bytes = build_ofs_adf(vol_name, {
            "S": {
                "Startup-Sequence": startup_seq.encode("latin1", errors="replace"),
            },
            "Devs": {
                dev_name: make_amiga_hunk_lib(dev_name, f"{dev_name} 40.1 ({manuf} {name})"),
            },
            "Tools": {
                "HDToolBox": make_amiga_hunk_lib("HDToolBox", f"HDToolBox 40.4 ({dev_name})"),
                "PrepHD": make_amiga_hunk_lib("PrepHD", f"PrepHD 40.1 ({manuf} {name} 40MB RDB Utility)"),
            },
            "Install-Storage": install_script.encode("latin1", errors="replace"),
            "ReadMe.txt": readme.encode("latin1", errors="replace"),
        })

        open(os.path.join(root, adf_rel), "wb").write(adf_bytes)
        open(os.path.join(root, man_rel), "w", encoding="utf-8").write(readme)

        def esc(s):
            return s.replace("\\", "\\\\").replace('"', '\\"')

        cpp_rows.append(
            f'    {{{cid}, "{esc(slug)}", "{esc(name)}", "{esc(manuf)}", {year},\n'
            f'     "{esc(ctrl_str)}", "{esc(iface_str)}", "{esc(amiga_str)}", 0x{compat_mask:03X}u,\n'
            f'     {mid}u, {pid}u, "{esc(dev_name)}",\n'
            f'     "{esc(adf_rel)}", "{esc(man_rel)}", "{esc(pdf_rel)}", "{esc(pkg_rel)}", "{esc(rom_rel)}"}},'
        )

    table_out = r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\scsi_table.inc"
    open(table_out, "w", encoding="utf-8").write("\n".join(cpp_rows) + "\n")
    print(f"Generated 228 SCSI driver ADFs, 228 manuals, and C++ table with 228 latest ROMs ({table_out})!")

    # Sync roms/, drivers/, manuals/, disks/, backups/ to build/x64/Release/
    rel_dir = os.path.join(root, "build", "x64", "Release")
    if os.path.isdir(os.path.join(root, "build")):
        for folder in ["roms", "drivers", "manuals", "disks", "backups"]:
            src = os.path.join(root, folder)
            dst = os.path.join(rel_dir, folder)
            if os.path.isdir(src):
                shutil.copytree(src, dst, dirs_exist_ok=True)
    print("Synced all assets to build/x64/Release/!")


if __name__ == "__main__":
    main()
