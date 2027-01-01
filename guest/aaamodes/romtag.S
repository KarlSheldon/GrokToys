| Resident structure. Pointer fields hold offsets from the start of the module;
| patch_kickstart_for_aaa() adds the address the module is placed at.
	.section .romtag,"ax"
	.globl	_start
_start:	.short	0x4AFC			| rt_MatchWord
	.long	0			| rt_MatchTag
	.long	__module_end - _start	| rt_EndSkip
	.byte	1			| rt_Flags = RTF_COLDSTART
	.byte	1			| rt_Version
	.byte	0			| rt_Type = NT_UNKNOWN
	.byte	-50			| rt_Pri: after intuition, before the boot strap
	.long	name - _start		| rt_Name
	.long	idstr - _start		| rt_IdString
	.long	init - _start		| rt_Init
init:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	%a6,-(%sp)
	bsr.w	c_init
	addq.l	#4,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
name:	.asciz	"aaamodes"
idstr:	.asciz	"aaamodes 1.0 (1.1.2027)\r\n"
	.even
	.section .note.GNU-stack,"",@progbits
