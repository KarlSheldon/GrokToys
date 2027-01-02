# GrokToys Ai-AAA

Windows 11 Amiga 4000 emulator with Commodore's unreleased AAA/Nyx chipset, a 68060 with MMU/FPU and 32-bit-compatible 64-bit extensions, 4 GB Fast RAM, 16 MB AAA Chip RAM, and a bootable SCSI hard disk.

This tree is a separate project. It is not Ai-Amiga.

## Machine

- CPU: MC68060, full MMU and FPU, plus the 64-bit instructions of the [68060-64](docs/M68060-64.md)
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

1. Every start: a module with the screen modes, the memory set-up and 64-bit disk access is added to the Kickstart 3.x image in memory. The ROM file is not changed.
2. First start only: the Workbench 3.1 hard disk image is set up. The monitor drivers in `Storage/Monitors` are copied to `Devs/Monitors`, and `68060.library`, the AAA tools and an IControl preferences file are added if they are missing. Your files are never replaced, with two exceptions: `S/Startup-Sequence` gets three lines for the [mouse wheel](#mouse-wheel), and the disk programs named [below](#large-hard-disks) are repaired. Unchanged files of this emulator are brought up to date at later starts. `S/AAA-FirstLaunch` on that disk lists what was added; delete it to run the setup again.

The IControl file turns Mode Promotion off, because AmigaOS otherwise moves default PAL screens to DblPAL. Turn it on in Prefs/IControl if you want that.

Nyx screens are ordinary Workbench screens in the first 2 MB of Chip RAM: 1280x1024 in 256 colours takes 1.3 MB of it. HAM10, chunky and 24-bit AAA modes are not listed, because Workbench cannot draw in them.

Set `aaa_modes_patch=0` in `a500-roms.ini` (and in the default snapshot, if you saved one) to turn all of this off. Copies of the AAA tools are written to `media/patches`.

## Memory

With the patched Kickstart, AmigaOS uses far more of the memory. With 4 GB Fast RAM set, Workbench has about 1.86 GB of Fast RAM and all 16 MB of Chip RAM. That is close to the most that Amiga software can handle, because much of it cannot use addresses above 2 GB.

The other 2.25 GB is for programs made for the 68060-64. They get it from `AllocMem64` in `68060.library`. The instructions and the library are described in [docs/M68060-64.md](docs/M68060-64.md).

## Large hard disks

The A4091 SCSI disk can use partitions anywhere on a disk larger than 4 GB. At each start the emulator patches, in memory, the SCSI driver and the filesystem (FFS) of the Kickstart ROM. They then use 64-bit addresses, and the driver moves data directly to and from the disk image, which is also more than twice as fast for large files.

- Workbench's disk windows show the right free space. On the Workbench disk, `HDToolBox`, `Format` and `Info` are changed to show and format large partitions correctly, and `CPU` to know the 68060. This happens only if they are exactly the Workbench 3.1 versions.
- New partitions: use HDToolBox, then `Format` with `Quick Format`. A full format writes every block and takes long on a large partition.
- With 512-byte blocks a partition can have at most 133 GB. Above that, set a larger block size in HDToolBox.
- Keep disks above 4 GB on SCSI. Kickstart's IDE driver cannot go beyond 4 GB, so on IDE the partitions there stay hidden.
- Disks stay in their files, on IDE and on SCSI. Only 4 MB is cached for each IDE disk, and every write goes to the file at once.
- **Do not use a partition beyond 4 GB without these patches** (`aaa_modes_patch=0`, another emulator, or an earlier version of this one). An unpatched system starts again at the beginning of the disk and destroys the Workbench partition. `scripts/make_aaa_disk.py` therefore marks such partitions "do not mount", and only the patched system ignores the mark.

## Menus

The menu bar has Floppy, IDE Hard Disk, SCSI Hard Disk, SCSI CD-ROM, CPU, Monitor, ROM and Shared Folder. For the full one, with the other models, expansions and tools, set `all_menus=1` in `a500-roms.ini` while the emulator is closed.

A disk can be attached in one place only. Attaching it somewhere else moves it. The Amiga sees IDE HD1 only when there is an IDE HD0.

When the boot disk is damaged, the emulator says so at the start and offers a fresh one from its `.hdz`. The damaged disk is kept under another name. Without `roms/a4091.rom` the Amiga cannot start from SCSI, so the disk is then used on IDE.

## Shared folder (PC:)

The folder `shared` next to `AiAAA.exe` is the volume `PC:` on the Amiga. Both sides read and write the same files, at once and without a restart. It works on every Amiga model and with every processor, with and without AAA, when the Amiga starts from a hard disk with Workbench 2.1 or later. *Shared Folder > Open the folder* shows it in Windows.

- In the Workbench, files without an icon appear with *Window > Show > All Files*. In the Shell and in file requesters they are always there.
- The Amiga cannot leave this folder, and it cannot make files with names that Windows does not allow. Comments and protection bits are not kept.
- The emulator adds `L:pc-handler` and `DEVS:DOSDrivers/PC` to the Workbench disk once; `S/AAA-PCShare` records that. The source is in `guest/pcshare` and `src/host/pc_share.cpp`.

## CD-ROM drive

The A4000 has a CD-ROM drive as SCSI unit 2 on the A4091. Use *SCSI CD-ROM > Insert CD* for an `.iso`, `.cue`, `.bin` or `.img` file. The disc appears on the Workbench as `CD0:`. The emulator adds the mount file `DEVS:DOSDrivers/CD0` to the Workbench disk once. A swapped disc appears after about four seconds. Music tracks are not played.

## Choosing the processor

The *CPU* menu has five processors, all with MMU and FPU. A change restarts the Amiga. Below them are five speeds, which take effect at once:

- *As fast as this PC can (JIT)*: over 1000 MIPS on a current PC
- *68060 at 66 MHz, 110 MIPS (JIT)*, the standard
- *Turbo*, *Fast* and *Normal, without JIT*: 23, 11 and 6 MIPS, with every instruction interpreted

The JIT translates the Amiga's program into code of the PC and needs less of the PC than the interpreter does at Normal. [docs/M68K-JIT.md](docs/M68K-JIT.md) has the measurements and how it works. While a program uses the MMU, the interpreter takes over by itself.

The processors:

- 68030 with a 68881 or a 68882
- 68040
- 68060
- 68060-64, the standard: a 68060 with 64-bit registers, instructions and addresses, and an MMU for them. See [docs/M68060-64.md](docs/M68060-64.md).

Only the 68060-64 reaches all 4 GB of Fast RAM; the others have the 1.75 GB that AmigaOS can use. The speed is the same for all.

Kickstart 3.1 is older than the 68060 and takes it for a 68040. The patched Kickstart sets the flag for the 68060, and Workbench's `CPU` command is patched to name it.

## Which Kickstart

Use the Kickstart 3.1 of the A4000, version 40.68. The one of the A4000T (40.70) does not contain `workbench.library`, and with Workbench disks for the A4000 the screen stays empty. The emulator notices this and uses another Kickstart from the `roms` or `media` folder when there is a suitable one.

## Compressed hard disks (.hdz)

An `.hdz` is a gzipped `.hdf`. It works wherever a hard disk does: IDE and SCSI, the menus, drag and drop, and `media/aaa_wb31_100gb.hdz`.

- At the first start the emulator checks it and unpacks it to `<name>.hdz.unpacked.hdf` in the same folder. Empty space on the disk takes no room on most drives.
- The Amiga's changes stay in that working disk. The `.hdz` is never written, so it is also a backup: to start again from it, delete the working disk.
- If you put another `.hdz` in its place, the old working disk is kept as `<name>.hdz.unpacked.old-1.hdf`.
- With a ROM and a hard disk in place, the emulator starts straight into Workbench. If `media` holds both `aaa_wb31_100gb.hdz` and `.hdf`, it takes the `.hdz`.

## Sound on a busy PC

Sound has priority over the picture. When other programs leave too little time, the emulator shows fewer pictures and keeps the music going. It makes up for hold-ups of up to a quarter of a second. Each time the sound does run dry, it keeps 20 ms more in reserve, up to 180 ms, and goes back to 40 ms after a few quiet minutes.

## NyxPaint

`NyxPaint` on the Workbench disk is a paint and animation program in the style of the classic Amiga ones. It paints in every mode of the machine: PAL and NTSC from low to super high resolution with up to 256 colours, EHB, HAM6 and HAM8, and all AAA/Nyx formats with HAM10, 16-bit and 24-bit colour up to 1280x1024. It loads and saves IFF, PNG and JPEG, and saves PDF. Open the `WB31` disk and double-click the icon. Like the demo, it is added at the next start to disks that were already set up (`S/AAA-NyxPaint` records that).

It reads and writes IFF ILBM and ANIM files, uses the 64-bit instructions of the 68060-64, and keeps frames and undo steps in the memory above 4 GB. [docs/NYXPAINT.md](docs/NYXPAINT.md) has the tools, keys and details.

`NyxPlay`, next to it, plays animations without the paint program: IFF ANIM files of DeluxePaint and others, and NyxAnim files (`.nyxanim`) from NyxPaint, which keep every frame ready for the display and so play smoothly in all modes. It shows pictures as well.

The tools of NyxPaint and Nyx3D are in one column that scrolls. *Prefs > Toolbox* in NyxPaint and *View > Tools with* in Nyx3D choose icons, text or both.

## Nyx3D

`Nyx3D` on the Workbench disk is a 3D modeller, animator and ray tracer. It designs and renders in all PAL, NTSC, AGA and AAA/Nyx modes, and saves IFF, PNG, JPEG and PDF, NyxPaint brushes, and animations for NyxPaint and NyxPlay. It is added once to disks that were already set up (`S/AAA-Nyx3D`). Double-click `Nyx3D-Demo.n3d` for an example. It has a library of 282 materials and textures, reads and writes ten model formats, runs scripts in RPL, the language of Real 3D, and puts MIDI or sampled sound under animations. [docs/NYX3D.md](docs/NYX3D.md) has the tools and keys.

NyxPaint and Nyx3D can be controlled from ARexx: [docs/AREXX.md](docs/AREXX.md) lists the commands. [docs/NYX3D-RPL.md](docs/NYX3D-RPL.md) is about RPL. Examples are in `S:` on the Workbench disk (`S/AAA-NyxScripts` records that).

## Mouse wheel

The wheel scrolls Workbench drawers, file requesters, MultiView and most other windows with a scroll bar, when the pointer is over them. Shift and the wheel go sideways. NyxPaint and Nyx3D use the wheel themselves.

Workbench 3.1 knows no wheel, so a small program `C:NyxPatch` adds it. It works like `SetPatch` and starts right after it: the emulator adds both the program and three lines in `S:Startup-Sequence` once, at the first start (`S/AAA-NyxPatch` records that). To turn it off, delete `C:NyxPatch`. Kickstart is not changed for this.

## AAABoing demo

`AAABoing` on the Workbench disk is the 1984 Boing ball for the AAA/Nyx chipset. Open the `WB31` disk and double-click the icon. It is added at the next start to disks that were already set up; `S/AAA-BoingDemo` records that. An unchanged earlier version of the demo on the disk is replaced.

It runs in 42 display modes: every size from 320x256 to 1280x1024, each in these formats:

- 256 colours in Nyx bitplanes
- HAM10
- 256 colours, chunky
- 16-bit high colour
- 24-bit full colour
- 256 colours, PACKLUT compressed

| Key | Action |
| --- | --- |
| Space | next mode |
| Backspace | previous mode |
| 1-9 | backdrop |
| S | display size |
| C | colour format |
| M | music on or off; the scrolling text says which |
| Esc | exit |

Each backdrop has its own scrolling layers, its own sprites in front of and behind the ball, and its own tune. They are original pictures and music, made as tributes; nothing is copied from the games.

| Key | Backdrop | Tribute to |
| --- | --- | --- |
| 1 | Neon City | |
| 2 | Two Moons | Shadow of the Beast |
| 3 | Gem Land | The Great Giana Sisters |
| 4 | Ancient Swamp | Lionheart |
| 5 | Coral Reef | James Pond |
| 6 | Sunny Wood | Superfrog |
| 7 | Lost Jungle | Flashback |
| 8 | Deep Space | Project-X |
| 9 | Moonlit Sea | Agony |

The music plays on Mary: six 16-bit voices for the tune and two for the bounce. The ball lands on the beat.

The scrolling text names each mode and backdrop. Large pictures take a few seconds to draw at the standard CPU speed. The demo keeps finished pictures in Fast RAM and draws the likely next ones ahead while it runs, so most changes take a fraction of a second. When a picture is not ready yet, the demo keeps moving and shows `NEXT:`.

## Docs

- [docs/AAA-IMPLEMENTATION.md](docs/AAA-IMPLEMENTATION.md)
- [docs/M68060-64.md](docs/M68060-64.md)
