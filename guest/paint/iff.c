/* ILBM and ANIM files. Everything that is read is checked: a file can be cut short or plain wrong. */
#include "files.h"
#include "reel.h"

#define ID(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
#define FORM ID('F', 'O', 'R', 'M')
#define ILBM ID('I', 'L', 'B', 'M')
#define PBM_ ID('P', 'B', 'M', ' ')
#define ANIM ID('A', 'N', 'I', 'M')
#define BMHD ID('B', 'M', 'H', 'D')
#define CMAP ID('C', 'M', 'A', 'P')
#define CAMG ID('C', 'A', 'M', 'G')
#define BODY ID('B', 'O', 'D', 'Y')
#define GRAB ID('G', 'R', 'A', 'B')
#define CRNG ID('C', 'R', 'N', 'G')
#define DRNG ID('D', 'R', 'N', 'G')
#define NYXR ID('N', 'Y', 'X', 'R') /* the ranges as this program has them */
#define NYXA ID('N', 'Y', 'X', 'A') /* an animated brush: duration and direction */
#define ANHD ID('A', 'N', 'H', 'D')
#define SXHD ID('S', 'X', 'H', 'D') /* sound: how it is, and in every frame a part of it */
#define SBDY ID('S', 'B', 'D', 'Y')
#define DLTA ID('D', 'L', 'T', 'A')
#define DPAN ID('D', 'P', 'A', 'N')

int (*progress)(const char *what, int done, int of);

const char no_memory[] = "Not enough memory.", file_cut[] = "The file is damaged.";
static const char cannot_write[] = "The file cannot be written. Is the disk full?";

u8 *file_read(const char *name, int *n) {
  const int f = f_open(name, 0);
  u8 *d = 0;
  *n = 0;
  if (!f) return 0;
  *n = f_size(f);
  if (*n > 0) d = mem_get((u32)*n + 8);
  if (d && f_read(f, d, *n) != *n) {
    mem_put(d);
    d = 0;
  }
  f_close(f);
  return d;
}

/* ---- writing: into memory that grows ---- */


int grow(struct Out *o, u32 more) {
  u8 *p;
  u32 room;
  if (o->bad) return 0;
  if (o->n + more <= o->room) return 1;
  room = (o->n + more) * 3 / 2 + 65536;
  p = mem_get(room);
  if (!p) {
    o->bad = 1;
    return 0;
  }
  if (o->p) copy_mem(p, o->p, o->n);
  mem_put(o->p);
  o->p = p;
  o->room = room;
  return 1;
}
void w8(struct Out *o, u32 v) {
  if (grow(o, 1)) o->p[o->n++] = (u8)v;
}
void w16(struct Out *o, u32 v) {
  w8(o, v >> 8);
  w8(o, v);
}
void w32(struct Out *o, u32 v) {
  w16(o, v >> 16);
  w16(o, v);
}
static u32 begin(struct Out *o, u32 id) {
  w32(o, id);
  w32(o, 0);
  return o->n;
}
void patch32(struct Out *o, u32 at, u32 v) {
  if (o->bad) return;
  o->p[at] = (u8)(v >> 24);
  o->p[at + 1] = (u8)(v >> 16);
  o->p[at + 2] = (u8)(v >> 8);
  o->p[at + 3] = (u8)v;
}
static void end(struct Out *o, u32 at) {
  patch32(o, at - 4, o->n - at);
  if (o->n & 1) w8(o, 0);
}

/* ByteRun1 */
static void pack_row(struct Out *o, const u8 *s, int n) {
  int i = 0;
  if (!grow(o, (u32)n * 2 + 4)) return;
  while (i < n) {
    int run = 1, k;
    while (i + run < n && run < 128 && s[i + run] == s[i]) ++run;
    if (run >= 3 || (run == 2 && i + 2 >= n)) {
      o->p[o->n++] = (u8)(1 - run);
      o->p[o->n++] = s[i];
      i += run;
      continue;
    }
    for (k = i; k < n && k - i < 128; ++k)
      if (k + 2 < n && s[k] == s[k + 1] && s[k] == s[k + 2]) break;
    o->p[o->n++] = (u8)(k - i - 1);
    for (; i < k; ++i) o->p[o->n++] = s[i];
  }
}

static const u8 *unpack_row(const u8 *s, const u8 *last, u8 *to, int n) {
  while (n > 0) {
    int c;
    if (s >= last) return 0;
    c = (s8)*s++;
    if (c >= 0) {
      ++c;
      if (last - s < c) return 0;
      while (c-- > 0) {
        if (n > 0) *to++ = *s, --n;
        ++s;
      }
    } else if (c != -128) {
      if (s >= last) return 0;
      for (c = 1 - c; c-- > 0 && n > 0; --n) *to++ = *s;
      ++s;
    }
  }
  return s;
}

/* ---- pixels to rows of planes and back ---- */

struct Planes { int w, h, depth, row; u8 *p; }; /* row: bytes in one row of one plane; rows one below the other, plane after plane */

static int planes_new(struct Planes *b, int w, int h, int depth) {
  b->w = w;
  b->h = h;
  b->depth = depth;
  b->row = (w + 15) / 16 * 2;
  b->p = mem_get((u32)b->row * (u32)h * (u32)depth);
  return b->p != 0;
}
static u8 *plane_row(const struct Planes *b, int k, int y) { return b->p + ((u32)k * (u32)b->h + (u32)y) * (u32)b->row; }

/* One row of pixels to the bytes of its planes, one after the other in out. */
static void row_to_planes(const px *s, int w, int depth, int row, u8 *out) {
  static u8 byte[MAXW + 64], wide[8][MAXW / 8 + 8];
  int part, k, x;
  for (part = 0; part < depth; part += 8) {
    /* 24 planes: red first, its lowest bit in the first plane */
    const int shift = depth >= 24 ? (part == 24 ? 24 : 16 - part) : 0, n = MIN(depth - part, 8);
    u8 *to[8];
    for (x = 0; x < w; ++x) byte[x] = (u8)(s[x] >> shift);
    for (; x & 31; ++x) byte[x] = 0;
    for (k = 0; k < n; ++k) to[k] = wide[k];
    c2p(byte, to, n, x >> 5);
    for (k = 0; k < n; ++k)
      for (x = 0; x < row; ++x) out[(part + k) * row + x] = wide[k][x];
  }
}

