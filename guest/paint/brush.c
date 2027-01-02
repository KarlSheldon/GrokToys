/* Brushes: the built-in ones, pieces of the picture, animated ones; perspective; text. */
#include "paint.h"

int brush_kind = B_ROUND, brush_size = 1;
struct Brush *custom, *spare_brush, *pattern;
struct Brush **cels;
int ncels, cel, cel_dir = 1, cel_duration, anim_brush;
static struct Brush *builtin;
int dab_slot, hovering, persp_on;

struct Brush *brush_new(int w, int h) { /* all clear */
  struct Brush *b;
  int i;
  if (w < 1 || h < 1 || w > MAXW || h > MAXH) return 0;
  b = mem_get(sizeof(*b));
  if (!b) return 0;
  b->p = mem_get((u32)(w * h) * 4);
  if (!b->p) {
    mem_put(b);
    return 0;
  }
  b->w = w;
  b->h = h;
  b->hx = w / 2;
  b->hy = h / 2;
  b->rgb = P.rgb;
  for (i = 0; i < 256; ++i) b->pal[i] = C.rgb[i];
  fill32(b->p, w * h, CLEAR);
  return b;
}
void brush_free(struct Brush *b) {
  if (!b) return;
  mem_put(b->p);
  mem_put(b);
}
static struct Brush *like(const struct Brush *b, int w, int h) {
  struct Brush *n = brush_new(w, h);
  int i;
  if (!n) return 0;
  for (i = 0; i < 256; ++i) n->pal[i] = b->pal[i];
  n->rgb = b->rgb;
  /* the handle stays at the same place of the brush, unless it is off the brush */
  n->hx = b->w > 1 ? b->hx * (w - 1) / (b->w - 1) : w / 2;
  n->hy = b->h > 1 ? b->hy * (h - 1) / (b->h - 1) : h / 2;
  return n;
}
struct Brush *brush_copy(const struct Brush *b) {
  struct Brush *n = like(b, b->w, b->h);
  if (!n) return 0;
  n->hx = b->hx;
  n->hy = b->hy;
  copy_mem(n->p, b->p, (u32)(b->w * b->h) * 4);
  return n;
}

px brush_px(const struct Brush *b, int x, int y) { return b->p[y * b->w + x]; }

static u32 solid(const struct Brush *b, px c) { return b->rgb ? c & RGB_MASK : P.rgb ? b->pal[c & 255] : C.rgb[c & 255]; }

void brush_convert(struct Brush *b) {
  int i, n;
  if (!b || b->rgb == P.rgb) return;
  n = b->w * b->h;
  for (i = 0; i < n; ++i) {
    const px c = b->p[i];
    if (c >> 24 == 255) continue;
    b->p[i] = (c & CLEAR) | (P.rgb ? b->pal[c & 255] & RGB_MASK : (px)nearest_exact(c & RGB_MASK));
  }
  b->rgb = P.rgb;
  for (i = 0; i < 256; ++i) b->pal[i] = C.rgb[i];
}
void brushes_convert(void) {
  int i;
  brush_convert(custom);
  brush_convert(spare_brush);
  brush_convert(pattern);
  for (i = 0; i < ncels; ++i) brush_convert(cels[i]);
}

void brush_builtin(int kind, int size) {
  int x, y, w, h;
  size = CLAMP(size, 1, 100);
  brush_kind = kind;
  brush_size = size;
  anim_brush = 0;
  w = h = kind == B_DOTS ? size + 4 : size;
  if (O.square && D.ax && D.ay) { /* make up for pixels that are not square */
    if (D.ax < D.ay) w = MAX(1, w * D.ay / D.ax);
    else if (D.ay < D.ax) h = MAX(1, h * D.ax / D.ay);
  }
  brush_free(builtin);
  builtin = brush_new(w, h);
  if (!builtin) return;
  for (y = 0; y < h; ++y)
    for (x = 0; x < w; ++x) {
      int in = 1;
      if (kind == B_ROUND) {
        const int dx = (2 * x + 1 - w) * h, dy = (2 * y + 1 - h) * w;
        in = (dx / 4) * (dx / 4) + (dy / 4) * (dy / 4) <= (w * h / 4) * (w * h / 4) + (w * h / 4);
      } else if (kind == B_DOTS) { /* a few dots, spread out */
        const int n = (x * 7 + y * 11 + x * y * 3) % 9;
        const int dx = 2 * x + 1 - w, dy = 2 * y + 1 - h;
        in = n == 1 && dx * dx + dy * dy <= w * h;
      }
      if (in) builtin->p[y * w + x] = 0;
    }
}

const struct Brush *brush_now(void) {
  if (brush_kind != B_CUSTOM) return builtin;
  if (anim_brush && ncels) return cels[CLAMP(cel, 0, ncels - 1)];
  return custom ? custom : builtin;
}

