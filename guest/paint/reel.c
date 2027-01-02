/* Animations as the display needs them. See reel.h for the format. */
#include "reel.h"

#define NYXM 0x4E59584Du
#define NMHD 0x4E4D4844u
#define INDX 0x494E4458u
#define RECS 0x52454353u
#define SOND 0x534F4E44u
#define FORM 0x464F524Du

/* ---- the changes ---- */

#ifdef __mc68000__
void xor_longs(u32 *to, const u32 *from, int n); /* start.S */
void put_longs(u32 *to, const u32 *from, int n);
const u32 *xor_runs(u32 *to, const u32 *d, int n);
void join24(u32 *to, const u8 *red, const u8 *green, const u8 *blue, int n);
#define HI(p) (((const u16 *)(const void *)(p))[0])
#define LO(p) (((const u16 *)(const void *)(p))[1])
#else
static void xor_longs(u32 *to, const u32 *from, int n) {
  while (n--) *to++ ^= *from++;
}
static void put_longs(u32 *to, const u32 *from, int n) {
  while (n--) *to++ = *from++;
}
#define HI(p) r16((const u8 *)(p))
#define LO(p) r16((const u8 *)(p) + 2)
#endif

/* While playing, a copy of every plane in Fast RAM: with it slow display memory is only written, never read. */
static u8 *const *copies;

#ifndef __mc68000__
static void join24(u32 *to, const u8 *red, const u8 *green, const u8 *blue, int n) {
  while (n--) *to++ = (u32)*red++ << 16 | (u32)*green++ << 8 | *blue++;
}

static const u32 *xor_runs(u32 *to, const u32 *d, int n) {
  for (; n > 0; --n) {
    const u32 len = LO(d);
    to += HI(d);
    ++d;
    if (len & 0x8000) {
      const u32 v = *d++;
      int i = (int)(len & 0x7FFF);
      do *to++ ^= v;
      while (--i);
    } else {
      xor_longs(to, d, (int)len);
      to += len;
      d += len;
    }
  }
  return d;
}
#endif

static void apply(const struct Reel *r, const u32 *d, u8 *const *plane, u32 stride, int rows, int longs) {
  int k;
  for (k = 0; k < r->planes; ++k) {
    u8 *at = plane[k], *at2 = copies ? copies[k] : 0;
    int y = 0;
    for (;;) {
      int n = (int)LO(d);
      u32 *to, *to2;
      if (!n) break;
      y += (int)HI(d);
      at += HI(d) * stride;
      if (at2) at2 += HI(d) * stride;
      ++d;
      to = (u32 *)(void *)at, to2 = (u32 *)(void *)at2;
      if (y < rows && r->stride <= (u32)longs * 4 && !to2) d = xor_runs(to, d, n);
      else if (y < rows && r->stride <= (u32)longs * 4)
        for (; n > 0; --n) {
          const int m = (int)(LO(d) & 0x7FFF);
          to += HI(d);
          to2 += HI(d);
          if (LO(d) & 0x8000) {
            const u32 v = d[1];
            int i = m;
            do *to2++ ^= v;
            while (--i);
            d += 2;
          } else {
            xor_longs(to2, d + 1, m);
            to2 += m, d += 1 + m;
          }
          put_longs(to, to2 - m, m);
          to += m;
        }
      else { /* larger than the display */
        int x = 0;
        for (; n > 0; --n) {
          const u32 len = LO(d);
          const int m = (int)(len & 0x7FFF);
          int i;
          x += (int)HI(d);
          ++d;
          if (y < rows)
            for (i = 0; i < m && x + i < longs; ++i) {
              const u32 v = d[len & 0x8000 ? 0 : i];
              if (to2) to[x + i] = to2[x + i] ^= v;
              else to[x + i] ^= v;
            }
          x += m;
          d += len & 0x8000 ? 1 : m;
        }
      }
    }
    ++d;
  }
}

/* Whether the changes stay inside of the planes. */
static int valid(const struct Reel *r, const u8 *d, u32 n) {
  const u8 *const end = d + n;
  int k;
  if (n & 3) return 0;
  for (k = 0; k < r->planes; ++k) {
    u32 y = 0;
    for (;;) {
      u32 x = 0, s;
      if (end - d < 4) return 0;
      s = r16(d + 2), y += r16(d);
      d += 4;
      if (!s) break;
      if (y >= (u32)r->rows) return 0;
      for (; s; --s) {
        u32 len;
        if (end - d < 4) return 0;
        len = r16(d + 2), x += r16(d);
        d += 4;
        x += len & 0x7FFF;
        if (!(len & 0x7FFF) || x > r->stride / 4) return 0;
        if (len & 0x8000) len = 1;
        if ((u32)(end - d) < len * 4) return 0;
        d += len * 4;
      }
    }
  }
  return 1;
}

static void head_put(u32 *p, int a, int b) {
  u8 *const q = (u8 *)p;
  q[0] = (u8)(a >> 8), q[1] = (u8)a, q[2] = (u8)(b >> 8), q[3] = (u8)b;
}

/* From frame a to frame b. */
static int changes(struct Reel *r, const u8 *a, const u8 *b) {
  struct Out *const o = &r->out;
  const int longs = (int)(r->stride / 4);
  int k, y;
  o->n = 0;
  for (k = 0; k < r->planes; ++k) {
    int last = 0;
    for (y = 0; y < r->rows; ++y, a += r->stride, b += r->stride) {
      const u32 *const p = (const u32 *)(const void *)a, *const q = (const u32 *)(const void *)b;
      u32 *d, *head = 0;
      int x = 0, from = 0, spans = 0;
      for (;;) {
        int e, gap = 0;
        if (x < longs) x += same_longs(p + x, q + x, longs - x);
        if (x == longs) break;
        if (!head) {
          if (!grow(o, (u32)longs * 8 + 16)) return 0;
          head = d = (u32 *)(void *)(o->p + o->n);
          ++d;
        }
        /* the end of the span: three longwords in a row without a change */
        for (e = x + 1; e < longs && gap < 3; ++e) gap = p[e] == q[e] ? gap + 1 : 0;
        e -= gap;
        while (x < e) {
          const u32 v = p[x] ^ q[x];
          int n;
          for (n = x + 1; n < e && (p[n] ^ q[n]) == v; ++n) {}
          n -= x;
          if (n >= 6) {
            head_put(d++, x - from, 0x8000 | n);
            *d++ = v;
          } else {
            u32 *const at = d++;
            int same = 1;
            for (n = x; n < e; ++n) { /* until there are enough of one value */
              const u32 c = p[n] ^ q[n];
              same = n > x && c == d[-1] ? same + 1 : 1;
              if (same == 6) {
                n -= 5;
                d -= 5;
                break;
              }
              *d++ = c;
            }
            n -= x;
            head_put(at, x - from, n);
          }
          x += n;
          from = x;
          ++spans;
        }
      }
      if (!head) continue;
      head_put(head, y - last, spans);
      last = y;
      o->n = (u32)((u8 *)d - o->p);
    }
    if (!grow(o, 16)) return 0;
    w32(o, 0);
  }
  return !o->bad;
}