void planes_to_row(const u8 *const *pl, int w, int depth, px *out) {
  static u32 nib[8][16]; /* four bytes, in the order of memory, with bit k where the nibble has a bit */
  static u32 val[4][MAXW / 4 + 4];
  static const u8 zero[MAXW / 8 + 8];
  const int n = (w + 7) >> 3;
  int x, k, i, part;
  if (!nib[0][1])
    for (k = 0; k < 8; ++k)
      for (i = 0; i < 16; ++i)
        for (x = 0; x < 4; ++x) ((u8 *)&nib[k][i])[x] = (u8)((i >> (3 - x) & 1) << k);
  for (part = 0; part < depth; part += 8) {
    int from = 0;
    if (has64) { /* whole units of 32 pixels; what is left goes through the table */
      const u8 *p[8];
      for (k = 0; k < 8; ++k) p[k] = part + k < depth ? pl[part + k] : zero;
      p2c64(p, (u8 *)val[part >> 3], w >> 5);
      from = w >> 5 << 2;
    }
    for (k = 0; k < 8 && part + k < depth; ++k) {
      const u8 *s = pl[part + k] + from;
      const u32 *t = nib[k];
      u32 *v = val[part >> 3] + from * 2;
      if (!k)
        for (i = from; i < n; ++i, v += 2) {
          const u32 c = *s++;
          v[0] = t[c >> 4];
          v[1] = t[c & 15];
        }
      else
        for (i = from; i < n; ++i, v += 2) {
          const u32 c = *s++;
          if (!c) continue;
          v[0] |= t[c >> 4];
          v[1] |= t[c & 15];
        }
    }
  }
  {
    const u8 *a = (const u8 *)val[0], *g = (const u8 *)val[1], *c = (const u8 *)val[2], *f = (const u8 *)val[3];
    if (depth <= 8)
      for (x = 0; x < w; ++x) out[x] = a[x];
    else if (depth < 24)
      for (x = 0; x < w; ++x) out[x] = a[x] | (u32)g[x] << 8;
    else
      for (x = 0; x < w; ++x) {
        px *o = &out[x];
        *(u8 *)&PF(o) = depth == 32 ? f[x] : 0;
        *(u8 *)&PR(o) = a[x];
        *(u8 *)&PG(o) = g[x];
        *(u8 *)&PB(o) = c[x];
      }
  }
}

/* ---- loading ---- */

static void range_clear(struct Range *r) {
  int i;
  for (i = 0; i < BEADS; ++i) r->bead[i] = r->fade[i] = -1;
  r->rate = 0;
  r->active = 0;
  r->dither = 2;
  r->amount = 50;
}

static void row_finish(const struct Image *im, px *row, int n, int ham) { /* colour numbers of a HAM picture to colours */
  const int bits = im->depth <= 6 ? 4 : im->depth == 10 ? 8 : 6, low = (1 << bits) - 1;
  u32 h = im->c.rgb[0];
  int x;
  if (!ham) return;
  for (x = 0; x < n; ++x) {
    const u32 v = row[x] & (u32)low;
    const int op = (int)(row[x] >> bits) & 3, s = op == 1 ? 0 : op == 2 ? 16 : 8;
    if (!op) h = im->c.rgb[v];
    else h = (h & ~(255u << s)) | (bits == 4 ? v * 17 : bits == 6 ? v << 2 | v >> 4 : v) << s;
    row[x] = h;
  }
}

struct Chunks { /* where things are in a FORM ILBM */
  const u8 *bmhd, *body, *dlta, *anhd;
  u32 body_n, dlta_n, camg;
  int has_camg, grab_x, grab_y, has_grab;
  const u8 *nyxa, *sxhd, *sbdy;
  u32 sbdy_n;
  int rate; /* frames in a second, or 0 */
};

static void read_chunks(const u8 *d, u32 n, struct Chunks *k, struct Image *im) {
  u32 at = 0;
  int i, nr = 0, ncrng = 0, ndrng = 0;
  k->bmhd = k->body = k->dlta = k->anhd = k->nyxa = k->sxhd = k->sbdy = 0;
  k->body_n = k->dlta_n = 0;
  k->has_grab = k->has_camg = k->rate = 0;
  while (at + 8 <= n) {
    const u32 id = r32(d + at), have = n - at - 8;
    const u8 *p = d + at + 8;
    u32 len = r32(d + at + 4);
    if (len > have) { /* cut short: still show what there is of the picture */
      if (id != BODY) break;
      len = have;
    }
    if (id == BMHD && len >= 20) k->bmhd = p;
    else if (id == CAMG && len >= 4) k->camg = r32(p), k->has_camg = 1;
    else if (id == GRAB && len >= 4) k->grab_x = (s16)r16(p), k->grab_y = (s16)r16(p + 2), k->has_grab = 1;
    else if (id == CMAP) {
      int all = 1;
      const int m = MIN((int)(len / 3), 256);
      for (i = 0; i < m; ++i) {
        im->c.rgb[i] = (u32)p[i * 3] << 16 | (u32)p[i * 3 + 1] << 8 | p[i * 3 + 2];
        if (im->c.rgb[i] & 0x0F0F0F) all = 0;
      }
      if (all && m <= 64) /* four bits each, from before AGA */
        for (i = 0; i < m; ++i) im->c.rgb[i] |= im->c.rgb[i] >> 4;
      im->has_colours = m;
    } else if (id == CRNG && len >= 8 && ncrng < NRANGES && !nr && !ndrng) {
      struct Range *r = &im->c.range[ncrng++];
      const int lo = p[6], hi = p[7];
      range_clear(r);
      for (i = lo; i <= hi && i - lo < BEADS; ++i) r->bead[i - lo] = (s16)i;
      r->rate = (int)((r16(p + 2) + 136) / 273);
      r->active = r16(p + 4) & 1;
      if (r16(p + 4) & 2) r->rate = -r->rate;
      im->has_ranges = 1;
    } else if (id == DRNG && len >= 8 && ndrng < NRANGES && !nr) {
      struct Range *r = &im->c.range[ndrng++];
      const int lo = p[0], ntrue = p[6], nreg = p[7];
      const u8 *c = p + 8 + ntrue * 4;
      if (ndrng == 1)
        for (i = 0; i < NRANGES; ++i) range_clear(&im->c.range[i]);
      r->rate = (int)((r16(p + 2) + 136) / 273);
      r->active = r16(p + 4) & 1;
      if (r16(p + 4) & 2) r->rate = -r->rate;
      for (i = 0; i < nreg && c + 2 <= p + len; ++i, c += 2)
        if (c[0] - lo >= 0 && c[0] - lo < BEADS) r->bead[c[0] - lo] = c[1];
      im->has_ranges = 1;
    } else if (id == NYXR && len >= 8 + BEADS * 2 && nr < NRANGES) {
      struct Range *r = &im->c.range[nr++];
      r->rate = (s16)r16(p);
      r->active = p[3] & 1;
      r->dither = p[5] % 3;
      r->amount = MIN(p[7], 100);
      for (i = 0; i < BEADS; ++i) { /* 255 and a zero in the other table mark an empty place */
        const u32 v = r16(p + 8 + i * 2);
        r->bead[i] = v & 0x8000 ? -1 : (s16)(v & 255);
      }
      if (len >= 8 + BEADS * 4)
        for (i = 0; i < BEADS; ++i) {
          const u32 v = r16(p + 8 + BEADS * 2 + i * 2);
          r->fade[i] = v & 0x8000 ? -1 : (s16)(v & 255);
        }
      else for (i = 0; i < BEADS; ++i) r->fade[i] = -1;
      im->has_ranges = 1;
    } else if (id == NYXA && len >= 4) k->nyxa = p;
    else if (id == SXHD && len >= 22) k->sxhd = p;
    else if (id == SBDY) k->sbdy = p, k->sbdy_n = len;
    else if (id == DPAN && len >= 5) k->rate = p[4];
    else if (id == ANHD && len >= 24) k->anhd = p;
    else if (id == DLTA) k->dlta = p, k->dlta_n = len;
    else if (id == BODY) k->body = p, k->body_n = len;
    at += 8 + len + (len & 1);
  }
}

