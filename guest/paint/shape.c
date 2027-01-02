/* Lines, shapes, fills, gradients, airbrush, symmetry. */
#include "paint.h"

static int s64_div(int a, int b, int c) { return (int)((long long)a * b / c); }

/* ---- symmetry ---- */

static int copies(void) { /* how often everything is painted */
  if (O.sym == SYM_TILE) {
    const int w = MAX(O.sym_w, 4), h = MAX(O.sym_h, 4);
    return (P.w / w + 3) * (P.h / h + 3);
  }
  return O.sym == SYM_OFF ? 1 : O.sym == SYM_MIRROR ? O.sym_order * 2 : O.sym_order;
}

static void copy_at(int k, int x, int y, int *to_x, int *to_y) {
  *to_x = x;
  *to_y = y;
  if (O.sym == SYM_TILE) {
    const int w = MAX(O.sym_w, 4), h = MAX(O.sym_h, 4), nx = P.w / w + 3;
    /* the tile under the brush comes first; the others go around the page */
    int i = k % nx - 1, j = k / nx - 1;
    *to_x = x % w + i * w;
    *to_y = y % h + j * h;
  } else if (O.sym != SYM_OFF) {
    const int n = O.sym_order, flip = k >= n, a = (k % n) * 3600 / n;
    int dx = (x - O.sym_x) * (O.square ? D.ax : 1), dy = (y - O.sym_y) * (O.square ? D.ay : 1), rx, ry;
    if (flip) dx = -dx;
    rx = (dx * cos1(a) - dy * sin1(a) + 8192) >> 14;
    ry = (dx * sin1(a) + dy * cos1(a) + 8192) >> 14;
    if (O.square) {
      rx /= D.ax;
      ry /= D.ay;
    }
    *to_x = O.sym_x + rx;
    *to_y = O.sym_y + ry;
  }
}

void sym_each(int x, int y, void (*f)(int, int)) {
  const int n = copies();
  int k, tx, ty;
  for (k = 0; k < n; ++k) {
    copy_at(k, x, y, &tx, &ty);
    f(tx, ty);
  }
}

/* ---- along a path ---- */

static int counting, path_n, path_total, path_last_x, path_last_y;

static void splash(int x, int y) { /* old airbrush: the brush somewhere within the radius */
  int i, r = O.air_radius;
  for (i = 0; i < MAX(O.sprays, 1); ++i) {
    const int a = (int)(rnd() % 3600), d = isqrt(rnd() % (u32)(r * r + 1));
    dab(x + ((d * cos1(a)) >> 14), y + ((d * sin1(a)) >> 14));
  }
}



static void path_point(int x, int y) {
  if (path_n && x == path_last_x && y == path_last_y) return;
  path_last_x = x;
  path_last_y = y;
  if (counting) {
    ++path_n;
    return;
  }
  switch (O.spacing) {
    case SP_EVERY:
      if (path_n % MAX(O.every, 1) == 0) dab(x, y);
      break;
    case SP_TOTAL: {
      const int n = MAX(O.total, 1), gaps = MAX(n - 1, 1);
      /* the points whose number is a whole share of the length */
      if (path_total <= n || path_n * gaps / MAX(path_total - 1, 1) != (path_n - 1) * gaps / MAX(path_total - 1, 1) || !path_n) dab(x, y);
      break;
    }
    case SP_AIR: splash(x, y); break;
    default: dab(x, y);
  }
  ++path_n;
}