/* ---- making one ---- */

static int sizes_for(struct Reel *t);

int reel_start(struct Reel *r, int kind, int depth, int w, int h) {
  static const struct Reel none;
  int i;
  *r = none;
  r->kind = kind, r->depth = depth, r->w = w, r->h = h, r->sw = D.w, r->sh = D.h;
  r->ax = MAX(D.ax, 1), r->ay = MAX(D.ay, 1);
  r->rate = 15;
  r->held[0] = r->held[1] = -1;
  if (!sizes_for(r)) return 0;
  for (i = 0; i < 3; ++i)
    if (!(r->buf[i] = mem_get(r->stride * (u32)r->rows * (u32)r->planes))) {
      reel_free(r);
      return 0;
    }
  return 1;
}
static u32 block_bytes(const struct Reel *r) { return r->stride * (u32)r->rows * (u32)r->planes; }
void reel_planes(const struct Reel *r, u8 *at, u8 **plane) {
  int k;
  for (k = 0; k < 10; ++k) plane[k] = k < r->planes ? at + r->stride * (u32)r->rows * (u32)k : 0;
}
static u8 *block(struct Reel *r, int i) { return r->buf[i % 3]; }
u8 *reel_room(struct Reel *r) {
  u8 *const b = block(r, r->n);
  fill32((px *)(void *)b, (int)(block_bytes(r) / 4), 0);
  return b;
}

static int record_keep(struct Record *c, const void *d, u32 n) { /* in Fast RAM it need not be fetched before it is used, but there must be enough left for other things */
  if (mem_free(1) > 12000 + n / 1024 && (c->p = mem_get(n))) copy_mem(c->p, d, n);
  else if (store_new(&c->s, n)) store_put(&c->s, 0, d, n);
  else if ((c->p = mem_get(n))) copy_mem(c->p, d, n);
  else return 0;
  return 1;
}

static int record_new(struct Reel *r, int i) {
  static const struct Record none;
  if (i >= r->room) {
    const int n = MAX(i + 32, r->room * 2);
    struct Record *l = mem_get((u32)n * sizeof(*l));
    if (!l) return 0;
    copy_mem(l, r->rec, (u32)r->room * sizeof(*l));
    mem_put(r->rec);
    r->rec = l;
    r->room = n;
  }
  r->rec[i] = none;
  if (!record_keep(&r->rec[i], r->out.p, r->out.n)) return 0;
  r->rec[i].bytes = r->out.n;
  r->most = MAX(r->most, r->out.n);
  return 1;
}

static u8 *zeros; /* as large as a frame, only while one is made */
static u32 nzeros;
static int from_zero(struct Reel *r, const u8 *b) {
  int ok;
  if (nzeros != block_bytes(r)) {
    mem_put(zeros);
    zeros = mem_get(nzeros = block_bytes(r));
    if (!zeros) return nzeros = 0;
  }
  ok = changes(r, zeros, b);
  return ok;
}
static void zeros_free(void) {
  mem_put(zeros);
  zeros = 0;
  nzeros = 0;
}

static int same_palette(const u32 *a, const u32 *b) {
  int i;
  for (i = 0; i < 256 && a[i] == b[i]; ++i) {}
  return i == 256;
}

int reel_add(struct Reel *r, int hold, const u32 *pal, u32 stamp) {
  const int i = r->n;
  const u8 *const now = block(r, i);
  if (!(i < 2 ? from_zero(r, now) : changes(r, block(r, i + 1), now)) || !record_new(r, i)) return 0;
  if (i >= 2) zeros_free();
  r->rec[i].hold = hold;
  r->rec[i].stamp = stamp;
  if (pal && !(i && reel_palette(r, i - 1) && same_palette(reel_palette(r, i - 1), pal))) {
    if (!(r->rec[i].pal = mem_get(1024))) {
      store_drop(&r->rec[i].s);
      mem_put(r->rec[i].p);
      r->rec[i].p = 0;
      return 0;
    }
    copy_mem(r->rec[i].pal, pal, 1024);
  }
  ++r->n;
  return 1;
}

static const u32 *data_of(struct Reel *r, int i);

int reel_close(struct Reel *r, int wrapped) {
  int k, i, ok = 1;
  zeros_free();
  if (wrapped) r->n -= 2; /* these records are just what would be made */
  for (k = 0; k < 2 && ok && r->n > 1 && !wrapped; ++k) { /* frame k once more, after the last ones */
    u8 *const b = block(r, r->n + k), *plane[10];
    const u32 *d;
    fill32((px *)(void *)b, (int)(block_bytes(r) / 4), 0);
    reel_planes(r, b, plane);
    d = data_of(r, k);
    if (d) apply(r, d, plane, r->stride, r->rows, (int)(r->stride / 4));
    ok = d && changes(r, block(r, r->n + k + 1), b) && record_new(r, r->n + k);
  }
  for (i = 0; i < 3; ++i) mem_put(r->buf[i]), r->buf[i] = 0;
  mem_put(r->out.p);
  r->out.p = 0;
  r->out.n = r->out.room = 0;
  for (i = 0; i < 2; ++i) mem_put(r->data[i]), r->data[i] = 0, r->held[i] = -1; /* they may have to be larger now */
  return ok;
}

static int records(const struct Reel *r) { return r->n > 1 ? r->n + 2 : r->n; }

void reel_free(struct Reel *r) {
  static const struct Reel none;
  int i;
  for (i = 0; r->rec && i < r->room; ++i) {
    store_drop(&r->rec[i].s);
    mem_put(r->rec[i].p);
    mem_put(r->rec[i].pal);
  }
  mem_put(r->rec);
  for (i = 0; i < 3; ++i) mem_put(r->buf[i]);
  for (i = 0; i < 2; ++i) mem_put(r->data[i]);
  mem_put(r->out.p);
  mem_put(r->pcm);
  if (r->file) f_close(r->file);
  zeros_free();
  *r = none;
}

