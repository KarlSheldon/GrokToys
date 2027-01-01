/* AAABoing: the 1984 Boing ball for the AAA/Nyx chipset.
 *
 * It works the way the original did, with little to do for the CPU:
 *  - The picture is drawn once for each display mode. Monica's line scroll then moves
 *    every row by itself, which gives the parallax and the perspective of the floor.
 *  - The ball is a sprite that never changes. It turns by cycling its colours.
 *  - Mary plays the bounce from 16-bit samples that already contain the echoes.
 * A vertical blank server runs all motion, so the demo keeps moving while the main
 * program draws the picture for the next mode.
 *
 * Rebuild with guest/build.sh.
 */
#include "assets.h"

typedef unsigned char UBYTE;
typedef signed char BYTE;
typedef unsigned short UWORD;
typedef short WORD;
typedef unsigned long ULONG;
typedef long LONG;

#define REG(a) (*(volatile ULONG *)(0x00DFF000UL + (a)))
#define BPLPT(i) REG((i) < 6 ? 0x3E0 + (i) * 4 : 0x5D8 + ((i) - 6) * 4)
#define DIWSTRT REG(0x3C4)
#define DIWSTOP REG(0x3C8)
#define BPLSTRIDE REG(0x3CC)
#define BPLSIZE REG(0x3D8)
#define BPLLINE REG(0x3DC)
#define AAAFEATURES REG(0x484)
#define MONITORID REG(0x488)
#define MARYCON REG(0x490)
#define BPLCON REG(0x504)
#define CLUT(i) REG(0xC00 + (i) * 4)
#define AUD(ch, r) REG(0x4A0 + ((ch) - 4) * 0x18 + (r)) /* 0 LC, 4 LEN, 8 PER, C VOL, 14 CTL */
#define SPR(n, r) REG(0x600 + (n) * 16 + (r))          /* 0 pointer, 4 position, 8 size, C stride */
#define SPRCPT REG(0x680)
#define CON_SCROLL_WRAP_SPRITES_LINES 0xF000UL

/* Chip RAM above 2 MB: the CPU sees it at $80000000, the chips at $200000. The
 * system does not manage it. */
#define HIGH 0x80000000UL
#define HIGH_SIZE 0x00E00000UL
#define DMA(p) ((ULONG)(p) - HIGH + 0x200000UL)
#define ARENA_SIZE 0x00510000UL /* one picture; there are two */
#define TEXT_SIZE 0x00098000UL  /* one scroll text; there are three */
#define ECHO_LEN 62000

extern ULONG lib_call(void *base, LONG offset, const ULONG *regs);
extern void vblank_entry(void);
extern const UBYTE assets[];
#define SysBase (*(void **)4)
#define CALL(base, off, ...) lib_call((base), (off), (const ULONG[8]){__VA_ARGS__})

/* ---- display modes ---- */

static const struct Size {
  UWORD w, h;
  UBYTE font, xrep; /* font height in lines; text pixels are repeated xrep times */
  char name[12];
} sizes[] = {
    {320, 256, 16, 1, "320X256"},  {640, 256, 16, 2, "640X256"},   {640, 512, 32, 1, "640X512"},
    {720, 576, 32, 1, "720X576"},  {800, 600, 32, 1, "800X600"},   {1024, 768, 48, 1, "1024X768"},
    {1280, 1024, 64, 1, "1280X1024"},
};
#define NSIZES 7

enum { PLANAR, HAM10, CHUNKY8, RGB16, RGB24, PACKLUT, NFORMATS };
static const struct Format {
  UBYTE mode, planes; /* BPLCON mode and plane count */
  UBYTE bits;         /* memory bits for one pixel in one plane */
  const char *name;
} formats[NFORMATS] = {
    {7, 8, 1, "256 COLOURS, NYX BITPLANES"},
    {1, 10, 1, "HAM10, 24-BIT HOLD AND MODIFY"},
    {2, 8, 8, "256 COLOURS, CHUNKY"},
    {3, 0, 16, "HIGH COLOUR, 16-BIT CHUNKY"},
    {4, 0, 8, "FULL COLOUR, 24-BIT HYBRID"},
    {5, 0, 0, "256 COLOURS, PACKLUT COMPRESSED"},
};

/* ---- colours: every material is a ramp from level 0 to 255 ---- */