void brush_use(struct Brush *b) {
  if (!b) return;
  brush_convert(b);
  if (b != custom) brush_free(custom);
  custom = b;
  brush_kind = B_CUSTOM;
  anim_brush = 0;
  if (O.autogrid) {
    V.gx = b->w;
    V.gy = V.gz = b->h;
  }
}

/* ---- painting ---- */

#define SLOTS 32
static px *held[SLOTS]; /* what smear and blend carry with them */
static u8 holds[SLOTS];
static u32 held_size[SLOTS];
static int held_w[SLOTS], cycle_at;

void dab_begin(void) {
  int i;
  for (i = 0; i < SLOTS; ++i) holds[i] = 0;
  cycle_at = 0;
}

static void raw(u32 i, px c) {
  if (!O.stencil_on || !P.stencil[i]) P.work[i] = c;
}

static u32 around(int x, int y) { /* weighted average of a pixel and its neighbours */
  static const u8 weight[9] = {1, 2, 1, 2, 4, 2, 1, 2, 1};
  u32 rb = 0, g = 0;
  int i;
  for (i = 0; i < 9; ++i) {
    const int u = CLAMP(x + i % 3 - 1, 0, P.w - 1), v = CLAMP(y + i / 3 - 1, 0, P.h - 1);
    const u32 c = rgb_of(P.work[v * P.w + u]);
    rb += (c & 0xFF00FF) * weight[i];
    g += (c & 0x00FF00) * weight[i];
  }
  return ((rb + 0x080008) >> 4 & 0xFF00FF) | ((g + 0x0800) >> 4 & 0x00FF00);
}

static px range_next(px c, int by) { /* the colour so many steps further in the first range that has it */
  int r, i, k;
  for (r = -1; r < NRANGES; ++r) {
    const struct Range *g = &C.range[r < 0 ? cur_range : r];
    int at[BEADS], n = 0, found = -1;
    for (i = 0; i < BEADS; ++i) {
      if (g->bead[i] < 0) continue;
      if (found < 0 && (P.rgb ? C.rgb[g->bead[i] & 255] == (c & RGB_MASK) : g->bead[i] == (s16)c)) found = n;
      at[n++] = g->bead[i];
    }
    if (found < 0 || n < 2) continue;
    k = at[(found + by) % n];
    return P.rgb ? C.rgb[k & 255] : (px)k;
  }
  return c;
}

static void dab_region(const struct Brush *b, int x0, int y0) {
  const int slot = dab_slot % SLOTS;
  int x, y;
  px *h;
  if (O.mode == M_SMOOTH) {
    /* from a copy of the area, so that the order of the pixels does not matter */
    static px *out;
    static u32 size;
    const u32 n = (u32)(b->w * b->h);
    if (n > size) {
      mem_put(out);
      out = mem_get(n * 4);
      size = out ? n : 0;
    }
    if (!out) return;
    for (y = 0; y < b->h; ++y)
      for (x = 0; x < b->w; ++x)
        if (b->p[y * b->w + x] >> 24 != 255 && (u32)(x0 + x) < (u32)P.w && (u32)(y0 + y) < (u32)P.h)
          out[y * b->w + x] = to_page(around(x0 + x, y0 + y));
    for (y = 0; y < b->h; ++y)
      for (x = 0; x < b->w; ++x)
        if (b->p[y * b->w + x] >> 24 != 255 && (u32)(x0 + x) < (u32)P.w && (u32)(y0 + y) < (u32)P.h)
          raw((u32)((y0 + y) * P.w + x0 + x), out[y * b->w + x]);
    return;
  }
  if ((u32)(b->w * b->h) > held_size[slot]) {
    mem_put(held[slot]);
    held[slot] = mem_get((u32)(b->w * b->h) * 4);
    held_size[slot] = held[slot] ? (u32)(b->w * b->h) : 0;
    holds[slot] = 0;
  }
  h = held[slot];
  if (!h) return;
  if (held_w[slot] != b->w) holds[slot] = 0; /* the next cel of an animated brush can have another size */
  held_w[slot] = b->w;
  for (y = 0; y < b->h; ++y)
    for (x = 0; x < b->w; ++x, ++h) {
      const u32 i = (u32)((y0 + y) * P.w + x0 + x);
      if ((u32)(x0 + x) >= (u32)P.w || (u32)(y0 + y) >= (u32)P.h) {
        *h = CLEAR;
        continue;
      }
      if (b->p[y * b->w + x] >> 24 == 255) continue;
      if (holds[slot] && *h != CLEAR) {
        if (O.mode == M_SMEAR) {
          if (rnd() & 1) raw(i, *h);
        } else raw(i, to_page(mix(rgb_of(P.work[i]), rgb_of(*h), 128)));
      }
      *h = P.work[i];
    }
  holds[slot] = 1;
}

