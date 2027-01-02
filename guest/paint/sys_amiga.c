/* NyxPaint on the Amiga: everything that talks to AmigaOS and the chips.
 *
 * Planar formats of every chipset are ordinary Intuition screens. The formats that only
 * Monica knows (HAM10, chunky, 16 and 24 bits, PACKLUT) have such a screen too, of the same
 * size with one plane: it brings the input and keeps the other screens away. While it is in
 * front, a vertical blank server points Monica at our own bitmap.
 */
#include "paint.h"
#include "rexx.h"
#include "sound.h"

#define L(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define W(p, o) (*(u16 *)((u8 *)(p) + (o)))
#define SW(p, o) (*(s16 *)((u8 *)(p) + (o)))
#define B(p, o) (*((u8 *)(p) + (o)))

extern u32 lib_call(void *base, int offset, const u32 *regs);
extern void lib_call64(void *base, int offset, const u32 *regs, u32 *out);
extern void vblank_entry(void);
#define SysBase (*(void **)4)
#define CALL(base, off, ...) lib_call((base), (off), (const u32[8]){__VA_ARGS__}) /* d0-d3, a0-a3 */
#define U(p) ((u32)(p))

static void *gfx, *intuition, *dos, *diskfont, *keymap, *lib68060;
static u8 *task;

/* ---- memory ---- */

struct Head { struct Head *next, *prev; u32 size, pad; };
static struct Head all = {&all, &all, 0, 0};

void *mem_get(u32 n) {
  struct Head *h;
  const u32 size = (n + sizeof(*h) + 15) & ~15u;
  if (size < n) return 0;
  h = (struct Head *)CALL(SysBase, -198, size, 0x10004); /* AllocMem: fast, clear */
  if (!h && CALL(SysBase, -216, 0, 2) > size + 0x80000) h = (struct Head *)CALL(SysBase, -198, size, 0x10000); /* leave some chip */
  if (!h) return 0;
  h->size = size;
  h->next = all.next;
  h->prev = &all;
  all.next->prev = h;
  all.next = h;
  return h + 1;
}
void mem_put(void *p) {
  struct Head *h;
  if (!p) return;
  h = (struct Head *)p - 1;
  h->next->prev = h->prev;
  h->prev->next = h->next;
  CALL(SysBase, -210, h->size, 0, 0, 0, 0, U(h)); /* FreeMem */
}

static void copy64(u32 from_hi, u32 from, u32 to_hi, u32 to, u32 quads) {
  const u32 a[4] = {from_hi, from, to_hi, to};
  CALL(lib68060, -48, quads, 0, 0, 0, U(a)); /* Copy64Ext */
}

void copy_mem(void *to, const void *from, u32 n) {
  if (has64 && n >= 512) {
    copy64(0, U(from), 0, U(to), n >> 3);
    from = (const u8 *)from + (n & ~7u);
    to = (u8 *)to + (n & ~7u);
    n &= 7;
  }
  if (n >= 64) {
    CALL(SysBase, -624, n, 0, 0, 0, U(from), U(to)); /* CopyMem */
    return;
  }
  {
    u32 *t = to;
    const u32 *f = from;
    u8 *tb;
    const u8 *fb;
    for (; n >= 4; n -= 4) *t++ = *f++;
    for (tb = (u8 *)t, fb = (const u8 *)f; n; --n) *tb++ = *fb++;
  }
}

u32 mem_free(int what) {
  if (what == 2) {
    u32 v[2] = {0, 0};
    if (has64) lib_call64(lib68060, -66, (const u32[8]){0}, v); /* AvailMem64 */
    return v[0] << 22 | v[1] >> 10;
  }
  return CALL(SysBase, -216, 0, what ? 4 : 2) >> 10;
}

int store_new(struct Store *s, u32 n) {
  const u32 size = (n + 15) & ~15u;
  s->bytes = 0;
  if (!n) return 0;
  if (has64) {
    u32 v[2];
    lib_call64(lib68060, -54, (const u32[8]){0, size}, v); /* AllocMem64 */
    if (v[0] | v[1]) {
      s->hi = v[0], s->lo = v[1], s->bytes = n;
      return 1;
    }
  }
  s->hi = 0;
  s->lo = U(mem_get(size));
  if (s->lo) s->bytes = n;
  return s->lo != 0;
}
void store_drop(struct Store *s) {
  if (!s->bytes) return;
  if (s->hi) CALL(lib68060, -60, s->hi, s->lo, 0, (s->bytes + 15) & ~15u); /* FreeMem64 */
  else mem_put((void *)s->lo);
  s->bytes = 0;
}
void store_put(const struct Store *s, u32 at, const void *from, u32 n) {
  u32 hi = s->hi, lo = s->lo + at;
  if (!hi) {
    copy_mem((void *)lo, from, n);
    return;
  }
  if (lo < at) ++hi;
  if (n >> 3) copy64(0, U(from), hi, lo, n >> 3);
  if (n & 7) { /* the rest as a part of a quadword */
    u32 q[2], i;
    from = (const u8 *)from + (n & ~7u);
    lo += n & ~7u;
    if (lo < (n & ~7u)) ++hi;
    copy64(hi, lo, 0, U(q), 1);
    for (i = 0; i < (n & 7); ++i) ((u8 *)q)[i] = ((const u8 *)from)[i];
    copy64(0, U(q), hi, lo, 1);
  }
}
void store_take(const struct Store *s, u32 at, void *to, u32 n) {
  u32 hi = s->hi, lo = s->lo + at;
  if (!hi) {
    copy_mem(to, (const void *)lo, n);
    return;
  }
  if (lo < at) ++hi;
  if (n >> 3) copy64(hi, lo, 0, U(to), n >> 3);
  if (n & 7) {
    u32 q[2], i;
    to = (u8 *)to + (n & ~7u);
    lo += n & ~7u;
    if (lo < (n & ~7u)) ++hi;
    copy64(hi, lo, 0, U(q), 1);
    for (i = 0; i < (n & 7); ++i) ((u8 *)to)[i] = ((u8 *)q)[i];
  }
}

/* ---- the chips of AAA ---- */

#define REG(a) (*(volatile u32 *)(0x00DFF000 + (a)))
#define BPLPT(i) REG((i) < 6 ? 0x3E0 + (i) * 4 : 0x5D8 + ((i) - 6) * 4)
#define DIWSTRT REG(0x3C4)
#define DIWSTOP REG(0x3C8)
#define BPLSTRIDE REG(0x3CC)
#define BPLSCROLL REG(0x3D4)
#define BPLSIZE REG(0x3D8)
#define AAAFEATURES REG(0x484)
#define MONITORID REG(0x488)
#define BPLCON REG(0x504)
#define CLUT(i) REG(0xC00 + (i) * 4)
#define SPR(n, r) REG(0x600 + (n) * 16 + (r)) /* 0 pointer, 4 position, 8 size, C stride */
#define SPRCPT REG(0x680)
#define HIGH 0x80000000u
#define DMA(p) (U(p) >= HIGH ? U(p) - HIGH + 0x200000 : U(p) & 0xFFFFFF)

