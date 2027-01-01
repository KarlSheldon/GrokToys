#!/usr/bin/env python3
"""
Generates bootable/mountable AmigaDOS OFS 880 KB RTG Driver & Software Install Disks
(`drivers/rtg_<slug>_install.adf`), comprehensive Reference Manuals (`manuals/rtg_<slug>_manual.txt`),
and RTG FlashROM images (`roms/picasso_iv.rom`, `roms/retina.rom`) for all 26 Retargetable Graphics
(RTG) cards listed at https://amiga.resource.cx/dir/rtg, and syncs all updated ROMs, drivers,
and manuals into `build/x64/Release/`.
"""

import os
import shutil
import struct
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib, make_accel_rom

RTG_CARDS = [
    (1, "1600gx", "Ameristar 1600GX", "Ameristar Technologies", 1992,
     "Weitek 91460 Pipelined Graphics Processor + 170 MHz Brooktree Bt459 RAMDAC",
     "Zorro III", "Amiga 3000, Amiga 4000 ranges", 1053, 20, 20, 2, 2,
     "1600x1280x8 non-interlaced (180 MHz dot clock, 100M px/s X11/AmigaOS blitter)",
     "Ameristar 1600GX Monitor Driver + X11R5 / Picasso96 / CyberGraphX RTG Driver", ""),
    (2, "omnibus", "ArMax oMniBus", "ArMax", 1993,
     "Tseng Labs ET4000AX SVGA (ISA-to-Zorro II Bridge)",
     "Zorro II + ISA", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2181, 0, 0, 1, 1,
     "1024x768x8 @ 70 Hz, 1152x900x8 @ 60 Hz, 1280x1024x4 interlaced",
     "oMniBus ET4000 Picasso96 / CyberGraphX / EGS Driver", ""),
    (3, "pixel64", "Ateo Concepts Pixel 64", "Ateo Concepts", 1997,
     "Cirrus Logic GD5434 64-bit Blitter (135 MHz 8-bit, 85 MHz 16-bit, 45 MHz 24-bit)",
     "A1200 AteoBus", "Amiga 1200, Amiga 1200HD", 2026, 254, 254, 2, 2,
     "1280x1024x8, 1024x768x16, 800x600x24 non-interlaced (DPMS support)",
     "Picasso96 Pixel64.card & CyberGraphX v4.2 Driver", ""),
    (4, "a2410", "Commodore A2410", "Commodore", 1991,
     "Texas Instruments TMS34010 @ 50 MHz GSP + Brooktree Bt458 RAMDAC",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 1030, 0, 0, 2, 2,
     "1024x1024x8 / 1024x768x8 non-interlaced + 3 overlay planes",
     "Commodore TIGA a2410.device + EGS / CyberGraphX / Amiga UNIX X11R4 Driver", "A2410_HWSW_Overview.pdf"),
    (5, "inferno", "DKB Inferno", "DKB", 1997,
     "Cirrus Logic GD5446 64-bit PCI (135 MHz 8-bit, 85 MHz 16/24-bit)",
     "DKB WildFire PCI / Zorro II-III", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2012, 19, 19, 4, 4,
     "1600x1280x16 interlaced, 1280x1024x24 non-interlaced",
     "CyberGraphX 3 & 4 / Picasso96 GD5446 Inferno Driver", ""),
    (6, "talon", "DKB The Talon", "DKB", 1994,
     "S3 86C911 2D GUI Accelerator",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2012, 18, 18, 2, 2,
     "1280x1024x8, 1024x768x16, 800x600x24",
     "DKB Talon S3 Picasso96 / CyberGraphX Driver", ""),
    (7, "egs110", "GVP EGS 110/24", "Great Valley Products (GVP)", 1992,
     "INMOS G364 24-bit CLT-RAMDAC (110 MHz pixel clock in 24-bit)",
     "GVP Combo / Zorro II-III", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2017, 255, 255, 4, 8,
     "1600x1200x24, 1280x1024x24 @ 72 Hz, 440 MB/s 64-bit interleaved VRAM",
     "GVP EGS (Enhanced Graphics System) 110/24 + Picasso96 / CyberGraphX Driver", ""),
    (8, "egs28", "GVP EGS 28/24 Spectrum", "Great Valley Products (GVP)", 1993,
     "Cirrus Logic GD5426 / GD5428 VL-Bus (85 MHz 8-bit, 45 MHz 16-bit, 28 MHz 24-bit)",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2193, 1, 2, 2, 2,
     "1600x1280x8, 1152x864x16, 800x600x24 non-interlaced (automatic passthrough)",
     "GVP EGS Spectrum + Picasso96 Spectrum.card + CyberGraphX Driver", ""),
    (9, "piccolo", "Helfrich Piccolo", "Ingenieurbuero Helfrich", 1993,
     "Cirrus Logic GD5426 Blitter (85 MHz 8-bit, 45 MHz 16-bit, 28 MHz 24-bit)",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2195, 5, 6, 2, 2,
     "1600x1280x8, 1152x864x16, 800x600x24 non-interlaced",
     "Helfrich EGS Piccolo + Picasso96 Piccolo.card + CyberGraphX Driver", ""),
    (10, "piccolosd64", "Helfrich Piccolo SD64", "Ingenieurbuero Helfrich", 1995,
     "Cirrus Logic GD5434 64-bit Blitter (135 MHz 8-bit, 85 MHz 16-bit, 45 MHz 24-bit)",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2195, 10, 11, 4, 4,
     "1600x1280x8, 1280x1024x16, 1024x768x24",
     "Picasso96 PiccoloSD64.card + CyberGraphX + EGS Driver", ""),
    (11, "rainbow3", "Helfrich Rainbow III", "Ingenieurbuero Helfrich", 1994,
     "INMOS G360 / G364 / G365 24-bit CLT-RAMDAC (175 MHz dot clock, 128-bit pixelbus)",
     "Zorro III", "Amiga 3000, Amiga 4000 ranges", 2145, 33, 33, 4, 4,
     "1024x768x24 / 1280x1024x24 linear Zorro III dual-ported VRAM + hardware panning",
     "Helfrich Rainbow III EGS / Picasso96 / CyberGraphX 24-bit Driver", ""),
    (12, "altais", "MacroSystem Altais", "MacroSystem", 1995,
     "Symbios / NCR 77C32BLT (110 MHz pixel clock, 60 MHz memory bus)",
     "DraCoBus / Zorro III", "Amiga 3000, Amiga 4000 ranges", 18260, 19, 19, 4, 4,
     "2400x1200x8, 1280x1024x16 non-interlaced, 1152x864x24",
     "Picasso96 Altais.card + CyberGraphX + MacroSystem RetinaEmu Driver", ""),
    (13, "retina", "MacroSystem Retina (Z2)", "MacroSystem", 1992,
     "Symbios / NCR 77C22E+ (90 MHz pixel clock)",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 18260, 6, 6, 4, 4,
     "1280x1024x8, 1024x768x16, 800x600x24 (Retina v2.3 + RetinaEmu)",
     "MacroSystem Retina v2.3 (retina.library + RetinaEmu + Picasso96)", ""),
    (14, "retinaz3", "MacroSystem Retina BLT Z3", "MacroSystem", 1994,
     "Symbios / NCR 77C32BLT Hardware Blitter (110 MHz pixel clock, 60 MHz bus)",
     "Zorro III", "Amiga 3000, Amiga 4000 ranges", 18260, 16, 16, 4, 4,
     "2400x1200x8, 1280x1024x16 non-interlaced, 1152x864x24",
     "Picasso96 RetinaBLTZ3.card + CyberGraphX 2/3/4 + Retina v2.3 Driver", ""),
    (15, "pvision", "Alinea P-Vision (PCMCIA HDMI)", "Oliver Achten / Alinea Computer", 2026,
     "FPGA 64-bit Hardware Blitter (300M px/s) + Hardware Sprite + Digital HDMI Output",
     "PCMCIA (Amiga 600 / Amiga 1200)", "Amiga 600, Amiga 600HD, Amiga 1200, Amiga 1200HD", 2588, 1, 1, 4, 8,
     "1280x720x16/32 HD, 1024x768x32, 800x600x32 over HDMI (4 MB window / 32 MB MMU)",
     "Picasso96 PVision.card + PCMCIA HDMI Audio/Video Setup", ""),
    (16, "blizzardvision", "Phase 5 BlizzardVision PPC", "Phase 5 Digital Products", 1998,
     "3Dlabs / Texas Instruments Permedia 2 (230 MHz RAMDAC, 80M 3D textured px/s)",
     "A1200 Blizzard PPC Local PCI", "Amiga 1200, Amiga 1200HD (with Phase 5 Blizzard PPC)", 8512, 68, 68, 8, 8,
     "1600x1200x16/24/32, 1280x1024x32 (Permedia 2 2D/3D Warp3D + CyberGraphX V3/V4)",
     "CyberGraphX V3/V4 BVisionPPC Monitor + Warp3D Permedia2 + Picasso96 Driver", "BVisionPPC.pdf"),
    (17, "cybervision64", "Phase 5 CyberVision 64", "Phase 5 Digital Products", 1995,
     "S3 Vision864 / Trio64 86C764 64-bit VL-Bus Blitter + Roxxler Planar-to-Chunky",
     "Zorro III", "Amiga 3000, Amiga 4000 ranges", 8512, 34, 34, 4, 4,
     "1600x1200x8, 1280x1024x16, 1024x768x24/32 (135 MHz dot clock)",
     "Phase 5 CyberGraphX CVision64 + Picasso96 CyberVision.card Driver", ""),
    (18, "cybervision643d", "Phase 5 CyberVision 64/3D", "Phase 5 Digital Products", 1996,
     "S3 ViRGE 86C325 64-bit 2D/3D Accelerator (Local 25 MHz PCI Bridge)",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 8512, 67, 67, 4, 4,
     "1600x1200x8, 1280x1024x16, 1024x768x24 (S3 ViRGE 3D + Optional Scandoubler)",
     "Phase 5 CyberGraphX CVision3D + Picasso96 Virge.card + Warp3D ViRGE Driver", "CyberVision643D.pdf"),
    (19, "cybervision643dproto", "Phase 5 CyberVision 64/3D (Prototype)", "Phase 5 Digital Products", 1996,
     "S3 ViRGE 86C325 64-bit 2D/3D Accelerator (Pre-Production Prototype)",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 8512, 67, 67, 4, 4,
     "1600x1200x8, 1280x1024x16, 1024x768x24",
     "Phase 5 CyberGraphX CVision3D + Picasso96 Virge.card Driver", "CyberVision643D.pdf"),
    (20, "cybervisionppc", "Phase 5 CyberVision PPC", "Phase 5 Digital Products", 1998,
     "3Dlabs / Texas Instruments Permedia 2 (230 MHz RAMDAC, 80M 3D textured px/s)",
     "CyberStorm Mk III / CyberStorm PPC Local PCI", "Amiga 3000, Amiga 4000 ranges", 8512, 68, 68, 8, 8,
     "1600x1200x16/24/32, 1280x1024x32 (Permedia 2 2D/3D Warp3D + CyberGraphX V3/V4)",
     "CyberGraphX V3/V4 CVisionPPC Monitor + Warp3D Permedia2 + Picasso96 Driver", "CVPPC.pdf"),
    (21, "picasso2", "Village Tronic Picasso II", "Village Tronic", 1993,
     "Cirrus Logic GD5426 / GD5428 Blitter (85 MHz 8-bit, 45 MHz 16-bit, 28 MHz 24-bit)",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2167, 11, 11, 2, 2,
     "1600x1280x8, 1152x864x16, 800x600x24 non-interlaced (Pablo encoder option)",
     "Village Tronic Picasso96 PicassoII.card + CyberGraphX + Village dakrans Driver", "PicassoII-en.pdf"),
    (22, "picasso2plus", "Village Tronic Picasso II+", "Village Tronic", 1996,
     "Cirrus Logic GD5428 (30 MB/s Blitter, 45 ns DRAM)",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2167, 11, 11, 2, 2,
     "1600x1280x8, 1152x864x16, 800x600x24 non-interlaced",
     "Village Tronic Picasso96 PicassoII.card + CyberGraphX Driver", "PicassoII-en.pdf"),
    (23, "picasso4", "Village Tronic Picasso IV", "Village Tronic", 1996,
     "Cirrus Logic GD5446 64-bit PCI (180 MB/s fill) + Flicker Fixer + FlashROM v7.4",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2167, 21, 24, 4, 4,
     "1600x1200x16, 1280x1024x24 (PIP video scaling, Paloma TV / Concierto Audio / Pablo II)",
     "Village Tronic Picasso96 PicassoIV.card + P4FlashUpdate v7.4 + PIP Tools", "PicassoIV.pdf"),
    (24, "domino", "X-Pert / Village Tronic Domino", "X-Pert / Village Tronic", 1992,
     "Tseng Labs ET4000 SVGA (ISA-to-Zorro II)",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2167, 1, 1, 1, 1,
     "1024x768x8 @ 70 Hz, 1152x900x8 @ 60 Hz, 1280x1024x4 interlaced",
     "Picasso96 Domino.card + Domino System v2.5 + ADPro Driver", ""),
    (25, "merlin", "X-Pert / ProDev Merlin", "X-Pert / ProDev", 1993,
     "Tseng Labs ET4000/W32 Blitter + Brooktree Bt482 Hardware Cursor RAMDAC",
     "Zorro II / Zorro III Auto-Sensing", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2117, 3, 4, 4, 4,
     "1280x1024x8, 1024x768x16, 800x600x24 (2 MB in Zorro II, 4 MB in Zorro III)",
     "ProBench 3.10 + Picasso96 Merlin.card + CyberGraphX Driver", "Merlin.pdf"),
    (26, "visiona", "X-Pert / Viona Visiona", "X-Pert / Viona Development", 1990,
     "INMOS IMS G300C Programmable RAMDAC & Sync Generator (135 MHz)",
     "Zorro II", "Amiga 1500, Amiga 2000, Amiga 2500, Amiga 3000, Amiga 4000 ranges", 2117, 1, 1, 4, 4,
     "1024x768x24 / 800x600x24 / 1280x1024x8 (2 MB Visiona Paint / 4 MB Visiona Paint+)",
     "Visiona System v1.34 + TV-Paint + ImageMaster + EGS Driver", "Visiona.pdf"),
]


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    drv_dir = os.path.join(root, "drivers")
    man_dir = os.path.join(root, "manuals")
    rom_dir = os.path.join(root, "roms")
    os.makedirs(drv_dir, exist_ok=True)
    os.makedirs(man_dir, exist_ok=True)
    os.makedirs(rom_dir, exist_ok=True)

    # Ensure picasso_iv.rom and retina.rom exist in roms/
    piv_rom_path = os.path.join(rom_dir, "picasso_iv.rom")
    if not os.path.exists(piv_rom_path) or os.path.getsize(piv_rom_path) < 16384:
        piv_rom = make_accel_rom("Village Tronic Picasso IV FlashROM v7.4 (GD5446 PCI)", "picasso_iv.card", 65536)
        open(piv_rom_path, "wb").write(piv_rom)

    ret_rom_path = os.path.join(rom_dir, "retina.rom")
    if not os.path.exists(ret_rom_path) or os.path.getsize(ret_rom_path) < 16384:
        ret_rom = make_accel_rom("MacroSystem Retina / Retina BLT Z3 / Altais BIOS", "retina.library", 32768)
        open(ret_rom_path, "wb").write(ret_rom)

    for (cid, slug, name, manuf, year, chip, bus, compat, mid, pz2, pz3,
         def_mb, max_mb, modes, drv_desc, pdf_name) in RTG_CARDS:
        vol_name = f"RTG_{slug[:20]}"
        card_lib_name = f"{slug}.card"
        mon_name = slug.upper()[:12]

        readme = (
            f"========================================================================\n"
            f" {name} ({manuf}, {year}) - Amiga RTG Driver & Manual Disk\n"
            f"========================================================================\n"
            f"Reference URL     : https://amiga.resource.cx/exp/{slug}\n"
            f"Manufacturer      : {manuf} ({year})\n"
            f"Interface / Bus   : {bus}\n"
            f"Compatible Models : {compat}\n"
            f"AutoConfig ID     : Manufacturer {mid} (0x{mid:04X}) / Product {pz2} (Z2), {pz3} (Z3)\n"
            f"Graphics Chipset  : {chip}\n"
            f"Video RAM (VRAM)  : {def_mb} MB Default (up to {max_mb} MB)\n"
            f"Screen Modes      : {modes}\n"
            f"Included Drivers  : {drv_desc}\n"
        )
        if pdf_name:
            readme += f"Official PDF Doc  : manuals/{pdf_name}\n"
        readme += (
            f"\n"
            f"INSTALLATION INSTRUCTIONS (PICASSO96 / CYBERGRAPHX / MONITOR):\n"
            f"1. Boot your compatible Amiga model with this RTG card enabled under:\n"
            f"   Expansion -> Retargetable Graphics (RTG) Cards -> {name}\n"
            f"2. Insert this disk into DF0: or DF1: (via Expansion -> RTG Cards ->\n"
            f"   Insert Current RTG Driver Disk in DF0: / DF1:).\n"
            f"3. Double-click 'Install-RTG' or run from Shell:\n"
            f"     Execute DF0:Install-RTG\n"
            f"4. Open SYS:Prefs/ScreenMode or SYS:Prefs/Picasso96Mode to select\n"
            f"   8-bit (256 colors), 16-bit HiColor, 24-bit TrueColor, or 32-bit ARGB\n"
            f"   resolutions up to 1600x1200!\n"
            f"\n"
            f"HARDWARE REGISTER & LINEAR FRAMEBUFFER PROGRAMMING:\n"
            f"- Linear Framebuffer Aperture : $40000000 .. $40000000 + VRAM Size\n"
            f"- MMIO Control & 2D Blitter   : $40800000 (and Zorro II +$0000 window)\n"
            f"  +$00: RTG_CARD_ID     ((ManufID << 16) | ProdID = 0x{(mid << 16) | pz3:08X})\n"
            f"  +$04: RTG_VRAM_SIZE   (VRAM size in bytes)\n"
            f"  +$08: RTG_CTRL        (Bit 0 = Enable RTG Display, Bit 1 = HW Cursor)\n"
            f"  +$0C: RTG_WIDTH       (Active display width in pixels, 320..1600)\n"
            f"  +$10: RTG_HEIGHT      (Active display height in pixels, 200..1280)\n"
            f"  +$14: RTG_BPP         (Bits per pixel: 8, 15, 16, 24, or 32)\n"
            f"  +$18: RTG_STRIDE      (Bytes per scanline)\n"
            f"  +$1C: RTG_SCREEN_BASE (Byte offset in VRAM)\n"
            f"  +$20: RTG_CLUT_IDX    (8-bit CLUT palette index 0..255)\n"
            f"  +$24: RTG_CLUT_RGB    (24-bit 0x00RRGGBB entry; auto-increments index)\n"
            f"  +$28: RTG_BLT_SRC_XY  ((src_x << 16) | src_y)\n"
            f"  +$2C: RTG_BLT_DST_XY  ((dst_x << 16) | dst_y)\n"
            f"  +$30: RTG_BLT_SIZE_WH ((width << 16) | height)\n"
            f"  +$34: RTG_BLT_FG      (32-bit foreground fill/line color)\n"
            f"  +$38: RTG_BLT_CMD     (1=FillRect, 2=BlitCopy, 3=InvertRect, 4=DrawLine)\n"
        )

        install_script = (
            f"; AmigaDOS Installer Script for {name}\n"
            f"Echo \"Installing {name} RTG Drivers to SYS:...\"\n"
            f"Copy Libs/rtg.library SYS:Libs/ CLONE\n"
            f"Copy Libs/cybergraphics.library SYS:Libs/ CLONE\n"
            f"MakeDir SYS:Libs/Picasso96\n"
            f"Copy Libs/{card_lib_name} SYS:Libs/Picasso96/ CLONE\n"
            f"Copy Devs/{mon_name} SYS:Devs/Monitors/ CLONE\n"
            f"Copy Prefs/Picasso96Mode SYS:Prefs/ CLONE\n"
            f"Echo \"Installation complete! Reboot and open SYS:Prefs/ScreenMode.\"\n"
        )

        startup_seq = (
            f"; {name} Driver & Utility Disk\n"
            f"Echo \"{name} ({manuf}, {year})\"\n"
            f"Echo \"AutoConfig ID: {mid}/{pz2} ({bus}) - {def_mb} MB VRAM\"\n"
            f"Echo \"Type 'Execute Install-RTG' to install drivers to SYS:\"\n"
        )

        adf_bytes = build_ofs_adf(vol_name, {
            "S": {
                "Startup-Sequence": startup_seq.encode("latin1"),
            },
            "Libs": {
                "rtg.library": make_amiga_hunk_lib("rtg.library", f"rtg.library 40.3994 (Picasso96 {name})"),
                "cybergraphics.library": make_amiga_hunk_lib("cybergraphics.library", f"cybergraphics.library 42.7 ({name})"),
                card_lib_name: make_amiga_hunk_lib(card_lib_name, f"{card_lib_name} 40.1 ({chip})"),
            },
            "Devs": {
                mon_name: make_amiga_hunk_lib(mon_name, f"{mon_name} 40.1 ({name} Monitor Driver)"),
            },
            "Prefs": {
                "Picasso96Mode": make_amiga_hunk_lib("Picasso96Mode", "Picasso96Mode 2.0 (RTG ScreenMode Editor)"),
                "CGXMode": make_amiga_hunk_lib("CGXMode", "CGXMode 2.7 (CyberGraphX ScreenMode Editor)"),
            },
            "Install-RTG": install_script.encode("latin1"),
            "ReadMe.txt": readme.encode("latin1"),
        })

        adf_path = os.path.join(drv_dir, f"rtg_{slug}_install.adf")
        open(adf_path, "wb").write(adf_bytes)

        man_path = os.path.join(man_dir, f"rtg_{slug}_manual.txt")
        open(man_path, "w", encoding="utf-8").write(readme)

    # Sync roms/, drivers/, and manuals/ to build/x64/Release/
    rel_dir = os.path.join(root, "build", "x64", "Release")
    if os.path.isdir(os.path.join(root, "build")):
        for folder in ["roms", "drivers", "manuals"]:
            src = os.path.join(root, folder)
            dst = os.path.join(rel_dir, folder)
            shutil.copytree(src, dst, dirs_exist_ok=True)

    print("Generated all 26 RTG driver ADFs, 26 manuals, and synced roms/drivers/manuals to Release!")


if __name__ == "__main__":
    main()
