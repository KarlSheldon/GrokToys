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

MONITORID reports `$0AAA`. Classic VPOSR/DENISEID stay Alice/Lisa compatible so Kickstart 3.1 can boot. The loaded Kickstart image is left checksum-clean.

## Compatibility

Kickstart 3.1 still programs AGA-style bitplanes for the boot screen. The classic chipset decode stays available for that path. AAA modes take over the host framebuffer when Monica mode bits are programmed.
