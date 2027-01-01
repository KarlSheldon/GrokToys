/* scsi64: 64-bit disk addresses and fast transfers for the A4091's scsi.device,
 * and for the filesystem in the Kickstart 3.1 ROM.
 *
 * The driver of 1993 takes the place on the disk as a byte offset of 32 bits,
 * which ends at 4 GB. This adds both later conventions for larger disks: the
 * TD64 commands (24-27) and the "new style" ones (NSCMD_TD_READ64 and so on).
 * Reads and writes, old and new, go to the disk port of the emulated board,
 * which moves the data straight to or from memory in one go. Everything else
 * still goes to the original driver.
 *
 * Disk port, at +$A00000 on the board:
 *   +0       reads 'GT64'
 *   +$10+4n  reads 1 if SCSI unit n is a disk of the port; writing the address
 *            of an IOStdReq there does the transfer and sets io_Actual, io_Error
 *
 * The filesystem computes a 32-bit byte offset in two places. Both now call
 * ffs_address, which gives the upper half in io_Actual and, when that is not
 * zero, uses the TD64 command. It also takes the number of a bitmap block as a
 * signed 16-bit number, which goes wrong from 17 GB with blocks of 512 bytes;
 * the ffs_bitmap_ routines do these steps with 32 bits.
 */

typedef unsigned char UBYTE;
typedef unsigned short UWORD;
typedef unsigned long ULONG;
typedef long LONG;

#define L(p, o) (*(volatile ULONG *)((UBYTE *)(p) + (o)))
#define W(p, o) (*(volatile UWORD *)((UBYTE *)(p) + (o)))
#define B(p, o) (*(volatile UBYTE *)((UBYTE *)(p) + (o)))

#define PORT 0x00A00000UL
#define UNITS 7

struct Scsi64 {
  char id[40]; /* lib_IdString of the device points here, which is how we find this */
  ULONG magic;
  void *exec;
  ULONG oldBegin, oldOpen;
  UBYTE *port;
  void *unit[UNITS]; /* io_Unit of each open SCSI unit */
};
#define MAGIC 0x47543634UL

/* d0-d1/a0-a1/a6 call of a library function */
static ULONG lib(void *base, LONG lvo, ULONG d0, ULONG d1, ULONG a0, ULONG a1) {
  register ULONG rd0 __asm__("d0") = d0;
  register ULONG rd1 __asm__("d1") = d1;
  register ULONG ra0 __asm__("a0") = a0;
  register ULONG ra1 __asm__("a1") = a1;
  register ULONG ra2 __asm__("a2") = (ULONG)base - lvo;
  __asm__ volatile("move.l a6,-(sp)\n	move.l %5,a6\n	jsr (a2)\n	move.l (sp)+,a6"
                   : "+r"(rd0), "+r"(rd1), "+r"(ra0), "+r"(ra1), "+r"(ra2)
                   : "r"(base)
                   : "cc", "memory");
  return rd0;
}

static const UWORD commands[] = {1,  2,  3,  4,  5,  9,  10, 11, 13,     14,     15,     18,     19, 20,
                                 22, 23, 24, 25, 26, 27, 28, 0x4000, 0xC000, 0xC001, 0xC002, 0xC003, 0};

static void reply(struct Scsi64 *s, UBYTE *io) {
  if (!(B(io, 30) & 1)) lib(s->exec, 378, 0, 0, 0, (ULONG)io); /* ReplyMsg unless IOF_QUICK */
}

/* Returns the original BeginIO when that has to do the request, or 0. */
ULONG c_begin(UBYTE *io, UBYTE *dev) {
  struct Scsi64 *s = (struct Scsi64 *)L(dev, 24);
  UWORD cmd = W(io, 28);
  int n;

  if (cmd == 0x4000) { /* NSCMD_DEVICEQUERY */
    UBYTE *r = (UBYTE *)L(io, 40);
    if (L(io, 36) < 16) {
      B(io, 31) = (UBYTE)-4; /* IOERR_BADLENGTH */
    } else {
      L(r, 0) = 0;
      L(r, 4) = 16;
      W(r, 8) = 5; /* NSDEVTYPE_TRACKDISK */
      W(r, 10) = 0;
      L(r, 12) = (ULONG)commands;
      L(io, 32) = 16;
      B(io, 31) = 0;
    }
    reply(s, io);
    return 0;
  }
  if (!(cmd == 2 || cmd == 3 || cmd == 10 || cmd == 11 || (cmd >= 24 && cmd <= 27) || (cmd >= 0xC000 && cmd <= 0xC003)))
    return s->oldBegin;
  for (n = 0; n < UNITS; n++) {
    if (s->unit[n] == (void *)L(io, 24)) {
      L(s->port, 16 + 4 * n) = (ULONG)io;
      reply(s, io);
      return 0;
    }
  }
  return s->oldBegin;
}

