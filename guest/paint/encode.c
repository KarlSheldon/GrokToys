/* From the composed screen, one longword for each pixel, to the memory format of the display. */
#include "paint.h"

px *scr;
int scr_w;
u32 dpal[256];
int has64;

static u32 *hold; /* HAM: the colour before every 32nd pixel of each row */
static int hold_n;

/* What the display shows already, so that only what differs is sent again. Without it (prev is 0) all is. */
static px *prev;
static u32 *seen; /* for each row: for which time prev is right */
static u32 time_;
static int page_rgb;

/* ---- chunky to planar ---- */

static void c2p32(const u8 *s, u8 *const *planes, int depth, int units) {
  u8 *p[8];
  int k, i;
  for (k = 0; k < depth; ++k) p[k] = planes[k];
  for (i = 0; i < units * 4; ++i, s += 8) { /* eight pixels: an 8x8 matrix of bits, turned over */
    u32 a = (u32)s[0] << 24 | (u32)s[1] << 16 | (u32)s[2] << 8 | s[3], b = (u32)s[4] << 24 | (u32)s[5] << 16 | (u32)s[6] << 8 | s[7], t;
    if (!(a | b)) {
      for (k = 0; k < depth; ++k) *p[k]++ = 0;
      continue;
    }
    t = (a ^ a >> 7) & 0x00AA00AA, a ^= t ^ t << 7;
    t = (b ^ b >> 7) & 0x00AA00AA, b ^= t ^ t << 7;
    t = (a ^ a >> 14) & 0x0000CCCC, a ^= t ^ t << 14;
    t = (b ^ b >> 14) & 0x0000CCCC, b ^= t ^ t << 14;
    t = (a & 0xF0F0F0F0) | (b >> 4 & 0x0F0F0F0F);
    b = (a << 4 & 0xF0F0F0F0) | (b & 0x0F0F0F0F);
    /* now t has the planes 7, 6, 5, 4 and b has 3, 2, 1, 0 */
    switch (depth) {
      case 8: *p[7]++ = (u8)(t >> 24); /* fall through */
      case 7: *p[6]++ = (u8)(t >> 16); /* fall through */
      case 6: *p[5]++ = (u8)(t >> 8); /* fall through */
      case 5: *p[4]++ = (u8)t; /* fall through */
      case 4: *p[3]++ = (u8)(b >> 24); /* fall through */
      case 3: *p[2]++ = (u8)(b >> 16); /* fall through */
      case 2: *p[1]++ = (u8)(b >> 8); /* fall through */
      default: *p[0]++ = (u8)b;
    }
  }
}

void c2p(const u8 *from, u8 *const *planes, int depth, int units) {
  if (has64 && depth > 4) c2p64(from, planes, depth, units);
  else c2p32(from, planes, depth, units);
}

/* ---- HAM ---- */

static u8 level4[256], level8[256];                        /* for HAM6, the closest of the 16 levels, and what it gives */
static struct { u16 r[256], g[256], b[256]; } bits5;       /* the components as 1-5-5-5 */

static void ham_tables(void) {
  int i;
  for (i = 0; i < 256; ++i) {
    level4[i] = (u8)((i * 15 + 127) / 255);
    level8[i] = (u8)(level4[i] * 17);
    bits5.r[i] = (u16)(i >> 3 << 10);
    bits5.g[i] = (u16)(i >> 3 << 5);
    bits5.b[i] = (u16)(i >> 3);
  }
}

/* Every pixel sets the component that is off the most, or takes one of the base colours if that
 * comes closer. Written once for each kind of HAM: GOOD is the error at which nobody looks for
 * a base colour, SET(v, hold) the number for a component and what is then seen. */