void dab(int x, int y) {
  const struct Brush *b = brush_now();
  const int x0 = x - (b ? b->hx : 0), y0 = y - (b ? b->hy : 0), own = brush_kind == B_CUSTOM && O.mode != M_COLOUR && !ink_right;
  int i, j, mode = O.mode;
  px c = ink;
  if (!b) return;
  if (persp_on) {
    struct Persp v = V;
    v.at.x = x;
    v.at.y = y;
    persp_draw(&v, b, 0, 0, 256);
    if (anim_brush && !hovering) cel_step();
    return;
  }
  if (!ink_right && (mode == M_SMEAR || mode == M_BLEND || mode == M_SMOOTH) && !hovering) {
    for (j = MAX(0, -y0); j < b->h && y0 + j < P.h; ++j)
      if (x0 < P.w && x0 + b->w > 0) touch(y0 + j, MAX(x0, 0), MIN(x0 + b->w, P.w));
    dab_region(b, x0, y0);
    return;
  }
  if (mode == M_CYCLE && !ink_right) c = range_next(ink, hovering ? 0 : cycle_at);
  for (j = MAX(0, -y0); j < b->h && y0 + j < P.h; ++j) {
    const px *s = b->p + j * b->w;
    const int a = MAX(0, -x0), e = MIN(b->w, P.w - x0);
    if (a >= e) break;
    if (brush_kind == B_ROUND || brush_kind == B_SQUARE) { /* one run for each row */
      int l = a, r = e;
      while (l < r && s[l]) ++l;
      while (r > l && s[r - 1]) --r;
      if (r > l) put_row(x0 + l, x0 + r, y0 + j, c);
      continue;
    }
    touch(y0 + j, x0 + a, x0 + e);
    for (i = a; i < e; ++i) {
      const px v = s[i];
      const int t = (int)(v >> 24);
      if (t == 255) {
        if (mode == M_REPLACE && own) put(x0 + i, y0 + j, bg, 256);
        continue;
      }
      if (!own || (mode == M_CYCLE && !O.multicycle)) put(x0 + i, y0 + j, c, 256 - t - (t >> 7));
      else if (mode == M_CYCLE) put(x0 + i, y0 + j, range_next(v & RGB_MASK, cycle_at), 256 - t - (t >> 7));
      else put(x0 + i, y0 + j, v & RGB_MASK, 256 - t - (t >> 7));
    }
  }
  if (hovering) return;
  ++cycle_at;
  if (anim_brush) cel_step();
}

void cel_step(void) {
  static int part;
  const int each = cel_duration > ncels && ncels ? cel_duration / ncels : 1;
  if (!ncels || ++part < each) return;
  part = 0;
  cel += cel_dir == 2 ? 1 : cel_dir == -2 ? -1 : cel_dir;
  if (cel_dir == 2 && cel >= ncels) cel = MAX(ncels - 2, 0), cel_dir = -2; /* back and forth */
  else if (cel_dir == -2 && cel < 0) cel = MIN(1, ncels - 1), cel_dir = 2;
  cel = (cel + ncels) % ncels;
}

/* ---- taking a piece of the page ---- */

struct Brush *brush_pick(const u8 *m, struct Rect r, int cut, int grid) {
  struct Brush *b;
  px clear = bg;
  int x, y;
  r.x0 = MAX(r.x0, 0);
  r.y0 = MAX(r.y0, 0);
  r.x1 = MIN(r.x1, P.w);
  r.y1 = MIN(r.y1, P.h);
  if (grid && O.exclbrush) --r.x1, --r.y1;
  if (r.x1 <= r.x0 || r.y1 <= r.y0) return 0;
  b = brush_new(r.x1 - r.x0, r.y1 - r.y0);
  if (!b) return 0;
  if (O.autotransp && !m) {
    const px *a = P.base + r.y0 * P.w, *z = P.base + (r.y1 - 1) * P.w;
    if (a[r.x0] == a[r.x1 - 1] && a[r.x0] == z[r.x0] && a[r.x0] == z[r.x1 - 1]) clear = a[r.x0];
  }
  for (y = r.y0; y < r.y1; ++y)
    for (x = r.x0; x < r.x1; ++x) {
      const u32 i = (u32)(y * P.w + x);
      if (m && !m[i]) continue;
      if (P.back && P.base[i] == P.back[i]) continue; /* nothing comes off a fixed background */
      if (O.stencil_on && P.stencil[i]) continue;
      if (P.base[i] != clear) b->p[(y - r.y0) * b->w + x - r.x0] = P.base[i];
      if (cut) P.work[i] = P.back ? P.back[i] : bg;
    }
  if (cut)
    for (y = r.y0; y < r.y1; ++y) touch(y, r.x0, r.x1);
  return b;
}

/* ---- changing brushes ---- */