u32 reel_bytes(const struct Reel *r) {
  u32 n = 0;
  int i;
  for (i = 0; i < records(r); ++i) n += r->rec[i].s.bytes || r->rec[i].p ? r->rec[i].bytes : 0;
  return n;
}

const u32 *reel_palette(const struct Reel *r, int i) { /* the one that is in force at frame i */
  for (; i >= 0; --i)
    if (r->rec[i].pal) return r->rec[i].pal;
  return 0;
}

/* ---- going from frame to frame ---- */

/* The changes of record i. The last two that were asked for are kept, so that the next one can be fetched early. */
static const u32 *data_of(struct Reel *r, int i) {
  const struct Record *const c = &r->rec[i];
  int k;
  if (c->p) return c->p;
  for (k = 0; k < 2; ++k)
    if (r->held[k] == i) return (const u32 *)(void *)r->data[k];
  k = r->turn ^= 1;
  if (!r->data[k] && !(r->data[k] = mem_get(r->most + 16))) return 0;
  r->held[k] = -1;
  if (c->s.bytes) store_take(&c->s, 0, r->data[k], c->bytes);
  else if (!r->file || !f_seek(r->file, (int)c->at) || f_read(r->file, r->data[k], (int)c->bytes) != (int)c->bytes || !valid(r, r->data[k], c->bytes)) return 0;
  r->held[k] = i;
  return (const u32 *)(void *)r->data[k];
}

int reel_to(struct Reel *r, u8 *const *plane, u32 stride, int rows, int longs, int *on, int to) {
  const int n = r->n;
  int ahead = 1 << 30, behind = 1 << 30, step = 1, k, y;
  if (*on == to) return 1;
  if (*on >= 0 && n > 1) {
    const int d = (to - *on + n) % n, e = n - d;
    if (!(d & 1)) ahead = d / 2;
    else if (n & 1) ahead = (d + n) / 2;
    if (!(e & 1)) behind = e / 2;
    else if (n & 1) behind = (e + n) / 2;
  }
  if (MIN(ahead, behind) > to / 2 + 1) { /* from the start */
    for (k = 0; k < r->planes; ++k)
      for (y = 0; y < rows; ++y) {
        fill32((px *)(void *)(plane[k] + (u32)y * stride), longs, 0);
        if (copies) fill32((px *)(void *)(copies[k] + (u32)y * stride), longs, 0);
      }
    *on = -1;
    ahead = to / 2 + 1;
  } else if (behind < ahead) step = -1, ahead = behind;
  for (; ahead > 0; --ahead) {
    const int was = *on, next = was < 0 ? to & 1 : (was + step * 2 + n * 2) % n;
    const u32 *d = data_of(r, was < 0 ? next : step > 0 ? was + 2 : next + 2);
    if (!d) return 0;
    apply(r, d, plane, stride, rows, longs);
    *on = next;
  }
  return 1;
}

/* ---- sound ---- */

static int hold_samples(int hold, int rate) { return hold > 0 ? hold * SOUND_RATE / 60 : SOUND_RATE / CLAMP(rate, 1, 60); }
int reel_samples(const struct Reel *r, int f) {
  int i, n = 0;
  for (i = 0; i < f; ++i) n += hold_samples(r->rec[i].hold, r->rate);
  return n;
}
int frame_samples(int f, int rate) {
  int i, n = 0;
  for (i = 0; i < f; ++i) n += hold_samples(i < nframes && frames[i].delay > 1 ? frames[i].delay : 0, rate);
  return n;
}
void reel_sound(struct Reel *r, struct Sound *s, int from) {
  const int n = reel_samples(r, r->n);
  mem_put(r->pcm);
  r->pcm = n > 0 ? sound_fit(s, frame_samples(from, r->rate), n, frame_samples(MAX(s->start, 1) - 1, r->rate)) : 0;
  r->npcm = r->pcm ? n : 0;
}

/* ---- files ---- */

int is_reel(const u8 *d, int n) { return n >= 12 && r32(d) == FORM && r32(d + 8) == NYXM; }

const char *reel_save(struct Reel *r, const char *name) {
  struct Out o = {0, 0, 0, 0};
  const int n = records(r);
  u32 at, total = 0;
  const char *e = 0;
  int i, k, f;
  for (i = 0; i < n; ++i) {
    const u32 more = r->rec[i].bytes + (r->rec[i].pal ? 1024 : 0);
    if (more > 0x7FF00000u - total) return "It would be too large for a file.";
    total += more;
  }
  at = 12 + 8 + 44 + 8 + (u32)n * 12 + 8;
  w32(&o, FORM), w32(&o, at - 8 + total + (r->pcm ? 16 + (u32)r->npcm * 4 : 0)), w32(&o, NYXM);
  w32(&o, NMHD), w32(&o, 44);
  w16(&o, 1), w16(&o, (u32)r->kind), w16(&o, (u32)r->depth), w16(&o, (u32)r->w), w16(&o, (u32)r->h), w16(&o, (u32)r->planes);
  w16(&o, r->stride), w16(&o, (u32)r->rows), w16(&o, (u32)r->ax), w16(&o, (u32)r->ay), w16(&o, (u32)r->sw), w16(&o, (u32)r->sh);
  w16(&o, (u32)r->rgb), w16(&o, (u32)r->rate);
  w32(&o, r->id), w32(&o, (u32)r->n), w32(&o, r->most), w32(&o, 0);
  w32(&o, INDX), w32(&o, (u32)n * 12);
  for (i = 0; i < n; ++i) {
    const struct Record *const c = &r->rec[i];
    if (c->pal) at += 1024;
    w32(&o, at), w32(&o, c->bytes | (c->pal != 0)), w32(&o, (u32)c->hold);
    at += c->bytes;
  }
  w32(&o, RECS), w32(&o, total);
  if (o.bad) {
    mem_put(o.p);
    return no_memory;
  }
  f = f_open(name, 1);
  if (!f) e = "The file cannot be created.";
  for (i = 0; i < n && !e; ++i) {
    const struct Record *const c = &r->rec[i];
    const u32 *const d = data_of(r, i);
    for (k = 0; c->pal && k < 256; ++k) w32(&o, c->pal[k]);
    if (!d || o.bad) e = no_memory;
    else if (f_write(f, o.p, (int)o.n) != (int)o.n || f_write(f, d, (int)c->bytes) != (int)c->bytes) e = "The disk is full.";
    o.n = 0;
    if (!e && progress && !progress("Saving", i + 1, n)) e = "Stopped. Nothing has been saved.";
  }
  if (r->pcm && !e) { /* the samples as the 68000 has them: the high byte first */
    w32(&o, SOND), w32(&o, 8 + (u32)r->npcm * 4), w32(&o, SOUND_RATE), w32(&o, (u32)r->npcm);
    for (i = 0; i < r->npcm && !e; i = k) {
      for (k = i; k < MIN(r->npcm, i + 8192); ++k) w16(&o, (u32)r->pcm[k * 2]), w16(&o, (u32)r->pcm[k * 2 + 1]);
      if (o.bad) e = no_memory;
      else if (f_write(f, o.p, (int)o.n) != (int)o.n) e = "The disk is full.";
      o.n = 0;
    }
  }
  if (f) f_close(f);
  if (f && e) f_delete(name);
  mem_put(o.p);
  return e;
}

