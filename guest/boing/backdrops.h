/* The backdrops of AAABoing. Each is an original picture, drawn by the code below, in the
 * style of a well-known Amiga game; nothing is copied from the games.
 *
 * A backdrop is a stack of bands that scroll at their own speeds, and up to five sprites
 * that move in front of or behind the ball. Sizes are in units of 1/1024 of the display
 * height; the display is 1365 units wide. Speed 1000 moves about 1.5 units a frame.
 */

/* Ramps 0-3 are the materials of the sprites, in every backdrop. */
struct Image {
  UBYTE *p;
  LONG w, h;
};
struct Mover {
  UBYTE slot, image; /* sprite number: 1 and 2 pass in front of the ball, 5-7 behind */
  WORD y;
  UWORD speed;
  UBYTE laps, phase, bob; /* distance between two appearances, first position, up and down */
};
struct Backdrop {
  const char *name, *tribute;
  const struct Ramp *ramps;
  ULONG nramps;
  const WORD *tops; /* first row of each band, and 1024 */
  const UWORD *speeds;
  void (*row)(ULONG band, LONG y, ULONG first);
  void (*image)(ULONG n);
  UWORD size[NIMAGES][2];
  struct Mover mover[NMOVERS];
};

/* ---- tools for the bands ---- */

static LONG band_y0, band_y1, band_t; /* rows of the band, and position in it from 0 to 255 */
static LONG yq;                       /* row, or the first row of a PACKLUT cell */

static LONG isin(LONG a) { /* a full turn is 1024; -256..256 */
  LONG p = a & 511;
  p = p * (512 - p) >> 8;
  return a & 512 ? -p : p;
}

static void fill(ULONG ramp, LONG from, LONG to) { /* the band, from its top to its bottom */
  span(0, S->bw, ramp, from + (to - from) * band_t / 255);
}

static void fill_to(ULONG ramp, LONG end) { /* one gradient from row 0 to unit `end` */
  span(0, S->bw, ramp, yq * 255 / YU(end));
}

static void ellipse(LONG cx, LONG cy, LONG rx, LONG ry, LONG y, ULONG ramp, LONG level) {
  LONG d = y - cy, hw;
  if (d <= -ry || d >= ry) return;
  hw = rx * isqrt((ULONG)(ry * ry - d * d) << 8) / (ry << 4);
  span(cx - hw, cx + hw, ramp, level);
}

struct Item {
  LONG x, y, w, h;
  ULONG seed;
};
static struct Item items[100];
static ULONG nitems;

/* A skyline of straight pieces that wraps around the picture */
#define MAXPOINTS 210
static struct Ridge {
  ULONG n;
  LONG x[MAXPOINTS + 1], y[MAXPOINTS + 1];
} ridge[3];

static void ridge_end(struct Ridge *r) {
  r->x[r->n] = S->bw;
  r->y[r->n] = r->y[0];
}

enum { ROLLING, ROUGH, SPIKES, LUMPS };
static void make_ridge(ULONG k, LONG top, LONG bottom, ULONG kind, ULONG n) {
  struct Ridge *r = &ridge[k];
  LONG i, j = 0, high = bottom - top, a = rnd(1024), b = rnd(1024), c = rnd(1024);
  if (kind == ROLLING) n = 60;
  for (i = 0; i < (LONG)n; ++i) {
    LONG x = i * S->bw / n;
    if (kind == LUMPS) { /* treetops: six points on an arc for each */
      static const UBYTE arc[6] = {0, 62, 88, 100, 92, 68};
      LONG y = top + high * rnd(55) / 100, w = S->bw / n, rise = high * (26 + rnd(18)) / 100, k;
      for (k = 0; k < 6; ++k) {
        r->x[j] = x + w * k / 6;
        r->y[j++] = y + rise - rise * arc[k] / 100;
      }
      continue;
    }
    r->x[j] = x;
    if (kind == SPIKES) { /* firs: a tip, and the gap after it */
      r->y[j++] = top + high * rnd(60) / 100;
      r->x[j] = x + S->bw / n / 2;
      r->y[j++] = bottom - high * rnd(25) / 100;
      continue;
    }
    r->y[j] = (top + bottom) / 2 + high * (isin(i * 2048 / n + a) * 5 + isin(i * 5120 / n + b) * 3 + isin(i * 7168 / n + c) * 2) / 5600;
    if (kind == ROUGH) r->y[j] = top + high * rnd(100) / 100;
    ++j;
  }
  r->n = j;
  ridge_end(r);
}

/* Everything below the skyline, moved down by dy */
static void draw_ridge(ULONG k, LONG y, LONG dy, ULONG ramp, LONG level) {
  const struct Ridge *r = &ridge[k];
  LONG from = -1;
  ULONG i;
  y -= dy;
  for (i = 0; i < r->n; ++i) {
    LONG ya = r->y[i], yb = r->y[i + 1], x = r->x[i];
    if (from < 0 && ya <= y) from = x;
    if ((ya <= y) == (yb <= y)) continue;
    x += (y - ya) * (r->x[i + 1] - x) / (yb - ya);
    if (from >= 0) {
      span(from, x + 1, ramp, level);
      from = -1;
    } else {
      from = x;
    }
  }
  if (from >= 0) span(from, S->bw, ramp, level);
}

/* Clouds with flat bottoms. Each is five puffs. */
static void clouds(LONG y, ULONG first, ULONG n, LONG width, ULONG ramp, LONG low, LONG high) {
  LONG tall = band_y1 - band_y0;
  ULONG i;
  if (first) {
    nitems = n * 5;
    for (i = 0; i < nitems; ++i) {
      struct Item *it = &items[i];
      LONG k = (LONG)(i % 5) - 2, w = XU(width);
      if (k == -2) {
        it->seed = i / 5 * S->bw / n + rnd(S->bw / n / 2 + 1);
        it->y = band_y0 + tall * (70 + rnd(28)) / 100;
      } else {
        it->seed = it[-1].seed;
        it->y = it[-1].y;
      }
      it->x = it->seed + k * w / 4 + rnd(w / 8 + 1);
      it->w = w * (22 + rnd(10)) / 100;
      it->h = tall * ((k == 0 ? 52 : k * k == 1 ? 40 : 22) + rnd(14)) / 100;
      if (it->h > it->y - band_y0) it->h = it->y - band_y0;
      if (it->h < 2) it->h = 2;
    }
  }
  for (i = 0; i < nitems; ++i) {
    const struct Item *it = &items[i];
    if (y >= it->y) continue;
    ellipse(it->x, it->y, it->w, it->h, y, ramp, low + (high - low) * (it->y - y) / it->h);
  }
}

static void dots(LONG y, ULONG first, ULONG n, LONG w, LONG h, ULONG ramp) { /* stars, bubbles, flowers */
  ULONG i;
  if (first) {
    for (i = 0; i < n; ++i) {
      items[i].x = rnd(S->bw);
      items[i].h = YU(h) * (40 + rnd(60)) / 100 + 1;
      items[i].w = items[i].h * XU(w) / (YU(h) ? YU(h) : 1);
      if (items[i].w < 1) items[i].w = 1;
      items[i].y = band_y0 + rnd(band_y1 - band_y0 - items[i].h + 1);
      items[i].seed = 50 + rnd(205);
    }
    nitems = n;
  }
  for (i = 0; i < nitems; ++i) {
    LONG d = y - items[i].y;
    if (d >= 0 && d < items[i].h) span(items[i].x, items[i].x + items[i].w, ramp, items[i].seed);
  }
}

/* Ground: streaks, and tufts of grass that stand in the band */
static void ground(LONG y, ULONG first, ULONG ramp, LONG from, LONG to, ULONG streaks, ULONG blade, ULONG tufts) {
  LONG tall = band_y1 - band_y0;
  ULONG i, k;
  fill(ramp, from, to);
  for (i = 0; i < streaks; ++i) {
    LONG x = rnd(S->bw), w = XU(6 + rnd(40)) + 1;
    span(x, x + w, ramp, from + (to - from) * band_t / 255 + (LONG)rnd(70) - 35);
  }
  if (first) {
    nitems = tufts;
    for (i = 0; i < tufts; ++i) {
      items[i].x = rnd(S->bw);
      items[i].h = tall * (45 + rnd(50)) / 100;
      items[i].y = band_y1 - rnd(tall / 4 + 1);
      items[i].seed = seed;
    }
  }
  for (i = 0; i < nitems; ++i) {
    LONG d = items[i].y - y, h = items[i].h; /* from the root */
    ULONG s = items[i].seed;
    if (d <= 0 || d > h) continue;
    for (k = 0; k < 5; ++k, s >>= 3) {
      LONG hk = h * (60 + (s & 7) * 5) / 100, lean = (LONG)(k * 2) - 4, x, w;
      if (d > hk) continue;
      x = items[i].x + XU((LONG)k * 5) + lean * d * d / hk * (xu >> 8) / (yu >> 8) / 6;
      w = (hk - d) * XU(6) / hk + 1;
      span(x, x + w, blade, 70 + 150 * d / hk);
    }
  }
}

/* Bricks or panels: rows of `high`, `wide` units long, every other row moved by half */
static void bricks(LONG y, LONG high, LONG wide, ULONG ramp, LONG level, LONG joint) {
  LONG h = YU(high), d, r, x, w, count, i;
  if (h < 4) h = 4;
  d = y - band_y0;
  r = d / h;
  d %= h;
  if (d == h - 1) {
    span(0, S->bw, ramp, joint);
    return;
  }
  count = S->bw / (XU(wide) > 4 ? XU(wide) : 4); /* a whole number around the picture */
  if (d == 0) level += 60;
  else level -= d * 50 / h;
  w = S->w / 640 + 1;
  for (i = 0; i < count; ++i) {
    LONG next = (i + 1) * S->bw / count;
    ULONG z = (ULONG)(r * 31 + i) * 2654435761UL >> 27;
    x = i * S->bw / count;
    if (r & 1) {
      x += S->bw / count / 2;
      next += S->bw / count / 2;
    }
    span(x, next - w, ramp, level + (LONG)z - 16);
    span(next - w, next, ramp, joint);
  }
}

/* ---- tools for the sprites ---- */

#define SHADES12 12
#define SCENE_COLOUR 208
static struct Image O; /* being drawn */
static const UBYTE dither4[4] = {0, 8, 12, 4};

static void put_run(LONG x0, LONG x1, LONG y, ULONG ramp, LONG s0, LONG s1) { /* shades from s0 to s1, 8.4 */
  LONG x = x0, n = x1 - x0, step, s;
  UBYTE *p;
  if (y < 0 || y >= O.h || n <= 0) return;
  step = ((s1 - s0) << 12) / n;
  s = s0 << 12;
  if (x < 0) {
    s -= x * step;
    x = 0;
  }
  if (x1 > O.w) x1 = O.w;
  p = O.p + y * O.w + x;
  for (; x < x1; ++x, s += step) {
    LONG v = ((s >> 12) + dither4[(y & 1) * 2 + ((x ^ y) & 1)]) >> 4;
    *p++ = SCENE_COLOUR + ramp * SHADES12 + (v < 0 ? 0 : v > SHADES12 - 1 ? SHADES12 - 1 : v);
  }
}