/* Average of a part of the brush, in 1/256 pixels. */
static px average(const struct Brush *b, int x0, int y0, int x1, int y1) {
  u32 r = 0, g = 0, l = 0, in = 0, all = 0;
  int x, y;
  for (y = y0 >> 8; y <= (y1 - 1) >> 8; ++y)
    for (x = x0 >> 8; x <= (x1 - 1) >> 8; ++x) {
      const int w = (MIN(x1, (x + 1) * 256) - MAX(x0, x * 256)) >> 2, h = (MIN(y1, (y + 1) * 256) - MAX(y0, y * 256)) >> 2;
      u32 a = (u32)(w * h) >> 4, c;
      px v;
      all += a;
      if ((u32)x >= (u32)b->w || (u32)y >= (u32)b->h) continue;
      v = b->p[y * b->w + x];
      a = a * (255 - (v >> 24)) / 255;
      if (!a) continue;
      c = solid(b, v);
      in += a;
      r += (c >> 16) * a;
      g += (c >> 8 & 255) * a;
      l += (c & 255) * a;
    }
  if (!in || !all) return CLEAR;
  {
    const u32 c = (r / in) << 16 | (g / in) << 8 | l / in, t = 255 - in * 255 / all;
    if (t > 250) return CLEAR;
    return t << 24 | (b->rgb ? c : (px)nearest_exact(c));
  }
}

struct Brush *brush_scale(const struct Brush *b, int w, int h) {
  struct Brush *n = like(b, w, h);
  int x, y;
  if (!n) return 0;
  for (y = 0; y < h; ++y)
    for (x = 0; x < w; ++x) {
      if (O.aa && (w < b->w || h < b->h)) {
        const int x0 = (int)((long long)x * b->w * 256 / w), x1 = (int)((long long)(x + 1) * b->w * 256 / w);
        const int y0 = (int)((long long)y * b->h * 256 / h), y1 = (int)((long long)(y + 1) * b->h * 256 / h);
        /* large reductions: the middle of the area is enough */
        n->p[y * w + x] = x1 - x0 > 8 * 256 || y1 - y0 > 8 * 256
                              ? average(b, x0, y0, MIN(x1, x0 + 2048), MIN(y1, y0 + 2048)) : average(b, x0, y0, MAX(x1, x0 + 1), MAX(y1, y0 + 1));
      } else n->p[y * w + x] = b->p[y * b->h / h * b->w + x * b->w / w];
    }
  return n;
}

struct Brush *brush_rot90(const struct Brush *b) { /* clockwise */
  struct Brush *n = like(b, b->h, b->w);
  int x, y;
  if (!n) return 0;
  for (y = 0; y < b->h; ++y)
    for (x = 0; x < b->w; ++x) n->p[x * n->w + n->w - 1 - y] = b->p[y * b->w + x];
  n->hx = b->h - 1 - b->hy;
  n->hy = b->hx;
  return n;
}

struct Brush *brush_rotate(const struct Brush *b, int a) {
  const int c = cos1(a), s = sin1(a);
  const int w = ((ABS(c) * b->w + ABS(s) * b->h) >> 14) + 2, h = ((ABS(s) * b->w + ABS(c) * b->h) >> 14) + 2;
  struct Brush *n = like(b, w, h);
  int x, y;
  if (!n) return 0;
  n->hx = w / 2;
  n->hy = h / 2;
  for (y = 0; y < h; ++y)
    for (x = 0; x < w; ++x) { /* twice the distance from the middle, to have whole numbers */
      const int dx = 2 * x + 1 - w, dy = 2 * y + 1 - h;
      const int u = ((dx * c + dy * s) >> 7) + b->w * 128, v = ((dy * c - dx * s) >> 7) + b->h * 128; /* 1/256 */
      if (O.aa) n->p[y * w + x] = average(b, u - 128, v - 128, u + 128, v + 128);
      else if (u >= 0 && v >= 0 && u >> 8 < b->w && v >> 8 < b->h) n->p[y * w + x] = b->p[(v >> 8) * b->w + (u >> 8)];
    }
  return n;
}

struct Brush *brush_shear(const struct Brush *b, int dx) { /* the top row stays */
  struct Brush *n = like(b, b->w + ABS(dx), b->h);
  int x, y;
  if (!n) return 0;
  for (y = 0; y < b->h; ++y) {
    const int at = (dx < 0 ? -dx : 0) + (b->h > 1 ? dx * y / (b->h - 1) : 0);
    for (x = 0; x < b->w; ++x) n->p[y * n->w + at + x] = b->p[y * b->w + x];
  }
  return n;
}