static int image_kind(const struct Chunks *k, struct Image *im) { /* returns 1 for HAM */
  const u32 cam = k->has_camg ? k->camg : 0;
  int i, ham = im->depth >= 5 && (cam & 0x800) && im->depth <= 8;
  if (im->depth == 10) ham = 1;
  im->rgb = ham || im->depth >= 24;
  im->kind = im->depth >= 24 ? K_RGB24 : ham ? (im->depth <= 6 ? K_HAM6 : im->depth == 10 ? K_HAM10 : K_HAM8) : K_PLANAR;
  if (!im->rgb && im->depth == 6 && ((cam & 0x80) || im->has_colours == 32)) {
    im->kind = K_EHB;
    for (i = 0; i < 32; ++i) im->c.rgb[32 + i] = im->c.rgb[i] >> 1 & 0x7F7F7F;
  }
  return ham;
}

static const char *body_read(const struct Chunks *k, struct Image *im, struct Planes *keep, int pbm) {
  const u8 *s = k->body, *last = k->body + k->body_n;
  const int masking = k->bmhd[9], packed = k->bmhd[10], depth = im->depth, all = depth + (masking == 1);
  const int row = pbm ? (im->w + 1) & ~1 : (im->w + 15) / 16 * 2, ham = image_kind(k, im);
  const u8 *pl[33];
  u8 *buf;
  int y, i, x, bad = 0;
  if (packed > 1) return "This kind of compression is not known.";
  buf = mem_get((u32)row * 34);
  im->p = mem_get((u32)im->w * (u32)im->h * 4);
  if (!buf || !im->p) {
    mem_put(buf);
    mem_put(im->p);
    im->p = 0;
    return no_memory;
  }
  for (i = 0; i < 33; ++i) pl[i] = buf + i * row;
  for (y = 0; y < im->h && !bad; ++y) {
    px *to = im->p + y * im->w;
    for (i = 0; i < (pbm ? 1 : all) && !bad; ++i) {
      if (packed) {
        s = unpack_row(s, last, buf + i * row, row);
        if (!s) bad = 1;
      } else if (last - s < row) bad = 1;
      else {
        copy_mem(buf + i * row, s, (u32)row);
        s += row;
      }
    }
    if (bad) break;
    if (keep)
      for (i = 0; i < depth; ++i) copy_mem(plane_row(keep, i, y), pl[i], (u32)row);
    if (pbm) {
      for (x = 0; x < im->w; ++x) to[x] = buf[x];
      continue;
    }
    planes_to_row(pl, im->w, depth, to);
    row_finish(im, to, im->w, ham);
    if (depth == 32) /* the last eight planes say how solid a pixel is */
      for (x = 0; x < im->w; ++x) to[x] ^= CLEAR;
    if (masking == 1)
      for (x = 0; x < im->w; ++x)
        if (!(buf[depth * row + (x >> 3)] & 0x80 >> (x & 7))) to[x] = CLEAR;
  }
  mem_put(buf);
  if (bad && !y) {
    mem_put(im->p);
    im->p = 0;
    return file_cut;
  }
  im->masked = masking;
  return 0;
}

static const char *head_read(const struct Chunks *k, struct Image *im) {
  if (!k->bmhd) return file_cut;
  im->w = (int)r16(k->bmhd);
  im->h = (int)r16(k->bmhd + 2);
  im->depth = k->bmhd[8];
  im->trans = (int)r16(k->bmhd + 12);
  if (!im->w || !im->h || im->w > MAXW || im->h > MAXH) return "The picture is too large.";
  if (!im->depth || (im->depth > 8 && im->depth != 10 && im->depth != 24 && im->depth != 32)) return "This number of bitplanes is not supported.";
  return 0;
}

const char *ilbm_read(const u8 *d, int n, struct Image *im) {
  struct Chunks k;
  const char *e;
  int pbm;
  im->p = 0;
  im->has_colours = im->has_ranges = 0;
  im->ground = 0;
  im->c = C;
  if (n < 12 || r32(d) != FORM) return "This is not an IFF picture.";
  if (r32(d + 8) == ANIM && n > 24) { /* the first frame */
    d += 12;
    n -= 12;
    if (r32(d) != FORM) return file_cut;
  }
  pbm = r32(d + 8) == PBM_;
  if (r32(d + 8) != ILBM && !pbm) return "This is not an IFF picture.";
  n = (int)MIN((u32)n, r32(d + 4) + 8);
  read_chunks(d + 12, (u32)(n - 12), &k, im);
  e = head_read(&k, im);
  if (e) return e;
  if (pbm) im->depth = 8;
  if (!k.body) return file_cut;
  return body_read(&k, im, 0, pbm);
}

const char *ilbm_load(const char *name, struct Image *im) {
  int n;
  const char *e;
  u8 *d = file_read(name, &n);
  im->p = 0;
  if (!d) return "The file cannot be read.";
  e = ilbm_read(d, n, im);
  mem_put(d);
  return e;
}

/* ---- saving ---- */

static u32 mode_bits(int w, int h, int as_kind) {
  return (w >= 640 ? 0x8000u : 0) | (h >= 400 ? 4u : 0) | (as_kind == K_HAM6 || as_kind == K_HAM8 ? 0x800u : as_kind == K_EHB ? 0x80u : 0);
}

static int planes_for(int n) {
  int d = 1;
  while (1 << d < n) ++d;
  return d;
}

struct Format { int depth, kind, colours, masking, trans; };

static void format_of(struct Format *f, int rgb, int as, const struct Brush *const *b, int nb, int colours) {
  int i, k;
  f->masking = f->trans = 0;
  f->colours = colours;
  if (!rgb) {
    f->depth = planes_for(colours);
    f->kind = D.kind == K_EHB && colours == 64 ? K_EHB : K_PLANAR;
    if (f->kind == K_EHB) f->colours = 32;
  } else if ((as & 15) == AS_HAM6) f->depth = 6, f->kind = K_HAM6, f->colours = 16;
  else if ((as & 15) == AS_HAM8) f->depth = 8, f->kind = K_HAM8, f->colours = 64;
  else f->depth = 24, f->kind = K_RGB24;
  if (!b) return;
  f->masking = 1;
  if (!rgb) { /* a colour that the brush does not have stands for the clear pixels, if there is one */
    u8 used[256];
    for (i = 0; i < 256; ++i) used[i] = 0;
    for (k = 0; k < nb; ++k)
      for (i = 0; i < b[k]->w * b[k]->h; ++i) {
        const px c = b[k]->p[i];
        if (c >> 24 < 128) used[c & 255] = 1;
      }
    if (!used[bgi % colours]) f->trans = bgi % colours, f->masking = 2;
    for (i = 0; i < colours && f->masking != 2; ++i)
      if (!used[i]) f->trans = i, f->masking = 2;
  }
}

