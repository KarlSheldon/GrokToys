| C:CPU 38.1 knows nothing after the 68040. It gets "68060" and "68060-64".
#include "macros.inc"

  AT 0x28a
  bsr.w name
  DONE 0x28e
  TAIL 0xdf0
name:                       | a3 = ExecBase; returns a0 = the name. Keeps the rest but d0, d1 and a1.
  lea n040(%pc),%a0
  btst #7,297(%a3)          | AttnFlags: 68060
  beq.s 2f
  lea n060(%pc),%a0
  move.l %d2,-(%sp)
  move.l %a2,-(%sp)
  movea.l 276(%a3),%a2      | ThisTask
  move.l 50(%a2),%d2        | tc_TrapCode
  lea trap(%pc),%a1
  move.l %a1,50(%a2)
  .short 0x4E7C,0xA020      | GETMEM64 #4,D0, an illegal instruction without the 64-bit extension
  lea n064(%pc),%a0
1:
  move.l %d2,50(%a2)
  movea.l (%sp)+,%a2
  move.l (%sp)+,%d2
2:
  rts
trap:                       | the vector number is on top of the exception frame
  addq.l #4,%sp
  move.l %a0,-(%sp)
  lea 1b(%pc),%a0
  move.l %a0,6(%sp)
  movea.l (%sp)+,%a0
  rte
n040:
  .asciz "68040 "
n060:
  .asciz "68060 "
n064:
  .asciz "68060-64 "
  .balign 2
  TAILEND
