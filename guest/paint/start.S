| Program entry for Workbench and the Shell, and the glue C cannot express.
#define STACK 131072
	.text
	.globl	_start
_start:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	4.w,%a6
	sub.l	%a1,%a1
	jsr	-294(%a6)		| FindTask(NULL)
	move.l	%d0,%a4
	moveq	#0,%d7
	tst.l	172(%a4)		| pr_CLI: zero when Workbench started us
	bne.s	1f
	lea	92(%a4),%a0
	jsr	-384(%a6)		| WaitPort(&pr_MsgPort)
	lea	92(%a4),%a0
	jsr	-372(%a6)		| GetMsg
	move.l	%d0,%d7
1:	move.l	#STACK,%d0		| a stack of our own: the one from the Shell is small
	moveq	#0,%d1
	jsr	-198(%a6)		| AllocMem
	move.l	%d0,%d6
	beq.s	3f
	lea	stack,%a3
	move.l	%d0,(%a3)
	add.l	#STACK,%d0
	move.l	%d0,4(%a3)
	subq.l	#4,%d0
	move.l	%d0,8(%a3)
	move.l	%a3,%a0
	jsr	-732(%a6)		| StackSwap
	move.l	%d7,-(%sp)
	jsr	paint_main
	addq.l	#4,%sp
	move.l	4.w,%a6
	move.l	%a3,%a0
	jsr	-732(%a6)
	move.l	%d6,%a1
	move.l	#STACK,%d0
	jsr	-210(%a6)		| FreeMem
3:	tst.l	%d7
	beq.s	2f
	jsr	-132(%a6)		| Forbid: Workbench unloads us after the reply
	move.l	%d7,%a1
	jsr	-378(%a6)		| ReplyMsg
2:	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| u32 lib_call(void *base, int offset, const u32 regs[8]): d0-d3, a0-a3
	.globl	lib_call
lib_call:
	movem.l	%d2-%d3/%a2-%a3/%a5-%a6,-(%sp)
	move.l	28(%sp),%a6
	move.l	32(%sp),%a5
	add.l	%a6,%a5
	move.l	36(%sp),%a0
	movem.l	(%a0),%d0-%d3/%a0-%a3
	jsr	(%a5)
	movem.l	(%sp)+,%d2-%d3/%a2-%a3/%a5-%a6
	rts

| The same, for functions that return 64 bits: lib_call64(base, offset, regs, u32 out[2])
	.globl	lib_call64
lib_call64:
	movem.l	%d2-%d3/%a2-%a3/%a5-%a6,-(%sp)
	move.l	28(%sp),%a6
	move.l	32(%sp),%a5
	add.l	%a6,%a5
	move.l	36(%sp),%a0
	movem.l	(%a0),%d0-%d3/%a0-%a3
	jsr	(%a5)
	move.l	40(%sp),%a0
	movem.l	%d0-%d1,(%a0)
	movem.l	(%sp)+,%d2-%d3/%a2-%a3/%a5-%a6
	rts

| Vertical blank server
	.globl	vblank_entry
vblank_entry:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	jsr	vblank
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	lea	0xdff000,%a0
	moveq	#0,%d0			| Z set: let the other servers run
	rts

| void fill32(u32 *to, int n, u32 v)
	.globl	fill32
fill32:	move.l	4(%sp),%a0
	move.l	8(%sp),%d1
	move.l	12(%sp),%d0
	cmp.l	#48,%d1
	blt.s	3f
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	%d0,%d2
	move.l	%d0,%d3
	move.l	%d0,%d4
	move.l	%d0,%d5
	move.l	%d0,%d6
	move.l	%d0,%d7
	move.l	%d0,%a1
	move.l	%d0,%a2
	move.l	%d0,%a3
	move.l	%d0,%a4
	move.l	%d0,%a5
	lea	(%a0,%d1.l*4),%a0	| from the end, 48 at a time; d1 counts
	sub.l	#48,%d1
