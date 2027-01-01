| Code that replaces parts of a program of Workbench 3.1 (40.42). Every AT .. DONE pair is one
| replacement, at its offset in the program's first hunk; "tail" code goes behind the hunk,
| which the emulator makes longer. Nothing of the original program is in these files.
  .macro AT addr
  .org \addr
  .pushsection .ranges,"a"
  .long \addr
  .popsection
  .endm
  .macro DONE addr          | the rest up to addr becomes NOPs; .org stops code that is too long
.Lend\@:
  .org \addr
  .pushsection .ranges,"a"
  .long .Lend\@, \addr
  .popsection
  .endm
  .macro TAIL addr
  .org \addr
  .pushsection .ranges,"a"
  .long \addr
  .popsection
  .endm
  .macro TAILEND
  .balign 4
  .pushsection .ranges,"a"
  .long tail_end, tail_end
  .popsection
tail_end:
  .endm

| d0 = used blocks, d1 = all blocks: d0 = used part in percent, rounded, for any size.
  .macro PERCENT
percent:
  cmpi.l #0x1000000,%d1
  bcs.s 1f
  lsr.l #1,%d0
  lsr.l #1,%d1
  bra.s percent
1: move.l %d2,-(%sp)
  move.l %d0,%d2            | used * 100
  lsl.l #3,%d0
  add.l %d2,%d0
  lsl.l #2,%d0
  lsl.l #6,%d2
  add.l %d2,%d0
  move.l %d1,%d2
  lsr.l #1,%d2
  add.l %d2,%d0             | + half, to round
  moveq #-1,%d2
  tst.l %d1
  beq.s 3f
2: addq.l #1,%d2
  sub.l %d1,%d0
  bcc.s 2b
3: move.l %d2,%d0
  bpl.s 4f
  moveq #0,%d0
4: move.l (%sp)+,%d2
  rts
  .endm