static int sizes_for(struct Reel *t) { /* planes, bytes and rows for a kind, depth and size; 0 if there is no such format */
  const int k = t->kind, wide = (t->w + 31) & ~31;
  if (k < 0 || k >= NKINDS || t->w < 1 || t->h < 1 || t->w > MAXW || t->h > MAXH) return 0;
  t->planes = k == K_RGB24 ? 3 : k == K_HAM10 ? 10 : KIND_IS_NATIVE(k) ? 1 : k == K_HAM6 || k == K_EHB ? 6 : k == K_HAM8 ? 8 : t->depth;
  t->stride = (u32)(k == K_CHUNKY || k == K_RGB24 ? wide : k == K_RGB16 ? wide * 2 : k == K_PACK ? wide / 4 * 6 : wide / 8);
  t->rows = k == K_PACK ? (t->h + 3) / 4 : t->h;
  return t->planes > 0 && (KIND_IS_NATIVE(k) || t->planes <= 8);
}

int reel_disk;

const char *reel_load(struct Reel *r, const char *name) {
  static const struct Reel none;
  static const char bad[] = "This NyxAnim file is damaged.";
  u8 h[72], *index = 0, *z = 0;
  const char *e = 0;
  int i, k, m = 0, size, full = 0;
  *r = none;
  r->held[0] = r->held[1] = -1;
  r->file = f_open(name, 0);
  if (!r->file) return "The file cannot be read.";
  size = f_size(r->file);
  f_seek(r->file, 0);
  if (f_read(r->file, h, 72) != 72 || !is_reel(h, 72) || r32(h + 12) != NMHD || r32(h + 16) != 44) e = bad;
  else if (r16(h + 20) != 1) e = "This NyxAnim file needs a newer program.";
  else {
    const u8 *p = h + 22;
    int planes, rows, n;
    u32 stride;
    r->kind = (int)r16(p), r->depth = (int)r16(p + 2), r->w = (int)r16(p + 4), r->h = (int)r16(p + 6), planes = (int)r16(p + 8);
    stride = r16(p + 10), rows = (int)r16(p + 12), r->ax = (int)r16(p + 14), r->ay = (int)r16(p + 16), r->sw = (int)r16(p + 18), r->sh = (int)r16(p + 20);
    r->rgb = (int)r16(p + 22) & 1, r->rate = CLAMP((int)r16(p + 24), 1, 60), r->id = r32(p + 26), n = (int)r32(p + 30), r->most = r32(p + 34);
    m = n > 1 ? n + 2 : n;
    if (!sizes_for(r) || planes != r->planes || stride != r->stride || rows != r->rows || n < 1 || n > 100000 || r->most > (u32)size || !r->ax || !r->ay ||
        r32(h + 64) != INDX || r32(h + 68) != (u32)m * 12 || m * 12 > size)
      e = bad;
    else {
      r->n = n;
      r->room = m;
      r->rec = mem_get((u32)m * sizeof(*r->rec));
      index = mem_get((u32)m * 12);
      z = mem_get(r->most + 16);
      if (!r->rec || !index || !z) {
        r->room = r->rec ? m : 0;
        e = no_memory;
      } else if (f_read(r->file, index, m * 12) != m * 12) e = bad;
    }
  }
  for (i = 0; i < m && !e; ++i) {
    struct Record *const c = &r->rec[i];
    const u8 *const x = index + i * 12;
    const int pal = x[7] & 1;
    c->at = r32(x), c->bytes = r32(x + 4) & ~1u, c->hold = (int)MIN(r32(x + 8), 36000);
    if (c->at > (u32)size || c->bytes > (u32)size - c->at || c->bytes > r->most || c->bytes & 3 || c->at < 1024) {
      e = bad;
      break;
    }
    f_seek(r->file, (int)c->at - pal * 1024);
    if (pal) {
      c->pal = mem_get(1024);
      if (!c->pal) e = no_memory;
      else if (f_read(r->file, c->pal, 1024) != 1024) e = bad;
      else
        for (k = 0; k < 256; ++k) c->pal[k] = r32((u8 *)&c->pal[k]) & RGB_MASK;
    }
    if (e) break;
    if (f_read(r->file, z, (int)c->bytes) != (int)c->bytes || !valid(r, z, c->bytes)) e = bad;
    else if (full || reel_disk || !record_keep(c, z, c->bytes)) full = 1;
    if (!e && progress && !progress("Loading", i + 1, m)) e = "Stopped.";
  }
  if (!e && !r->rec[0].pal && !KIND_IS_RGB(r->kind)) e = bad;
  if (!e) { /* after the changes */
    u32 at = 72 + (u32)m * 12;
    while (at + 16 <= (u32)size) {
      u32 len;
      f_seek(r->file, (int)at);
      if (f_read(r->file, h, 16) != 16) break;
      len = r32(h + 4);
      if (r32(h) == SOND && len >= 8 && len <= (u32)size - at - 8 && r32(h + 12) <= (len - 8) / 4 && r32(h + 12) && r32(h + 8) == SOUND_RATE) {
        r->npcm = (int)r32(h + 12);
        if (!(r->pcm = mem_get((u32)r->npcm * 4)) || f_read(r->file, r->pcm, r->npcm * 4) != r->npcm * 4) mem_put(r->pcm), r->pcm = 0, r->npcm = 0; /* then without it */
        for (i = 0; i < r->npcm * 2; ++i) r->pcm[i] = (s16)r16((u8 *)&r->pcm[i]);
        break;
      }
      if (len > (u32)size - at - 8) break;
      at += 8 + len + (len & 1);
    }
  }
  mem_put(z);
  mem_put(index);
  if (e) reel_free(r);
  else if (!full) {
    f_close(r->file);
    r->file = 0;
  }
  return e;
}