static void o_ball(LONG cx, LONG cy, LONG rx, LONG ry, ULONG ramp, LONG dark, LONG light) {
  LONG y, d;
  cx = XU(cx);
  cy = YU(cy);
  rx = XU(rx);
  ry = YU(ry);
  if (rx < 1 || ry < 1) return;
  for (y = cy - ry + 1; y < cy + ry; ++y) {
    LONG hw, mid, half;
    d = y - cy;
    hw = rx * isqrt((ULONG)(ry * ry - d * d) << 8) / (ry << 4);
    mid = (dark + light) * 8 - (light - dark) * 8 * d / ry * 3 / 4;
    half = (light - dark) * 5 * hw / rx;
    put_run(cx - hw, cx + hw, y, ramp, mid + half, mid - half);
  }
}

/* A branch, trunk or leaf from one point to another, w0 and w1 wide at its ends */
static void o_limb(LONG x0, LONG y0, LONG x1, LONG y1, LONG w0, LONG w1, ULONG ramp, LONG dark, LONG light) {
  LONG y, a, b;
  x0 = XU(x0);
  x1 = XU(x1);
  y0 = YU(y0);
  y1 = YU(y1);
  a = y1 > y0 ? y1 - y0 : y0 - y1;
  b = x1 > x0 ? x1 - x0 : x0 - x1;
  if (a * 2 >= b) { /* rather upright: one run for each row */
    LONG top = y0 < y1 ? y0 : y1;
    for (y = top; y <= top + a; ++y) {
      LONG t = y0 < y1 ? y - y0 : y0 - y, x = x0 + (a ? (x1 - x0) * t / a : 0);
      LONG w = XU(w0 * 16 + (a ? (w1 - w0) * 16 * t / a : 0)) + 16;
      if (b > a) w = w * 3 / 2;
      put_run(x - (w >> 5), x + ((w + 31) >> 5), y, ramp, light * 16, dark * 16);
    }
  } else { /* rather level: short upright runs */
    LONG x, i;
    for (i = 0; i <= b; ++i) {
      LONG h = YU(w0 * 16 + (w1 - w0) * 16 * i / b) + 16, c = y0 + (y1 - y0) * i / b;
      x = x1 > x0 ? x0 + i : x0 - i;
      for (y = c - (h >> 5); y < c + ((h + 31) >> 5); ++y)
        put_run(x, x + 1, y, ramp, light * 16 - (light - dark) * 16 * (y - c + (h >> 5)) / ((h >> 4) + 1), 0);
    }
  }
}

static void o_box(LONG x0, LONG y0, LONG x1, LONG y1, ULONG ramp, LONG top, LONG bottom) {
  LONG y;
  y0 = YU(y0);
  y1 = YU(y1);
  for (y = y0; y < y1; ++y) {
    LONG s = top * 16 + (bottom - top) * 16 * (y - y0) / (y1 - y0);
    put_run(XU(x0), XU(x1), y, ramp, s + 16, s - 16);
  }
}

static void o_bevel(LONG x0, LONG y0, LONG x1, LONG y1, ULONG ramp, LONG shade) { /* a block with lit edges */
  LONG e = S->h > 500 ? 4 : 5;
  o_box(x0, y0, x1, y1, ramp, shade + 4, shade + 3);
  o_box(x0 + e, y0 + e, x1, y1, ramp, shade - 3, shade - 4);
  o_box(x0 + e, y0 + e, x1 - e, y1 - e, ramp, shade + 1, shade - 1);
}

static void o_stone(LONG cx, LONG cy, LONG rx, LONG ry, ULONG ramp, LONG dark, LONG light) { /* a boulder */
  ULONG i;
  o_ball(cx, cy, rx, ry, ramp, dark, light);
  for (i = 0; i < 7; ++i) {
    LONG x = cx - rx / 2 + rnd(rx), y = cy - ry / 2 + rnd(ry), r = rx / 8 + rnd(rx / 6 + 1);
    o_ball(x, y, r, r * ry / rx, ramp, light - 1, dark); /* a hollow: lit from the other side */
  }
}

static void o_grass(LONG x0, LONG x1, LONG y, LONG high, ULONG ramp, LONG dark, LONG light) {
  LONG x;
  for (x = x0; x < x1; x += 9) o_limb(x, y, x + (LONG)rnd(36) - 18, y - high / 2 - (LONG)rnd(high / 2 + 1), 8, 1, ramp, dark, light);
}

static void o_leaves(LONG cx, LONG cy, LONG rx, LONG ry, ULONG n, LONG r, ULONG ramp, LONG dark, LONG light) { /* foliage */
  ULONG i;
  for (i = 0; i < n; ++i) { /* from the back and below to the front and above */
    LONG a = rnd(1024), d = 30 + rnd(70);
    LONG x = cx + isin(a) * rx / 256 * d / 100, y = cy + ry - (LONG)(i * 2 * ry / n);
    LONG in = isqrt((ULONG)(256 * 256 - (y - cy) * 256 / ry * ((y - cy) * 256 / ry) > 0 ? 256 * 256 - (y - cy) * 256 / ry * ((y - cy) * 256 / ry) : 0));
    x = cx + (x - cx) * in / 256;
    o_ball(x, y, r + rnd(r / 2 + 1), r * 3 / 4 + rnd(r / 3 + 1), ramp, dark, light);
  }
}

/* ---- 1: neon city, the first backdrop of the demo ---- */

enum { SKY, SUN, CLOUD, STAR, FAR, FARLIT, MID, MIDLIT, CITY, WINDOW, FLOOR, NEON, CYAN, NRAMPS };
static const struct Ramp neon_ramps[NRAMPS] = {
    {48, {0x07041C, 0x1E0A4E, 0x5B1685, 0xC72F8D, 0xFF8A5C}},  /* SKY */
    {24, {0xFFF6B0, 0xFFD24A, 0xFF9A3C, 0xFF4F6E, 0xF02A9A}},  /* SUN */
    {16, {0x2A1160, 0x44207F, 0x6A2F9B, 0x9A48B4, 0xD070C8}},  /* CLOUD */
    {8, {0x50409A, 0x8878D0, 0xB8B0F0, 0xE0E0FF, 0xFFFFFF}},   /* STAR */
    {20, {0x5A2A86, 0x743395, 0x9A409C, 0xBE559E, 0xE0789E}},  /* FAR */
    {14, {0xFFB48C, 0xF08C98, 0xD06CA0, 0xB0509C, 0x9A409C}},  /* FARLIT, ends at FAR 128 */
    {20, {0x2C1460, 0x381A6C, 0x4A2280, 0x6A2F90, 0x8A3C98}},  /* MID */
    {14, {0xB45CC0, 0x9048B4, 0x7036A0, 0x582A8C, 0x4A2280}},  /* MIDLIT, ends at MID 128 */
    {10, {0x0C0628, 0x10082E, 0x140A36, 0x1A0D42, 0x24124F}},  /* CITY */
    {8, {0x2BE8FF, 0x66F0E0, 0xFFD45A, 0xFF9A4A, 0xFF5AC8}},   /* WINDOW */
    {20, {0x4A1466, 0x2E0E52, 0x1C0A40, 0x110630, 0x0A0424}},  /* FLOOR */
    {24, {0x4A1466, 0x8A1E9A, 0xE02CC0, 0xFF5CD8, 0xFFC4F4}},  /* NEON */
    {18, {0x4A1466, 0x3A4CB0, 0x22A0E8, 0x50E0FF, 0xD8FFFF}},  /* CYAN */
};
enum { CLOUDS, SUNSET, PEAKS, HILLS, TOWN, GRID };
static const WORD neon_tops[] = {0, 92, 400, 478, 556, 640, 1024};
static const UWORD neon_speeds[] = {2600, 500, 1500, 3200, 6400, 0}; /* the floor has its own way */

static struct { LONG x, y, w, h; } blobs[16];
static struct { LONG x, y, w; ULONG seed; } houses[64];
#define NSTARS 90
static struct { WORD x, y, size, level; } stars[NSTARS];

static void draw_town(LONG y, ULONG n, LONG bottom) {
  LONG unit = XU(5), line = YU(6), gap = YU(3), i;
  if (unit < 2) unit = 2;
  if (gap < 1) gap = 1;
  if (line <= gap) line = gap + 1;
  if (y + YU(8) >= bottom) {
    span(0, S->bw, CITY, 0);
    return;
  }
  for (i = 0; i < (LONG)n; ++i) {
    LONG d = (LONG)y - houses[i].y, x, k = 0;
    if (d < 0) {
      if (houses[i].w > XU(34) && d > -YU(16)) span(houses[i].x + houses[i].w / 2, houses[i].x + houses[i].w / 2 + 1 + unit / 5, CITY, 255);
      continue;
    }
    span(houses[i].x, houses[i].x + houses[i].w, CITY, 90 + 20 * (i & 3));
    if (d == 0) span(houses[i].x, houses[i].x + houses[i].w, NEON, 120);
    if (d % line < gap) continue; /* between two floors */
    for (x = houses[i].x + unit; x + unit <= houses[i].x + houses[i].w; x += unit + (unit + 1) / 2, ++k) {
      ULONG z = houses[i].seed ^ (ULONG)(d / line) * 2654435761UL ^ (ULONG)k * 40503UL * 65599UL;
      z = z * 1103515245UL >> 20;
      if ((z & 7) < 3) span(x, x + unit, WINDOW, houses[i].seed & 1 ? 128 + (z >> 4 & 127) : z >> 4 & 255);
    }
  }
}

static void draw_floor(ULONG r) { /* the lines that run away from the viewer */
  LONG s = S->spacing[r], far = S->spacing[0], x, k = 0;
  LONG core = s / 34 + 1, glow = s / 11 + 1;
  LONG bright = 70 + 150 * (s - far) / (S->spacing[S->h - S->band[GRID] - 1] - far);
  for (x = 0; x < S->bw + glow; x += s, ++k) {
    if (s > 30) span(x < glow ? 0 : x - glow, x + glow > S->bw ? S->bw : x + glow, NEON, bright / 3);
    span(x < core / 2 ? 0 : x - core / 2, x + core - core / 2 > S->bw ? S->bw : x + core - core / 2, NEON, bright);
  }
}