static void write_head(struct Out *o, const struct Format *f, int w, int h, const struct Colours *c, int grab, int gx, int gy, int packed) {
  const u32 at = begin(o, BMHD);
  u32 a;
  int i, r;
  w16(o, (u32)w);
  w16(o, (u32)h);
  w32(o, 0);
  w8(o, (u32)f->depth);
  w8(o, (u32)f->masking);
  w8(o, (u32)packed);
  w8(o, 0);
  w16(o, (u32)f->trans);
  w8(o, D.ax ? (u32)D.ax : 1);
  w8(o, D.ay ? (u32)D.ay : 1);
  w16(o, (u32)MAX(w, D.w));
  w16(o, (u32)MAX(h, D.h));
  end(o, at);
  a = begin(o, CMAP);
  for (i = 0; i < f->colours; ++i) {
    w8(o, c->rgb[i] >> 16);
    w8(o, c->rgb[i] >> 8);
    w8(o, c->rgb[i]);
  }
  end(o, a);
  a = begin(o, CAMG);
  w32(o, mode_bits(w, h, f->kind));
  end(o, a);
  if (grab) {
    a = begin(o, GRAB);
    w16(o, (u32)gx);
    w16(o, (u32)gy);
    end(o, a);
  }
  for (r = 0; r < NRANGES; ++r) {
    const struct Range *g = &c->range[r];
    int lo = -1, hi = -1, row = 1, n = 0;
    for (i = 0; i < BEADS; ++i) {
      if (g->bead[i] < 0) continue;
      if (lo < 0) lo = g->bead[i];
      else if (g->bead[i] != hi + 1) row = 0;
      hi = g->bead[i];
      ++n;
    }
    if (n && row) { /* what every other program knows */
      a = begin(o, CRNG);
      w16(o, 0);
      w16(o, (u32)ABS(g->rate) * 273);
      w16(o, (g->active ? 1u : 0) | (g->rate < 0 ? 2u : 0));
      w8(o, (u32)lo);
      w8(o, (u32)hi);
      end(o, a);
    }
    a = begin(o, NYXR);
    w16(o, (u32)g->rate);
    w16(o, (u32)g->active);
    w16(o, (u32)g->dither);
    w16(o, (u32)g->amount);
    for (i = 0; i < BEADS; ++i) w16(o, g->bead[i] < 0 ? 0xFFFF : (u32)g->bead[i]);
    for (i = 0; i < BEADS; ++i) w16(o, g->fade[i] < 0 ? 0xFFFF : (u32)g->fade[i]);
    end(o, a);
  }
}

/* One row as it goes into the file: colour numbers, HAM codes or colours. */
static void row_format(const struct Format *f, const px *s, int w, px *to, const struct Colours *c, int brush) {
  int x;
  if (f->kind == K_HAM6 || f->kind == K_HAM8) {
    static u8 v[MAXW];
    static px t[MAXW];
    for (x = 0; x < w; ++x) t[x] = brush && s[x] >> 24 > 127 ? 0 : s[x] & RGB_MASK;
    ham_row(t, v, 0, w, f->kind, c->rgb[0], c->rgb);
    for (x = 0; x < w; ++x) to[x] = v[x];
    return;
  }
  for (x = 0; x < w; ++x) to[x] = brush && s[x] >> 24 > 127 ? (f->masking == 2 ? (px)f->trans : 0) : s[x] & RGB_MASK;
}

static void write_body(struct Out *o, const struct Format *f, const px *p, int w, int h, const struct Colours *c, int brush, struct Planes *keep) {
  static px line[MAXW + 8];
  static u8 rows[33 * (MAXW / 8 + 8)];
  const int row = (w + 15) / 16 * 2;
  const int colours = ncol, fewer = (f->kind == K_HAM6 || f->kind == K_HAM8) && ncol != f->colours;
  u32 at = 0;
  int y, k, x;
  if (fewer) { /* only the colours that can be in such a picture */
    ncol = f->colours;
    colours_changed();
  }
  if (o) at = begin(o, BODY);
  for (y = 0; y < h; ++y) {
    const px *s = p + y * w;
    row_format(f, s, w, line, c, brush);
    row_to_planes(line, w, f->depth, row, rows);
    if (keep)
      for (k = 0; k < f->depth; ++k) copy_mem(plane_row(keep, k, y), rows + k * row, (u32)row);
    if (!o) continue;
    for (k = 0; k < f->depth; ++k) pack_row(o, rows + k * row, row);
    if (f->masking == 1) {
      for (x = 0; x < row; ++x) rows[x] = 0;
      for (x = 0; x < w; ++x)
        if (!brush || s[x] >> 24 < 128) rows[x >> 3] |= (u8)(0x80 >> (x & 7));
      pack_row(o, rows, row);
    }
  }
  if (o) end(o, at);
  if (fewer) ncol = colours, colours_changed();
}

static const char *write_to(const char *name, const struct Out *o) {
  const char *e = 0;
  const int f = f_open(name, 1);
  if (!f) return "The file cannot be created.";
  if (f_write(f, o->p, (int)o->n) != (int)o->n) e = cannot_write;
  f_close(f);
  if (e) f_delete(name);
  return e;
}
/* The old file stays until the new one is complete: a full disk does not cost what was there. */
const char *out_file(struct Out *o, const char *name) {
  const char *e = 0;
  char beside[PATH];
  int f, old = -1, at = 0, n;
  if (o->bad) return mem_put(o->p), no_memory;
  if ((f = f_open(name, 0)) != 0) old = f_size(f), f_close(f);
  for (n = 0; name[n] && n < PATH - 12; ++n)
    if (beside[n] = name[n], name[n] == '/' || name[n] == ':') at = n + 1;
  beside[at] = 0;
  str_add(beside + at, "nyx-new.tmp");
  if (old < 0 || name[n]) e = write_to(name, o);
  else if (!write_to(beside, o)) {
    if (!f_delete(name)) e = "The old file cannot be replaced.", f_delete(beside);
    else if (!f_rename(beside, name)) e = write_to(name, o), f_delete(beside);
  } else if ((u32)old >= o->n) e = write_to(name, o); /* no room for both, but for one */
  else e = "There is no room for the new file.\nThe old one is still there.";
  mem_put(o->p);
  return e;
}

u8 *ilbm_make(const px *p, int w, int h, int rgb, int as, const struct Brush *b, int *bytes) {
  struct Out o = {0, 0, 0, 0};
  struct Format f;
  u32 at;
  format_of(&f, rgb, as, b ? &b : 0, 1, ncol);
  at = begin(&o, FORM);
  w32(&o, ILBM);
  write_head(&o, &f, w, h, &C, b != 0, b ? b->hx : 0, b ? b->hy : 0, 1);
  write_body(&o, &f, p, w, h, &C, b != 0, 0);
  end(&o, at);
  *bytes = (int)o.n;
  if (o.bad) {
    mem_put(o.p);
    return 0;
  }
  return o.p;
}

const char *ilbm_save(const char *name, const px *p, int w, int h, int rgb, int as, const struct Brush *b) {
  struct Out o = {0, 0, 0, 0};
  int n;
  o.p = ilbm_make(p, w, h, rgb, as, b, &n);
  if (!o.p) return no_memory;
  o.n = (u32)n;
  return out_file(&o, name);
}

/* ---- ANIM: differences between frames, column by column ---- */