struct Disp D;
static u8 *screen, *window, *bitmap;
static int native;       /* the BPLCON value while Monica shows our own bitmap, else 0 */
static u32 plane_bytes;
static volatile u32 frames_seen;
static volatile int front, lut_new;
static u32 lut[256];
static u32 sig;          /* set at every frame */
static u8 server[22];
static u8 *ptr_chip;     /* images of the pointer for Intuition and for Monica, and her colours */
static volatile int ptr_now;
#define PTR_OS 80        /* bytes: 2 + 16 * 2 + 2 words, rounded */
#define PTR_NYX 1024     /* 32 x 32 */
static const s8 hot[NPOINTERS][2] = {{0, 0}, {7, 7}, {0, 15}, {1, 14}, {7, 7}, {0, 0}};
static int ptr_k;        /* size of a pixel of the pointer */

void vblank(void) {
  ++frames_seen;
  if (native) {
    const int is = L(intuition, 60) == U(screen); /* FirstScreen */
    int i;
    if (is) {
      for (i = 0; i < 10; ++i) BPLPT(i) = D.plane[i] ? DMA(D.plane[i]) : 0;
      BPLSTRIDE = D.stride;
      BPLSIZE = (u32)D.w << 16 | (u32)D.h;
      BPLSCROLL = 0;
      DIWSTRT = 0;
      DIWSTOP = (u32)D.h << 16 | (u32)D.w;
      if (lut_new || !front) {
        for (i = 0; i < 256; ++i) CLUT(i) = lut[i];
        lut_new = 0;
      }
      for (i = 1; i < 8; ++i) SPR(i, 8) = 0;
      if (ptr_now == PTR_NONE) SPR(0, 8) = 0;
      else {
        SPRCPT = DMA(ptr_chip + NPOINTERS * (PTR_OS + PTR_NYX));
        SPR(0, 0) = DMA(ptr_chip + NPOINTERS * PTR_OS + ptr_now * PTR_NYX);
        SPR(0, 4) = (u32)(u16)(SW(screen, 18) - hot[ptr_now][0] * ptr_k) << 16 | (u16)(SW(screen, 16) - hot[ptr_now][1] * ptr_k);
        SPR(0, 8) = 32u << 16 | 32;
        SPR(0, 12) = 32;
      }
      BPLCON = (u32)native;
    }
    front = is;
  }
  CALL(SysBase, -324, sig, 0, 0, 0, 0, U(task)); /* Signal */
}

/* ---- what there is to choose from ---- */

static int show_mode(u32 id, u8 *info, u8 *dims) {
  if (!CALL(gfx, -756, 56, 0x80000000, id, 0, 0, U(info))) return 0; /* GetDisplayInfoData */
  if (W(info, 16)) return 0;
  return CALL(gfx, -756, 88, 0x80001000, id, 0, 0, U(dims)) != 0;
}

static int add_mode(struct Mode *m, int n, int max, const char *name, const char *more, u32 id, int kind, int depth, const u8 *dims, const u8 *info) {
  if (n >= max) return n;
  str_add(str_add(m[n].name, name), more);
  m[n].id = id;
  m[n].kind = (u8)kind;
  m[n].depth = (u8)depth;
  m[n].w = (u16)(SW(dims, 30) - SW(dims, 26) + 1);
  m[n].h = (u16)(SW(dims, 32) - SW(dims, 28) + 1);
  m[n].ow = (u16)MAX((SW(dims, 62) - SW(dims, 58) + 1) & ~15, m[n].w); /* StdOScan */
  m[n].oh = (u16)MAX(SW(dims, 64) - SW(dims, 60) + 1, m[n].h);
  m[n].ax = (u16)MAX(W(info, 22), 1);
  m[n].ay = (u16)MAX(W(info, 24), 1);
  return n + 1;
}

int sys_modes(struct Mode *m, int max) {
  static const struct { u32 id; const char *name; } monitors[] = {{0x21000, "PAL "}, {0x11000, "NTSC "}, {0xA1000, "DblPAL "}, {0x91000, "DblNTSC "}, {0x31000, "Multiscan "}, {0x61000, "Euro72 "}, {0x81000, "Super72 "}};
  static const struct { u16 key; const char *name; } res[] = {{0, "Low Res"}, {4, "Low Res Laced"}, {0x8000, "High Res"}, {0x8004, "High Res Laced"}, {0x8020, "Super Hi Res"}, {0x8024, "Super Hi Res Laced"}};
  static const struct { int kind; const char *name; } formats[] = {{K_HAM10, " HAM10"}, {K_CHUNKY, " 8-bit Chunky"}, {K_RGB16, " 16-bit"}, {K_RGB24, " 24-bit"}, {K_PACK, " PACKLUT"}};
  static u32 info_[24], dims_[32];
  u8 *const info = (u8 *)info_, *const dims = (u8 *)dims_;
  int n = 0, i, r, f, pass;
  const int aaa = (MONITORID & 0xFFFF) == 0x0AAA && (AAAFEATURES & 7) == 7;
  for (pass = 0; pass < 2; ++pass) { /* PAL and NTSC, then AAA, then what is left */
    for (i = pass ? 2 : 0; i < (pass ? COUNT(monitors) : 2); ++i)
      for (r = 0; r < COUNT(res); ++r) {
        char name[44];
        const u32 id = monitors[i].id | res[r].key;
        int most;
        str_add(str_add(name, monitors[i].name), res[r].name);
        if (!show_mode(id, info, dims)) continue;
        n = add_mode(m, n, max, name, "", id, K_PLANAR, MIN(W(dims, 16), 8), dims, info);
        if (show_mode(id | 0x80, info, dims) && (L(info, 18) & 0x1000)) n = add_mode(m, n, max, name, " EHB", id | 0x80, K_EHB, 6, dims, info);
        if (!show_mode(id | 0x800, info, dims) || !(L(info, 18) & 8)) continue;
        most = W(dims, 16);
        if (most >= 6) n = add_mode(m, n, max, name, " HAM6", id | 0x800, K_HAM6, 6, dims, info);
        if (most >= 8) n = add_mode(m, n, max, name, " HAM8", id | 0x800, K_HAM8, 8, dims, info);
      }
    if (pass || !aaa) continue;
    {
      u32 id;
      for (id = CALL(gfx, -732, 0xFFFFFFFF); id != 0xFFFFFFFF; id = CALL(gfx, -732, id)) { /* NextDisplayInfo */
        char name[44];
        if ((id & 0xFFF00000) != 0x0AA00000 || !show_mode(id, info, dims)) continue;
        str_num(str_add(str_num(str_add(name, "Nyx "), SW(dims, 30) + 1), "x"), SW(dims, 32) + 1);
        n = add_mode(m, n, max, name, " Bitplanes", id, K_PLANAR, 8, dims, info);
        for (f = 0; f < COUNT(formats); ++f) n = add_mode(m, n, max, name, formats[f].name, id, formats[f].kind, formats[f].kind == K_HAM10 ? 10 : formats[f].kind == K_RGB16 ? 16 : formats[f].kind == K_RGB24 ? 24 : 8, dims, info);
      }
    }
  }
  return n;
}

/* ---- pointers ---- */

static const char *const shapes[NPOINTERS - 1][16] = {
    {"#o", "##o", "###o", "####o", "#####o", "######o", "#######o", "####ooo", "##o##o", "#o ##o", "o   ##o", "    ##o", "     oo", "", "", ""},
    {"       #", "       #", "       #", "       #", "       #", "       o", "", "#####o o#####", "", "       o", "       #", "       #", "       #", "       #", "       #", ""},
    {"            oo", "           o##o", "          o####o", "       oo####o", "        o###o", "       o#oo", "      o##o", "     o##o", "    o##o", "   o##o", "  o##o", " o##o", " o#o", "oo", "#", ""},
    {"      oo", "     o##o", "    o#oo#o", "   o#o##o#o", "  o#o####o#o", " o#########o#o", "o##########oo#o", "o##########o o#o", "o#o#######o  o#o", "o#oo#####o    o", "o#o o###o", "o#o  o#o", "o#o   o", "###", " #", ""},
    {" oooooooooooo", " o##########o", " oooooooooooo", "  o        o", "  o ###### o", "   o ## # o", "    o ## o", "     o# o", "     o# o", "    o  # o", "   o  #   o", "  o  ###   o", "  o ###### o", " oooooooooooo", " o##########o", " oooooooooooo"}};