struct Brush *brush_bend(const struct Brush *b, int amount, int centre, int vertical) {
  const int len = vertical ? b->w : b->h, far = MAX(MAX(centre, len - 1 - centre), 1);
  struct Brush *n = vertical ? like(b, b->w, b->h + ABS(amount)) : like(b, b->w + ABS(amount), b->h);
  int x, y;
  if (!n) return 0;
  for (y = 0; y < b->h; ++y)
    for (x = 0; x < b->w; ++x) {
      const int d = (vertical ? x : y) - centre;
      const int at = (amount < 0 ? -amount : 0) + amount - (int)((long long)amount * d * d / (far * far));
      n->p[vertical ? (y + at) * n->w + x : y * n->w + x + at] = b->p[y * b->w + x];
    }
  return n;
}

static int is_in(const struct Brush *b, int x, int y) {
  return (u32)x < (u32)b->w && (u32)y < (u32)b->h && b->p[y * b->w + x] >> 24 < 128;
}

struct Brush *brush_outline(const struct Brush *b, px c) {
  struct Brush *n = like(b, b->w + 2, b->h + 2);
  int x, y;
  if (!n) return 0;
  for (y = 0; y < n->h; ++y)
    for (x = 0; x < n->w; ++x) {
      const int u = x - 1, v = y - 1;
      if (is_in(b, u, v)) n->p[y * n->w + x] = b->p[v * b->w + u];
      else if (is_in(b, u - 1, v) || is_in(b, u + 1, v) || is_in(b, u, v - 1) || is_in(b, u, v + 1)) n->p[y * n->w + x] = c;
    }
  n->hx = b->hx + 1;
  n->hy = b->hy + 1;
  return n;
}

struct Brush *brush_trim(const struct Brush *b) {
  struct Brush *n;
  int x, y;
  if (b->w < 3 || b->h < 3) return 0;
  n = like(b, b->w - 2, b->h - 2);
  if (!n) return 0;
  for (y = 0; y < n->h; ++y)
    for (x = 0; x < n->w; ++x) {
      const int u = x + 1, v = y + 1;
      if (is_in(b, u, v) && is_in(b, u - 1, v) && is_in(b, u + 1, v) && is_in(b, u, v - 1) && is_in(b, u, v + 1))
        n->p[y * n->w + x] = b->p[v * b->w + u];
    }
  return n;
}

void brush_flip(struct Brush *b, int vertical) {
  int x, y;
  for (y = 0; y < (vertical ? b->h / 2 : b->h); ++y)
    for (x = 0; x < (vertical ? b->w : b->w / 2); ++x) {
      px *p = &b->p[y * b->w + x], *q = vertical ? &b->p[(b->h - 1 - y) * b->w + x] : &b->p[y * b->w + b->w - 1 - x];
      const px t = *p;
      *p = *q;
      *q = t;
    }
  if (vertical) b->hy = b->h - 1 - b->hy;
  else b->hx = b->w - 1 - b->hx;
}

/* Fills the holes: clear pixels that have no way to the edge of the brush. */
void brush_solid(struct Brush *b, px c) {
  int x, y, again = 1;
  const px reached = CLEAR | 1;
  for (y = 0; y < b->h; ++y)
    for (x = 0; x < b->w; ++x)
      if (b->p[y * b->w + x] >> 24 == 255) b->p[y * b->w + x] = !x || !y || x == b->w - 1 || y == b->h - 1 ? reached : CLEAR;
  while (again) {
    int pass;
    again = 0;
    for (pass = 0; pass < 2; ++pass)
      for (y = 1; y < b->h - 1; ++y)
        for (x = 1; x < b->w - 1; ++x) {
          px *p = pass ? &b->p[(b->h - 1 - y) * b->w + b->w - 1 - x] : &b->p[y * b->w + x];
          if (*p == CLEAR && (p[-1] == reached || p[1] == reached || p[-b->w] == reached || p[b->w] == reached)) *p = reached, again = 1;
        }
  }
  for (x = 0; x < b->w * b->h; ++x) b->p[x] = b->p[x] == reached ? CLEAR : b->p[x] == CLEAR ? c & RGB_MASK : b->p[x];
}

void brush_remap(struct Brush *b) { /* to the colours of the picture that are closest to its own */
  px to[256];
  int i;
  if (b->rgb) return;
  for (i = 0; i < 256; ++i) to[i] = (px)nearest_exact(b->pal[i]);
  for (i = 0; i < b->w * b->h; ++i)
    if (b->p[i] >> 24 != 255) b->p[i] = (b->p[i] & CLEAR) | to[b->p[i] & 255];
  for (i = 0; i < 256; ++i) b->pal[i] = C.rgb[i];
}

void brush_swap(struct Brush *b, px from, px to, int both) {
  int i;
  for (i = 0; i < b->w * b->h; ++i) {
    const px c = b->p[i] & RGB_MASK, t = b->p[i] & CLEAR;
    if (t == CLEAR) continue;
    if (c == from) b->p[i] = t | to;
    else if (both && c == to) b->p[i] = t | from;
  }
}

