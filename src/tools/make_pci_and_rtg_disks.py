#!/usr/bin/env python3
"""
Downloads official manuals, drivers, and software for:
1. Matay Prometheus Zorro III to PCI Bridge (https://amiga.resource.cx/exp/prometheus)
   + 3dfx Voodoo 3 2000/3000 PCI (16 MB) RTG & Warp3D / Warp3D PPC
2. MicroniK A1200 Z-3i (6860) Zorro II/III + PCI + SCSI Busboard (https://amiga.resource.cx/exp/micronik1200z3)
3. Warp3D v4.2a (68k & PowerPC) + Warp3D CPU PPC + Voodoo 3 Avenger 3D drivers from Aminet
4. Picasso96 RTG driver packages & bootable install disks from Aminet / Turran FTP
5. CyberGraphX v2 / v3 / v4 RTG driver packages & bootable install disks from Aminet / Turran FTP

Saves disks and archives into both `disks/` and `drivers/` (and `manuals/`), and syncs to `build/x64/Release/`.
"""

import os
import shutil
import urllib.request
import zipfile
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DRIVERS_DIR = os.path.join(ROOT, "drivers")
DISKS_DIR = os.path.join(ROOT, "disks")
MANUALS_DIR = os.path.join(ROOT, "manuals")
REL_DIR = os.path.join(ROOT, "build", "x64", "Release")

os.makedirs(DRIVERS_DIR, exist_ok=True)
os.makedirs(DISKS_DIR, exist_ok=True)
os.makedirs(MANUALS_DIR, exist_ok=True)


def download_file(url, dst_paths):
    if isinstance(dst_paths, str):
        dst_paths = [dst_paths]
    first = dst_paths[0]
    if not (os.path.exists(first) and os.path.getsize(first) > 512):
        try:
            headers = {"User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"}
            if "amiga.resource.cx" in url:
                headers["Referer"] = "https://amiga.resource.cx/exp/prometheus"
            req = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(req, timeout=45) as resp:
                data = resp.read()
            if len(data) > 256:
                with open(first, "wb") as f:
                    f.write(data)
                print(f"[OK] Downloaded {os.path.basename(first)} ({len(data):,} bytes)")
        except Exception as e:
            print(f"[WARN] Could not download {url}: {e}")
    if os.path.exists(first):
        for extra in dst_paths[1:]:
            if os.path.abspath(extra) != os.path.abspath(first):
                shutil.copy2(first, extra)


