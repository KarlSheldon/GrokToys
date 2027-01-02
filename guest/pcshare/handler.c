/* L:pc-handler: a folder of the PC as the volume PC:. The emulator does the work (src/host/pc_share.cpp).
 * Here the packets are only taken in and answered, and the memory for locks comes from here. */
typedef unsigned char u8;
typedef unsigned int u32;

extern u32 lib_call(void *base, int offset, const u32 *regs);
#define SysBase (*(void **)4)
#define CALL(base, off, ...) lib_call((base), (off), (const u32[8]){__VA_ARGS__}) /* d0-d3, a0-a3 */
#define U(p) ((u32)(p))
#define L(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define REG ((volatile u32 *)0x00D8F0D0)
#define MAGIC 0x4E795043

static const char version[] __attribute__((used)) = "$VER: pc-handler 1.0 (2.1.2027)";
static struct { u32 packet, spare, freed, volume, port; } volatile control;

void *memset(void *p, int c, u32 n) { /* the compiler asks for it */
  u8 *t = p;
  while (n-- > 0) *t++ = (u8)c;
  return p;
}

static u32 packet_get(u32 port) {
  CALL(SysBase, -384, 0, 0, 0, 0, port); /* WaitPort */
  return L(CALL(SysBase, -372, 0, 0, 0, 0, port), 10); /* GetMsg: ln_Name */
}
static void packet_answer(u32 port, u32 packet) {
  const u32 to = L(packet, 4);
  L(packet, 4) = port;
  CALL(SysBase, -366, 0, 0, 0, 0, to, L(packet, 0)); /* PutMsg */
}

void handler(void) {
  const u32 port = CALL(SysBase, -294) + 92; /* FindTask: pr_MsgPort */
  u32 packet = packet_get(port), volume = 0;
  void *const dos = (void *)CALL(SysBase, -552, 37, 0, 0, 0, 0, U("dos.library")); /* OpenLibrary */
  const int ok = dos && REG[1] == MAGIC;
  if (ok) {
    control.packet = 0;
    REG[0] = U(&control);
    control.port = port;
    volume = CALL(dos, -696, 0, U("PC"), 2); /* MakeDosEntry: a volume */
  }
  if (!volume) {
    L(packet, 12) = 0;
    L(packet, 16) = 218; /* not mounted */
    packet_answer(port, packet);
    if (dos) CALL(SysBase, -414, 0, 0, 0, 0, 0, U(dos)); /* CloseLibrary */
    return;
  }
  L(volume, 8) = port;
  CALL(dos, -192, 0, volume + 16); /* DateStamp */
  L(volume, 32) = 0x444F5300; /* disk type DOS */
  control.volume = volume >> 2;
  L(L(packet, 28) << 2, 8) = port; /* dn_Task: all packets to this process */
  L(packet, 12) = 0xFFFFFFFF;
  L(packet, 16) = 0;
  packet_answer(port, packet);
  CALL(dos, -678, 0, volume); /* AddDosEntry */
  for (;;) {
    if (!control.spare) control.spare = CALL(SysBase, -198, 24, 0x10001); /* AllocMem */
    packet = packet_get(port);
    control.packet = packet;
    REG[0] = U(&control);
    if (control.freed) {
      CALL(SysBase, -210, 24, 0, 0, 0, 0, control.freed); /* FreeMem */
      control.freed = 0;
    }
    packet_answer(port, packet);
  }
}