/* Method 5: bytes. */
static int undelta5(const u8 *d, u32 n, struct Planes *b, int xor) {
  int k, x;
  for (k = 0; k < b->depth && k < 8; ++k) {
    u32 at;
    const u8 *s, *last = d + n;
    if (n < 64) return 0;
    at = r32(d + k * 4);
    if (!at) continue;
    if (at >= n) return 0;
    s = d + at;
    for (x = 0; x < b->row; ++x) {
      u8 *to = plane_row(b, k, 0) + x, *stop = plane_row(b, k, 0) + (u32)b->row * (u32)b->h;
      int ops;
      if (s >= last) return 0;
      for (ops = *s++; ops > 0; --ops) {
        int c, v;
        if (s >= last) return 0;
        c = *s++;
        if (!c) { /* the same byte several times */
          if (last - s < 2) return 0;
          c = *s++;
          v = *s++;
          for (; c > 0; --c, to += b->row) {
            if (to >= stop) return 0;
            *to = (u8)(xor ? *to ^ v : v);
          }
        } else if (c & 0x80) {
          for (c &= 0x7F; c > 0; --c, to += b->row) {
            if (to >= stop || s >= last) return 0;
            *to = (u8)(xor ? *to ^ *s : *s);
            ++s;
          }
        } else to += c * b->row;
      }
    }
  }
  return 1;
}

/* Methods 7 and 8: words or longwords; 7 keeps the data apart from the codes. */
static int undelta78(const u8 *d, u32 n, struct Planes *b, int longs, int method) {
  int k, x;
  const u8 *last = d + n;
  for (k = 0; k < b->depth && k < 8; ++k) {
    const u8 *s, *v;
    u32 at, dat;
    if (n < 64) return 0;
    at = r32(d + k * 4);
    dat = r32(d + 32 + k * 4);
    if (!at) continue;
    if (at >= n || dat >= n) return 0;
    s = d + at;
    v = d + dat;
    for (x = 0; x < b->row;) {
      const int size = longs && b->row - x >= 4 ? 4 : 2, code = method == 7 ? 1 : size;
      const u32 top = code == 1 ? 0x80 : code == 2 ? 0x8000 : 0x80000000u;
      u8 *to = plane_row(b, k, 0) + x, *stop = plane_row(b, k, 0) + (u32)b->row * (u32)b->h;
      u32 ops, c;
      int i;
#define CODE(r)                                                     \
  do {                                                              \
    if (last - s < code) return 0;                                  \
    r = code == 1 ? *s : code == 2 ? r16(s) : r32(s);               \
    s += code;                                                      \
  } while (0)
      const u8 **data = method == 7 ? &v : &s;
      CODE(ops);
      for (; ops > 0; --ops) {
        CODE(c);
        if (!c) {
          CODE(c);
          if (last - *data < size) return 0;
          for (; c > 0; --c, to += b->row) {
            if (to >= stop) return 0;
            for (i = 0; i < size; ++i) to[i] = (*data)[i];
          }
          *data += size;
        } else if (c & top) {
          for (c &= ~top; c > 0; --c, to += b->row) {
            if (to >= stop || last - *data < size) return 0;
            for (i = 0; i < size; ++i) to[i] = (*data)[i];
            *data += size;
          }
        } else {
          if (c > (u32)b->h) return 0;
          to += c * (u32)b->row;
        }
      }
#undef CODE
      x += size;
    }
  }
  return 1;
}

/* The difference from a to b with method 5. */
static void delta5(struct Out *o, const struct Planes *a, const struct Planes *b) {
  const u32 at = begin(o, DLTA);
  int k, x, y, i;
  for (i = 0; i < 16; ++i) w32(o, 0);
  for (k = 0; k < b->depth; ++k) {
    const u8 *p = plane_row(a, k, 0), *q = plane_row(b, k, 0);
    const u32 start = o->n;
    int any = 0;
    for (x = 0; x < b->row; ++x) {
      const u8 *u = p + x, *v = q + x;
      const int s = b->row;
      u32 ops_at;
      int ops = 0;
      if (!grow(o, (u32)b->h * 3 + 16)) return;
      ops_at = o->n++;
      for (y = 0; y < b->h;) {
        int n = 0;
        while (y + n < b->h && u[(y + n) * s] == v[(y + n) * s]) ++n;
        if (y + n >= b->h) break; /* the rest is as it was */
        y += n;
        for (; n > 0; n -= 127) o->p[o->n++] = (u8)MIN(n, 127), ++ops;
        for (n = 1; y + n < b->h && n < 255 && v[(y + n) * s] == v[y * s]; ++n) {}
        if (n >= 4) {
          o->p[o->n++] = 0;
          o->p[o->n++] = (u8)n;
          o->p[o->n++] = v[y * s];
          y += n;
        } else {
          const u32 c = o->n++;
          n = 0;
          while (y < b->h && n < 127) { /* until it pays to stop */
            if (y + 2 < b->h && u[y * s] == v[y * s] && u[(y + 1) * s] == v[(y + 1) * s] && u[(y + 2) * s] == v[(y + 2) * s]) break;
            if (y + 3 < b->h && v[y * s] == v[(y + 1) * s] && v[y * s] == v[(y + 2) * s] && v[y * s] == v[(y + 3) * s]) break;
            o->p[o->n++] = v[y * s];
            ++y;
            ++n;
          }
          if (!n) o->p[o->n++] = v[y++ * s], n = 1;
          o->p[c] = (u8)(0x80 | n);
        }
        ++ops;
      }
      if (ops > 255) { /* too many for one column: store it as it is */
        o->n = ops_at + 1;
        for (ops = 0, y = 0; y < b->h; ++ops) {
          const int n = MIN(b->h - y, 127);
          o->p[o->n++] = (u8)(0x80 | n);
          for (i = 0; i < n; ++i) o->p[o->n++] = v[y++ * s];
        }
      }
      o->p[ops_at] = (u8)ops;
      if (ops) any = 1;
    }
    if (any) patch32(o, at + (u32)k * 4, start - at);
    else o->n = start; /* this plane has not changed */
  }
  end(o, at);
}

/* ---- frames in and out ---- */

struct Reader { u8 *d; u32 n, at; struct Planes b[2]; struct Image im; int turn, started, ham, count, delay, shown, rate, twice, n_read, raw; };

static void reader_end(struct Reader *r) {
  mem_put(r->b[0].p);
  mem_put(r->b[1].p);
  mem_put(r->d);
  mem_put(r->im.p);
  r->b[0].p = r->b[1].p = r->d = 0;
  r->im.p = 0;
}