#define HAM_LOOP(GOOD, SET, PUT)                                                                  \
  for (; from < end; ++from) {                                                                    \
    const int r = PR(from), g = PG(from), b = PB(from);                                           \
    int er, eg, eb, e;                                                                            \
    const u32 *p;                                                                                 \
    if (PF(from)) {                                                                               \
      p = &pal[b];                                                                                \
      PUT(b, 0);                                                                                  \
      hr = PR(p), hg = PG(p), hb = PB(p);                                                         \
      continue;                                                                                   \
    }                                                                                             \
    er = (sqr_ + 255)[r - hr], eg = (sqg_ + 255)[g - hg], eb = (sqb_ + 255)[b - hb];              \
    e = eg >= er ? (eg >= eb ? er + eb : er + eg) : er >= eb ? eg + eb : er + eg;                 \
    if (e > GOOD) {                                                                               \
      const u32 at = (u32)(bits5.r[r] | bits5.g[g] | bits5.b[b]);                                 \
      const int i = inv[at] ? inv[at] - 1 : inv_find(at);                                         \
      int t;                                                                                      \
      p = &pal[i];                                                                                \
      t = (sqg_ + 255)[g - PG(p)];                                                                \
      if (t < e && (t += (sqr_ + 255)[r - PR(p)]) < e && t + (sqb_ + 255)[b - PB(p)] < e) {       \
        PUT(i, 0);                                                                                \
        hr = PR(p), hg = PG(p), hb = PB(p);                                                       \
        continue;                                                                                 \
      }                                                                                           \
    }                                                                                             \
    if (eg >= er && eg >= eb) SET(g, hg, 3, PUT);                                                 \
    else if (er >= eb) SET(r, hr, 2, PUT);                                                        \
    else SET(b, hb, 1, PUT);                                                                      \
  }
#define PUT6(v, c) *val++ = (u8)((v) | (c) << 4)
#define PUT8(v, c) *val++ = (u8)((v) | (c) << 6)
#define PUT10(v, c) *val++ = (u8)(v), *ctl++ = (c)
#define SET6(v, hold, c, PUT) PUT(level4[v], c), hold = level8[v]
#define SET8(v, hold, c, PUT) PUT(v >> 2, c), hold = (v & 252) | (hold & 3) /* the lower two bits stay */
#define SET10(v, hold, c, PUT) PUT(v, c), hold = v

/* Gives the numbers for n pixels, and returns the colour at the end. The two control bits (0 for
 * a base colour, 1 blue, 2 red, 3 green) are above the number, for HAM10 in ctl. */
u32 ham_row(const px *from, u8 *val, u8 *ctl, int n, int kind, u32 h, const u32 *pal) {
  const px *const end = from + n;
  int hr = (int)(h >> 16 & 255), hg = (int)(h >> 8 & 255), hb = (int)(h & 255);
  if (!level4[255]) ham_tables();
  if (kind == K_HAM6) HAM_LOOP(150, SET6, PUT6)
  else if (kind == K_HAM8) HAM_LOOP(40, SET8, PUT8)
  else HAM_LOOP(24, SET10, PUT10)
  return (u32)(hr << 16 | hg << 8 | hb);
}

static void ham_span(int y, int x0, int x1) {
  const px *row = scr + y * scr_w;
  const int planes = D.kind == K_HAM6 ? 4 : D.kind == K_HAM8 ? 6 : 8, drop = 8 - planes;
  u32 *hp = hold + y * hold_n;
  int b = x0 >> 5, k, i;
  const int last = (D.w + 31) >> 5;
  static u32 val_[8], ctl_[8];
  u8 *const val = (u8 *)val_, *const ctl = (u8 *)ctl_;
  u8 *to[10];
  u32 h = b ? hp[b] : dpal[0];
  for (k = 0; k < planes + 2; ++k) to[k] = D.plane[k] + (u32)y * D.stride + b * 4;
  for (; b < last; ++b) {
    const int n = MIN(32, D.w - b * 32);
    const px *s = row + b * 32;
    const px c = *s;
    for (i = 1; i < n && s[i] == c; ++i) {}
    if (i == n && ((c & UI_PX) || c == h)) { /* one colour that needs no change on the way: most of most pictures */
      const u32 v = (c & UI_PX ? c & 255 : (c & 255) >> drop) | (c & UI_PX ? 0u : 1u << planes);
      for (k = 0; k < planes + 2; ++k) *(u32 *)(void *)to[k] = v >> k & 1 ? 0xFFFFFFFF : 0;
      if (c & UI_PX) h = dpal[c & 255];
    } else {
      for (i = n; i < 32; ++i) val[i] = ctl[i] = 0;
      h = ham_row(s, val, ctl, n, D.kind, h, dpal);
      if (planes < 8) c2p(val, to, planes + 2, 1);
      else {
        c2p(val, to, planes, 1);
        c2p(ctl, to + planes, 2, 1);
      }
    }
    for (k = 0; k < planes + 2; ++k) to[k] += 4;
    if (b + 1 < last) {
      const u32 was = hp[b + 1];
      hp[b + 1] = h;
      if ((b + 1) * 32 >= x1 && was == h) break; /* the rest of the row looks the same as before */
    }
  }
}

