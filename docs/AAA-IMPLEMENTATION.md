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

MONITORID reports `$0AAA`. Classic VPOSR/DENISEID stay Alice/Lisa compatible so Kickstart 3.1 can boot. The Kickstart file is never written; the copy in memory gets the screen mode module described below and a corrected checksum.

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

The source is in `guest/boing`. `guest/build.sh` builds the program and its icon into `src/host/aaa_boing_demo.inc`, and `patch_workbench_disk_for_aaa` adds them to the Workbench disk. The backdrops are in `backdrops.h` and the tunes in `music.h`; both are drawn and played from code. An unchanged earlier version of the demo on the disk is replaced (`update_demo`); add the size and FNV-1a hash of each released version there.

The CPU cannot redraw a large display for every frame, so the chips do the motion:

- Each picture is drawn once. BPLLINE gives every band of the landscape and every floor row its own speed. The lines that come towards the viewer are spare bitmap rows that the table selects.
- The ball is a sprite. It turns by cycling its colours, like the original.
- Trees, fish and planets are sprites as well, two in front of the ball and three behind it.
- The bounce is a 16-bit sample that already contains its echoes, which alternate between left and right.

All of that runs in a vertical blank server while the main program draws the next mode into a second buffer. The demo uses the Chip RAM above 2 MB, at `$80000000`, which AmigaOS does not manage.

The lettering comes from DejaVu Sans Bold, which may be used and redistributed freely (Bitstream Vera licence). `assets.py` generates it, the bounce and the tables.