1:	movem.l	%d0/%d2-%d7/%a1-%a5,-(%a0)
	movem.l	%d0/%d2-%d7/%a1-%a5,-(%a0)
	movem.l	%d0/%d2-%d7/%a1-%a5,-(%a0)
	movem.l	%d0/%d2-%d7/%a1-%a5,-(%a0)
	sub.l	#48,%d1
	bge.s	1b
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	add.l	#48,%d1
	bra.s	5f
4:	move.l	%d0,-(%a0)
5:	dbra	%d1,4b
	rts
3:	tst.l	%d1
	ble.s	7f
	bra.s	6f
2:	move.l	%d0,(%a0)+
6:	dbra	%d1,2b
7:	rts

| ---- chunky to planar with the 64-bit registers of the 68060-64 ----
|
| void c2p64(const u8 *from, u8 *const *planes, int depth, int units of 32 pixels)
|
| Four quadwords hold 32 pixels of 8 bits. Seen as a table of bits, the bits of the register
| number and of the position trade places until every half of a register is one plane.

	| The character | starts a comment, so the fields are added.
	.macro	Q fn, dn, page, mode, reg
	.word	0x4E7C, (\fn<<12)+(\dn<<9)+(\page<<6)+(\mode<<3)+\reg
	.endm
	.macro	LOADQ dn		| move.q (a0)+,dn
	Q	0 \dn 0 3 0
	.endm
	.macro	COPYQ ds dn
	Q	0 \dn 0 0 \ds
	.endm
	.macro	EORQ ds dn
	Q	5 \dn 0 0 \ds
	.endm
	.macro	ANDQ ds dn
	Q	3 \dn 0 0 \ds
	.endm
	.macro	LSLQ n dn
	.word	0x4E7C, (0<<12)+(\dn<<9)+(2<<6)+\n
	.endm
	.macro	LSRQ n dn
	.word	0x4E7C, (1<<12)+(\dn<<9)+(2<<6)+\n
	.endm
	.macro	SWAPR a b n		| t = (a ^ b >> n) & d5, a ^= t, b ^= t << n
	COPYQ	\b 4
	LSRQ	\n 4
	EORQ	\a 4
	ANDQ	5 4
	EORQ	4 \a
	LSLQ	\n 4
	EORQ	4 \b
	.endm
	.macro	SWAPIN a		| t = (a ^ a >> 28) & d5, a ^= t ^ t << 28
	COPYQ	\a 4
	LSRQ	28 4
	EORQ	\a 4
	ANDQ	5 4
	EORQ	4 \a
	LSLQ	28 4
	EORQ	4 \a
	.endm
	.macro	MASK at			| move.q at(a1),d5
	.word	0x4E7C, (0<<12)+(5<<9)+(5<<3)+1, \at
	.endm

| void xor_longs(u32 *to, const u32 *from, int n): n > 0
	.globl	xor_longs
xor_longs:
	move.l	4(%sp),%a0
	move.l	8(%sp),%a1
	move.l	12(%sp),%d0
	subq.l	#8,%d0
	bmi.s	2f
	movem.l	%d2-%d5,-(%sp)
1:	movem.l	(%a1)+,%d1-%d5
	eor.l	%d1,(%a0)+
	eor.l	%d2,(%a0)+
	eor.l	%d3,(%a0)+
	eor.l	%d4,(%a0)+
	eor.l	%d5,(%a0)+
	movem.l	(%a1)+,%d1-%d3
	eor.l	%d1,(%a0)+
	eor.l	%d2,(%a0)+
	eor.l	%d3,(%a0)+
	subq.l	#8,%d0
	bpl.s	1b
	movem.l	(%sp)+,%d2-%d5
2:	addq.l	#7,%d0
	bmi.s	4f
3:	move.l	(%a1)+,%d1
	eor.l	%d1,(%a0)+
	dbra	%d0,3b
4:	rts

