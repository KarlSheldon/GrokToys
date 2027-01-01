| 68060.library: shares out the RAM above 4 GB. build_68060_library() puts this position
| independent code into the library and calls the entries at 0, 4, 8 and 12.
|
| The memory is a list of free pieces in the order of their addresses. The first 16 bytes of a
| piece are the address of the next one (0: none) and its size, both 64 bits. Every piece starts
| at a multiple of 16. Each call runs under Forbid(), which also keeps the upper halves of the
| data registers, and returns its results in 32-bit halves.
|
| Fields of the library base (a6): 34 SysBase, 42 start and 50 size of that memory, 58 set on a
| 68060-64, 64 address of the first free piece, 72 number of free bytes.

	.macro Q page, fn, dn, mode, reg
	.short	0x4E7C, (\fn<<12)+(\dn<<9)+(\page<<6)+(\mode<<3)+\reg
	.endm
	.macro MOVEQ64 s, d	| MOVE.Q Ds,Dd
	Q	0, 0, \d, 0, \s
	.endm
	.macro ADD64 s, d
	Q	0, 1, \d, 0, \s
	.endm
	.macro SUB64 s, d
	Q	0, 2, \d, 0, \s
	.endm
	.macro LD64 s, d	| (Ds.Q) to Dd
	Q	0, 8, \d, 0, \s
	.endm
	.macro ST64 s, d	| Ds to (Dd.Q)
	Q	0, 9, \s, 0, \d
	.endm
	.macro PACK hi, d	| the lower half of Dhi becomes the upper one of Dd
	Q	0, 12, \d, 0, \hi
	.endm
	.macro UNPACK s, hi
	Q	0, 13, \s, 0, \hi
	.endm
	.macro CMP64 s, d	| flags of Dd - Ds
	Q	1, 0, \d, 0, \s
	.endm
	.macro TST64 s
	Q	1, 11, 0, 0, \s
	.endm
	.macro ADDQ64 n, d
	Q	2, 5, \d, (\n>>3), (\n&7)
	.endm
	.macro SUBQ64 n, d
	Q	2, 6, \d, (\n>>3), (\n&7)
	.endm
	.macro LSR64 n, d
	Q	2, 1, \d, (\n>>3), (\n&7)
	.endm
	.macro LSL64 n, d
	Q	2, 0, \d, (\n>>3), (\n&7)
	.endm
	.macro EXTU64 s, d
	Q	4, 4, \d, 0, \s
	.endm
	.macro MEMQ off, d	| a quadword of the library base
	Q	0, 0, \d, 5, 6
	.short	\off
	.endm
	.macro PUTQ s, off
	Q	0, 6, \s, 5, 6
	.short	\off
	.endm
	.macro ROUND d		| bytes up to a multiple of 16; 0 if there are too many
	SUBQ64	1, \d
	LSR64	4, \d
	ADDQ64	1, \d
	LSL64	4, \d
	.endm

	.equ	SYS, 34
	.equ	START, 42
	.equ	SIZE, 50
	.equ	IS64, 58
	.equ	HEAD, 64
	.equ	FREE, 72

	.text
	bra.w	setup
	bra.w	alloc
	bra.w	free
	bra.w	avail

| a6 = library base with its first fields set, on a 68060-64
setup:	movem.l	%d0-%d3,-(%sp)
	moveq	#0,%d0
	EXTU64	0, 0
	MEMQ	SIZE, 1
	PUTQ	1, FREE
	beq.s	1f
	MEMQ	START, 2
	MOVEQ64	2, 3
	ST64	0, 3			| no next piece
	ADDQ64	8, 3
	ST64	1, 3
	MOVEQ64	2, 0
1:	PUTQ	0, HEAD
	movem.l	(%sp)+,%d0-%d3
	rts

lock:	move.l	%a6,-(%sp)
	move.l	SYS(%a6),%a6
	jsr	-132(%a6)		| Forbid
	move.l	(%sp)+,%a6
	rts
unlock:	movem.l	%d0-%d1/%a0-%a1/%a6,-(%sp)
	move.l	SYS(%a6),%a6
	jsr	-138(%a6)		| Permit
	movem.l	(%sp)+,%d0-%d1/%a0-%a1/%a6
	rts

| AllocMem64(d0 = size high, d1 = size low): d0 = address high, d1 = low; both 0 if there is
| no piece as large. The address is a multiple of 16. The memory is not cleared.
alloc:	movem.l	%d2-%d7,-(%sp)
	tst.l	IS64(%a6)
	beq.w	none
	move.l	%d0,%d2
	or.l	%d1,%d2
	beq.w	none
	bsr.w	lock
	PACK	0, 1
	ROUND	1
	beq.w	fail
	lea	HEAD(%a6),%a0
	move.l	%a0,%d4
	EXTU64	4, 4			| D4: where the address of the piece is from
