| Resident structures. Pointer fields hold offsets from the start of the module;
| patch_kickstart_for_aaa() adds the address the module is placed at. It also
| needs the fixed places of the other residents (28, 56) and of the vectors (84).
	.section .romtag,"ax"
	.globl	_start
_start:	.short	0x4AFC			| rt_MatchWord
	.long	0			| rt_MatchTag
	.long	scsi - _start		| rt_EndSkip: exec goes on with the next one
	.byte	1			| rt_Flags = RTF_COLDSTART
	.byte	2			| rt_Version
	.byte	0			| rt_Type = NT_UNKNOWN
	.byte	-50			| rt_Pri: after intuition, before the boot strap
	.long	name - _start		| rt_Name
	.long	idstr - _start		| rt_IdString
	.long	init - _start		| rt_Init
	.balign	4
scsi:	.short	0x4AFC
	.long	scsi - _start
	.long	mem - _start
	.byte	1
	.byte	1
	.byte	0
	.byte	-55			| after the boards have added their drivers
	.long	sname - _start
	.long	sidstr - _start
	.long	sinit - _start
	.balign	4
mem:	.short	0x4AFC
	.long	mem - _start
	.long	__module_end - _start
	.byte	1
	.byte	1
	.byte	0
	.byte	104			| when the boards have their addresses, before anything else
	.long	mname - _start
	.long	midstr - _start
	.long	minit - _start
	.balign	4
| Called from the patched ROM filesystem, see scsi64.c.
	bra.w	ffs_address
	bra.w	ffs_address_and_command
	bra.w	ffs_command_and_doio
	bra.w	ffs_bitmap_place
	bra.w	ffs_bitmap_bytes
	bra.w	ffs_bitmap_count
	bra.w	ffs_bitmap_bits
	bra.w	wb_volume_title

| Called from Workbench for the title of a disk window, where the original counts bytes in 32 bits.
| a3 = InfoData: 12 blocks, 16 used blocks, 20 bytes in a block. Returns d0 = percent full,
| d6 and d5 = free space and its unit, d7 and d4 = used space and its unit.
wb_volume_title:
	move.l	12(%a3),%d0
	sub.l	16(%a3),%d0
	bsr.s	space
	move.l	%d0,%d6
	move.l	%d1,%d5
	move.l	16(%a3),%d0
	bsr.s	space
	move.l	%d0,%d7
	move.l	%d1,%d4
	move.l	12(%a3),%d1
	move.l	16(%a3),%d0
	bra.s	2f
1:	lsr.l	#1,%d0			| so that 100 times as much fits into 32 bits
	lsr.l	#1,%d1
2:	cmp.l	#0x1000000,%d1
	bhs.s	1b
	tst.l	%d1
	beq.s	3f
	mulu.l	#100,%d0
	move.l	%d1,%a0
	lsr.l	#1,%d1
	add.l	%d1,%d0
	move.l	%a0,%d1
	divu.l	%d1,%d0
3:	rts
| d0 = blocks -> d0 = kilobytes or megabytes, d1 = 'K' or 'M'
space:	move.l	%d0,%d1
	and.l	#1023,%d1
	mulu.l	20(%a3),%d1
	lsr.l	#8,%d1
	lsr.l	#2,%d1
	lsr.l	#8,%d0
	lsr.l	#2,%d0
	mulu.l	20(%a3),%d0
	add.l	%d1,%d0
	moveq	#75,%d1
	cmp.l	#9999,%d0
	bls.s	1f
	lsr.l	#8,%d0
	lsr.l	#2,%d0
	moveq	#77,%d1
1:	rts

init:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	%a6,-(%sp)
	bsr.w	c_init
	addq.l	#4,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
sinit:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	move.l	%a6,-(%sp)
	bsr.w	scsi_init
	addq.l	#4,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
minit:	movem.l	%d2-%d7/%a2-%a6,-(%sp)
	lea	mark060(%pc),%a5
	jsr	-30(%a6)		| Supervisor
	move.l	%a6,-(%sp)
	bsr.w	mem_init
	addq.l	#4,%sp
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
| Kickstart 3.1 takes a 68060 for a 68040. Only a 68060 has the register PCR, which names it.
mark060:
	or.w	#0x0700,%sr
	movec	%vbr,%a0
	move.l	16(%a0),%d1		| the vector for illegal instructions
	lea	1f(%pc),%a1
	move.l	%a1,16(%a0)
	move.l	%sp,%a1
	moveq	#0,%d0
	.short	0x4E7A,0x0808		| movec PCR,d0
1:	move.l	%a1,%sp
	move.l	%d1,16(%a0)
	swap	%d0
	cmp.w	#0x0430,%d0
	bne.s	2f
	or.w	#0x80,296(%a6)		| AttnFlags: AFF_68060
2:	rte
name:	.asciz	"aaamodes"
idstr:	.asciz	"aaamodes 1.1 (1.1.2027)\r\n"
sname:	.asciz	"scsi64"
sidstr:	.asciz	"scsi64 1.0 (1.1.2027)\r\n"
mname:	.asciz	"aaamem"
midstr:	.asciz	"aaamem 1.1 (1.1.2027)\r\n"
	.even
	.section .note.GNU-stack,"",@progbits