static int pointers_make(void) {
  int i, x, y;
  u32 *pal;
  ptr_chip = (u8 *)CALL(SysBase, -198, NPOINTERS * (PTR_OS + PTR_NYX) + 1024 + 16, 0x10002); /* chip, clear */
  if (!ptr_chip) return 0;
  for (i = 0; i < NPOINTERS - 1; ++i) {
    u16 *w = (u16 *)(void *)(ptr_chip + i * PTR_OS) + 2;
    for (y = 0; y < 16; ++y)
      for (x = 0; x < 16 && shapes[i][y][x]; ++x) {
        if (shapes[i][y][x] == '#') w[y * 2] |= (u16)(0x8000 >> x);
        if (shapes[i][y][x] == 'o') w[y * 2 + 1] |= (u16)(0x8000 >> x);
      }
  }
  pal = (u32 *)(void *)(ptr_chip + NPOINTERS * (PTR_OS + PTR_NYX));
  pal[1] = 0xFFFFFF;
  pal[2] = 0x000000;
  return 1;
}
static void pointers_nyx(void) { /* in the size for this display */
  int i, x, y;
  ptr_k = D.w >= 1024 ? 2 : 1;
  for (i = 0; i < NPOINTERS - 1; ++i) {
    u8 *to = ptr_chip + NPOINTERS * PTR_OS + i * PTR_NYX;
    for (x = 0; x < PTR_NYX; ++x) to[x] = 0;
    for (y = 0; y < 16 * ptr_k; ++y)
      for (x = 0; x < 16 * ptr_k; ++x) {
        const char *s = shapes[i][y / ptr_k];
        const int at = x / ptr_k;
        if (at < str_len(s)) to[y * 32 + x] = s[at] == '#' ? 1 : s[at] == 'o' ? 2 : 0;
      }
  }
}

void sys_pointer(int which) {
  if (which == ptr_now && which != PTR_ARROW) return;
  ptr_now = which;
  if (!window) return;
  CALL(intuition, -270, which == PTR_NONE ? 1 : 16, 16, U(-hot[which][0]), U(-hot[which][1]), U(window), U(ptr_chip + which * PTR_OS)); /* SetPointer */
}

/* ---- the display ---- */

/* Display memory for the chipset's own modes. The chip memory above the first 2 MB is not behind the
   slow bus of the old chips, so it is taken first. FreeMem does for both. */
static u8 *chip_mem(u32 bytes) {
  const u8 *h;
  u32 p = 0;
  CALL(SysBase, -132); /* Forbid */
  for (h = (const u8 *)L(SysBase, 322); L(h, 0) && !p; h = (const u8 *)L(h, 0)) /* MemList */
    if ((W(h, 14) & 2) && L(h, 20) >= 0x200000) p = CALL(SysBase, -186, bytes, 0, 0, 0, U(h)); /* Allocate */
  CALL(SysBase, -138); /* Permit */
  if (!p) p = CALL(SysBase, -198, bytes, 2); /* AllocMem */
  if (p) fill32((px *)p, (int)(bytes / 4), 0);
  return (u8 *)p;
}

int sys_open(const struct Mode *m, int w, int h, int depth) {
  const int own = KIND_IS_NATIVE(m->kind), wide = (w + 63) & ~63;
  int i, planes;
  sys_close();
  D.w = w;
  D.h = h;
  D.kind = m->kind;
  D.depth = depth;
  D.ax = m->ax;
  D.ay = m->ay;
  bitmap = (u8 *)CALL(gfx, -918, (u32)wide, (u32)h, own ? 1 : (u32)depth, 3, 0); /* AllocBitMap: clear, displayable */
  if (!bitmap) return 0;
  {
    const u32 tags[] = {0x80000023, (u32)w, 0x80000024, (u32)h, 0x80000025, own ? 1 : (u32)depth, 0x80000026, 0, 0x80000027, 0, 0x8000002D, 0x0F, /* custom */
                        0x8000002E, U(bitmap), 0x80000032, m->id, 0x80000034, w > m->w || h > m->h ? 2 : 1, /* overscan */
                        0x80000036, 0, 0x80000038, 1, 0x80000039, 0, 0x8000003E, 0, 0}; /* no title, quiet, no scrolling, not to be dragged */
    screen = (u8 *)CALL(intuition, -612, 0, 0, 0, 0, 0, U(tags)); /* OpenScreenTagList */
  }
  if (!screen) return 0;
  {
    const u32 tags[] = {0x80000070, U(screen), 0x8000006A, 0x040418, /* buttons, moves, raw keys, active */
                        0x8000006B, 0x31B40, 0};                   /* backdrop, borderless, active, reports moves, right button, no refresh */
    window = (u8 *)CALL(intuition, -606, 0, 0, 0, 0, 0, U(tags));  /* OpenWindowTagList */
  }
  if (!window) return 0;
  if (!own) {
    D.stride = W(bitmap, 0);
    for (i = 0; i < depth; ++i) D.plane[i] = (u8 *)L(bitmap, 8 + i * 4);
  } else {
    static const u8 mode[NKINDS] = {[K_HAM10] = 1, [K_CHUNKY] = 2, [K_RGB16] = 3, [K_RGB24] = 4, [K_PACK] = 5};
    planes = m->kind == K_RGB24 ? 3 : m->kind == K_HAM10 ? 10 : 1;
    D.stride = (u32)(m->kind == K_CHUNKY || m->kind == K_RGB24 ? w : m->kind == K_RGB16 ? w * 2 : m->kind == K_PACK ? w / 4 * 6 : wide / 8);
    plane_bytes = (D.stride * (u32)h + 15) & ~15u;
    for (i = 0; i < planes; ++i)
      if (!(D.plane[i] = chip_mem(plane_bytes))) return 0;
    pointers_nyx();
    front = 0;
    native = 0x5800 | mode[m->kind] << 8 | (m->kind == K_HAM10 ? 10 : m->kind == K_CHUNKY ? 8 : 0); /* sprites, stride, CLUT */
  }
  i = ptr_now;
  ptr_now = -1;
  sys_pointer(MAX(i, 0));
  return 1;
}

void sys_close(void) {
  int i;
  sys_double(0);
  if (native) {
    native = 0;
    BPLCON = 0;
    sys_frame();
    sys_frame();
    for (i = 0; i < 10; ++i)
      if (D.plane[i]) CALL(SysBase, -210, plane_bytes, 0, 0, 0, 0, U(D.plane[i]));
  } else if (KIND_IS_NATIVE(D.kind) && plane_bytes) /* it has not come so far */
    for (i = 0; i < 10; ++i)
      if (D.plane[i]) CALL(SysBase, -210, plane_bytes, 0, 0, 0, 0, U(D.plane[i]));
  plane_bytes = 0;
  for (i = 0; i < 10; ++i) D.plane[i] = 0;
  if (window) {
    CALL(intuition, -60, 0, 0, 0, 0, U(window)); /* ClearPointer */
    CALL(intuition, -72, 0, 0, 0, 0, U(window));
  }
  window = 0;
  if (screen) CALL(intuition, -66, 0, 0, 0, 0, U(screen));
  screen = 0;
  if (bitmap) {
    CALL(gfx, -270);                             /* WaitTOF */
    CALL(gfx, -924, 0, 0, 0, 0, U(bitmap));      /* FreeBitMap */
  }
  bitmap = 0;
  D.w = D.h = 0;
  D.kind = K_PLANAR;
}