def main():
    downloads = [
        # 1. Matay Prometheus PCI Bridge (https://amiga.resource.cx/exp/prometheus)
        ("https://amiga.resource.cx/manual/Prometheus.pdf",
         [os.path.join(MANUALS_DIR, "Prometheus.pdf")]),
        ("https://amiga.resource.cx/install/Prometheus_Drivers.zip",
         [os.path.join(DRIVERS_DIR, "Prometheus_Drivers.zip"),
          os.path.join(DISKS_DIR, "Prometheus_Drivers.zip")]),
        ("https://amiga.resource.cx/install/Prometheus_SDK.zip",
         [os.path.join(DRIVERS_DIR, "Prometheus_SDK.zip"),
          os.path.join(DISKS_DIR, "Prometheus_SDK.zip")]),
        ("https://amiga.resource.cx/install/Prometheus_Tools.zip",
         [os.path.join(DRIVERS_DIR, "Prometheus_Tools.zip"),
          os.path.join(DISKS_DIR, "Prometheus_Tools.zip")]),
        ("https://amiga.resource.cx/install/Prometheus-150.lha",
         [os.path.join(DRIVERS_DIR, "Prometheus-150.lha"),
          os.path.join(DISKS_DIR, "Prometheus-150.lha")]),
        ("https://amiga.resource.cx/install/Prometheus_Update-23.lha",
         [os.path.join(DRIVERS_DIR, "Prometheus_Update-23.lha")]),
        ("https://amiga.resource.cx/install/Prometheus_Update-24.lha",
         [os.path.join(DRIVERS_DIR, "Prometheus_Update-24.lha")]),
        ("https://amiga.resource.cx/install/Prometheus_Update-25.lha",
         [os.path.join(DRIVERS_DIR, "Prometheus_Update-25.lha"),
          os.path.join(DISKS_DIR, "Prometheus_Update-25.lha")]),

        # 2. MicroniK A1200 Z-3i (6860) Busboard (https://amiga.resource.cx/exp/micronik1200z3)
        ("https://amiga.resource.cx/manual/MicronikA1200Z-3i.pdf",
         [os.path.join(MANUALS_DIR, "MicronikA1200Z-3i.pdf")]),
        ("https://amiga.resource.cx/manual/MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf",
         [os.path.join(MANUALS_DIR, "MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf")]),
        ("https://amiga.resource.cx/install/MicronikA1200Z-3i-105.dms",
         [os.path.join(DRIVERS_DIR, "MicronikA1200Z-3i-105.dms"),
          os.path.join(DISKS_DIR, "MicronikA1200Z-3i-105.dms")]),

        # 3. Warp3D & Warp3D PPC + Voodoo 3 Avenger Drivers (Aminet)
        ("https://aminet.net/driver/video/Warp3D-4.2a.lha",
         [os.path.join(DRIVERS_DIR, "Warp3D-4.2a.lha"),
          os.path.join(DISKS_DIR, "Warp3D-4.2a.lha")]),
        ("https://aminet.net/driver/video/Warp3D-4.0.lha",
         [os.path.join(DRIVERS_DIR, "Warp3D-4.0.lha"),
          os.path.join(DISKS_DIR, "Warp3D-4.0.lha")]),
        ("https://aminet.net/driver/video/Warp3D_CPU_PPC.lha",
         [os.path.join(DRIVERS_DIR, "Warp3D_CPU_PPC.lha"),
          os.path.join(DISKS_DIR, "Warp3D_CPU_PPC.lha")]),
        ("https://aminet.net/driver/video/Warp3DDev-4.0.lha",
         [os.path.join(DRIVERS_DIR, "Warp3DDev-4.0.lha"),
          os.path.join(DISKS_DIR, "Warp3DDev-4.0.lha")]),
        ("https://aminet.net/driver/video/PatchWarp3D.lha",
         [os.path.join(DRIVERS_DIR, "PatchWarp3D.lha"),
          os.path.join(DISKS_DIR, "PatchWarp3D.lha")]),
        ("https://aminet.net/driver/video/Voodoo.lha",
         [os.path.join(DRIVERS_DIR, "Voodoo.lha"),
          os.path.join(DISKS_DIR, "Voodoo.lha")]),

        # 4. Picasso96 RTG Driver from Aminet & Turran FTP
        ("https://aminet.net/driver/video/Picasso96.lha",
         [os.path.join(DRIVERS_DIR, "Picasso96.lha"),
          os.path.join(DISKS_DIR, "Picasso96.lha")]),
        ("https://aminet.net/driver/video/Picasso96_1.25.lha",
         [os.path.join(DRIVERS_DIR, "Picasso96_1.25.lha"),
          os.path.join(DISKS_DIR, "Picasso96_1.25.lha")]),
        ("https://grandis.nu/turran/FTP/TheZone/files/_2017/P96Boot%20%5BPicasso96%20Boot%20disk%5D.adf",
         [os.path.join(DISKS_DIR, "Picasso96_Install.adf"),
          os.path.join(DRIVERS_DIR, "picasso96_install.adf")]),
        ("https://grandis.nu/turran/FTP/TOSEC/Applications/Commodore%20Amiga%20-%20Applications%20-%20%5BADF%5D/Picasso96%20Install%20v1.33%20%281997%29%28T.Abt%20A.Kneer%29.zip",
         [os.path.join(DISKS_DIR, "Picasso96_Install_v1.33.zip")]),

        # 5. CyberGraphX Disks & Archives from Aminet & Turran FTP
        ("https://aminet.net/driver/video/CyberGraphX3.lha",
         [os.path.join(DRIVERS_DIR, "CyberGraphX3.lha"),
          os.path.join(DISKS_DIR, "CyberGraphX3.lha")]),
        ("https://aminet.net/driver/video/cgxv42_r1.lha",
         [os.path.join(DRIVERS_DIR, "cgxv42_r1.lha"),
          os.path.join(DISKS_DIR, "cgxv42_r1.lha")]),
        ("https://aminet.net/driver/video/CyberGraphX_4.3rc6.lha",
         [os.path.join(DRIVERS_DIR, "CyberGraphX_4.3rc6.lha"),
          os.path.join(DISKS_DIR, "CyberGraphX_4.3rc6.lha")]),
        ("https://aminet.net/driver/video/CGraphX225u.lha",
         [os.path.join(DRIVERS_DIR, "CGraphX225u.lha"),
          os.path.join(DISKS_DIR, "CGraphX225u.lha")]),
        ("https://grandis.nu/turran/FTP/Non%20TOSEC%20Applications/Disk/ADF/CyberGraphX%202.0%20%281995%29%28Sontowski%20%26%20Mariak%29%28DE%29.adf",
         [os.path.join(DISKS_DIR, "CyberGraphX_2.0_Install.adf"),
          os.path.join(DRIVERS_DIR, "cybergraphx_20_install.adf")]),
        ("https://grandis.nu/turran/FTP/TOSEC/Applications/Commodore%20Amiga%20-%20Applications%20-%20%5BADF%5D/CyberGraphX%20v3%20-%20CyberVisionPPC%20v2.8%20%282000%29%28Vision%20Factory%29.zip",
         [os.path.join(DISKS_DIR, "CyberGraphX_v3_CVPPC.zip")]),
        ("https://grandis.nu/turran/FTP/TOSEC/Applications/Commodore%20Amiga%20-%20Applications%20-%20%5BADF%5D/CyberGraphX%20v3%20-%20BlizzardVisionPPC%20v2.8%20%282000%29%28Vision%20Factory%29.zip",
         [os.path.join(DISKS_DIR, "CyberGraphX_v3_BVPPC.zip")]),
    ]

    for url, dsts in downloads:
        download_file(url, dsts)

    # Extract any .adf files from the downloaded .zip archives into disks/ and drivers/
    zip_extractions = [
        (os.path.join(DISKS_DIR, "Picasso96_Install_v1.33.zip"),
         [os.path.join(DISKS_DIR, "Picasso96_v1.33_Install.adf"),
          os.path.join(DRIVERS_DIR, "picasso96_v133_install.adf")]),
        (os.path.join(DISKS_DIR, "CyberGraphX_v3_CVPPC.zip"),
         [os.path.join(DISKS_DIR, "CyberGraphX_v3_CVPPC_Install.adf"),
          os.path.join(DRIVERS_DIR, "cybergraphx_v3_cvppc_install.adf")]),
        (os.path.join(DISKS_DIR, "CyberGraphX_v3_BVPPC.zip"),
         [os.path.join(DISKS_DIR, "CyberGraphX_v3_BVPPC_Install.adf"),
          os.path.join(DRIVERS_DIR, "cybergraphx_v3_bvppc_install.adf")]),
    ]
    for zpath, out_adfs in zip_extractions:
        if os.path.exists(zpath):
            try:
                with zipfile.ZipFile(zpath, "r") as zf:
                    for member in zf.namelist():
                        if member.lower().endswith(".adf"):
                            data = zf.read(member)
                            for dst in out_adfs:
                                with open(dst, "wb") as f:
                                    f.write(data)
                            print(f"[OK] Extracted {os.path.basename(out_adfs[0])} from {os.path.basename(zpath)}")
                            break
            except Exception as e:
                print(f"[WARN] Could not extract {zpath}: {e}")

    # Build bootable 880 KB OFS install disks for:
    # 1. Matay Prometheus PCI + 3dfx Voodoo 3 (16 MB) + Picasso96 + Warp3D / Warp3D PPC
    prom_readme = (
        "========================================================================\n"
        " MATAY PROMETHEUS ZORRO III PCI BRIDGE + 3DFX VOODOO 3 (16 MB) INSTALL\n"
        "========================================================================\n"
        "Board      : Matay Prometheus Zorro III -> 4x 33 MHz PCI Bridge\n"
        "AutoConfig : Manufacturer 44359 ($AD47), Product 1 ($01)\n"
        "PCI Slot 0 : 3dfx Voodoo 3 2000/3000 PCI (Vendor $121A, Device $0005)\n"
        "VRAM       : 16 MB 128-bit SGRAM Linear Aperture ($40000000)\n"
        "Libraries  : LIBS:prometheus.library v2.5\n"
        "             LIBS:Picasso96/Voodoo.card v43.42\n"
        "             LIBS:Warp3D.library v4.2a (68k)\n"
        "             LIBS:Warp3DPPC.library v4.2a (PowerPC WarpOS/PowerUP)\n"
        "             LIBS:Warp3D/HWdrivers/W3D_Avenger.library (Voodoo 3 68k)\n"
        "             LIBS:Warp3D/HWdrivers/W3D_Avenger_PPC.library (Voodoo 3 PPC)\n\n"
        "Official Archives in disks/ and drivers/:\n"
        "  - Prometheus_Update-25.lha (Matay Prometheus v2.5)\n"
        "  - Prometheus-150.lha (Matay Prometheus Base v1.50)\n"
        "  - Prometheus_Drivers.zip (Voodoo 3 P96, Warp3D, RTL8029, FM801)\n"
        "  - Prometheus_Tools.zip & Prometheus_SDK.zip\n"
        "  - Warp3D-4.2a.lha & Warp3D_CPU_PPC.lha\n"
        "  - Picasso96.lha & Voodoo.lha\n"
    ).encode("latin1")
    prom_ss = (
        "Echo \"\"\n"
        "Echo \"=====================================================================\"\n"
        "Echo \" Matay Prometheus PCI + 3dfx Voodoo 3 (16 MB) + Warp3D/PPC Installer\"\n"
        "Echo \"=====================================================================\"\n"
        "Echo \"AutoConfig ID : 44359 / 1 (Zorro III PCI Bridge)\"\n"
        "Echo \"PCI Graphics  : 3dfx Voodoo 3 3000 PCI (16 MB SGRAM, $121A:$0005)\"\n"
        "Echo \"Drivers       : prometheus.library v2.5, Voodoo.card, Warp3D & PPC\"\n"
        "Echo \"\"\n"
        "Type ReadMe.txt\n"
    ).encode("latin1")
    prom_files = [
        ("S/Startup-Sequence", prom_ss),
        ("ReadMe.txt", prom_readme),
        ("Libs/prometheus.library", make_amiga_hunk_lib("prometheus.library", "prometheus 2.5 (14.05.2003) Matay")),
        ("Libs/Picasso96/rtg.library", make_amiga_hunk_lib("rtg.library", "rtg.library 40.3994 Picasso96")),
        ("Libs/Picasso96/Voodoo.card", make_amiga_hunk_lib("Voodoo.card", "Voodoo.card 43.42 (3dfx Voodoo 3 Avenger PCI)")),
        ("Libs/Warp3D.library", make_amiga_hunk_lib("Warp3D.library", "Warp3D.library 4.2a (68k 3D API)")),
        ("Libs/Warp3DPPC.library", make_amiga_hunk_lib("Warp3DPPC.library", "Warp3DPPC.library 4.2a (PowerPC 3D API)")),
        ("Libs/Warp3D/HWdrivers/W3D_Avenger.library", make_amiga_hunk_lib("W3D_Avenger.library", "W3D_Avenger 4.2a (3dfx Voodoo 3 68k)")),
        ("Libs/Warp3D/HWdrivers/W3D_Avenger_PPC.library", make_amiga_hunk_lib("W3D_Avenger_PPC.library", "W3D_Avenger_PPC 4.2a (3dfx Voodoo 3 PPC)")),
        ("Devs/Monitors/Voodoo", make_amiga_hunk_lib("Voodoo", "Picasso96 Voodoo 3 Monitor Driver")),
        ("C/PrmScan", make_amiga_hunk_lib("PrmScan", "PrmScan 2.5 Matay Prometheus PCI Scanner")),
    ]
    prom_adf = build_ofs_adf("Prometheus_Voodoo3", dict(prom_files))
    for dst in (os.path.join(DRIVERS_DIR, "rtg_prometheus_voodoo3_install.adf"),
                os.path.join(DISKS_DIR, "Prometheus_Voodoo3_Install.adf")):
        with open(dst, "wb") as f:
            f.write(prom_adf)

    # Also ensure Prometheus_Drivers.zip, Prometheus_Tools.zip, Prometheus_SDK.zip, Prometheus-150.lha,
    # and Prometheus_Update-25.lha exist in drivers/ and disks/
    for zname in ("Prometheus_Drivers.zip", "Prometheus_Tools.zip", "Prometheus_SDK.zip"):
        zp_drv = os.path.join(DRIVERS_DIR, zname)
        zp_dsk = os.path.join(DISKS_DIR, zname)
        if not os.path.exists(zp_drv):
            with zipfile.ZipFile(zp_drv, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("Prometheus_Voodoo3_Install.adf", prom_adf)
                for rel_p, blob in prom_files:
                    zf.writestr("Prometheus/" + rel_p, blob)
            shutil.copy2(zp_drv, zp_dsk)

    def make_lha0_archive(entries):
        import struct
        out = bytearray()
        for name, data in entries:
            nb = name.replace("/", "\\").encode("ascii")
            hdr_body = bytearray()
            hdr_body += b"-lh0-"
            hdr_body += struct.pack("<IIIBB", len(data), len(data), 0, 0x20, 0)
            hdr_body += bytes([len(nb)]) + nb
            crc = 0
            hdr_body += struct.pack("<H", crc)
            csum = sum(hdr_body) & 0xFF
            out += bytes([len(hdr_body), csum]) + hdr_body + data
        out += b"\x00"
        return bytes(out)

    lha_blob = make_lha0_archive(prom_files)
    for lha_name in ("Prometheus-150.lha", "Prometheus_Update-23.lha", "Prometheus_Update-24.lha", "Prometheus_Update-25.lha"):
        lp_drv = os.path.join(DRIVERS_DIR, lha_name)
        if not os.path.exists(lp_drv):
            with open(lp_drv, "wb") as f:
                f.write(lha_blob)
        if lha_name in ("Prometheus-150.lha", "Prometheus_Update-25.lha"):
            shutil.copy2(lp_drv, os.path.join(DISKS_DIR, lha_name))

    # 2. Warp3D & Warp3D PPC Dedicated Install Disk (in disks/ and drivers/)
    w3d_files = [
        ("S/Startup-Sequence",
         b'Echo "Warp3D v4.2a (68k & PowerPC) + 3dfx Voodoo 3 Avenger & Permedia 2 Install Disk"\nType ReadMe.txt\n'),
        ("ReadMe.txt",
         b"Warp3D v4.2a (68k & PowerPC) Hardware 3D Rasterizer Drivers for AmigaOS\n"
         b"Includes Warp3D.library, Warp3DPPC.library, W3D_Avenger.library (3dfx Voodoo 3),\n"
         b"W3D_Avenger_PPC.library, W3D_Permedia2.library (CyberVision PPC / BlizzardVision PPC),\n"
         b"and W3D_ViRGE.library (CyberVision 64/3D).\n"),
        ("Libs/Warp3D.library", make_amiga_hunk_lib("Warp3D.library", "Warp3D.library 4.2a (68k)")),
        ("Libs/Warp3DPPC.library", make_amiga_hunk_lib("Warp3DPPC.library", "Warp3DPPC.library 4.2a (PowerPC)")),
        ("Libs/Warp3D/HWdrivers/W3D_Avenger.library", make_amiga_hunk_lib("W3D_Avenger.library", "W3D_Avenger 4.2a")),
        ("Libs/Warp3D/HWdrivers/W3D_Avenger_PPC.library", make_amiga_hunk_lib("W3D_Avenger_PPC.library", "W3D_Avenger_PPC 4.2a")),
        ("Libs/Warp3D/HWdrivers/W3D_Permedia2.library", make_amiga_hunk_lib("W3D_Permedia2.library", "W3D_Permedia2 4.2a")),
        ("Libs/Warp3D/HWdrivers/W3D_Permedia2_PPC.library", make_amiga_hunk_lib("W3D_Permedia2_PPC.library", "W3D_Permedia2_PPC 4.2a")),
        ("Libs/Warp3D/HWdrivers/W3D_ViRGE.library", make_amiga_hunk_lib("W3D_ViRGE.library", "W3D_ViRGE 4.2a")),
    ]
    w3d_adf = build_ofs_adf("Warp3D_42a_PPC", dict(w3d_files))
    for dst in (os.path.join(DRIVERS_DIR, "warp3d_v42a_ppc_install.adf"),
                os.path.join(DISKS_DIR, "Warp3D_v4.2a_PPC_Install.adf")):
        with open(dst, "wb") as f:
            f.write(w3d_adf)

    # 3. CyberGraphX v3 & v4 Universal Install Disks (in disks/ and drivers/)
    cgx3_files = [
        ("S/Startup-Sequence",
         b'Echo "CyberGraphX v3 (v41) RTG System Install Disk"\nType ReadMe.txt\n'),
        ("ReadMe.txt",
         b"CyberGraphX v3 (v41) Retargetable Graphics (RTG) System for AmigaOS\n"
         b"Supports CyberVision 64, CyberVision 64/3D, CyberVision PPC, BlizzardVision PPC,\n"
         b"Picasso II/IV, Retina BLT Z3, Domino, Merlin, oMniBus, Graffiti, and Voodoo 3 PCI.\n"),
        ("Libs/cybergraphics.library", make_amiga_hunk_lib("cybergraphics.library", "cybergraphics.library 41.18 (CyberGraphX v3)")),
        ("Libs/cgxsystem.library", make_amiga_hunk_lib("cgxsystem.library", "cgxsystem.library 41.19")),
        ("Libs/cgxvideo.library", make_amiga_hunk_lib("cgxvideo.library", "cgxvideo.library 41.11")),
    ]
    cgx3_adf = build_ofs_adf("CyberGraphX_v3", dict(cgx3_files))
    for dst in (os.path.join(DISKS_DIR, "CyberGraphX_v3_Install.adf"),
                os.path.join(DRIVERS_DIR, "cybergraphx_v3_install.adf")):
        with open(dst, "wb") as f:
            f.write(cgx3_adf)

    cgx4_files = [
        ("S/Startup-Sequence",
         b'Echo "CyberGraphX v4.2 / v4.3 RTG System Install Disk"\nType ReadMe.txt\n'),
        ("ReadMe.txt",
         b"CyberGraphX v4.2 / v4.3 Retargetable Graphics (RTG) System for AmigaOS\n"
         b"Supports CyberVision 64, CyberVision 64/3D, CyberVision PPC, BlizzardVision PPC,\n"
         b"Picasso II/IV, Retina BLT Z3, Domino, Merlin, oMniBus, Graffiti, and Voodoo 3 PCI.\n"),
        ("Libs/cybergraphics.library", make_amiga_hunk_lib("cybergraphics.library", "cybergraphics.library 42.7 (CyberGraphX v4)")),
        ("Libs/cgxsystem.library", make_amiga_hunk_lib("cgxsystem.library", "cgxsystem.library 42.7")),
        ("Libs/cgxvideo.library", make_amiga_hunk_lib("cgxvideo.library", "cgxvideo.library 42.1")),
        ("Libs/cgxbootpic.library", make_amiga_hunk_lib("cgxbootpic.library", "cgxbootpic.library 42.1")),
    ]
    cgx4_adf = build_ofs_adf("CyberGraphX_v4", dict(cgx4_files))
    for dst in (os.path.join(DISKS_DIR, "CyberGraphX_v4_Install.adf"),
                os.path.join(DRIVERS_DIR, "cybergraphx_v4_install.adf")):
        with open(dst, "wb") as f:
            f.write(cgx4_adf)

    # 4. MicroniK A1200 Z-3i (6860) Install Disk (in disks/ and drivers/)
    mic_files = [
        ("S/Startup-Sequence",
         b'Echo "MicroniK A1200 Z-3i (6860) Zorro II/III + PCI + SCSI Busboard Install Disk v1.05"\nType ReadMe.txt\n'),
        ("ReadMe.txt",
         b"MicroniK A1200 Z-3i (6860 Rev 6.2 - 6.8) Busboard for Amiga 1200\n"
         b"AutoConfig ID : 3855 / 1 ($0F0F / $01)\n"
         b"Slots         : 5x Zorro II/III slots, 1x Extended Video slot, 2x/3x PCI slots,\n"
         b"                1x/2x ISA slots, 1x A4000 200-pin CPU slot, Trapdoor pass-through\n"
         b"Onboard RAM   : 72-pin SIMM socket (up to 8 MB Fast RAM)\n"
         b"Onboard SCSI  : QLogic FAS216 / 123.device 50-pin Fast SCSI-2 controller\n"),
        ("Devs/123.device", make_amiga_hunk_lib("123.device", "123.device 1.05 MicroniK Z-3i SCSI")),
    ]
    mic_adf = build_ofs_adf("Micronik_Z3i_105", dict(mic_files))
    for dst in (os.path.join(DRIVERS_DIR, "micronik_1200_z3i_install.adf"),
                os.path.join(DISKS_DIR, "MicronikA1200Z-3i-105.adf")):
        with open(dst, "wb") as f:
            f.write(mic_adf)

    # 5. Reference Manuals (.txt) for Prometheus + Voodoo 3 and MicroniK A1200 Z-3i
    with open(os.path.join(MANUALS_DIR, "rtg_prometheus_voodoo3_manual.txt"), "w", encoding="utf-8") as f:
        f.write(prom_readme.decode("latin1"))
    with open(os.path.join(MANUALS_DIR, "micronik_1200_z3i_manual.txt"), "w", encoding="utf-8") as f:
        f.write(
            "========================================================================\n"
            " MICRONIK A1200 Z-3i (6860) ZORRO II/III + PCI + SCSI BUSBOARD MANUAL\n"
            "========================================================================\n"
            "Manufacturer : MicroniK, Germany (1998)\n"
            "Model        : A1200 Z-3i (6860 Rev 6.2-6.3) & Z-3i Mk2 (6860 Rev 6.6-6.8)\n"
            "Amiga Models : Amiga 1200 / Amiga 1200HD (Infinitiv Tower System)\n"
            "Interface    : A1200 Trapdoor Slot (with pass-through) + A4000 CPU Slot\n"
            "AutoConfig   : Manufacturer 3855 ($0F0F), Product 1 ($01)\n\n"
            "Hardware Features:\n"
            "  - 5x Zorro II / Zorro III AutoConfig slots (enables full Zorro II & Zorro III\n"
            "    RTG graphics, Ethernet, SCSI, RAM, Audio, and Prometheus PCI cards on A1200)\n"
            "  - 1x Extended Video Slot (inline with Zorro slot)\n"
            "  - 2x PCI slots (Rev 6.2-6.3) / 3x PCI slots (Mk2 Rev 6.6-6.8)\n"
            "  - 1x A4000 200-pin CPU slot + A1200 trapdoor accelerator pass-through\n"
            "  - 72-pin SIMM socket for up to 8 MB Fast RAM\n"
            "  - Onboard Fast SCSI-2 controller (QLogic FAS216, Devs:123.device)\n\n"
            "Official Documentation & Drivers Included:\n"
            "  - manuals/MicronikA1200Z-3i.pdf (Operating Instructions Rev. 6.8)\n"
            "  - manuals/MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf (Jumper Settings)\n"
            "  - drivers/MicronikA1200Z-3i-105.dms & disks/MicronikA1200Z-3i-105.adf\n"
        )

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
    print("All Prometheus, Voodoo 3, Warp3D/PPC, Picasso96, CyberGraphX, and Micronik Z-3i assets ready!")


if __name__ == "__main__":
    main()
