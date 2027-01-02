# AAA / Nyx implementation notes

Sources: Dave Haynie, *An Overview of the Advanced Amiga Architecture* (1993 DevCon); Jim Redfield `REGNAME.HR` (1992); public AAA hardware notes.

AAA silicon never reached a finished production stepping. Behaviour not fixed in those documents is interpreted here.

## Chips

- Andrea: Chip RAM window up to 16 MB, DMA, blitter/copper compatibility through the classic custom-chip block
- Linda: dual line buffers used when an AAA display mode is active
- Monica: 256-entry 25-bit CLUT at `$DFFC00`, HAM10, half-chunky, 16-bit chunky, 24-bit hybrid, PACKLUT
- Mary: Paula-compatible channels 0-3 on the classic audio path, plus eight 16-bit voices

## Register map

- `$DFF000-$DFF1FE`: ECS-compatible word registers
- `$DFF200-$DFF7FC`: AAA longword registers
- `$DFF800-$DFFFFC`: CLUT

MONITORID reports `$0AAA`. Classic VPOSR/DENISEID stay Alice/Lisa compatible so Kickstart 3.1 can boot. The Kickstart file is never written; the copy in memory gets the module described below and a corrected checksum.

## Compatibility

Kickstart 3.1 still programs AGA-style bitplanes for the boot screen. The classic chipset decode stays available for that path. AAA modes take over the host framebuffer when Monica mode bits are programmed.

## Native screen modes

`guest/aaamodes` is a small 68k resident module. `patch_kickstart_for_aaa` puts it into unused space of a Kickstart 3.x image. `guest/build.sh` rebuilds it (needs `m68k-linux-gnu-gcc`) and regenerates `src/host/aaa_modes_module.inc`.

The module patches the display database calls of graphics.library: FindDisplayInfo, NextDisplayInfo, GetDisplayInfoData, SetDisplayInfoData, VideoControl and ModeNotAvailable. Nyx mode IDs are `$0AAn1000 | classic key`, where n is the index in its mode table. Each Nyx mode has a classic *carrier* mode: graphics.library builds the usual copper list for it, which keeps the palette, pointer and blanking working. A vertical blank server then checks the front screen. For a Nyx screen it points Monica at the bitmap, and for any other screen it clears BPLCON so that the classic display shows.

Monica mode 7 (planar, 1 to 8 planes, classic palette and sprite 0 as the pointer) and these registers are additions of this project, not part of the published AAA documents:

| Register | Name | Contents |
| --- | --- | --- |
| `$DFF3CC` | BPLSTRIDE | bytes from one row to the next (`BitMap.BytesPerRow`) |
| `$DFF3D0` | PTRPOS | pointer position on the display, x:y |
| `$DFF3D4` | BPLSCROLL | bitmap pixel at the top left of the display, signed x:y |
| `$DFF3D8` | BPLSIZE | bitmap size, w:h; colour 0 is shown outside it |

`patch_workbench_disk_for_aaa` does the first-start setup of the Workbench disk through `FfsVolume`, which keeps all changes in memory until they are complete. It handles RDB disks with FFS partitions (DOS\1, DOS\3) and 512-byte blocks. Other disks, write-protected disks and volumes that still need validating are left alone.

The classic chipset needed these parts for the ECS/AGA monitor drivers: beam counters that stop on external sync without a genlock (Kickstart otherwise assumes a genlock and hides those modes), FMODE BSCAN2/SSCAN2 scan doubling, and fields that keep alternating when BEAMCON0 LOLDIS is set.

## Memory

`guest/aaamodes/memory.c` is a second resident in the same module. It runs when the expansion boards have their addresses. Kickstart 3.1 places Zorro III boards only between `$40000000` and `$7FFFFFFF`, and one board holds at most 1 GB. So with this patch the emulator has no Zorro III RAM board. The module looks for free 16 MB areas in `$10000000`-`$7FFFFFFF`, has RAM put there, and adds it to exec's memory list. It uses one more register of this project:

| `$DFF498` | |
| --- | --- |
| read | bits 31-16: MB of Chip RAM above 2 MB; bits 15-0: 16 MB pieces of Fast RAM not in use yet |
| write `area << 24 \| n` | put n pieces at the 16 MB area and those after it; areas `$10`-`$7F` |
| write `$02000000` | show the Chip RAM above 2 MB at `$02200000` instead of `$80000000` |
| write 0 | take everything away again; the module does this first, for a warm start |

The lower 24 bits of an address at `$02200000` are the chips' own address for that memory. The copper, sprites, bitplanes and Paula accept all 24 bits when the AAA chips are on. This Chip RAM has the lowest priority, so software that only knows 2 MB is not given it first.

## Single precision maths

In Kickstart 3.1 for the A4000, `mathieeesingbas.library` has a table of routines for processors without a 68881, which it also uses on a 68040 and 68060. Two entries of it, those of `IEEESPMul` and `IEEESPDiv`, lead into the table itself and not to the routines, so a program that multiplied with the library crashed. The patch of the Kickstart in memory puts the right entries in when it finds the table as it was delivered. The ROM file is not changed.

## Large disks

The third resident, `guest/aaamodes/scsi64.c`, patches the `scsi.device` of the A4091. It adds TD64 (commands 24-27) and the new style commands (`NSCMD_TD_READ64` and so on). Old and new reads and writes go to the board's disk port:

| Board + | |
| --- | --- |
| `$A00000` | reads `GT64` |
| `$A00010 + 4n` | reads 1 if SCSI unit n is a disk. Writing the address of an IOStdReq does the transfer and sets `io_Actual` and `io_Error` |