/* ---- a second buffer, for animations ---- */

static u8 *back[10], *back_map, *buffer[2];
static int buffer_now;

int sys_slow(void) { return U(D.plane[0]) < 0x200000; }
u8 **sys_back(void) { return back[0] ? back : 0; }

static void copy_planes(u8 *const *to, u8 *const *from) {
  int i;
  for (i = 0; i < 10 && from[i]; ++i) copy_mem(to[i], from[i], native ? plane_bytes : D.stride * (u32)D.h);
}

void sys_flip(void) { /* shows it, and waits until the other one is free */
  int i;
  if (!back[0]) return;
  if (!native)
    while (!CALL(intuition, -780, 0, 0, 0, 0, U(screen), U(buffer[!buffer_now]))) sys_frame(); /* ChangeScreenBuffer */
  CALL(SysBase, -120); /* Disable */
  for (i = 0; i < 10; ++i) {
    u8 *p = D.plane[i];
    D.plane[i] = back[i];
    back[i] = p;
  }
  CALL(SysBase, -126); /* Enable */
  buffer_now = !buffer_now;
  sys_frame();
}

int sys_double(int on) {
  int i;
  if (!screen) return 0;
  if (on) {
    if (back[0]) return 1;
    buffer_now = 0;
    if (native) {
      for (i = 0; i < 10 && D.plane[i]; ++i)
        if (!(back[i] = chip_mem(plane_bytes))) break;
      if (i == 10 || !D.plane[i]) return 1;
    } else {
      back_map = (u8 *)CALL(gfx, -918, (u32)((D.w + 63) & ~63), (u32)D.h, (u32)D.depth, 3, 0); /* AllocBitMap */
      if (back_map && W(back_map, 0) == D.stride) {
        buffer[0] = (u8 *)CALL(intuition, -768, 0, 0, 0, 0, U(screen), U(bitmap)); /* AllocScreenBuffer: the one it has. The screen has a bitmap of ours, so there is no flag for it */
        buffer[1] = (u8 *)CALL(intuition, -768, 0, 0, 0, 0, U(screen), U(back_map));
        if (buffer[0] && buffer[1]) {
          for (i = 0; i < D.depth; ++i) back[i] = (u8 *)L(back_map, 8 + i * 4);
          return 1;
        }
      }
    }
  } else if (back[0] && !native && buffer_now) { /* the screen gets its own one back */
    copy_planes(back, D.plane);
    sys_flip();
  }
  if (native) {
    sys_frame();
    for (i = 0; i < 10; ++i)
      if (back[i]) CALL(SysBase, -210, plane_bytes, 0, 0, 0, 0, U(back[i]));
  } else {
    for (i = 0; i < 2; ++i)
      if (buffer[i]) CALL(intuition, -774, 0, 0, 0, 0, U(screen), U(buffer[i])); /* FreeScreenBuffer */
    buffer[0] = buffer[1] = 0;
    sys_frame();
    if (back_map) CALL(gfx, -924, 0, 0, 0, 0, U(back_map));
    back_map = 0;
  }
  for (i = 0; i < 10; ++i) back[i] = 0;
  return 0;
}

void sys_palette(const u32 *rgb) {
  static u32 table[2 + 256 * 3];
  u32 i, n;
  if (!screen) return;
  if (native) {
    for (i = 0; i < 256; ++i) lut[i] = rgb[i] & RGB_MASK;
    lut_new = 1;
    return;
  }
  n = MIN((u32)W(L(screen, 48), 2), 256); /* the count of the ColorMap */
  if (D.kind == K_EHB) n = MIN(n, 32);
  table[0] = n << 16;
  for (i = 0; i < n; ++i) {
    table[1 + i * 3] = (rgb[i] >> 16 & 255) * 0x01010101u;
    table[2 + i * 3] = (rgb[i] >> 8 & 255) * 0x01010101u;
    table[3 + i * 3] = (rgb[i] & 255) * 0x01010101u;
  }
  table[1 + n * 3] = 0;
  CALL(gfx, -882, 0, 0, 0, 0, U(screen + 44), U(table)); /* LoadRGB32 */
  if (D.kind == K_PLANAR && D.depth <= 4) { /* the colours of the pointer are not in use otherwise */
    static const u32 own[3] = {0xFFFFFFFF, 0, 0x80808080};
    for (i = 0; i < 3; ++i) CALL(gfx, -852, 17 + i, own[i], own[i], own[i], U(screen + 44)); /* SetRGB32 */
  }
}

/* ---- events ---- */

static struct Ev kept;
static int have_kept, down_now;
static u32 last_tick;

static int translate(u8 *m, struct Ev *e) {
  const u32 class = L(m, 20), code = W(m, 24), qual = W(m, 26);
  e->type = EV_NONE;
  e->x = SW(m, 32);
  e->y = SW(m, 34);
  e->key = e->button = 0;
  e->qual = (int)(qual & 0x1FB);
  if (class == 0x10) e->type = EV_MOVE;
  else if (class == 8) {
    const int b = (code & 0x7F) == 0x69;
    if ((code & 0x7F) != 0x68 && !b) return 0;
    e->type = code & 0x80 ? EV_UP : EV_DOWN;
    e->button = b;
    if (code & 0x80) down_now &= ~(1 << b);
    else down_now |= 1 << b;
  } else if (class == 0x40000) e->type = EV_ACTIVE;
  else if (class == 0x400 && !(code & 0x80)) {
    static const u8 codes[] = {0x4C, 0x4D, 0x4E, 0x4F};
    int i;
    e->type = EV_KEY;
    if (code >= 0x50 && code <= 0x59) return e->key = KEY_F1 + (int)code - 0x50, 1;
    if (code == 0x5F) return e->key = KEY_HELP, 1;
    if (code == 0x7A || code == 0x7B) return e->key = KEY_WHEEL_UP + (int)code - 0x7A, 1; /* the wheel, as NewMouse drivers and the emulator report it */
    if (code == 0x45) return e->key = KEY_ESC, 1;
    if (code == 0x46) return e->key = KEY_DEL, 1;
    for (i = 0; i < 4; ++i)
      if (code == codes[i]) return e->key = KEY_UP + i, 1;
    {
      static u32 event_[6];
      u8 *const event = (u8 *)event_;
      u8 out[8];
      B(event, 4) = 1; /* IECLASS_RAWKEY */
      W(event, 6) = (u16)code;
      W(event, 8) = (u16)(qual & 0x103); /* what the letter is without Ctrl, Alt and Caps Lock */
      L(event, 10) = L(m, 28) ? L(L(m, 28), 0) : 0;
      if ((int)CALL(keymap, -42, 0, sizeof(out), 0, 0, U(event), U(out), 0) != 1) return e->type = EV_NONE, 0; /* MapRawKey */
      e->key = out[0];
      return 1;
    }
  }
  return e->type != EV_NONE;
}

