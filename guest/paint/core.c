/* The page, colours, undo, and how one pixel is painted. */
#include "paint.h"

/* ---- small things ---- */

#ifndef __m68k__ /* there it is in start.S */
void fill32(px *p, int n, px v) {
  for (; n >= 8; n -= 8, p += 8) p[0] = p[1] = p[2] = p[3] = p[4] = p[5] = p[6] = p[7] = v;
  while (n-- > 0) *p++ = v;
}
#endif

int isqrt(u32 v) {
  u32 r = 0, b = 1u << 30;
  while (b > v) b >>= 2;
  for (; b; b >>= 2) {
    if (v >= r + b) {
      v -= r + b;
      r = (r >> 1) + b;
    } else r >>= 1;
  }
  return (int)r;
}

static const u16 quarter[91] = { /* sine of 0..90 degrees, 1.0 = 16384 */
    0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563, 2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063,
    5334, 5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943, 8192, 8438, 8682, 8923, 9162, 9397, 9630, 9860,
    10087, 10311, 10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365, 12551, 12733, 12911, 13085,
    13255, 13421, 13583, 13741, 13894, 14044, 14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296,
    15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083, 16135, 16182, 16225, 16262, 16294, 16322,
    16344, 16362, 16374, 16382, 16384};

int sin1(int a) {
  int s = 1, i, f;
  a %= 3600;
  if (a < 0) a += 3600;
  if (a >= 1800) {
    a -= 1800;
    s = -1;
  }
  if (a > 900) a = 1800 - a;
  i = a / 10;
  f = a % 10;
  return s * (f ? quarter[i] + ((quarter[i + 1] - quarter[i]) * f + 5) / 10 : quarter[i]);
}
int cos1(int a) { return sin1(a + 900); }

int angle_of(int dx, int dy) { /* clockwise on the display, 0 to the right */
  int lo = 0, hi = 900, x = ABS(dx), y = ABS(dy), a;
  while (x > 30000 || y > 30000) {
    x >>= 1;
    y >>= 1;
  }
  if (!x && !y) return 0;
  while (lo < hi) {
    a = (lo + hi) / 2;
    if (sin1(a) * x < cos1(a) * y) lo = a + 1;
    else hi = a;
  }
  if (dx < 0) lo = 1800 - lo;
  return dy < 0 ? (3600 - lo) % 3600 : lo;
}