/* ---- the others ---- */

static const u8 bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static const u8 d4[4][4] = {{0, 4, 1, 5}, {6, 2, 7, 3}, {1, 5, 0, 4}, {7, 3, 6, 2}};
struct Dither { u16 r[256], g[256], b[256]; };
static struct Dither dith[16]; /* the components as 1-5-5-5, with each step of the dither */
static int dith_for = -1;

static void dither_tables(int want) { /* 0 for the 16-bit display, else how far apart the colours are */
  int k, i;
  if (want == dith_for) return;
  dith_for = want;
  for (k = 0; k < 16; ++k)
    for (i = 0; i < 256; ++i) {
      /* 32 levels of 255/31: the dither hides the steps, but leaves exact levels alone */
      const int v = want ? CLAMP(i + (k * 2 - 15) * want / 32, 0, 255) >> 3 : MIN((i * 31 + (k & 7) * 31 + 8) / 255, 31);
      dith[k].r[i] = (u16)(v << 10);
      dith[k].g[i] = (u16)(v << 5);
      dith[k].b[i] = (u16)v;
    }
}

/* Colour numbers of the display. A page in true colour is dithered to the colours there are. */
static void row_index(u8 *to, int y, int x0, int x1) {
  const px *s = scr + y * scr_w + x0;
  if (!P.rgb) {
    for (; x0 < x1; ++x0, ++s) *to++ = PB(s);
    return;
  }
  {
    const struct Dither *row[4];
    int i;
    dither_tables(ncol >= 128 ? 32 : ncol >= 32 ? 48 : ncol >= 8 ? 80 : 128);
    for (i = 0; i < 4; ++i) row[i] = &dith[bayer[y & 3][i]];
    for (; x0 < x1; ++x0, ++s) {
      const struct Dither *d = row[x0 & 3];
      if (PF(s)) *to++ = PB(s);
      else {
        const u32 at = (u32)(d->r[PR(s)] | d->g[PG(s)] | d->b[PB(s)]);
        *to++ = (u8)(inv[at] ? inv[at] - 1 : inv_find(at));
      }
    }
  }
}