void c_opened(UBYTE *io, ULONG unit, UBYTE *dev) {
  struct Scsi64 *s = (struct Scsi64 *)L(dev, 24);
  if (B(io, 31) == 0 && unit < UNITS && L(s->port, 16 + 4 * unit) == 1) s->unit[unit] = (void *)L(io, 24);
}

ULONG c_oldopen(UBYTE *dev) { return ((struct Scsi64 *)L(dev, 24))->oldOpen; }

void h_begin(void), h_open(void);
__asm__(
    "	.text\n"
    /* BeginIO(a1=io, a6=device) */
    "h_begin:	move.l a6,-(sp)\n	move.l a1,-(sp)\n	bsr.w c_begin\n	move.l (sp)+,a1\n	addq.l #4,sp\n"
    "	tst.l d0\n	beq.s 1f\n	move.l d0,a0\n	jmp (a0)\n"
    "1:	rts\n"
    /* Open(d0=unit, d1=flags, a1=io, a6=device) */
    "h_open:	move.l a6,-(sp)\n	move.l d0,-(sp)\n	move.l a1,-(sp)\n	move.l d1,-(sp)\n"
    "	move.l a6,-(sp)\n	bsr.w c_oldopen\n	addq.l #4,sp\n	move.l d0,a0\n"
    "	move.l (sp)+,d1\n	move.l (sp),a1\n	move.l 4(sp),d0\n	jsr (a0)\n"
    "	move.l d0,-(sp)\n	move.l 12(sp),-(sp)\n	move.l 12(sp),-(sp)\n	move.l 12(sp),-(sp)\n"
    "	bsr.w c_opened\n	lea 12(sp),sp\n	move.l (sp)+,d0\n	lea 12(sp),sp\n	rts\n"

    /* ffs_address: d0 = block, a1 = IOStdReq, a5 = the filesystem's variables:
     *   16 DosEnvec  104 sectors per cylinder  116 first cylinder
     *   158.w log2 of the block size  160 lower half of the partition's start
     * May change d0, d1. */
    "	.globl ffs_address, ffs_address_and_command, ffs_command_and_doio\n"
    "ffs_address:\n"
    "	movem.l d2-d4/a0,-(sp)\n"
    "	move.w 158(a5),d1\n"
    "	moveq #32,d2\n"
    "	sub.w d1,d2\n"
    "	move.l d0,d3\n"
    "	lsr.l d2,d3\n"
    "	lsl.l d1,d0\n"            /* d3:d0 = place in the partition */
    "	move.l 116(a5),d2\n"
    "	mulu.l 104(a5),d2\n"      /* first sector */
    "	move.l 16(a5),a0\n"
    "	move.l 4(a0),d1\n"        /* sector size in longs */
    "	moveq #31,d4\n"
    "1:	subq.l #1,d4\n"
    "	lsr.l #1,d1\n"
    "	bne.s 1b\n"
    "	lsr.l d4,d2\n"            /* upper half of the partition's start */
    "	add.l 160(a5),d0\n"
    "	addx.l d2,d3\n"
    "	move.l d0,44(a1)\n"
    "	move.l d3,32(a1)\n"
    "	movem.l (sp)+,d2-d4/a0\n"
    "	rts\n"
    "ffs_command:\n"              /* CMD_READ, CMD_WRITE -> TD_READ64, TD_WRITE64 */
    "	tst.l 32(a1)\n"
    "	beq.s 1f\n"
    "	cmp.w #3,28(a1)\n"
    "	bhi.s 1f\n"
    "	add.w #22,28(a1)\n"
    "1:	rts\n"
    "ffs_address_and_command:\n"
    "	bsr.w ffs_address\n"
    "	bra.w ffs_command\n"
    "ffs_command_and_doio:\n"     /* stands for: jsr DoIO(a6); move.l (sp)+,d0 */
    "	bsr.w ffs_command\n"
    "	jsr -456(a6)\n"
    "	move.l (sp)+,a0\n"
    "	move.l (sp)+,d0\n"
    "	jmp (a0)\n"

    /* The bitmap: 172 table of its blocks  184.w blocks described by one of them
     *   186.w number of them
     * ffs_bitmap_place: d0 = block after the reserved ones -> a2 = entry in the
     * table, d0 = its place in the bitmap block in the upper half. Uses d2, d3. */
    "	.globl ffs_bitmap_place, ffs_bitmap_bytes, ffs_bitmap_count, ffs_bitmap_bits\n"
    "ffs_bitmap_place:\n"
    "	moveq #0,d2\n"
    "	move.w 184(a5),d2\n"
    "	divul.l d2,d3:d0\n"
    "	move.l 172(a5),a2\n"
    "	lea (a2,d0.l*4),a2\n"
    "	move.l d3,d0\n"
    "	swap d0\n"
    "	rts\n"
    "ffs_bitmap_count:\n"         /* d0.w = number of bitmap blocks: keep it, and */
    "	move.w d0,186(a5)\n"
    "ffs_bitmap_bytes:\n"         /* -> d0 = size of the table */
    "	moveq #0,d0\n"
    "	move.w 186(a5),d0\n"
    "	lsl.l #2,d0\n"
    "	rts\n"
    "ffs_bitmap_bits:\n"          /* -> d0 = blocks described by one bitmap block */
    "	moveq #0,d0\n"
    "	move.w 184(a5),d0\n"
    "	rts\n");

