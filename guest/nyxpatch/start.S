| Entry from the Shell, library calls, and the entry of the input handler.
	.text
	.globl	_start
_start:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	jsr	install
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

| u32 lib_call(void *base, int offset, const u32 regs[6]): d0-d1, a0-a3
	.globl	lib_call
lib_call:
	movem.l	%a2-%a3/%a5-%a6,-(%sp)
	move.l	20(%sp),%a6
	move.l	24(%sp),%a5
	add.l	%a6,%a5
	move.l	28(%sp),%a0
	movem.l	(%a0),%d0-%d1/%a0-%a3
	jsr	(%a5)
	movem.l	(%sp)+,%a2-%a3/%a5-%a6
	rts

| input.device: a0 the events, a1 our data; the events to go on with in d0
	.globl	handler_entry
handler_entry:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	%a0,-(%sp)
	jsr	handler
	addq.l	#4,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts

	.globl	version_tag
version_tag:
	.asciz	"$VER: NyxPatch 1.0 (2.1.2027)"
	.balign	4
	.section .note.GNU-stack,"",@progbits