u32 rnd(void) {
  static u32 s = 0x2545F491;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

int str_len(const char *s) {
  int n = 0;
  while (s[n]) ++n;
  return n;
}
char *str_add(char *to, const char *s) {
  while (*s) *to++ = *s++;
  *to = 0;
  return to;
}
char *str_num(char *to, int v) {
  char b[12];
  int n = 0;
  u32 u = v < 0 ? 0u - (u32)v : (u32)v;
  if (v < 0) *to++ = '-';
  do b[n++] = (char)('0' + u % 10);
  while (u /= 10);
  while (n) *to++ = b[--n];
  *to = 0;
  return to;
}
char *str_hex(char *to, u32 v, int digits) {
  while (digits--) *to++ = "0123456789ABCDEF"[v >> (digits * 4) & 15];
  *to = 0;
  return to;
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int str_same(const char *a, const char *b) {
  while (*a && lower(*a) == lower(*b)) ++a, ++b;
  return !*a && !*b;
}
int str_val(const char *s) {
  int v = 0, neg = 0;
  while (*s == ' ') ++s;
  if (*s == '-') neg = 1, ++s;
  while (*s >= '0' && *s <= '9' && v < 1000000) v = v * 10 + *s++ - '0';
  return neg ? -v : v;
}

/* ---- colours ---- */

struct Colours C, default_colours, last_colours;
int ncol = 256;
px fg, bg;
int fgi = 1, bgi = 0, cur_range;
u32 colours_version;
__attribute__((aligned(4))) u16 inv[32768]; /* colour number + 1 for each 15-bit colour, as far as known */

int sqr_[511], sqg_[511], sqb_[511];

static int search(u32 rgb) {
  const int *const r = sqr_ + 255 + (rgb >> 16 & 255), *const g = sqg_ + 255 + (rgb >> 8 & 255), *const b = sqb_ + 255 + (rgb & 255);
  const u32 *p = C.rgb;
  int i, best = 0, least = 0x7FFFFFFF;
  for (i = 0; i < ncol; ++i, ++p) {
    int e = g[-PG(p)];
    if (e >= least || (e += r[-PR(p)]) >= least || (e += b[-PB(p)]) >= least) continue;
    least = e;
    best = i;
    if (!e) break;
  }
  return best;
}

int nearest_exact(u32 rgb) {
  static u32 last = CLEAR;
  static int found, of = -1;
  rgb &= RGB_MASK;
  if (rgb == last && of == ncol && found < ncol && C.rgb[found] == rgb) return found;
  last = rgb;
  of = ncol;
  return found = search(rgb);
}

int inv_find(u32 at) { /* the middle of these colours, with black and white where they should be */
  const u32 r = at >> 10 & 31, g = at >> 5 & 31, b = at & 31;
  const int i = search((r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2));
  inv[at] = (u16)(i + 1);
  return i;
}
int nearest(u32 rgb) {
  const u32 at = (rgb >> 9 & 0x7C00) | (rgb >> 6 & 0x3E0) | (rgb >> 3 & 31);
  return inv[at] ? inv[at] - 1 : inv_find(at);
}

void colours_changed(void) {
  int i;
  ++colours_version;
  enc_forget();
  if (!sqr_[0])
    for (i = -255; i < 256; ++i) {
      sqr_[i + 255] = i * i * 3;
      sqg_[i + 255] = i * i * 6;
      sqb_[i + 255] = i * i * 2;
    }
  for (i = 0; i < 256; ++i) C.rgb[i] &= RGB_MASK;
  if (D.kind == K_EHB)
    for (i = 0; i < 32; ++i) C.rgb[i + 32] = C.rgb[i] >> 1 & 0x7F7F7F; /* made by the chips */
  for (i = 0; i < 16384; ++i) ((u32 *)(void *)inv)[i] = 0;
  for (i = MIN(ncol, 256) - 1; i >= 0; --i) { /* they are the closest to themselves */
    const u32 c = C.rgb[i];
    inv[(c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31)] = (u16)(i + 1);
  }
  fgi &= 255;
  bgi &= 255;
}

px to_page(u32 rgb) { return P.rgb ? rgb & RGB_MASK : (px)nearest(rgb); }

u32 mix(u32 a, u32 b, int t) {
  const u32 rb = (a & 0xFF00FF) * (u32)(256 - t) + (b & 0xFF00FF) * (u32)t + 0x800080;
  const u32 g = (a & 0x00FF00) * (u32)(256 - t) + (b & 0x00FF00) * (u32)t + 0x008000;
  return (rb >> 8 & 0xFF00FF) | (g >> 8 & 0x00FF00);
}

void to_hsv(u32 rgb, int *h, int *s, int *v) {
  const int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
  const int hi = MAX(r, MAX(g, b)), lo = MIN(r, MIN(g, b)), d = hi - lo;
  *v = hi;
  *s = hi ? (d * 255 + hi / 2) / hi : 0;
  if (!d) *h = 0;
  else if (hi == r) *h = (g - b) * 256 / d + (g < b ? 1536 : 0);
  else if (hi == g) *h = (b - r) * 256 / d + 512;
  else *h = (r - g) * 256 / d + 1024;
  *h %= 1536;
}

u32 from_hsv(int h, int s, int v) {
  const int f = h & 255, p = v * (255 - s) / 255;
  const int q = v * (255 * 256 - s * f) / (255 * 256), t = v * (255 * 256 - s * (256 - f)) / (255 * 256);
  int r, g, b;
  switch (h >> 8 & 7) {
    case 0: r = v, g = t, b = p; break;
    case 1: r = q, g = v, b = p; break;
    case 2: r = p, g = v, b = t; break;
    case 3: r = p, g = q, b = v; break;
    case 4: r = t, g = p, b = v; break;
    default: r = v, g = p, b = q;
  }
  return (u32)(r << 16 | g << 8 | b);
}

void set_fg(int i) {
  fgi = i & 255;
  fg = P.rgb ? C.rgb[fgi] : (px)(fgi % ncol);
}
void set_bg(int i) {
  bgi = i & 255;
  bg = P.rgb ? C.rgb[bgi] : (px)(bgi % ncol);
}
void set_fg_px(px c) {
  if (P.rgb) fgi = nearest_exact(c);
  else fgi = (int)(c & 255);
  fg = c & RGB_MASK;
}
void set_bg_px(px c) {
  if (P.rgb) bgi = nearest_exact(c);
  else bgi = (int)(c & 255);
  bg = c & RGB_MASK;
}

static void range_set(struct Range *r, int first, int last) {
  int i;
  for (i = 0; i < BEADS; ++i) r->bead[i] = r->fade[i] = -1;
  r->rate = 20;
  r->active = 1;
  r->dither = 2;
  r->amount = 50;
  if (first < 0) return;
  for (i = 0; first + i <= last && i < BEADS; ++i) r->bead[i] = (s16)(first + i);
}

/* The first 16 serve the program itself too: black, greys, white and a blue. From 16 colours on,
 * the pointer's three colours (17-19) are bright enough to be seen. */
void make_default_colours(int n) {
  static const u32 few[32] = {
      0x000000, 0xFFFFFF, 0xA8A8A8, 0x3858A8, 0xD02020, 0xF08020, 0xF0D020, 0x30A030, 0x606060, 0x20C0D0, 0x2040D0,
      0x8030B0, 0xE060B0, 0x804820, 0xF0B890, 0xD8D8D8, 0x181818, 0xE02020, 0x000000, 0xFFE0C0, 0x303030, 0x484848,
      0x787878, 0x909090, 0x104010, 0x186818, 0x58C858, 0x90F090, 0x102060, 0x80A0F0, 0x602010, 0xB87040};
  struct Colours *c = &default_colours;
  int i, k;
  if (n == 2) {
    c->rgb[0] = 0;
    c->rgb[1] = 0xFFFFFF;
  } else if (n == 4) {
    c->rgb[0] = 0;
    c->rgb[1] = 0xFFFFFF;
    c->rgb[2] = 0xA8A8A8;
    c->rgb[3] = 0x3858A8;
  }
  for (i = n <= 4 ? n : 0; i < 32; ++i) c->rgb[i] = few[i];
  if (n == 64) {
    for (i = 0; i < 32; ++i) c->rgb[32 + i] = few[i] >> 1 & 0x7F7F7F;
  } else {
    for (i = 0; i < 32; ++i) c->rgb[32 + i] = (u32)(i * 255 / 31) * 0x010101; /* greys */
  }
  for (k = 0; k < 12; ++k) { /* twelve hues, sixteen shades each */
    for (i = 0; i < 16; ++i) {
      int v = i < 10 ? 40 + i * 24 : 255, s = i < 10 ? 235 : 235 - (i - 9) * 33;
      c->rgb[64 + k * 16 + i] = from_hsv(k * 128, MAX(s, 20), MIN(v, 255));
    }
  }
  for (i = 0; i < NRANGES; ++i) range_set(&c->range[i], -1, -1);
  if (n < 128) c->range[0].active = 0; /* the panels have these greys too: they would flicker */
  if (n >= 128) {
    range_set(&c->range[0], 32, 63);
    for (i = 1; i < NRANGES; ++i) {
      const int first = 32 + i * (n >= 256 ? 32 : 16) + (n >= 256 ? 0 : 16);
      if (first + 15 < n) range_set(&c->range[i], first, first + 15);
    }
  } else if (n >= 32) {
    static const u8 grey[] = {0, 16, 20, 21, 8, 22, 23, 2, 15, 1}, green[] = {24, 25, 7, 26, 27}, blue[] = {28, 10, 3, 29},
                    skin[] = {30, 13, 31, 14, 19}, rainbow[] = {4, 5, 6, 7, 9, 10, 11, 12};
    static const struct { const u8 *c; int n; } set[5] = {{grey, 10}, {green, 5}, {blue, 4}, {skin, 5}, {rainbow, 8}};
    for (k = 0; k < 5; ++k)
      for (i = 0; i < set[k].n; ++i) c->range[k].bead[i] = set[k].c[i];
  } else if (n == 16) {
    static const u8 grey[] = {0, 8, 2, 15, 1}, rainbow[] = {4, 5, 6, 7, 9, 10, 11, 12};
    for (i = 0; i < 5; ++i) c->range[0].bead[i] = grey[i];
    for (i = 0; i < 8; ++i) c->range[1].bead[i] = rainbow[i];
  } else if (n >= 4) {
    c->range[0].bead[0] = 0;
    c->range[0].bead[1] = 2;
    c->range[0].bead[2] = 1;
  }
}

/* ---- the page ---- */

struct Page P;
struct Dirty changed, fresh;
u8 *mask;
struct Options O;

void dirty_none(struct Dirty *d) { d->y0 = d->y1 = 0; }

void dirty_add(struct Dirty *d, int y, int x0, int x1) {
  if (d->y1 <= d->y0) {
    d->y0 = y;
    d->y1 = y + 1;
  } else {
    while (y < d->y0) {
      --d->y0;
      d->lo[d->y0] = MAXW;
      d->hi[d->y0] = 0;
    }
    while (y >= d->y1) {
      d->lo[d->y1] = MAXW;
      d->hi[d->y1] = 0;
      ++d->y1;
    }
    if (x0 > d->lo[y]) x0 = d->lo[y];
    if (x1 < d->hi[y]) x1 = d->hi[y];
  }
  d->lo[y] = (s16)x0;
  d->hi[y] = (s16)x1;
}

void touch(int y, int x0, int x1) {
  dirty_add(&changed, y, x0, x1);
  dirty_add(&fresh, y, x0, x1);
}
void touch_all(void) {
  int y;
  for (y = 0; y < P.h; ++y) touch(y, 0, P.w);
}

void page_free(void) {
  mem_put(P.work);
  mem_put(P.base);
  mem_put(P.stencil);
  mem_put(P.back);
  mem_put(mask);
  P.work = P.base = P.back = 0;
  P.stencil = mask = 0;
}

int page_new(int w, int h, int rgb) { /* keeps the old page when there is no memory */
  struct Page n;
  const u32 size = (u32)w * (u32)h;
  u8 *m;
  n.w = w;
  n.h = h;
  n.rgb = rgb;
  n.work = mem_get(size * 4);
  n.base = mem_get(size * 4);
  n.stencil = mem_get(size);
  n.back = 0;
  m = mem_get(size);
  if (!n.work || !n.base || !n.stencil || !m) {
    mem_put(n.work);
    mem_put(n.base);
    mem_put(n.stencil);
    mem_put(m);
    return 0;
  }
  page_free();
  P = n;
  mask = m;
  dirty_none(&changed);
  dirty_none(&fresh);
  undo_clear();
  return 1;
}

static void copy_rows(px *to, const px *from, const struct Dirty *d) {
  int y;
  for (y = d->y0; y < d->y1; ++y) {
    const int lo = d->lo[y], n = d->hi[y] - lo;
    if (n > 0) copy_mem(to + y * P.w + lo, from + y * P.w + lo, (u32)n * 4);
  }
}

void op_restore(void) {
  int y;
  copy_rows(P.work, P.base, &changed);
  for (y = changed.y0; y < changed.y1; ++y)
    if (changed.hi[y] > changed.lo[y]) dirty_add(&fresh, y, changed.lo[y], changed.hi[y]);
  dirty_none(&changed);
}

/* ---- undo: the rows of each step as they were, kept above 4 GB where possible ---- */

#define STEPS 200
struct Step { struct Store s; int y0, y1, frame, group; s16 *spans; u32 n; };
int op_group;
int op_new_group(void) {
  static int g;
  return ++g;
}
static struct Step steps[STEPS];
static int nsteps, at; /* steps[0..at-1] can be undone, the rest redone */
static u32 step_bytes;
static px *bounce; /* one batch of rows */
static u32 bounce_n;

static void step_free(struct Step *s) {
  step_bytes -= s->s.bytes;
  store_drop(&s->s);
  mem_put(s->spans);
  s->spans = 0;
}
void undo_clear(void) {
  while (nsteps) step_free(&steps[--nsteps]);
  at = 0;
}
u32 undo_bytes(void) { return step_bytes; }
int undo_steps(void) { return at; }

static void oldest_away(void) {
  int i;
  if (!nsteps) return;
  step_free(&steps[0]);
  for (i = 1; i < nsteps; ++i) steps[i - 1] = steps[i];
  --nsteps;
  if (at) --at;
}

static int bounce_for(u32 n) {
  if (n <= bounce_n) return 1;
  mem_put(bounce);
  bounce = mem_get(n * 4);
  bounce_n = bounce ? n : 0;
  return bounce != 0;
}

/* Exchanges the rows in the store with those of the page. The first time there is nothing to fetch. */
static void step_swap(const struct Step *s, int first) {
  int y;
  px *b = bounce;
  if (!first) store_take(&s->s, 0, bounce, s->n * 4);
  for (y = s->y0; y < s->y1; ++y) {
    const int lo = s->spans[(y - s->y0) * 2], hi = s->spans[(y - s->y0) * 2 + 1];
    px *p = P.base + y * P.w + lo;
    const int n = hi - lo;
    int i;
    if (n <= 0) continue;
    if (first) copy_mem(b, p, (u32)n * 4);
    else {
      for (i = 0; i < n; ++i) {
        const px t = p[i];
        p[i] = b[i];
        b[i] = t;
      }
      copy_mem(P.work + y * P.w + lo, p, (u32)n * 4);
      dirty_add(&fresh, y, lo, hi);
    }
    b += n;
  }
  store_put(&s->s, 0, bounce, s->n * 4);
}

void op_commit(void) {
  struct Step *s;
  u32 n = 0;
  int y;
  if (changed.y1 <= changed.y0) return;
  for (y = changed.y0; y < changed.y1; ++y) n += (u32)MAX(0, changed.hi[y] - changed.lo[y]);
  while (nsteps > at) step_free(&steps[--nsteps]);
  if (nsteps == STEPS) oldest_away();
  s = &steps[nsteps];
  s->y0 = changed.y0;
  s->y1 = changed.y1;
  s->n = n;
  s->frame = frame;
  s->group = op_group;
  s->spans = n && bounce_for(n) ? mem_get((u32)(s->y1 - s->y0) * 4) : 0;
  if (s->spans) {
    int ok = store_new(&s->s, n * 4);
    while (!ok && nsteps) {
      const struct Step keep = *s;
      oldest_away();
      s = &steps[nsteps];
      *s = keep;
      ok = store_new(&s->s, n * 4);
    }
    if (ok) {
      for (y = s->y0; y < s->y1; ++y) {
        s->spans[(y - s->y0) * 2] = changed.lo[y];
        s->spans[(y - s->y0) * 2 + 1] = changed.hi[y];
      }
      step_swap(s, 1);
      step_bytes += s->s.bytes;
      at = ++nsteps;
    } else {
      mem_put(s->spans);
      s->spans = 0;
    }
  }
  copy_rows(P.base, P.work, &changed);
  dirty_none(&changed);
}

static int step_go(const struct Step *s) {
  op_restore();
  if (s->frame != frame) frame_go(s->frame);
  if (!bounce_for(s->n)) return 0;
  step_swap(s, 0);
  return 1;
}
int undo(void) {
  int g, n = 0;
  do {
    if (!at || !step_go(&steps[at - 1])) break;
    g = steps[--at].group;
    ++n;
  } while (g && at && steps[at - 1].group == g);
  return n;
}
int redo(void) {
  int g, n = 0;
  do {
    if (at == nsteps || !step_go(&steps[at])) break;
    g = steps[at++].group;
    ++n;
  } while (g && at < nsteps && steps[at].group == g);
  return n;
}

/* ---- painting one pixel ---- */

px *spare_px;
u8 *texture;
int texture_w, texture_h, media_grain, media_wet;
int plain, ink_right;
px ink;

void ink_setup(int right) {
  ink_right = right;
  ink = right ? bg : fg;
  plain = !O.stencil_on && !O.process_on && !O.trans_on && !O.texture_on && !(right && P.back) &&
          (right || (O.mode != M_SHADE && O.mode != M_HBRITE && O.mode != M_RUB && O.mode != M_MIX));
}

static u32 process(u32 below, u32 c) {
  int h, s, v, h2, s2, v2;
  to_hsv(below, &h, &s, &v);
  to_hsv(c, &h2, &s2, &v2);
  if (O.process == PR_HUE) return s ? from_hsv(h2, s, v) : below;
  if (O.process == PR_VALUE) return from_hsv(h, s, v2);
  return from_hsv(h2, s2, v);
}

static px shade(px c, int up) { /* the next colour of the range */
  u32 rgb[BEADS];
  u8 idx[BEADS], fade[BEADS];
  static int known = -1, n;
  static u32 kept[BEADS], stamp;
  static u8 keptidx[BEADS];
  int i, best = -1;
  if (known != cur_range || stamp != colours_version) {
    n = range_steps(cur_range, rgb, idx, fade);
    for (i = 0; i < n; ++i) kept[i] = rgb[i], keptidx[i] = idx[i];
    known = cur_range;
    stamp = colours_version;
  }
  if (!P.rgb) {
    for (i = 0; i < n && best < 0; ++i)
      if (keptidx[i] == c) best = i;
    if (best < 0) return c;
    best = CLAMP(best + (up ? 1 : -1), 0, n - 1);
    return keptidx[best];
  }
  {
    u32 least = 3000; /* only colours that are close to the range */
    for (i = 0; i < n; ++i) {
      const int r = (int)(kept[i] >> 16) - (int)(c >> 16 & 255), g = (int)(kept[i] >> 8 & 255) - (int)(c >> 8 & 255),
                b = (int)(kept[i] & 255) - (int)(c & 255);
      const u32 e = (u32)(r * r + g * g + b * b);
      if (e < least) least = e, best = i;
    }
  }
  if (best < 0) return c;
  return kept[CLAMP(best + (up ? 1 : -1), 0, n - 1)];
}

void put(int x, int y, px c, int cover) {
  const u32 i = (u32)(y * P.w + x);
  px *to, below;
  u32 a, b;
  if ((u32)x >= (u32)P.w || (u32)y >= (u32)P.h || cover <= 0) return;
  to = P.work + i;
  if (plain && cover >= 256) {
    *to = c;
    return;
  }
  if (O.stencil_on && P.stencil[i]) return;
  below = P.base[i];
  if (ink_right && P.back) c = P.back[i]; /* painting with the right button uncovers the background */
  if (O.texture_on && texture) {
    const int t = texture[(y % texture_h) * texture_w + x % texture_w];
    /* dry media only reach the peaks of the paper, wet ones run into the valleys */
    cover = media_wet ? cover * (256 - media_grain * (255 - t) / 512) >> 8
                      : cover * CLAMP((t - media_grain) * 4, 0, 256) >> 8;
    if (cover <= 0) return;
  }
  if (!ink_right) {
    if (O.mode == M_SHADE) c = shade(below, 1);
    else if (O.mode == M_HBRITE) c = P.rgb ? below >> 1 & 0x7F7F7F : ncol == 64 ? below | 32 : to_page(rgb_of(below) >> 1 & 0x7F7F7F);
    else if (O.mode == M_RUB) {
      if (!spare_px) return;
      c = spare_px[i];
    } else if (O.mode == M_MIX) {
      *to = to_page(mix(rgb_of(*to), rgb_of(c), cover >> 2));
      return;
    }
  } else if (O.mode == M_SHADE) c = shade(below, 0);
  else if (O.mode == M_HBRITE) c = !P.rgb && ncol == 64 ? below & 31 : below;
  if (!O.process_on && !O.trans_on && cover >= 256) {
    *to = c;
    return;
  }
  a = rgb_of(below);
  b = rgb_of(c);
  if (O.process_on) b = process(a, b);
  if (O.trans_on) cover = cover * (100 - O.trans) / 100;
  *to = cover >= 256 && !O.process_on ? c : to_page(mix(a, b, MIN(cover, 256)));
}

void put_row(int x0, int x1, int y, px c) {
  if ((u32)y >= (u32)P.h) return;
  if (x0 < 0) x0 = 0;
  if (x1 > P.w) x1 = P.w;
  if (x0 >= x1) return;
  touch(y, x0, x1);
  if (plain) fill32(P.work + y * P.w + x0, x1 - x0, c);
  else for (; x0 < x1; ++x0) put(x0, y, c, 256);
}

/* ---- on the whole page ---- */

void page_flip(int vertical) {
  int x, y;
  for (y = 0; y < P.h; ++y) {
    const px *from = P.base + (vertical ? P.h - 1 - y : y) * P.w;
    px *to = P.work + y * P.w;
    if (vertical) copy_mem(to, from, (u32)P.w * 4);
    else for (x = 0; x < P.w; ++x) to[x] = from[P.w - 1 - x];
  }
  touch_all();
}

/* locked: one byte for each colour of the palette. On a page without a palette a pixel counts when
 * it is as close to a locked colour as the tolerance (0..48) allows. */
void stencil_make(const u8 *locked, int tolerance) {
  const u32 n = (u32)(P.w * P.h);
  const int far = tolerance * 255 / 48;
  u32 i, last = CLEAR;
  u8 was = 0;
  for (i = 0; i < n; ++i) {
    const px c = P.base[i];
    if (!P.rgb) {
      P.stencil[i] = locked[c & 255];
      continue;
    }
    if (c != last) {
      int k;
      last = c;
      was = 0;
      for (k = 0; k < 256 && !was; ++k) {
        if (!locked[k]) continue;
        was = ABS((int)(C.rgb[k] >> 16) - (int)(c >> 16 & 255)) <= far &&
              ABS((int)(C.rgb[k] >> 8 & 255) - (int)(c >> 8 & 255)) <= far && ABS((int)(C.rgb[k] & 255) - (int)(c & 255)) <= far;
      }
    }
    P.stencil[i] = was;
  }
}

/* ---- other formats ---- */

struct Box { int lo[3], hi[3]; u32 n; };

/* Median cut over the 32768 colours of 15 bits. */
void best_palette(int n, int first) {
  u32 *count = mem_get(32768 * 4), i;
  struct Box *b = mem_get(256 * sizeof(*b));
  const u32 size = (u32)(P.w * P.h);
  int boxes = 1, k, c, r, g, l;
  n = CLAMP(n - first, 1, 256);
  if (!count || !b || !P.rgb) goto out;
  for (i = 0; i < size; ++i) {
    const px v = P.base[i];
    ++count[(v >> 9 & 0x7C00) | (v >> 6 & 0x3E0) | (v >> 3 & 31)];
  }
  for (k = 0; k < 3; ++k) b[0].lo[k] = 0, b[0].hi[k] = 31;
  b[0].n = size;
  for (;;) {
    int widest = -1, axis = 0;
    u32 most = 0;
    for (k = 0; k < boxes; ++k) { /* shrink each box to what is in it, then take the one with the most to gain */
      struct Box *x = &b[k];
      int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
      if (x->n == 0) continue;
      if (x->lo[0] >= 0 && !(x->n & 0x80000000u)) {
        for (r = x->lo[0]; r <= x->hi[0]; ++r)
          for (g = x->lo[1]; g <= x->hi[1]; ++g)
            for (l = x->lo[2]; l <= x->hi[2]; ++l)
              if (count[r << 10 | g << 5 | l]) {
                lo[0] = MIN(lo[0], r), hi[0] = MAX(hi[0], r);
                lo[1] = MIN(lo[1], g), hi[1] = MAX(hi[1], g);
                lo[2] = MIN(lo[2], l), hi[2] = MAX(hi[2], l);
              }
        for (c = 0; c < 3; ++c) x->lo[c] = lo[c], x->hi[c] = hi[c];
        x->n |= 0x80000000u; /* shrunk */
      }
      for (c = 0; c < 3; ++c) {
        static const u8 weight[3] = {3, 4, 2};
        const u32 w = (u32)(x->hi[c] - x->lo[c]) * weight[c], gain = w * (u32)(isqrt(x->n & 0x7FFFFFFF) + 1);
        if (x->hi[c] > x->lo[c] && gain > most) most = gain, widest = k, axis = c;
      }
    }
    if (widest < 0 || boxes >= n) break;
    {
      struct Box *x = &b[widest], *y = &b[boxes];
      u32 along[32], half = (x->n & 0x7FFFFFFF) / 2, sum = 0;
      for (k = 0; k < 32; ++k) along[k] = 0;
      for (r = x->lo[0]; r <= x->hi[0]; ++r)
        for (g = x->lo[1]; g <= x->hi[1]; ++g)
          for (l = x->lo[2]; l <= x->hi[2]; ++l) along[axis == 0 ? r : axis == 1 ? g : l] += count[r << 10 | g << 5 | l];
      for (k = x->lo[axis]; k < x->hi[axis] - 1 && sum + along[k] < half; ++k) sum += along[k];
      sum += along[k];
      *y = *x;
      x->hi[axis] = k;
      y->lo[axis] = k + 1;
      y->n = (x->n & 0x7FFFFFFF) - sum;
      x->n = sum;
      ++boxes;
    }
  }
  for (k = 0; k < boxes; ++k) {
    u32 s[3] = {0, 0, 0}, m = 0;
    const struct Box *x = &b[k];
    for (r = x->lo[0]; r <= x->hi[0]; ++r)
      for (g = x->lo[1]; g <= x->hi[1]; ++g)
        for (l = x->lo[2]; l <= x->hi[2]; ++l) {
          const u32 v = (count[r << 10 | g << 5 | l] + 3) >> 2; /* so that the sums fit for the largest page */
          s[0] += v * (u32)r, s[1] += v * (u32)g, s[2] += v * (u32)l;
          m += v;
        }
    if (!m) m = 1;
    for (c = 0; c < 3; ++c) s[c] = (s[c] * 2 + m) / (2 * m) * 255 / 31;
    if (boxes <= n) C.rgb[first + k] = s[0] << 16 | s[1] << 8 | s[2];
  }
  colours_changed();
out:
  mem_put(count);
  mem_put(b);
}

void convert(px *to, const px *from, int w, int h, int from_rgb, int to_rgb, const u32 *pal) {
  static int err[2][MAXW + 2][3];
  int x, y, k;
  if (from_rgb && !to_rgb)
    for (x = 0; x < w + 2; ++x)
      for (k = 0; k < 3; ++k) err[0][x][k] = err[1][x][k] = 0;
  for (y = 0; y < h; ++y) {
    int(*now)[3] = err[y & 1], (*next)[3] = err[~y & 1], ahead[3] = {0, 0, 0};
    for (x = 0; x < w; ++x) {
      const px c = *from++;
      int want[3];
      px i;
      u32 got;
      if (from_rgb && to_rgb) *to++ = c & RGB_MASK;
      else if (!from_rgb && to_rgb) *to++ = pal[c & 255] & RGB_MASK;
      else if (!from_rgb) *to++ = pal[c & 255] == C.rgb[c & 255] && (int)(c & 255) < ncol ? c & 255 : (px)nearest_exact(pal[c & 255]);
      else { /* what is missing goes to the neighbours */
        for (k = 0; k < 3; ++k) want[k] = CLAMP((int)(c >> (k * 8) & 255) + (now[x + 1][k] + ahead[k]) / 16, 0, 255), now[x + 1][k] = 0;
        i = (px)nearest((u32)(want[2] << 16 | want[1] << 8 | want[0]));
        got = C.rgb[i];
        for (k = 0; k < 3; ++k) {
          const int e = want[k] - (int)(got >> (k * 8) & 255);
          ahead[k] = e * 7;
          next[x][k] += e * 3;
          next[x + 1][k] += e * 5;
          next[x + 2][k] += e;
        }
        *to++ = i;
      }
    }
  }
}

static px *fit(const px *from, int ow, int oh, int w, int h, int from_rgb, int to_rgb, const u32 *pal) { /* cut or widened */
  px *a = mem_get((u32)(ow * oh) * 4), *b = mem_get((u32)(w * h) * 4);
  int y;
  if (a && b) {
    convert(a, from, ow, oh, from_rgb, to_rgb, pal);
    fill32(b, w * h, bg);
    for (y = 0; y < MIN(h, oh); ++y) copy_mem(b + y * w, a + y * ow, (u32)MIN(w, ow) * 4);
  } else {
    mem_put(b);
    b = 0;
  }
  mem_put(a);
  return b;
}

/* The palette is the new one already; was_pal is how things looked before. */
static u32 was_pal[256];
int page_change(int w, int h, int rgb) {
  const int ow = P.w, oh = P.h, from_rgb = P.rgb, n = nframes, at_frame = frame;
  px *s = 0, *keep = 0;
  int i, ok;
  for (i = 0; i < 256; ++i) was_pal[i] = last_colours.rgb[i];
  op_restore();
  frame_keep();
  P.rgb = rgb; /* for the background colour */
  set_bg(bgi);
  P.rgb = from_rgb;
  if (spare_px) s = fit(spare_px, ow, oh, w, h, from_rgb, rgb, was_pal);
  if (n == 1) keep = fit(P.base, ow, oh, w, h, from_rgb, rgb, was_pal);
  else {
    px *t = mem_get((u32)(ow * oh) * 4);
    for (i = 0; i < n && t; ++i) {
      px *f;
      store_take(&frames[i].s, 0, t, (u32)(ow * oh) * 4);
      f = fit(t, ow, oh, w, h, from_rgb, rgb, was_pal);
      if (!f) break;
      if (w * h != ow * oh) {
        store_drop(&frames[i].s);
        if (!store_new(&frames[i].s, (u32)(w * h) * 4)) {
          mem_put(f);
          break;
        }
      }
      store_put(&frames[i].s, 0, f, (u32)(w * h) * 4);
      if (i == at_frame) keep = f;
      else mem_put(f);
    }
    mem_put(t);
    if (i < n) { /* out of memory on the way: the rest is lost */
      int k;
      for (k = i; k < n; ++k) store_drop(&frames[k].s);
      if (!i) return 0;
      nframes = i;
      if (frame >= i) {
        frame = 0;
        mem_put(keep);
        keep = mem_get((u32)(w * h) * 4);
        if (keep) store_take(&frames[0].s, 0, keep, (u32)(w * h) * 4);
      }
      if (nframes == 1) store_drop(&frames[0].s);
    }
  }
  ok = keep && (page_new(w, h, rgb));
  if (ok) {
    copy_mem(P.base, keep, (u32)(w * h) * 4);
    copy_mem(P.work, keep, (u32)(w * h) * 4);
    mem_put(spare_px);
    spare_px = s;
    s = 0;
    for (i = 0; i < h; ++i) dirty_add(&fresh, i, 0, w);
  }
  mem_put(s);
  mem_put(keep);
  set_fg(fgi);
  set_bg(bgi);
  brushes_convert();
  light_changed();
  return ok;
}