static int ends_with_scsi(const char *n) {
  static const char want[] = "scsi.device";
  const char *e = n, *w = want + sizeof(want) - 1;
  if (!n) return 0;
  while (*e) e++;
  while (w > want) {
    if (e == n || *--e != *--w) return 0;
  }
  return 1;
}

ULONG scsi_init(UBYTE *exec) {
  static const char expname[] = "expansion.library";
  static const char id[40] = "scsi 41.1 (1.1.2027) 64-bit\r\n";
  UBYTE *exp = (UBYTE *)lib(exec, 552, 37, 0, 0, (ULONG)expname);
  UBYTE *cd, *port, *dev;
  struct Scsi64 *s;
  unsigned i;

  if (!exp) return 0;
  cd = (UBYTE *)lib(exp, 72, 514, 84, 0, 0); /* FindConfigDev(0, Commodore, A4091) */
  if (!cd) return 0;
  port = (UBYTE *)(L(cd, 32) + PORT);
  if (L(port, 0) != MAGIC) return 0;
  for (dev = (UBYTE *)L(exec, 350); L(dev, 0); dev = (UBYTE *)L(dev, 0)) {
    /* The board's driver runs in RAM. Kickstart's own one, for IDE, is in the ROM. */
    if (ends_with_scsi((const char *)L(dev, 10)) && (L(dev, -28) & 0xFFF80000UL) != 0x00F80000UL) break;
  }
  if (!L(dev, 0)) return 0;
  s = (struct Scsi64 *)lib(exec, 198, sizeof(*s), 0x10001UL, 0, 0);
  if (!s) return 0;
  for (i = 0; i < sizeof(id); i++) s->id[i] = id[i];
  s->magic = MAGIC;
  s->exec = exec;
  s->port = port;
  lib(exec, 132, 0, 0, 0, 0); /* Forbid */
  L(dev, 24) = (ULONG)s;
  s->oldOpen = L(dev, -4);
  s->oldBegin = L(dev, -28);
  lib(exec, 420, (ULONG)h_open, 0, (ULONG)-6, (ULONG)dev); /* SetFunction */
  lib(exec, 420, (ULONG)h_begin, 0, (ULONG)-30, (ULONG)dev);
  lib(exec, 138, 0, 0, 0, 0); /* Permit */
  return (ULONG)s;
}