enum { SKY, SUN, CLOUD, STAR, FAR, FARLIT, MID, MIDLIT, CITY, WINDOW, FLOOR, NEON, CYAN, NRAMPS };
#define STOPS 5
static const struct {
  UBYTE n; /* entries in the 256 colour palette */
  ULONG c[STOPS];
} ramps[NRAMPS] = {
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
static ULONG rgb[NRAMPS][256];
static UBYTE ramp_base[NRAMPS];
static ULONG clut[256];

static ULONG blend(ULONG a, ULONG b, ULONG t) { /* t: 0..256 */
  ULONG rb = ((a & 0xFF00FF) * (256 - t) + (b & 0xFF00FF) * t) >> 8 & 0xFF00FF;
  ULONG g = ((a & 0x00FF00) * (256 - t) + (b & 0x00FF00) * t) >> 8 & 0x00FF00;
  return rb | g;
}

static void make_colours(void) {
  ULONG r, i, next = 1;
  for (r = 0; r < NRAMPS; ++r) {
    for (i = 0; i < 256; ++i) {
      ULONG p = i * (STOPS - 1) * 257 / 255; /* 8.8 position among the stops */
      ULONG k = p >> 8;
      if (k > STOPS - 2) k = STOPS - 2;
      p -= k << 8;
      rgb[r][i] = blend(ramps[r].c[k], ramps[r].c[k + 1], p > 256 ? 256 : p);
    }
    ramp_base[r] = next;
    for (i = 0; i < ramps[r].n; ++i) clut[next++] = rgb[r][i * 255 / (ramps[r].n - 1)];
  }
}

/* ---- scene ---- */

enum { CLOUDS, SUNSET, PEAKS, HILLS, TOWN, NBANDS }; /* rows with one scroll speed each */
static const WORD band_top[NBANDS + 1] = {0, 92, 400, 478, 556, 640}; /* in 1/1024 of the height */
static const ULONG band_speed[NBANDS] = {2600, 500, 1500, 3200, 6400}; /* 1/65536 display widths a frame, /16 */
#define HORIZON 640
#define GLOW_ROWS 16 /* ready-made rows for the lines across the floor, by brightness */
#define GROUND 926

struct Scene {
  const struct Size *size;
  const struct Format *format;
  UWORD w, h, bw, rows; /* display, and bitmap with its extra rows */
  ULONG stride, plane;  /* bytes from row to row and from plane to plane */
  UBYTE *bits;
  ULONG *lines[2]; /* BPLLINE tables */
  UWORD band[NBANDS + 1];
  UWORD glow; /* first ready-made row */
  /* For every floor row: spacing of the grid, where the middle of the display is
   * in the grid, distance, and how thick a line across is at that distance. */
  UWORD spacing[400], middle[400], dist[400], thick[400];
  UBYTE *ball, *shadow, *text;
  UWORD ballw, ballh, shadoww, shadowh;
  UWORD textw, texth;
};
static struct Scene scenes[2];
static struct Scene *volatile current;

/* ---- keys: a press also interrupts the drawing of a picture ---- */

static UBYTE *window;
static ULONG size, format, quit; /* what the user wants */

static void read_keys(void) {
  UBYTE *port, *msg;
  if (!window) return;
  port = *(UBYTE **)(window + 86);
  while ((msg = (UBYTE *)CALL(SysBase, -372, 0, 0, 0, 0, (ULONG)port))) {
    ULONG is_key = *(ULONG *)(msg + 20) == 0x400, key = *(UWORD *)(msg + 24);
    ULONG repeat = *(UWORD *)(msg + 26) & 0x200;
    CALL(SysBase, -378, 0, 0, 0, 0, 0, (ULONG)msg);
    if (!is_key || repeat) continue;
    if (key == 0x45) quit = 1;
    if (key == 0x40 && ++size == NSIZES) { /* space */
      size = 0;
      format = (format + 1) % NFORMATS;
    }
    if (key == 0x41 && size-- == 0) { /* backspace */
      size = NSIZES - 1;
      format = (format + NFORMATS - 1) % NFORMATS;
    }
    if (key >= 1 && key <= NSIZES) size = key - 1;
    if (key == 0x33) format = (format + 1) % NFORMATS; /* C */
  }
}

/* Has the user asked for something other than this picture? */
static ULONG interrupted(const struct Scene *s) {
  read_keys();
  return quit || s->size != &sizes[size] || s->format != &formats[format];
}

/* ---- drawing into a picture ---- */

static struct Scene *S; /* being drawn */
static UBYTE *row_at;   /* start of the row */
static ULONG row_y;
static UBYTE cells[4][1600]; /* PACKLUT: four rows of palette indices */
static ULONG cell_row;
static UBYTE ham_plain;      /* the row has a single colour */
static UWORD ham_row[1602]; /* HAM10: ramp and level of every pixel in the row */

static void fill_bytes(UBYTE *p, ULONG n, UBYTE a, UBYTE b) { /* a at p[0], then alternating */
  ULONG v;
  if (!n) return;
  if ((ULONG)p & 1) {
    UBYTE t = a;
    *p++ = a;
    a = b;
    b = t;
    if (!--n) return;
  }
  v = ((ULONG)a << 8) | b;
  v |= v << 16;
  if (((ULONG)p & 2) && n >= 2) {
    *(UWORD *)p = v;
    p += 2;
    n -= 2;
  }
  for (; n >= 32; n -= 32) {
    ULONG *l = (ULONG *)p;
    *l++ = v; *l++ = v; *l++ = v; *l++ = v;
    *l++ = v; *l++ = v; *l++ = v; *l++ = v;
    p = (UBYTE *)l;
  }
  for (; n >= 4; n -= 4) {
    *(ULONG *)p = v;
    p += 4;
  }
  if (n >= 2) {
    *(UWORD *)p = v;
    p += 2;
    n -= 2;
  }
  if (n) *p = a;
}

/* Pixels x0..x1-1 of every plane: value a at even x, b at odd x. */
static void fill_planes(ULONG x0, ULONG x1, ULONG a, ULONG b, ULONG planes) {
  ULONG first = x0 >> 5, last = (x1 - 1) >> 5;
  ULONG m0 = 0xFFFFFFFFUL >> (x0 & 31), m1 = 0xFFFFFFFFUL << (31 - ((x1 - 1) & 31));
  UBYTE *base = row_at;
  if (first == last) { /* most spans are this short */
    ULONG *p = (ULONG *)base + first, step = S->plane;
    m0 &= m1;
    m1 = m0 & 0x55555555UL;
    if (a == b) m1 = 0;
    for (m0 ^= m1; planes; --planes, a >>= 1, b >>= 1, p = (ULONG *)((UBYTE *)p + step)) {
      ULONG v = *p;
      if (a & 1) v |= m0;
      else v &= ~m0;
      if (m1) {
        if (b & 1) v |= m1;
        else v &= ~m1;
      }
      *p = v;
    }
    return;
  }
  for (; planes; --planes, a >>= 1, b >>= 1, base += S->plane) {
    ULONG v = ((a & 1) ? 0xAAAAAAAAUL : 0) | ((b & 1) ? 0x55555555UL : 0);
    ULONG *p = (ULONG *)base + first, n;
    *p = (*p & ~m0) | (v & m0);
    ++p;
    for (n = last - first - 1; n >= 4; n -= 4) {
      *p++ = v; *p++ = v; *p++ = v; *p++ = v;
    }
    for (; n; --n) *p++ = v;
    *p = (*p & ~m1) | (v & m1);
  }
}

static ULONG to5(ULONG c8, ULONG dither) { /* dither: 0..255 */
  return (c8 * 31 + dither) / 255;
}

static void span_inside(LONG x0, LONG x1, ULONG ramp, ULONG level) {
  ULONG f = S->format - formats, n = ramps[ramp].n - 1;
  ULONG e = level * n + (level >> 7) * n / 2; /* palette position, 8.8 */
  ULONG t0 = (row_y & 1) ? 224 : 32, t1 = (row_y & 1) ? 96 : 160;
  ULONG a, b;
  if (e > n << 8) e = n << 8;
  switch (f) {
    case RGB24: {
      ULONG c = rgb[ramp][level];
      fill_bytes(row_at + x0, x1 - x0, c >> 16, c >> 16);
      fill_bytes(row_at + S->plane + x0, x1 - x0, c >> 8, c >> 8);
      fill_bytes(row_at + S->plane * 2 + x0, x1 - x0, c, c);
      return;
    }
    case RGB16: {
      ULONG c = rgb[ramp][level], r = c >> 16, g = (c >> 8) & 255, l = c & 255, v;
      UWORD *p = (UWORD *)row_at + x0;
      a = (to5(r, t0) << 10) | (to5(g, t0) << 5) | to5(l, t0);
      b = (to5(r, t1) << 10) | (to5(g, t1) << 5) | to5(l, t1);
      n = x1 - x0;
      if (x0 & 1) {
        *p++ = b;
        --n;
      }
      v = (a << 16) | b;
      for (; n >= 8; n -= 8) {
        ULONG *q = (ULONG *)p;
        *q++ = v; *q++ = v; *q++ = v; *q++ = v;
        p = (UWORD *)q;
      }
      for (; n >= 2; n -= 2) {
        *(ULONG *)p = v;
        p += 2;
      }
      if (n) *p = a;
      return;
    }
    case HAM10: /* each pixel builds on the one to its left: encode when the row is complete */
      ham_plain = x1 - x0 == S->bw;
      fill_bytes((UBYTE *)(ham_row + x0), (x1 - x0) * 2, ramp, level);
      return;
    case PACKLUT: /* two colours for each cell: no dithering */
      a = ramp_base[ramp] + ((e + 128) >> 8);
      fill_bytes(cells[row_y & 3] + x0, x1 - x0, a, a);
      return;
    default:
      a = ramp_base[ramp] + ((e + t0) >> 8);
      b = ramp_base[ramp] + ((e + t1) >> 8);
      if (f == PLANAR) fill_planes(x0, x1, a, b, 8);
      else if (x0 & 1) fill_bytes(row_at + x0, x1 - x0, b, a);
      else fill_bytes(row_at + x0, x1 - x0, a, b);
  }
}

/* Pixels x0..x1-1 of the current row. The picture wraps around, so parts that
 * stick out on one side come back on the other. */
static void span(LONG x0, LONG x1, ULONG ramp, LONG level) {
  LONG bw = S->bw;
  if (level < 0) level = 0;
  if (level > 255) level = 255;
  if (x1 <= x0) return;
  if (x1 - x0 >= bw) {
    x0 = 0;
    x1 = bw;
  }
  while (x0 < 0) {
    x0 += bw;
    x1 += bw;
  }
  while (x0 >= bw) {
    x0 -= bw;
    x1 -= bw;
  }
  if (x1 > bw) {
    span_inside(0, x1 - bw, ramp, level);
    x1 = bw;
  }
  span_inside(x0, x1, ramp, level);
}

/* Pixels x0..x1-1 of a HAM10 row, which is written from left to right: 32 pixels of all
 * ten planes collect here before they go to the picture. */
static ULONG ham_word[10];
static void ham_put(ULONG x0, ULONG x1, ULONG value) {
  while (x0 < x1) {
    ULONG end = (x0 | 31) + 1, mask = 0xFFFFFFFFUL >> (x0 & 31), v, i;
    ULONG *w = ham_word;
    if (end > x1) mask &= 0xFFFFFFFFUL << (end - x1);
    for (v = value; v; v >>= 1, ++w) {
      if (v & 1) *w |= mask;
    }
    if (end > x1) return;
    for (i = 0; i < 10; ++i) {
      *(ULONG *)(row_at + i * S->plane + (x0 >> 5) * 4) = ham_word[i];
      ham_word[i] = 0;
    }
    x0 = end;
    if (x1 >= x0 + 32) {
      fill_planes(x0, x1 & ~31UL, value, value, 10);
      x0 = x1 & ~31UL;
    }
  }
}

/* A run of one colour: the nearest palette colour, then red, green and blue exactly. */
static void flush_ham(void) {
  ULONG x = 0, bw = S->bw;
  ham_row[bw] = 0xFFFF; /* stops the last run */
  while (x < bw) {
    UWORD v = ham_row[x];
    ULONG ramp = v >> 8, level = v & 255, c, start = x, n, two = ((ULONG)v << 16) | v;
    const UWORD *p = ham_row + x + 1;
    if (ham_plain) p = ham_row + bw;
    while (*(const ULONG *)p == two) p += 2;
    if (*p == v) ++p;
    x = p - ham_row;
    n = ramp_base[ramp] + ((level * (ramps[ramp].n - 1) * 257 + 32768) >> 16);
    if (x - start < 4) { /* too short to gain from more */
      ham_put(start, x, n);
      continue;
    }
    c = rgb[ramp][level];
    ham_put(start, start + 1, n);
    ham_put(start + 1, start + 2, 0x200 | (c >> 16));
    ham_put(start + 2, start + 3, 0x300 | ((c >> 8) & 255));
    ham_put(start + 3, x, 0x100 | (c & 255));
  }
}

static void flush_cells(void) {
  UBYTE *out = S->bits + (cell_row >> 2) * S->stride;
  ULONG x, r, i;
  for (x = 0; x < S->bw; x += 4, out += 6) {
    ULONG l0 = *(ULONG *)(cells[0] + x), c0 = l0 >> 24, c1 = c0, mask = 0;
    ULONG all = c0 * 0x01010101UL;
    if (l0 != all || *(ULONG *)(cells[1] + x) != all || *(ULONG *)(cells[2] + x) != all ||
        *(ULONG *)(cells[3] + x) != all) {
      for (r = 0; r < 4; ++r) {
        for (i = 0; i < 4; ++i) {
          ULONG c = cells[r][x + i];
          if (c == c0) continue;
          if (c1 == c0) c1 = c;
          mask |= 1UL << (r * 4 + i);
        }
      }
    }
    *(UWORD *)out = (c0 << 8) | c1;
    out[2] = mask;
    out[3] = mask >> 8;
  }
}

static void begin_row(ULONG y) {
  if (S->format == &formats[PACKLUT] && (y >> 2) != (cell_row >> 2)) flush_cells();
  if (S->format == &formats[HAM10] && y) flush_ham();
  cell_row = y;
  row_y = y;
  row_at = S->bits + y * S->stride; /* not used for PACKLUT */
}

static ULONG seed;
static ULONG rnd(ULONG n) {
  seed = seed * 1103515245UL + 12345;
  return ((seed >> 16) & 0x7FFF) * n >> 15;
}

static LONG xu, yu; /* 1/1024 of the height, in pixels and lines, 16.16 */
#define XU(v) (((LONG)(v) * (xu >> 4)) >> 12)
#define YU(v) (((LONG)(v) * (yu >> 4)) >> 12)

static LONG isqrt(ULONG v) {
  ULONG r = 0, b = 1UL << 30;
  while (b > v) b >>= 2;
  for (; b; b >>= 2) {
    if (v >= r + b) {
      v -= r + b;
      r = (r >> 1) + b;
    } else {
      r >>= 1;
    }
  }
  return r;
}

static struct { LONG x, y, w, h; } blobs[16];
static struct { LONG x, y, left, right; } peaks[24];
static WORD jag[128];
static struct { LONG x, y, w; ULONG seed; } houses[64];
#define NSTARS 90
static struct { WORD x, y, size, level; } stars[NSTARS];

static ULONG make_peaks(ULONG top, ULONG bottom, ULONG step) {
  LONG bw = S->bw, x, n = 0, height = bottom - top;
  for (x = 0; x < bw && n < 24; x += XU(step) * (3 + rnd(3)) / 4, ++n) {
    peaks[n].x = x;
    peaks[n].y = top + (n & 1 ? height * (28 + rnd(20)) / 100 : height * rnd(20) / 100);
    /* Slopes in pixels a line, 16.16: wide enough to meet before the band ends. */
    peaks[n].left = (XU(step) * (20 + rnd(5)) / 10 << 8) / height << 8;
    peaks[n].right = (XU(step) * (20 + rnd(5)) / 10 << 8) / height << 8;
  }
  jag[0] = 0;
  for (x = 1; x < 128; ++x) {
    LONG d = jag[x - 1] + (LONG)rnd(5) - 2;
    jag[x] = d > 9 ? 9 : d < -9 ? -9 : d;
  }
  return n;
}

static void draw_peaks(ULONG y, ULONG n, ULONG top, ULONG bottom, ULONG body, ULONG lit) {
  ULONG i, t = (y - top) * 255 / (bottom - 1 - top);
  for (i = 0; i < n; ++i) {
    LONG d = (LONG)y - peaks[i].y, l, r, m;
    if (d < 0) continue;
    l = d * (peaks[i].left >> 8) >> 8;
    r = d * (peaks[i].right >> 8) >> 8;
    m = jag[((d << 10) / S->h + i * 17) & 127];
    m = peaks[i].x + m * l / 24 + l / 6;
    span(peaks[i].x - l, m, lit, 40 * i % 60 + t * (255 - 40 * i % 60) / 255);
    span(m, peaks[i].x + r + 1, body, t >> 1);
  }
}

static void draw_town(ULONG y, ULONG n, ULONG bottom) {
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
  LONG bright = 70 + 150 * (s - far) / (S->spacing[S->h - S->band[NBANDS] - 1] - far);
  for (x = 0; x < S->bw + glow; x += s, ++k) {
    if (s > 30) span(x < glow ? 0 : x - glow, x + glow > S->bw ? S->bw : x + glow, NEON, bright / 3);
    span(x < core / 2 ? 0 : x - core / 2, x + core - core / 2 > S->bw ? S->bw : x + core - core / 2, NEON, bright);
  }
}

static ULONG draw_picture(struct Scene *s) { /* 0 when interrupted */
  ULONG y, i, n = 0, nblobs = 12;
  S = s;
  seed = 20270101;
  cell_row = 0;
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
  for (y = 0; y < s->h; ++y) {
    ULONG yq = s->format == &formats[PACKLUT] ? y & ~3UL : y; /* cells have only two colours */
    LONG sky = yq * 255 / s->band[HILLS];
    if (!(y & 7) && interrupted(s)) return 0;
    begin_row(y);
    if (y < s->band[SUNSET]) {
      span(0, s->bw, SKY, sky);
      for (i = 0; i < nblobs; ++i) {
        LONG d = (LONG)y - blobs[i].y, hh = blobs[i].h, hw;
        if (d <= -hh || d >= hh) continue;
        hw = blobs[i].w * isqrt((ULONG)(hh * hh - d * d) << 8) / (hh << 4);
        span(blobs[i].x - hw - (d & 1) * hw / 8, blobs[i].x + hw, CLOUD, 110 + 120 * d / hh);
      }
    } else if (y < s->band[PEAKS]) {
      LONG cy = YU(286), rad = YU(138), d = (LONG)yq - cy, stripe;
      span(0, s->bw, SKY, sky);
      for (i = 0; i < NSTARS; ++i) {
        if ((LONG)y >= stars[i].y && (LONG)y < stars[i].y + stars[i].size)
          span(stars[i].x, stars[i].x + (stars[i].size * xu + yu / 2) / yu, STAR, stars[i].level);
      }
      /* The sun: cut by stripes that widen towards the bottom */
      stripe = d > -rad / 6 ? ((LONG)y - cy + rad / 6) * 1024 / YU(1024) % 24 : 24;
      if (d > -rad && d < rad && stripe >= (d * 14 / rad > 1 ? d * 14 / rad : d > -rad / 6 ? 2 : 0)) {
        LONG hw = isqrt((ULONG)(rad * rad - d * d) << 8);
        hw = hw * (xu >> 8) / (yu >> 8) >> 4;
        span(s->bw / 2 - hw, s->bw / 2 + hw, SUN, 128 + 127 * d / rad);
      }
    } else if (y < s->band[HILLS]) {
      if (y == s->band[PEAKS]) n = make_peaks(y, s->band[HILLS], 120);
      span(0, s->bw, SKY, sky);
      draw_peaks(y, n, s->band[PEAKS], s->band[HILLS], FAR, FARLIT);
    } else if (y < s->band[TOWN]) {
      if (y == s->band[HILLS]) n = make_peaks(y, s->band[TOWN], 90);
      span(0, s->bw, FAR, 128 + (yq - s->band[HILLS]) * 127 / (s->band[TOWN] - s->band[HILLS]));
      draw_peaks(y, n, s->band[HILLS], s->band[TOWN], MID, MIDLIT);
    } else if (y < s->band[NBANDS]) {
      if (y == s->band[TOWN]) {
        LONG x = 0, high = s->band[NBANDS] - y;
        for (n = 0; x < s->bw && n < 64; ++n) {
          houses[n].x = x;
          houses[n].w = XU(22 + rnd(40));
          houses[n].y = y + high * (rnd(4) == 0 ? 18 + rnd(20) : 42 + rnd(40)) / 100;
          houses[n].seed = seed;
          x += houses[n].w + XU(rnd(9));
        }
      }
      span(0, s->bw, MID, 128 + (yq - s->band[TOWN]) * 127 / (s->band[NBANDS] - s->band[TOWN]));
      draw_town(y, n, s->band[NBANDS]);
    } else {
      span(0, s->bw, FLOOR, (yq - s->band[NBANDS]) * 255 / (s->h - s->band[NBANDS]));
      draw_floor(y - s->band[NBANDS]);
    }
  }
  for (; y < s->rows; ++y) {
    begin_row(y);
    span(0, s->bw, CYAN, 30 + ((y - s->glow) >> 2) * 210 / (GLOW_ROWS - 1));
  }
  if (s->format == &formats[PACKLUT]) flush_cells();
  if (s->format == &formats[HAM10]) flush_ham();
  return 1;
}

/* ---- ball, shadow and text sprites ---- */

#define T16(name) ((const WORD *)(assets + (name)))
#define PHASES 16
#define SHADES 15
#define BALL_COLOUR(p, s) (1 + (p) * SHADES + (s))
#define SHADE_COLOUR 241
#define B(p) BALL_COLOUR(p, 0)
static const UBYTE ball_index[PHASES] = {B(0), B(1), B(2),  B(3),  B(4),  B(5),  B(6),  B(7),
                                         B(8), B(9), B(10), B(11), B(12), B(13), B(14), B(15)};
#define TEXT_COLOUR 242 /* 14 rows of a gradient */

static ULONG draw_ball(const struct Scene *s, UBYTE *out, LONG w, LONG h) { /* 0 when interrupted */
  static WORD front[4096];      /* light that depends on the height of the surface */
  static UBYTE shades[4][512]; /* light to shade, for each place in the dither pattern */
  const WORD *asin_t = T16(A_ASIN), *recip = T16(A_RECIP), *root = T16(A_SQRT);
  const LONG ct = 15706, st = 4663; /* cos and sin of 16.5 degrees, 2.14 */
  /* Everything that is linear along a row just advances, in 2.24. */
  LONG x, y, i, dx = (2L << 24) / w, du = (dx >> 7) * ct >> 7, dv = -((dx >> 7) * st >> 7), dl = -((dx >> 7) * 7200 >> 7);
  for (i = 0; i < 4096; ++i) front[i] = 11900 * root[i] >> 14;
  for (i = 0; i < 2048; ++i) {
    LONG light = ((i & 511) - 256) * 64, shade = 1200 + (light > 0 ? light * 5 / 8 : 0);
    if (light > 15000) shade += (light - 15000) * 3;
    shade += (i & 512 ? 384 : 0) + (i & 1024 ? 192 : 0);
    shade >>= 10;
    shades[i >> 9][i & 511] = shade > SHADES - 1 ? SHADES - 1 : shade;
  }
  for (y = 0; y < h; ++y) {
    LONG ny = ((2 * y + 1 - h) << 14) / h, yy = ny * ny >> 14;
    LONG nx = -(1L << 24) + dx / 2, u, v, l;
    if (!(y & 7) && interrupted(s)) return 0;
    u = (nx >> 10) * ct + ny * st; /* 2.28 */
    v = ny * ct - (nx >> 10) * st;
    l = -(nx >> 10) * 7200 - ny * 8400;
    u >>= 4;
    v >>= 4;
    l >>= 4;
    for (x = 0; x < w; ++x, nx += dx, u += du, v += dv, l += dl) {
      LONG n = nx >> 10, r2 = (n * n >> 14) + yy, k, lat, lon;
      if (r2 >= 16384) {
        *out++ = 0;
        continue;
      }
      k = (v >> 15) + 512;
      if (k > 1023) k = 1023;
      lat = asin_t[k];
      lon = (((u >> 10) * recip[k]) >> 17) + 512;
      if (lon < 0) lon = 0;
      lon = asin_t[lon > 1023 ? 1023 : lon];
      k = (((l >> 10) + front[r2 >> 2]) >> 6) + 256;
      *out++ = ball_index[((lon >> 4) + ((lat >> 7) & 1) * (PHASES / 2)) & (PHASES - 1)] +
               shades[((x ^ y) & 1) | (y & 1) << 1][k & 511];
    }
  }
  return 1;
}

static void draw_shadow(UBYTE *out, LONG w, LONG h) {
  LONG x, y;
  for (y = 0; y < h; ++y) {
    LONG ny = ((2 * y + 1 - h) << 12) / h;
    for (x = 0; x < w; ++x) {
      LONG nx = ((2 * x + 1 - w) << 12) / w, r = nx * nx + ny * ny;
      /* Solid inside, a fine pattern at the soft edge */
      *out++ = r < 11000000 || (r < 16700000 && ((x ^ y) & 1)) ? SHADE_COLOUR : 0;
    }
  }
}

static char message[400];
static char *append(char *p, const char *s) {
  while (*s) *p++ = *s++;
  *p = 0;
  return p;
}

static const UBYTE *glyph(char c, ULONG font, ULONG *w) {
  static const char chars[] = FONT_CHARS;
  ULONG i = 0, table = font == 16 ? A_GLYPHS16 : font == 32 ? A_GLYPHS32 : font == 48 ? A_GLYPHS48 : A_GLYPHS64;
  ULONG bits = font == 16 ? A_BITS16 : font == 32 ? A_BITS32 : font == 48 ? A_BITS48 : A_BITS64;
  const UWORD *t = (const UWORD *)(assets + table);
  while (chars[i] && chars[i] != c) ++i;
  if (!chars[i]) i = 0;
  *w = t[i * 2];
  return assets + bits + t[i * 2 + 1];
}

static void draw_text(struct Scene *s) {
  ULONG font = s->size->font, rep = s->size->xrep, drop = font / 16, w, x, y, k, pen = 0, total = drop * rep;
  const char *c;
  for (c = message; *c; ++c) {
    glyph(*c, font, &w);
    total += w * rep;
  }
  total = (total + 3) & ~3UL;
  s->texth = font + drop;
  if (total * s->texth > TEXT_SIZE) total = TEXT_SIZE / s->texth & ~3UL;
  s->textw = total;
  fill_bytes(s->text, total * s->texth, 0, 0);
  for (c = message; *c; ++c) {
    const UBYTE *g = glyph(*c, font, &w);
    if (pen + (w + drop) * rep > total) break;
    for (y = 0; y < font; ++y) {
      UBYTE *line = s->text + y * total + pen, *below = line + drop * total + drop * rep;
      UBYTE colour = TEXT_COLOUR + y * 14 / font;
      for (x = 0; x < w; ++x) {
        if (!(g[x >> 3] & (0x80 >> (x & 7)))) continue;
        for (k = 0; k < rep; ++k) {
          line[x * rep + k] = colour;
          if (!below[x * rep + k]) below[x * rep + k] = SHADE_COLOUR;
        }
      }
      g += (w + 7) >> 3;
    }
    pen += w * rep;
  }
}

/* ---- motion, in the vertical blank ---- */

#define BOUNCE_FRAMES 74
static ULONG *palettes[2];  /* sprite colours */
static UBYTE *echo_left, *echo_right, *silence;
static volatile ULONG frames;
static ULONG flip, band_pos[NBANDS], lateral, forward, spin;
static LONG fall, ball_x = 12000, ball_dir = 1;
static LONG text_x;
static struct Scene *shown;
static UBYTE *our_screen, *intuition_base;
static ULONG ball_rgb[2][SHADES];

static volatile ULONG sound_ready;
static void play(ULONG ch, UBYTE *sample, ULONG period, ULONG volume, ULONG side) {
  if (!sound_ready) return;
  AUD(ch, 0x14) = 0;
  AUD(ch, 0) = DMA(sample);
  AUD(ch, 4) = ECHO_LEN;
  AUD(ch, 8) = period;
  AUD(ch, 0xC) = volume < 1 ? 1 : volume;
  AUD(ch, 0x14) = side | 3; /* 16-bit, on */
  AUD(ch, 0) = DMA(silence); /* and this follows when it has played */
  AUD(ch, 4) = 64;
}

/* Each step of the cycle turns the ball by a sixteenth of two squares. */
static void spin_colours(ULONG *pal) {
  ULONG p, s;
  for (p = 0; p < PHASES; ++p) {
    const ULONG *from = ball_rgb[((p + spin) & (PHASES - 1)) < PHASES / 2];
    ULONG *out = pal + BALL_COLOUR(p, 0);
    for (s = 0; s < SHADES; ++s) *out++ = *from++;
  }
}

static void show(const struct Scene *s) {
  ULONG i, base = DMA(s->bits);
  for (i = 0; i < 10; ++i) BPLPT(i) = base + i * s->plane;
  BPLSTRIDE = s->stride;
  BPLSIZE = ((ULONG)s->bw << 16) | s->rows;
  DIWSTRT = 0;
  DIWSTOP = ((ULONG)s->h << 16) | s->w;
  SPR(0, 0) = DMA(s->text);
  SPR(0, 8) = ((ULONG)s->textw << 16) | s->texth;
  SPR(0, 12) = s->textw;
  SPR(1, 0) = DMA(s->ball);
  SPR(1, 8) = ((ULONG)s->ballw << 16) | s->ballh;
  SPR(1, 12) = s->ballw;
  SPR(2, 0) = DMA(s->shadow);
  SPR(2, 8) = ((ULONG)s->shadoww << 16) | s->shadowh;
  SPR(2, 12) = s->shadoww;
}

void vblank(void) {
  struct Scene *s = current;
  ULONG *line, b, y, r, rows;
  LONG x, t;
  ++frames;
  if (!s) return;
  if (*(UBYTE **)(intuition_base + 60) != our_screen) { /* FirstScreen: another screen is in front */
    if (shown) {
      for (b = 4; b < 8; ++b) AUD(b, 0x14) = 0;
      BPLCON = 0;
      shown = 0;
    }
    return;
  }

  if (s != shown) {
    show(s);
    shown = s;
    text_x = s->w * 5 / 8; /* so that the name of the mode can be read at once */
  }
  flip ^= 1;

  /* Background: one scroll position for each band, one for each row of the floor */
  line = s->lines[flip];
  for (b = 0, y = 0; b < NBANDS; ++b) {
    ULONG at;
    band_pos[b] += band_speed[b] << 12;
    at = ((band_pos[b] >> 16) * s->bw & 0xFFFF0000UL) | y;
    for (; y < s->band[b + 1]; ++y) *line++ = at++;
  }
  lateral += 900;
  forward += 2600;
  rows = s->h - y;
  for (r = 0; r < rows; ++r) {
    ULONG sx = ((lateral - s->middle[r]) & 0xFFFF) * s->spacing[r] & 0xFFFF0000UL;
    ULONG row = y + r;
    if (((s->dist[r] + forward) & 0xFFFF) < s->thick[r]) row = s->glow + ((r * GLOW_ROWS / rows) << 2) + (row & 3);
    *line++ = sx | row;
  }
  BPLLINE = DMA(s->lines[flip]);

  /* Ball */
  ball_x += ball_dir * 300;
  if (ball_x >= 65535 || ball_x <= 0) {
    ULONG right = ball_x > 0;
    ball_x = right ? 65535 : 0;
    ball_dir = -ball_dir;
    play(6, echo_left, 62, right ? 10 : 40, 4);
    play(7, echo_right, 62, right ? 40 : 10, 8);
  }
  if (++fall >= BOUNCE_FRAMES) {
    fall = 0;
    play(4, echo_left, 80, 62 - (ball_x * 40 >> 16), 4);
    play(5, echo_right, 80, 22 + (ball_x * 40 >> 16), 8);
  }
  spin -= ball_dir;
  x = (ULONG)ball_x * (s->w - s->ballw) >> 16;
  t = 4 * fall * (BOUNCE_FRAMES - fall); /* 0 on the floor, BOUNCE_FRAMES squared at the top */
  y = s->h * GROUND / 1024 - s->ballh;
  y -= (ULONG)t * (y - s->h / 40) / (BOUNCE_FRAMES * BOUNCE_FRAMES);
  SPR(1, 4) = ((ULONG)x << 16) | y;
  SPR(2, 4) = ((ULONG)(UWORD)(x + (s->ballw - s->shadoww) / 2) << 16) | (s->h * GROUND / 1024 - s->shadowh / 2);
  spin_colours(palettes[flip]);
  SPRCPT = DMA(palettes[flip]);

  /* Text */
  text_x -= (s->w / 160 + 1) & ~(s->size->xrep - 1UL);
  if (text_x < -(LONG)s->textw) text_x = s->w;
  SPR(0, 4) = ((ULONG)(UWORD)text_x << 16) | (UWORD)(s->h - s->texth - s->h / 128);

  BPLCON = CON_SCROLL_WRAP_SPRITES_LINES | ((ULONG)s->format->mode << 8) | s->format->planes;
}

/* ---- sound ---- */

/* The bounce and seven echoes, each softer and duller, left and right in turn. */
static void make_sound(void) {
  static LONG left[ECHO_LEN], right[ECHO_LEN];
  static WORD wave[SOUND_LEN * 2];
  const WORD *in = T16(A_SOUND);
  LONG i, k, n = SOUND_LEN * 2, delay = 7600;
  for (i = 0; i < ECHO_LEN; ++i) left[i] = right[i] = 0;
  for (i = 0; i < SOUND_LEN; ++i) {
    wave[i * 2] = in[i];
    wave[i * 2 + 1] = (in[i] + in[i + 1 < SOUND_LEN ? i + 1 : i]) >> 1;
  }
  for (i = 0; i < n; ++i) left[i] = right[i] = wave[i];
  for (k = 1; k <= 7; ++k) {
    LONG *near = (k & 1) ? right : left, *away = (k & 1) ? left : right, low = 0;
    for (i = 0; i < n && i + k * delay < ECHO_LEN; ++i) {
      low += (wave[i] * 9 / 16 - low) * 5 / 8;
      wave[i] = low;
      near[i + k * delay] += low;
      away[i + k * delay] += low >> 2;
    }
  }
  for (i = 0; i < ECHO_LEN; ++i) {
    LONG fade = i > ECHO_LEN - 4096 ? ECHO_LEN - i : 4096;
    LONG l = left[i] * fade >> 12, r = right[i] * fade >> 12;
    ((WORD *)echo_left)[i] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
    ((WORD *)echo_right)[i] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
  }
}

/* ---- set up ---- */

static UBYTE *arena[2], *spare_text, *balls[NSIZES], *shadows[NSIZES];
static UBYTE *next_free;
static UBYTE *take(ULONG bytes) {
  UBYTE *p = next_free;
  next_free += (bytes + 15) & ~15UL;
  return p;
}

static char *message_end;
static void compose(const char *lead, ULONG size, ULONG format) { /* the name of a mode */
  char *p = append(message, lead);
  p = append(p, "NYX ");
  p = append(p, sizes[size].name);
  p = append(p, "  -  ");
  message_end = append(p, formats[format].name);
}

static ULONG build_scene(struct Scene *s) { /* 0 when interrupted */
  ULONG size_now = size, format_now = format;
  ULONG i, r, floor_rows, near;
  s->size = &sizes[size_now];
  s->format = &formats[format_now];
  s->w = sizes[size_now].w;
  s->h = sizes[size_now].h;
  yu = ((ULONG)s->h << 16) / 1024;
  xu = ((ULONG)s->w << 16) / 1024 * 3 / 4; /* every mode fills a 4:3 display */
  for (i = 0; i <= NBANDS; ++i) s->band[i] = (ULONG)band_top[i] * s->h / 1024 & ~3UL;

  /* The floor. Rows nearer than the horizon have a wider grid. */
  floor_rows = s->h - s->band[NBANDS];
  near = s->w / 6;
  for (r = 0; r < floor_rows; ++r) {
    ULONG d = r * 16 + floor_rows; /* 1/16 rows from the vanishing point */
    ULONG sp = near * d / (floor_rows * 17), z = floor_rows * 65536UL / d * 20;
    ULONG z2 = floor_rows * 65536UL / (d + 16) * 20, step = z - z2;
    s->spacing[r] = sp < 4 ? 4 : sp;
    s->middle[r] = ((ULONG)(s->w / 2) << 16) / s->spacing[r];
    s->dist[r] = z;
    i = step + (step >> 1) * (r * 3 * (s->h / 256) / floor_rows);
    s->thick[r] = step > 26000 ? 0 : i;
  }
  s->bw = (s->w + s->spacing[floor_rows - 1] + 31) & ~31UL;
  s->glow = s->h;
  s->rows = s->h + GLOW_ROWS * 4;
  if (format_now == PACKLUT) s->stride = s->bw / 4 * 6;
  else s->stride = s->bw * formats[format_now].bits / 8;
  s->plane = s->stride * s->rows;
  s->bits = arena[s - scenes];
  if (!draw_picture(s)) return 0;

  s->ballh = YU(400);
  s->ballw = XU(400);
  s->shadowh = YU(52);
  s->shadoww = XU(390);
  if (!balls[size_now]) {
    UBYTE *ball = next_free;
    if (!draw_ball(s, ball, s->ballw, s->ballh)) return 0;
    balls[size_now] = take((ULONG)s->ballw * s->ballh);
    shadows[size_now] = take((ULONG)s->shadoww * s->shadowh);
    draw_shadow(shadows[size_now], s->shadoww, s->shadowh);
  }
  s->ball = balls[size_now];
  s->shadow = shadows[size_now];

  compose("", size_now, format_now);
  append(message_end, "      SPACE: NEXT MODE   BACKSPACE: BACK   1-7: SIZE   C: COLOURS   ESC: EXIT"
                      "      THE BOING BALL OF 1984 ON THE AAA CHIPS, WITH 16-BIT MARY SOUND");
  draw_text(s);
  return 1;
}

/* Name the next mode at once: its picture can take a few seconds to draw. */
static void announce(struct Scene *s) {
  static struct Scene text; /* only its text is used */
  text.size = s->size;
  text.text = spare_text;
  spare_text = s->text;
  compose("NEXT: ", size, format);
  draw_text(&text);
  current = 0; /* the vertical blank waits while this changes */
  s->text = text.text;
  s->textw = text.textw;
  s->texth = text.texth;
  shown = 0;
  current = s;
}

static void make_ball_colours(void) {
  ULONG s, p;
  for (s = 0; s < SHADES; ++s) {
    ball_rgb[0][s] = s < 11 ? blend(0x1E0210, 0xF01422, s * 256 / 10) : blend(0xF01422, 0xFFF0F0, (s - 10) * 64);
    ball_rgb[1][s] = s < 11 ? blend(0x2A2450, 0xECECFA, s * 256 / 10) : blend(0xECECFA, 0xFFFFFF, (s - 10) * 64);
  }
  for (p = 0; p < 2; ++p) {
    for (s = 0; s < 256; ++s) palettes[p][s] = 0;
    palettes[p][SHADE_COLOUR] = 0x01000000;
    for (s = 0; s < 14; ++s)
      palettes[p][TEXT_COLOUR + s] = s < 7 ? blend(0xFFFFFF, 0x6AF0FF, s * 42) : blend(0xFFE45C, 0xFF3CB0, (s - 7) * 42);
  }
}

static void tell(void *intuition, const char *text) { /* a requester works from Workbench and the Shell */
  const ULONG easy[5] = {20, 0, (ULONG)"AAABoing", (ULONG)text, (ULONG)"OK"};
  CALL(intuition, -588, 0, 0, 0, 0, 0, (ULONG)easy, 0, 0); /* EasyRequestArgs */
}

static ULONG high_memory_is_free(void) {
  UBYTE *m; /* exec's MemList */
  volatile ULONG *top = (volatile ULONG *)(HIGH + HIGH_SIZE - 16);
  for (m = *(UBYTE **)((UBYTE *)SysBase + 322); *(ULONG *)m; m = *(UBYTE **)m) {
    if (*(ULONG *)(m + 24) > HIGH && *(ULONG *)(m + 20) < HIGH + HIGH_SIZE) return 0;
  }
  *top = 0x424F494EUL;
  return *top == 0x424F494EUL;
}

void demo_main(void) {
  static UBYTE server[22];
  void *gfx, *intuition;
  UBYTE *screen = 0, *blank = 0;
  ULONG i, n = 0;

  intuition = (void *)CALL(SysBase, -552, 39, 0, 0, 0, 0, (ULONG)"intuition.library");
  gfx = (void *)CALL(SysBase, -552, 39, 0, 0, 0, 0, (ULONG)"graphics.library");
  if (!intuition || !gfx) goto out;
  if ((MONITORID & 0xFFFF) != 0x0AAA || (AAAFEATURES & 3) != 3) {
    tell(intuition, "This demo needs the AAA/Nyx chipset\nof a newer GrokToys Ai-AAA.");
    goto out;
  }
  if (!high_memory_is_free()) {
    tell(intuition, "This demo needs 16 MB of AAA Chip RAM,\nnot used by another program.");
    goto out;
  }

  next_free = (UBYTE *)HIGH;
  for (i = 0; i < 2; ++i) {
    arena[i] = take(ARENA_SIZE);
    scenes[i].text = take(TEXT_SIZE);
    scenes[i].lines[0] = (ULONG *)take(1024 * 4);
    scenes[i].lines[1] = (ULONG *)take(1024 * 4);
    palettes[i] = (ULONG *)take(1024);
  }
  spare_text = take(TEXT_SIZE);
  echo_left = take(ECHO_LEN * 2);
  echo_right = take(ECHO_LEN * 2);
  silence = take(256);
  fill_bytes(silence, 256, 0, 0);

  make_colours();
  make_ball_colours();
  build_scene(&scenes[0]); /* Workbench stays visible until this is ready */

  /* An ordinary screen in front keeps Workbench away: it holds the palette of the
   * bitplane modes and its window gets the keys. */
  {
    static const ULONG tags[] = {0x80000023, 320, 0x80000024, 256, 0x80000025, 8,  /* width, height, depth */
                                 0x80000026, 0, 0x80000027, 0, 0x8000002D, 0x0F,   /* pens, type: custom */
                                 0x80000038, 1, 0x80000036, 0, 0};                 /* quiet, title bar off */
    screen = (UBYTE *)CALL(intuition, -612, 0, 0, 0, 0, 0, (ULONG)tags);
  }
  if (!screen) {
    tell(intuition, "No memory for the screen.");
    goto out;
  }
  {
    ULONG tags[] = {0x80000070, (ULONG)screen, 0x8000006A, 0x400, /* custom screen, IDCMP_RAWKEY */
                    0x8000006B, 0x00011900, 0};                   /* backdrop, borderless, active, no menus */
    window = (UBYTE *)CALL(intuition, -606, 0, 0, 0, 0, 0, (ULONG)tags);
  }
  blank = (UBYTE *)CALL(SysBase, -198, 16, 0x10002); /* chip, clear */
  if (!window || !blank) {
    tell(intuition, "No memory for the window.");
    goto out;
  }
  CALL(intuition, -270, 1, 16, 0, 0, (ULONG)window, (ULONG)blank); /* SetPointer */

  for (i = 0; i < 256; ++i) CLUT(i) = clut[i];
  {
    static ULONG table[2 + 256 * 3];
    ULONG *t = table;
    *t++ = 256UL << 16;
    for (i = 0; i < 256; ++i) {
      *t++ = (clut[i] >> 16) * 0x01010101UL;
      *t++ = ((clut[i] >> 8) & 255) * 0x01010101UL;
      *t++ = (clut[i] & 255) * 0x01010101UL;
    }
    CALL(gfx, -882, 0, 0, 0, 0, (ULONG)(screen + 44), (ULONG)table); /* LoadRGB32 */
  }

  server[9] = (UBYTE)-10;                        /* priority */
  server[8] = 2;                                 /* NT_INTERRUPT */
  *(const char **)(server + 10) = "AAABoing";
  *(void (**)(void))(server + 18) = vblank_entry;
  our_screen = screen;
  intuition_base = intuition;
  current = &scenes[0];
  CALL(SysBase, -168, 5, 0, 0, 0, 0, (ULONG)server); /* AddIntServer(INTB_VERTB) */

  MARYCON = 0x4D415259; /* 'MARY' */
  make_sound();
  sound_ready = 1;

  while (!quit) {
    if (!interrupted(current)) {
      CALL(SysBase, -384, 0, 0, 0, 0, *(ULONG *)(window + 86)); /* WaitPort */
      continue;
    }
    if (quit) break;
    announce(&scenes[n]);
    if (!build_scene(&scenes[n ^ 1])) continue;
    n ^= 1;
    current = &scenes[n];
    i = frames; /* the other picture is free once this one is on */
    while (frames - i < 2) CALL(gfx, -270); /* WaitTOF */
  }

  CALL(SysBase, -174, 5, 0, 0, 0, 0, (ULONG)server); /* RemIntServer */
  for (i = 4; i < 8; ++i) AUD(i, 0x14) = 0;
  BPLCON = 0;
out:
  if (window) {
    CALL(intuition, -60, 0, 0, 0, 0, (ULONG)window); /* ClearPointer */
    CALL(intuition, -72, 0, 0, 0, 0, (ULONG)window);
  }
  if (screen) CALL(intuition, -66, 0, 0, 0, 0, (ULONG)screen);
  if (blank) CALL(SysBase, -210, 16, 0, 0, 0, 0, (ULONG)blank);
  if (gfx) CALL(SysBase, -414, 0, 0, 0, 0, 0, (ULONG)gfx);
  if (intuition) CALL(SysBase, -414, 0, 0, 0, 0, 0, (ULONG)intuition);
}