static void neon_row(ULONG band, LONG y, ULONG first) {
  static ULONG n;
  const struct Scene *s = S;
  ULONG i, nblobs = 12;
  LONG sky = yq * 255 / s->band[HILLS];
  if (y == 0) {
    for (i = 0; i < nblobs; ++i) {
      blobs[i].x = (i * 2 + 1) * s->bw / nblobs / 2 + rnd(XU(60) + 1);
      blobs[i].y = YU(14 + rnd(62));
      blobs[i].w = XU(70 + rnd(130));
      blobs[i].h = YU(5 + rnd(9)) + 1;
    }
    for (i = 0; i < NSTARS; ++i) {
      stars[i].x = rnd(s->bw);
      stars[i].y = s->band[SUNSET] + rnd(s->band[PEAKS] - s->band[SUNSET] - YU(60));
      stars[i].size = 1 + (rnd(4) == 0) * (1 + s->h / 700);
      stars[i].level = 60 + rnd(195);
    }
  }
  if (band == CLOUDS) {
    span(0, s->bw, SKY, sky);
    for (i = 0; i < nblobs; ++i) {
      LONG d = y - blobs[i].y, hh = blobs[i].h, hw;
      if (d <= -hh || d >= hh) continue;
      hw = blobs[i].w * isqrt((ULONG)(hh * hh - d * d) << 8) / (hh << 4);
      span(blobs[i].x - hw - (d & 1) * hw / 8, blobs[i].x + hw, CLOUD, 110 + 120 * d / hh);
    }
  } else if (band == SUNSET) {
    LONG cy = YU(286), rad = YU(138), d = yq - cy, stripe;
    span(0, s->bw, SKY, sky);
    for (i = 0; i < NSTARS; ++i) {
      if (y >= stars[i].y && y < stars[i].y + stars[i].size)
        span(stars[i].x, stars[i].x + (stars[i].size * xu + yu / 2) / yu, STAR, stars[i].level);
    }
    /* The sun: cut by stripes that widen towards the bottom */
    stripe = d > -rad / 6 ? (y - cy + rad / 6) * 1024 / YU(1024) % 24 : 24;
    if (d > -rad && d < rad && stripe >= (d * 14 / rad > 1 ? d * 14 / rad : d > -rad / 6 ? 2 : 0)) {
      LONG hw = isqrt((ULONG)(rad * rad - d * d) << 8);
      hw = hw * (xu >> 8) / (yu >> 8) >> 4;
      span(s->bw / 2 - hw, s->bw / 2 + hw, SUN, 128 + 127 * d / rad);
    }
  } else if (band == PEAKS) {
    if (first) n = make_peaks(y, s->band[HILLS], 120);
    span(0, s->bw, SKY, sky);
    draw_peaks(y, n, s->band[PEAKS], s->band[HILLS], FAR, FARLIT);
  } else if (band == HILLS) {
    if (first) n = make_peaks(y, s->band[TOWN], 90);
    span(0, s->bw, FAR, 128 + (yq - s->band[HILLS]) * 127 / (s->band[TOWN] - s->band[HILLS]));
    draw_peaks(y, n, s->band[HILLS], s->band[TOWN], MID, MIDLIT);
  } else if (band == TOWN) {
    if (first) {
      LONG x = 0, high = s->band[GRID] - y;
      for (n = 0; x < s->bw && n < 64; ++n) {
        houses[n].x = x;
        houses[n].w = XU(22 + rnd(40));
        houses[n].y = y + high * (rnd(4) == 0 ? 18 + rnd(20) : 42 + rnd(40)) / 100;
        houses[n].seed = seed;
        x += houses[n].w + XU(rnd(9));
      }
    }
    span(0, s->bw, MID, 128 + (yq - s->band[TOWN]) * 127 / (s->band[GRID] - s->band[TOWN]));
    draw_town(y, n, s->band[GRID]);
  } else {
    span(0, s->bw, FLOOR, (yq - s->band[GRID]) * 255 / (s->h - s->band[GRID]));
    draw_floor(y - s->band[GRID]);
  }
}

/* ---- 2: after Shadow of the Beast: strips of cloud and grass, two moons, old trees ---- */

enum { B_SKY = 4, B_CLOUD, B_MOON, B_MOUNT, B_LIT, B_HILL, B_GRASS, B_BLADE };
static const struct Ramp beast_ramps[] = {
    {12, {0x120A10, 0x38202A, 0x6A4038, 0xA06C4C, 0xE0A870}},  /* bark */
    {12, {0x0C1C14, 0x1E4A28, 0x3C7A34, 0x78AC44, 0xC8E070}},  /* leaves */
    {12, {0x1C1C2C, 0x44465C, 0x74788E, 0xA8ACB8, 0xE4E4E0}},  /* stone */
    {12, {0x14300C, 0x2C5C18, 0x54902A, 0x8CC444, 0xD0F080}},  /* grass */
    {48, {0x202858, 0x4A4684, 0x946494, 0xE88C7C, 0xFFD494}},  /* SKY */
    {20, {0x5C5288, 0x8C709C, 0xC492A8, 0xF0C0B4, 0xFFF0DC}},  /* CLOUD */
    {14, {0x9C8CA8, 0xC0B4C0, 0xDCD4D4, 0xF4F0E8, 0xFFFFFF}},  /* MOON */
    {18, {0x3C3C6C, 0x504C7C, 0x6C608C, 0x8C789C, 0xB098A8}},  /* MOUNT */
    {12, {0xF0C0B0, 0xD0A0A8, 0xAC88A0, 0x8A7498, 0x6C608C}},  /* LIT */
    {18, {0x4C7454, 0x3E6A48, 0x305C3C, 0x244C30, 0x183C26}},  /* HILL */
    {28, {0x7CA83C, 0x5C8C30, 0x407024, 0x2A541C, 0x183814}},  /* GRASS */
    {14, {0x1C4414, 0x386C20, 0x60982E, 0x98C848, 0xDCF488}},  /* BLADE */
};
static const WORD beast_tops[] = {0, 72, 128, 170, 200, 220, 440, 560, 640, 668, 704, 748, 800, 862, 936, 1024};
static const UWORD beast_speeds[] = {8600, 6200, 4300, 2900, 1900, 250, 900, 1800, 2700, 3400, 4300, 5500, 6900, 8800, 11200};
static ULONG npeaks;
static void beast_row(ULONG band, LONG y, ULONG first) {
  if (band < 7) fill_to(B_SKY, 560);
  if (band < 5) {
    clouds(y, first, 6 + band, 290 - band * 36, B_CLOUD, 40, 250);
  } else if (band == 5) {
    LONG cx = S->bw * 5 / 8, cy = YU(322), r = YU(84), rx = XU(84), d = y - cy;
    ULONG i;
    ellipse(cx, cy, rx, r, y, B_MOON, 200 - 90 * d / r);
    for (i = 0; i < 7; ++i) {
      static const BYTE crater[7][3] = {{-40, -24, 15}, {14, -42, 10}, {30, 6, 19}, {-14, 22, 12}, {-50, 24, 8}, {8, 54, 11}, {48, -28, 8}};
      ellipse(cx + XU(crater[i][0]), cy + YU(crater[i][1]), XU(crater[i][2]), YU(crater[i][2]) + 1, y, B_MOON, 70 - 40 * d / r);
    }
    ellipse(S->bw / 5, YU(268), XU(26), YU(26), y, B_MOON, 190 - (y - YU(268)) * 120 / YU(26));
  } else if (band == 6) {
    if (first) npeaks = make_peaks(band_y0, band_y1, 190);
    draw_peaks(y, npeaks, band_y0, band_y1, B_MOUNT, B_LIT);
  } else if (band == 7) {
    fill(B_MOUNT, 128, 255);
    if (first) {
      make_ridge(0, band_y0 + YU(6), band_y1 - YU(30), ROLLING, 0);
      make_ridge(1, band_y0 + YU(36), band_y1, ROLLING, 0);
    }
    draw_ridge(0, y, 0, B_HILL, 0);
    draw_ridge(0, y, YU(6), B_HILL, 40 + band_t / 4);
    draw_ridge(1, y, 0, B_HILL, 60);
    draw_ridge(1, y, YU(6), B_HILL, 120 + band_t / 3);
  } else {
    LONG n = band - 8;
    ground(y, first, B_GRASS, 20 + n * 14, 120 + n * 18, 10 - n, B_BLADE, 46 - n * 4);
  }
}
static void beast_image(ULONG n) {
  ULONG i;
  if (n == 0) { /* an old tree, 420 x 640 */
    o_leaves(210, 120, 180, 90, 26, 42, 1, 0, 6);
    for (i = 0; i < 5; ++i) o_limb(150 + i * 30, 630, 190 + i * 10, 540, 26, 34, 0, 1, 7); /* roots */
    o_limb(205, 625, 185, 420, 88, 58, 0, 1, 10);
    o_limb(185, 430, 225, 260, 60, 44, 0, 1, 10);
    o_limb(220, 300, 110, 150, 32, 12, 0, 1, 9);
    o_limb(190, 400, 70, 290, 26, 8, 0, 1, 9);
    o_limb(224, 280, 320, 140, 34, 12, 0, 1, 9);
    o_limb(214, 350, 350, 270, 24, 7, 0, 1, 9);
    o_limb(222, 280, 215, 110, 30, 10, 0, 1, 9);
    o_ball(196, 470, 15, 24, 0, 4, 0);
    o_leaves(110, 150, 100, 56, 20, 34, 1, 1, 9);
    o_leaves(310, 140, 100, 56, 20, 34, 1, 1, 9);
    o_leaves(210, 86, 120, 60, 26, 36, 1, 2, 11);
    o_leaves(62, 290, 52, 26, 9, 22, 1, 1, 9);
    o_leaves(360, 264, 52, 26, 9, 22, 1, 1, 9);
    o_grass(130, 310, 639, 46, 3, 2, 9);
  } else { /* stones, 300 x 150 */
    o_stone(96, 104, 76, 62, 2, 1, 10);
    o_stone(206, 118, 62, 44, 2, 1, 9);
    o_stone(150, 128, 44, 30, 2, 2, 11);
    o_grass(4, 292, 149, 70, 3, 1, 10);
  }
}

/* ---- 3: after The Great Giana Sisters: blue sky, bricks and gems ---- */