/* The next frame goes to im.p. Returns 1, or 0 at the end; *e says what was wrong. */
static int reader_next(struct Reader *r, const char **e, struct Chunks *k) {
  u32 len;
  const u8 *f;
  int y, i, bad = 0;
  *e = 0;
  for (;;) {
    if (r->at + 12 > r->n) return 0;
    f = r->d + r->at;
    len = MIN(r32(f + 4), r->n - r->at - 8);
    r->at += 8 + len + (len & 1);
    if (r32(f) == FORM && len >= 4 && r32(f + 8) == ILBM) break;
  }
  r->im.has_colours = 0;
  read_chunks(f + 12, len - 4, k, &r->im);
  r->delay = k->anhd ? (int)r32(k->anhd + 14) : 0;
  if (!r->started) {
    *e = head_read(k, &r->im);
    if (*e) return 0;
    if (!k->body) {
      *e = file_cut;
      return 0;
    }
    if (!planes_new(&r->b[0], r->im.w, r->im.h, r->im.depth) || !planes_new(&r->b[1], r->im.w, r->im.h, r->im.depth)) {
      *e = no_memory;
      return 0;
    }
    r->ham = image_kind(k, &r->im);
    *e = body_read(k, &r->im, &r->b[0], 0);
    if (*e) return 0;
    copy_mem(r->b[1].p, r->b[0].p, (u32)r->b[0].row * (u32)r->im.h * (u32)r->im.depth);
    r->started = 1;
    r->turn = 1;
    r->shown = 0;
    return 1;
  }
  if (!k->anhd) return 0;
  {
    const int op = k->anhd[0], from = k->anhd[18];
    const u32 bits = r32(k->anhd + 20);
    struct Planes *b = &r->b[from == 1 ? r->turn ^ 1 : r->turn];
    r->shown = from == 1 ? r->turn ^ 1 : r->turn;
    if (k->body && !op) {
      mem_put(r->im.p);
      r->im.p = 0;
      if (!k->bmhd) {
        *e = file_cut;
        return 0;
      }
      *e = body_read(k, &r->im, b, 0);
      if (*e) return 0;
    } else {
      if (k->dlta) {
        if (op == 5) bad = !undelta5(k->dlta, k->dlta_n, b, (int)(bits >> 1) & 1);
        else if (op == 7 || op == 8) bad = !undelta78(k->dlta, k->dlta_n, b, (int)bits & 1, op);
        else {
          *e = "This method of animation is not known.";
          return 0;
        }
      }
      if (bad) {
        *e = file_cut;
        return 0;
      }
      if (r->im.has_colours) image_kind(k, &r->im);
      for (y = 0; y < r->im.h && !r->raw; ++y) { /* to pixels */
        const u8 *pl[32];
        px *to = r->im.p + y * r->im.w;
        for (i = 0; i < r->im.depth; ++i) pl[i] = plane_row(b, i, y);
        planes_to_row(pl, r->im.w, r->im.depth, to);
        row_finish(&r->im, to, r->im.w, r->ham);
      }
    }
    if (from != 1) r->turn ^= 1;
  }
  return 1;
}

static const char *reader_open(struct Reader *r, const char *name) {
  u8 *z = (u8 *)r;
  int n, i;
  for (i = 0; i < (int)sizeof(*r); ++i) z[i] = 0;
  r->im.c = C;
  r->d = file_read(name, &n);
  if (!r->d) return "The file cannot be read.";
  r->n = (u32)n;
  r->at = 12;
  if (n < 24 || r32(r->d) != FORM || r32(r->d + 8) != ANIM) return "This is not an animation.";
  for (i = 12; i + 12 < n; i += 8 + (int)((r32(r->d + i + 4) + 1) & ~1u)) { /* how many frames */
    if (r32(r->d + i) == FORM) ++r->count;
    if (r32(r->d + i + 4) > (u32)n) break;
  }
  return 0;
}

/* One more frame, in the order of the file. The page has the size and format already. */
const char *frame_take(struct Incoming *in, const struct Image *im, int delay) {
  const int first = !in->n;
  int x, y;
  if (first) {
    in->from = in->append ? nframes : 0;
    if (in->append) frame_go(nframes - 1);
  }
  if (!first || in->append) {
    if (!frames_insert(nframes, 1)) return "The memory is full. Only the first part has been loaded.";
    frame_go(nframes - 1);
  }
  if (im->has_colours && !P.rgb && !in->append) { /* only a new palette is worth keeping */
    int diff = 0;
    for (x = 0; x < 256; ++x) {
      if (in->seen && in->pal[x] != im->c.rgb[x]) diff = 1;
      in->pal[x] = im->c.rgb[x];
    }
    if (diff) {
      for (x = 0; x < nframes; ++x)
        if (!frames[x].pal) {
          frames[x].pal = mem_get(1024);
          if (frames[x].pal) copy_mem(frames[x].pal, C.rgb, 1024);
        }
    }
    if (frames[frame].pal) copy_mem(frames[frame].pal, in->pal, 1024);
    if (diff || !in->seen) {
      copy_mem(C.rgb, in->pal, 1024);
      colours_changed();
    }
    in->seen = 1;
  }
  for (y = 0; y < P.h; ++y) {
    px *work = P.work + y * P.w, *base = P.base + y * P.w;
    const int n = y < im->h ? MIN(P.w, im->w) : 0;
    const px *s = im->p + y * im->w;
    if (im->rgb == P.rgb && (P.rgb || !in->append))
      for (x = n; x > 0; --x) {
        const px c = *s++ & RGB_MASK;
        *work++ = c;
        *base++ = c;
      }
    else if (P.rgb)
      for (x = n; x > 0; --x) *work++ = *base++ = im->c.rgb[*s++ & 255];
    else {
      px last = 0, as = 0;
      for (x = 0; x < n; ++x) {
        const px c = *s++ & RGB_MASK;
        if (!x || c != last) {
          last = c;
          as = im->rgb ? (px)nearest(c) : im->c.rgb[c & 255] != C.rgb[c & 255] ? (px)nearest(im->c.rgb[c & 255]) : c;
        }
        *work++ = *base++ = as;
      }
    }
    for (x = P.w - n; x > 0; --x) *work++ = *base++ = bg;
  }
  frames[frame].delay = delay;
  ++in->n;
  return 0;
}

static int ended_twice(const struct Reader *r, const u32 *sums, int n) { /* files for endless playing have the first two frames once more at the end */
  return n > 3 && r->b[0].p && sums[0] == sums[2] && sums[1] == sums[3];
}
static u32 sum_of(const u8 *p, u32 n) {
  u32 a = 1, b = 0;
  const u32 *s = (const u32 *)(const void *)p;
  for (n >>= 2; n; --n) a = (a << 5 | a >> 27) + *s++, b += a;
  return a ^ b;
}

/* How fast: most frames have the same time, and only what is different is kept with the frame. */
static int usual_time(const int *t, int n) {
  int best = 0, most = 0, i, k;
  for (i = 0; i < MIN(n, 50); ++i) {
    int same = 0;
    for (k = 0; k < n; ++k) same += t[k] == t[i];
    if (same > most) most = same, best = t[i];
  }
  return best;
}

struct Colours anim_ranges;

/* The sound of an IFF ANIM: in each frame first all of the left side, then all of the right one. It becomes pairs of 16 bits. */
struct Sounds { struct Out o; int bits, sides, rate; u32 end[2]; }; /* end: before the last frame, and the one before that */
static void sound_part(struct Sounds *z, const struct Chunks *k) {
  int i, n, side;
  if (k->sxhd && !z->bits) {
    z->bits = r32(k->sxhd + 10) ? -1 : k->sxhd[0], z->sides = k->sxhd[15] == 2 ? 2 : 1, z->rate = (int)r32(k->sxhd + 16);
    if ((z->bits != 8 && z->bits != 16) || z->rate < 1000 || z->rate > 200000) z->bits = -1;
  }
  z->end[1] = z->end[0], z->end[0] = z->o.n;
  if (!k->sbdy || z->bits < 8 || z->o.bad) return;
  n = (int)k->sbdy_n / (z->bits / 8) / z->sides;
  if (!grow(&z->o, (u32)n * 4)) return;
  for (i = 0; i < n; ++i)
    for (side = 0; side < 2; ++side) {
      const int at = i + (side && z->sides == 2 ? n : 0);
      if (z->bits == 8) w8(&z->o, k->sbdy[at]), w8(&z->o, 0);
      else w16(&z->o, r16(k->sbdy + at * 2));
    }
}