| void join24(u32 *to, const u8 *red, const u8 *green, const u8 *blue, int n): 0 < n <= 65536
	.globl	join24
join24:
	movem.l	%a2-%a3,-(%sp)
	movem.l	12(%sp),%a0-%a3
	move.l	28(%sp),%d0
	subq.l	#1,%d0
	moveq	#0,%d1
	move.l	%d2,-(%sp)
1:	clr.w	%d1
	move.b	(%a1)+,%d1
	swap	%d1
	move.b	(%a2)+,%d2
	lsl.w	#8,%d2
	move.b	(%a3)+,%d2
	move.w	%d2,%d1
	move.l	%d1,(%a0)+
	dbra	%d0,1b
	move.l	(%sp)+,%d2
	movem.l	(%sp)+,%a2-%a3
	rts

| int same_longs(const u32 *a, const u32 *b, int n): how many are the same; 0 < n < 32768
	.globl	same_longs
same_longs:
	move.l	4(%sp),%a0
	move.l	8(%sp),%a1
	move.l	12(%sp),%d0
	subq.l	#1,%d0
	move.l	%d0,%d1
1:	cmpm.l	(%a0)+,(%a1)+
	dbne	%d1,1b
	sub.w	%d1,%d0
	rts

| const u32 *xor_runs(u32 *to, const u32 *d, int n): n > 0 runs of a NyxAnim, see reel.h
	.globl	xor_runs
xor_runs:
	move.l	4(%sp),%a0
	move.l	8(%sp),%a1
	move.l	12(%sp),%d0
	movem.l	%d2-%d7,-(%sp)
1:	moveq	#0,%d1
	move.w	(%a1)+,%d1
	lea	(%a0,%d1.l*4),%a0
	move.w	(%a1)+,%d1
	bmi.s	6f
	subq.w	#6,%d1
	bmi.s	3f
2:	movem.l	(%a1)+,%d2-%d7
	eor.l	%d2,(%a0)+
	eor.l	%d3,(%a0)+
	eor.l	%d4,(%a0)+
	eor.l	%d5,(%a0)+
	eor.l	%d6,(%a0)+
	eor.l	%d7,(%a0)+
	subq.w	#6,%d1
	bpl.s	2b
3:	addq.w	#5,%d1
	bmi.s	5f
4:	move.l	(%a1)+,%d2
	eor.l	%d2,(%a0)+
	dbra	%d1,4b
5:	subq.l	#1,%d0
	bne.s	1b
	movem.l	(%sp)+,%d2-%d7
	move.l	%a1,%a0			| where the compiler looks for a pointer
	rts
6:	and.w	#0x7FFF,%d1
	subq.w	#1,%d1
	move.l	(%a1)+,%d2
7:	eor.l	%d2,(%a0)+
	dbra	%d1,7b
	bra.s	5b

| void put_longs(u32 *to, const u32 *from, int n): n > 0. Many registers in one write: that is
| half of the time of eor.l in display memory, which is read and written through the slow bus.
	.globl	put_longs
put_longs:
	move.l	4(%sp),%a0
	move.l	8(%sp),%a1
	move.l	12(%sp),%d0
	sub.l	#12,%d0
	bmi.s	2f
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
1:	movem.l	(%a1)+,%d1-%d7/%a2-%a6
	movem.l	%d1-%d7/%a2-%a6,(%a0)
	lea	48(%a0),%a0
	sub.l	#12,%d0
	bpl.s	1b
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
2:	add.l	#11,%d0
	bmi.s	4f
3:	move.l	(%a1)+,(%a0)+
	dbra	%d0,3b
4:	rts

	.globl	c2p64
c2p64:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	-32(%sp),%sp
	move.l	80(%sp),%a0		| from
	move.l	84(%sp),%a2		| planes
	move.l	88(%sp),%d0		| depth
	move.l	92(%sp),%d7		| units
	move.l	%sp,%a3
	moveq	#7,%d1