enum { G_SKY = 4, G_CLOUD, G_FAR, G_NEAR, G_BUSH, G_PATH, G_BRICK };
static const struct Ramp gem_ramps[] = {
    {12, {0x4C1408, 0x8C2C10, 0xC85420, 0xF08C40, 0xFFD090}},  /* brick */
    {12, {0x10307C, 0x1C6CC8, 0x38B4F0, 0x90ECFF, 0xFFFFFF}},  /* gem */
    {12, {0x0C3C10, 0x187020, 0x34A830, 0x80DC50, 0xE0FFA0}},  /* leaf */
    {12, {0x7C0C28, 0xC82040, 0xF85C70, 0xFFB0B0, 0xFFFFF0}},  /* toadstool */
    {44, {0x2454D8, 0x3C84F0, 0x64B0FC, 0x98D8FF, 0xE0FCFF}},  /* SKY */
    {20, {0x94BCF0, 0xB4D4F8, 0xD4E8FF, 0xF0F8FF, 0xFFFFFF}},  /* CLOUD */
    {20, {0xB0E8D0, 0x84D0B4, 0x5CB898, 0x40A080, 0x30886C}},  /* FAR */
    {24, {0xB8F060, 0x7CD040, 0x48AC34, 0x289030, 0x14742C}},  /* NEAR */
    {20, {0xC0F870, 0x68C83C, 0x2C9C2C, 0x147424, 0x08501C}},  /* BUSH */
    {20, {0xFFF0B0, 0xF8D880, 0xE8B858, 0xD09840, 0xB07830}},  /* PATH */
    {24, {0x4C1408, 0x88300C, 0xC0501C, 0xE88038, 0xFFC880}},  /* BRICK */
};
static const WORD gem_tops[] = {0, 200, 360, 560, 770, 850, 874, 908, 956, 1024};
static const UWORD gem_speeds[] = {1000, 550, 1200, 2600, 4200, 5200, 6000, 7000, 8400};
static void striped_hill(ULONG k, LONG y, ULONG ramp) { /* stripes follow the top of the hill */
  LONG i;
  draw_ridge(k, y, 0, ramp, 0);
  for (i = 1; i < 8; ++i) draw_ridge(k, y, YU(i * 22 - 14), ramp, (i & 1 ? 70 : 105) + i * 14);
}
static void gem_row(ULONG band, LONG y, ULONG first) {
  ULONG i;
  if (band < 3) fill_to(G_SKY, 600);
  if (band == 0) {
    clouds(y, first, 5, 300, G_CLOUD, 20, 255);
  } else if (band == 1) {
    clouds(y, first, 6, 170, G_CLOUD, 0, 200);
  } else if (band == 2) {
    if (first) make_ridge(0, band_y0 + YU(10), band_y1 - YU(40), ROLLING, 0);
    striped_hill(0, y, G_FAR);
  } else if (band == 3) {
    fill(G_FAR, 200, 255);
    if (first) make_ridge(0, band_y0 + YU(8), band_y1 - YU(60), ROLLING, 0);
    striped_hill(0, y, G_NEAR);
  } else if (band == 4) {
    fill(G_NEAR, 220, 255);
    if (first) make_ridge(0, band_y0, band_y1, LUMPS, 26);
    for (i = 0; i < 4; ++i) draw_ridge(0, y, YU(i * 9), G_BUSH, i * 50 + band_t / 3);
  } else if (band < 8) {
    ground(y, first, G_PATH, 20 + (band - 5) * 60, 80 + (band - 5) * 60, 8, G_BUSH, 0);
    if (band == 5 && y - band_y0 < YU(7)) fill(G_BUSH, 60, 60);
  } else {
    bricks(y, 22, 62, G_BRICK, 160, 30);
  }
}
static void o_gem(LONG cx, LONG cy, LONG r) {
  LONG i;
  for (i = -r; i < r; ++i) { /* four facets */
    LONG w = i < -r / 3 ? r + (i + r / 3) * 3 / 4 : (r - i) * 3 / 4, y = YU(cy) + YU(i), y1 = YU(cy) + YU(i + 1);
    for (; y < y1; ++y) {
      put_run(XU(cx - w), XU(cx - w / 3), y, 1, i < -r / 3 ? 170 : 130, i < -r / 3 ? 150 : 100);
      put_run(XU(cx - w / 3), XU(cx + w / 3), y, 1, i < -r / 3 ? 186 : 90, i < -r / 3 ? 186 : 70);
      put_run(XU(cx + w / 3), XU(cx + w), y, 1, i < -r / 3 ? 110 : 50, i < -r / 3 ? 90 : 20);
    }
  }
}
static void gem_image(ULONG n) {
  LONG i;
  if (n == 0) { /* bricks in the air with gems on top, 320 x 150 */
    for (i = 0; i < 3; ++i) o_gem(64 + i * 96, 34, 28);
    for (i = 0; i < 5; ++i) o_bevel(i * 64, 78, i * 64 + 62, 112, 0, 6);
    for (i = 0; i < 6; ++i) o_bevel(i * 64 - 32 < 0 ? 0 : i * 64 - 32, 114, i * 64 + 30 > 318 ? 318 : i * 64 + 30, 148, 0, 5);
  } else { /* a toadstool, 190 x 210 */
    o_limb(95, 205, 95, 90, 62, 44, 3, 7, 11);
    o_ball(95, 84, 92, 78, 3, 0, 6);
    o_box(0, 112, 190, 168, 3, 0, 0);
    { /* cut the cap flat: the lower half goes, and the stem is drawn again */
      LONG y;
      for (y = YU(100); y < O.h; ++y) fill_bytes(O.p + y * O.w, O.w, 0, 0);
    }
    o_ball(95, 100, 90, 12, 3, 8, 5);
    o_limb(95, 206, 95, 104, 60, 42, 3, 7, 11);
    o_ball(60, 50, 20, 16, 3, 9, 11);
    o_ball(120, 40, 24, 18, 3, 9, 11);
    o_ball(150, 78, 15, 13, 3, 8, 11);
    o_ball(28, 82, 12, 12, 3, 9, 11);
    o_ball(92, 82, 16, 12, 3, 9, 11);
    o_ball(78, 150, 5, 11, 3, 0, 0);
    o_ball(108, 150, 5, 11, 3, 0, 0);
    o_grass(30, 165, 209, 34, 2, 2, 10);
  }
}

/* ---- 4: after Lionheart: a swamp at dusk, giant trees and ruins ---- */

enum { L_SKY = 4, L_SUN, L_MIST, L_WOOD, L_DARK, L_WATER, L_GLINT, L_BANK, L_BLADE };
static const struct Ramp lion_ramps[] = {
    {12, {0x10080C, 0x2C1818, 0x583420, 0x946030, 0xF0B050}},  /* bark */
    {12, {0x0C1408, 0x283410, 0x54601C, 0x8C9430, 0xDCD860}},  /* moss */
    {12, {0x20181C, 0x54403C, 0x907054, 0xCCA46C, 0xFFE4A0}},  /* stone */
    {12, {0x080C08, 0x182010, 0x304018, 0x586828, 0xA0A848}},  /* reed */
    {52, {0x241848, 0x702C60, 0xD04C40, 0xFF9C3C, 0xFFF0A0}},  /* SKY */
    {12, {0xFFF8D0, 0xFFF0B0, 0xFFE490, 0xFFD070, 0xFFB850}},  /* SUN */
    {16, {0xE08C44, 0xC87440, 0xB0603C, 0x985038, 0x804434}},  /* MIST */
    {16, {0x985038, 0x7C4030, 0x60302C, 0x482428, 0x381C24}},  /* WOOD */
    {14, {0x482428, 0x381C22, 0x28141C, 0x1C1018, 0x140C14}},  /* DARK */
    {34, {0xF0A850, 0xC06840, 0x7C3C4C, 0x402448, 0x20183C}},  /* WATER */
    {12, {0xC06840, 0xE08848, 0xFFB054, 0xFFD880, 0xFFFFD0}},  /* GLINT */
    {22, {0x6C7028, 0x485020, 0x30381C, 0x202818, 0x141C14}},  /* BANK */
    {12, {0x202C10, 0x3C4818, 0x687024, 0xA0A038, 0xE8E070}},  /* BLADE */
};
static const WORD lion_tops[] = {0, 130, 400, 500, 580, 660, 682, 710, 746, 792, 846, 884, 934, 1024};
static const UWORD lion_speeds[] = {1300, 200, 800, 1700, 3000, 3300, 3700, 4300, 5100, 6100, 7300, 8800, 10800};
static void lion_row(ULONG band, LONG y, ULONG first) {
  ULONG i;
  if (band < 3) fill_to(L_SKY, 500);
  if (band == 0) {
    clouds(y, first, 7, 330, L_SKY, 90, 150);
  } else if (band == 1) {
    LONG cy = YU(330), r = YU(62);
    ellipse(S->bw / 2, cy, XU(62), r, y, L_SUN, 128 + 127 * (y - cy) / r);
    if (first) dots(y, 1, 16, 90, 3, L_SKY);
    for (i = 0; i < nitems; ++i) { /* thin clouds */
      LONG d = y - items[i].y;
      if (d >= 0 && d < items[i].h) span(items[i].x, items[i].x + items[i].w, L_SKY, yq * 255 / YU(500) - 45);
    }
  } else if (band == 2) {
    if (first) {
      make_ridge(0, band_y0 + YU(4), band_y1 - YU(30), SPIKES, 46);
      make_ridge(1, band_y0 + YU(34), band_y1, LUMPS, 22);
    }
    draw_ridge(0, y, 0, L_MIST, 20 + band_t / 4);
    draw_ridge(1, y, 0, L_MIST, 110 + band_t / 2);
  } else if (band == 3) {
    fill(L_MIST, 200, 120);
    if (first) make_ridge(0, band_y0, band_y1, LUMPS, 24);
    draw_ridge(0, y, 0, L_WOOD, 50);
    draw_ridge(0, y, YU(7), L_WOOD, 90 + band_t / 2);
  } else if (band == 4) {
    fill(L_WOOD, 230, 120);
    if (first) make_ridge(0, band_y0, band_y1 - YU(14), SPIKES, 38);
    draw_ridge(0, y, 0, L_DARK, 60 + band_t / 2);
    if (y > band_y1 - YU(7)) fill(L_GLINT, 255, 255);
  } else if (band < 10) {
    LONG n = band - 5, level = (yq - YU(660)) * 255 / (YU(846) - YU(660));
    span(0, S->bw, L_WATER, level);
    for (i = 0; i < 9; ++i) { /* light on the ripples, most of it below the sun */
      LONG x = i < 5 ? S->bw / 2 + (LONG)rnd(XU(200)) - XU(100) : (LONG)rnd(S->bw), w = XU(8 + n * 5 + rnd(20));
      if (rnd(3) == 0) span(x, x + w, L_GLINT, 250 - level * 3 / 4 - (i < 5 ? 0 : 60));
    }
  } else {
    LONG n = band - 10;
    ground(y, first, L_BANK, n * 50, 70 + n * 60, 8, L_BLADE, 34 - n * 6);
  }
}
static void lion_image(ULONG n) {
  LONG i;
  if (n == 0) { /* a giant tree, 460 x 800 */
    for (i = 0; i < 7; ++i) o_limb(20 + i * 70, 796, 150 + i * 26, 640 - (i == 3 ? 40 : 0), 30, 46, 0, 1, 8);
    o_limb(228, 740, 236, 380, 190, 132, 0, 0, 10);
    o_limb(236, 390, 220, 60, 132, 84, 0, 0, 10);
    o_limb(200, 330, 50, 190, 54, 18, 0, 1, 9);
    o_limb(262, 260, 410, 130, 50, 16, 0, 1, 9);
    o_limb(200, 180, 110, 60, 40, 14, 0, 1, 9);
    for (i = 0; i < 9; ++i) o_limb(168 + i * 16, 720 - (i * 37 & 63), 176 + i * 14, 430 + (i * 53 & 127), 5, 3, 0, 0, 2); /* bark */
    o_ball(206, 520, 30, 48, 0, 4, 0);
    o_leaves(106, 170, 52, 46, 16, 34, 1, 0, 7);
    o_leaves(352, 126, 52, 46, 16, 34, 1, 0, 8);
    o_leaves(222, 104, 140, 56, 34, 38, 1, 0, 9);
    for (i = 0; i < 9; ++i) o_limb(40 + i * 46, 110 + (i * 29 & 63), 36 + i * 46, 230 + (i * 71 & 127), 5, 3, 1, 1, 6); /* hanging moss */
    o_grass(6, 455, 799, 60, 1, 1, 8);
  } else if (n == 1) { /* a broken column, 170 x 430 */
    o_box(16, 392, 154, 428, 2, 9, 3);
    o_box(28, 366, 142, 392, 2, 10, 5);
    o_limb(85, 366, 85, 76, 92, 84, 2, 1, 11);
    for (i = 0; i < 5; ++i) o_limb(48 + i * 18, 364, 50 + i * 17, 78, 5, 5, 2, 1, 5);
    o_box(26, 52, 144, 78, 2, 11, 6);
    o_limb(40, 56, 74, 16, 30, 6, 2, 2, 10);
    o_limb(90, 56, 112, 30, 44, 8, 2, 2, 9);
    o_leaves(46, 60, 40, 22, 8, 18, 1, 1, 9);
    o_limb(40, 70, 34, 220, 9, 4, 1, 1, 8);
    o_limb(66, 70, 72, 160, 8, 3, 1, 1, 8);
    o_grass(4, 166, 429, 50, 1, 1, 9);
  } else { /* reeds, 220 x 330 */
    for (i = 0; i < 16; ++i) {
      LONG x = 20 + i * 12, tip = x + (LONG)rnd(70) - 35, y = 30 + rnd(150);
      o_limb(x, 329, tip, y, 9, 3, 3, 1, 8);
      if (i % 3 == 0) o_limb(tip, y, tip + 2, y + 52, 15, 15, 0, 2, 9);
    }
  }
}

