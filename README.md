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

The emulator patches a loaded Kickstart in memory for AAA chip IDs. Guest helper files are written to `media/patches`.

## Docs

- [docs/AAA-IMPLEMENTATION.md](docs/AAA-IMPLEMENTATION.md)
- [docs/M68060-64.md](docs/M68060-64.md)