static const char *frames_read(struct Reader *r, const char *e, struct Incoming *in, struct Reel *reel, int *rate, struct Sounds *snd) {
  struct Chunks k;
  int n = 0, i, usual, *times = mem_get((u32)MAX(r->count, 1) * sizeof(int));
  u32 sums[4] = {0, 0, 0, 0}, pal[256];
  if (!e && !times) e = no_memory;
  r->raw = reel != 0;
  while (!e && reader_next(r, &e, &k)) {
    sums[2] = sums[3];
    sums[3] = r->im.depth >= 24 ? sum_of((const u8 *)r->im.p, (u32)(r->im.w * r->im.h) * 4) : sum_of(r->b[r->shown].p, (u32)r->b[0].row * (u32)r->im.h * (u32)r->im.depth);
    if (n < 2) sums[n] = sums[3];
    if (n < r->count) times[n] = r->delay;
    if (!n) r->rate = k.rate, anim_ranges = r->im.c;
    sound_part(snd, &k);
    if (reel) {
      const int kind = r->im.kind;
      if (!n) {
        if (r->im.w > MAXW || r->im.h > MAXH || !reel_start(reel, kind, kind == K_RGB24 ? 24 : r->im.depth, r->im.w, r->im.h)) e = no_memory;
        else {
          reel->id = k.camg;
          if (k.bmhd[14] && k.bmhd[15]) reel->ax = k.bmhd[14], reel->ay = k.bmhd[15];
          reel->sw = (int)r16(k.bmhd + 16), reel->sh = (int)r16(k.bmhd + 18);
        }
      }
      for (i = 0; i < 256; ++i) pal[i] = r->im.c.rgb[i] & RGB_MASK;
      if (!e) {
        u8 *const to = reel_room(reel);
        if (kind == K_RGB24) {
          const u32 size = reel->stride * (u32)reel->rows;
          int x, y;
          for (y = 0; y < r->im.h; ++y)
            for (x = 0; x < r->im.w; ++x) {
              const px c = r->im.p[y * r->im.w + x];
              u8 *const p = to + (u32)y * reel->stride + x;
              p[0] = PR(&c), p[size] = PG(&c), p[size * 2] = PB(&c);
            }
        } else {
          const struct Planes *const b = &r->b[r->shown];
          int p, y;
          u8 *at = to;
          for (p = 0; p < MIN(reel->planes, b->depth); ++p)
            for (y = 0; y < b->h; ++y, at += reel->stride) copy_mem(at, plane_row(b, p, y), MIN((u32)b->row, reel->stride));
        }
        if (!reel_add(reel, r->delay, pal, 0)) e = "The memory is full. Only the first part has been loaded.";
      }
    } else e = frame_take(in, &r->im, r->delay);
    if (e) break;
    ++n;
    if (progress && !progress("Loading", n, MAX(r->count, n))) break;
  }
  n = MIN(n, r->count);
  usual = times && n ? usual_time(times, n) : 0;
  *rate = r->rate > 0 && r->rate <= 60 ? r->rate : usual > 0 ? CLAMP(60 / usual, 1, 60) : 15;
  for (i = 0; i < n; ++i) {
    int *const t = reel ? &reel->rec[i].hold : &frames[in->from + i].delay;
    if (*t == usual) *t = 0;
  }
  r->twice = !e && ended_twice(r, sums, n);
  mem_put(times);
  r->n_read = n;
  return e;
}

const char *anim_load(const char *name, int append) {
  static struct Reader r;
  struct Incoming in = {0, 0, 0, 0, {0}};
  const char *e = reader_open(&r, name);
  int rate;
  struct Sounds snd = {{0, 0, 0, 0}, 0, 0, 0, {0, 0}};
  in.append = append;
  e = frames_read(&r, e, &in, 0, &rate, &snd);
  if (r.twice) snd.o.n = snd.end[1]; /* the first two frames once more */
  if (in.n && !append) {
    sound_drop(&SND);
    if (snd.o.n) sound_take(&SND, snd.o.p, (int)snd.o.n / 4, snd.rate);
  }
  mem_put(snd.o.p);
  if (in.n) {
    frame_keep();
    if (r.twice) frames_remove(nframes - 2, 2);
    if (!append) play_rate = rate;
    frame_go(append ? in.from : 0);
    undo_clear();
  } else if (!e) e = file_cut;
  reader_end(&r);
  return e;
}

const char *anim_reel(const char *name, struct Reel *reel) {
  static struct Reader r;
  static const struct Reel none;
  const char *e = reader_open(&r, name);
  int rate;
  struct Sounds snd = {{0, 0, 0, 0}, 0, 0, 0, {0, 0}};
  *reel = none;
  e = frames_read(&r, e, 0, reel, &rate, &snd);
  reel->rate = rate;
  if (r.twice) snd.o.n = snd.end[1];
  if (!r.n_read && !e) e = file_cut;
  if (!reel->n || !reel_close(reel, r.twice)) {
    reel_free(reel);
    if (!e) e = no_memory;
  } else if (snd.o.n) {
    static struct Sound s;
    sound_drop(&s);
    if (!sound_take(&s, snd.o.p, (int)snd.o.n / 4, snd.rate)) reel_sound(reel, &s, 0);
    sound_drop(&s);
  }
  mem_put(snd.o.p);
  reader_end(&r);
  return e;
}

static void anhd(struct Out *o, int op, int w, int h, u32 time, int delay) {
  const u32 at = begin(o, ANHD);
  int i;
  w8(o, (u32)op);
  w8(o, 0xFF);
  w16(o, (u32)w);
  w16(o, (u32)h);
  w32(o, 0);
  w32(o, time);
  w32(o, (u32)delay);
  w8(o, 0); /* against the frame before the last */
  w8(o, 0);
  w32(o, 0);
  for (i = 0; i < 16; ++i) w8(o, 0);
  end(o, at);
}

static void sound_out(struct Out *o, const s16 *pcm, int a, int b, int from) { /* eight bits: the programs that know this chunk want no more */
  const u32 at = begin(o, SBDY);
  int side, i;
  for (side = 0; side < 2; ++side)
    for (i = a - from; i < b - from; ++i) w8(o, (u32)(CLAMP(pcm[i * 2 + side] + 128, -32768, 32767) >> 8));
  end(o, at);
}

