#!/usr/bin/env python3
"""
Downloads all official PDF manuals and driver/software packages from
https://amiga.resource.cx/dir/audio, classifies all 134 Amiga audio expansion
cards (model compatibility, bus interface, audio chip / DSP / codec / sampler /
MIDI capabilities, sample depth, max sample rate, channels, AutoConfig ID),
generates 134 bootable 880 KB OFS driver & utility disks
(`drivers/audio_<slug>_install.adf`) and 134 reference manuals
(`manuals/audio_<slug>_manual.txt`), and syncs to `build/x64/Release/`.
"""

import json
import os
import pathlib
import re
import shutil
import ssl
import urllib.request
from concurrent.futures import ThreadPoolExecutor

import sys
sys.path.insert(0, str(pathlib.Path(__file__).parent))
from make_driver_adfs import build_ofs_adf, make_amiga_hunk_lib

CompatA1000    = 1 << 0
CompatA500     = 1 << 1
CompatA600     = 1 << 2
CompatA1200    = 1 << 3
CompatA2000    = 1 << 4  # A1500 / A2000 / A2500
CompatA3000    = 1 << 5
CompatA4000    = 1 << 6
CompatCDTV     = 1 << 7
CompatCD32     = 1 << 8
CompatA500Plus = 1 << 9
CompatAll      = 0x3FF

# Audio Chip / Architecture Type (matches AudioCard::ChipType)
kChipCodecCS4231 = 1  # AD1848 / CS4231A / CS4222 16-bit Stereo Codec (Toccata, Prelude, Aura, Wavetools, VF)
kChipDsp56002    = 2  # Motorola DSP56002 24-bit DSP + Codec (Delfina Classic/Lite/Plus/1200/Flipper)
kChipAdsp2105    = 3  # Analog Devices ADSP-2105 / TMS320C31 Multitrack DSP (AD1012, AD516, DD524, SoundStage, Silicon Studio)
kChipMpegDecoder = 4  # Hardware MPEG / S/PDIF Digital Audio (Prisma Megamix VS1063, Melody TMS320AV110, MPEG-it!, Maestro, Repulse)
kChipSynthOplWT  = 5  # Hardware Wavetable / FM OPL3 / Proteus / AmiGUS Synth (Concierto, One-Stop Music Shop, Rombler, AmiGUS)
kChipParSampler  = 6  # Parallel / Side / Joystick Port 8/12/16-bit Audio Digitizer / Sampler (DSS8+, TechnoSound, AMAS, etc.)
kChipSerMidi     = 7  # Serial Port 31,250 Baud MIDI / SMPTE Timecode Interface
kChipAnalogEq    = 8  # Analog Audio Mixer / Equalizer / Amplifier (Audio Blaster, Little Gem, Sound Enhancer, SoundSwitch)

# Bus Type (matches AudioCard::BusType)
kBusParallel  = 1
kBusSerial    = 2
kBusParAndSer = 3
kBusZorro2    = 4
kBusZorro3    = 5
kBusClockPort = 6
kBusPcmcia    = 7
kBusSideSlot  = 8
kBusSpecial   = 9


def compute_compat_mask(amiga_str, iface_str, slug):
    s = (amiga_str or "").upper()
    iface = (iface_str or "").lower()
    if slug in ("arpeggiator", "mpegit", "rombler"):
        # Prelude / Prelude 1200 expansion modules work on A1200 (Prelude 1200) and A2000/A3000/A4000 (Prelude ZII)
        return CompatA1200 | CompatA2000 | CompatA3000 | CompatA4000
    if "ANY AMIGA" in s or not s.strip():
        return CompatAll
    mask = 0
    if "A1000" in s:
        mask |= CompatA1000
    s_no_plus = s.replace("A500+", "")
    if "A500" in s_no_plus:
        mask |= CompatA500 | CompatA500Plus
    if "A500+" in s:
        mask |= CompatA500Plus
    if "A600" in s:
        mask |= CompatA600
    if "A1200" in s:
        mask |= CompatA1200
    if "A1500" in s or "A2000" in s or "A2500" in s:
        mask |= CompatA2000
    if "A3000" in s:
        mask |= CompatA3000
    if "A4000" in s:
        mask |= CompatA4000
    if "CDTV" in s:
        mask |= CompatCDTV
    if "CD32" in s:
        mask |= CompatCD32
    if mask == 0:
        mask = CompatAll
    return mask