void brush_transparency(struct Brush *b, px c) {
  int i;
  for (i = 0; i < b->w * b->h; ++i)
    if (b->p[i] == c) b->p[i] = CLEAR;
    else if (b->p[i] == CLEAR) b->p[i] = bg;
}

void brush_handle(struct Brush *b, int corner) { /* 0 middle, then bottom right, bottom left, top left, top right */
  b->hx = corner == 0 ? b->w / 2 : corner == 1 || corner == 4 ? b->w - 1 : 0;
  b->hy = corner == 0 ? b->h / 2 : corner <= 2 ? b->h - 1 : 0;
}

int brush_each(struct Brush *(*f)(const struct Brush *, int, int), int a, int b) {
  int i, done = 0;
  if (anim_brush && ncels) {
    for (i = 0; i < ncels; ++i) {
      struct Brush *n = f(cels[i], a, b);
      if (!n) continue;
      brush_free(cels[i]);
      cels[i] = n;
      done = 1;
    }
  } else if (custom) {
    struct Brush *n = f(custom, a, b);
    if (n) {
      brush_use(n);
      done = 1;
    }
  }
  return done;
}

void cels_free(void) {
  while (ncels) brush_free(cels[--ncels]);
  mem_put(cels);
  cels = 0;
  anim_brush = cel = 0;
}

/* ---- from one brush to another: rows are matched by their share of the height, and the pixels of a
 * row by their share of its width ---- */

static int extent(const struct Brush *b, int y, int *l, int *r) {
  for (*l = 0; *l < b->w && !is_in(b, *l, y); ++*l) {}
  for (*r = b->w - 1; *r > *l && !is_in(b, *r, y); --*r) {}
  return *l < b->w;
}

int morph(int n) {
  const struct Brush *a = custom, *b = spare_brush;
  struct Brush **list;
  int i, y, x, l, r, w, h, t0 = 0, b0, t1 = 0, b1;
  if (!a || !b || n < 2) return 0;
  b0 = a->h - 1;
  b1 = b->h - 1;
  while (t0 < b0 && !extent(a, t0, &l, &r)) ++t0;
  while (b0 > t0 && !extent(a, b0, &l, &r)) --b0;
  while (t1 < b1 && !extent(b, t1, &l, &r)) ++t1;
  while (b1 > t1 && !extent(b, b1, &l, &r)) --b1;
  w = MAX(a->w, b->w);
  h = MAX(a->h, b->h);
  list = mem_get((u32)n * sizeof(*list));
  if (!list) return 0;
  for (i = 0; i < n; ++i) {
    const int k = i * 256 / (n - 1), top = (t0 * (256 - k) + t1 * k) / 256, bottom = (b0 * (256 - k) + b1 * k) / 256;
    struct Brush *c = like(a, w, h);
    if (!c) break;
    c->hx = (a->hx * (256 - k) + b->hx * k) / 256;
    c->hy = (a->hy * (256 - k) + b->hy * k) / 256;
    for (y = top; y <= bottom; ++y) {
      const int ya = t0 + (y - top) * (b0 - t0) / MAX(bottom - top, 1), yb = t1 + (y - top) * (b1 - t1) / MAX(bottom - top, 1);
      int la, ra, lb, rb, lo, hi;
      const int ia = extent(a, ya, &la, &ra), ib = extent(b, yb, &lb, &rb);
      if (!ia && !ib) continue;
      if (!ia) la = ra = (lb + rb) / 2;
      if (!ib) lb = rb = (la + ra) / 2;
      lo = (la * (256 - k) + lb * k + 128) / 256;
      hi = (ra * (256 - k) + rb * k + 128) / 256;
      for (x = lo; x <= hi && x < w; ++x) {
        const int xa = la + (x - lo) * (ra - la) / MAX(hi - lo, 1), xb = lb + (x - lo) * (rb - lb) / MAX(hi - lo, 1);
        const px pa = ia ? a->p[ya * a->w + xa] : CLEAR, pb = ib ? b->p[yb * b->w + xb] : CLEAR;
        const int ca = pa >> 24 != 255, cb = pb >> 24 != 255;
        u32 v;
        if ((ca ? 256 - k : 0) + (cb ? k : 0) < 128) continue;
        v = !cb ? solid(a, pa) : !ca ? solid(b, pb) : mix(solid(a, pa), solid(b, pb), k);
        c->p[y * w + x] = P.rgb ? v : ca && (k < 128 || !cb) && mix(v, v, 0) == solid(a, pa) ? pa & 255 : (px)nearest_exact(v);
      }
    }
    list[i] = c;
  }
  if (i < n) {
    while (i) brush_free(list[--i]);
    mem_put(list);
    return 0;
  }
  cels_free();
  cels = list;
  ncels = n;
  cel_duration = n;
  cel_dir = 1;
  anim_brush = 1;
  brush_kind = B_CUSTOM;
  return 1;
}

/* ---- perspective ---- */

