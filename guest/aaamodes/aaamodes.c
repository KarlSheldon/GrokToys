/* aaamodes: Kickstart-resident module that adds the native AAA/Nyx screen modes.
 *
 * The emulator places this module in the unused tail of the loaded Kickstart
 * image (see src/host/aaa_patch.cpp). It is position independent, has no
 * writable globals, and keeps its state in allocated memory whose address is
 * parked in the AAA scratch register $DFF494.
 *
 * How a mode works: a Nyx screen is an ordinary Intuition screen with an
 * ordinary planar BitMap, so Intuition, graphics and layers draw into it
 * unchanged. A standard "carrier" mode keeps the classic copper list, palette
 * and sprites alive. Each vertical blank, if the front screen uses a Nyx mode,
 * Monica is pointed at that BitMap and scans all of it out.
 *
 * Rebuild with guest/build.sh; the result is committed as a C++ byte array.
 */

typedef unsigned char UBYTE;
typedef unsigned short UWORD;
typedef short WORD;
typedef unsigned long ULONG;
typedef long LONG;

#define REG(a) (*(volatile ULONG *)(0x00DFF000UL + (a)))
#define AAA_BPLPT_LO 0x3E0 /* planes 1-6 */
#define AAA_BPLPT_HI 0x5D8 /* planes 7-16 */
#define AAA_DIWSTRT 0x3C4
#define AAA_DIWSTOP 0x3C8
#define AAA_BPLSTRIDE 0x3CC
#define AAA_PTRPOS 0x3D0
#define AAA_BPLSCROLL 0x3D4
#define AAA_BPLSIZE 0x3D8
#define AAA_BPLCON 0x504
#define AAA_MONITORID 0x488
#define AAA_STATE 0x494
#define AAA_SCREENMODES 0x48C

#define NYX_MASK 0xFFF00000UL
#define NYX_ID 0x0AA00000UL
#define IS_NYX(id) (((id) & NYX_MASK) == NYX_ID)
#define INVALID_ID 0xFFFFFFFFUL
#define CARRIER(id) ((id) & 0x0000EFFFUL) /* same mode on the default monitor */

struct Mode {
  ULONG id;
  UWORD w, h;
  UWORD resx, resy; /* DisplayInfo.Resolution, in 1/1000 of a display line */
  char name[16];
};

/* IDs are 0x0AAn1000 | classic mode key; n is the table index. */
#define MODE(n, key) (NYX_ID | ((ULONG)(n) << 16) | 0x1000UL | (key))
static const struct Mode modes[] = {
    {MODE(0, 0x0000), 320, 256, 44, 44, "NYX:320x256"},
    {MODE(1, 0x8000), 640, 256, 22, 44, "NYX:640x256"},
    {MODE(2, 0x8004), 640, 512, 22, 22, "NYX:640x512"},
    {MODE(3, 0x8004), 720, 576, 22, 22, "NYX:720x576"},
    {MODE(4, 0x8004), 800, 600, 22, 22, "NYX:800x600"},
    {MODE(5, 0x8004), 1024, 768, 22, 22, "NYX:1024x768"},
    {MODE(6, 0x8004), 1280, 1024, 22, 22, "NYX:1280x1024"},
};
#define NMODES ((ULONG)(sizeof(modes) / sizeof(modes[0])))

struct State {
  UBYTE server[22]; /* struct Interrupt: Node(14), is_Data, is_Code */
  UWORD pad;
  UBYTE *exec;
  UBYTE *gfx;
  UBYTE *intuition;
  ULONG oldNext, oldFind, oldGet, oldVideo, oldNotAvail, oldSet;
  UWORD active;
};
#define STATE ((struct State *)REG(AAA_STATE))

#define L(p, o) (*(ULONG *)((UBYTE *)(p) + (o)))
#define W(p, o) (*(UWORD *)((UBYTE *)(p) + (o)))
#define SW(p, o) (*(WORD *)((UBYTE *)(p) + (o)))
#define B(p, o) (*((UBYTE *)(p) + (o)))