/* ---- from pages and back ---- */

static struct Enc off; /* the encoder's memory for a display that is only memory */
static int off_w, off_h, off_kind;

void reel_draw_end(void) {
  enc_swap(&off);
  enc_close();
  enc_swap(&off);
  off_w = 0;
}

int reel_draw(struct Reel *r, const px *p, int pw, int ph) {
  const struct Disp was = D;
  u8 *const to = reel_room(r);
  int y, ok = 1;
  enc_swap(&off);
  D.w = r->w, D.h = r->h, D.kind = r->kind, D.depth = r->depth, D.stride = r->stride;
  reel_planes(r, to, D.plane);
  if (off_w != r->w || off_h != r->h || off_kind != r->kind) {
    ok = enc_open();
    off_w = ok ? r->w : 0, off_h = r->h, off_kind = r->kind;
  }
  if (ok) {
    enc_palette(C.rgb, 256);
    for (y = 0; y < r->h; ++y) {
      px *const line = scr + y * scr_w;
      if (y < ph) copy_mem(line, p + y * pw, (u32)MIN(r->w, pw) * 4);
    }
    for (y = 0; y < r->h; y += r->kind == K_PACK ? 4 : 1) enc_span(y, 0, r->w);
  }
  D = was;
  enc_swap(&off);
  return ok;
}

static u32 stamp_of(const px *p, int pw, const struct Reel *r, const u32 *pal) { /* the same for the same picture */
  u32 a = (u32)r->kind, b = 1;
  int y, i;
  for (i = 0; i < 256; ++i) a = (a << 5 | a >> 27) + pal[i], b ^= b << 3, b += a;
  for (y = 0; y < r->h; ++y) {
    const px *s = p + y * pw;
    for (i = r->w; i > 0; --i) a = (a << 5 | a >> 27) + *s++, b += a;
    b ^= b << 7;
  }
  return b ^ a;
}

static void use_palette(const u32 *pal) { /* for the encoder; the display is not told */
  if (same_palette(C.rgb, pal)) return;
  copy_mem(C.rgb, pal, 1024);
  colours_changed();
}

/* old: one that was made before, or 0. Frames that are the same need not be drawn again. */
const char *frames_reel(struct Reel *r, int from, int to, int kind, int depth, struct Rect part, struct Reel *old) {
  const int n = to - from + 1;
  u32 pal[256];
  u8 *was[2] = {0, 0};
  int on[2] = {-1, -1}, i, k;
  const char *e = 0;
  copy_mem(pal, C.rgb, 1024);
  if (!reel_start(r, kind, depth, part.x1 - part.x0, part.y1 - part.y0)) return no_memory;
  r->rgb = P.rgb;
  if (old && (!old->n || old->w != r->w || old->h != r->h || old->kind != kind || old->depth != depth)) old = 0;
  for (i = 0; i < 2 && old; ++i)
    if (!(was[i] = mem_get(block_bytes(r)))) old = 0;
  for (i = 0; i < n && !e; ++i) {
    const px *const p = frame_peek(from + i) + part.y0 * P.w + part.x0;
    u32 stamp;
    const u32 *const own = frames[from + i].pal;
    use_palette(own ? own : pal);
    stamp = stamp_of(p, P.w, r, C.rgb);
    k = old ? MIN(i, old->n) : 0;
    if (old) { /* there, or moved by a few */
      int d;
      for (d = 0; d < old->n; ++d) {
        if (i + d < old->n && old->rec[i + d].stamp == stamp) break;
        if (i - d >= 0 && i - d < old->n && old->rec[i - d].stamp == stamp) break;
      }
      k = d == old->n ? -1 : i + d < old->n && old->rec[i + d].stamp == stamp ? i + d : i - d;
    }
    if (old && k >= 0) {
      u8 *plane[10];
      reel_planes(old, was[k & 1], plane);
      if (!reel_to(old, plane, old->stride, old->rows, (int)(old->stride / 4), &on[k & 1], k)) e = no_memory;
      else copy_mem(reel_room(r), was[k & 1], block_bytes(r));
    } else if (!reel_draw(r, p, P.w, r->h)) e = no_memory;
    if (!e && !reel_add(r, frames[from + i].delay > 1 ? frames[from + i].delay : 0, C.rgb, stamp)) e = no_memory;
    if (!e && progress && !progress("Preparing", i + 1, n)) e = "Stopped.";
  }
  reel_draw_end();
  mem_put(was[0]);
  mem_put(was[1]);
  use_palette(pal);
  if (!e && !reel_close(r, 0)) e = no_memory;
  if (e) reel_free(r);
  return e;
}

void reel_image(const struct Reel *r, const u8 *b, const u32 *pal, struct Image *im) {
  const int kind = r->kind, base = r->planes - 2, ham = kind == K_HAM6 || kind == K_HAM8 || kind == K_HAM10;
  const u32 size = r->stride * (u32)r->rows, codes = ham ? (4u << base) - 1 : 0;
  u32 *const keep = ham ? mem_get(8192) : 0, *const set = ham ? keep + 1024 : 0; /* what every code does to the colour before */
  int x, y, k;
  if (keep)
    for (x = 0; x < 4 << base; ++x) {
      const int op = x >> base, sh = op == 1 ? 0 : op == 2 ? 16 : 8;
      const u32 v = (u32)x & ((1u << base) - 1);
      keep[x] = op ? ~((base == 6 ? 252u : 255u) << sh) : 0;
      set[x] = op ? (base == 4 ? v * 17 : base == 6 ? v << 2 : v) << sh : pal[v];
    }
  for (y = 0; y < r->h; ++y) {
    const u8 *const s = b + (u32)(kind == K_PACK ? y / 4 : y) * r->stride, *pl[32];
    px *const to = im->p + y * r->w;
    switch (kind) {
      case K_CHUNKY: for (x = 0; x < r->w; ++x) to[x] = s[x]; break;
      case K_RGB24: join24(to, s, s + size, s + size * 2, r->w); break;
      case K_RGB16:
        for (x = 0; x < r->w; ++x) {
          const u32 c = ((const u16 *)(const void *)s)[x], R = c >> 10 & 31, G = c >> 5 & 31, B = c & 31;
          to[x] = (R << 3 | R >> 2) << 16 | (G << 3 | G >> 2) << 8 | (B << 3 | B >> 2);
        }
        break;
      case K_PACK:
        for (x = 0; x < r->w; ++x) {
          const u8 *const c = s + x / 4 * 6;
          const int bit = (y & 3) * 4 + (x & 3);
          to[x] = c[c[2 + (bit >> 3)] >> (bit & 7) & 1];
        }
        break;
      default:
        for (k = 0; k < r->planes; ++k) pl[k] = s + size * (u32)k;
        planes_to_row(pl, r->w, r->planes, to);
        if (keep) {
          u32 h = pal[0];
          px *t = to;
          for (x = r->w; x > 0; --x) {
            const u32 c = *t & codes;
            h = (h & keep[c]) | set[c];
            *t++ = h;
          }
        }
    }
  }
  mem_put(keep);
  im->has_colours = pal ? 256 : 0;
  if (pal) copy_mem(im->c.rgb, pal, 1024);
}