static void walk(int x0, int y0, int x1, int y1) {
  const int dx = ABS(x1 - x0), dy = ABS(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int e = dx - dy;
  for (;;) {
    path_point(x0, y0);
    if (x0 == x1 && y0 == y1) break;
    {
      const int e2 = 2 * e;
      if (e2 > -dy) e -= dy, x0 += sx;
      if (e2 < dx) e += dx, y0 += sy;
    }
  }
}

/* Coverage of a thin line: one pixel wide, with its two neighbours across. */
static void thin_line(int x0, int y0, int x1, int y1) {
  const int steep = ABS(y1 - y0) > ABS(x1 - x0);
  const int levels = O.aa == 1 ? 0xC0 : 0xFF; /* low: four levels */
  int t, n, pos, step;
  if (steep) t = x0, x0 = y0, y0 = t, t = x1, x1 = y1, y1 = t;
  if (x0 > x1) t = x0, x0 = x1, x1 = t, t = y0, y0 = y1, y1 = t;
  n = x1 - x0;
  pos = y0 * 65536;
  step = n ? (y1 - y0) * 65536 / n : 0;
  for (; x0 <= x1; ++x0, pos += step) {
    const int y = pos >> 16, f = pos >> 8 & levels;
    if (steep) {
      if ((u32)x0 < (u32)P.h) {
        put(y, x0, ink, 256 - f);
        put(y + 1, x0, ink, f);
        touch(x0, CLAMP(y, 0, P.w), CLAMP(y + 2, 0, P.w));
      }
    } else {
      put(x0, y, ink, 256 - f);
      put(x0, y + 1, ink, f);
      if (x0 >= 0 && x0 < P.w) {
        if ((u32)y < (u32)P.h) touch(y, x0, x0 + 1);
        if ((u32)(y + 1) < (u32)P.h) touch(y + 1, x0, x0 + 1);
      }
    }
  }
}

static int thin; /* smooth lines one pixel wide */
static void segment(int x0, int y0, int x1, int y1) {
  if (thin && !counting) thin_line(x0, y0, x1, y1);
  else walk(x0, y0, x1, y1);
}

static int to_pixel(int v) { return v < 0 ? -((-v + 524288) >> 20) : (v + 524288) >> 20; } /* the same on both sides of 0 */

static void ellipse_point(const struct Shape *s, int a, int *x, int *y) {
  const int c = s->rx * cos1(a) / 64, n = s->ry * sin1(a) / 64, u = cos1(s->rot), v = sin1(s->rot);
  *x = s->x0 + to_pixel((int)(((long long)c * u - (long long)n * v) / 4));
  *y = s->y0 + to_pixel((int)(((long long)c * v + (long long)n * u) / 4));
}

static void curve_point(const struct Shape *s, int t, int *x, int *y) { /* t: 0..256; through the third point */
  const int cx = 2 * s->x2 - (s->x0 + s->x1) / 2, cy = 2 * s->y2 - (s->y0 + s->y1) / 2, u = 256 - t;
  *x = (u * u * s->x0 + 2 * u * t * cx + t * t * s->x1 + 32768) >> 16;
  *y = (u * u * s->y0 + 2 * u * t * cy + t * t * s->y1 + 32768) >> 16;
}

static void trace(const struct Shape *s) { /* all points of the outline */
  int i, x, y, lx = 0, ly = 0;
  switch (s->type) {
    case S_LINE: segment(s->x0, s->y0, s->x1, s->y1); break;
    case S_CURVE: {
      const int len = ABS(s->x2 - s->x0) + ABS(s->y2 - s->y0) + ABS(s->x1 - s->x2) + ABS(s->y1 - s->y2);
      const int step = len > 600 ? 2 : len > 200 ? 4 : 8;
      for (i = 0; i <= 256; i += step) {
        curve_point(s, i, &x, &y);
        if (i) segment(lx, ly, x, y);
        lx = x;
        ly = y;
      }
      break;
    }
    case S_RECT:
      segment(s->x0, s->y0, s->x1, s->y0);
      segment(s->x1, s->y0, s->x1, s->y1);
      segment(s->x1, s->y1, s->x0, s->y1);
      segment(s->x0, s->y1, s->x0, s->y0);
      break;
    case S_ELLIPSE: {
      const int r = MAX(MAX(s->rx, s->ry), 1);
      if (thin) {
        const int step = MAX(1200 / (r + 10), 4);
        for (i = 0; i <= 3600; i += step) {
          ellipse_point(s, i, &x, &y);
          if (i) segment(lx, ly, x, y);
          lx = x;
          ly = y;
        }
        ellipse_point(s, 0, &x, &y);
        segment(lx, ly, x, y);
      } else {
        /* One point for each pixel of the outline; a corner is left out where its neighbours touch. */
        int n = 0, px0 = 0, py0 = 0, px1 = 0, py1 = 0, k;
        const int steps = r * 8 + 8;
        for (k = 0; k <= steps; ++k) {
          ellipse_point(s, (int)((u32)k * 3600u / (u32)steps), &x, &y);
          if (n && x == px1 && y == py1) continue;
          if (n > 1 && ABS(x - px0) <= 1 && ABS(y - py0) <= 1) {
            px1 = x;
            py1 = y;
            continue;
          }
          if (n) path_point(px1, py1);
          px0 = px1;
          py0 = py1;
          px1 = x;
          py1 = y;
          ++n;
        }
        path_point(px1, py1);
      }
      break;
    }
    default:
      for (i = 1; i < s->n; ++i) segment(s->pts[i - 1][0], s->pts[i - 1][1], s->pts[i][0], s->pts[i][1]);
      if (s->type == S_POLY && s->n > 2 && s->x2) segment(s->pts[i - 1][0], s->pts[i - 1][1], s->pts[0][0], s->pts[0][1]);
      if (s->n == 1) path_point(s->pts[0][0], s->pts[0][1]);
  }
}

static void outline(const struct Shape *s) {
  path_n = 0;
  if (O.spacing == SP_TOTAL) {
    counting = 1;
    trace(s);
    counting = 0;
    path_total = path_n;
    path_n = 0;
  }
  trace(s);
}

/* ---- the mask of a filled shape ---- */

struct Rect mask_box;

void mask_clear(void) {
  int y;
  for (y = mask_box.y0; y < mask_box.y1; ++y) {
    u8 *m = mask + y * P.w + mask_box.x0;
    int n = mask_box.x1 - mask_box.x0;
    while (n-- > 0) *m++ = 0;
  }
  mask_box.x0 = mask_box.x1 = mask_box.y0 = mask_box.y1 = 0;
}

static void mask_grow(int y, int x0, int x1) {
  if (mask_box.x1 <= mask_box.x0) {
    mask_box.x0 = x0;
    mask_box.x1 = x1;
    mask_box.y0 = y;
    mask_box.y1 = y + 1;
    return;
  }
  mask_box.x0 = MIN(mask_box.x0, x0);
  mask_box.x1 = MAX(mask_box.x1, x1);
  mask_box.y0 = MIN(mask_box.y0, y);
  mask_box.y1 = MAX(mask_box.y1, y + 1);
}

static void mask_row(int y, int x0, int x1) {
  u8 *m;
  if ((u32)y >= (u32)P.h) return;
  x0 = MAX(x0, 0);
  x1 = MIN(x1, P.w);
  if (x0 >= x1) return;
  mask_grow(y, x0, x1);
  m = mask + y * P.w;
  for (; x0 < x1; ++x0) m[x0] = 255;
}

/* Adds coverage from x0 to x1, in 1/256 pixels. */
static void mask_part(int y, int x0, int x1, int weight) {
  int a, b, x;
  u8 *m;
  if ((u32)y >= (u32)P.h) return;
  x0 = MAX(x0, 0);
  x1 = MIN(x1, P.w << 8);
  if (x0 >= x1) return;
  a = x0 >> 8;
  b = (x1 - 1) >> 8;
  mask_grow(y, a, b + 1);
  m = mask + y * P.w;
  for (x = a; x <= b; ++x) {
    const int lo = MAX(x0, x << 8), hi = MIN(x1, (x + 1) << 8), v = m[x] + ((hi - lo) * weight >> 8);
    m[x] = (u8)MIN(v, 255);
  }
}

static void polygon_mask(const s16 (*p)[2], int n) {
  const int lines = O.aa == 2 ? 8 : O.aa ? 4 : 1;
  int top = 32767, bottom = -32768, i, y, k;
  static int cross[512];
  for (i = 0; i < n; ++i) {
    top = MIN(top, p[i][1]);
    bottom = MAX(bottom, p[i][1]);
  }
  top = MAX(top, 0);
  bottom = MIN(bottom, P.h - 1);
  for (y = top; y <= bottom; ++y) {
    for (k = 0; k < lines; ++k) {
      const int at = y * 256 - 128 + (2 * k + 1) * 128 / lines; /* pixel centres are at whole numbers */
      int m = 0;
      for (i = 0; i < n; ++i) {
        const s16 *a = p[i], *b = p[i + 1 < n ? i + 1 : 0];
        const int ay = a[1] * 256, by = b[1] * 256;
        if ((ay <= at) == (by <= at)) continue;
        if (m < COUNT(cross)) cross[m++] = a[0] * 256 + s64_div((b[0] - a[0]) * 256, at - ay, by - ay);
      }
      for (i = 1; i < m; ++i) { /* sort */
        const int v = cross[i];
        int j = i;
        for (; j && cross[j - 1] > v; --j) cross[j] = cross[j - 1];
        cross[j] = v;
      }
      for (i = 0; i + 1 < m; i += 2) {
        if (lines == 1) mask_row(y, (cross[i] + 255) >> 8, (cross[i + 1] >> 8) + 1);
        else mask_part(y, cross[i] + 128, cross[i + 1] + 128, 256 / lines);
      }
    }
  }
}

static int *row_lo, *row_hi; /* for shapes without hollows: first and last pixel of every row */
static void to_rows(int x, int y) {
  if ((u32)y >= (u32)P.h) return;
  row_lo[y] = MIN(row_lo[y], x);
  row_hi[y] = MAX(row_hi[y], x);
}

static void mark(int x, int y) { mask_row(y, x, x + 1); }

void shape_mask(const struct Shape *s) {
  static s16 pts[362][2];
  int i, x, y;
  switch (s->type) {
    case S_RECT:
      for (y = MIN(s->y0, s->y1); y <= MAX(s->y0, s->y1); ++y) mask_row(y, MIN(s->x0, s->x1), MAX(s->x0, s->x1) + 1);
      break;
    case S_ELLIPSE:
      if (!O.aa) { /* exactly the outline and what is in it */
        const int r = MAX(MAX(s->rx, s->ry), 1), steps = r * 8 + 8;
        static int lo[MAXH], hi[MAXH];
        row_lo = lo;
        row_hi = hi;
        for (y = 0; y < P.h; ++y) lo[y] = 32767, hi[y] = -32768;
        for (i = 0; i <= steps; ++i) {
          ellipse_point(s, (int)((u32)i * 3600u / (u32)steps), &x, &y);
          to_rows(x, y);
        }
        for (y = 0; y < P.h; ++y)
          if (hi[y] >= lo[y]) mask_row(y, lo[y], hi[y] + 1);
      } else {
        for (i = 0; i < 360; ++i) {
          ellipse_point(s, i * 10, &x, &y);
          pts[i][0] = (s16)x;
          pts[i][1] = (s16)y;
        }
        polygon_mask((const s16(*)[2])pts, 360);
      }
      break;
    default:
      polygon_mask((const s16(*)[2])s->pts, s->n);
      if (!O.aa) {
        for (i = 0; i < s->n; ++i) {
          const int j = i + 1 < s->n ? i + 1 : 0;
          int x0 = s->pts[i][0], y0 = s->pts[i][1];
          const int x1 = s->pts[j][0], y1 = s->pts[j][1], dx = ABS(x1 - x0), dy = ABS(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
          int e = dx - dy;
          for (;;) {
            const int e2 = 2 * e;
            mark(x0, y0);
            if (x0 == x1 && y0 == y1) break;
            if (e2 > -dy) e -= dy, x0 += sx;
            if (e2 < dx) e += dx, y0 += sy;
          }
        }
      }
  }
}

/* The area around x,y with its colour, or with to_bg everything up to the background colour. */
void mask_flood(int x, int y, int to_bg) {
  static struct { s16 x, y; } *todo;
  const int room = 65536;
  int n = 0;
  px like;
  if ((u32)x >= (u32)P.w || (u32)y >= (u32)P.h) return;
  like = P.work[y * P.w + x];
  if (to_bg && like == bg) to_bg = 0;
  todo = mem_get((u32)room * 4);
  if (!todo) return;
#define IN(i) (!mask[i] && (to_bg ? P.work[i] != bg : P.work[i] == like))
  todo[n].x = (s16)x;
  todo[n++].y = (s16)y;
  while (n) {
    int a, b, i, k;
    --n;
    x = todo[n].x;
    y = todo[n].y;
    i = y * P.w;
    if (!IN(i + x)) continue;
    for (a = x; a > 0 && IN(i + a - 1); --a) {}
    for (b = x + 1; b < P.w && IN(i + b); ++b) {}
    mask_row(y, a, b);
    for (k = -1; k <= 1; k += 2) {
      int in = 0;
      if ((u32)(y + k) >= (u32)P.h) continue;
      i = (y + k) * P.w;
      for (x = a; x < b; ++x) {
        const int now = IN(i + x);
        if (now && !in && n < room) {
          todo[n].x = (s16)x;
          todo[n++].y = (s16)(y + k);
        }
        in = now;
      }
    }
  }
#undef IN
  mem_put(todo);
  todo = 0;
}

/* ---- ranges ---- */

/* Every notch from the first bead to the last. Empty ones get a colour between their neighbours. */
int range_steps(int r, u32 *rgb, u8 *idx, u8 *fade) {
  const struct Range *g = &C.range[r];
  int i, n = 0, a = -1, fa = -1;
  for (i = 0; i < BEADS; ++i) {
    int k, b = -1, fb = -1;
    u32 c;
    if (g->bead[i] >= 0) a = i;
    if (g->fade[i] >= 0) fa = i;
    if (a < 0) continue;
    for (k = i; k < BEADS && (b < 0 || fb < 0); ++k) {
      if (b < 0 && g->bead[k] >= 0) b = k;
      if (fb < 0 && g->fade[k] >= 0) fb = k;
    }
    if (b < 0) break;
    c = C.rgb[g->bead[a] & 255];
    if (b != a) c = mix(c, C.rgb[g->bead[b] & 255], (i - a) * 256 / (b - a));
    rgb[n] = c;
    idx[n] = (u8)(a == b ? g->bead[a] : nearest_exact(c));
    if (fa < 0 && fb < 0) fade[n] = 0;
    else if (fa < 0) fade[n] = (u8)g->fade[fb];
    else if (fb < 0 || fb == fa) fade[n] = (u8)g->fade[fa];
    else fade[n] = (u8)(g->fade[fa] + (g->fade[fb] - g->fade[fa]) * (i - fa) / (fb - fa));
    ++n;
  }
  return n;
}

void cycle_ranges(u32 *out, const u32 *pal, const struct Range *ranges, u32 t60) {
  int r, i;
  for (r = 0; r < NRANGES; ++r) {
    const struct Range *g = &ranges[r];
    u8 at[BEADS];
    int n = 0, shift;
    if (!g->active || !g->rate) continue;
    for (i = 0; i < BEADS; ++i)
      if (g->bead[i] >= 0) at[n++] = (u8)g->bead[i];
    if (n < 2) continue;
    shift = (int)((u32)(ABS(g->rate) * 273) * (t60 & 0xFFFF) / 16384u % (u32)n); /* 60 is one step for every frame */
    if (g->rate < 0) shift = (n - shift) % n;
    for (i = 0; i < n; ++i) out[at[(i + shift) % n]] = pal[at[i]];
  }
}
void cycle_colours(u32 *out, u32 t60) { cycle_ranges(out, C.rgb, C.range, t60); }

/* ---- filling the mask ---- */

int grad_x, grad_y;
static u32 st_rgb[BEADS];
static u8 st_idx[BEADS], st_fade[BEADS];
static int st_n;

int grad_needs_point(void) { return O.fill == F_RANGE && O.grad >= G_LINE; }

static const u8 bayer[8][8] = {{0, 32, 8, 40, 2, 34, 10, 42},  {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38},
                               {60, 28, 52, 20, 62, 30, 54, 22}, {3, 35, 11, 43, 1, 33, 9, 41},  {51, 19, 59, 27, 49, 17, 57, 25},
                               {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}};

static int carry[MAXW + 2], carried; /* error of the row above, and of the pixel to the left */

static void put_gradient(int x, int y, int t, int cover) { /* t: 0..65535 */
  const struct Range *g = &C.range[cur_range];
  int pos, k;
  if (st_n == 1) t = 0;
  pos = (int)((u32)t * (u32)(st_n - 1) >> 8); /* 8.8 */
  if (P.rgb) {
    u32 c;
    if (g->dither == 2 && g->amount > 2) pos += (int)(rnd() % (u32)(g->amount * 5 + 1)) - g->amount * 5 / 2;
    else if (g->dither == 1) pos += bayer[y & 3][x & 3] * 4 - 128;
    pos = CLAMP(pos, 0, (st_n - 1) << 8);
    k = pos >> 8;
    c = k + 1 < st_n ? mix(st_rgb[k], st_rgb[k + 1], pos & 255) : st_rgb[k];
    put(x, y, c, cover * (256 - st_fade[k]) >> 8);
    return;
  }
  if (g->dither == 2) {
    const int width = g->amount * 256 / 50; /* 0..512: how far the noise reaches */
    pos += 128 + (width ? (int)(rnd() % (u32)width) - width / 2 : 0);
  } else if (g->dither == 1) pos += bayer[y & 3][x & 3] * 4 + 2;
  else {
    const int want = pos + carried + carry[x + 1];
    pos = CLAMP(want + 128, 0, ((st_n - 1) << 8) + 255);
    k = want - (pos & ~255);
    carried = k / 2;
    carry[x + 1] = k - k / 2;
  }
  k = CLAMP(pos >> 8, 0, st_n - 1);
  put(x, y, st_idx[k], cover * (256 - st_fade[k]) >> 8);
}

static int in_mask(int x, int y) { return (u32)x < (u32)P.w && (u32)y < (u32)P.h && mask[y * P.w + x] != 0; }

#define RAYS 720
static void range_fill(void) {
  const struct Rect b = mask_box;
  const int w = MAX(b.x1 - b.x0 - 1, 1), h = MAX(b.y1 - b.y0 - 1, 1);
  int x, y, i, lo = 0x7FFFFFFF, hi = -0x7FFFFFFF;
  int dx = 0, dy = 0;
  static int ray[RAYS];
  int *before = 0, *after = 0;
  st_n = range_steps(cur_range, st_rgb, st_idx, st_fade);
  if (!st_n) { /* an empty range */
    st_n = 1;
    st_rgb[0] = rgb_of(ink);
    st_idx[0] = (u8)ink;
    st_fade[0] = 0;
  }
  for (x = 0; x < MAXW + 2; ++x) carry[x] = 0;
  if (O.grad == G_LINE || O.grad == G_SHAPED) { /* direction from the middle to the point, length 1024 */
    int len;
    dx = grad_x - (b.x0 + b.x1) / 2;
    dy = grad_y - (b.y0 + b.y1) / 2;
    if (!dx && !dy) dy = -1;
    len = isqrt((u32)(dx * dx + dy * dy));
    dx = dx * 1024 / MAX(len, 1);
    dy = dy * 1024 / MAX(len, 1);
    for (y = b.y0; y < b.y1; ++y)
      for (x = b.x0; x < b.x1; ++x) {
        const int v = x * dx + y * dy;
        if (!mask[y * P.w + x]) continue;
        lo = MIN(lo, v);
        hi = MAX(hi, v);
      }
  }
  if (O.grad == G_SHAPED) {
    /* Lines along the direction, each from where it enters the shape to where it leaves it. */
    const int size = w + h + 4;
    int s;
    before = mem_get((u32)(size * 2) * 4);
    after = mem_get((u32)(size * 2) * 4);
    if (before && after) {
      for (i = 0; i < size * 2; ++i) before[i] = 0x7FFFFFFF, after[i] = -0x7FFFFFFF;
      for (y = b.y0; y < b.y1; ++y)
        for (x = b.x0; x < b.x1; ++x) {
          const int v = x * dx + y * dy;
          if (!mask[y * P.w + x]) continue;
          s = ((x - b.x0) * -dy + (y - b.y0) * dx) / 1024 + size;
          before[s] = MIN(before[s], v);
          after[s] = MAX(after[s], v);
        }
    }
  }
  if (O.grad == G_CIRC) {
    hi = 1;
    for (y = b.y0; y < b.y1; ++y)
      for (x = b.x0; x < b.x1; ++x)
        if (mask[y * P.w + x]) hi = MAX(hi, (x - grad_x) * (x - grad_x) + (y - grad_y) * (y - grad_y));
    hi = MAX(isqrt((u32)hi), 1);
  }
  if (O.grad >= G_CONT) { /* how far it is from the point to the edge, in every direction */
    const int far = isqrt((u32)(w * w + h * h)) + ABS(grad_x - (b.x0 + b.x1) / 2) + ABS(grad_y - (b.y0 + b.y1) / 2) + 2;
    for (i = 0; i < RAYS; ++i) {
      const int a = i * 3600 / RAYS, cx = cos1(a), cy = sin1(a);
      int d;
      for (d = far; d > 0 && !in_mask(grad_x + ((d * cx + 8192) >> 14), grad_y + ((d * cy + 8192) >> 14)); --d) {}
      ray[i] = MAX(d, 1);
    }
  }
  for (y = b.y0; y < b.y1; ++y) {
    const u8 *m = mask + y * P.w;
    int a = b.x0, e = b.x1 - 1;
    carried = 0;
    while (a < e && !m[a]) ++a;
    while (e > a && !m[e]) --e;
    touch(y, a, e + 1);
    for (x = a; x <= e; ++x) {
      int t;
      if (!m[x]) continue;
      switch (O.grad) {
        case G_HORIZ: t = (x - b.x0) * 65535 / w; break;
        case G_VERT: t = (y - b.y0) * 65535 / h; break;
        case G_HLINE: t = (x - a) * 65535 / MAX(e - a, 1); break;
        case G_LINE: t = s64_div(65535, x * dx + y * dy - lo, MAX(hi - lo, 1)); break;
        case G_SHAPED: {
          const int s = ((x - b.x0) * -dy + (y - b.y0) * dx) / 1024 + w + h + 4, v = x * dx + y * dy;
          t = before && after ? s64_div(65535, v - before[s], MAX(after[s] - before[s], 1)) : 0;
          break;
        }
        case G_CIRC: t = isqrt((u32)((x - grad_x) * (x - grad_x) + (y - grad_y) * (y - grad_y)) << 6) * 8192 / hi; break;
        default: {
          const int ex = x - grad_x, ey = y - grad_y, d8 = isqrt((u32)(ex * ex + ey * ey) << 6);
          const int ang = angle_of(ex, ey) * RAYS / 225; /* sixteenths of a ray */
          const int r0 = ray[(ang >> 4) % RAYS], r1 = ray[((ang >> 4) + 1) % RAYS], r = r0 * 16 + (r1 - r0) * (ang & 15);
          t = MIN(s64_div(d8 * 2, 65536, MAX(r, 1)), 65535);
          if (O.grad == G_HIGH) t = (int)((u32)t * (u32)t >> 16); /* the bright part is small, the edge soft */
          if (O.grad == G_HIGH) t = 65535 - (int)((u32)(65535 - t) * (u32)(65535 - t) >> 16);
        }
      }
      put_gradient(x, y, CLAMP(t, 0, 65535), m[x] + (m[x] >> 7));
    }
  }
  mem_put(before);
  mem_put(after);
}

void mask_fill(int right) {
  const struct Rect b = mask_box;
  const struct Brush *br = O.fill == F_PATTERN ? pattern : custom;
  const int w = b.x1 - b.x0, h = b.y1 - b.y0, fill = right ? F_SOLID : O.fill;
  const int keep = O.mode;
  int x, y;
  if (w <= 0) return;
  O.mode = fill == F_RUB ? M_RUB : fill == F_HBRITE ? M_HBRITE : O.mode == M_COLOUR || O.mode == M_REPLACE ? M_COLOUR : M_MATTE;
  ink_setup(right);
  if (fill == F_RANGE) range_fill();
  else if (fill == F_PERSP && custom) persp_draw(&V, custom, 1, mask, 256);
  else if ((fill == F_BRUSH || fill == F_WRAP || fill == F_PATTERN) && br) {
    int *top = fill == F_WRAP ? mem_get((u32)w * 8) : 0;
    if (top) {
      for (x = 0; x < w; ++x) {
        for (y = b.y0; y < b.y1 && !mask[y * P.w + b.x0 + x]; ++y) {}
        top[x * 2] = y;
        for (y = b.y1 - 1; y > b.y0 && !mask[y * P.w + b.x0 + x]; --y) {}
        top[x * 2 + 1] = MAX(y - top[x * 2], 1);
      }
    }
    for (y = b.y0; y < b.y1; ++y) {
      const u8 *m = mask + y * P.w;
      int a = b.x0, e = b.x1 - 1;
      while (a < e && !m[a]) ++a;
      while (e > a && !m[e]) --e;
      touch(y, a, e + 1);
      for (x = a; x <= e; ++x) {
        int u, v;
        px c;
        if (!m[x]) continue;
        if (fill == F_PATTERN) {
          u = x % br->w;
          v = y % br->h;
        } else if (top) {
          u = (x - a) * (br->w - 1) / MAX(e - a, 1);
          v = (y - top[(x - b.x0) * 2]) * (br->h - 1) / top[(x - b.x0) * 2 + 1];
        } else {
          u = (x - b.x0) * br->w / w;
          v = (y - b.y0) * br->h / h;
        }
        c = brush_px(br, CLAMP(u, 0, br->w - 1), CLAMP(v, 0, br->h - 1));
        put(x, y, c & RGB_MASK, (m[x] + (m[x] >> 7)) * (256 - (int)(c >> 24) - (c >> 31)) >> 8);
      }
    }
    mem_put(top);
  } else {
    for (y = b.y0; y < b.y1; ++y) {
      const u8 *m = mask + y * P.w;
      x = b.x0;
      while (x < b.x1) {
        int e;
        while (x < b.x1 && !m[x]) ++x;
        for (e = x; e < b.x1 && m[e] == 255; ++e) {}
        if (e > x) put_row(x, e, y, ink);
        for (x = e; x < b.x1 && m[x] && m[x] != 255; ++x) {
          put(x, y, ink, m[x] + (m[x] >> 7));
          touch(y, x, x + 1);
        }
      }
    }
  }
  O.mode = keep;
  ink_setup(right);
  mask_clear();
}

/* ---- shapes ---- */

static s16 moved[MAXPTS][2];

static void one_shape(const struct Shape *s, int filled, int right) {
  if (filled) {
    shape_mask(s);
    mask_fill(right);
  }
  if (filled != 1) {
    ink_setup(right);
    dab_begin();
    thin = O.aa && O.spacing == SP_CONT && brush_kind != B_CUSTOM && brush_size == 1 && !anim_brush;
    outline(s);
  }
}

void shape_draw(const struct Shape *s, int filled, int right) {
  const int n = copies();
  int k, i;
  for (k = 0; k < n; ++k) {
    struct Shape c = *s;
    if (O.sym != SYM_OFF) {
      copy_at(k, s->x0, s->y0, &c.x0, &c.y0);
      if (s->type != S_ELLIPSE) copy_at(k, s->x1, s->y1, &c.x1, &c.y1);
      if (s->type == S_CURVE) copy_at(k, s->x2, s->y2, &c.x2, &c.y2);
      if (O.sym == SYM_TILE && s->type != S_ELLIPSE) { /* keep the shape in one piece */
        c.x1 = c.x0 + s->x1 - s->x0;
        c.y1 = c.y0 + s->y1 - s->y0;
        if (s->type == S_CURVE) c.x2 = c.x0 + s->x2 - s->x0, c.y2 = c.y0 + s->y2 - s->y0;
      }
      if (s->type == S_ELLIPSE && O.sym != SYM_TILE) {
        c.rot = (k >= O.sym_order ? 3600 - s->rot : s->rot) + (k % O.sym_order) * 3600 / O.sym_order;
      }
      if (s->type >= S_POLY && s->n) {
        int fx, fy;
        copy_at(k, s->pts[0][0], s->pts[0][1], &fx, &fy);
        for (i = 0; i < s->n && i < MAXPTS; ++i) {
          int x, y;
          copy_at(k, s->pts[i][0], s->pts[i][1], &x, &y);
          if (O.sym == SYM_TILE) x = fx + s->pts[i][0] - s->pts[0][0], y = fy + s->pts[i][1] - s->pts[0][1];
          moved[i][0] = (s16)CLAMP(x, -16000, 16000);
          moved[i][1] = (s16)CLAMP(y, -16000, 16000);
        }
        c.pts = moved;
      }
    }
    dab_slot = k;
    one_shape(&c, filled, right);
  }
  dab_slot = 0;
}

void stroke(int x0, int y0, int x1, int y1, int first) {
  const int n = copies();
  int k;
  for (k = 0; k < n; ++k) {
    int a, b, c, d;
    copy_at(k, x0, y0, &a, &b);
    copy_at(k, x1, y1, &c, &d);
    if (O.sym == SYM_TILE) c = a + x1 - x0, d = b + y1 - y0;
    path_n = 0;
    thin = 0;
    dab_slot = k;
    if (!first) { /* the last point has been painted already */
      path_n = 1;
      path_last_x = a;
      path_last_y = b;
    }
    {
      const int keep = O.spacing;
      O.spacing = SP_CONT;
      walk(a, b, c, d);
      O.spacing = keep;
    }
  }
}

/* ---- airbrush ---- */

static void mist(int cx, int cy) { /* soft, and denser the longer it stays */
  const int r = MAX(O.air_radius, 1), r2 = r * r;
  int x, y;
  for (y = MAX(cy - r, 0); y <= MIN(cy + r, P.h - 1); ++y) {
    const int dy2 = (y - cy) * (y - cy), half = isqrt((u32)(r2 - dy2));
    const int a = MAX(cx - half, 0), b = MIN(cx + half, P.w - 1);
    if (a > b) continue;
    touch(y, a, b + 1);
    for (x = a; x <= b; ++x) {
      const int d2 = (x - cx) * (x - cx) + dy2;
      int f = (r2 - d2) * 256 / (r2 + 1); /* 256 in the middle, 0 at the edge */
      u32 i = (u32)(y * P.w + x), chance;
      f = f * f >> 8;
      f = f * O.air_flow / 100;
      if (O.stencil_on && P.stencil[i]) continue;
      chance = rnd();
      if (P.rgb) {
        const int cover = (f >> 2) + ((int)(chance & 3) < (f & 3));
        if (cover) P.work[i] = mix(P.work[i], rgb_of(ink), MIN(cover, 256));
      } else if ((int)(chance & 1023) < f) {
        /* A palette has no fine steps: now and then a pixel moves a good part of the way. */
        const u32 from = rgb_of(P.work[i]), to = rgb_of(ink);
        int t;
        for (t = 64; t <= 256; t += 64) {
          const px c = to_page(mix(from, to, t));
          if (c == P.work[i]) continue;
          P.work[i] = t == 256 ? ink : c;
          break;
        }
      }
    }
  }
}

void spray(int x, int y) { sym_each(x, y, O.air_type ? mist : splash); }
