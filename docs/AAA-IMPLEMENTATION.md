# AAA / Nyx implementation notes

Sources: Dave Haynie, *An Overview of the Advanced Amiga Architecture* (1993 DevCon); Jim Redfield `REGNAME.HR` (1992); public AAA hardware notes.

AAA silicon never reached a finished production stepping. Behaviour not fixed in those documents is interpreted here.

## Chips

- Andrea: Chip RAM window up to 16 MB, DMA, blitter/copper compatibility through the classic custom-chip block
- Linda: dual line buffers used when an AAA display mode is active
- Monica: 256-entry 25-bit CLUT at `$DFFC00`, HAM10, half-chunky, 16-bit chunky, 24-bit hybrid, PACKLUT
- Mary: Paula-compatible channels 0-3 on the classic audio path, plus 16-bit channels 4-7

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