/* Frames from a to b of the picture, or all cels of the brush. */
static const char *anim_write(const char *name, int from, int to, int as, int brush) {
  struct Out o = {0, 0, 0, 0};
  struct Format f;
  struct Planes b[3];
  const int n = brush ? ncels : to - from + 1, rgb = P.rgb;
  int w = P.w, h = P.h, i, k, x, y;
  u32 all, form, time = 0;
  px *page = 0;
  const char *e = 0;
  struct Colours *col = mem_get(sizeof(*col));
  const int long_ = brush ? 0 : frame_samples(to + 1, play_rate) - frame_samples(from, play_rate);
  s16 *const pcm = brush ? 0 : sound_fit(&SND, frame_samples(from, play_rate), long_, frame_samples(MAX(SND.start, 1) - 1, play_rate));
  b[0].p = b[1].p = b[2].p = 0;
  if (!col) return mem_put(pcm), no_memory;
  *col = C;
  if (brush) {
    w = h = 1;
    for (i = 0; i < n; ++i) w = MAX(w, cels[i]->w), h = MAX(h, cels[i]->h);
    page = mem_get((u32)(w * h) * 4);
    if (!page) e = no_memory;
  }
  format_of(&f, rgb, as, brush ? (const struct Brush *const *)cels : 0, n, ncol);
  if (f.masking == 1 && f.depth <= 8) f.masking = 2, f.trans = bgi % ncol; /* the differences have no mask */
  for (i = 0; i < 3 && !e; ++i)
    if (!planes_new(&b[i], w, h, f.depth)) e = no_memory;
  all = begin(&o, FORM);
  w32(&o, ANIM);
  for (i = 0; i < n + (n > 1 ? 2 : 0) && !e; ++i) { /* the first two once more, so that it can go round */
    const int j = i % n, delay = brush ? 2 : frames[from + j].delay > 1 ? frames[from + j].delay : MAX(60 / MAX(play_rate, 1), 1);
    const px *p;
    struct Planes t;
    if (brush) {
      fill32(page, w * h, CLEAR);
      for (y = 0; y < cels[j]->h; ++y)
        for (x = 0; x < cels[j]->w; ++x) page[y * w + x] = cels[j]->p[y * cels[j]->w + x];
      p = page;
    } else {
      p = frame_peek(from + j);
      if (frames[from + j].pal) copy_mem(col->rgb, frames[from + j].pal, 1024);
    }
    form = begin(&o, FORM);
    w32(&o, ILBM);
    if (!i) {
      write_head(&o, &f, w, h, col, brush, brush ? cels[0]->hx : 0, brush ? cels[0]->hy : 0, 1);
      anhd(&o, 0, w, h, 0, delay);
      k = (int)begin(&o, DPAN);
      w16(&o, 4);
      w16(&o, (u32)n);
      w8(&o, (u32)(brush ? 30 : play_rate));
      w8(&o, 0);
      w16(&o, 0);
      end(&o, (u32)k);
      if (pcm) {
        k = (int)begin(&o, SXHD);
        w8(&o, 8), w8(&o, 64); /* bits, volume */
        w32(&o, (u32)frame_samples(1, play_rate)), w32(&o, 3546895 / SOUND_RATE), w32(&o, 0); /* for a frame; period; not packed */
        w8(&o, 2), w8(&o, 2), w32(&o, SOUND_RATE), w16(&o, 0); /* stereo */
        end(&o, (u32)k);
        sound_out(&o, pcm, frame_samples(from, play_rate), frame_samples(from + 1, play_rate), frame_samples(from, play_rate));
      }
      if (brush) {
        k = (int)begin(&o, NYXA);
        w16(&o, (u32)cel_duration);
        w16(&o, (u32)cel_dir);
        end(&o, (u32)k);
      }
      write_body(&o, &f, p, w, h, col, brush, f.depth <= 8 ? &b[0] : 0);
      if (f.depth <= 8) copy_mem(b[1].p, b[0].p, (u32)b[0].row * (u32)h * (u32)f.depth);
    } else if (f.depth > 8) { /* whole pictures: the differences are only for eight planes */
      anhd(&o, 0, w, h, time, delay);
      if (pcm) sound_out(&o, pcm, frame_samples(from + j, play_rate), frame_samples(from + j + 1, play_rate), frame_samples(from, play_rate));
      k = (int)o.n;
      write_head(&o, &f, w, h, col, 0, 0, 0, 1);
      write_body(&o, &f, p, w, h, col, brush, 0);
    } else {
      anhd(&o, 5, w, h, time, delay);
      if (pcm) sound_out(&o, pcm, frame_samples(from + j, play_rate), frame_samples(from + j + 1, play_rate), frame_samples(from, play_rate));
      if (!brush && frames[from + j].pal) {
        k = (int)begin(&o, CMAP);
        for (x = 0; x < f.colours; ++x) {
          w8(&o, col->rgb[x] >> 16);
          w8(&o, col->rgb[x] >> 8);
          w8(&o, col->rgb[x]);
        }
        end(&o, (u32)k);
      }
      write_body(0, &f, p, w, h, col, brush, &b[2]);
      delta5(&o, &b[0], &b[2]); /* b[0]: two frames ago, b[1]: the last one */
      t = b[0];
      b[0] = b[1];
      b[1] = b[2];
      b[2] = t;
    }
    end(&o, form);
    time += (u32)delay;
    if (o.bad) e = no_memory;
    else if (progress && !progress("Saving", i + 1, n + 2)) e = "Stopped. Nothing has been saved.";
  }
  end(&o, all);
  for (i = 0; i < 3; ++i) mem_put(b[i].p);
  mem_put(pcm);
  mem_put(page);
  mem_put(col);
  if (e) {
    mem_put(o.p);
    return e;
  }
  return out_file(&o, name);
}

const char *anim_save(const char *name, int from, int to, int as) { return anim_write(name, from, to, as, 0); }
const char *cels_save(const char *name) { return ncels ? anim_write(name, 0, 0, AS_PAGE, 1) : "There is no animated brush."; }

const char *cels_load(const char *name) {
  static struct Reader r;
  struct Chunks k;
  const char *e = reader_open(&r, name);
  struct Brush **list = 0;
  int n = 0, room = 0, i, dur = 0, dir = 1, hx = 0, hy = 0;
  while (!e && reader_next(&r, &e, &k)) {
    struct Brush *b;
    if (n == room) {
      struct Brush **l = mem_get((u32)(room + 64) * sizeof(*l));
      if (!l) {
        e = no_memory;
        break;
      }
      for (i = 0; i < n; ++i) l[i] = list[i];
      mem_put(list);
      list = l;
      room += 64;
    }
    b = brush_new(r.im.w, r.im.h);
    if (!b) {
      e = no_memory;
      break;
    }
    if (!n) {
      hx = k.has_grab ? k.grab_x : r.im.w / 2;
      hy = k.has_grab ? k.grab_y : r.im.h / 2;
      if (k.nyxa) dur = (int)r16(k.nyxa), dir = (s16)r16(k.nyxa + 2);
    }
    b->hx = hx;
    b->hy = hy;
    b->rgb = r.im.rgb;
    for (i = 0; i < 256; ++i) b->pal[i] = r.im.c.rgb[i];
    for (i = 0; i < b->w * b->h; ++i) {
      const px c = r.im.p[i];
      b->p[i] = r.im.masked == 2 && !r.im.rgb && c == (px)r.im.trans ? CLEAR : c;
    }
    list[n++] = b;
    if (progress && !progress("Loading", n, MAX(r.count, n))) break;
  }
  reader_end(&r);
  if (!n) {
    mem_put(list);
    return e ? e : file_cut;
  }
  if (n > 3) {
    int same = 1;
    for (i = 0; i < list[0]->w * list[0]->h && same; ++i) same = list[0]->p[i] == list[n - 2]->p[i] && list[1]->p[i] == list[n - 1]->p[i];
    if (same) {
      brush_free(list[--n]);
      brush_free(list[--n]);
    }
  }
  cels_free();
  cels = list;
  ncels = n;
  for (i = 0; i < n; ++i) brush_convert(cels[i]);
  cel_duration = dur > 0 ? dur : n;
  cel_dir = dir >= -2 && dir <= 2 && dir ? dir : 1;
  cel = 0;
  anim_brush = 1;
  brush_kind = B_CUSTOM;
  return e;
}