static int get_event(struct Ev *e) {
  void *m;
  if (!window) return 0;
  while ((m = (void *)CALL(SysBase, -372, 0, 0, 0, 0, L(window, 86)))) { /* GetMsg */
    const int ok = translate(m, e);
    CALL(SysBase, -378, 0, 0, 0, 0, 0, U(m)); /* ReplyMsg */
    if (ok) return 1;
  }
  return 0;
}

static u8 *ports; /* the ARexx port */
static int port_waits(void);
int sys_event(struct Ev *e, int wait) {
  for (;;) {
    if (have_kept) {
      *e = kept;
      have_kept = 0;
      return 1;
    }
    if (get_event(e)) {
      if (e->type == EV_MOVE && !down_now) /* only the last place counts */
        while (get_event(&kept)) {
          if (kept.type != EV_MOVE) {
            have_kept = 1;
            break;
          }
          *e = kept;
        }
      return 1;
    }
    if (frames_seen - last_tick >= (down_now ? 1u : 5u)) {
      last_tick = frames_seen;
      e->type = EV_TICK;
      e->x = window ? SW(window, 14) : 0;
      e->y = window ? SW(window, 12) : 0;
      e->key = e->button = e->qual = 0;
      return 1;
    }
    if (wait == 2 && port_waits()) return e->type = EV_PORT, 1;
    if (!wait || !window) return 0;
    CALL(SysBase, -318, sig | 1u << B(L(window, 86), 15) | (wait == 2 && ports ? 1u << B(ports, 15) : 0)); /* Wait */
  }
}

u32 sys_ticks(void) { return frames_seen; }
void sys_clock(int *t) {
  u32 at[3] = {0, 0, 0}; /* days since 1978, minutes, 1/50 seconds */
  int d, m, y;
  static const u8 len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  CALL(dos, -192, 0, U(at)); /* DateStamp */
  t[0] = (int)(at[2] / 50), t[1] = (int)(at[1] % 60), t[2] = (int)(at[1] / 60);
  for (d = (int)at[0], y = 1978; d >= 365 + (y % 4 == 0); ++y) d -= 365 + (y % 4 == 0);
  for (m = 0; d >= len[m] + (m == 1 && y % 4 == 0); ++m) d -= len[m] + (m == 1 && y % 4 == 0);
  t[3] = d + 1, t[4] = m + 1, t[5] = y;
}
void sys_frame(void) {
  const u32 at = frames_seen;
  while (frames_seen == at) CALL(SysBase, -318, sig);
}
int sys_hz(void) { return MAX((int)B(SysBase, 530), 1); }

static u8 letters[256][8];
const u8 *sys_glyph(int c) { return letters[c & 255]; }

/* ---- sound: audio.device, each side with two voices, one for the high 8 bits and one with a 64th of the volume for 6 more ---- */

#define IOA 68
static struct { u8 *chip, *io[AUDIO_BLOCKS * 4], *ctl; void *port; void *dev; u8 busy[AUDIO_BLOCKS]; int next, running; } A;

static void audio_cmd(int what) {
  W(A.ctl, 28) = (u16)what, B(A.ctl, 30) = 1; /* quick */
  L(A.ctl, 24) = 15;
  CALL(A.dev, -30, 0, 0, 0, 0, 0, U(A.ctl)); /* BeginIO */
  if (!(B(A.ctl, 30) & 1)) CALL(SysBase, -474, 0, 0, 0, 0, 0, U(A.ctl)); /* WaitIO */
}
int audio_open(void) {
  static const u8 all[1] = {15};
  int i;
  A.port = (void *)CALL(SysBase, -666); /* CreateMsgPort */
  A.ctl = A.port ? (u8 *)CALL(SysBase, -654, IOA, 0, 0, 0, U(A.port)) : 0; /* CreateIORequest */
  A.chip = (u8 *)CALL(SysBase, -198, AUDIO_BLOCKS * AUDIO_BLOCK * 4, 0x10002); /* chip, clear */
  if (A.ctl && A.chip) {
    L(A.ctl, 34) = U(all), L(A.ctl, 38) = 1, B(A.ctl, 30) = 0x40; /* do not wait */
    if (!CALL(SysBase, -444, 0, 0, 0, 0, U("audio.device"), U(A.ctl))) A.dev = (void *)L(A.ctl, 20);
  }
  for (i = 0; i < AUDIO_BLOCKS * 4 && A.dev; ++i) {
    static const u8 voice[4] = {1, 8, 2, 4};
    u8 *const io = A.io[i] = (u8 *)CALL(SysBase, -654, IOA, 0, 0, 0, U(A.port));
    if (!io) {
      audio_close();
      return 0;
    }
    L(io, 20) = L(A.ctl, 20), L(io, 24) = voice[i & 3], W(io, 32) = W(A.ctl, 32);
    W(io, 28) = 3;
    L(io, 34) = U(A.chip) + (u32)i * AUDIO_BLOCK, L(io, 38) = AUDIO_BLOCK;
    W(io, 42) = (u16)((L(SysBase, 568) * 5 + SOUND_RATE / 2) / SOUND_RATE), W(io, 44) = i & 1 ? 1 : 64, W(io, 46) = 1;
  }
  if (!A.dev) audio_close();
  return A.dev != 0;
}
int audio_free(void) {
  int i, k, n = 0;
  for (i = 0; i < AUDIO_BLOCKS; ++i) {
    for (k = 0; k < 4 && A.busy[i]; ++k)
      if (!CALL(SysBase, -468, 0, 0, 0, 0, 0, U(A.io[i * 4 + k]))) break; /* CheckIO */
    if (A.busy[i] && k < 4) continue;
    for (k = 0; k < 4 && A.busy[i]; ++k) CALL(SysBase, -474, 0, 0, 0, 0, 0, U(A.io[i * 4 + k]));
    A.busy[i] = 0;
    ++n;
  }
  return n;
}
void audio_put(const s16 *p) {
  int i, k;
  const int at = A.next;
  s8 *const to = (s8 *)A.chip + at * 4 * AUDIO_BLOCK;
  if (A.busy[at]) return;
  for (i = 0; i < AUDIO_BLOCK; ++i) {
    const int l = *p++, r = *p++;
    to[i] = (s8)(l >> 8), to[i + AUDIO_BLOCK] = (s8)((l & 255) >> 2);
    to[i + AUDIO_BLOCK * 2] = (s8)(r >> 8), to[i + AUDIO_BLOCK * 3] = (s8)((r & 255) >> 2);
  }
  CALL(SysBase, -636); /* CacheClearU */
  if (!A.running) audio_cmd(6); /* stop: so that all four begin together */
  for (k = 0; k < 4; ++k) {
    u8 *const io = A.io[at * 4 + k];
    B(io, 30) = 0x10; /* with period and volume */
    CALL(A.dev, -30, 0, 0, 0, 0, 0, U(io));
  }
  if (!A.running) audio_cmd(7);
  A.running = 1;
  A.busy[at] = 1;
  A.next = (at + 1) % AUDIO_BLOCKS;
}
void audio_stop(void) {
  int i, k;
  if (!A.running) return;
  for (i = AUDIO_BLOCKS; i-- > 0;) /* the last ones first, so that none of them is heard */
    for (k = 0; k < 4 && A.busy[(A.next + i) % AUDIO_BLOCKS]; ++k) CALL(SysBase, -480, 0, 0, 0, 0, 0, U(A.io[(A.next + i) % AUDIO_BLOCKS * 4 + k])); /* AbortIO */
  for (i = 0; i < AUDIO_BLOCKS; ++i) {
    for (k = 0; k < 4 && A.busy[i]; ++k) CALL(SysBase, -474, 0, 0, 0, 0, 0, U(A.io[i * 4 + k]));
    A.busy[i] = 0;
  }
  A.next = A.running = 0;
}
void audio_close(void) {
  int i;
  if (A.dev) audio_stop(), CALL(SysBase, -450, 0, 0, 0, 0, 0, U(A.ctl)); /* CloseDevice */
  A.dev = 0;
  for (i = 0; i < AUDIO_BLOCKS * 4; ++i) {
    if (A.io[i]) CALL(SysBase, -660, 0, 0, 0, 0, U(A.io[i])); /* DeleteIORequest */
    A.io[i] = 0;
  }
  if (A.ctl) CALL(SysBase, -660, 0, 0, 0, 0, U(A.ctl));
  if (A.port) CALL(SysBase, -672, 0, 0, 0, 0, U(A.port)); /* DeleteMsgPort */
  if (A.chip) CALL(SysBase, -210, AUDIO_BLOCKS * AUDIO_BLOCK * 4, 0, 0, 0, 0, U(A.chip));
  A.ctl = A.chip = 0, A.port = 0;
}