/* One call primitive for every library function: fn and base in registers. */
static ULONG call(ULONG fn, void *base, ULONG d0, ULONG d1, ULONG d2, ULONG a0, ULONG a1) {
  register ULONG r0 __asm__("d0") = d0;
  register ULONG r1 __asm__("d1") = d1;
  register ULONG r2 __asm__("d2") = d2;
  register ULONG p0 __asm__("a0") = a0;
  register ULONG p1 __asm__("a1") = a1;
  register ULONG f __asm__("a2") = fn;
  register void *b __asm__("a3") = base;
  __asm__ volatile("move.l %%a6,-(%%sp)\n\tmove.l %%a3,%%a6\n\tjsr (%%a2)\n\tmove.l (%%sp)+,%%a6"
                   : "+d"(r0), "+d"(r1), "+d"(r2), "+a"(p0), "+a"(p1)
                   : "a"(f), "a"(b)
                   : "memory", "cc");
  return r0;
}
#define LVO(base, off) ((ULONG)(base) - (off))

static const struct Mode *find_mode(ULONG id) {
  ULONG n = (id >> 16) & 15;
  if (!IS_NYX(id) || n >= NMODES || modes[n].id != id) return 0;
  return &modes[n];
}

static const struct Mode *mode_from_handle(ULONG h) {
  ULONG off = h - (ULONG)modes;
  if (off >= sizeof(modes)) return 0;
  return &modes[off / sizeof(modes[0])];
}

/* ---- graphics.library patches (called from the register glue below) ---- */

ULONG c_next(ULONG last, void *gfx) {
  ULONG id;
  if (IS_NYX(last)) {
    ULONG n = ((last >> 16) & 15) + 1;
    return n < NMODES ? modes[n].id : INVALID_ID;
  }
  id = call(STATE->oldNext, gfx, last, 0, 0, 0, 0);
  return id == INVALID_ID ? modes[0].id : id;
}

ULONG c_find(ULONG id, void *gfx) {
  if (IS_NYX(id)) return (ULONG)find_mode(id);
  return call(STATE->oldFind, gfx, id, 0, 0, 0, 0);
}

ULONG c_notavail(ULONG id, void *gfx) {
  if (IS_NYX(id)) {
    if (!find_mode(id)) return 0x80000000UL; /* DI_AVAIL_NOMONITOR-style: not available */
    id = CARRIER(id);
  }
  return call(STATE->oldNotAvail, gfx, id, 0, 0, 0, 0);
}

static void set_rect(UBYTE *r, const struct Mode *m) {
  W(r, 0) = 0;
  W(r, 2) = 0;
  W(r, 4) = m->w - 1;
  W(r, 6) = m->h - 1;
}

ULONG c_getdata(ULONG handle, UBYTE *buf, ULONG size, ULONG tag, ULONG id, void *gfx) {
  const struct Mode *m = handle ? mode_from_handle(handle) : find_mode(id);
  UBYTE tmp[128];
  ULONG n, i;
  if (!m) {
    if (!handle && IS_NYX(id)) return 0;
    return call(STATE->oldGet, gfx, size, tag, id, handle, (ULONG)buf);
  }
  for (i = 0; i < sizeof(tmp) / 4; ++i) ((ULONG *)tmp)[i] = 0;
  if (tag == 0x80003000UL) { /* DTAG_NAME: the default monitor may not name its modes */
    L(tmp, 0) = tag;
    L(tmp, 8) = 0x80000001UL;
    L(tmp, 12) = 7;
    for (i = 0; i < sizeof(m->name); ++i) tmp[16 + i] = m->name[i];
    n = 56;
  } else {
    if (tag == 0x84000000UL) /* DTAG_VEC is private and read in place by graphics */
      return call(STATE->oldGet, gfx, size, tag, CARRIER(m->id), 0, (ULONG)buf);
    n = call(STATE->oldGet, gfx, sizeof(tmp), tag, CARRIER(m->id), 0, (ULONG)tmp);
    if (!n) return 0;
    if (tag == 0x80000000UL) {        /* DTAG_DISP */
      /* Not LACE (Monica shows every line) or GENLOCK; usable by Workbench. DRAGGABLE
       * has to stay: Intuition does not autoscroll a screen without it. */
      L(tmp, 18) = (L(tmp, 18) & ~0x00000081UL) | 0x00000100UL;
      W(tmp, 22) = m->resx;
      W(tmp, 24) = m->resy;
    } else if (tag == 0x80001000UL) { /* DTAG_DIMS */
      W(tmp, 16) = 8;
      W(tmp, 18) = m->w;
      W(tmp, 20) = m->h;
      for (i = 26; i <= 58; i += 8) set_rect(tmp + i, m);
    } else if (tag == 0x80002000UL) { /* DTAG_MNTR */
      L(tmp, 84) = m->id;
    }
  }
  L(tmp, 4) = m->id;
  if (n > size) n = size;
  for (i = 0; i < n; ++i) buf[i] = tmp[i];
  return n;
}