1:	move.l	#nowhere,%d2		| planes that the display does not have
	tst.l	%d0
	ble.s	2f
	move.l	(%a2)+,%d2
	subq.l	#1,%d0
2:	move.l	%d2,(%a3)+
	dbra	%d1,1b
	lea	masks,%a1
	moveq	#0,%d6
	subq.l	#1,%d7
	bmi	9f
3:	LOADQ	0
	LOADQ	1
	LOADQ	2
	LOADQ	3
	MASK	0
	SWAPR	0 2 16
	SWAPR	1 3 16
	MASK	8
	SWAPR	0 1 8
	SWAPR	2 3 8
	MASK	16
	SWAPIN	0
	SWAPIN	1
	SWAPIN	2
	SWAPIN	3
	MASK	24
	SWAPR	0 2 2
	SWAPR	1 3 2
	MASK	32
	SWAPR	0 1 1
	SWAPR	2 3 1
	move.l	%d3,([0,%sp],%d6.l)
	move.l	%d2,([4,%sp],%d6.l)
	move.l	%d1,([8,%sp],%d6.l)
	move.l	%d0,([12,%sp],%d6.l)
	LSRQ	32 0
	LSRQ	32 1
	LSRQ	32 2
	LSRQ	32 3
	move.l	%d3,([16,%sp],%d6.l)
	move.l	%d2,([20,%sp],%d6.l)
	move.l	%d1,([24,%sp],%d6.l)
	move.l	%d0,([28,%sp],%d6.l)
	addq.l	#4,%d6
	dbra	%d7,3b
9:	lea	32(%sp),%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| void p2c64(const u8 *const *planes, u8 *to, int units of 32 pixels)
|
| The way back, with the same steps from the last to the first. Always eight planes.

	.macro	PLANES lo hi dn
	move.l	(\lo,%a3),%a4
	move.l	(%a4,%d6.l),%d\dn
	move.l	(\hi,%a3),%a4
	move.l	(%a4,%d6.l),%d4
	.endm
	.globl	p2c64
p2c64:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	48(%sp),%a3		| planes
	move.l	52(%sp),%a0		| to
	move.l	56(%sp),%d7		| units
	lea	masks,%a1
	moveq	#0,%d6
	subq.l	#1,%d7
	bmi	9f
3:	PLANES	0 16 3
	.word	0x4E7C, (12<<12)+(3<<9)+4	| PACK64 d4.L,d3.H
	PLANES	4 20 2
	.word	0x4E7C, (12<<12)+(2<<9)+4
	PLANES	8 24 1
	.word	0x4E7C, (12<<12)+(1<<9)+4
	PLANES	12 28 0
	.word	0x4E7C, (12<<12)+(0<<9)+4
	MASK	32
	SWAPR	0 1 1
	SWAPR	2 3 1
	MASK	24
	SWAPR	0 2 2
	SWAPR	1 3 2
	MASK	16
	SWAPIN	0
	SWAPIN	1
	SWAPIN	2
	SWAPIN	3
	MASK	8
	SWAPR	0 1 8
	SWAPR	2 3 8
	MASK	0
	SWAPR	0 2 16
	SWAPR	1 3 16
	Q	6 0 0 3 0		| move.q d0,(a0)+
	Q	6 1 0 3 0
	Q	6 2 0 3 0
	Q	6 3 0 3 0
	addq.l	#4,%d6
	dbra	%d7,3b
9:	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

	.balign	8
masks:	.long	0x0000FFFF,0x0000FFFF, 0x00FF00FF,0x00FF00FF, 0x00000000,0xF0F0F0F0
	.long	0x33333333,0x33333333, 0x55555555,0x55555555
	.asciz	"$VER: NyxPaint 1.0 (2.1.2027)"
	.balign	4

	.bss
	.balign	4
stack:	.skip	12
nowhere:
	.skip	1024
	.section .note.GNU-stack,"",@progbits
