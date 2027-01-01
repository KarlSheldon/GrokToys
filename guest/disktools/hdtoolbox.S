| HDToolBox 40.x: sizes of drives and partitions above 4 GB. They were counted in bytes.
#include "macros.inc"
  .equ mulu32, 0x86aa
  .equ mulu32b, 0x1180c

  AT 0x464c                 | size of the drive: d0 = blocks, d7 = KB, d6 = MB
  move.l 16(%a3),%d1
  moveq #9,%d7
  lsr.l %d7,%d1             | units of 512 bytes in a block
  bsr.w mulu32
  lsr.l #1,%d0
  move.l %d0,%d7
  moveq #10,%d6
  lsr.l %d6,%d0
  move.l %d0,%d6
  DONE 0x4672
  AT 0xa478                 | show the last cylinder up to 99999, not 9999
  .long 99999
  DONE 0xa47c

  AT 0xaa0c                 | size of a partition: d0 = cylinders, d7 = KB
  move.l 144(%a3),%d1
  bsr.w mulu32b
  DONE 0xaa1c
  AT 0xaa22                 | a0 = the partition
  sub.l 152(%a0),%d0        | reserved blocks
  sub.l 156(%a0),%d0
  move.l 16(%a3),%d1
  moveq #9,%d7
  lsr.l %d7,%d1
  bsr.w mulu32b
  lsr.l #1,%d0
  move.l %d0,%d7
  DONE 0xaa42
