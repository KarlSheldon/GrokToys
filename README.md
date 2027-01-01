# GrokToys Ai-AAA

Windows 11 Amiga 4000 emulator with Commodore's unreleased AAA/Nyx chipset, a 68060 with MMU/FPU and 32-bit-compatible 64-bit extensions, 4 GB Fast RAM, 16 MB AAA Chip RAM, and a bootable SCSI hard disk.

This tree is a separate project. It is not Ai-Amiga.

## Machine

- CPU: MC68060, full MMU and FPU, plus 68060-64 opcodes (`$4E7C`/`$4E7D` escape)
- Chipset: Andrea, Linda, Monica, Mary (AAA), with ECS/AGA-compatible boot registers
- RAM: 16 MB Chip, 16 MB motherboard Fast, up to 4 GB Zorro III / CPU Fast
- Storage: A4091 SCSI, DF0/DF1, `.adf` `.adz` `.hdf` `.hdz`

## Build (Windows 11, Visual Studio)

```bat
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `build\Release\AiAAA.exe`.

## ROMs and disks

Kickstart and Workbench images are not included. Point the emulator at your own dumps:

- Kickstart 3.1 A4000
- Workbench 3.1 Install / Workbench / Extras / Storage / Locale / Fonts ADFs

## Workbench screen modes

The standard Workbench ScreenMode preferences list every native mode:

- ECS/AGA: PAL, NTSC, DblPAL, DblNTSC, Multiscan, Euro36, Euro72, Super72
- AAA/Nyx: `NYX:320x256` up to `NYX:1280x1024`, 2 to 256 colours

No setup is needed. Starting the emulator does two things:

1. Every start: a screen mode module is added to the Kickstart 3.x image in memory. The ROM file is not changed.
2. First start only: the Workbench 3.1 hard disk image is set up. The monitor drivers in `Storage/Monitors` are copied to `Devs/Monitors`, and `68060.library`, the AAA tools and an IControl preferences file are added if they are missing. Existing files are never replaced. `S/AAA-FirstLaunch` on that disk lists what was added; delete it to run the setup again.

The IControl file turns Mode Promotion off, because AmigaOS otherwise moves default PAL screens to DblPAL. Turn it on in Prefs/IControl if you want that.

Nyx screens are ordinary Workbench screens in the first 2 MB of Chip RAM: 1280x1024 in 256 colours takes 1.3 MB of it. HAM10, chunky and 24-bit AAA modes are not listed, because Workbench cannot draw in them.

Set `aaa_modes_patch=0` in `a500-roms.ini` (and in the default snapshot, if you saved one) to turn all of this off. Copies of the AAA tools are written to `media/patches`.

## Docs

- [docs/AAA-IMPLEMENTATION.md](docs/AAA-IMPLEMENTATION.md)
- [docs/M68060-64.md](docs/M68060-64.md)
