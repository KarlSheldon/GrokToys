/* AAABoing: the 1984 Boing ball for the AAA/Nyx chipset.
 *
 * It works the way the original did, with little to do for the CPU:
 *  - The picture is drawn once for each display mode. Monica's line scroll then moves
 *    every row by itself, which gives the parallax and the perspective of the floor.
 *  - The ball is a sprite that never changes. It turns by cycling its colours.
 *  - Trees, fish and planets are sprites too, in front of the ball and behind it.
 *  - Mary plays the bounce from 16-bit samples that already contain the echoes, and the
 *    music with her other six voices.
 * A vertical blank server runs all motion, so the demo keeps moving while the main
 * program draws the picture for the next mode.
 *
 * The pictures are in backdrops.h and the tunes in music.h. Rebuild with guest/build.sh.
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
#define AUD(ch, r) REG(((ch) < 4 ? 0x700 : 0x440) + (ch) * 0x18 + (r)) /* 0 LC, 4 LEN, 8 PER, C VOL, 14 CTL */
#define SPR(n, r) REG(0x600 + (n) * 16 + (r))          /* 0 pointer, 4 position, 8 size, C stride */
#define SPRCPT REG(0x680)
#define CON_SCROLL_WRAP_SPRITES_LINES_CLUT 0xF800UL

/* Chip RAM above 2 MB: where the Kickstart is patched for it, exec has it in its list, and
 * an address without its upper 8 bits is the one for the chips. Otherwise the CPU sees it at
 * $80000000, the chips at $200000, and the system does not manage it. */
#define HIGH 0x80000000UL
#define HIGH_SIZE 0x00E00000UL
#define HIGH_IS_MANAGED (REG(0x498) >> 16)
#define DMA(p) ((ULONG)(p) >= HIGH ? (ULONG)(p) - HIGH + 0x200000UL : (ULONG)(p) & 0xFFFFFFUL)
#define TEXT_MAX 0x000A8000UL /* bytes in one scroll text */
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

#define MAXRAMPS 16
#define STOPS 5
struct Ramp {
  UBYTE n; /* entries in the 256 colour palette */
  ULONG c[STOPS];
};
static const struct Ramp *ramps; /* of the picture that is being drawn */
static ULONG rgb[MAXRAMPS][256];
static UBYTE ramp_base[MAXRAMPS];

static ULONG blend(ULONG a, ULONG b, ULONG t) { /* t: 0..256 */
  ULONG rb = ((a & 0xFF00FF) * (256 - t) + (b & 0xFF00FF) * t) >> 8 & 0xFF00FF;
  ULONG g = ((a & 0x00FF00) * (256 - t) + (b & 0x00FF00) * t) >> 8 & 0x00FF00;
  return rb | g;
}

static void make_colours(const struct Ramp *set, ULONG count, ULONG *clut) {
  ULONG r, i, next = 1;
  ramps = set;
  clut[0] = 0;
  for (r = 0; r < count; ++r) {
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

#define GLOW_ROWS 16 /* ready-made rows for the lines across the floor, by brightness */
#define GROUND 926

#define MAXBANDS 32 /* rows with one scroll speed each */
#define NIMAGES 3   /* pictures for the sprites of a backdrop */
#define NMOVERS 5   /* and how many of these sprites there are */
#define MATERIALS 4 /* ramps for them, in 12 shades each */

struct Backdrop;
struct Scene {
  const struct Size *size;
  const struct Format *format;
  const struct Backdrop *backdrop;
  UWORD w, h, bw, rows; /* display, and bitmap with its extra rows */
  ULONG stride, plane;  /* bytes from row to row and from plane to plane */
  UBYTE *bits;
  ULONG *lines[2]; /* BPLLINE tables */
  UBYTE *chip;     /* Chip RAM with the bitmap, the sprites of the backdrop, the ball and its shadow */
  ULONG chip_size, drawn_size, text_size; /* all of that, its part that a struct Picture has, and the text */
  ULONG clut[256], materials[MATERIALS * 12];
  UBYTE *images[NIMAGES];
  UWORD imagew[NIMAGES], imageh[NIMAGES];
  ULONG nbands;
  UWORD band[MAXBANDS + 1];
  UWORD grid, glow; /* first row of the neon floor, if there is one, and first ready-made row */
  /* For every floor row: spacing of the grid, where the middle of the display is
   * in the grid, distance, and how thick a line across is at that distance. */
  UWORD spacing[400], middle[400], dist[400], thick[400];
  UBYTE *ball, *shadow, *text;
  UWORD ballw, ballh, shadoww, shadowh;
  UWORD textw, texth;
};
static struct Scene scenes[2];
static struct Scene *volatile current;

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

static struct { LONG x, y, left, right; } peaks[24];
static WORD jag[128];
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

#include "backdrops.h"

/* ---- keys: a press also interrupts the drawing of a picture ---- */

static UBYTE *window;
static void *this_task;
static ULONG size, format, scenery, quit; /* what the user wants */
static ULONG music_off, music_told; /* and what the text says about it */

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
    if (key >= 1 && key <= NBACKDROPS) scenery = key - 1; /* the number keys */
    if (key == 0x21) size = (size + 1) % NSIZES;          /* S */
    if (key == 0x33) format = (format + 1) % NFORMATS; /* C */
    if (key == 0x37) music_off ^= 1;                      /* M */
  }
}