/* SetDisplayInfoData: graphics rewrites every record when the chip revision or a
 * monitor changes. Ours are generated on demand, so there is nothing to store. */
ULONG c_setdata(ULONG handle, UBYTE *buf, ULONG size, ULONG tag, ULONG id, void *gfx) {
  if (handle ? mode_from_handle(handle) != 0 : IS_NYX(id)) return size;
  return call(STATE->oldSet, gfx, size, tag, id, handle, (ULONG)buf);
}

/* Swap our handles for the carrier's while graphics reads the tag list. */
ULONG c_video(void *cm, ULONG *tags, void *gfx) {
  ULONG *t, r, saved[2];
  ULONG *where[2];
  ULONG n = 0;
  for (t = tags; t && *t && n < 2; t += 2) {
    if (*t == 2) { /* TAG_MORE */
      t = (ULONG *)t[1] - 2;
      continue;
    }
    if (*t == 0x80000010UL || *t == 0x80000012UL) { /* NORMAL_DISP_SET / COERCE_DISP_SET */
      const struct Mode *m = mode_from_handle(t[1]);
      if (m) {
        where[n] = &t[1];
        saved[n++] = t[1];
        t[1] = call(STATE->oldFind, gfx, CARRIER(m->id), 0, 0, 0, 0);
      }
    }
  }
  r = call(STATE->oldVideo, gfx, 0, 0, 0, (ULONG)cm, (ULONG)tags);
  while (n) {
    --n;
    *where[n] = saved[n];
  }
  return r;
}

/* ---- vertical blank: point Monica at the front screen ---- */

void c_vblank(struct State *s) {
  UBYTE *scr = (UBYTE *)L(s->intuition, 60); /* IntuitionBase->FirstScreen */
  const struct Mode *m = 0;
  UBYTE *cm, *ri, *bm = 0;
  ULONG i, depth = 0;

  if (scr) {
    cm = (UBYTE *)L(scr, 44 + 4);       /* sc_ViewPort.ColorMap */
    ri = (UBYTE *)L(scr, 44 + 36);      /* sc_ViewPort.RasInfo */
    if (cm && B(cm, 1) >= 1) m = find_mode(L(cm, 36)); /* cm->VPModeID */
    if (ri) bm = (UBYTE *)L(ri, 4);
    if (bm) depth = B(bm, 5);
  }
  if (!m || !bm || depth == 0 || depth > 8) {
    if (s->active) {
      REG(AAA_BPLCON) = 0;
      s->active = 0;
    }
    return;
  }
  for (i = 0; i < depth; ++i)
    REG(i < 6 ? AAA_BPLPT_LO + i * 4 : AAA_BPLPT_HI + (i - 6) * 4) = L(bm, 8 + i * 4);
  REG(AAA_BPLSTRIDE) = W(bm, 0);
  REG(AAA_BPLSIZE) = ((ULONG)W(scr, 12) << 16) | W(scr, 14);
  /* Autoscroll and dragging move sc_LeftEdge/sc_TopEdge; RasInfo can scroll too. */
  REG(AAA_BPLSCROLL) = ((ULONG)(UWORD)(SW(ri, 8) - SW(scr, 8)) << 16) |
                       (UWORD)(SW(ri, 10) - SW(scr, 10));
  REG(AAA_PTRPOS) = ((ULONG)(UWORD)(SW(scr, 18) + SW(scr, 8)) << 16) |
                    (UWORD)(SW(scr, 16) + SW(scr, 10)); /* sc_MouseX, sc_MouseY */
  REG(AAA_DIWSTRT) = 0;
  REG(AAA_DIWSTOP) = ((ULONG)m->h << 16) | m->w;
  REG(AAA_BPLCON) = (7UL << 8) | depth;
  s->active = 1;
}