1:	LD64	4, 2			| D2: the piece
	TST64	2
	beq.w	fail
	MOVEQ64	2, 3
	ADDQ64	8, 3
	LD64	3, 5			| D5: its size
	CMP64	1, 5
	bcc.s	2f
	MOVEQ64	2, 4
	bra.s	1b
2:	SUB64	1, 5
	beq.s	3f
	ST64	5, 3			| take the end of it
	ADD64	5, 2
	bra.s	4f
3:	LD64	2, 6			| take all of it
	ST64	6, 4
4:	MEMQ	FREE, 6
	SUB64	1, 6
	PUTQ	6, FREE
	UNPACK	2, 0
	move.l	%d2,%d1
	bsr.w	unlock
	movem.l	(%sp)+,%d2-%d7
	rts
fail:	bsr.w	unlock
none:	moveq	#0,%d0
	moveq	#0,%d1
	movem.l	(%sp)+,%d2-%d7
	rts

| FreeMem64(d0/d1 = address, d2/d3 = size as given to AllocMem64): d0 = 1, or 0 and nothing
| changed if that is not memory of AllocMem64 or some of it is free already.
free:	movem.l	%d2-%d7,-(%sp)
	tst.l	IS64(%a6)
	beq.w	none
	move.l	%d2,%d4
	or.l	%d3,%d4
	beq.w	none
	moveq	#15,%d4
	and.l	%d1,%d4
	bne.w	none
	bsr.w	lock
	PACK	0, 1			| D1: start
	PACK	2, 3
	ROUND	3			| D3: size
	beq.w	fail
	MEMQ	START, 2
	CMP64	2, 1
	bcs.w	fail
	MEMQ	SIZE, 5
	CMP64	3, 5
	bcs.w	fail
	ADD64	2, 5
	SUB64	3, 5			| the last place where it could start
	CMP64	1, 5
	bcs.w	fail
	lea	HEAD(%a6),%a0
	move.l	%a0,%d4
	EXTU64	4, 4			| D4: the piece before, or HEAD
	moveq	#0,%d7
	EXTU64	7, 7			| D7: the end of the piece before, or 0
1:	LD64	4, 2			| D2: the piece after
	TST64	2
	beq.s	2f
	CMP64	1, 2
	bhi.s	2f
	MOVEQ64	2, 4
	MOVEQ64	2, 6
	ADDQ64	8, 6
	LD64	6, 7
	ADD64	2, 7
	bra.s	1b
2:	CMP64	7, 1			| the piece before ends after the start
	bcs.w	fail
	MOVEQ64	1, 5
	ADD64	3, 5			| D5: the end
	TST64	2
	beq.s	3f
	CMP64	5, 2			| the piece after starts before the end
	bcs.w	fail
3:	MEMQ	FREE, 6
	ADD64	3, 6
	PUTQ	6, FREE
	CMP64	5, 2			| join with the piece after
	bne.s	4f
	MOVEQ64	2, 6
	ADDQ64	8, 6
	LD64	6, 0
	ADD64	0, 3
	LD64	2, 2
4:	CMP64	7, 1			| join with the piece before
	bne.s	5f
	MOVEQ64	4, 6
	ADDQ64	8, 6
	LD64	6, 0
	ADD64	0, 3
	ST64	3, 6
	ST64	2, 4
	bra.s	6f
5:	ST64	1, 4
	ST64	2, 1
	ADDQ64	8, 1
	ST64	3, 1
6:	moveq	#1,%d0
	bsr.w	unlock
	movem.l	(%sp)+,%d2-%d7
	rts

| AvailMem64(a0 = 0 or the place for the size of the largest piece, high and low):
| d0/d1 = number of free bytes
avail:	movem.l	%d2-%d7,-(%sp)
	moveq	#0,%d5
	tst.l	IS64(%a6)
	beq.s	3f
	bsr.w	lock
	EXTU64	5, 5			| D5: the largest
	MEMQ	HEAD, 2
1:	TST64	2
	beq.s	2f
	MOVEQ64	2, 3
	ADDQ64	8, 3
	LD64	3, 4
	LD64	2, 2
	CMP64	5, 4
	bls.s	1b
	MOVEQ64	4, 5
	bra.s	1b
2:	MEMQ	FREE, 1
	UNPACK	1, 0
	UNPACK	5, 4
	bsr.w	unlock
	bra.s	4f
3:	moveq	#0,%d0
	moveq	#0,%d1
	moveq	#0,%d4
4:	tst.l	%a0
	beq.s	5f
	move.l	%d4,(%a0)+
	move.l	%d5,(%a0)
5:	movem.l	(%sp)+,%d2-%d7
	rts
	.balign	4
	.section .note.GNU-stack,"",@progbits