static ULONG wanted(const struct Scene *s) {
  return s && s->size == &sizes[size] && s->format == &formats[format] && s->backdrop == &backdrops[scenery];
}

/* Has the user asked for something other than this picture, or than the one on the display
 * while this one is drawn ahead of time? */
static const struct Scene *ahead_of;
static ULONG interrupted(const struct Scene *s) {
  read_keys();
  return quit || !(wanted(s) || wanted(ahead_of)) || (ahead_of && music_told != music_off);
}

/* ---- pictures ---- */

static ULONG draw_picture(struct Scene *s) { /* 0 when interrupted */
  const struct Backdrop *b = s->backdrop;
  LONG y, band = -1;
  seed = 20270101;
  cell_row = 0;
  for (y = 0; y < s->h; ++y) {
    ULONG first = 0;
    if (!(y & 7) && interrupted(s)) return 0;
    while (y == s->band[band + 1]) {
      ++band;
      first = 1;
    }
    band_y0 = s->band[band];
    band_y1 = s->band[band + 1];
    yq = s->format == &formats[PACKLUT] ? y & ~3UL : (ULONG)y; /* cells have only two colours */
    band_t = (yq - band_y0) * 255 / (band_y1 - band_y0);
    begin_row(y);
    b->row(band, y, first);
  }
  for (; y < s->rows; ++y) { /* ready-made lines for the neon floor */
    begin_row(y);
    span(0, s->bw, CYAN, 30 + ((y - s->glow) >> 2) * 210 / (GLOW_ROWS - 1));
  }
  if (s->format == &formats[PACKLUT]) flush_cells();
  if (s->format == &formats[HAM10]) flush_ham();
  return 1;
}

/* The pictures of the sprites, after the bitmap */
static ULONG draw_images(struct Scene *s, UBYTE *at) { /* 0 when interrupted */
  const struct Backdrop *b = s->backdrop;
  ULONG i;
  for (i = 0; i < NIMAGES; ++i) {
    O.w = s->imagew[i] = XU(b->size[i][0]);
    O.h = s->imageh[i] = YU(b->size[i][1]);
    O.p = s->images[i] = at;
    if (!O.w) continue;
    fill_bytes(at, O.w * O.h, 0, 0);
    b->image(i);
    at += (O.w * O.h + 15) & ~15UL;
    if (interrupted(s)) return 0;
  }
  return 1;
}

/* ---- ball, shadow and text sprites ---- */

#define T16(name) ((const WORD *)(assets + (name)))
#define PHASES 16
#define SHADES 12
#define BALL_COLOUR(p, s) (1 + (p) * SHADES + (s))
#define SHADE_COLOUR 193
#define B(p) BALL_COLOUR(p, 0)
static const UBYTE ball_index[PHASES] = {B(0), B(1), B(2),  B(3),  B(4),  B(5),  B(6),  B(7),
                                         B(8), B(9), B(10), B(11), B(12), B(13), B(14), B(15)};
#define TEXT_COLOUR 194 /* 14 rows of a gradient; the sprites of the backdrop have the rest */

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
    shade = shade * 4 / 5 + (i & 512 ? 384 : 0) + (i & 1024 ? 192 : 0);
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

static void *chip_alloc(ULONG bytes);
static void chip_free(void *p, ULONG bytes);

