| L:pc-handler. AmigaDOS starts it here, with the first packet at the message port of the process.
	.text
	.globl	_start
_start:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	jsr	handler
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	moveq	#0,%d0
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