`patch_filesystem` in `aaa_patch.cpp` changes the ROM filesystem (FFS 40.1). It recognises each step by its code, and changes nothing unless every one is found as often as expected:

- The byte address of a block, in two places, and the command: 64 bits, with TD64 when the upper half is not zero.
- The number of a bitmap block: unsigned and 32 bits. The original used a signed 16-bit number, which goes wrong from 17 GB with 512-byte blocks.

`patch_volume_title` does the same for the title of Workbench's disk windows, which showed only the remainder above 4 GB.

`Gvp::read_target_bytes` corrects the partition table while the guest reads it. It lifts "do not mount" from partitions beyond 4 GB, and the "last disk" flags when another disk follows. The file is not changed by this. `Machine::ide_load_sector` does the opposite on the AAA machine: it marks partitions beyond 4 GB "do not mount", because Kickstart's IDE driver would wrap around there.

`DiskFile` is the disk behind an IDE drive: a file with a small write-through cache. `settle_hard_disks` removes a disk that the settings name twice. A disk image whose file is shorter than its partition table says has its full size, and the file grows when needed.

`guest/disktools` has the patches for HDToolBox, Format, Info and CPU of Workbench 3.1. `patch_disk_tool` applies them only to files with the expected size and hash.

`format_new_workbench_partitions` formats the other partitions of a Workbench disk if they have never been used. So an `.hdz` can leave out everything behind the first partition.

## Mouse wheel

The front end sends the wheel to the Amiga as the raw keys `$7A` (up) and `$7B` (down), as a NewMouse driver does. Kickstart 3.1 passes them on and does not repeat them, so there is no release code.

`guest/nyxpatch` is `C:NyxPatch`, started after SetPatch by `add_start_patch` in `aaa_disk_patch.cpp`. It adds an input handler in front of Intuition and stays in memory. For a wheel key it looks for the scroll bar (an old proportional gadget or an object of `propgclass`) of the window under the pointer, and puts a short drag of its knob in the place of the key. Without a scroll bar the program gets the key.

## Scrolling, sprites and Mary DMA

These are also additions of this project. AAAFEATURES (`$DFF484`, read only) has bit 0 set for line scroll and sprites bit 1 for Mary sample DMA, and bit 2 for Mary voices 0-3 and the CLUT for bitplanes.

BPLCON (`$DFF504`) has the display mode in bits 8-10, the number of planes in bits 0-4, and:

| Bit | Effect |
| --- | --- |
| 11 | bitplanes (mode 7) take their colours from the AAA CLUT, not from the classic palette |
| 12 | use BPLSTRIDE, BPLSCROLL and BPLSIZE in this mode (mode 7 always does) |
| 13 | wrap around horizontally at the width of the bitmap |
| 14 | show the Monica sprites |
| 15 | read the scroll position of every line from the table at BPLLINE |

| Register | Name | Contents |
| --- | --- | --- |
| `$DFF3DC` | BPLLINE | DMA address of one longword for each display line: first pixel (signed), bitmap row |
| `$DFF600 + n*16` | SPRxPT | DMA address of the image of sprite n (0-7), 8 bits a pixel, colour 0 transparent |
| `+4` | SPRxPOS | position, signed x:y |
| `+8` | SPRxSIZE | w:h |
| `+12` | SPRxSTRIDE | bytes from one row to the next, 0 for the width |
| `$DFF680` | SPRCPT | DMA address of the 256 longword colours of the sprites; bit 24 darkens what is behind |

Sprite 0 is in front. Mary has eight 16-bit voices. Voices 4-7 start at `$DFF4A0 + (voice-4)*$18` and voices 0-3 at `$DFF700 + voice*$18`. They are separate from the four Paula channels:

| Offset | Contents |
| --- | --- |
| `+0` | DMA address of the samples |
| `+4` | number of samples, up to 65535 |
| `+8` | colour clocks for each sample; 80 is the output rate of 44.3 kHz |
| `+12` | volume, 1-64 |
| `+20` | 1 on, 2 16-bit samples, 4 left, 8 right |

As in Paula, a channel takes its address and length when it is switched on and again at the end of the sample. Write the next address right after the start to chain samples.

## AAABoing

The source is in `guest/boing`. `guest/build.sh` builds the program and its icon into `src/host/aaa_boing_demo.inc`, and `patch_workbench_disk_for_aaa` adds them to the Workbench disk. The backdrops are in `backdrops.h` and the tunes in `music.h`; both are drawn and played from code. An unchanged earlier version of the demo on the disk is replaced (`update_files`); add the size and FNV-1a hash of each released version there.

The CPU cannot redraw a large display for every frame, so the chips do the motion:

- Each picture is drawn once. BPLLINE gives every band of the landscape and every floor row its own speed. The lines that come towards the viewer are spare bitmap rows that the table selects.
- The ball is a sprite. It turns by cycling its colours, like the original.
- Trees, fish and planets are sprites as well, two in front of the ball and three behind it.
- The bounce is a 16-bit sample that already contains its echoes, which alternate between left and right.

All of that runs in a vertical blank server while the main program draws pictures.

The demo keeps little in Chip RAM: only the picture on the display, in its exact size, and the sprites and samples. Pictures are drawn in Fast RAM and stay there, up to three quarters of what is free; the ones not used for longest go first. While nothing else is to do, it draws the likely next modes and then all others, at a low task priority. To show a picture it is copied with `Copy64Ext` of `68060.library`, or with exec when there is none. Chip RAM comes from exec; on a system that does not manage the part above 2 MB, the demo manages that part itself.

The lettering comes from DejaVu Sans Bold, which may be used and redistributed freely (Bitstream Vera licence). `assets.py` generates it, the bounce and the tables.