/* ---- 5: after James Pond: under water ---- */

enum { P_SEA = 4, P_BUBBLE, P_REEF, P_NEAR, P_SAND, P_RIPPLE };
static const struct Ramp pond_ramps[] = {
    {12, {0x7C1C08, 0xD84C0C, 0xFF9018, 0xFFD040, 0xFFFFD0}},  /* fish */
    {12, {0x043424, 0x0C6834, 0x28A040, 0x74D850, 0xD8FF90}},  /* weed */
    {12, {0x4C0C4C, 0xA02070, 0xF04C88, 0xFF98A8, 0xFFE8E0}},  /* coral */
    {12, {0x081830, 0x2C4C78, 0x7098C0, 0xC0E0F4, 0xFFFFFF}},  /* white and dark */
    {64, {0xC8FFF0, 0x54E0E4, 0x1C98D0, 0x1058A4, 0x0A2C6C}},  /* SEA */
    {10, {0x60C8E8, 0x88DCF0, 0xB0ECF8, 0xD8F8FF, 0xFFFFFF}},  /* BUBBLE */
    {18, {0x3C80C0, 0x2C6CB0, 0x205898, 0x184880, 0x103868}},  /* REEF */
    {20, {0x8C58A0, 0x5C4890, 0x383C78, 0x202C5C, 0x142044}},  /* NEAR */
    {32, {0x80A898, 0xB0B88C, 0xE0D094, 0xF4E0A4, 0xFFF4C8}},  /* SAND */
    {14, {0x5C8888, 0x909C80, 0xC0B078, 0xE8D090, 0xFFF8D8}},  /* RIPPLE */
};
static const WORD pond_tops[] = {0, 34, 480, 600, 720, 746, 780, 826, 884, 952, 1024};
static const UWORD pond_speeds[] = {3600, 450, 1300, 2700, 3900, 4700, 5700, 7000, 8600, 10600};
static void pond_row(ULONG band, LONG y, ULONG first) {
  ULONG i;
  LONG level = yq * 255 / YU(720);
  if (band < 3) span(0, S->bw, P_SEA, level);
  if (band == 0) {
    if (first) make_ridge(0, band_y0, band_y1 - 1, ROLLING, 0);
    draw_ridge(0, y, 0, P_SEA, 30 + level);
    draw_ridge(0, y, YU(12), P_SEA, 10 + level);
  } else if (band == 1) {
    for (i = 0; i < 7; ++i) { /* light from above, in slanting shafts that fade */
      LONG x = i * S->bw / 7 + XU((LONG)(i * 37 & 63)) - (y - band_y0) * (xu >> 8) / (yu >> 8) * 2 / 5, w = XU(26 + (i * 29 & 31)) + (y - band_y0) / 12;
      LONG lift = 34 - 34 * (y - band_y0) / (band_y1 - band_y0);
      span(x, x + w, P_SEA, level - lift);
      span(x + w / 4, x + w * 3 / 4, P_SEA, level - lift * 3 / 2);
    }
    if (first) {
      nitems = 46;
      for (i = 0; i < nitems; ++i) { /* columns of bubbles */
        items[i].x = (i / 8 * 2 + 1) * S->bw / 12 + XU((LONG)rnd(36)) - XU(18);
        items[i].y = band_y0 + YU(20 + rnd(410));
        items[i].h = YU(3 + rnd(8)) + 1;
        items[i].w = items[i].h * (xu >> 8) / (yu >> 8) + 1;
      }
    }
    for (i = 0; i < nitems; ++i) {
      LONG d = y - items[i].y;
      ellipse(items[i].x, items[i].y, items[i].w, items[i].h, y, P_BUBBLE, 120 - 110 * d / items[i].h);
      ellipse(items[i].x, items[i].y, items[i].w * 2 / 3, items[i].h * 2 / 3, y, P_SEA, level - 20);
      if (d == -items[i].h / 2) span(items[i].x - items[i].w / 2, items[i].x, P_BUBBLE, 255);
    }
  } else if (band == 2) {
    if (first) {
      make_ridge(0, band_y0, band_y1 - YU(20), ROLLING, 0);
      make_ridge(1, band_y0 + YU(40), band_y1, LUMPS, 20);
    }
    draw_ridge(0, y, 0, P_REEF, 20 + band_t / 3);
    draw_ridge(1, y, 0, P_REEF, 90 + band_t / 2);
  } else if (band == 3) {
    fill(P_REEF, 217, 255);
    if (first) {
      make_ridge(0, band_y0, band_y1, LUMPS, 17);
      make_ridge(1, band_y0 + YU(30), band_y1 + YU(20), SPIKES, 50);
    }
    draw_ridge(0, y, 0, P_NEAR, 0);
    draw_ridge(0, y, YU(8), P_NEAR, 60 + band_t / 3);
    draw_ridge(1, y, 0, P_NEAR, 130 + band_t / 3);
  } else {
    LONG n = band - 4, wave = 0;
    fill(P_SAND, n * 30, n * 30 + 70);
    if (first) make_ridge(0, band_y0 + 1, band_y1 - 1, ROLLING, 0);
    for (; wave < 3; ++wave) { /* ripples in the sand */
      draw_ridge(0, y, YU((8 + n * 4) * wave), P_RIPPLE, 60 + n * 30);
      draw_ridge(0, y, YU((8 + n * 4) * wave + 2 + n), P_SAND, n * 30 + 70 * band_t / 255 + 20);
    }
    for (i = 0; i < 3; ++i) {
      LONG x = rnd(S->bw);
      span(x, x + XU(4 + n * 3) + 1, P_RIPPLE, 40 + rnd(215));
    }
  }
}
static void pond_image(ULONG n) {
  LONG i, k;
  if (n == 0) { /* a fish that swims to the left, 210 x 130 */
    o_limb(150, 64, 204, 22, 26, 44, 0, 2, 8);
    o_limb(150, 66, 204, 108, 26, 44, 0, 1, 7);
    o_limb(86, 30, 130, 6, 40, 14, 0, 2, 9);
    o_limb(96, 100, 126, 124, 30, 8, 0, 1, 7);
    o_ball(88, 66, 84, 46, 0, 2, 11);
    for (k = 0; k < 2; ++k) o_limb(74 + k * 46, 26 + k * 6, 74 + k * 46, 106 - k * 6, 18, 18, 3, 8, 11); /* stripes */
    o_limb(100, 74, 134, 88, 24, 8, 0, 5, 10);
    o_ball(36, 54, 15, 15, 3, 9, 11);
    o_ball(32, 55, 8, 9, 3, 0, 1);
    o_ball(30, 52, 3, 3, 3, 11, 11);
    o_limb(6, 76, 28, 82, 5, 4, 0, 0, 1);
  } else if (n == 1) { /* weed, 180 x 380 */
    for (i = 0; i < 6; ++i) {
      LONG x = 30 + i * 24, top = 20 + (i * 67 & 127);
      for (k = 0; k < 12; ++k) { /* each stalk sways */
        LONG y0 = 379 - (379 - top) * k / 12, y1 = 379 - (379 - top) * (k + 1) / 12;
        LONG a = x + isin(k * 110 + i * 200) * 16 / 256, b = x + isin((k + 1) * 110 + i * 200) * 16 / 256;
        o_limb(a, y0, b, y1, 18 - k, 17 - k, 1, 1, 8);
        o_limb(b, y1, b + (k & 1 ? 22 : -22), y1 - 20, 12, 2, 1, 2, 10);
      }
    }
  } else { /* coral, 300 x 200 */
    o_stone(150, 176, 130, 40, 2, 0, 4);
    for (i = 0; i < 7; ++i) {
      LONG x = 50 + i * 33, y = 60 + (i * 43 & 63), d = (i - 3) * 9;
      o_limb(x, 180, x + d, y, 26, 20, 2, 1, 9);
      o_ball(x + d, y, 13, 13, 2, 3, 11);
      o_limb(x + d / 2, 120, x + d / 2 + (i & 1 ? 30 : -30), y + 24, 16, 13, 2, 2, 9);
      o_ball(x + d / 2 + (i & 1 ? 30 : -30), y + 24, 9, 9, 2, 3, 11);
    }
    o_ball(84, 168, 32, 26, 0, 3, 11);
    o_ball(228, 172, 26, 20, 3, 3, 11);
  }
}

/* ---- 6: after Superfrog: a sunny wood ---- */