static void *library(const char *name, int v);
/* ---- ARexx ----
 * One message port for all: commands that come to its public names (the others share the list of its messages by passing
 * them on), and the scripts that we have sent to REXX and that come back at their end. */

#define RM_ACTION 28
#define RM_RESULT1 32
#define RM_RESULT2 36
#define RM_ARGS 40
static u8 *alias[2];          /* more public ports: each gives a signal to the same task, and is looked through as well */
static int nalias, started;   /* scripts that are still running */
static void *rexxlib;
static u8 *command_msg, *ended_msg;
static char port_names[3][24];

static u8 *port_new(char *name, const char *base) {
  u8 *const p = (u8 *)CALL(SysBase, -666); /* CreateMsgPort */
  int i;
  if (!p) return 0;
  CALL(SysBase, -132); /* Forbid */
  for (i = 1; i < 100; ++i) {
    str_num(str_add(str_add(name, base), "."), i);
    if (!CALL(SysBase, -390, 0, 0, 0, 0, 0, U(name))) break; /* FindPort */
  }
  L(p, 10) = U(name), B(p, 9) = 0;
  CALL(SysBase, -354, 0, 0, 0, 0, 0, U(p)); /* AddPort */
  CALL(SysBase, -138);                      /* Permit */
  return p;
}
int port_open(const char *base) {
  if (!rexxlib) rexxlib = library("rexxsyslib.library", 0);
  if (!rexxlib) return 0;
  if (!ports) return (ports = port_new(port_names[0], base)) != 0;
  if (nalias < COUNT(alias) && (alias[nalias] = port_new(port_names[nalias + 1], base)) != 0) {
    u8 *const a = alias[nalias++];
    CALL(SysBase, -336, B(a, 15)); /* FreeSignal: it uses that of the first one */
    B(a, 15) = B(ports, 15);
  }
  return 1;
}
const char *port_name(void) { return port_names[0]; }
static int port_waits(void) {
  int i;
  if (!ports) return 0;
  if (L(ports, 20) != U(ports) + 24) return 1;
  for (i = 0; i < nalias && L(alias[i], 20) == U(alias[i]) + 24; ++i) {}
  return i < nalias;
}
static u8 *port_message(void) {
  u8 *m = (u8 *)CALL(SysBase, -372, 0, 0, 0, 0, U(ports)); /* GetMsg */
  int i;
  for (i = 0; i < nalias && !m; ++i) m = (u8 *)CALL(SysBase, -372, 0, 0, 0, 0, U(alias[i]));
  return m;
}
static void script_back(u8 *m) {
  CALL(rexxlib, -132, L(m, RM_ARGS), 0, 0, 0, L(m, RM_ARGS)); /* DeleteArgstring */
  CALL(rexxlib, -150, 0, 0, 0, 0, U(m));          /* DeleteRexxMsg */
  --started;
}
static void command_back(u8 *m, int rc, const char *result) {
  L(m, RM_RESULT1) = (u32)rc;
  L(m, RM_RESULT2) = rc || !(L(m, RM_ACTION) & 1u << 17) ? 0 : CALL(rexxlib, -126, (u32)str_len(result), 0, 0, 0, U(result)); /* CreateArgstring */
  CALL(SysBase, -378, 0, 0, 0, 0, 0, U(m)); /* ReplyMsg */
}
int port_get(char *line, int room) {
  int i;
  u8 *m;
  const char *s;
  if (!ports || command_msg || ended_msg || !(m = port_message())) return 0;
  if (B(m, 8) == 7) { /* NT_REPLYMSG: a script is over */
    ended_msg = m;
    return 0;
  }
  s = (const char *)L(m, RM_ARGS);
  for (i = 0; s && s[i] && i < room - 1; ++i) line[i] = s[i];
  line[i] = 0;
  command_msg = m;
  return 1;
}
void port_reply(int rc, const char *result) {
  if (command_msg) command_back(command_msg, rc, result);
  command_msg = 0;
}
int port_ended(int *rc, int *why) {
  if (!ended_msg) return 0;
  *rc = (int)L(ended_msg, RM_RESULT1), *why = *rc ? (int)L(ended_msg, RM_RESULT2) : 0;
  script_back(ended_msg);
  ended_msg = 0;
  return 1;
}
static int to_rexx(u8 *m) { /* 0: nobody is there */
  u32 p;
  CALL(SysBase, -132);
  p = CALL(SysBase, -390, 0, 0, 0, 0, 0, U("REXX"));
  if (p) CALL(SysBase, -366, 0, 0, 0, 0, p, U(m)); /* PutMsg */
  CALL(SysBase, -138);
  return p != 0;
}
const char *port_start(const char *script) {
  static const u32 end[1];
  u8 *m;
  int i;
  if (!ports) return "There is no ARexx port.";
  m = (u8 *)CALL(rexxlib, -144, U(port_names[0]), 0, 0, 0, U(ports), U("rexx")); /* CreateRexxMsg: its commands come to us */
  if (!m || !(L(m, RM_ARGS) = CALL(rexxlib, -126, (u32)str_len(script), 0, 0, 0, U(script)))) return no_memory;
  L(m, RM_ACTION) = 0x01000000; /* RXCOMM */
  if (!to_rexx(m)) { /* RexxMast is not running: start it */
    CALL(dos, -606, 0, U("Run <NIL: >NIL: SYS:System/RexxMast"), U(end)); /* SystemTagList */
    for (i = 0; i < 40; ++i) {
      if (to_rexx(m)) break;
      CALL(dos, -198, 0, 5); /* Delay */
    }
    if (i == 40) {
      ++started, script_back(m);
      return "ARexx is not running, and\nSYS:System/RexxMast cannot be started.";
    }
  }
  ++started;
  return 0;
}
static void port_gone(u8 *p) {
  CALL(SysBase, -360, 0, 0, 0, 0, 0, U(p)); /* RemPort */
  L(p, 10) = 0;
}
void port_close(void) {
  int i, k;
  u8 *m;
  if (!ports) return;
  port_reply(RC_FATAL, "");
  port_gone(ports);
  for (i = 0; i < nalias; ++i) port_gone(alias[i]);
  if (ended_msg) script_back(ended_msg), ended_msg = 0;
  for (k = 0; k < 100; ++k) { /* scripts end when their commands find nobody; not for ever, as they can do other things as well */
    while ((m = port_message()) != 0)
      if (B(m, 8) == 7) script_back(m);
      else command_back(m, RC_FATAL, "");
    if (started <= 0) break;
    CALL(dos, -198, 0, 2);
  }
  for (i = 0; i < nalias; ++i) {
    B(alias[i], 15) = 0xFF; /* the signal is not its own */
    CALL(SysBase, -672, 0, 0, 0, 0, U(alias[i]));
  }
  if (started <= 0) CALL(SysBase, -672, 0, 0, 0, 0, U(ports)); /* DeleteMsgPort */
  else B(ports, 14) = 2; /* PA_IGNORE: it stays for the script that is still running */
  ports = 0, nalias = started = 0;
}
void sys_front(int front) {
  if (screen) CALL(intuition, front ? -252 : -246, 0, 0, 0, 0, U(screen));
}