struct Persp V = {{0, 0, 0, 0, 0, 0}, 160, 100, 512, 16, 16, 16, 900, 0, 2, {16384, 0, 0, 0, 16384, 0, 0, 0, 16384}};

void persp_mul(int *r, const int *a, const int *b) {
  int o[9], i;
  for (i = 0; i < 9; ++i)
    o[i] = (int)(((long long)a[i / 3 * 3] * b[i % 3] + (long long)a[i / 3 * 3 + 1] * b[i % 3 + 3] + (long long)a[i / 3 * 3 + 2] * b[i % 3 + 6] + 8192) >> 14);
  for (i = 0; i < 9; ++i) r[i] = o[i];
}

void persp_matrix(int *m, int ax, int ay, int az) { /* about the x axis first */
  const int x[9] = {16384, 0, 0, 0, cos1(ax), -sin1(ax), 0, sin1(ax), cos1(ax)};
  const int y[9] = {cos1(ay), 0, sin1(ay), 0, 16384, 0, -sin1(ay), 0, cos1(ay)};
  const int z[9] = {cos1(az), -sin1(az), 0, sin1(az), cos1(az), 0, 0, 0, 16384};
  persp_mul(m, y, x);
  persp_mul(m, z, m);
}

void persp_turn(int axis, int a) {
  int *v = axis == 0 ? &V.at.ax : axis == 1 ? &V.at.ay : &V.at.az, r[9];
  *v = ((*v + a) % 3600 + 3600) % 3600;
  if (V.by_brush) {
    persp_matrix(r, axis == 0 ? a : 0, axis == 1 ? a : 0, axis == 2 ? a : 0);
    persp_mul(V.m, V.m, r);
  } else persp_matrix(V.m, V.at.ax, V.at.ay, V.at.az);
}

void persp_reset(int all) {
  V.at.ax = V.at.ay = V.at.az = 0;
  persp_matrix(V.m, 0, 0, 0);
  V.fix = 2;
  if (!all) return;
  V.at.z = 0;
  V.dist = 512;
  V.by_brush = 0;
  V.step = 900;
}

int persp_corner(const struct Persp *v, int u, int w, int *x, int *y) {
  const int X = v->at.x - v->cx + ((v->m[0] * u + v->m[1] * w) >> 14), Y = v->at.y - v->cy + ((v->m[3] * u + v->m[4] * w) >> 14);
  const int Z = v->at.z + v->dist + ((v->m[6] * u + v->m[7] * w) >> 14);
  if (Z < 4) return 0;
  *x = v->cx + (int)((long long)X * v->dist / Z);
  *y = v->cy + (int)((long long)Y * v->dist / Z);
  return 1;
}

/* The whole number below, without an instruction that a 68040 or 68060 has to emulate. */
static inline int whole(float v) {
  union { float f; s32 i; } c;
  c.f = v - 0.4995f + 12582912.0f; /* 1.5 * 2^23: the lowest bit of the fraction is worth 1 */
  return c.i - 0x4B400000;
}