static void pack_cells(int y, int x0, int x1) { /* y is the first of four rows */
  u8 *to = D.plane[0] + (u32)(y / 4) * D.stride + (x0 / 4) * 6;
  const px *row[4];
  const int true_page = P.rgb;
  int x, i, k;
  for (i = 0; i < 4; ++i) row[i] = scr + MIN(y + i, D.h - 1) * scr_w;
  for (x = x0; x < x1; x += 4, to += 6) {
    px cell[16], *c = cell;
    const px first = row[0][x];
    int two = -1, more = 0;
    for (i = 0; i < 4; ++i) {
      const px *p = row[i] + x; /* the rows are a multiple of 32 wide */
      c[0] = p[0], c[1] = p[1], c[2] = p[2], c[3] = p[3];
      c += 4;
    }
    for (i = 1; i < 16; ++i)
      if (cell[i] != first) {
        if (two < 0) two = i;
        else if (cell[i] != cell[two]) {
          more = 1;
          break;
        }
      }
    if (!more) { /* one or two colours: exactly as they are */
      const px v = two < 0 ? first : cell[two];
      u32 mask = 0;
      to[0] = (first & UI_PX) || !true_page ? (u8)first : (u8)nearest(first);
      to[1] = two < 0 ? to[0] : (v & UI_PX) || !true_page ? (u8)v : (u8)nearest(v);
      if (two >= 0)
        for (i = 15; i >= 0; --i) mask += mask + (cell[i] != first);
      to[2] = (u8)mask;
      to[3] = (u8)(mask >> 8);
      continue;
    }
    for (i = 0; i < 16; ++i)
      if (PF(&cell[i]) || !true_page) cell[i] = dpal[PB(&cell[i])];
    { /* divide them along the component that varies the most, then take the middle of each half */
      int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0}, axis = 0, sum[2][3] = {{0, 0, 0}, {0, 0, 0}}, n[2] = {0, 0}, mid;
      const u8 *v;
      u32 mask = 0;
      for (i = 0; i < 16; ++i) {
        const int r = PR(&cell[i]), g = PG(&cell[i]), b = PB(&cell[i]);
        if (b < lo[0]) lo[0] = b;
        if (b > hi[0]) hi[0] = b;
        if (g < lo[1]) lo[1] = g;
        if (g > hi[1]) hi[1] = g;
        if (r < lo[2]) lo[2] = r;
        if (r > hi[2]) hi[2] = r;
      }
      for (k = 1; k < 3; ++k)
        if (hi[k] - lo[k] > hi[axis] - lo[axis]) axis = k;
      mid = (lo[axis] + hi[axis]) >> 1;
      v = axis == 2 ? &PR(cell) : axis ? &PG(cell) : &PB(cell);
      for (i = 0; i < 16; ++i, v += 4) {
        int *t = sum[*v > mid];
        n[*v > mid]++;
        mask >>= 1;
        if (*v > mid) mask |= 0x8000;
        t[2] += PR(&cell[i]);
        t[1] += PG(&cell[i]);
        t[0] += PB(&cell[i]);
      }
      to[2] = (u8)mask;
      to[3] = (u8)(mask >> 8);
      for (k = 0; k < 2; ++k) /* nothing in the second: the numbers differ, but not the colours */
        to[k] = !n[k] ? to[0] : (u8)nearest((u32)((sum[k][2] / n[k]) << 16 | (sum[k][1] / n[k]) << 8 | sum[k][0] / n[k]));
    }
  }
}

static void span(int y, int x0, int x1) {
  static u8 line[MAXW + 64];
  const px *s = scr + y * scr_w;
  u8 *p;
  int k, x;
  if (x0 >= x1) return;
  switch (D.kind) {
    case K_HAM6:
    case K_HAM8:
    case K_HAM10: ham_span(y, x0, x1); return;
    case K_CHUNKY: row_index(D.plane[0] + (u32)y * D.stride + x0, y, x0, x1); return;
    case K_RGB16: {
      u16 *w = (u16 *)(void *)(D.plane[0] + (u32)y * D.stride) + x0;
      dither_tables(0);
      for (x = x0, s += x0; x < x1; ++x, ++s) {
        const px *c = s;
        const struct Dither *d = &dith[PF(s) ? 4 : d4[y & 3][x & 3]];
        if (PF(s) || !P.rgb) c = &dpal[PB(s)];
        *w++ = (u16)(d->r[PR(c)] | d->g[PG(c)] | d->b[PB(c)]);
      }
      return;
    }
    case K_RGB24: {
      u8 *r = D.plane[0] + (u32)y * D.stride + x0, *g = D.plane[1] + (u32)y * D.stride + x0, *b = D.plane[2] + (u32)y * D.stride + x0;
      for (x = x0, s += x0; x < x1; ++x, ++s) {
        const px *c = PF(s) || !P.rgb ? &dpal[PB(s)] : s;
        if (!(x & 3)) { /* areas of one colour */
          const px v = *s, *e = s;
          int n = (x1 - x) >> 2;
          u32 vr = PR(c), vg = PG(c), vb = PB(c);
          if (n && e[1] == v && e[2] == v && e[3] == v) {
            vr |= vr << 8, vg |= vg << 8, vb |= vb << 8;
            vr |= vr << 16, vg |= vg << 16, vb |= vb << 16;
            do {
              *(u32 *)(void *)r = vr, *(u32 *)(void *)g = vg, *(u32 *)(void *)b = vb;
              r += 4, g += 4, b += 4, e += 4;
            } while (--n && e[0] == v && e[1] == v && e[2] == v && e[3] == v);
            x += (int)(e - s) - 1;
            s = e - 1;
            continue;
          }
        }
        *r++ = PR(c);
        *g++ = PG(c);
        *b++ = PB(c);
      }
      return;
    }
    case K_PACK: pack_cells(y & ~3, x0 & ~3, x1); return;
    default: break;
  }
  {
    u8 *to[8];
    x0 &= ~31;
    x1 = MIN((x1 + 31) & ~31, D.w);
    row_index(line, y, x0, x1);
    for (x = x1 - x0; x & 31; ++x) line[x] = 0;
    for (k = 0; k < D.depth; ++k) {
      p = D.plane[k] + (u32)y * D.stride + (x0 >> 3);
      to[k] = p;
    }
    c2p(line, to, D.depth, x >> 5);
  }
}

