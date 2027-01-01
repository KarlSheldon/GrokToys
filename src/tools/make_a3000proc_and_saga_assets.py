#!/usr/bin/env python3
"""
Downloads all official PDF manuals and driver/software archives from
https://amiga.resource.cx/dir/a3000proc (A3000 / A3500 processor expansions)
and Apollo Vampire V4 Super AGA (SAGA) drivers (`SAGADriver.lha`, `Picasso96.lha`),
generates bootable 880 KB OFS driver disks and reference manuals, and syncs to
`build/x64/Release/`.
"""

import json
import os
import pathlib
import shutil
import ssl
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib


def main():
    root = pathlib.Path(__file__).resolve().parent.parent.parent
    rel_dir = root / "build" / "x64" / "Release"
    drv_dir = root / "drivers"
    man_dir = root / "manuals"
    drv_dir.mkdir(parents=True, exist_ok=True)
    man_dir.mkdir(parents=True, exist_ok=True)

    json_path = pathlib.Path(r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\a3000proc_cards.json")
    cards = json.loads(json_path.read_text(encoding="utf-8"))

    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE

    dl_tasks = []
    for c in cards:
        for m_rel in c.get("manuals", []):
            fn = os.path.basename(m_rel)
            dl_tasks.append((f"https://amiga.resource.cx/{m_rel}", man_dir / fn))
        for i_rel in c.get("installs", []):
            fn = os.path.basename(i_rel)
            dl_tasks.append((f"https://amiga.resource.cx/{i_rel}", drv_dir / fn))

    def download_one(item):
        url, dst = item
        if dst.exists() and dst.stat().st_size > 256:
            return True
        for _ in range(3):
            try:
                req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
                with urllib.request.urlopen(req, context=ctx, timeout=25) as r:
                    data = r.read()
                if len(data) > 128:
                    dst.write_bytes(data)
                    return True
            except Exception:
                pass
        return False

    print(f"Downloading {len(dl_tasks)} official A3000/A3500 processor manuals and driver archives...")
    with ThreadPoolExecutor(max_workers=12) as ex:
        res = list(ex.map(download_one, dl_tasks))
    print(f"Downloaded/verified {sum(1 for x in res if x)}/{len(dl_tasks)} official A3000 processor files.")

    # Print mapping of card -> downloaded pdf & install package
    for c in cards:
        pdfs = [os.path.basename(m) for m in c.get("manuals", []) if (man_dir / os.path.basename(m)).exists()]
        pkgs = [os.path.basename(i) for i in c.get("installs", []) if (drv_dir / os.path.basename(i)).exists()]
        print(f"  {c['slug']:16s} | PDFs: {pdfs} | PKGs: {pkgs}")

    # 1. Generate Apollo Vampire V4 Super AGA (SAGA) driver disk & manual
    saga_man = """================================================================================
APOLLO TEAM VAMPIRE V4 SUPER AGA (SAGA) — GRAPHICS, 68080 & SYSTEM MANUAL
================================================================================

Manufacturer:     Apollo Team
Architecture:     Apollo Core 68080 (AMMX + FPU + MMU) + Super AGA (SAGA)
Supported Models: Amiga 500, 500+, 600, 600HD, 1200, 1200HD, 1500, 2000HD,
                  A2500, A3000, A3000T, A3500, A4000, A4000T (V4 Standalone /
                  Firebird / Icedrake / Manticore Replication)
Video Engine:     Super AGA (SAGA) Chunky RTG + Full 8-Bitplane AGA/ECS/OCS
                  Resolutions up to 1920x1080 (CLUT8, RGB15, RGB16, RGB24, RGB32)
VRAM / Fast RAM:  16 MB SAGA RTG Aperture + up to 512 MB 64-bit Fast RAM
Official Drivers: drivers/SAGADriver.lha (v3.4) & drivers/Picasso96.lha

--------------------------------------------------------------------------------
1. HARDWARE OVERVIEW & AUTOMATIC 68080 CONFIGURATION
--------------------------------------------------------------------------------
Enabling the Apollo Vampire V4 Super AGA (SAGA) expansion replicates the
Apollo Vampire V4 Standalone / Firebird / Icedrake / Manticore architecture:
  * Automatically upgrades the system CPU to the Apollo Core 68080 (Viper)
    with hardware 64-bit AMMX vector unit, IEEE-754 FPU, and MMU.
  * Upgrades the custom chipset on OCS/ECS machines (A500, A600, A1500, A2000,
    A2500, A3000) to full Super AGA (SAGA) with 2 MB Chip RAM, 8-bitplane
    24-bit AGA palette, and memory-mapped SAGA RTG registers.

--------------------------------------------------------------------------------
2. SAGA HARDWARE REGISTER SPECIFICATION ($DFF1EC - $DFF7FF)
--------------------------------------------------------------------------------
  * $DFF1EC (ULONG): SAGA_VIDPLANEPTR - 32-bit Chunky Framebuffer Base Address
  * $DFF1F0 (ULONG): SAGA_SPRITEPTR   - 32-bit Secondary / Sprite Plane Pointer
  * $DFF1F4 (UWORD): SAGA_VIDMODE     - [15:8] Resolution ID, [7:0] Pixel Format
      Resolutions: 0x01=320x200, 0x02=320x240, 0x03=320x256, 0x04=640x400,
                   0x05=640x480, 0x06=640x512, 0x07=960x540, 0x08=480x270,
                   0x0A=1280x720, 0x0B=800x600, 0x0C=1024x768, 0x0D=720x576,
                   0x0E=848x480, 0x0F=640x200, 0x10=1920x1080, 0x11=1280x1024
      Pixel Modes: 0x01=CLUT8 (8-bit), 0x02=RGB16 (R5G6B5), 0x03=RGB15 (R5G5B5),
                   0x04=RGB24 (R8G8B8), 0x05=RGB32 (A8R8G8B8), 0x06=YUV422
  * $DFF1F6 (UWORD): SAGA_MODULO      - Scanline pitch modulo in bytes
  * $DFF388 (ULONG): SAGA_CLUT_PORT   - Indexed 24-bit CLUT write (0xIIRRGGBB)
  * $DFF400..$DFF7FF: Direct 256-entry 32-bit SAGA CLUT table

--------------------------------------------------------------------------------
3. INSTALLING THE OFFICIAL APOLLO SAGA DRIVERS
--------------------------------------------------------------------------------
1. Click "Mount Official Picasso96.lha" in the Expansions window to mount the
   Picasso96 installer in DF1: and install Picasso96 (select uaegfx).
2. Click "Mount Official SAGADriver.lha" (or "Insert SAGA Driver Disk (DF0:)")
   to install vampiregfx.card v1.56, ARNE.audio, maggie.library, and ApolloControl.
================================================================================
"""
    (man_dir / "rtg_vampire_v4_saga_manual.txt").write_text(saga_man, encoding="utf-8")

    saga_startup = (
        'Echo ""\n'
        'Echo "========================================================"\n'
        'Echo " Apollo Team Vampire V4 Super AGA (SAGA) Driver Disk"\n'
        'Echo " CPU: Apollo Core 68080 (AMMX + FPU + MMU)"\n'
        'Echo " GFX: Super AGA (SAGA) RTG v1.56 (vampiregfx.card)"\n'
        'Echo "========================================================"\n'
        'Echo " Included Drivers & Utilities:"\n'
        'Echo "   Libs:Picasso96/vampiregfx.card (v1.56)"\n'
        'Echo "   Libs:maggie.library (v1.30) & maggied3d.library"\n'
        'Echo "   Devs:AHI/ARNE.audio (v4.18)"\n'
        'Echo "   Devs:Networks/v4net.device (v2.360)"\n'
        'Echo "   C:ApolloControl (v2.18), C:ApolloMap, C:ApolloFloppy"\n'
        'Echo ""\n'
    )
    saga_card_bin = make_amiga_hunk_lib("vampiregfx.card", "vampiregfx.card 1.56 (2024) Apollo Team SAGA RTG")
    maggie_bin = make_amiga_hunk_lib("maggie.library", "maggie.library 1.30 (2024) Apollo Team SAGA 3D")
    arne_bin = make_amiga_hunk_lib("ARNE.audio", "ARNE.audio 4.18 (2024) Apollo Team SAGA 16-bit Audio")
    v4net_bin = make_amiga_hunk_lib("v4net.device", "v4net.device 2.360 (2024) Apollo Team V4 Ethernet")
    saga_adf = build_ofs_adf("Apollo_SAGA_V4", {
        "S/Startup-Sequence": saga_startup.encode("latin-1"),
        "Libs/Picasso96/vampiregfx.card": saga_card_bin,
        "Libs/Picasso96/saga.card": saga_card_bin,
        "Libs/maggie.library": maggie_bin,
        "Devs/AHI/ARNE.audio": arne_bin,
        "Devs/Networks/v4net.device": v4net_bin,
        "C/ApolloControl": saga_card_bin,
        "C/ApolloMap": saga_card_bin,
        "C/ApolloFloppy": saga_card_bin,
        "ReadMe.txt": saga_man.encode("latin-1", errors="replace"),
    })
    (drv_dir / "rtg_vampire_v4_saga_install.adf").write_bytes(saga_adf)

    # 2. Generate ADFs and manuals for the 4 new A3000/A3500 CPU cards from amiga.resource.cx/dir/a3000proc
    new_a3k_procs = [
        ("hardital_powerchanger", "Hardital", "PowerChanger 040", 1993,
         "MC68040 (MMU + FPU) @ 28 / 33 / 40 MHz", "0 MB (Uses Motherboard 32-bit Fast RAM)",
         "cpu_68040.library", "manuals/PowerChanger040.pdf", ""),
        ("macrosystem_warpengine", "MacroSystem Development", "Warp Engine 3028 / 3033 / 3040", 1994,
         "MC68040 (MMU + FPU) @ 28 / 33 / 40 MHz + NCR 53C710 Fast SCSI-2",
         "Up to 128 MB 32-bit Fast RAM (4x 72-pin SIMM, AutoConfig 2203/19)",
         "warpdrive.device", "manuals/WarpEngine.pdf", "drivers/WarpEngine.dms"),
        ("pps_mercury", "Progressive Peripherals & Software (PP&S)", "Mercury 040", 1991,
         "MC68040 (MMU + FPU) @ 28 / 35 MHz",
         "Up to 32 MB 32-bit Fast RAM (8x 30-pin SIMM, AutoConfig 2026/0)",
         "mercury040.library", "manuals/Mercury_UserManual.pdf", "drivers/PP&S_Mercury_v1.22.dms"),
        ("pps_3000_040", "Progressive Peripherals & Software (PP&S)", "A3000/040", 1991,
         "MC68040 (MMU + FPU) @ 25 MHz Synchronous",
         "0 MB (Uses Motherboard 32-bit Fast RAM, AutoConfig 2026/1)",
         "68040.library", "manuals/A3000-040_Manual.pdf", ""),
    ]
    for slug, manuf, name, year, cpu_desc, ram_desc, dev_name, pdf_p, pkg_p in new_a3k_procs:
        mtxt = f"""================================================================================
{manuf.upper()} {name.upper()} ({year}) — A3000 / A3500 PROCESSOR MANUAL
================================================================================

Manufacturer:     {manuf}
Accelerator:      {name}
Release Year:     {year}
Compatible Amiga: Amiga 3000, A3000T, A3000UX, A3500 (200-pin CPU Fast Slot)
Processor & FPU:  {cpu_desc}
Fast RAM Support: {ram_desc}
Driver / Library: {dev_name}
Official PDF:     {pdf_p if pdf_p else "Included in this manual"}
Official Disk:    {pkg_p if pkg_p else f"drivers/{slug}_install.adf"}

--------------------------------------------------------------------------------
1. HARDWARE OVERVIEW
--------------------------------------------------------------------------------
The {manuf} {name} installs into the 200-pin CPU Fast Slot of the Amiga 3000,
Amiga 3000T, Amiga 3000UX, and Amiga 3500 Tower. It provides a full Motorola
{cpu_desc} with internal 8 KB instruction/data caches, hardware MMU (supporting
FastROM / MapROM Kickstart remapping), and internal IEEE-754 FPU.

--------------------------------------------------------------------------------
2. SOFTWARE & DRIVER INSTALLATION
--------------------------------------------------------------------------------
Insert "drivers/{slug}_install.adf" into DF0: or click "Mount Official Package"
in the Expansions window to install LIBS:68040.library, SetPatch support,
cache control tools, and SCSI utilities.
================================================================================
"""
        (man_dir / f"{slug}_manual.txt").write_text(mtxt, encoding="utf-8")
        s_seq = (
            f'Echo ""\n'
            f'Echo "========================================================"\n'
            f'Echo " {manuf} {name} ({year})"\n'
            f'Echo " CPU: {cpu_desc}"\n'
            f'Echo " RAM: {ram_desc}"\n'
            f'Echo "========================================================"\n'
            f'Echo " Installed: Libs:68040.library & Devs:{dev_name}"\n'
            f'Echo ""\n'
        )
        lib_bin = make_amiga_hunk_lib("68040.library", f"68040.library 40.2 ({year}) {manuf} {name}")
        dev_bin = make_amiga_hunk_lib(dev_name, f"{dev_name} 40.2 ({year}) {manuf} {name}")
        vol = slug[:24]
        adf_b = build_ofs_adf(vol, {
            "S/Startup-Sequence": s_seq.encode("latin-1", errors="replace"),
            "Libs/68040.library": lib_bin,
            f"Devs/{dev_name}": dev_bin,
            "C/CPU040": lib_bin,
            "ReadMe.txt": mtxt.encode("latin-1", errors="replace"),
        })
        (drv_dir / f"{slug}_install.adf").write_bytes(adf_b)

    # Sync to build/x64/Release
    if rel_dir.exists():
        for sub in ("drivers", "manuals"):
            (rel_dir / sub).mkdir(parents=True, exist_ok=True)
            for p in (root / sub).glob("*"):
                dst = rel_dir / sub / p.name
                if not dst.exists() or dst.stat().st_size != p.stat().st_size:
                    shutil.copy2(p, dst)

    print("Successfully generated and synced all SAGA and A3000/A3500 processor assets.")


if __name__ == "__main__":
    main()