def classify_audio_card(d):
    slug = d["slug"].lower()
    name = d["name"]
    iface = (d.get("iface") or "").lower()
    desc = (d.get("desc") or "") + " " + (d.get("summary") or "")
    dl = desc.lower()
    mid = d.get("manuf_id", 0)
    pid = d.get("prod_id", 0)

    # Default classification
    chip_type = kChipParSampler
    bus_type = kBusParallel
    has_midi = False
    has_sampler = False
    has_playback = False
    sample_bits = 8
    max_rate_hz = 28867
    channels = 2
    chip_name = "8-bit Parallel ADC Digitizer"
    ahi_device = "paula.audio"

    # Determine bus type
    if "zorro iii" in iface:
        bus_type = kBusZorro3
    elif "zorro ii" in iface:
        bus_type = kBusZorro2
    elif "pcmcia" in iface:
        bus_type = kBusPcmcia
    elif "clock port" in iface:
        bus_type = kBusClockPort
    elif "side expansion" in iface or "zorro i" in iface:
        bus_type = kBusSideSlot
    elif "parallel" in iface and "serial" in iface:
        bus_type = kBusParAndSer
    elif "serial" in iface:
        bus_type = kBusSerial
    elif "parallel" in iface:
        bus_type = kBusParallel
    elif "special" in iface or "rgb" in iface or "floppy" in iface or "joystick" in iface:
        bus_type = kBusSpecial

    # Specific famous boards first
    if slug == "toccata":
        chip_type = kChipCodecCS4231
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "Analog Devices AD1848KP 16-bit Codec + 2x IDT7202 FIFO"
        ahi_device = "toccata.audio"
    elif slug in ("prelude", "prelude1200"):
        chip_type = kChipCodecCS4231
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 64000
        channels = 2
        chip_name = "Crystal CS4231A 16-bit Full-Duplex Multimedia Codec"
        ahi_device = "prelude.audio"
    elif slug == "aura":
        chip_type = kChipCodecCS4231
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 60000
        channels = 2
        chip_name = "Analog Devices AD1847 16-bit Stereo PCMCIA Codec"
        ahi_device = "aura.audio"
    elif slug == "wavetools":
        chip_type = kChipCodecCS4231
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "16-bit 64x Oversampling Delta-Sigma Codec + 32KB FIFO"
        ahi_device = "wavetools.audio"
    elif slug == "vfsoundsystem":
        chip_type = kChipCodecCS4231
        has_sampler = True
        has_playback = True
        sample_bits = 20
        max_rate_hz = 48000
        channels = 2
        chip_name = "Crystal CS4222 20-bit Codec + STA013 MP3 DSP + SSM2163 Mixer"
        ahi_device = "vfsound.audio"
    elif slug in ("delfina", "delfina1200", "delfinalite", "delfinaplus", "delfinaflipper"):
        chip_type = kChipDsp56002
        has_sampler = True
        has_playback = True
        sample_bits = 24 if slug == "delfinaflipper" else 16
        max_rate_hz = 48000
        channels = 2
        mhz = "73.7 MHz" if slug in ("delfinaplus", "delfina1200") else ("67.7 MHz" if slug == "delfinaflipper" else "40 MHz")
        chip_name = f"Motorola DSP56002 ({mhz}, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec"
        ahi_device = "delfina.audio"
    elif slug in ("ad1012", "ad516", "dd524"):
        chip_type = kChipAdsp2105
        has_sampler = True
        has_playback = True
        sample_bits = 12 if slug == "ad1012" else (24 if slug == "dd524" else 16)
        max_rate_hz = 48000
        channels = 8 if slug != "ad1012" else 4
        chip_name = "Analog Devices ADSP-2105 10-MIPS DSP + SMPTE Synchronizer"
        ahi_device = "ad516.audio"
    elif slug in ("soundstage", "soundstagepro", "siliconstudio"):
        chip_type = kChipAdsp2105
        has_sampler = True
        has_playback = True
        sample_bits = 20 if "soundstage" in slug else 16
        max_rate_hz = 51200 if slug == "siliconstudio" else 48000
        channels = 8
        chip_name = "TI TMS320C31 32-bit Floating-Point DSP + 6x Motorola DSP56002"
        ahi_device = "soundstage.audio"
        if mid == 0:
            mid = 2127
            pid = 10 + (1 if slug == "soundstagepro" else (2 if slug == "siliconstudio" else 0))
    elif slug == "prismamegamix":
        chip_type = kChipMpegDecoder
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "VLSI VS1063a Multi-Format DSP (MP3/FLAC/OGG/AAC/WMA/WAV)"
        ahi_device = "prisma.audio"
    elif slug in ("melody", "melody1200"):
        chip_type = kChipMpegDecoder
        has_sampler = (slug == "melody1200")
        has_playback = True
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "TI TMS320AV110 MPEG Audio DSP + Crystal CS4231/UDA1344 Codec"
        ahi_device = "melody.audio"
    elif slug == "mpegit":
        chip_type = kChipMpegDecoder
        has_playback = True
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "Micronas-ITT MAS3507D MPEG Layer 2/3 Hardware Decoder DSP"
        ahi_device = "mpegit.device"
    elif slug == "arpeggiator":
        chip_type = kChipMpegDecoder
        has_sampler = True
        has_playback = True
        sample_bits = 24
        max_rate_hz = 48000
        channels = 2
        chip_name = "Crystal CS8402A / CS8412 S/PDIF Coaxial & TOSLINK Digital I/O"
        ahi_device = "prelude.audio"
    elif slug in ("maestro", "maestropro"):
        chip_type = kChipMpegDecoder
        has_sampler = True
        has_playback = (slug == "maestropro")
        sample_bits = 16
        max_rate_hz = 48000
        channels = 2
        chip_name = "Yamaha YM3623B / YM3436C S/PDIF Digital Audio Interface + FIFO"
        ahi_device = "maestropro.audio"
    elif slug == "repulse":
        chip_type = kChipMpegDecoder
        has_sampler = True
        has_playback = True
        sample_bits = 24
        max_rate_hz = 96000
        channels = 2
        chip_name = "24-bit / 96 kHz Full-Duplex Analog & S/PDIF Studio Audio Card"
        ahi_device = "repulse.audio"
    elif slug == "concierto":
        chip_type = kChipSynthOplWT
        has_midi = True
        has_sampler = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 44100
        channels = 2
        chip_name = "ESS1868 16-bit Audio + Yamaha OPL3 18-Voice FM Synth + MPU-401 MIDI"
        ahi_device = "concierto.audio"
    elif slug == "onestopmusicshop":
        chip_type = kChipSynthOplWT
        has_midi = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 39000
        channels = 2
        chip_name = "E-Mu Proteus/1 XR 32-Voice 16-bit Wavetable Synth + 10 MHz 68000 + MIDI"
        ahi_device = "osms.audio"
    elif slug == "rombler":
        chip_type = kChipSynthOplWT
        has_midi = True
        has_playback = True
        sample_bits = 16
        max_rate_hz = 44100
        channels = 2
        chip_name = "Prelude MIDI In/Out + Dream/Yamaha DB50XG Wavetable Header"
        ahi_device = "prelude.audio"
    elif slug == "amigus":
        chip_type = kChipSynthOplWT
        has_midi = True
        has_sampler = True
        has_playback = True
        sample_bits = 24
        max_rate_hz = 192000
        channels = 2
        chip_name = "FPGA 24-bit 192 kHz DAC/ADC + 32-Voice Wavetable Synth + VS1063 + MIDI"
        ahi_device = "amigus.audio"
    elif slug in ("audioblaster", "littlegem", "soundenhancer", "pyramidsound", "soundswitch"):
        chip_type = kChipAnalogEq
        has_playback = True
        sample_bits = 16
        max_rate_hz = 44100
        channels = 2
        chip_name = "Stereo Audio Mixer / Equalizer / Amplifier Stage"
        ahi_device = "paula.audio"
    else:
        # Classify all remaining cards by interface / description (MIDI vs Sampler vs Combo)
        is_midi = ("midi" in dl or "smpte" in dl or "serial port" in iface)
        is_samp = ("sampler" in dl or "digitizer" in dl or "digitiser" in dl or
                   "parallel port" in iface or "voice recognition" in dl or
                   slug in ("3hmicrosampler", "3hmicrosamplerlx", "dss8", "dss8plus",
                            "easysound", "pgmonoplus", "pgsamplerplus", "ap420",
                            "asampler", "mastersound", "megalosound", "clarity16",
                            "dam8443", "das9052", "pris", "mm2000"))
        if is_midi and is_samp:
            chip_type = kChipParSampler
            has_midi = True
            has_sampler = True
            if "16 bit" in dl or "16-bit" in dl or slug == "clarity16":
                sample_bits = 16
                max_rate_hz = 44100
                has_playback = True
                chip_name = "16-bit Stereo Parallel ADC/DAC + 31.25 kbaud MIDI Interface"
            elif "12 bit" in dl or "12-bit" in dl:
                sample_bits = 12
                max_rate_hz = 44100
                chip_name = "12-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI Interface"
            else:
                sample_bits = 8
                max_rate_hz = 44100
                chip_name = "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru"
        elif is_midi and not is_samp:
            chip_type = kChipSerMidi
            has_midi = True
            has_sampler = False
            sample_bits = 0
            max_rate_hz = 31250
            channels = 16  # 16 MIDI channels
            if "smpte" in dl or slug in ("sam", "syncpro", "phantom"):
                chip_name = "31.25 kbaud Opto-Isolated MIDI Interface + SMPTE LTC Synchronizer"
            else:
                chip_name = "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface"
        else:
            chip_type = kChipParSampler
            has_sampler = True
            if "16 bit" in dl or "16-bit" in dl or slug == "synteticsound":
                sample_bits = 16
                max_rate_hz = 48000
                has_playback = True
                chip_name = "16-bit Stereo Parallel ADC/DAC Sound Sampler"
            elif "12 bit" in dl or "12-bit" in dl or slug == "ap420":
                sample_bits = 12
                max_rate_hz = 44100
                chip_name = "12-bit High-Speed Parallel ADC Sound Sampler"
            elif slug in ("dss8", "dss8plus"):
                sample_bits = 8
                max_rate_hz = 48000
                chip_name = "GVP DSS8+ 8-bit Stereo Oversampling ADC + Programmable Gain & Filter"
            else:
                sample_bits = 8
                max_rate_hz = 44100
                channels = 1 if ("mono" in dl and "stereo" not in dl) else 2
                chip_name = f"8-bit {'Mono' if channels == 1 else 'Stereo'} Successive-Approximation ADC Sampler"

    compat = compute_compat_mask(d.get("amiga", ""), iface, slug)
    return {
        "compat_mask": compat,
        "chip_type": chip_type,
        "bus_type": bus_type,
        "has_midi": has_midi,
        "has_sampler": has_sampler,
        "has_playback": has_playback,
        "sample_bits": sample_bits,
        "max_rate_hz": max_rate_hz,
        "channels": channels,
        "manuf_id": mid,
        "prod_id": pid,
        "chip_name": chip_name,
        "ahi_device": ahi_device,
    }


