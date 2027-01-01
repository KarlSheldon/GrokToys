| C:Info 40.x: sizes above 4 GB and the used part above 21 GB
#include "macros.inc"

  AT 0x19c
  lea header(%pc),%a0
  DONE 0x1a0
  AT 0x388
  lea header(%pc),%a0
  DONE 0x38c
  AT 0x6d8                  | d6 = d0 = KB; utility.library/UMult32
  move.l 20(%a3),%d0
  moveq #9,%d1
  lsr.l %d1,%d0
  move.l 12(%a3),%d1
  movea.l 4(%a2),%a6
  jsr -144(%a6)
  lsr.l #1,%d0
  move.l %d0,%d6
  DONE 0x6f0
  AT 0x704                  | MB
  move.l %d6,%d0
  lsr.l #8,%d0
  lsr.l #2,%d0
  DONE 0x70c
  AT 0x718
  move.l 16(%a3),%d0
  move.l 12(%a3),%d1
  bsr.w percent
  move.l %d0,%d6
  DONE 0x73c
  AT 0x76c
  lea line(%pc),%a0
  DONE 0x770
  TAIL 0x798
header:                     | columns for numbers of 9 digits
  .asciz "\nMounted disks:\nUnit      Size      Used      Free Full Errs   Status   Name\n"
line:
  .asciz "%-8s%5ld%s %9ld %9ld %3ld%% %3ld  %-10s %-s\n"
  .balign 2
  PERCENT
  TAILEND
