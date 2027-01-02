| Loops for the 64-bit registers of the 68060-64: four numbers of 16 bits at once.
| The character | starts a comment, so the fields of the instructions are added.
	.macro	Q fn, dn, page, mode, reg
	.word	0x4E7C, (\fn<<12)+(\dn<<9)+(\page<<6)+(\mode<<3)+\reg
	.endm
	.text

| int rects_hit64(const u32 (*rect)[2], int n, u32 hi, u32 lo, u16 *out): n > 0
| A pixel has bit 15 set in each of its four numbers. It stays set where the number of the
| rectangle is not larger, so one subtraction compares all four sides.
	.globl	rects_hit64
rects_hit64:
	movem.l	%d2-%d4,-(%sp)
	move.l	16(%sp),%a0
	move.l	20(%sp),%d1
	move.l	24(%sp),%d0
	move.l	28(%sp),%d2
	Q	12 2 0 0 0		| pack64 d0,d2
	move.l	#0x80008000,%d3
	Q	12 3 0 0 3		| pack64 d3,d3
	move.l	32(%sp),%a1
	moveq	#0,%d4
1:	Q	0 0 0 0 2		| move.q d2,d0
	Q	2 0 0 3 0		| sub.q (a0)+,d0
	Q	3 0 0 0 3		| and.q d3,d0
	Q	0 0 1 0 3		| cmp.q d3,d0
	bne.s	2f
	move.w	%d4,(%a1)+
2:	addq.l	#1,%d4
	subq.l	#1,%d1
	bne.s	1b
	move.l	%a1,%d0
	sub.l	32(%sp),%d0
	lsr.l	#1,%d0
	movem.l	(%sp)+,%d2-%d4
	rts

| void blur_row64(const u32 (*from)[2], u32 (*to)[2], int n, int step, int shift, int ahead)
| n > 1 << shift. d7 is the sum of what is in the window.
	.macro	PIXEL
	Q	0 0 0 0 7		| move.q d7,d0
	Q	1 0 3 0 5		| lsr.q d5,d0
	Q	3 0 0 0 6		| and.q d6,d0
	Q	6 0 0 2 1		| move.q d0,(a1)
	add.l	%d4,%a1
	Q	1 7 0 2 0		| add.q (a0),d7
	Q	2 7 0 2 2		| sub.q (a2),d7
	.endm
	.globl	blur_row64
blur_row64:
	movem.l	%d2-%d7/%a2-%a4,-(%sp)
	move.l	40(%sp),%a0
	move.l	%a0,%a2
	move.l	44(%sp),%a1
	move.l	52(%sp),%d4
	lsl.l	#3,%d4			| bytes from one to the next
	move.l	56(%sp),%d5
	move.l	60(%sp),%d3		| ahead
	moveq	#1,%d2
	lsl.l	%d5,%d2			| size
	move.l	%d2,%d7
	lsr.l	#1,%d7
	move.l	%d7,%d0
	swap	%d0
	or.l	%d0,%d7
	Q	12 7 0 0 7		| half of the size in each: rounding
	moveq	#0,%d6
	not.w	%d6
	lsr.l	%d5,%d6
	move.l	%d6,%d0
	swap	%d0
	or.l	%d0,%d6
	Q	12 6 0 0 6		| mask
	sub.l	%d3,%d2			| how often the first one counts
	move.l	%d2,%d1
1:	Q	1 7 0 2 0		| add.q (a0),d7
	subq.l	#1,%d1
	bne.s	1b
	move.l	%d3,%d1
	beq.s	3f
2:	Q	1 7 0 2 0
	add.l	%d4,%a0
	subq.l	#1,%d1
	bne.s	2b
3:	move.l	%d2,%d1			| the first is still in the window
4:	PIXEL
	add.l	%d4,%a0
	subq.l	#1,%d1
	bne.s	4b
	move.l	48(%sp),%d1
	subq.l	#1,%d1
	sub.l	%d3,%d1
	sub.l	%d2,%d1
	beq.s	6f
5:	PIXEL
	add.l	%d4,%a0
	add.l	%d4,%a2
	subq.l	#1,%d1
	bne.s	5b
6:	move.l	%d3,%d1			| nothing more comes in but the last one
	addq.l	#1,%d1
7:	PIXEL
	add.l	%d4,%a2
	subq.l	#1,%d1
	bne.s	7b
	movem.l	(%sp)+,%d2-%d7/%a2-%a4
	rts
	.section .note.GNU-stack,"",@progbits