/* ---- files ---- */

int f_open(const char *name, int write) { return (int)CALL(dos, -30, 0, U(name), write ? 1006 : 1005); }
int f_read(int f, void *p, int n) { return (int)CALL(dos, -42, 0, (u32)f, U(p), (u32)n); }
int f_write(int f, const void *p, int n) { return (int)CALL(dos, -48, 0, (u32)f, U(p), (u32)n); }
int f_seek(int f, int at) { return (int)CALL(dos, -66, 0, (u32)f, (u32)at, (u32)-1) >= 0; }
int f_size(int f) {
  const int at = (int)CALL(dos, -66, 0, (u32)f, 0, 1); /* to the end; returns where it was */
  return (int)CALL(dos, -66, 0, (u32)f, (u32)at, (u32)-1);
}
void f_close(int f) { CALL(dos, -36, 0, (u32)f); }
int f_delete(const char *name) { return CALL(dos, -72, 0, U(name)) != 0; }
int f_rename(const char *from, const char *to) { return CALL(dos, -78, 0, U(from), U(to)) != 0; }

void f_here(char *path) {
  if (!CALL(dos, -402, 0, L(task, 152), U(path), 200)) *path = 0; /* NameFromLock(pr_CurrentDir) */
}

int f_list(const char *path, struct Dirent *e, int max) {
  static u32 fib[65];
  int n = 0;
  u32 lock;
  if (!*path) { /* volumes, then assigned names */
    static const u32 what[2] = {8, 16};
    int i, k;
    for (i = 0; i < 2; ++i) {
      u32 d = CALL(dos, -654, 0, what[i] | 1); /* LockDosList for reading */
      while (n < max && (d = CALL(dos, -690, 0, d, what[i]))) { /* NextDosEntry */
        const u8 *s = (const u8 *)(L(d, 40) << 2);
        for (k = 0; k < *s && k < 100; ++k) e[n].name[k] = (char)s[1 + k];
        e[n].name[k] = ':';
        e[n].name[k + 1] = 0;
        e[n].dir = 1;
        e[n++].size = 0;
      }
      CALL(dos, -660, 0, what[i] | 1);
    }
    return n;
  }
  lock = CALL(dos, -84, 0, U(path), (u32)-2);
  if (!lock) return -1;
  if (!CALL(dos, -102, 0, lock, U(fib)) || (int)fib[1] <= 0) n = -1;
  else
    while (n < max && CALL(dos, -108, 0, lock, U(fib))) { /* ExNext */
      str_add(e[n].name, (const char *)fib + 8);
      e[n].dir = (int)fib[1] > 0;
      e[n++].size = (int)fib[31];
    }
  CALL(dos, -90, 0, lock);
  return n;
}

/* ---- clipboard ---- */

static void clip_io(u8 *io, int command, void *p, u32 n) {
  W(io, 28) = (u16)command;
  L(io, 36) = n;
  L(io, 40) = U(p);
  CALL(SysBase, -456, 0, 0, 0, 0, 0, U(io)); /* DoIO */
}
static u8 *clip_open(u32 *port) {
  u8 *io;
  *port = CALL(SysBase, -666); /* CreateMsgPort */
  io = (u8 *)CALL(SysBase, -654, 52, 0, 0, 0, *port);
  if (io && !(s8)CALL(SysBase, -444, 0, 0, 0, 0, U("clipboard.device"), U(io))) return io;
  CALL(SysBase, -660, 0, 0, 0, 0, U(io));
  CALL(SysBase, -672, 0, 0, 0, 0, *port);
  return 0;
}
static void clip_close(u8 *io, u32 port) {
  CALL(SysBase, -450, 0, 0, 0, 0, 0, U(io));
  CALL(SysBase, -660, 0, 0, 0, 0, U(io));
  CALL(SysBase, -672, 0, 0, 0, 0, port);
}
void clip_write(const void *p, int n) {
  u32 port;
  u8 *io = clip_open(&port);
  if (!io) return;
  clip_io(io, 3, (void *)p, (u32)n);
  clip_io(io, 4, 0, 0); /* CMD_UPDATE */
  clip_close(io, port);
}
void *clip_read(int *n) {
  u32 port, head[3] = {0, 0, 0};
  u8 *io = clip_open(&port), *d = 0;
  *n = 0;
  if (!io) return 0;
  clip_io(io, 2, head, 12);
  if (!B(io, 31) && L(io, 32) == 12 && head[0] == 0x464F524D && head[1] < 0x40000000 && (d = mem_get(head[1] + 8))) {
    copy_mem(d, head, 12);
    clip_io(io, 2, d + 12, head[1] - 4);
    *n = 12 + (int)L(io, 32);
  }
  do clip_io(io, 2, 0, 0x7FFFFFF0); while (!B(io, 31) && L(io, 32)); /* read on to the end: that lets go of it */
  clip_close(io, port);
  return d;
}

/* ---- fonts ---- */

static u8 *font;
static const char *font_problem = "";

int font_list(struct FontInfo *f, int max) {
  u32 bytes = 8000, more;
  u8 *b;
  int n = 0, i, k, count;
  if (!diskfont) return 0;
  for (;;) {
    b = mem_get(bytes);
    if (!b) return 0;
    more = CALL(diskfont, -36, bytes, 3, 0, 0, U(b)); /* AvailFonts: memory and disk */
    if (!more) break;
    mem_put(b);
    bytes += more + 200;
  }
  count = W(b, 0);
  for (i = 0; i < count && n < max; ++i) {
    const u8 *a = b + 2 + i * 10;
    const char *name = (const char *)L(a, 2);
    if (str_len(name) > 38) continue;
    for (k = 0; k < n && !(f[k].size == W(a, 6) && str_same(f[k].name, name)); ++k) {}
    if (k < n) continue;
    str_add(f[n].name, name);
    f[n++].size = W(a, 6);
  }
  mem_put(b);
  return n;
}