/* ---- register glue ---- */
void h_next(void), h_find(void), h_get(void), h_set(void), h_video(void), h_notavail(void), h_vblank(void);
__asm__(
    "	.text\n"
    "h_next:	move.l a6,-(sp)\n	move.l d0,-(sp)\n	bsr.w c_next\n	addq.l #8,sp\n	rts\n"
    "h_find:	move.l a6,-(sp)\n	move.l d0,-(sp)\n	bsr.w c_find\n	addq.l #8,sp\n	rts\n"
    "h_notavail:	move.l a6,-(sp)\n	move.l d0,-(sp)\n	bsr.w c_notavail\n	addq.l #8,sp\n	rts\n"
    "h_get:	move.l a6,-(sp)\n	move.l d2,-(sp)\n	move.l d1,-(sp)\n	move.l d0,-(sp)\n"
    "	move.l a1,-(sp)\n	move.l a0,-(sp)\n	bsr.w c_getdata\n	lea 24(sp),sp\n	rts\n"
    "h_set:	move.l a6,-(sp)\n	move.l d2,-(sp)\n	move.l d1,-(sp)\n	move.l d0,-(sp)\n"
    "	move.l a1,-(sp)\n	move.l a0,-(sp)\n	bsr.w c_setdata\n	lea 24(sp),sp\n	rts\n"
    "h_video:	move.l a6,-(sp)\n	move.l a1,-(sp)\n	move.l a0,-(sp)\n	bsr.w c_video\n	lea 12(sp),sp\n	rts\n"
    "h_vblank:	move.l a1,-(sp)\n	bsr.w c_vblank\n	addq.l #4,sp\n	lea 0xdff000,a0\n	moveq #0,d0\n	rts\n");

static ULONG set_function(UBYTE *exec, UBYTE *lib, LONG off, void (*fn)(void)) {
  /* SetFunction(a1=library, a0=offset, d0=new) */
  return call(LVO(exec, 420), exec, (ULONG)fn, 0, 0, (ULONG)-off, (ULONG)lib);
}

ULONG c_init(UBYTE *exec) {
  static const char gfxname[] = "graphics.library";
  static const char intname[] = "intuition.library";
  static const char ourname[] = "aaamodes";
  struct State *s;
  UBYTE *gfx, *ib;

  if ((REG(AAA_MONITORID) & 0xFFFF) != 0x0AAA) return 0;
  gfx = (UBYTE *)call(LVO(exec, 552), exec, 39, 0, 0, 0, (ULONG)gfxname);
  if (!gfx) return 0;
  ib = (UBYTE *)call(LVO(exec, 552), exec, 39, 0, 0, 0, (ULONG)intname);
  if (!ib) return 0;
  s = (struct State *)call(LVO(exec, 198), exec, sizeof(struct State), 0x10001UL, 0, 0, 0);
  if (!s) return 0;
  s->exec = exec;
  s->gfx = gfx;
  s->intuition = ib;
  REG(AAA_STATE) = (ULONG)s;

  call(LVO(exec, 132), exec, 0, 0, 0, 0, 0); /* Forbid */
  s->oldFind = set_function(exec, gfx, 726, h_find);
  s->oldNext = set_function(exec, gfx, 732, h_next);
  s->oldSet = set_function(exec, gfx, 750, h_set);
  s->oldGet = set_function(exec, gfx, 756, h_get);
  s->oldVideo = set_function(exec, gfx, 708, h_video);
  s->oldNotAvail = set_function(exec, gfx, 798, h_notavail);
  call(LVO(exec, 138), exec, 0, 0, 0, 0, 0); /* Permit */

  B(s, 8) = 2;            /* NT_INTERRUPT */
  B(s, 9) = (UBYTE)-10;   /* ln_Pri */
  L(s, 10) = (ULONG)ourname;
  L(s, 14) = (ULONG)s;    /* is_Data */
  L(s, 18) = (ULONG)h_vblank;
  call(LVO(exec, 168), exec, 5, 0, 0, 0, (ULONG)s); /* AddIntServer(INTB_VERTB) */
  REG(AAA_SCREENMODES) = 0x41414131UL;              /* 'AAA1' */
  return (ULONG)s;
}