static void draw_text(struct Scene *s) {
  ULONG font = s->size->font, rep = s->size->xrep, drop = font / 16, w, x, y, k, pen = 0, total = drop * rep;
  const char *c;
  for (c = message; *c; ++c) {
    glyph(*c, font, &w);
    total += w * rep;
  }
  total = (total + 3) & ~3UL;
  s->texth = font + drop;
  if (total * s->texth > TEXT_MAX) total = TEXT_MAX / s->texth & ~3UL;
  s->textw = total;
  s->text_size = total * s->texth;
  s->text = chip_alloc(s->text_size);
  if (!s->text) { /* the demo goes on without it */
    s->text_size = s->textw = s->texth = 0;
    return;
  }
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

#include "music.h"

static ULONG *palettes[2];  /* sprite colours */
static UBYTE *echo_left, *echo_right;
static volatile ULONG frames;
static ULONG flip, band_pos[MAXBANDS], mover_pos[NMOVERS], lateral, forward, spin;
static LONG bounce = 72; /* frames from one bounce to the next: whole beats of the music */
static LONG fall, ball_x = 12000, ball_dir = 1;
static LONG text_x;
static struct Scene *shown;
static UBYTE *our_screen, *intuition_base;
static ULONG ball_rgb[2][SHADES];

static volatile ULONG sound_ready;
static void play_bounce(ULONG clocks, ULONG left, ULONG right) {
  if (!sound_ready) return;
  start_voice(4, echo_left, ECHO_LEN, 0, clocks, left, LEFT);
  start_voice(5, echo_right, ECHO_LEN, 0, clocks, right, RIGHT);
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

static void set_sprite(ULONG n, const UBYTE *image, ULONG w, ULONG h) {
  SPR(n, 0) = DMA(image);
  SPR(n, 8) = (w << 16) | h;
  SPR(n, 12) = w;
}

static void show(const struct Scene *s) {
  ULONG i, base = DMA(s->bits);
  for (i = 0; i < 10; ++i) BPLPT(i) = base + i * s->plane;
  for (i = 0; i < 256; ++i) CLUT(i) = s->clut[i];
  for (i = 0; i < MATERIALS * 12; ++i) palettes[0][SCENE_COLOUR + i] = palettes[1][SCENE_COLOUR + i] = s->materials[i];
  BPLSTRIDE = s->stride;
  BPLSIZE = ((ULONG)s->bw << 16) | s->rows;
  DIWSTRT = 0;
  DIWSTOP = ((ULONG)s->h << 16) | s->w;
  for (i = 0; i < 8; ++i) SPR(i, 8) = 0;
  set_sprite(0, s->text, s->textw, s->texth);
  set_sprite(3, s->ball, s->ballw, s->ballh);
  set_sprite(4, s->shadow, s->shadoww, s->shadowh);
  for (i = 0; i < NMOVERS; ++i) {
    const struct Mover *m = &s->backdrop->mover[i];
    if (m->slot) set_sprite(m->slot, s->images[m->image], s->imagew[m->image], s->imageh[m->image]);
  }
}

void vblank(void) {
  struct Scene *s = current;
  ULONG *line, b, y, r, rows;
  LONG x, t;
  ++frames;
  if (!s) return;
  if (*(UBYTE **)(intuition_base + 60) != our_screen) { /* FirstScreen: another screen is in front */
    if (shown) {
      music_stop();
      AUD(4, 0x14) = 0;
      AUD(5, 0x14) = 0;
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
  music_tick();

  /* Background: one scroll position for each band, one for each row of the floor */
  line = s->lines[flip];
  for (b = 0, y = 0; b < s->nbands; ++b) {
    ULONG at;
    band_pos[b] += (ULONG)s->backdrop->speeds[b] << 12;
    at = ((band_pos[b] >> 16) * s->bw & 0xFFFF0000UL) | y;
    for (; y < s->band[b + 1]; ++y) *line++ = at++;
  }
  for (b = 0; b < NMOVERS; ++b) { /* and the sprites of the backdrop */
    const struct Mover *m = &s->backdrop->mover[b];
    if (!m->slot) break;
    mover_pos[b] += ((ULONG)m->speed << 12) / m->laps;
    x = s->w - (LONG)((((mover_pos[b] >> 16) + ((ULONG)m->phase << 8)) & 0xFFFF) * (s->bw * m->laps >> 2) >> 14);
    y = m->y + (m->bob ? isin(frames * 7 + m->phase * 4) * m->bob / 256 : 0);
    SPR(m->slot, 4) = ((ULONG)(UWORD)x << 16) | (UWORD)((LONG)y * s->h / 1024);
  }
  y = s->band[s->nbands];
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

  if (music_off && tune) music_stop();

  /* Ball */
  ball_x += ball_dir * 300;
  if (ball_x >= 65535 || ball_x <= 0) {
    ULONG right = ball_x > 0;
    ball_x = right ? 65535 : 0;
    ball_dir = -ball_dir;
    play_bounce(56, right ? 10 : 40, right ? 40 : 10);
  }
  if (++fall >= bounce) {
    const struct Tune *want = music_off || !sound_ready ? 0 : &tunes[s->backdrop - backdrops];
    fall = 0;
    play_bounce(72, 62 - (ball_x * 40 >> 16), 22 + (ball_x * 40 >> 16));
    if (want != tune) { /* the ball starts the music, and then lands on its beat */
      music_stop();
      if (want) music_start(want);
      for (bounce = 72; want && bounce % (want->speed * 4); ++bounce) {}
    }
  }
  spin -= ball_dir;
  x = (ULONG)ball_x * (s->w - s->ballw) >> 16;
  t = 4 * fall * (bounce - fall); /* 0 on the floor, bounce squared at the top */
  y = s->h * GROUND / 1024 - s->ballh;
  y -= (ULONG)t * (y - s->h / 40) / (bounce * bounce);
  SPR(3, 4) = ((ULONG)x << 16) | y;
  SPR(4, 4) = ((ULONG)(UWORD)(x + (s->ballw - s->shadoww) / 2) << 16) | (s->h * GROUND / 1024 - s->shadowh / 2);
  spin_colours(palettes[flip]);
  SPRCPT = DMA(palettes[flip]);

  /* Text */
  text_x -= (s->w / 160 + 1) & ~(s->size->xrep - 1UL);
  if (text_x < -(LONG)s->textw) text_x = s->w;
  SPR(0, 4) = ((ULONG)(UWORD)text_x << 16) | (UWORD)(s->h - s->texth - s->h / 128);

  BPLCON = CON_SCROLL_WRAP_SPRITES_LINES_CLUT | ((ULONG)s->format->mode << 8) | s->format->planes;
}

/* ---- sound ---- */

/* The bounce and seven echoes, each softer and duller, left and right in turn. */
static void make_sound(void) {
  LONG *left = (LONG *)CALL(SysBase, -198, ECHO_LEN * 8, 0), *right = left + ECHO_LEN; /* only for a moment */
  static WORD wave[SOUND_LEN * 2];
  const WORD *in = T16(A_SOUND);
  LONG i, k, n = SOUND_LEN * 2, delay = 7600;
  if (!left) return;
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
  CALL(SysBase, -210, ECHO_LEN * 8, 0, 0, 0, 0, (ULONG)left);
  sound_ready = 1;
}

/* ---- memory ----
 *
 * Pictures are drawn into Fast RAM and stay there as long as there is room, so a mode or a
 * backdrop that was on the display before comes back at once. While nobody presses a key, the
 * pictures that are likely to be next are drawn ahead. Chip RAM only holds what is on the
 * display, in the size that this mode needs. */

static struct MemHeader { /* of exec, for the Chip RAM that the system does not manage */
  ULONG succ, pred;
  UBYTE type, pri;
  const char *name;
  UWORD attributes;
  ULONG first, lower, upper, free;
} __attribute__((packed)) high_list;

static void *chip_alloc(ULONG bytes) { /* at a multiple of 8 */
  if (HIGH_IS_MANAGED) return (void *)CALL(SysBase, -198, bytes, 2);
  return (void *)CALL(SysBase, -186, bytes, 0, 0, 0, (ULONG)&high_list); /* Allocate */
}
static void chip_free(void *p, ULONG bytes) {
  if (!p) return;
  if (HIGH_IS_MANAGED) CALL(SysBase, -210, bytes, 0, 0, 0, 0, (ULONG)p);
  else CALL(SysBase, -192, bytes, 0, 0, 0, (ULONG)&high_list, (ULONG)p); /* Deallocate */
}

/* What stays in Chip RAM all the time */
static UBYTE *constant;
#define CONSTANT_SIZE (4 * 4096 + 2 * 1024 + 2 * 2 * ECHO_LEN + 256 + A_MUSIC_END - A_WAVES + 64)

/* 68060.library copies with the 64-bit registers of the 68060-64. */
static void *lib68060;
static void copy(UBYTE *to, const UBYTE *from, ULONG bytes) {
  if (lib68060) {
    const ULONG at[4] = {0, (ULONG)from, 0, (ULONG)to};
    ULONG n = bytes >> 3;
    if (CALL(lib68060, -48, n, 0, 0, 0, (ULONG)at)) {
      from += n << 3;
      to += n << 3;
      bytes &= 7;
    }
  }
  if (bytes) CALL(SysBase, -624, bytes, 0, 0, 0, (ULONG)from, (ULONG)to); /* CopyMem */
}

/* The ball and its shadow, and where the shadow starts */
#define SHADOW_AT(s) (((ULONG)(s)->ballw * (s)->ballh + 15) & ~15UL)
#define BALL_SIZE(s) (SHADOW_AT(s) + (((ULONG)(s)->shadoww * (s)->shadowh + 15) & ~15UL))

struct Picture { /* the bitmap and the sprites of the backdrop follow */
  struct Picture *next;
  ULONG bytes, used;
  struct Scene s;
};
#define BITS(p) (((ULONG)((p) + 1) + 15) & ~15UL)
#define NPICTURES (NSIZES * NFORMATS * NBACKDROPS)
#define PICTURE(s, f, b) (((b) * NFORMATS + (f)) * NSIZES + (s))
static struct Picture *pictures[NPICTURES];
static ULONG fast_reserve, now, no_memory; /* bytes of Fast RAM for other programs; time of use */
static UBYTE *balls[NSIZES]; /* each with its shadow behind it */

static ULONG picture_of(const struct Scene *s) {
  return PICTURE(s->size - sizes, s->format - formats, s->backdrop - backdrops);
}

/* The pictures one key away from this one, and then all others: first the modes with the same
 * backdrop in the order of the space bar. */
#define NEARBY (4 + NBACKDROPS)
static ULONG likely(const struct Scene *s, ULONG n) {
  ULONG z = s->size - sizes, f = s->format - formats, b = s->backdrop - backdrops, m = f * NSIZES + z;
  const ULONG modes = NSIZES * NFORMATS;
  if (n == 0) m = (m + 1) % modes;
  else if (n == 1) m = (m + modes - 1) % modes;
  else if (n == 2) m = f * NSIZES + (z + 1) % NSIZES;
  else if (n == 3) m = (f + 1) % NFORMATS * NSIZES + z;
  else if (n < NEARBY) b = n - 4;
  else {
    m = (m + n - NEARBY) % modes;
    b = (b + (n - NEARBY) / modes) % NBACKDROPS;
  }
  return PICTURE(m % NSIZES, m / NSIZES, b);
}

static void drop(ULONG n) {
  struct Picture *p = pictures[n];
  pictures[n] = 0;
  CALL(SysBase, -210, p->bytes, 0, 0, 0, 0, (ULONG)p);
}

/* Fast RAM for a picture. Others have to go for one that the user is waiting for; for one that
 * is drawn ahead only those that are not as likely to be next. */
static struct Picture *new_picture(ULONG bytes, ULONG must, ULONG nearby) {
  for (;;) {
    ULONG i, n, oldest = NPICTURES;
    struct Picture *p = 0;
    if (CALL(SysBase, -216, 0, 4) >= bytes + fast_reserve) p = (struct Picture *)CALL(SysBase, -198, bytes, 4);
    if (p) return p;
    if (must || nearby) {
      for (i = 0; i < NPICTURES; ++i) {
        if (!pictures[i] || (oldest < NPICTURES && pictures[i]->used >= pictures[oldest]->used)) continue;
        if (!must) {
          for (n = 0; n < NEARBY && likely(ahead_of, n) != i; ++n) {}
          if (n < NEARBY || i == picture_of(ahead_of)) continue;
        }
        oldest = i;
      }
    }
    if (oldest < NPICTURES) drop(oldest);
    else return must ? (struct Picture *)CALL(SysBase, -198, bytes, 0) : 0;
  }
}

static char *message_end;
/* The name of a mode and its backdrop. What has just changed comes first. */
static void compose(const char *lead, ULONG scenery_first) {
  const char *name = backdrops[scenery].name;
  char *p = append(message, lead);
  if (scenery_first) p = append(append(p, name), "  -  ");
  p = append(append(p, "NYX "), sizes[size].name);
  p = append(append(p, "  -  "), formats[format].name);
  if (!scenery_first) p = append(append(p, "  -  "), name);
  message_end = p;
}

static ULONG images_size(const struct Scene *s) {
  ULONG i, n = 0;
  for (i = 0; i < NIMAGES; ++i) n += ((ULONG)XU(s->backdrop->size[i][0]) * YU(s->backdrop->size[i][1]) + 15) & ~15UL;
  return n;
}

static void plan(struct Scene *s, ULONG n) { /* everything but the picture */
  const ULONG size_now = n % NSIZES, format_now = n / NSIZES % NFORMATS;
  const struct Backdrop *b = &backdrops[n / NSIZES / NFORMATS];
  ULONG i, r, floor_rows, near;
  S = s;
  s->size = &sizes[size_now];
  s->format = &formats[format_now];
  s->backdrop = b;
  s->w = sizes[size_now].w;
  s->h = sizes[size_now].h;
  yu = ((ULONG)s->h << 16) / 1024;
  xu = ((ULONG)s->w << 16) / 1024 * 3 / 4; /* every mode fills a 4:3 display */
  for (i = 0; i <= MAXBANDS; ++i) {
    s->band[i] = (ULONG)b->tops[i] * s->h / 1024 & ~3UL;
    if (b->tops[i] == 1024) break;
  }
  s->nbands = i;
  make_colours(b->ramps, b->nramps, s->clut);
  for (i = 0; i < MATERIALS * 12; ++i) s->materials[i] = rgb[i / 12][i % 12 * 255 / 11];

  /* The floor. Rows nearer than the horizon have a wider grid. */
  if (b->row == neon_row) --s->nbands;
  s->grid = (ULONG)neon_tops[GRID] * s->h / 1024 & ~3UL;
  floor_rows = s->h - s->grid;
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
  s->ballh = YU(400);
  s->ballw = XU(400);
  s->shadowh = YU(52);
  s->shadoww = XU(390);
  i = format_now == PLANAR ? 8 : format_now == HAM10 ? 10 : format_now == RGB24 ? 3 : 1;
  s->drawn_size = (i * s->plane + 15) & ~15UL;
  s->drawn_size += images_size(s);
  s->chip_size = s->drawn_size + BALL_SIZE(s) + 16;
}

/* The finished picture, or 0 when interrupted or without memory (no_memory) */
static struct Picture *get_picture(ULONG n, ULONG must, ULONG nearby) {
  static struct Scene s;
  struct Picture *p = pictures[n];
  no_memory = 0;
  if (!p) {
    plan(&s, n);
    if (!balls[s.size - sizes]) {
      UBYTE *ball = (UBYTE *)CALL(SysBase, -198, BALL_SIZE(&s), 0);
      no_memory = !ball;
      if (!ball) return 0;
      if (!draw_ball(&s, ball, s.ballw, s.ballh)) {
        CALL(SysBase, -210, BALL_SIZE(&s), 0, 0, 0, 0, (ULONG)ball);
        return 0;
      }
      draw_shadow(ball + SHADOW_AT(&s), s.shadoww, s.shadowh);
      balls[s.size - sizes] = ball;
    }
    p = new_picture(sizeof(struct Picture) + 16 + s.drawn_size, must, nearby);
    no_memory = !p;
    if (!p) return 0;
    p->bytes = sizeof(struct Picture) + 16 + s.drawn_size;
    copy((UBYTE *)&p->s, (const UBYTE *)&s, sizeof(s));
    S = &p->s;
    S->bits = (UBYTE *)BITS(p);
    if (!draw_picture(S) || !draw_images(S, S->bits + S->drawn_size - images_size(S))) {
      CALL(SysBase, -210, p->bytes, 0, 0, 0, 0, (ULONG)p);
      return 0;
    }
    pictures[n] = p;
  }
  p->used = ++now;
  return p;
}

static void *gfx_base;
static void wait_frames(void) { /* until the display does not use what was replaced */
  ULONG i = frames;
  while (frames - i < 2) CALL(gfx_base, -270); /* WaitTOF */
}

static void release(struct Scene *s) {
  chip_free(s->chip, s->chip_size);
  chip_free(s->text, s->text_size);
  s->chip = s->text = 0;
}

/* Copies a picture to Chip RAM and adds the ball: 0 if there is not enough. */
static ULONG put_up(struct Scene *s, const struct Picture *p) {
  ULONG *const lines[2] = {s->lines[0], s->lines[1]};
  ULONG i, moved;
  copy((UBYTE *)s, (const UBYTE *)&p->s, sizeof(*s));
  s->lines[0] = lines[0];
  s->lines[1] = lines[1];
  s->text = 0;
  s->chip = chip_alloc(s->chip_size);
  if (!s->chip) return 0;
  s->bits = (UBYTE *)(((ULONG)s->chip + 15) & ~15UL);
  moved = s->bits - p->s.bits;
  for (i = 0; i < NIMAGES; ++i) s->images[i] += moved;
  copy(s->bits, p->s.bits, s->drawn_size);
  s->ball = s->bits + s->drawn_size;
  s->shadow = s->ball + SHADOW_AT(s);
  copy(s->ball, balls[s->size - sizes], BALL_SIZE(s));
  return 1;
}

/* Gives the picture on the display the text in message. */
static void change_text(struct Scene *s) {
  static struct Scene text; /* only its text is used */
  UBYTE *old = s->text;
  ULONG old_size = s->text_size;
  text.size = s->size;
  draw_text(&text);
  if (!text.text) return;
  current = 0; /* the vertical blank waits while this changes */
  s->text = text.text;
  s->text_size = text.text_size;
  s->textw = text.textw;
  s->texth = text.texth;
  shown = 0;
  current = s;
  if (!old) return;
  wait_frames();
  chip_free(old, old_size);
}

static void describe(struct Scene *s, ULONG scenery_first, const char *lead) {
  if (!wanted(s)) return; /* compose() names what the user wants */
  compose(lead, scenery_first);
  append(append(append(message_end, "      "), s->backdrop->tribute),
         "      SPACE: NEXT MODE   1-9: BACKDROP   S: SIZE   C: COLOURS   M: MUSIC ON/OFF   ESC: EXIT");
  change_text(s);
}

/* Name the next mode at once when its picture has to be drawn first: that can take seconds. */
static void announce(struct Scene *s) {
  compose("NEXT: ", s->backdrop != &backdrops[scenery]);
  change_text(s);
}

/* Nobody has pressed a key: draw what may be next, and sleep when all is there. */
static void draw_ahead(const struct Scene *s) {
  ULONG n, pri, i = 0;
  pri = CALL(SysBase, -300, -1, 0, 0, 0, 0, (ULONG)this_task); /* SetTaskPri: other programs go first */
  ahead_of = s;
  while (!interrupted(s) && wanted(s) && i < NEARBY + NPICTURES) {
    n = likely(s, i);
    if (!pictures[n] && !get_picture(n, 0, i < NEARBY) && !no_memory) continue;
    ++i;
  }
  ahead_of = 0;
  CALL(SysBase, -300, pri, 0, 0, 0, 0, (ULONG)this_task);
  if (!interrupted(s) && music_told == music_off) CALL(SysBase, -384, 0, 0, 0, 0, *(ULONG *)(window + 86)); /* WaitPort */
}

static void make_ball_colours(void) {
  ULONG s, p;
  for (s = 0; s < SHADES; ++s) {
    ball_rgb[0][s] = s < 9 ? blend(0x1E0210, 0xF01422, s * 256 / 8) : blend(0xF01422, 0xFFF0F0, (s - 8) * 85);
    ball_rgb[1][s] = s < 9 ? blend(0x2A2450, 0xECECFA, s * 256 / 8) : blend(0xECECFA, 0xFFFFFF, (s - 8) * 85);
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
  struct Picture *first;
  ULONG i, n = 0;

  intuition = (void *)CALL(SysBase, -552, 39, 0, 0, 0, 0, (ULONG)"intuition.library");
  gfx = (void *)CALL(SysBase, -552, 39, 0, 0, 0, 0, (ULONG)"graphics.library");
  if (!intuition || !gfx) goto out;
  if ((MONITORID & 0xFFFF) != 0x0AAA || (AAAFEATURES & 7) != 7) {
    tell(intuition, "This demo needs the AAA/Nyx chipset\nof a newer GrokToys Ai-AAA.");
    goto out;
  }
  if (!HIGH_IS_MANAGED && !high_memory_is_free()) {
    tell(intuition, "This demo needs 16 MB of AAA Chip RAM,\nnot used by another program.");
    goto out;
  }

  if (!HIGH_IS_MANAGED) { /* one free piece */
    high_list.attributes = 2;
    high_list.first = high_list.lower = HIGH;
    high_list.upper = HIGH + HIGH_SIZE;
    high_list.free = HIGH_SIZE;
    ((ULONG *)HIGH)[0] = 0;
    ((ULONG *)HIGH)[1] = HIGH_SIZE;
  }
  constant = chip_alloc(CONSTANT_SIZE);
  if (!constant) {
    tell(intuition, "No free Chip RAM for the sound.");
    goto out;
  }
  {
    UBYTE *at = (UBYTE *)(((ULONG)constant + 15) & ~15UL);
    for (i = 0; i < 4; ++i, at += 4096) scenes[i >> 1].lines[i & 1] = (ULONG *)at;
    for (i = 0; i < 2; ++i, at += 1024) palettes[i] = (ULONG *)at;
    instruments = at;
    silence = at + A_MUSIC_END - A_WAVES;
    echo_left = silence + 256;
    echo_right = echo_left + ECHO_LEN * 2;
  }
  this_task = (void *)CALL(SysBase, -294);
  gfx_base = gfx;
  lib68060 = (void *)CALL(SysBase, -552, 46, 0, 0, 0, 0, (ULONG)"68060.library");
  fast_reserve = CALL(SysBase, -216, 0, 4) / 4; /* a quarter stays free */
  for (i = 0; i < (A_MUSIC_END - A_WAVES) / 4; ++i) ((ULONG *)instruments)[i] = ((const ULONG *)(assets + A_WAVES))[i];
  fill_bytes(silence, 256, 0, 0);

  make_ball_colours();
  first = get_picture(0, 1, 0); /* Workbench stays visible until this is ready */
  if (!first || !put_up(&scenes[0], first)) {
    tell(intuition, "Not enough free Chip RAM. Please close\nother programs or screens.");
    goto out;
  }

  /* An ordinary screen in front keeps Workbench away, and its window gets the keys. */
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

  server[9] = (UBYTE)-10;                        /* priority */
  server[8] = 2;                                 /* NT_INTERRUPT */
  *(const char **)(server + 10) = "AAABoing";
  *(void (**)(void))(server + 18) = vblank_entry;
  our_screen = screen;
  intuition_base = intuition;
  current = &scenes[0];
  CALL(SysBase, -168, 5, 0, 0, 0, 0, (ULONG)server); /* AddIntServer(INTB_VERTB) */

  MARYCON = 0x4D415259; /* 'MARY' */
  describe(&scenes[0], 0, "");
  make_sound();

  while (!quit) {
    const char *lead = "";
    struct Picture *p;
    if (!interrupted(&scenes[n])) {
      if (music_told != music_off) {
        music_told = music_off;
        describe(&scenes[n], 0, music_off ? "MUSIC OFF  -  " : "MUSIC ON  -  ");
      }
      draw_ahead(&scenes[n]);
      continue;
    }
    if (quit) break;
    i = PICTURE(size, format, scenery);
    if (!pictures[i]) announce(&scenes[n]);
    p = get_picture(i, 1, 0);
    if (!p && !no_memory) continue;
    if (!p || !put_up(&scenes[n ^ 1], p)) {
      /* Not enough Chip RAM for both: the old one goes first. */
      current = 0;
      shown = 0;
      BPLCON = 0;
      wait_frames();
      release(&scenes[n]);
      if (!p || !put_up(&scenes[n ^ 1], p)) { /* nor for this one alone */
        do {
          size = format = 0;
          p = get_picture(PICTURE(0, 0, scenery), 1, 0);
        } while (!p && !no_memory && !quit);
        if (!p || !put_up(&scenes[n ^ 1], p)) break;
        lead = "NOT ENOUGH MEMORY FOR THAT MODE  -  ";
      }
    }
    n ^= 1;
    current = &scenes[n];
    wait_frames();
    release(&scenes[n ^ 1]); /* the display has changed over */
    describe(&scenes[n], scenes[n].backdrop != scenes[n ^ 1].backdrop, lead);
  }
  CALL(SysBase, -174, 5, 0, 0, 0, 0, (ULONG)server); /* RemIntServer */
  for (i = 0; i < 8; ++i) AUD(i, 0x14) = 0;
  BPLCON = 0;
out:
  if (window) {
    CALL(intuition, -60, 0, 0, 0, 0, (ULONG)window); /* ClearPointer */
    CALL(intuition, -72, 0, 0, 0, 0, (ULONG)window);
  }
  if (screen) CALL(intuition, -66, 0, 0, 0, 0, (ULONG)screen);
  if (blank) CALL(SysBase, -210, 16, 0, 0, 0, 0, (ULONG)blank);
  release(&scenes[0]);
  release(&scenes[1]);
  chip_free(constant, CONSTANT_SIZE);
  for (i = 0; i < NPICTURES; ++i) {
    if (pictures[i]) drop(i);
  }
  for (i = 0; i < NSIZES; ++i) {
    plan(&scenes[0], i);
    if (balls[i]) CALL(SysBase, -210, BALL_SIZE(&scenes[0]), 0, 0, 0, 0, (ULONG)balls[i]);
  }
  if (lib68060) CALL(SysBase, -414, 0, 0, 0, 0, 0, (ULONG)lib68060);
  if (gfx) CALL(SysBase, -414, 0, 0, 0, 0, 0, (ULONG)gfx);
  if (intuition) CALL(SysBase, -414, 0, 0, 0, 0, 0, (ULONG)intuition);
}