static void font_close(void) {
  if (font) CALL(gfx, -78, 0, 0, 0, 0, 0, U(font)); /* CloseFont */
  font = 0;
}
int font_open(const char *name, int size) {
  static char now[44];
  static int now_size;
  u32 attr[2];
  u8 *f;
  if (font && now_size == size && str_same(now, name)) return 1;
  {
    static char full[52];
    const int n = MIN(str_len(name), 44);
    int i;
    for (i = 0; i < n; ++i) full[i] = name[i];
    full[n] = 0;
    if (n < 5 || !str_same(full + n - 5, ".font")) str_add(full + n, ".font");
    attr[0] = U(full);
  }
  attr[1] = (u32)size << 16;
  f = diskfont ? (u8 *)CALL(diskfont, -30, 0, 0, 0, 0, U(attr)) : (u8 *)CALL(gfx, -72, 0, 0, 0, 0, U(attr));
  if (!f) {
    font_problem = "This font cannot be opened.";
    return 0;
  }
  font_close();
  font = f;
  str_add(now, name);
  now_size = size;
  return 1;
}
int font_height(void) { return font ? W(font, 20) : 8; }
int font_base(void) { return font ? W(font, 26) : 6; }
int font_depth(void) { return font && (B(font, 22) & 0x40) ? MAX((int)B(font, 54), 1) : 1; }
int font_glyph(int c, int plane, struct Glyph *g) {
  const int lo = font ? B(font, 32) : 0, hi = font ? B(font, 33) : 0;
  const int i = c < lo || c > hi ? hi - lo + 1 : c - lo; /* the one for what is missing */
  const u8 *loc;
  if (!font) return 0;
  loc = (const u8 *)L(font, 40) + i * 4;
  g->bits = (const u8 *)(B(font, 22) & 0x40 ? L(font, 64 + plane * 4) : L(font, 34));
  g->mod = W(font, 38);
  g->bit = W(loc, 0);
  g->w = W(loc, 2);
  g->adv = L(font, 44) ? SW(L(font, 44), i * 2) : W(font, 24);
  g->kern = L(font, 48) ? SW(L(font, 48), i * 2) : 0;
  return g->bits != 0;
}
const char *font_error(void) { return font_problem; }

static void letters_make(void) { /* from the system's own font */
  const u32 attr[2] = {U("topaz.font"), 8u << 16 | 1};
  int c, y, x;
  font = (u8 *)CALL(gfx, -72, 0, 0, 0, 0, U(attr)); /* OpenFont */
  for (c = 0; c < 256 && font; ++c) {
    struct Glyph g;
    if (!font_glyph(c, 0, &g)) break;
    for (y = 0; y < 8; ++y)
      for (x = 0; x < MIN(g.w, 8); ++x) {
        const int bit = g.bit + x;
        if (g.bits[(u32)y * g.mod + (u32)(bit >> 3)] >> (7 - (bit & 7)) & 1) letters[c][y] |= (u8)(0x80 >> x);
      }
  }
  font_close();
}

/* ---- beginning and end ---- */

static void tell(const char *s) { /* from Workbench and the Shell, without a display of our own */
  const u32 easy[5] = {20, 0, U(program), U(s), U("OK")};
  CALL(intuition, -588, 0, 0, 0, 0, 0, U(easy), 0, 0); /* EasyRequestArgs */
}
static void *library(const char *name, int v) { return (void *)CALL(SysBase, -552, (u32)v, 0, 0, 0, 0, U(name)); }

#ifdef TEST
void test_main(const char *args);
#endif

char arg_files[16][256], arg_rest[256];
int narg_files;

void paint_main(u8 *wb) {
  u32 was_window;
  int bit = -1;
  task = (u8 *)CALL(SysBase, -294);
  intuition = library("intuition.library", 39);
  gfx = library("graphics.library", 39);
  dos = library("dos.library", 39);
  keymap = library("keymap.library", 37);
  diskfont = library("diskfont.library", 37);
  lib68060 = library("68060.library", 46);
  if (!intuition || !gfx || !dos || !keymap) {
    void *old = library("intuition.library", 36);
    if (old) {
      intuition = old;
      tell("Kickstart 3.0 or newer is needed.");
    }
    goto out;
  }
  if (!(W(SysBase, 296) & 0x0070) || !(W(SysBase, 296) & 2)) { /* AttnFlags */
    tell("A 68020 or better with an FPU is needed.");
    goto out;
  }
  if (lib68060) {
    static u32 probe[6]; /* without the 68060-64 the function copies nothing and returns 0 */
    probe[1] = U(&probe[4]);
    probe[3] = U(&probe[0]);
    has64 = CALL(lib68060, -48, 1, 0, 0, 0, U(probe)) != 0;
  }
  if (wb) { /* pictures with this program as their tool, or ones clicked with Shift held */
    int i;
    for (i = 1; i < (int)L(wb, 28) && narg_files < COUNT(arg_files); ++i) {
      const u32 arg = L(wb, 36) + (u32)i * 8;
      char *const file = arg_files[narg_files];
      if (CALL(dos, -402, 0, L(arg, 0), U(file), 140)) { /* NameFromLock */
        char *e = file + str_len(file);
        if (e > file && e[-1] != ':' && e[-1] != '/') e = str_add(e, "/");
        str_add(e, (const char *)L(arg, 4));
        ++narg_files;
      }
    }
  } else {
    const char *a = (const char *)CALL(dos, -534); /* GetArgStr */
    char stop = ' ';
    int n = 0;
    while (a && *a == ' ') ++a;
    if (a && *a == '"') stop = *a++;
    while (a && *a && *a != '\n' && *a != stop && n < 250) arg_files[0][n++] = *a++;
    narg_files = n > 0;
    if (a && *a == stop) ++a;
    for (n = 0; a && *a && *a != '\n' && n < 250;) arg_rest[n++] = *a++;
  }
  bit = (int)CALL(SysBase, -330, (u32)-1); /* AllocSignal */
  if (bit < 0 || !pointers_make()) {
    tell("There is not enough Chip memory.");
    goto out;
  }
  sig = 1u << bit;
  letters_make();
  B(server, 8) = 2;       /* NT_INTERRUPT */
  B(server, 9) = (u8)-20; /* after the one that shows the Nyx screens of the system */
  L(server, 10) = U(program);
  L(server, 18) = U(vblank_entry);
  was_window = L(task, 184);
  L(task, 184) = 0xFFFFFFFF; /* no requesters of DOS: they could not be seen on every display */
  CALL(SysBase, -168, 5, 0, 0, 0, 0, U(server)); /* AddIntServer(INTB_VERTB) */
#ifdef TEST
  test_main(arg_files[0]);
#else
  app_run(arg_files[0]);
#endif
  if (app_trouble) tell(app_trouble);
  CALL(SysBase, -174, 5, 0, 0, 0, 0, U(server)); /* RemIntServer */
  L(task, 184) = was_window;
out:
  font_close();
  if (bit >= 0) CALL(SysBase, -336, (u32)bit); /* FreeSignal */
  if (ptr_chip) CALL(SysBase, -210, NPOINTERS * (PTR_OS + PTR_NYX) + 1024 + 16, 0, 0, 0, 0, U(ptr_chip));
  while (all.next != &all) mem_put(all.next + 1);
  {
    void *const libs[] = {lib68060, diskfont, keymap, dos, gfx, intuition};
    int i;
    if (rexxlib) CALL(SysBase, -414, 0, 0, 0, 0, 0, U(rexxlib));
    for (i = 0; i < COUNT(libs); ++i)
      if (libs[i]) CALL(SysBase, -414, 0, 0, 0, 0, 0, U(libs[i])); /* CloseLibrary */
  }
}

/* The compiler calls these for structures. */
void *memcpy(void *to, const void *from, unsigned long n) {
  copy_mem(to, from, (u32)n);
  return to;
}
void *memset(void *to, int v, unsigned long n) {
  u8 *t = to;
  while (n--) *t++ = (u8)v;
  return to;
}