/* Paints the brush, or with fill a plane of brushes side by side, as seen in space. With a mask only there. */
void persp_draw(const struct Persp *v, const struct Brush *b, int fill, const u8 *m, int cover) {
  const float d = (float)v->dist, one = 1.0f / 16384;
  const float a = d * (float)v->m[0] * one, bb = d * (float)v->m[1] * one, c = d * (float)(v->at.x - v->cx);
  const float e = d * (float)v->m[3] * one, f = d * (float)v->m[4] * one, g = d * (float)(v->at.y - v->cy);
  const float h = (float)v->m[6] * one, i = (float)v->m[7] * one, j = d + (float)v->at.z;
  /* the inverse, without its common factor */
  float n[9] = {f * j - g * i, c * i - bb * j, bb * g - c * f, g * h - e * j, a * j - c * h, c * e - a * g,
                e * i - f * h, bb * h - a * i, a * f - bb * e};
  const float det = a * n[0] + bb * n[3] + c * n[6];
  const int grid = O.aa == 2 ? 4 : O.aa ? 2 : 1;
  const int gw = fill ? MAX(v->gx, 1) : b->w, gh = fill ? MAX(v->gy, 1) : b->h;
  struct Rect r = {0, 0, P.w, P.h};
  int x, y, k, one_colour = 0;
  if (det == 0) return;
  if (b == builtin || O.mode == M_COLOUR || ink_right) one_colour = 1; /* only the shape of the brush counts */
  if (det < 0)
    for (k = 0; k < 9; ++k) n[k] = -n[k];
  if (m) r = mask_box;
  else if (!fill) {
    int lx = 32767, ly = 32767, hx = -32768, hy = -32768, ok = 1;
    for (k = 0; k < 4; ++k) {
      int px_, py_;
      if (!persp_corner(v, (k & 1 ? b->w : 0) - b->hx, (k & 2 ? b->h : 0) - b->hy, &px_, &py_)) {
        ok = 0;
        break;
      }
      lx = MIN(lx, px_);
      hx = MAX(hx, px_);
      ly = MIN(ly, py_);
      hy = MAX(hy, py_);
    }
    if (ok) {
      r.x0 = MAX(lx - 2, 0);
      r.y0 = MAX(ly - 2, 0);
      r.x1 = MIN(hx + 3, P.w);
      r.y1 = MIN(hy + 3, P.h);
    }
  }
  if (r.x0 >= r.x1) return;
  for (y = r.y0; y < r.y1; ++y) {
    touch(y, r.x0, r.x1);
    for (x = r.x0; x < r.x1; ++x) {
      u32 sr = 0, sg = 0, sb = 0, sum = 0;
      px last = CLEAR;
      const int weight = m ? m[y * P.w + x] + (m[y * P.w + x] >> 7) : 256;
      if (!weight) continue;
      for (k = 0; k < grid * grid; ++k) {
        const float sx = (float)(x - v->cx) + ((float)(k % grid) + 0.5f) / (float)grid - 0.5f;
        const float sy = (float)(y - v->cy) + ((float)(k / grid) + 0.5f) / (float)grid - 0.5f;
        const float q = n[6] * sx + n[7] * sy + n[8];
        float u, w;
        int iu, iw;
        px s;
        u32 t;
        if (q <= 0) continue; /* behind the viewer */
        u = (n[0] * sx + n[1] * sy + n[2]) / q + (float)b->hx + 0.5f;
        w = (n[3] * sx + n[4] * sy + n[5]) / q + (float)b->hy + 0.5f;
        if (u < -2e6f || u > 2e6f || w < -2e6f || w > 2e6f) continue;
        iu = whole(u);
        iw = whole(w);
        if (fill) {
          iu %= gw;
          iw %= gh;
          if (iu < 0) iu += gw;
          if (iw < 0) iw += gh;
        }
        if ((u32)iu >= (u32)b->w || (u32)iw >= (u32)b->h) continue;
        s = b->p[iw * b->w + iu];
        t = 255 - (s >> 24);
        if (!t) continue;
        last = s;
        if (grid == 1) {
          sum = t;
          break;
        }
        {
          const u32 col = solid(b, s);
          sr += (col >> 16) * t;
          sg += (col >> 8 & 255) * t;
          sb += (col & 255) * t;
          sum += t;
        }
      }
      if (!sum) continue;
      if (one_colour) {
        const u32 part = sum / (u32)(grid * grid);
        put(x, y, ink, (int)(part + (part >> 7)) * weight / 256 * cover >> 8);
      } else if (grid == 1) put(x, y, last & RGB_MASK, (int)(sum + (sum >> 7)) * weight / 256 * cover >> 8);
      else {
        const u32 col = (sr / sum) << 16 | (sg / sum) << 8 | sb / sum, part = sum / (u32)(grid * grid);
        put(x, y, !P.rgb && part == 255 && col == solid(b, last) ? last & 255 : to_page(col), (int)(part + (part >> 7)) * weight / 256 * cover >> 8);
      }
    }
  }
}

/* ---- text ---- */

int text_bold, text_italic, text_under;

int text_char(int x, int y, int c) { /* y is the base line */
  struct Glyph g;
  const int h = font_height(), base = font_base(), depth = font_depth();
  int i, j, k, adv = 0;
  for (j = 0; j < h; ++j) {
    const int py = y - base + j, lean = text_italic ? (base - j) / 2 : 0;
    u8 row[256];
    int end = 0;
    for (i = 0; i < 256; ++i) row[i] = 0;
    for (k = 0; k < depth; ++k) {
      if (!font_glyph(c, k, &g)) return 0;
      adv = g.kern + g.adv + (text_bold ? 1 : 0);
      for (i = 0; i < g.w && i < 255; ++i) {
        const int at = g.bit + i;
        if (g.bits[(u32)j * g.mod + (u32)(at >> 3)] & 0x80 >> (at & 7)) {
          row[i] |= (u8)(1 << k);
          if (text_bold) row[i + 1] |= (u8)(1 << k);
        }
      }
      end = MIN(g.w + 1, 256);
    }
    if ((u32)py >= (u32)P.h) continue;
    {
      const int x0 = x + g.kern + lean;
      touch(py, CLAMP(MIN(x0, x), 0, P.w), CLAMP(MAX(x0 + end, x + adv), 0, P.w));
      for (i = 0; i < end; ++i)
        if (row[i]) put(x0 + i, py, depth > 1 ? (P.rgb ? C.rgb[row[i]] : row[i]) : ink, 256);
      if (text_under && (j == base + 1 || (base + 1 >= h && j == h - 1)))
        for (i = 0; i < adv; ++i) put(x + i, py, ink, 256);
    }
  }
  return adv;
}