enum { F_SKY = 4, F_CLOUD, F_FAR, F_WOOD, F_BUSH, F_GRASS, F_DIRT };
static const struct Ramp frog_ramps[] = {
    {12, {0x341408, 0x6C3410, 0xA86020, 0xD89440, 0xFFD890}},  /* bark */
    {12, {0x083C18, 0x106C20, 0x2CA428, 0x84D838, 0xECFF80}},  /* leaf */
    {12, {0x700814, 0xC01020, 0xF83830, 0xFF8060, 0xFFD8B8}},  /* red */
    {12, {0x8C7458, 0xC0A880, 0xE8D8B0, 0xFCF4D8, 0xFFFFFF}},  /* cream */
    {36, {0x1C88E8, 0x48B0F4, 0x80D0FC, 0xB8ECFC, 0xFFFCD8}},  /* SKY */
    {18, {0xB8DCF4, 0xD0E8FC, 0xE8F4FF, 0xF8FCFF, 0xFFFFFF}},  /* CLOUD */
    {22, {0xD8F0A0, 0xB0E080, 0x88CC68, 0x64B458, 0x489C50}},  /* FAR */
    {26, {0x98D848, 0x58B038, 0x2C8C34, 0x186C30, 0x0C5028}},  /* WOOD */
    {24, {0xC8F850, 0x74D030, 0x34A428, 0x188020, 0x0C5C1C}},  /* BUSH */
    {20, {0xE0FF68, 0xA0E83C, 0x60C828, 0x38A020, 0x207C1C}},  /* GRASS */
    {26, {0xF0B868, 0xC88840, 0x9C6028, 0x744018, 0x4C280C}},  /* DIRT */
};
static const WORD frog_tops[] = {0, 210, 390, 570, 730, 846, 874, 908, 950, 1024};
static const UWORD frog_speeds[] = {800, 450, 1300, 2700, 4300, 5400, 6200, 7200, 8600};
static void frog_row(ULONG band, LONG y, ULONG first) {
  LONG i;
  if (band < 3) fill_to(F_SKY, 570);
  if (band == 0) {
    clouds(y, first, 4, 340, F_CLOUD, 30, 255);
  } else if (band == 1) {
    clouds(y, first, 6, 190, F_CLOUD, 20, 230);
  } else if (band == 2) {
    if (first) {
      make_ridge(0, band_y0 + YU(6), band_y1 - YU(50), ROLLING, 0);
      make_ridge(1, band_y0 + YU(70), band_y1 - YU(10), ROLLING, 0);
    }
    draw_ridge(0, y, 0, F_FAR, 0);
    draw_ridge(0, y, YU(8), F_FAR, 50 + band_t / 4);
    striped_hill(1, y, F_FAR);
  } else if (band == 3) { /* round trees on their trunks */
    fill(F_FAR, 190, 255);
    if (first) {
      nitems = 22;
      for (i = 0; i < (LONG)nitems; ++i) {
        items[i].x = i * S->bw / nitems + rnd(XU(30) + 1);
        items[i].h = YU(40 + rnd(24));
        items[i].w = items[i].h * (xu >> 8) / (yu >> 8);
        items[i].y = band_y0 + items[i].h + rnd(YU(24));
      }
    }
    if (y > band_y1 - YU(26)) span(0, S->bw, F_WOOD, 200);
    for (i = 0; i < (LONG)nitems; ++i) {
      const struct Item *it = &items[i];
      LONG d = y - it->y;
      if (d > 0) span(it->x - it->w / 9 - 1, it->x + it->w / 9 + 1, F_DIRT, 190);
      ellipse(it->x, it->y, it->w, it->h, y, F_WOOD, 190);
      ellipse(it->x - it->w / 10, it->y - it->h / 10, it->w * 7 / 8, it->h * 7 / 8, y, F_WOOD, 130);
      ellipse(it->x - it->w / 4, it->y - it->h / 4, it->w * 5 / 9, it->h * 5 / 9, y, F_WOOD, 70);
      ellipse(it->x - it->w / 3, it->y - it->h / 2, it->w / 4, it->h / 4, y, F_WOOD, 10);
    }
  } else if (band == 4) {
    fill(F_WOOD, 230, 255);
    if (first) {
      make_ridge(0, band_y0, band_y1 - YU(10), LUMPS, 21);
      dots(y, 1, 60, 9, 9, 2);
    }
    for (i = 0; i < 5; ++i) draw_ridge(0, y, YU(i * 11), F_BUSH, i * 42 + band_t / 4);
    for (i = 0; i < (LONG)nitems; ++i) { /* flowers */
      LONG d = y - items[i].y;
      if (d >= 0 && d < items[i].h && items[i].y > band_y0 + YU(62)) span(items[i].x, items[i].x + items[i].w, i & 1 ? 2 : 3, 190);
    }
  } else if (band < 8) {
    LONG n = band - 5;
    ground(y, first, F_GRASS, n * 40, 90 + n * 45, 7, F_GRASS, 0);
  } else { /* earth below the edge of the grass */
    fill(F_DIRT, 60, 255);
    if (first) {
      make_ridge(0, band_y0 + YU(6), band_y0 + YU(28), LUMPS, 36);
      dots(y, 1, 50, 26, 12, F_DIRT);
    }
    for (i = 0; i < (LONG)nitems; ++i) ellipse(items[i].x, items[i].y, items[i].w, items[i].h, y, F_DIRT, 40 + (items[i].seed & 63) + (y - items[i].y) * 60 / items[i].h);
    { /* grass hangs over: everything above the ridge */
      ULONG k;
      for (k = 0; k < ridge[0].n; ++k) {
        LONG a = ridge[0].x[k], b = ridge[0].x[k + 1], m = ridge[0].y[k] > ridge[0].y[k + 1] ? ridge[0].y[k] : ridge[0].y[k + 1];
        if (y <= m) span(a, b, F_GRASS, 120 + band_t * 2);
      }
    }
  }
}
static void frog_image(ULONG n) {
  LONG i;
  if (n == 0) { /* a friendly tree, 420 x 640 */
    for (i = 0; i < 4; ++i) o_limb(130 + i * 54, 636, 180 + i * 22, 560, 34, 40, 0, 2, 8);
    o_limb(210, 630, 210, 300, 108, 78, 0, 1, 11);
    o_limb(190, 400, 96, 300, 36, 20, 0, 2, 10);
    o_limb(232, 380, 330, 290, 36, 20, 0, 2, 10);
    o_ball(206, 460, 24, 34, 0, 5, 0);
    for (i = 0; i < 5; ++i) o_limb(174 + i * 17, 600 - (i * 31 & 31), 178 + i * 16, 520 - (i * 47 & 63), 5, 2, 0, 1, 3);
    o_ball(210, 240, 176, 110, 1, 0, 4);
    o_ball(92, 230, 90, 84, 1, 0, 8);
    o_ball(328, 226, 90, 84, 1, 0, 7);
    o_ball(140, 130, 104, 96, 1, 0, 10);
    o_ball(282, 128, 104, 94, 1, 0, 9);
    o_ball(208, 92, 104, 88, 1, 1, 11);
    o_ball(206, 226, 100, 78, 1, 0, 9);
    for (i = 0; i < 9; ++i) o_ball(60 + (i * 113 & 255) + (i * 7), 80 + (i * 71 & 127) + i * 8, 13, 13, 2, 2, 10); /* apples */
    o_grass(90, 330, 639, 40, 1, 3, 10);
  } else { /* a toadstool and a small one, 210 x 170 */
    o_limb(88, 166, 90, 70, 50, 36, 3, 4, 11);
    o_ball(90, 66, 84, 62, 2, 1, 9);
    {
      LONG y;
      for (y = YU(82); y < O.h; ++y) fill_bytes(O.p + y * O.w, O.w, 0, 0);
    }
    o_ball(90, 82, 82, 10, 3, 7, 3);
    o_limb(88, 168, 90, 84, 48, 34, 3, 4, 11);
    o_ball(56, 42, 17, 13, 3, 7, 11);
    o_ball(108, 28, 19, 13, 3, 7, 11);
    o_ball(140, 60, 14, 11, 3, 7, 11);
    o_ball(86, 62, 13, 9, 3, 7, 11);
    o_limb(172, 168, 172, 134, 22, 16, 3, 4, 10);
    o_ball(172, 128, 32, 20, 2, 1, 9);
    o_ball(164, 122, 7, 5, 3, 8, 11);
    o_grass(20, 205, 169, 36, 1, 2, 10);
  }
}

/* ---- 7: after Flashback: a jungle with something built in it ---- */

enum { J_SKY = 4, J_LEAF, J_FAR, J_MID, J_NEAR, J_STEEL, J_LAMP };
static const struct Ramp jungle_ramps[] = {
    {12, {0x080E14, 0x1C2C38, 0x3C5464, 0x7090A0, 0xC8E4EC}},  /* steel */
    {12, {0x041410, 0x0C3420, 0x1C6034, 0x449C4C, 0xA8E878}},  /* fern */
    {12, {0x043440, 0x0C7C88, 0x20D0D0, 0x90FFF0, 0xFFFFFF}},  /* lamp */
    {12, {0x080C08, 0x1C2818, 0x3C4C28, 0x687C38, 0xB0C060}},  /* vine */
    {48, {0x041420, 0x083844, 0x106860, 0x38A080, 0xA8E8B0}},  /* SKY */
    {18, {0x1C7044, 0x105038, 0x0A382C, 0x062420, 0x031418}},  /* LEAF */
    {22, {0x60BC90, 0x44A080, 0x2C8470, 0x1C6860, 0x145450}},  /* FAR */
    {22, {0x3C9468, 0x207458, 0x145848, 0x0C403C, 0x083030}},  /* MID */
    {22, {0x38A04C, 0x18683C, 0x0C4830, 0x083428, 0x042420}},  /* NEAR */
    {34, {0x060C14, 0x182834, 0x344C5C, 0x607C8C, 0xB0D0D8}},  /* STEEL */
    {12, {0x0C5060, 0x10909C, 0x28D8D8, 0xA0FFF0, 0xFFFFFF}},  /* LAMP */
};
static const WORD jungle_tops[] = {0, 76, 560, 700, 846, 880, 944, 1024};
static const UWORD jungle_speeds[] = {5200, 900, 2200, 4000, 5600, 6800, 8800};
static void hanging(ULONG k, LONG y, ULONG ramp, LONG level) { /* everything above the skyline */
  const struct Ridge *r = &ridge[k];
  ULONG i;
  for (i = 0; i < r->n; ++i) {
    LONG ya = r->y[i], yb = r->y[i + 1], x0 = r->x[i], x1 = r->x[i + 1];
    if (ya < y && yb < y) continue;
    if (ya < y) x0 += (y - ya) * (x1 - x0) / (yb - ya);
    else if (yb < y) x1 = x0 + (y - ya) * (x1 - x0) / (yb - ya);
    span(x0, x1 + 1, ramp, level);
  }
}
static void jungle_row(ULONG band, LONG y, ULONG first) {
  LONG i;
  if (band < 2) fill_to(J_SKY, 600);
  if (band == 0) { /* the roof of leaves */
    if (first) make_ridge(0, band_y0, band_y1, LUMPS, 30);
    fill(J_LEAF, 255, 190);
    hanging(0, y, J_LEAF, 120);
    hanging(0, y + YU(12), J_LEAF, 60);
  } else if (band == 1) { /* trunks in the mist, and lianas */
    if (first) {
      nitems = 26;
      for (i = 0; i < 26; ++i) {
        items[i].x = i * S->bw / 26 + rnd(XU(40) + 1);
        items[i].w = i < 15 ? XU(16 + rnd(26)) : 1 + XU(3);
        items[i].h = rnd(1024);
        items[i].y = i < 15 ? band_y1 : band_y0 + YU(60 + rnd(280));
      }
      make_ridge(0, band_y1 - YU(120), band_y1 - YU(20), LUMPS, 26);
      make_ridge(1, band_y0 - YU(20), band_y0 + YU(80), LUMPS, 24);
    }
    for (i = 0; i < (LONG)nitems; ++i) {
      LONG x = items[i].x + XU(isin(((y - band_y0) << 9) / S->h + items[i].h) * 10 >> 8), w = items[i].w;
      if (y >= items[i].y) continue;
      if (i < 15) w += (y - band_y0) * (y - band_y0) / S->h * w / S->h; /* wider at the foot */
      span(x - w / 2, x + w - w / 2, J_FAR, (i & 1 ? 120 : 60) + band_t / 4);
      if (i < 15) span(x - w / 2, x - w / 4, J_FAR, (i & 1 ? 70 : 10) + band_t / 4);
    }
    draw_ridge(0, y, 0, J_FAR, 130);
    draw_ridge(0, y, YU(10), J_FAR, 190);
    hanging(1, y, J_LEAF, 90);
    hanging(1, y + YU(10), J_LEAF, 190);
  } else if (band == 2) {
    fill(J_FAR, 190, 240);
    if (first) {
      make_ridge(0, band_y0, band_y1 - YU(30), LUMPS, 22);
      make_ridge(1, band_y0 + YU(40), band_y1, SPIKES, 48);
    }
    draw_ridge(0, y, 0, J_MID, 20);
    draw_ridge(0, y, YU(9), J_MID, 90);
    draw_ridge(1, y, 0, J_MID, 110 + band_t / 2);
  } else if (band == 3) {
    fill(J_MID, 230, 255);
    if (first) {
      make_ridge(0, band_y0, band_y1 - YU(20), SPIKES, 34);
      make_ridge(1, band_y0 + YU(30), band_y1, LUMPS, 24);
    }
    draw_ridge(0, y, 0, J_NEAR, 60 + band_t / 4);
    for (i = 0; i < 4; ++i) draw_ridge(1, y, YU(i * 11), J_NEAR, 10 + i * 60);
  } else if (band == 4) { /* edge of the walkway, with lamps */
    LONG n = S->bw / XU(120), d = y - band_y0;
    fill(J_STEEL, 230, 90);
    for (i = 0; i < n; ++i) {
      LONG x = i * S->bw / n;
      if (d > YU(11) && d < YU(23)) span(x + XU(20), x + XU(70), J_LAMP, 210 - (d - YU(17)) * (d - YU(17)) * 120 / (YU(6) * YU(6) + 1));
      span(x, x + XU(4) + 1, J_STEEL, 20);
    }
  } else if (band == 5) { /* grating */
    LONG n = S->bw / XU(34), h = YU(16) > 4 ? YU(16) : 4;
    fill(J_STEEL, 130, 90);
    if ((y - band_y0) % h < h / 3) {
      fill(J_STEEL, 190, 150);
    } else {
      for (i = 0; i < n; ++i) span(i * S->bw / n, i * S->bw / n + XU(22), J_STEEL, 24);
    }
  } else {
    bricks(y, 40, 230, J_STEEL, 120, 10);
  }
}
static void jungle_image(ULONG n) {
  LONG i;
  if (n == 0) { /* a pylon with vines, 180 x 720 */
    o_box(10, 680, 170, 719, 0, 8, 2);
    o_limb(90, 690, 90, 40, 96, 84, 0, 1, 10);
    for (i = 0; i < 7; ++i) {
      o_bevel(34, 50 + i * 94, 146, 76 + i * 94, 0, 6);
      o_box(76, 90 + i * 94, 104, 132 + i * 94, 2, 3, 8);
      o_box(82, 96 + i * 94, 98, 126 + i * 94, 2, 11, 9);
    }
    o_box(20, 16, 160, 50, 0, 10, 4);
    for (i = 0; i < 24; ++i) { /* a vine winds around it */
      LONG x = 90 + isin(i * 90) * 56 / 256, x1 = 90 + isin((i + 1) * 90) * 56 / 256;
      if ((i * 90 & 1023) < 760) o_limb(x, 700 - i * 27, x1, 673 - i * 27, 11, 11, 3, 1, 8);
      if (i & 1) o_ball(x, 700 - i * 27, 19, 12, 1, 2, 10);
    }
    o_leaves(90, 30, 80, 24, 12, 22, 1, 1, 8);
    o_grass(4, 176, 719, 60, 1, 1, 9);
  } else { /* ferns, 380 x 280 */
    for (i = 0; i < 9; ++i) {
      LONG k, dx = (i - 4) * 40, top = 30 + (i - 4) * (i - 4) * 9, x = 190, y = 279;
      for (k = 1; k <= 10; ++k) {
        LONG x1 = 190 + dx * k * (k + 10) / 200, y1 = 279 - (279 - top) * k * (20 - k) / 100, len = 46 - k * 4;
        o_limb(x, y, x1, y1, 8, 7, 3, 1, 7);
        o_limb(x1, y1, x1 - len, y1 + len / 3, 13, 2, 1, 1, 9);
        o_limb(x1, y1, x1 + len, y1 + len / 3, 13, 2, 1, 1, 8);
        x = x1;
        y = y1;
      }
    }
  }
}