static void image_for(const struct Reel *r, struct Image *im) {
  static const struct Image none;
  *im = none;
  im->c = C;
  im->w = r->w, im->h = r->h, im->kind = r->kind == K_CHUNKY || r->kind == K_PACK ? K_PLANAR : r->kind;
  im->rgb = KIND_IS_RGB(r->kind);
  im->depth = im->rgb ? 24 : r->kind == K_PLANAR || r->kind == K_EHB ? r->planes : 8;
}

const char *reel_first(struct Reel *r, struct Image *im) {
  u8 *b = mem_get(block_bytes(r)), *plane[10];
  int on = -1;
  image_for(r, im);
  im->p = mem_get((u32)(r->w * r->h) * 4);
  reel_planes(r, b, plane);
  if (!b || !im->p || !reel_to(r, plane, r->stride, r->rows, (int)(r->stride / 4), &on, 0)) {
    mem_put(b);
    mem_put(im->p);
    im->p = 0;
    return no_memory;
  }
  reel_image(r, b, reel_palette(r, 0), im);
  mem_put(b);
  return 0;
}

const char *reel_frames(struct Reel *r, int append) {
  struct Image *const im = mem_get(sizeof(*im));
  u8 *b[2];
  const u32 *pal = 0;
  const char *e = 0;
  int on[2] = {-1, -1}, i;
  struct Incoming in = {0, 0, append, 0, {0}};
  b[0] = mem_get(block_bytes(r)), b[1] = mem_get(block_bytes(r));
  if (im) image_for(r, im), im->p = mem_get((u32)(r->w * r->h) * 4);
  if (!im || !im->p || !b[0] || !b[1]) e = no_memory;
  for (i = 0; i < r->n && !e; ++i) {
    const int k = i & 1;
    const u32 *const now = reel_palette(r, i);
    u8 *plane[10];
    reel_planes(r, b[k], plane);
    if (!reel_to(r, plane, r->stride, r->rows, (int)(r->stride / 4), &on[k], i)) e = "The file cannot be read.";
    else {
      reel_image(r, b[k], now, im);
      im->has_colours = now != pal;
      pal = now;
      e = frame_take(&in, im, r->rec[i].hold);
    }
    if (!e && progress && !progress("Loading", i + 1, r->n)) break;
  }
  frame_keep();
  mem_put(b[0]);
  mem_put(b[1]);
  if (im) mem_put(im->p);
  mem_put(im);
  frame_go(append ? in.from : 0);
  undo_clear();
  return e;
}

/* ---- the display for one ---- */

int reel_mode(const struct Reel *r, const struct Mode *m, int n) {
  int i, best = -1;
  u32 least = 0xFFFFFFFF;
  for (i = 0; i < n; ++i, ++m) {
    u32 e = (u32)(ABS(m->w - r->w) + ABS(m->h - r->h)) * 4;
    if (m->kind != r->kind || (m->kind == K_PLANAR && m->depth < r->depth)) continue;
    if (m->ow < r->w) e += 8000;
    else if (m->w < r->w) e += 200;
    if (m->oh < r->h) e += 8000;
    else if (m->h < r->h) e += 200;
    if (m->id == r->id && m->w == r->sw && m->h == r->sh) e = 0;
    else if (m->id == r->id) e /= 2;
    else if (r->ax * m->ay != r->ay * m->ax) e += 100;
    if (e < least) least = e, best = i;
  }
  return best;
}

/* ---- playing ---- */

#define METER 10 /* letters */

struct Show {
  struct Reel *r;
  u8 *shadow[2][10]; /* without a second buffer: both in other memory */
  u8 *memory, *fast; /* fast: a copy of the two buffers */
  int on[2], front, rows, longs; /* what the two buffers have */
  u32 skip;                      /* to the picture, if the display is larger */
  u8 *under[2];                  /* what is below the letters */
  int has_under[2], light, dark;
  const u32 *pal;
};

static int letters_row(const struct Reel *r) { return r->kind == K_PACK ? METER * 12 : r->kind == K_CHUNKY || r->kind == K_RGB24 ? METER * 8 : r->kind == K_RGB16 ? METER * 16 : METER; }
static int letters_rows(const struct Reel *r) { return r->kind == K_PACK ? 2 : 8; }

/* Where the letters are: at the left, but with HAM at the right, because there every pixel depends on the one before. */
static u32 corner(void) { return D.kind == K_HAM6 || D.kind == K_HAM8 || D.kind == K_HAM10 ? (u32)(D.w / 8 - METER) : 0; }

static void under(struct Show *s, int b, u8 *const *plane, int put) { /* keeps or gives back the corner for the letters */
  const struct Reel *const r = s->r;
  const int n = letters_row(r), rows = letters_rows(r);
  u8 *m = s->under[b];
  int k, y;
  if (!m) return;
  for (k = 0; k < r->planes; ++k)
    for (y = 0; y < rows; ++y, m += n) {
      u8 *const p = plane[k] + (u32)y * D.stride + corner();
      if (put) copy_mem(p, m, (u32)n);
      else copy_mem(m, p, (u32)n);
    }
  s->has_under[b] = !put;
}

