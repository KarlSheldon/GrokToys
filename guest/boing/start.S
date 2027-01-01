| Program entry for Workbench and the Shell, and the glue C cannot express.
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
1:	jsr	demo_main
	tst.l	%d7
	beq.s	2f
	move.l	4.w,%a6
	jsr	-132(%a6)		| Forbid: Workbench unloads us after the reply
	move.l	%d7,%a1
	jsr	-378(%a6)		| ReplyMsg
2:	moveq	#0,%d0
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| ULONG lib_call(void *base, LONG offset, const ULONG regs[8]): d0-d3, a0-a3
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

| Vertical blank server
	.globl	vblank_entry
vblank_entry:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	jsr	vblank
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	moveq	#0,%d0			| Z set: let the other servers run
	rts

	.globl	assets
	.balign	4
assets:	.incbin	"assets.bin"
	.asciz	"$VER: AAABoing 1.0 (1.1.2027)"
	.section .note.GNU-stack,"",@progbits