#define NEVER 0xFFFFFFFFu /* not a pixel */
static int same32(const px *a, const px *b) {
  int i = 32;
  do
    if (*a++ != *b++) return 0;
  while (--i);
  return 1;
}
void enc_span(int y, int x0, int x1) {
  const int rows = D.kind == K_PACK ? 4 : 1;
  int x, k, from = -1;
  if (!prev) {
    span(y, x0, x1);
    return;
  }
  if (page_rgb != P.rgb) page_rgb = P.rgb, ++time_;
  if (rows == 4) y &= ~3;
  x0 = MAX(x0, 0) & ~31, x1 = MIN((x1 + 31) & ~31, scr_w);
  for (k = y; k < MIN(y + rows, D.h); ++k)
    if (seen[k] != time_) fill32(prev + k * scr_w, scr_w, NEVER), seen[k] = time_;
  for (x = x0; x <= x1; x += 32) {
    int same = 1;
    if (x < x1)
      for (k = y; k < MIN(y + rows, D.h) && same; ++k) same = same32(scr + k * scr_w + x, prev + k * scr_w + x);
    if (!same) {
      for (k = y; k < MIN(y + rows, D.h); ++k) copy_mem(prev + k * scr_w + x, scr + k * scr_w + x, 128);
      if (from < 0) from = x;
    } else if (from >= 0) {
      span(y, from, MIN(x, D.w));
      from = -1;
    }
  }
}
void enc_forget(void) { ++time_; } /* something else has drawn there, or the colours mean something else */
void enc_keep(void) { /* after enc_open, if only enc_span draws */
  if (prev || !scr) return;
  prev = mem_get((u32)(scr_w * D.h) * 4);
  seen = mem_get((u32)D.h * 4);
  if (!prev || !seen) mem_put(prev), mem_put(seen), prev = 0, seen = 0;
  ++time_, page_rgb = P.rgb;
}

int enc_open(void) {
  enc_close();
  scr_w = (D.w + 31) & ~31;
  scr = mem_get((u32)(scr_w * D.h) * 4);
  hold_n = (D.w + 63) >> 5;
  hold = D.kind == K_HAM6 || D.kind == K_HAM8 || D.kind == K_HAM10 ? mem_get((u32)(hold_n * D.h) * 4) : 0;
  return scr && (hold || (D.kind != K_HAM6 && D.kind != K_HAM8 && D.kind != K_HAM10));
}
void enc_swap(struct Enc *e) {
  const struct Enc t = *e;
  e->scr = scr, e->scr_w = scr_w, e->hold = hold, e->hold_n = hold_n, e->prev = prev, e->seen = seen;
  copy_mem(e->pal, dpal, 1024);
  scr = t.scr, scr_w = t.scr_w, hold = t.hold, hold_n = t.hold_n, prev = t.prev, seen = t.seen;
  copy_mem(dpal, t.pal, 1024);
}
void enc_close(void) {
  mem_put(scr);
  mem_put(hold);
  mem_put(prev);
  mem_put(seen);
  scr = prev = 0;
  hold = seen = 0;
}

void enc_palette(const u32 *rgb, int n) {
  int i, new_ = 0;
  for (i = 0; i < 256; ++i) {
    const u32 v = i < n ? rgb[i] & RGB_MASK : 0;
    if (dpal[i] != v) dpal[i] = v, new_ = 1;
  }
  if (new_ && (P.rgb || KIND_IS_RGB(D.kind) || D.kind == K_PACK)) enc_forget(); /* else it is only numbers that are there */
}