static void letters(const struct Show *s, u8 *const *plane, const char *t) {
  const struct Reel *const r = s->r;
  int c, y, x, k;
  for (c = 0; c < METER; ++c) {
    const u8 *const g = sys_glyph(*t ? *t++ : ' ');
    for (y = 0; y < 8; ++y) {
      const u32 at = (u32)y * D.stride;
      switch (r->kind) {
        case K_CHUNKY: for (x = 0; x < 8; ++x) plane[0][at + (u32)(c * 8 + x)] = (u8)(g[y] >> (7 - x) & 1 ? s->light : s->dark); break;
        case K_RGB24: for (x = 0; x < 8; ++x) for (k = 0; k < 3; ++k) plane[k][at + (u32)(c * 8 + x)] = (u8)(g[y] >> (7 - x) & 1 ? 255 : 0); break;
        case K_RGB16: for (x = 0; x < 8; ++x) ((u16 *)(void *)(plane[0] + at))[c * 8 + x] = (u16)(g[y] >> (7 - x) & 1 ? 0x7FFF : 0); break;
        case K_PACK:
          for (x = 0; x < 2; ++x) {
            u8 *const p = plane[0] + (u32)(y / 4) * D.stride + (c * 2 + x) * 6;
            int v = 0, i;
            for (i = 0; i < 4; ++i) v |= (g[y] >> (7 - x * 4 - i) & 1) << i;
            p[0] = (u8)s->dark, p[1] = (u8)s->light;
            if (!(y & 3)) p[2] = p[3] = 0;
            p[2 + (y >> 1 & 1)] = (u8)(p[2 + (y >> 1 & 1)] | v << (y & 1) * 4);
          }
          break;
        default: {
          const int base = r->kind == K_HAM6 ? 4 : r->kind == K_HAM8 ? 6 : r->kind == K_HAM10 ? 8 : r->planes;
          for (k = 0; k < r->planes; ++k)
            plane[k][at + corner() + (u32)c] = (u8)(k >= base ? 0 : (s->light >> k & 1 ? g[y] : 0) | (s->dark >> k & 1 ? ~g[y] : 0));
        }
      }
    }
  }
}

static int show_start(struct Show *s, struct Reel *r) {
  int k, i;
  const int room = D.kind == K_PACK ? D.h / 4 : D.h;
  u8 **back;
  u32 px32;
  s->r = r;
  s->memory = s->fast = 0;
  s->pal = 0;
  s->light = 1, s->dark = 0;
  for (i = 0; i < 2; ++i) s->has_under[i] = 0, s->on[i] = -2, s->under[i] = mem_get((u32)(letters_row(r) * letters_rows(r) * r->planes));
  s->front = 0;
  px32 = r->stride / (u32)((r->w + 31) >> 5); /* bytes for 32 pixels */
  s->rows = MIN(r->rows, room);
  s->longs = (int)(MIN(r->stride, D.stride & ~3u) / 4);
  s->skip = (u32)((room - s->rows) / 2) * D.stride;
  if (D.w > r->w) s->skip += MIN((u32)((D.w - r->w) / 64) * px32, (D.stride - (u32)s->longs * 4) & ~3u);
  sys_double(1);
  back = sys_back();
  if (!back) {
    const u32 n = D.stride * (u32)room;
    s->memory = mem_get(n * 2 * (u32)r->planes);
    if (!s->memory) return 0;
    for (i = 0; i < 2; ++i)
      for (k = 0; k < 10; ++k) s->shadow[i][k] = k < r->planes ? s->memory + (u32)(i * r->planes + k) * n : 0;
  } else if (sys_slow() && mem_free(1) > 4000 + D.stride * (u32)(s->rows * r->planes) / 512) s->fast = mem_get(D.stride * (u32)(s->rows * r->planes) * 2);
  return 1;
}
static void show_end(struct Show *s) {
  mem_put(s->under[0]);
  mem_put(s->under[1]);
  mem_put(s->memory);
  mem_put(s->fast);
}

/* Makes frame f ready where it cannot be seen. */
static int prepare(struct Show *s, int f) {
  const struct Reel *const r = s->r;
  const int b = s->front ^ 1, room = D.kind == K_PACK ? D.h / 4 : D.h;
  u8 *const *const all = s->memory ? s->shadow[b] : sys_back();
  u8 *plane[10], *copy[10];
  int k;
  if (s->has_under[b]) under(s, b, all, 1);
  for (k = 0; k < r->planes; ++k) plane[k] = all[k] + s->skip;
  if (s->on[b] == -2) { /* all of the display is black around it */
    for (k = 0; k < r->planes; ++k) fill32((px *)(void *)all[k], (int)(D.stride * (u32)room / 4), 0);
    s->on[b] = -1;
  }
  for (k = 0; k < r->planes; ++k) copy[k] = s->fast + (u32)(b * r->planes + k) * (D.stride * (u32)s->rows);
  copies = s->fast ? copy : 0;
  k = reel_to(s->r, plane, D.stride, s->rows, s->longs, &s->on[b], f);
  copies = 0;
  return k;
}
static void meter(struct Show *s, const char *t) {
  const int b = s->front ^ 1;
  u8 *const *const all = s->memory ? s->shadow[b] : sys_back();
  if (!s->under[b] || D.w < METER * 8) return;
  under(s, b, all, 0);
  letters(s, all, t);
}
static void cycle(const struct Show *s, const struct Playing *p, u32 start) {
  u32 pal[256];
  int i;
  if (!p->cycling || !p->colours || !s->pal || KIND_IS_RGB(s->r->kind)) return;
  for (i = 0; i < 256; ++i) pal[i] = s->pal[i];
  cycle_ranges(pal, s->pal, p->colours->range, sys_ticks() - start);
  sys_palette(pal);
}
static void reveal(struct Show *s, int f) {
  const u32 *const pal = reel_palette(s->r, f);
  int k;
  if (pal && pal != s->pal) {
    int best = -1, worst = 1000, n = s->r->kind == K_HAM6 ? 16 : s->r->kind == K_HAM8 ? 64 : s->r->kind == K_EHB ? 32 : s->r->kind == K_PLANAR ? 1 << s->r->planes : 256;
    sys_palette(pal);
    s->pal = pal;
    for (k = 0; k < n; ++k) {
      const int v = PR(&pal[k]) + PG(&pal[k]) * 2 + PB(&pal[k]);
      if (v > best) best = v, s->light = k;
      if (v < worst) worst = v, s->dark = k;
    }
  }
  if (s->memory) {
    const u32 n = D.stride * (u32)(D.kind == K_PACK ? D.h / 4 : D.h);
    sys_frame();
    for (k = 0; k < s->r->planes; ++k) copy_mem(D.plane[k], s->shadow[s->front ^ 1][k], n);
  } else sys_flip();
  s->front ^= 1;
}