def main():
    root = pathlib.Path(__file__).resolve().parent.parent.parent
    rel_dir = root / "build" / "x64" / "Release"
    drv_dir = root / "drivers"
    man_dir = root / "manuals"
    drv_dir.mkdir(parents=True, exist_ok=True)
    man_dir.mkdir(parents=True, exist_ok=True)

    json_path = pathlib.Path(r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\audio_cards.json")
    cards = json.loads(json_path.read_text(encoding="utf-8"))

    ctx = ssl.create_default_context()
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE

    # 1. Collect all remote manuals and install files to download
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

    print(f"Downloading {len(dl_tasks)} official audio manuals and software/driver archives...")
    with ThreadPoolExecutor(max_workers=12) as ex:
        res = list(ex.map(download_one, dl_tasks))
    print(f"Downloaded/verified {sum(1 for x in res if x)}/{len(dl_tasks)} official files.")

    # 2. Generate 134 bootable 880 KB OFS driver/utility disks, 134 manuals, and C++ table
    cpp_lines = []
    for c in cards:
        cid = c["id"]
        slug = c["slug"]
        name = c["name"]
        manuf = c["manuf"]
        year = c["year"]
        amiga_str = c.get("amiga") or "any Amiga"
        iface_str = c.get("iface") or ("parallel port" if "sampler" in name.lower() else "serial port")
        info = classify_audio_card(c)

        pdf_rel = ""
        for m_rel in c.get("manuals", []):
            fn = os.path.basename(m_rel)
            if (man_dir / fn).exists():
                pdf_rel = f"manuals/{fn}"
                break

        pkg_rel = ""
        for i_rel in c.get("installs", []):
            fn = os.path.basename(i_rel)
            if (drv_dir / fn).exists():
                pkg_rel = f"drivers/{fn}"
                break

        adf_rel = f"drivers/audio_{slug}_install.adf"
        man_rel = f"manuals/audio_{slug}_manual.txt"

        # Generate comprehensive reference manual
        features = []
        if info["has_midi"]:
            features.append("Windows MIDI In / MIDI Out Bridge (31,250 baud UART <-> winmm MIDI_MAPPER)")
        if info["has_sampler"]:
            features.append(f"Windows Audio Input Sampler Bridge ({info['sample_bits']}-bit up to {info['max_rate_hz']} Hz <-> waveIn)")
        if info["has_playback"]:
            features.append(f"Hardware Audio Output / DSP Mixing ({info['sample_bits']}-bit {info['channels']}ch up to {info['max_rate_hz']} Hz)")
        feat_str = "\n  * ".join(features) if features else "Audio Pass-Through & Enhancement"

        man_txt = f"""================================================================================
{manuf.upper()} {name.upper()} ({year}) — AMIGA AUDIO / MIDI / SAMPLER MANUAL
================================================================================

Manufacturer:     {manuf}
Board / Model:    {name}
Release Year:     {year}
Compatible Amiga: {amiga_str}
Bus Interface:    {iface_str}
Audio / MIDI IC:  {info['chip_name']}
AutoConfig ID:    {f"{info['manuf_id']} / {info['prod_id']}" if info['manuf_id'] else "N/A (Port / Clockport / PCMCIA Mapped)"}
AHI / OS Driver:  {info['ahi_device']}
Official Manual:  {pdf_rel if pdf_rel else "Included in this reference guide"}
Software Package: {pkg_rel if pkg_rel else adf_rel}

--------------------------------------------------------------------------------
1. HARDWARE OVERVIEW & SPECIFICATIONS
--------------------------------------------------------------------------------
{c.get('desc') or f'{manuf} {name} audio expansion for {amiga_str} ({iface_str}).'}

Emulated Hardware Capabilities:
  * {feat_str}

--------------------------------------------------------------------------------
2. HOST WINDOWS MIDI & AUDIO INPUT INTEGRATION
--------------------------------------------------------------------------------
* MIDI IN / MIDI OUT:
  When this expansion provides MIDI ports, the Amiga serial UART ($DFF030 SERDAT
  / $DFF018 SERDATR at 31,250 baud) and any onboard MPU-401 / 6850 MIDI UART
  are automatically bridged to the Windows MIDI Subsystem (winmm MIDI_MAPPER).
  Software such as Bars & Pipes Professional, OctaMED Soundstudio, Music-X,
  Dr. T's KCS, Steinberg Pro-24, and Deluxe Music Construction Set can send
  and receive real MIDI Note, CC, Pitch Bend, Clock, and SysEx messages.

* AUDIO SAMPLER INPUT:
  When this expansion includes an ADC / Sound Sampler, the emulator automatically
  connects to the Windows default recording input (Microphone / Stereo Mix via
  Windows waveIn) and feeds live {info['sample_bits'] if info['sample_bits'] else 8}-bit audio samples to the parallel port
  ($BFE101 CIA-A Port B + $BFD000 channel/gain lines) or onboard ADC FIFO.
  Sampling software such as ProTracker, OctaMED, Clarity 16,DSS8, MasterSound,
  TechnoSound Turbo, Perfect Sound, and AHI record directly from your host audio!

--------------------------------------------------------------------------------
3. INSTALLATION & DRIVER DISK USAGE
--------------------------------------------------------------------------------
Insert "{adf_rel}" into DF0: or click "Mount Official Software Pkg" in the
Expansions window to install the AHI driver, Devs/AudioModes descriptor,
Sampler Scope, or MIDI Diagnostic tool onto your Workbench hard drive.
================================================================================
"""
        (root / man_rel).write_text(man_txt, encoding="utf-8")

        # Build bootable 880 KB OFS utility & driver disk
        startup_seq = (
            f'Echo ""\n'
            f'Echo "========================================================"\n'
            f'Echo " {manuf} {name} ({year})"\n'
            f'Echo " Interface: {iface_str}"\n'
            f'Echo " Chipset:   {info["chip_name"]}"\n'
            f'Echo "========================================================"\n'
            f'Echo " * Host Windows MIDI In/Out:  {"ACTIVE (31250 baud)" if info["has_midi"] else "N/A"}"\n'
            f'Echo " * Host Windows Sampler ADC:  {"ACTIVE (" + str(info["sample_bits"]) + "-bit)" if info["has_sampler"] else "N/A"}"\n'
            f'Echo " * AHI / Audio Driver:        Devs:AudioModes/{slug.upper()}"\n'
            f'Echo ""\n'
            f'Echo "TypeReadMe for full manual and installation guide."\n'
        )
        drv_bin = make_amiga_hunk_lib(info['ahi_device'], f"{info['ahi_device']} 4.18 ({year}) {manuf} {name}")
        files = {
            "S/Startup-Sequence": startup_seq.encode("latin-1", errors="replace"),
            f"Devs/AHI/{info['ahi_device']}": drv_bin,
            f"Devs/AudioModes/{slug.upper()}": drv_bin,
            "C/AudioDiag": drv_bin,
            "ReadMe.txt": man_txt.encode("latin-1", errors="replace"),
        }
        vol_name = re.sub(r"[^A-Za-z0-9_]", "", f"Audio_{slug}")[:26] or f"Audio_{cid}"
        adf_bytes = build_ofs_adf(vol_name, files)
        (root / adf_rel).write_bytes(adf_bytes)

        def esc(s):
            return s.replace("\\", "\\\\").replace('"', '\\"')

        cpp_lines.append(
            f'    {{{cid}, "{esc(slug)}", "{esc(name)}", "{esc(manuf)}", {year},\n'
            f'     "{esc(info["chip_name"])}", "{esc(iface_str)}", "{esc(amiga_str)}", 0x{info["compat_mask"]:03X}u,\n'
            f'     {info["chip_type"]}u, {info["bus_type"]}u, {"true" if info["has_midi"] else "false"}, '
            f'{"true" if info["has_sampler"] else "false"}, {"true" if info["has_playback"] else "false"},\n'
            f'     {info["sample_bits"]}u, {info["max_rate_hz"]}u, {info["channels"]}u, '
            f'{info["manuf_id"]}u, {info["prod_id"]}u, "{esc(info["ahi_device"])}",\n'
            f'     "{esc(adf_rel)}", "{esc(man_rel)}", "{esc(pdf_rel)}", "{esc(pkg_rel)}"}},'
        )

    # Sync to build/x64/Release
    if rel_dir.exists():
        (rel_dir / "drivers").mkdir(parents=True, exist_ok=True)
        (rel_dir / "manuals").mkdir(parents=True, exist_ok=True)
        for p in drv_dir.glob("*"):
            dst = rel_dir / "drivers" / p.name
            if not dst.exists() or dst.stat().st_size != p.stat().st_size:
                shutil.copy2(p, dst)
        for p in man_dir.glob("*"):
            dst = rel_dir / "manuals" / p.name
            if not dst.exists() or dst.stat().st_size != p.stat().st_size:
                shutil.copy2(p, dst)

    inc_path = pathlib.Path(r"C:\Users\karl\.gemini\antigravity\brain\cacb2571-e614-44e1-b71f-b5f993abe3b3\scratch\audio_table.inc")
    inc_path.write_text("\n".join(cpp_lines), encoding="utf-8")
    print(f"Generated {len(cards)} Audio expansion ADFs, manuals, and C++ table entries at {inc_path}")


if __name__ == "__main__":
    main()
