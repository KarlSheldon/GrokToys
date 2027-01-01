/* aaamem: gives AmigaOS the memory that its own start-up does not find.
 *
 * Zorro III boards describe at most 1 GB each, and Kickstart 3.1 puts them between
 * $40000000 and $7FFFFFFF only. The emulated machine has RAM that it can show in any
 * 16 MB area of $10000000-$7FFFFFFF. After the boards have been configured this finds
 * the areas that nothing uses, has the RAM put there, and adds them to exec's list as
 * ordinary Fast RAM. All of it stays below $80000000, so an address or a size is never
 * negative for a program that uses signed numbers.
 *
 * The AAA chips have up to 16 MB of Chip RAM, and the CPU sees only 2 MB of it at the
 * usual place. The rest is at $02200000: the lower 24 bits of such an address are the
 * address for the chips, which ignore the upper ones.
 *
 * $DFF498 reads: MB of Chip RAM above 2 MB << 16 | number of 16 MB pieces of RAM left.
 *         write: first address | number of pieces to put there.
 *                $02000000 shows the Chip RAM, 0 takes everything away again (after a reset
 *                the RAM is still where the system before it put it).
 */

typedef unsigned char UBYTE;
typedef unsigned long ULONG;

#define L(p, o) (*(volatile ULONG *)((UBYTE *)(p) + (o)))
#define PORT (*(volatile ULONG *)0xDFF498)

#define CALL4(base, lvo, rd0, rd1, rd2, ra0, ra1)                                         \
  ({                                                                                      \
    register ULONG d0_ __asm__("d0") = (ULONG)(rd0);                                      \
    register ULONG d1_ __asm__("d1") = (ULONG)(rd1);                                      \
    register ULONG d2_ __asm__("d2") = (ULONG)(rd2);                                      \
    register ULONG a0_ __asm__("a0") = (ULONG)(ra0);                                      \
    register ULONG a1_ __asm__("a1") = (ULONG)(ra1);                                      \
    register ULONG a2_ __asm__("a2") = (ULONG)(base);                                     \
    __asm__ volatile("move.l a6,-(sp)\n	move.l a2,a6\n	jsr -" #lvo "(a6)\n	move.l (sp)+,a6" \
                     : "+r"(d0_), "+r"(d1_), "+r"(a0_), "+r"(a1_)                         \
                     : "r"(d2_), "r"(a2_)                                                 \
                     : "cc", "memory");                                                   \
    d0_;                                                                                  \
  })

#define FIRST 0x10
#define LAST 0x7F

/* end is the last address */
static void taken(UBYTE *used, ULONG start, ULONG end) {
  ULONG i;
  for (i = start >> 24; i <= end >> 24 && i <= LAST; i++) used[i] = 1;
}

void mem_init(void *exec) {
  UBYTE used[LAST + 1];
  ULONG chip, left, i, n;
  void *expansion;
  UBYTE *p;

  PORT = 0;
  chip = PORT >> 16;
  left = PORT & 0xFFFF;

  if (chip) {
    PORT = 0x02000000UL;
    CALL4(exec, 618, chip << 20, 0x103, -20, 0x02200000UL, "AAA Chip RAM"); /* PUBLIC CHIP LOCAL */
  }
  if (!left) return;
  for (i = 0; i <= LAST; i++) used[i] = 0;
  expansion = (void *)CALL4(exec, 552, 0, 0, 0, 0, "expansion.library");
  if (!expansion) return;
  for (p = 0; (p = (UBYTE *)CALL4(expansion, 72, -1, -1, 0, p, 0));) /* FindConfigDev */
    if (L(p, 36)) taken(used, L(p, 32), L(p, 32) + L(p, 36) - 1);
  CALL4(exec, 414, 0, 0, 0, 0, expansion);
  for (p = (UBYTE *)L(exec, 322); L(p, 0); p = (UBYTE *)L(p, 0)) taken(used, L(p, 20), L(p, 24) - 1); /* MemList */

  for (i = FIRST; i <= LAST && left; i += n) {
    for (n = 0; i + n <= LAST && n < left && !used[i + n]; n++) {}
    if (!n) {
      n = 1;
      continue;
    }
    PORT = i << 24 | n;
    left -= n;
    CALL4(exec, 618, n << 24, 5, 10, i << 24, "AAA Fast RAM"); /* AddMemList: PUBLIC FAST */
  }
}
