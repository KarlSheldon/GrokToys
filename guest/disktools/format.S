| Format 40.x: partitions above 4 GB. A full format used 32-bit byte offsets, which start again
| at 0 after 4 GB and would have overwritten the start of the drive.
#include "macros.inc"
  .equ mulu32, 0x3120       | d0 * d1, keeps all other registers
  .equ DoIO, -456

  AT 0xa96                  | capacity: d0 = bytes in a block, d1 = blocks
  bsr.w kilobytes
  DONE 0xa9a
  AT 0xa9c
  DONE 0xaa0
  AT 0xab0                  | used part
  move.l 266(%a3),%d1
  move.l 270(%a3),%d0
  bsr.w percent
  DONE 0xad4
  AT 0x2080                 | the second warning is for anything above 2 MB
  bsr.w bytes_or_max
  DONE 0x2084
  AT 0x274a                 | format or verify a part of a cylinder
  bsr.w track_io
  DONE 0x274e
  AT 0x2904                 | the root block, for file systems that do not format themselves
  bsr.w root_io
  DONE 0x2908
  AT 0x2944
  bsr.w root_io
  DONE 0x2948

  AT 0x2a3c                 | waiting for the file system to lay out the empty partition
  bsr.w wait_more
  DONE 0x2a40

  TAIL 0x3204
| d7 = number of looks so far, 0.3 seconds apart; -48(a5) = id_DiskState of the last one. It gave
| up after 30 seconds, too soon for a large partition, and then could not create the trashcan.
wait_more:
  cmpi.l #81,-48(%a5)       | ID_VALIDATING
  bne.s 1f
  cmpi.l #6000,%d7
  rts
1: cmpi.l #100,%d7
  rts

| d4 = cylinder, d7 - d6 = offset in it, 52(sp) = bytes in a cylinder, a1 = request, a6 = exec
track_io:
  move.l 56(%sp),%d0
  lsr.l #8,%d0
  lsr.l #1,%d0
  move.l %d4,%d1
  bsr.w mulu32
  move.l %d7,%d1
  sub.l %d6,%d1
  lsr.l #8,%d1
  lsr.l #1,%d1
  add.l %d1,%d0
| d0 = the offset in units of 512 bytes. The request has its lower 32 bits already.
send:
  moveq #23,%d1
  lsr.l %d1,%d0
  beq.s 3f
  move.l %d0,32(%a1)        | upper 32 bits: io_HighOffset
  cmpi.w #11,28(%a1)
  beq.s 1f
  addq.w #6,28(%a1)         | CMD_READ, CMD_WRITE -> TD_READ64, TD_WRITE64
1: addi.w #16,28(%a1)       | TD_FORMAT -> TD_FORMAT64
3: jmp DoIO(%a6)

| 68(sp) = first cylinder, 52(sp) = bytes in a cylinder, 48(sp) = root block, 60(sp) = bytes in a block
root_io:
  move.l 56(%sp),%d0
  lsr.l #8,%d0
  lsr.l #1,%d0
  move.l 72(%sp),%d1
  bsr.w mulu32
  move.l %d0,-(%sp)
  move.l 68(%sp),%d0
  lsr.l #8,%d0
  lsr.l #1,%d0
  move.l 56(%sp),%d1
  bsr.w mulu32
  add.l (%sp)+,%d0
  bra.s send

kilobytes:
  lsr.l #8,%d0
  lsr.l #1,%d0
  bsr.w mulu32
  lsr.l #1,%d0
  rts

bytes_or_max:               | d0 = blocks, d1 = bytes in a block
  cmpi.l #0x10000,%d0
  bcs.w mulu32
  moveq #-1,%d0
  lsr.l #1,%d0
  rts

  PERCENT
  TAILEND