/* The sound goes along with the frames, also faster, slower and backwards. When it has come too far apart it begins anew. */
static void tune(const struct Reel *r, const struct Playing *p, const u32 *when, int f) {
  const int step = (p->step < 0 ? -1 : 1) * (CLAMP(p->rate * 256 / MAX(r->rate, 1), 32, 2048) << 8);
  int want, apart;
  if (!r->pcm || !when) return;
  if (p->paused || r->n < 2) {
    feed_stop();
    return;
  }
  want = (int)when[p->step < 0 ? f + 1 : f];
  apart = ABS(feed_place() - want);
  if (p->how == ROUND) apart = MIN(apart, r->npcm - apart);
  if (feed_place() < 0 || feed_step() != step || apart > SOUND_RATE / 5) feed_start(r->pcm, r->npcm, want, step, p->how == ROUND);
  feed();
}

int reel_play(struct Reel *r, struct Playing *p) {
  struct Show s;
  const int n = r->n, hz = sys_hz();
  int f = CLAMP(p->at, 0, n - 1), stop = 0, first = 1, result = 0, loops = p->loops, redraw = 0, count = 0, speed = 0;
  u32 next, part = 0, since, begun, *when = r->pcm ? mem_get((u32)(n + 1) * 4) : 0;
  if (when)
    for (f = 0; f < n; ++f) when[f + 1] = when[f] + (u32)hold_samples(r->rec[f].hold, r->rate);
  f = CLAMP(p->at, 0, n - 1);
  if (!show_start(&s, r)) {
    mem_put(when);
    show_end(&s);
    return -1;
  }
  next = since = begun = sys_ticks();
  while (!stop) {
    struct Ev e;
    u32 hold;
    int go;
    if (!prepare(&s, f)) {
      result = -1;
      break;
    }
    if (p->meter) {
      char t[24], *q = t;
      if (p->paused || !speed) q = str_num(q, f + 1), *q++ = '/', str_num(q, n);
      else {
        q = str_num(q, speed / 10);
        *q++ = '.';
        q = str_num(q, speed % 10);
        str_add(q, " fps");
      }
      meter(&s, t);
    }
    if (!first && !redraw)
      while ((int)(sys_ticks() - next) < -1) sys_frame(), feed(), cycle(&s, p, begun);
    reveal(&s, f);
    tune(r, p, when, f);
    p->at = f;
    redraw = 0;
    ++count;
    if (sys_ticks() - since >= (u32)hz) { /* how fast it really is */
      speed = (int)((u32)count * 10u * (u32)hz / (sys_ticks() - since));
      count = 0, since = sys_ticks();
    }
    /* the time of this frame, in 1/256 of a display frame: what is left over goes to the next one */
    hold = r->rec[f].hold > 0 ? (u32)(r->rec[f].hold * hz * 64 / 15 * r->rate / MAX(p->rate, 1)) : (u32)(hz * 256 / MAX(p->rate, 1));
    hold = MAX(hold, 256) + part;
    part = hold & 255;
    next = first || (int)(sys_ticks() - next) > hz / 4 ? sys_ticks() + (hold >> 8) : next + (hold >> 8); /* far behind: no hurry to catch up */
    first = 0;
    /* where to go from here */
    for (;;) {
      go = f + p->step;
      if (go >= 0 && go < n) break;
      if (p->how == ONCE) {
        go = -1;
        break;
      }
      if (p->how == PINGPONG && n > 1) p->step = -p->step;
      else if (n == 1) {
        go = 0;
        break;
      } else {
        if (loops && !--loops) go = -1;
        else go = (go + n) % n;
        break;
      }
    }
    if (go >= 0 && !p->paused && n > 1) { /* fetch what is needed while there is time */
      const int b = s.on[s.front ^ 1];
      if (b >= 0 && (b + 2) % n == go) data_of(r, b + 2);
      else if (b >= 0 && (go + 2) % n == b) data_of(r, go + 2);
    }
    for (;;) {
      int moved = 0;
      while (!stop && !moved && sys_event(&e, p->paused && !p->cycling && !p->seconds)) {
        if (e.type == EV_DOWN) {
          stop = 1, result = 1 + e.button;
          break;
        }
        if (e.type != EV_KEY) continue;
        if (e.key == KEY_LEFT) p->rate = MAX(p->rate * 3 / 4, 1);
        else if (e.key == KEY_RIGHT) p->rate = MIN(p->rate * 4 / 3 + 1, 60);
        else if (e.key == 'r') p->step = -p->step, go = (f + p->step + n) % n;
        else if (e.key == 's') p->meter = !p->meter, redraw = moved = p->paused;
        else if (e.key == KEY_TAB) {
          p->cycling = !p->cycling;
          if (!p->cycling && s.pal) sys_palette(s.pal);
        } else if (e.key == KEY_ESC) stop = 1, result = KEY_ESC;
        else if (!p->keys) {
          if (e.key == ' ') stop = 1, result = ' ';
        } else if (e.key == ' ') {
          p->paused = !p->paused;
          if (!p->paused) moved = 1, go = MAX(go, 0);
          else redraw = moved = 1;
          next = sys_ticks();
        } else if (e.key == '1' || e.key == '2') p->paused = moved = redraw = 1, go = (f + (e.key == '1' ? n - 1 : 1)) % n;
        else if (e.key == '!') p->paused = moved = redraw = 1, go = 0;
        else if (e.key == '@' || e.key == '"') p->paused = moved = redraw = 1, go = n - 1;
        else if (e.key == '4' || e.key == '5' || e.key == '6' || e.key == '$' || e.key == '%') {
          p->how = e.key == '5' || e.key == '%' ? ONCE : e.key == '6' ? PINGPONG : ROUND;
          p->step = e.key == '$' || e.key == '%' ? -1 : 1;
          p->paused = 0;
          go = p->how == ONCE ? (p->step > 0 ? 0 : n - 1) : (f + p->step + n) % n;
          moved = 1;
          next = sys_ticks();
        } else stop = 1, result = e.key | e.qual << 16;
        if (moved && p->paused && redraw && e.key == 's') go = f;
        if (moved && e.key == ' ' && p->paused) go = f;
      }
      if (stop || moved || !p->paused) break;
      sys_frame();
      feed();
      cycle(&s, p, begun);
      if (p->seconds && (int)(sys_ticks() - begun) > p->seconds * hz) break;
    }
    if (p->seconds && (int)(sys_ticks() - begun) > p->seconds * hz) break;
    if (go < 0) { /* the last one stays as long as the others */
      while ((int)(sys_ticks() - next) < 0) sys_frame(), feed();
      break;
    }
    f = go;
  }
  feed_end();
  mem_put(when);
  show_end(&s);
  sys_double(0);
  enc_forget();
  return result;
}