/* ---- 8: after Project-X: stars at many speeds, a ringed planet, asteroids ---- */

enum { X_SPACE = 4, X_STAR, X_HULL, X_FLOOR, X_LAMP, X_GLOW };
static const struct Ramp space_ramps[] = {
    {12, {0x1C0834, 0x5C1C5C, 0xB04858, 0xF09858, 0xFFECB0}},  /* planet */
    {12, {0x100C10, 0x342C30, 0x685850, 0xA48C70, 0xE8D4A8}},  /* rock */
    {12, {0x180C38, 0x443878, 0x8478B8, 0xC4BCE4, 0xFFFFFF}},  /* rings */
    {12, {0x400808, 0xA01810, 0xFF4020, 0xFFB050, 0xFFFFD0}},  /* fire */
    {44, {0x020208, 0x060618, 0x0C0C30, 0x1C1454, 0x3C2080}},  /* SPACE */
    {16, {0x38386C, 0x6868A8, 0x9CA0D8, 0xD0D8FF, 0xFFFFFF}},  /* STAR */
    {32, {0x080C18, 0x1C2840, 0x3C5070, 0x7088A8, 0xC8DCF0}},  /* HULL */
    {36, {0x0C0C18, 0x2C2C40, 0x585468, 0x908C98, 0xDCD8DC}},  /* FLOOR */
    {16, {0xFF3018, 0xFF9020, 0xFFE860, 0x60F0FF, 0x3080FF}},  /* LAMP */
    {20, {0x3C2080, 0x5C2C98, 0x8C3CA0, 0xC05898, 0xF08890}},  /* GLOW */
};
static const WORD space_tops[] = {0,   72,  102, 132, 162, 192, 222, 252, 282, 312, 342, 372, 402, 432,
                                  462, 492, 522, 552, 582, 612, 640, 760, 788, 826, 878, 944, 1024};
static const UWORD space_speeds[] = {6400, 1300, 3100, 800,  4300, 1900, 600,  2600, 5200, 1000, 3600, 1500, 700,
                                     4700, 2200, 900, 3300, 1700, 2800, 1200, 3600, 4600, 5600, 6900, 8600, 10800};
static void space_row(ULONG band, LONG y, ULONG first) {
  LONG i;
  if (band == 0) {
    bricks(y, 24, 170, X_HULL, 130 - band_t / 3, 12);
    if (y >= band_y1 - YU(12)) {
      LONG n = S->bw / XU(80);
      fill(X_HULL, 20, 0);
      for (i = 0; i < n; ++i) span(i * S->bw / n, i * S->bw / n + XU(26), X_LAMP, i & 1 ? 200 : 110);
    }
  } else if (band < 20) {
    fill_to(X_SPACE, 680);
    dots(y, first, 9, 5, 5, X_STAR);
  } else if (band == 20) { /* towers of the base before the glow of the horizon */
    fill(X_GLOW, 20, 255);
    if (first) {
      LONG x = 0;
      for (nitems = 0; x < S->bw && nitems < 70; ++nitems) {
        struct Item *it = &items[nitems];
        it->x = x;
        it->w = XU(18 + rnd(50)) + 2;
        it->h = YU(rnd(4) ? 20 + rnd(40) : 60 + rnd(54));
        it->y = band_y1 - it->h;
        it->seed = rnd(32768);
        x += it->w;
      }
    }
    for (i = 0; i < (LONG)nitems; ++i) {
      const struct Item *it = &items[i];
      LONG d = y - it->y, k;
      if (d < 0) {
        if (it->h > YU(70) && d > -YU(8)) span(it->x + it->w / 2, it->x + it->w / 2 + XU(3) + 1, X_LAMP, 0);
        continue;
      }
      span(it->x, it->x + it->w, X_HULL, 40 + (it->seed & 31));
      span(it->x, it->x + XU(5) + 1, X_HULL, 130);
      if (d < YU(4) + 1) span(it->x, it->x + it->w, X_HULL, 170);
      if (d % (YU(12) + 2) < YU(4) + 1 && d > YU(8)) {
        for (k = 1; k < 5; ++k) {
          if (it->seed >> (k + d / (YU(12) + 2)) & 1) span(it->x + k * it->w / 5, it->x + k * it->w / 5 + XU(5) + 1, X_LAMP, it->seed & 64 ? 190 : 120);
        }
      }
    }
  } else { /* plates of the landing ground */
    LONG n = band - 21, count = S->bw / XU(70 + n * 36), d = y - band_y0;
    fill(X_FLOOR, 90 + n * 22, 60 + n * 18);
    if (d == 0) fill(X_FLOOR, 190 + n * 15, 190);
    if (y == band_y1 - 1) fill(X_FLOOR, 0, 0);
    for (i = 0; i < count; ++i) {
      LONG x = i * S->bw / count, w = S->bw / count;
      span(x, x + XU(3) + 1, X_FLOOR, 10);
      span(x + XU(3) + 1, x + XU(6) + 2, X_FLOOR, 200);
      if (n < 4 && i % 3 == 0 && band_t > 90 && band_t < 170) span(x + w / 3, x + w * 2 / 3, X_LAMP, i & 1 ? 60 : 180);
    }
  }
}
static void space_image(ULONG n) {
  LONG i, y;
  if (n == 0) { /* the planet, 520 x 340 */
    for (i = 0; i < 2; ++i) { /* rings: once behind it, then the lower half again in front */
      for (y = i ? YU(178) : 0; y < O.h; ++y) {
        static const WORD band_r[6] = {256, 236, 226, 200, 192, 168};
        LONG x = XU(260) + (YU(170) - y) * (xu >> 8) / (yu >> 8) * 5 / 4, dy = y - YU(170), k;
        for (k = 0; k < 6; k += 2) {
          LONG ry = YU(band_r[k]) * 3 / 16, in = YU(band_r[k + 1]) * 3 / 16, a, b = 0;
          if (dy <= -ry || dy >= ry) continue;
          a = XU(band_r[k]) * isqrt((ULONG)(ry * ry - dy * dy) << 8) / (ry << 4);
          if (dy > -in && dy < in) b = XU(band_r[k + 1]) * isqrt((ULONG)(in * in - dy * dy) << 8) / (in << 4);
          a = a * 7 / 8;
          b = b * 7 / 8;
          put_run(x - a, x - b, y, 2, 150 - k * 12, 120 - k * 12);
          put_run(x + b, x + a, y, 2, 110 - k * 12, 60);
        }
      }
      if (i == 0) {
        o_ball(260, 170, 150, 150, 0, 0, 11);
        for (y = 0; y < O.h; ++y) { /* bands of weather */
          LONG t = (y * 1024 / S->h) % 46;
          if (t < 14) {
            LONG x;
            UBYTE *p = O.p + y * O.w;
            for (x = 0; x < O.w; ++x)
              if (p[x] > SCENE_COLOUR + 1 && p[x] < SCENE_COLOUR + 12) p[x] -= 1;
          }
        }
      }
    }
  } else { /* an asteroid, 230 x 190 */
    o_ball(112, 96, 100, 80, 1, 0, 9);
    o_ball(70, 74, 62, 56, 1, 2, 10);
    o_ball(156, 116, 62, 58, 1, 0, 7);
    o_ball(112, 92, 78, 62, 1, 1, 10);
    for (i = 0; i < 9; ++i) o_ball(40 + (i * 61 & 127) + i * 4, 44 + (i * 37 & 63) + i * 6, 9 + (i * 5 & 15), 8 + (i * 5 & 11), 1, 9, 0);
  }
}

/* ---- 9: after Agony: the sea by moonlight ---- */

enum { A_SKY = 4, A_MOON, A_CLOUD, A_FAR, A_NEAR, A_SEA, A_GLINT, A_STONE };
static const struct Ramp owl_ramps[] = {
    {12, {0x0C1020, 0x243048, 0x4C5C78, 0x8898B0, 0xD8E8F4}},  /* rock */
    {12, {0x2C180C, 0x6C4420, 0xB08448, 0xE8CC90, 0xFFFFF0}},  /* feathers */
    {12, {0x1C4058, 0x4888A0, 0x88C8D4, 0xD0F4F4, 0xFFFFFF}},  /* foam */
    {12, {0x301004, 0x904010, 0xF09028, 0xFFD870, 0xFFFFE0}},  /* lit window */
    {52, {0x060820, 0x141C4C, 0x2C4480, 0x5C8CB0, 0xB8E0D8}},  /* SKY */
    {14, {0xFFFFFF, 0xF8FCF0, 0xECF4E4, 0xD0E0DC, 0xA8C4D0}},  /* MOON */
    {20, {0x101838, 0x243460, 0x4C6490, 0x88A4C0, 0xE0F0F0}},  /* CLOUD */
    {16, {0x7CA8BC, 0x5C88A4, 0x446C8C, 0x345474, 0x284460}},  /* FAR */
    {18, {0x8098B0, 0x4C6484, 0x2C4060, 0x1C2C48, 0x101C34}},  /* NEAR */
    {40, {0x88C0C8, 0x4C88A4, 0x285880, 0x163458, 0x0A1C38}},  /* SEA */
    {16, {0x4C88A4, 0x80B8C8, 0xB4E0E0, 0xE4F8F0, 0xFFFFFF}},  /* GLINT */
    {28, {0x0C1020, 0x2A3244, 0x50586C, 0x848C9C, 0xC8D0D8}},  /* STONE */
};
static const WORD owl_tops[] = {0, 64, 116, 156, 430, 540, 620, 634, 652, 676, 706, 744, 790, 850, 884, 936, 1024};
static const UWORD owl_speeds[] = {5600, 4000, 2700, 180, 900, 1900, 2200, 2500, 2900, 3400, 4000, 4700, 5600, 6800, 8200, 10200};
static void owl_row(ULONG band, LONG y, ULONG first) {
  LONG i;
  if (band < 5) fill_to(A_SKY, 560);
  if (band < 3) {
    clouds(y, first, 5 + band, 360 - band * 70, A_CLOUD, 30, 190 + band * 25);
  } else if (band == 3) {
    LONG cx = S->bw / 2, cy = YU(290), r = YU(96), sky = yq * 255 / YU(560);
    ULONG k;
    if (first) dots(y, 1, 60, 3, 3, A_SKY);
    for (k = 0; k < nitems; ++k) {
      LONG d = y - items[k].y;
      if (d >= 0 && d < items[k].h) span(items[k].x, items[k].x + items[k].w, A_MOON, 255 - items[k].seed / 2);
    }
    for (i = 3; i > 0; --i) ellipse(cx, cy, XU(96 + i * 14), YU(96 + i * 14), y, A_SKY, sky + 50 - i * 13); /* glow */
    ellipse(cx, cy, XU(96), r, y, A_MOON, 60 + 50 * (y - cy) / r);
    ellipse(cx - XU(30), cy - YU(20), XU(28), YU(20), y, A_MOON, 190);
    ellipse(cx + XU(26), cy + YU(24), XU(34), YU(22), y, A_MOON, 180);
    ellipse(cx + XU(20), cy - YU(50), XU(16), YU(11), y, A_MOON, 190);
    ellipse(cx - XU(36), cy + YU(40), XU(14), YU(10), y, A_MOON, 200);
  } else if (band == 4) {
    if (first) make_ridge(0, band_y0, band_y1, SPIKES, 13);
    draw_ridge(0, y, 0, A_FAR, 20 + band_t / 2);
    draw_ridge(0, y, YU(26), A_FAR, 70 + band_t / 2);
  } else if (band == 5) {
    fill(A_FAR, 180, 60);
    if (first) npeaks = make_peaks(band_y0, band_y1, 230);
    draw_peaks(y, npeaks, band_y0, band_y1, A_NEAR, A_NEAR);
    if (y > band_y1 - YU(5) - 1) fill(A_GLINT, 200, 255);
  } else if (band < 13) {
    LONG n = band - 6, level = (yq - YU(620)) * 255 / (YU(850) - YU(620));
    span(0, S->bw, A_SEA, level);
    if (first) make_ridge(0, band_y0, band_y1 - 1, ROLLING, 0);
    if (n > 1) { /* a wave with foam on it */
      draw_ridge(0, y, 0, A_GLINT, 60 + n * 12);
      draw_ridge(0, y, YU(n) + 1, A_SEA, level + 25);
    }
    for (i = 0; i < 9; ++i) { /* the path of the moon */
      LONG spread = XU(90 + n * 26), x = i < 6 ? S->bw / 2 + (LONG)rnd(spread) - spread / 2 : (LONG)rnd(S->bw), w = XU(6 + n * 5 + rnd(16)) + 1;
      if (rnd(2)) span(x, x + w, A_GLINT, (i < 6 ? 250 : 120) - n * 12);
    }
  } else if (band == 13) {
    bricks(y, 34, 130, A_STONE, 190, 40);
  } else {
    bricks(y, band == 14 ? 52 : 44, band == 14 ? 170 : 120, A_STONE, band == 14 ? 150 : 100, 12);
  }
}
static void owl_image(ULONG n) {
  LONG i;
  if (n == 0) { /* a rock with a tower, 400 x 560 */
    o_limb(240, 250, 236, 92, 70, 62, 0, 1, 10);
    o_box(196, 80, 280, 104, 0, 10, 5);
    for (i = 0; i < 4; ++i) o_box(196 + i * 24, 62, 208 + i * 24, 82, 0, 10, 7);
    o_limb(238, 84, 238, 8, 62, 2, 0, 0, 7);
    o_box(228, 124, 244, 152, 3, 11, 7);
    o_box(246, 184, 258, 206, 3, 9, 6);
    o_limb(120, 559, 190, 230, 150, 50, 0, 1, 9);
    o_limb(300, 559, 256, 216, 190, 84, 0, 0, 7);
    o_limb(210, 559, 226, 250, 180, 60, 0, 1, 10);
    o_limb(60, 559, 92, 400, 100, 20, 0, 1, 9);
    o_limb(350, 559, 332, 430, 90, 16, 0, 0, 6);
    for (i = 0; i < 16; ++i) o_limb(70 + i * 18, 540 - (i * 43 & 127), 84 + i * 17, 440 - (i * 61 & 127), 8, 2, 0, 0, 3); /* cracks */
    for (i = 0; i < 20; ++i) o_ball(10 + i * 20, 548 - (i * 13 & 15), 22, 12, 2, 4, 11);
  } else if (n == 1) { /* an owl that glides to the left, 300 x 170 */
    for (i = 0; i < 8; ++i) o_limb(140 + i * 5, 92, 176 + i * 13, 16 + i * 7, 20, 12, 1, 0, 5); /* far wing */
    for (i = 0; i < 6; ++i) o_limb(200, 104, 276 - (i & 1) * 8, 88 + i * 9, 18, 13, 1, i & 1 ? 1 : 2, i & 1 ? 6 : 8); /* tail */
    o_ball(142, 104, 82, 31, 1, 2, 11);
    for (i = 0; i < 9; ++i) o_ball(104 + i * 11, 112 + (i % 3) * 5, 4, 3, 1, 2, 4);
    for (i = 0; i < 10; ++i) o_limb(112 + i * 7, 92, 66 + i * 21, 6 + i * i, 20, 14, 1, i & 1 ? 1 : 3, i & 1 ? 7 : 10); /* near wing */
    o_limb(104, 94, 62, 12, 26, 10, 1, 4, 11);
    o_ball(62, 92, 42, 37, 1, 3, 10);
    o_ball(44, 88, 20, 23, 1, 8, 11); /* face */
    o_ball(66, 90, 18, 21, 1, 7, 11);
    o_limb(74, 64, 86, 46, 13, 3, 1, 2, 8);
    o_ball(41, 86, 10, 11, 3, 5, 8);
    o_ball(64, 88, 10, 11, 3, 5, 8);
    o_ball(40, 86, 5, 6, 0, 0, 0);
    o_ball(62, 88, 5, 6, 0, 0, 0);
    o_limb(51, 92, 47, 110, 11, 3, 3, 2, 6);
  } else { /* a wet rock with spray, 300 x 170 */
    o_stone(120, 124, 104, 74, 0, 0, 8);
    o_stone(214, 138, 70, 46, 0, 0, 7);
    for (i = 0; i < 18; ++i) o_ball(8 + i * 17, 156 - (i * 29 & 31), 16 + (i & 7), 12, 2, 5, 11);
    for (i = 0; i < 22; ++i) o_ball(20 + (i * 97 & 255), 20 + (i * 53 & 127), 4, 4, 2, 9, 11);
  }
}

/* ---- the list, in the order of the number keys ---- */

#define RAMPS(r) r, sizeof r / sizeof r[0]
static const struct Backdrop backdrops[] = {
    {"NEON CITY", "", RAMPS(neon_ramps), neon_tops, neon_speeds, neon_row, 0, {{0}}, {{0}}},
    {"TWO MOONS", "A TRIBUTE TO SHADOW OF THE BEAST", RAMPS(beast_ramps), beast_tops, beast_speeds, beast_row, beast_image,
     {{420, 640}, {300, 150}},
     {{5, 0, 226, 6900, 2, 30, 0}, {6, 0, 190, 5500, 2, 150, 0}, {1, 1, 890, 14500, 3, 90, 0}}},
    {"GEM LAND", "A TRIBUTE TO THE GREAT GIANA SISTERS", RAMPS(gem_ramps), gem_tops, gem_speeds, gem_row, gem_image,
     {{320, 150}, {190, 210}},
     {{5, 0, 430, 5200, 2, 60, 0}, {6, 1, 668, 5600, 2, 140, 0}, {7, 0, 250, 3800, 2, 190, 0}}},
    {"ANCIENT SWAMP", "A TRIBUTE TO LIONHEART", RAMPS(lion_ramps), lion_tops, lion_speeds, lion_row, lion_image,
     {{460, 800}, {170, 430}, {220, 330}},
     {{5, 0, 88, 7300, 2, 40, 0}, {6, 1, 438, 6700, 2, 170, 0}, {1, 2, 740, 14000, 3, 120, 0}}},
    {"CORAL REEF", "A TRIBUTE TO JAMES POND", RAMPS(pond_ramps), pond_tops, pond_speeds, pond_row, pond_image,
     {{210, 130}, {180, 380}, {300, 200}},
     {{5, 0, 200, 7600, 1, 90, 40}, {6, 0, 440, 5000, 1, 30, 60}, {7, 1, 480, 5700, 1, 180, 0}, {1, 2, 850, 13500, 3, 140, 0}}},
    {"SUNNY WOOD", "A TRIBUTE TO SUPERFROG", RAMPS(frog_ramps), frog_tops, frog_speeds, frog_row, frog_image,
     {{420, 640}, {210, 170}},
     {{6, 0, 240, 5400, 2, 40, 0}, {5, 1, 730, 6200, 2, 150, 0}, {1, 1, 862, 12500, 3, 200, 0}}},
    {"LOST JUNGLE", "A TRIBUTE TO FLASHBACK", RAMPS(jungle_ramps), jungle_tops, jungle_speeds, jungle_row, jungle_image,
     {{180, 720}, {380, 280}},
     {{5, 0, 142, 5600, 2, 50, 0}, {6, 0, 142, 5600, 2, 178, 0}, {1, 1, 776, 14000, 3, 100, 0}}},
    {"DEEP SPACE", "A TRIBUTE TO PROJECT-X", RAMPS(space_ramps), space_tops, space_speeds, space_row, space_image,
     {{520, 340}, {230, 190}},
     {{7, 0, 150, 420, 2, 80, 0}, {6, 1, 250, 3100, 1, 20, 30}, {5, 1, 470, 6000, 2, 130, 50}, {1, 1, 640, 15000, 3, 200, 30}}},
    {"MOONLIT SEA", "A TRIBUTE TO AGONY", RAMPS(owl_ramps), owl_tops, owl_speeds, owl_row, owl_image,
     {{400, 560}, {300, 170}, {300, 170}},
     {{6, 0, 246, 4700, 2, 60, 0}, {5, 1, 200, 6500, 2, 190, 50}, {1, 2, 868, 14000, 3, 140, 0}}},
};
#define NBACKDROPS (sizeof backdrops / sizeof backdrops[0])
