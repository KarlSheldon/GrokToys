/* PNG and JPEG files. As in iff.c, everything that is read is checked. When the end of a file is
 * missing, the part that is there is shown. */
#include "files.h"

static const char stopped[] = "Stopped.", no_file_room[] = "The picture is too large.";

static int going(const char *what, int done, int of) { /* 0: the user has had enough */
  return !progress || of <= 0 || progress(what, (int)((u64)(u32)done * 100 / (u32)of), 100);
}

/* ---- codes whose length depends on how often they are used ---- */

/* The best lengths for these counts, none above limit. n is at most 288. */
static void code_lengths(const u32 *count, int n, int limit, u8 *len) {
  u32 a[288];
  u16 sym[288];
  int per[64], i, k, used = 0, root, leaf, next, avail, depth, inner;
  u32 total;
  for (i = 0; i < n; ++i) {
    len[i] = 0;
    if (!count[i]) continue;
    for (k = used++; k > 0 && a[k - 1] > count[i]; --k) a[k] = a[k - 1], sym[k] = sym[k - 1];
    a[k] = count[i], sym[k] = (u16)i;
  }
  if (!used) return;
  if (used == 1) {
    len[sym[0]] = 1;
    return;
  }
  /* Join the two smallest again and again. The array holds the counts, then parents, then depths. */
  a[0] += a[1];
  root = 0, leaf = 2;
  for (next = 1; next < used - 1; ++next) {
    if (leaf >= used || a[root] < a[leaf]) a[next] = a[root], a[root++] = (u32)next;
    else a[next] = a[leaf++];
    if (leaf >= used || (root < next && a[root] < a[leaf])) a[next] += a[root], a[root++] = (u32)next;
    else a[next] += a[leaf++];
  }
  a[used - 2] = 0;
  for (next = used - 3; next >= 0; --next) a[next] = a[a[next]] + 1;
  for (i = 0; i < 64; ++i) per[i] = 0;
  avail = 1, inner = depth = 0, root = used - 2;
  while (avail > 0) {
    while (root >= 0 && (int)a[root] == depth) ++inner, --root;
    per[MIN(depth, 63)] += avail - inner;
    avail = 2 * inner;
    ++depth;
    inner = 0;
  }
  /* Too long ones are shortened, and others made longer until all of them fit */
  for (i = limit + 1; i < 64; ++i) per[limit] += per[i];
  total = 0;
  for (i = limit; i > 0; --i) total += (u32)per[i] << (limit - i);
  while (total > 1u << limit) {
    --per[limit];
    for (i = limit - 1; !per[i]; --i) {}
    --per[i];
    per[i + 1] += 2;
    --total;
  }
  for (i = limit, k = 0; i > 0; --i) /* the rarest first */
    for (next = per[i]; next > 0; --next) len[sym[k++]] = (u8)i;
}

static void codes_of(const u8 *len, int n, u16 *code) { /* in the order of length, then number */
  int per[17], i;
  u32 next[17], c = 0;
  for (i = 0; i < 17; ++i) per[i] = 0;
  for (i = 0; i < n; ++i) ++per[len[i]];
  per[0] = 0;
  for (i = 1; i < 17; ++i) c = (c + (u32)per[i - 1]) << 1, next[i] = c;
  for (i = 0; i < n; ++i) code[i] = len[i] ? (u16)next[len[i]]++ : 0;
}

static u32 reversed(u32 v, int n) {
  u32 r = 0;
  while (n-- > 0) r = r << 1 | (v & 1), v >>= 1;
  return r;
}

/* ---- inflate ---- */

#define FAST 10
struct Huff { s16 fast[1 << FAST]; u16 count[16], sym[288]; }; /* fast: number and, in the lowest 4 bits, length; below 0 for numbers up to 255; 0: a longer code */
#define ENTRY(i, len) ((s16)(((i) < 256 ? 0x8000 : 0) | ((i) & 255) << 4 | (len)))
#define NUMBER(e) (((e) >> 4 & 255) | ((e) < 0 ? 0 : 256))
struct Inf {
  const u8 *s, *last;
  u32 b;
  int n, over; /* bits at hand; bytes read past the end */
  struct Huff lit, dist;
};

static int huff_make(struct Huff *h, const u8 *len, int n) { /* 0: impossible */
  u16 at[16], code[288];
  int i, left = 1;
  for (i = 0; i < 16; ++i) h->count[i] = 0;
  for (i = 0; i < n; ++i) ++h->count[len[i]];
  h->count[0] = 0;
  for (i = 1; i < 16; ++i) {
    left = left * 2 - h->count[i];
    if (left < 0) return 0;
  }
  at[1] = 0;
  for (i = 1; i < 15; ++i) at[i + 1] = (u16)(at[i] + h->count[i]);
  for (i = 0; i < n; ++i)
    if (len[i]) h->sym[at[len[i]]++] = (u16)i;
  for (i = 0; i < 1 << FAST; ++i) h->fast[i] = 0;
  codes_of(len, n, code);
  for (i = 0; i < n; ++i)
    if (len[i] && len[i] <= FAST) {
      u32 k = reversed(code[i], len[i]);
      for (; k < 1 << FAST; k += 1u << len[i]) h->fast[k] = ENTRY(i, len[i]);
    }
  return 1;
}

static inline void need(struct Inf *f) { /* at least 25 bits */
  while (f->n <= 24) {
    if (f->s < f->last) f->b |= (u32)*f->s++ << f->n;
    else ++f->over;
    f->n += 8;
  }
}
static inline u32 take(struct Inf *f, int n) { /* at most 16 */
  u32 v;
  need(f);
  v = f->b & ((1u << n) - 1);
  f->b >>= n;
  f->n -= n;
  return v;
}
static inline int code_next(struct Inf *f, const struct Huff *h) {
  int e, i, code = 0, first = 0, at = 0;
  need(f);
  e = h->fast[f->b & ((1 << FAST) - 1)];
  if (e) {
    f->b >>= e & 15;
    f->n -= e & 15;
    return NUMBER(e);
  }
  for (i = 1; i < 16; ++i) {
    code |= (int)(f->b & 1);
    f->b >>= 1;
    --f->n;
    if (code - first < h->count[i]) return h->sym[at + code - first];
    at += h->count[i];
    first = (first + h->count[i]) << 1;
    code <<= 1;
  }
  return -1;
}

static const u16 len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const u8 len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const u16 dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const u8 dist_more[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const u8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

static int tables_read(struct Inf *f) {
  u8 len[320];
  const int nl = (int)take(f, 5) + 257, nd = (int)take(f, 5) + 1, nc = (int)take(f, 4) + 4;
  int i;
  for (i = 0; i < 19; ++i) len[i] = 0;
  for (i = 0; i < nc; ++i) len[order[i]] = (u8)take(f, 3);
  if (nl > 286 || !huff_make(&f->lit, len, 19)) return 0;
  for (i = 0; i < nl + nd;) {
    int c = code_next(f, &f->lit), v = 0, n;
    if (c < 0 || f->over > 4) return 0;
    if (c < 16) {
      len[i++] = (u8)c;
      continue;
    }
    if (c == 16) {
      if (!i) return 0;
      v = len[i - 1];
      n = 3 + (int)take(f, 2);
    } else n = c == 17 ? 3 + (int)take(f, 3) : 11 + (int)take(f, 7);
    if (i + n > nl + nd) return 0;
    while (n-- > 0) len[i++] = (u8)v;
  }
  return huff_make(&f->lit, len, nl) && huff_make(&f->dist, len + nl, nd);
}

/* Goes on until a block ends (1), nothing more can be read or there is no more room (-1), or to has got to pause (0).
 * Up to 3 bytes after end may be written. */
static __attribute__((noinline)) int codes_run(struct Inf *f, const u8 *out, u8 **at, u8 *end, const u8 *pause) {
  const s16 *const lit = f->lit.fast, *const dist = f->dist.fast;
  const u8 *s = f->s, *const last = f->last - 1;
  u8 *to = *at;
  u32 b = f->b;
  u32 mask = (1 << FAST) - 1;
  int n = f->n, r = 0;
  __asm__("" : "+r"(mask)); /* keeps it in a register */
  /* at least 16 bits */
#define FILL() do { if (n < 16) { if (s < last) b |= __builtin_bswap16((u16)r16(s)) << n, s += 2; else { if (s == last) b |= (u32)*s++ << n; else ++f->over; ++f->over; } n += 16; } } while (0)
#define TAKE(v, k) do { FILL(); v += (int)(b & ((1u << (k)) - 1)); b >>= k; n -= k; } while (0)
#define SLOW(e, h) do { f->s = s, f->b = b, f->n = n; e = code_next(f, h); s = f->s, b = f->b, n = f->n; } while (0)
  while (to < pause) {
    int c, d;
    FILL();
    c = lit[b & mask];
    if (c < 0) { /* a byte as it is */
      b >>= c & 15, n -= c & 15;
      *to++ = (u8)(c >> 4);
      continue;
    }
    if (c) b >>= c & 15, n -= c & 15, c = NUMBER(c);
    else SLOW(c, &f->lit);
    if (c < 0 || f->over > 4) {
      r = -1;
      break;
    }
    if (c < 256) {
      *to++ = (u8)c;
      continue;
    }
    if (c == 256) {
      r = 1;
      break;
    }
    c -= 257;
    if (c >= 29) {
      r = -1;
      break;
    }
    d = len_more[c], c = len_base[c];
    if (d) TAKE(c, d);
    FILL();
    d = dist[b & mask];
    if (d) b >>= d & 15, n -= d & 15, d = d >> 4 & 255;
    else SLOW(d, &f->dist);
    if (d < 0 || d >= 30) {
      r = -1;
      break;
    }
    {
      const int more = dist_more[d];
      const u8 *from;
      d = dist_base[d];
      if (more) TAKE(d, more);
      if (d > to - out || f->over > 4) {
        r = -1;
        break;
      }
      c = MIN(c, (int)(end - to));
      from = to - d;
      if (d >= 4) {
        for (; c > 0; c -= 4, to += 4, from += 4) {
          u32 v;
          __builtin_memcpy(&v, from, 4);
          __builtin_memcpy(to, &v, 4);
        }
        to += c;
      } else while (c-- > 0) *to++ = *from++;
    }
  }
#undef FILL
#undef TAKE
#undef SLOW
  *at = to;
  f->s = s, f->b = b, f->n = n;
  return r;
}

/* Returns how many bytes there are: fewer than room if the data ends too early or is damaged, -1 when stopped. */
static int inflate(const u8 *s, int n, u8 *out, int room) { /* out has 3 bytes more */
  struct Inf *f = mem_get(sizeof(*f));
  u8 *to = out, *const end = out + room;
  int last = 0, i;
  if (!f) return 0;
  f->s = s + 2;
  f->last = s + n;
  if (n < 6 || (s[0] & 15) != 8 || (s[0] * 256 + s[1]) % 31 || s[1] & 32) last = 1;
  while (!last && to < end && f->over <= 4) {
    int kind;
    last = (int)take(f, 1);
    kind = (int)take(f, 2);
    if (kind == 3) break;
    if (!kind) {
      int k;
      take(f, f->n & 7);
      k = (int)take(f, 16);
      if ((k ^ 0xFFFF) != (int)take(f, 16)) break;
      while (f->n >= 8 && f->s > s) { /* give back what has been read ahead */
        if (f->over) --f->over;
        else --f->s;
        f->n -= 8;
      }
      f->b = 0, f->n = 0;
      k = MIN(k, MIN((int)(f->last - f->s), (int)(end - to)));
      copy_mem(to, f->s, (u32)k);
      to += k, f->s += k;
      if (f->s >= f->last) break;
      continue;
    }
    if (kind == 1) {
      u8 len[288];
      for (i = 0; i < 288; ++i) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      huff_make(&f->lit, len, 288);
      for (i = 0; i < 30; ++i) len[i] = 5;
      huff_make(&f->dist, len, 30);
    } else if (!tables_read(f)) break;
    do {
      i = codes_run(f, out, &to, end, end - to > 32768 ? to + 32768 : end);
      if (!going("Loading %", (int)(to - out), room)) {
        mem_put(f);
        return -1;
      }
    } while (!i && to < end);
    if (i < 0) break;
  }
  mem_put(f);
  return (int)(to - out);
}

/* ---- deflate ---- */

struct Def { /* bits go out from the lowest one on */
  struct Out *o;
  u32 b;
  int n;
};
static void bits(struct Def *d, u32 v, int n) { /* at most 16 */
  d->b |= v << d->n;
  d->n += n;
  while (d->n >= 8) {
    w8(d->o, d->b & 255);
    d->b >>= 8;
    d->n -= 8;
  }
}

#define HASHED 13
#define TOKENS 16384
struct Work {
  int head[1 << HASHED], prev[32768]; /* place + 1, or 0 */
  u32 token[TOKENS];                  /* a byte, or length << 16 | distance */
  u32 lit[286], dist[30];
  u8 len_code[259];
};

static int dist_code(int d) {
  int c = 0, n = 0;
  if (d <= 4) return d - 1;
  for (c = d - 1; c > 3; c >>= 1) ++n; /* the two highest bits, and how many follow */
  return n * 2 + c;
}

static void block_out(struct Def *d, struct Work *w, int n, int last) {
  u8 len[316], clen[19];
  u16 lcode[286], dcode[30], ccode[19];
  u32 count[19];
  u8 run[316], more[316];
  int i, k, nr = 0, nl = 286, nd = 30, nc = 19;
  w->lit[256] = 1;
  code_lengths(w->lit, 286, 15, len);
  while (nl > 257 && !len[nl - 1]) --nl;
  for (i = 0, k = 0; i < 30; ++i) k += w->dist[i] != 0;
  if (!k) w->dist[0] = 1;
  code_lengths(w->dist, 30, 15, len + nl);
  while (nd > 1 && !len[nl + nd - 1]) --nd;
  codes_of(len, nl, lcode);
  codes_of(len + nl, nd, dcode);
  for (i = 0; i < 19; ++i) count[i] = 0;
  for (i = 0; i < nl + nd; i += k) { /* the lengths, packed */
    for (k = 1; i + k < nl + nd && len[i + k] == len[i] && k < (len[i] ? 7 : 138); ++k) {}
    if (!len[i] && k >= 3) run[nr] = k < 11 ? 17 : 18, more[nr] = (u8)(k < 11 ? k - 3 : k - 11);
    else if (len[i] && k >= 4) {
      run[nr] = len[i];
      ++count[run[nr++]];
      run[nr] = 16, more[nr] = (u8)(k - 4);
    } else k = 1, run[nr] = len[i];
    ++count[run[nr++]];
  }
  code_lengths(count, 19, 7, clen);
  codes_of(clen, 19, ccode);
  while (nc > 4 && !clen[order[nc - 1]]) --nc;
  bits(d, (u32)last, 1);
  bits(d, 2, 2);
  bits(d, (u32)nl - 257, 5);
  bits(d, (u32)nd - 1, 5);
  bits(d, (u32)nc - 4, 4);
  for (i = 0; i < nc; ++i) bits(d, clen[order[i]], 3);
  for (i = 0; i < nr; ++i) {
    bits(d, reversed(ccode[run[i]], clen[run[i]]), clen[run[i]]);
    if (run[i] >= 16) bits(d, more[i], run[i] == 16 ? 2 : run[i] == 17 ? 3 : 7);
  }
  for (i = 0; i < nl; ++i) lcode[i] = (u16)reversed(lcode[i], len[i]);
  for (i = 0; i < nd; ++i) dcode[i] = (u16)reversed(dcode[i], len[nl + i]);
  for (i = 0; i < n; ++i) {
    const u32 t = w->token[i];
    if (t < 256) bits(d, lcode[t], len[t]);
    else {
      const int l = (int)(t >> 16), ds = (int)(t & 0xFFFF), c = w->len_code[l], e = dist_code(ds);
      bits(d, lcode[257 + c], len[257 + c]);
      bits(d, (u32)(l - len_base[c]), len_more[c]);
      bits(d, dcode[e], len[nl + e]);
      bits(d, (u32)(ds - dist_base[e]), dist_more[e]);
    }
  }
  bits(d, lcode[256], len[256]);
  for (i = 0; i < 286; ++i) w->lit[i] = 0;
  for (i = 0; i < 30; ++i) w->dist[i] = 0;
}

static inline u32 hash_of(const u8 *s) { return ((u32)s[0] << 16 ^ (u32)s[1] << 8 ^ s[2]) * 0x9E3779B1u >> (32 - HASHED); }

static int deflate(struct Out *o, const u8 *s, int n, int effort) { /* 0: stopped. effort: how many places to look at */
  struct Work *w = mem_get(sizeof(*w));
  struct Def d = {o, 0, 0};
  u32 a = 1, b = 0;
  int i = 0, k, nt = 0, shown = 0;
  if (!w) {
    o->bad = 1;
    return 1;
  }
  for (i = 0; i < 29; ++i)
    for (k = len_base[i]; k < 259 && k < len_base[i] + (1 << len_more[i]); ++k) w->len_code[k] = (u8)i;
  w->len_code[258] = 28;
  w8(o, 0x78);
  w8(o, 0x9C);
  for (i = 0; i < n && !o->bad;) {
    int best = 0, far = 0;
    if (i + 3 <= n) {
      const int most = MIN(258, n - i);
      int *const h = &w->head[hash_of(s + i)];
      int at = *h - 1, tries = effort;
      u8 end = s[i];
      while (at >= 0 && i - at <= 32768 && tries-- > 0) {
        if (s[at + best] == end && s[at] == s[i]) {
          for (k = 1; k < most && s[at + k] == s[i + k]; ++k) {}
          if (k > best) best = k, far = i - at;
          if (best >= most) break;
          end = s[i + best];
        }
        at = w->prev[at & 32767] - 1;
      }
      w->prev[i & 32767] = *h;
      *h = i + 1;
    }
    if (best > 3 || (best == 3 && far < 4096)) {
      if (far == 32768) far = 0, best = 0; /* does not fit into a token */
    } else best = 0;
    if (best) {
      w->token[nt++] = (u32)best << 16 | (u32)far;
      ++w->lit[257 + w->len_code[best]];
      ++w->dist[dist_code(far)];
      for (k = 1; k < best; ++k)
        if (i + k + 3 <= n && (best < 32 || k >= best - 8)) { /* not all of a long one: it is the same again and again */
          int *const h = &w->head[hash_of(s + i + k)];
          w->prev[(i + k) & 32767] = *h;
          *h = i + k + 1;
        } else w->prev[(i + k) & 32767] = 0;
      i += best;
    } else {
      w->token[nt++] = s[i];
      ++w->lit[s[i++]];
    }
    if (nt == TOKENS) block_out(&d, w, nt, i >= n), nt = i >= n ? -1 : 0;
    if (i - shown > 32768) {
      shown = i;
      if (!going("Saving %", i, n)) {
        mem_put(w);
        return 0;
      }
    }
  }
  if (nt >= 0) block_out(&d, w, nt, 1);
  if (d.n) bits(&d, 0, 8 - d.n);
  for (i = 0; i < n;) {
    for (k = MIN(n - i, 5552); k > 0; --k) a += s[i++], b += a;
    a %= 65521, b %= 65521;
  }
  w32(o, b << 16 | a);
  mem_put(w);
  return 1;
}

/* ---- PNG ---- */

#define ID(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
static const u8 png_sign[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
static u32 crc_table[4][256]; /* the one of PNG with its bytes turned around; for the last byte, the one before, ... */
static u32 crc(const u8 *s, int n) {
  u32 c = 0xFFFFFFFF;
  int i, k;
  if (!crc_table[0][1])
    for (i = 0; i < 256; ++i) {
      u32 v = (u32)i;
      for (k = 0; k < 32; ++k) {
        v = v & 1 ? v >> 1 ^ 0xEDB88320u : v >> 1;
        if ((k & 7) == 7) crc_table[k >> 3][i] = __builtin_bswap32(v);
      }
    }
  for (; n >= 4; n -= 4, s += 4) {
    c ^= r32(s);
    c = crc_table[3][c >> 24] ^ crc_table[2][c >> 16 & 255] ^ crc_table[1][c >> 8 & 255] ^ crc_table[0][c & 255];
  }
  while (n-- > 0) c = c << 8 ^ crc_table[0][c >> 24 ^ *s++];
  return __builtin_bswap32(~c);
}

static int is_png(const u8 *d, int n) {
  int i;
  for (i = 0; i < 8; ++i)
    if (n < 33 || d[i] != png_sign[i]) return 0;
  return r32(d + 12) == ID('I', 'H', 'D', 'R') && r32(d + 8) == 13;
}

static inline int paeth(int a, int b, int c) {
  const int pa = ABS(b - c), pb = ABS(a - c), pc = ABS(a + b - 2 * c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}
static int unfilter(u8 *r, const u8 *up, int n, int bpp) { /* r[-1] is the kind; up: the row above, or 0 */
  const u8 *const end = r + n;
  int i, kind = r[-1];
  if (kind > 4) return 0;
  if (!up) { /* as if it were black */
    if (kind == 2) kind = 0;
    if (kind == 4) kind = 1;
  }
  if (kind == 2) {
    for (i = 0; i + 4 <= n; i += 4) { /* four at a time */
      u32 a, b;
      __builtin_memcpy(&a, r + i, 4);
      __builtin_memcpy(&b, up + i, 4);
      a = ((a & 0x7F7F7F7F) + (b & 0x7F7F7F7F)) ^ ((a ^ b) & 0x80808080);
      __builtin_memcpy(r + i, &a, 4);
    }
    for (; i < n; ++i) r[i] = (u8)(r[i] + up[i]);
  } else if (kind)
    for (i = 0; i < bpp; ++i) {
      u8 *q = r + i;
      const u8 *u = up + i;
      int a = 0, c = 0;
      if (kind == 1) for (; q < end; q += bpp) *q = (u8)(a += *q);
      else if (!up) for (; q < end; q += bpp) *q = (u8)(a = (*q + (a >> 1)) & 255);
      else if (kind == 3) for (; q < end; q += bpp, u += bpp) *q = (u8)(a = (*q + ((a + *u) >> 1)) & 255);
      else
        for (; q < end; q += bpp, u += bpp) {
          const int b = *u;
          int pa = b - c, pb = a - c, pc = pa + pb;
          if (pa < 0) pa = -pa;
          if (pb < 0) pb = -pb;
          if (pc < 0) pc = -pc;
          if (pa > pb || pa > pc) a = pb <= pc ? b : c;
          *q = (u8)(a = (a + *q) & 255);
          c = b;
        }
    }
  return 1;
}

struct Png {
  int type, bits, channels, key; /* key: one colour is clear */
  u32 r, g, b;                   /* that colour */
  u8 alpha[256];
};

static void png_pixels(const struct Png *g, const u8 *s, int n, px *to, int step, int *clear) {
  const int wide = g->bits == 16;
  int i;
  if (g->bits == 8 && g->type == 2 && !g->key) {
    for (i = 0; i < n; ++i, to += step, s += 3) *to = r32(s) >> 8;
    return;
  }
  for (i = 0; i < n; ++i, to += step) {
    px c;
    int a = 255;
    if (g->type == 2 || g->type == 6) {
      c = wide ? (u32)s[0] << 16 | (u32)s[2] << 8 | s[4] : (u32)s[0] << 16 | (u32)s[1] << 8 | s[2];
      if (g->key && (wide ? r16(s) == g->r && r16(s + 2) == g->g && r16(s + 4) == g->b : c == (g->r << 16 | g->g << 8 | g->b))) a = 0;
      s += wide ? 6 : 3;
    } else if (wide) {
      c = s[0];
      if (g->key && r16(s) == g->r) a = 0;
      s += 2;
    } else if (g->bits == 8) c = *s++, a = g->alpha[c];
    else {
      c = (px)(s[i * g->bits >> 3] >> (8 - g->bits - (i * g->bits & 7))) & ((1u << g->bits) - 1);
      a = g->alpha[c];
    }
    if (g->type & 4) a = *s, s += wide ? 2 : 1;
    if (a != 255) *clear = 1;
    *to = a ? c | (u32)(255 - a) << 24 : CLEAR;
  }
}

static const char *png_read(const u8 *d, int n, struct Image *im) {
  static const u8 many[7] = {1, 0, 3, 1, 2, 0, 4}, x0[8] = {0, 4, 0, 2, 0, 1, 0, 0}, y0[8] = {0, 0, 4, 0, 2, 0, 1, 0}, dx[8] = {8, 8, 4, 4, 2, 2, 1, 1}, dy[8] = {8, 8, 8, 4, 4, 2, 2, 1};
  struct Png g;
  const u8 *at;
  u8 *z, *raw;
  u32 total = 0, size = 0;
  int i, k, nz = 0, got, colours = 0, bpp, lace, pass, done = 0, clear = 0;
  im->w = (int)r32(d + 16), im->h = (int)r32(d + 20);
  g.bits = d[24], g.type = d[25], g.key = 0, lace = d[28];
  g.r = g.g = g.b = 0;
  for (i = 0; i < 256; ++i) g.alpha[i] = 255;
  if (g.type > 6 || !many[g.type] || (g.bits != 1 && g.bits != 2 && g.bits != 4 && g.bits != 8 && g.bits != 16) || (g.bits < 8 && g.type && g.type != 3) || (g.bits == 16 && g.type == 3) || d[26] || d[27] || lace > 1)
    return "This kind of PNG is not known.";
  g.channels = many[g.type];
  if (!size_fits(im->w, im->h)) return no_file_room;
  im->rgb = (g.type & 2) && g.type != 3;
  if (!(g.type & 2)) { /* greys */
    colours = 1 << MIN(g.bits, 8);
    for (i = 0; i < colours; ++i) im->c.rgb[i] = (u32)(i * 255 / (colours - 1)) * 0x10101u;
  }
  for (at = d + 8; d + n - at > 8; at += r32(at) + 12) {
    const u32 what = r32(at + 4);
    const int len = (int)MIN(r32(at), (u32)(d + n - at - 8)), good = d + n - at - 12 >= len && (u32)len == r32(at) && crc(at + 4, len + 4) == r32(at + 8 + len);
    const u8 *s = at + 8;
    if (what == ID('I', 'D', 'A', 'T')) nz += len;
    if (!good || what == ID('I', 'E', 'N', 'D')) break; /* what came before, and a part of the picture, is still of use */
    if (what == ID('P', 'L', 'T', 'E') && g.type == 3)
      for (colours = MIN(len / 3, 1 << g.bits), i = 0; i < colours; ++i) im->c.rgb[i] = (u32)s[i * 3] << 16 | (u32)s[i * 3 + 1] << 8 | s[i * 3 + 2];
    if (what == ID('t', 'R', 'N', 'S')) {
      if (g.type == 3) for (i = 0; i < MIN(len, 256); ++i) g.alpha[i] = s[i];
      else if (!g.type && len >= 2) {
        g.key = 1, g.r = r16(s);
        if (g.bits <= 8) g.alpha[g.r & 255] = 0;
      } else if (g.type == 2 && len >= 6) g.key = 1, g.r = r16(s), g.g = r16(s + 2), g.b = r16(s + 4);
    }
  }
  if (g.type == 3 && !colours) return file_cut;
  bpp = MAX(g.channels * g.bits / 8, 1);
  for (pass = lace ? 0 : 7; pass < (lace ? 7 : 8); ++pass) {
    const u32 pw = (u32)(im->w - x0[pass] + dx[pass] - 1) / dx[pass], ph = (u32)(im->h - y0[pass] + dy[pass] - 1) / dy[pass];
    if (im->w > x0[pass] && im->h > y0[pass]) size += ((pw * (u32)(g.channels * g.bits) + 7) / 8 + 1) * ph;
  }
  if (size > 0x40000000) return no_file_room;
  z = mem_get((u32)nz + 8);
  raw = mem_get(size + 8);
  im->p = mem_get((u32)im->w * (u32)im->h * 4);
  if (!z || !raw || !im->p) {
    mem_put(z);
    mem_put(raw);
    mem_put(im->p);
    im->p = 0;
    return no_memory;
  }
  for (at = d + 8, k = 0; k < nz; at += r32(at) + 12)
    if (r32(at + 4) == ID('I', 'D', 'A', 'T')) {
      const int len = (int)MIN(r32(at), (u32)(nz - k));
      copy_mem(z + k, at + 8, (u32)len);
      k += len;
    }
  got = inflate(z, nz, raw, (int)size);
  mem_put(z);
  for (pass = lace ? 0 : 7; got > 0 && pass < (lace ? 7 : 8); ++pass) {
    const int pw = (im->w - x0[pass] + dx[pass] - 1) / dx[pass], row = (pw * g.channels * g.bits + 7) / 8;
    int y;
    const u8 *up = 0;
    if (im->w <= x0[pass]) continue;
    for (y = y0[pass]; y < im->h && total + (u32)row < (u32)got; y += dy[pass]) {
      u8 *r = raw + total + 1;
      if (!unfilter(r, up, row, bpp)) {
        got = 0;
        break;
      }
      png_pixels(&g, r, pw, im->p + y * im->w + x0[pass], dx[pass], &clear);
      up = r;
      total += (u32)row + 1;
      done = 1;
    }
  }
  mem_put(raw);
  if (!done) {
    mem_put(im->p);
    im->p = 0;
    return got < 0 ? stopped : file_cut;
  }
  im->masked = clear;
  im->has_colours = im->rgb ? 0 : colours;
  for (im->depth = 1; 1 << im->depth < colours; ++im->depth) {}
  if (!im->rgb)
    for (i = colours; i < 256; ++i) im->c.rgb[i] = 0;
  return 0;
}

static u32 chunk(struct Out *o, u32 id) {
  w32(o, 0);
  w32(o, id);
  return o->n;
}
static void chunk_end(struct Out *o, u32 at) {
  if (o->bad) return;
  patch32(o, at - 8, o->n - at);
  w32(o, crc(o->p + at - 4, (int)(o->n - at) + 4));
}

/* clear: the colour number for clear pixels, or -1. channels: 1, 3 or 4 */
static void png_row(const px *s, int w, int bits_, int channels, int clear, u8 *to) {
  int x;
  if (channels == 1) {
    u32 v = 0;
    int have = 0;
    for (x = 0; x < w; ++x) {
      v = v << bits_ | (s[x] >> 24 ? (u32)clear : s[x] & 255);
      have += bits_;
      if (have == 8) *to++ = (u8)v, v = 0, have = 0;
    }
    if (have) *to = (u8)(v << (8 - have));
    return;
  }
  for (x = 0; x < w; ++x) {
    const px c = s[x];
    *to++ = (u8)(c >> 16), *to++ = (u8)(c >> 8), *to++ = (u8)c;
    if (channels == 4) *to++ = (u8)(255 - (c >> 24));
  }
}

static void filter(int kind, const u8 *s, const u8 *up, int n, int bpp, u8 *to) {
  int i, x;
  *to++ = (u8)kind;
  if (!kind) copy_mem(to, s, (u32)n);
  else if (kind == 2) for (x = 0; x < n; ++x) to[x] = (u8)(s[x] - up[x]);
  else
    for (i = 0; i < bpp; ++i) {
      int a = 0, c = 0;
      for (x = i; x < n; x += bpp) {
        const int v = s[x], u = up[x];
        to[x] = (u8)(v - (kind == 1 ? a : kind == 3 ? (a + u) >> 1 : paeth(a, u, c)));
        a = v, c = u;
      }
    }
}

static const char *png_make(struct Out *o, const px *p, int w, int h, int rgb, int brush) {
  int channels = rgb ? 3 : 1, b = 8, clear = -1, colours = rgb ? 0 : ncol, x, y, k, row, stop;
  u32 at, i;
  const u32 n = (u32)w * (u32)h;
  u8 *raw, *line, *to;
  px *flat = 0;
  if (brush) { /* clear pixels become a colour of their own, if one is free and none is half clear */
    u8 used[256];
    int part = 0;
    for (x = 0; x < 256; ++x) used[x] = 0;
    for (i = 0; i < n; ++i)
      if (p[i] >> 24 == 255) clear = -2;
      else if (p[i] >> 24) part = 1;
      else used[p[i] & 255] = 1;
    if (part || clear == -2) {
      if (rgb) channels = 4;
      else if (part) channels = 4;
      else {
        for (clear = 0; clear < 256 && (clear < ncol || used[clear]); ++clear) {}
        for (x = 0; clear == 256 && x < 256; ++x)
          if (!used[x]) clear = x;
        if (clear == 256) channels = 4;
        else colours = MAX(colours, clear + 1);
      }
    }
  }
  if (channels == 1) {
    b = colours <= 2 ? 1 : colours <= 4 ? 2 : colours <= 16 ? 4 : 8;
    row = (w * b + 7) / 8;
  } else row = w * channels;
  line = mem_get((u32)row * 2);
  raw = mem_get((u32)(row + 1) * (u32)h);
  if (!rgb && channels == 4) flat = mem_get((u32)w * 4);
  if (!line || !raw || (!rgb && channels == 4 && !flat)) {
    mem_put(line);
    mem_put(raw);
    mem_put(flat);
    return no_memory;
  }
  for (x = 0; x < 8; ++x) w8(o, png_sign[x]);
  at = chunk(o, ID('I', 'H', 'D', 'R'));
  w32(o, (u32)w);
  w32(o, (u32)h);
  w8(o, (u32)b);
  w8(o, channels == 1 ? 3 : channels == 3 ? 2 : 6);
  w8(o, 0), w8(o, 0), w8(o, 0);
  chunk_end(o, at);
  if (channels == 1) {
    at = chunk(o, ID('P', 'L', 'T', 'E'));
    for (x = 0; x < colours; ++x) {
      const u32 c = x == clear ? 0 : C.rgb[x];
      w8(o, c >> 16 & 255), w8(o, c >> 8 & 255), w8(o, c & 255);
    }
    chunk_end(o, at);
    if (clear >= 0) {
      at = chunk(o, ID('t', 'R', 'N', 'S'));
      for (x = 0; x <= clear; ++x) w8(o, x == clear ? 0 : 255);
      chunk_end(o, at);
    }
  }
  to = raw;
  for (y = 0; y < h; ++y, to += row + 1) {
    const px *s = p + (u32)y * (u32)w;
    u8 *const now = line + (y & 1 ? row : 0), *const up = line + (y & 1 ? 0 : row);
    u32 sum[5] = {0, 0, 0, 0, 0};
    const int bpp = channels;
    if (flat) {
      for (x = 0; x < w; ++x) flat[x] = (C.rgb[s[x] & 255] & RGB_MASK) | (s[x] & CLEAR);
      s = flat;
    }
    png_row(s, w, b, channels, clear, now);
    if (channels == 1) {
      to[0] = 0;
      copy_mem(to + 1, now, (u32)row);
      continue;
    }
    /* the filter that leaves the smallest numbers, going by a part of them; above the first row, line is clear */
    for (x = bpp; x < row; x += row > 600 ? 5 : 1) {
      const int v = now[x], a = now[x - bpp], u = up[x], c = up[x - bpp];
      sum[0] += (u32)ABS((s8)v);
      sum[1] += (u32)ABS((s8)(v - a));
      sum[2] += (u32)ABS((s8)(v - u));
      sum[3] += (u32)ABS((s8)(v - ((a + u) >> 1)));
      sum[4] += (u32)ABS((s8)(v - paeth(a, u, c)));
    }
    for (k = 0, x = 1; x < 5; ++x)
      if (sum[x] < sum[k]) k = x;
    filter(k, now, up, row, bpp, to);
  }
  mem_put(line);
  mem_put(flat);
  at = chunk(o, ID('I', 'D', 'A', 'T'));
  stop = !deflate(o, raw, (row + 1) * h, channels == 1 ? 24 : 8);
  mem_put(raw);
  chunk_end(o, at);
  at = chunk(o, ID('I', 'E', 'N', 'D'));
  chunk_end(o, at);
  return stop ? stopped : 0;
}

/* ---- another size ---- */

px picture_px(const struct Image *im, px c) { /* a pixel on the ground of the picture, as 00RRGGBB */
  const u32 v = im->rgb ? c & RGB_MASK : im->c.rgb[c & 255] & RGB_MASK;
  return !(c >> 24) ? v : c >> 24 == 255 ? im->ground : mix(v, im->ground, (int)(c >> 24) * 256 / 255);
}

struct Span { u32 at, all; u16 head, tail; int whole; }; /* what one new pixel covers: a part of a pixel, whole ones, and a part. In 256ths. */

static struct Span *spans_of(u32 length, int n) { /* n equal steps through a length, exactly */
  struct Span *list = mem_get((u32)n * sizeof(*list)), *p = list;
  const u32 step = length / (u32)n, more = length % (u32)n;
  u32 at = 0, rest = 0;
  int i;
  for (i = 0; list && i < n; ++i, ++p) {
    u32 all = step, in = at & 255;
    rest += more;
    if (rest >= (u32)n) rest -= (u32)n, ++all;
    p->at = at >> 8;
    p->all = all;
    p->head = (u16)(in || all < 256 ? MIN(256 - in, all) : 0);
    p->whole = (int)((all - p->head) >> 8);
    p->tail = (u16)((all - p->head) & 255);
    at += all;
  }
  return list;
}
/* Makes one line of averages after the other. What lines have in common is added up first, four bytes at a time. */
struct Shrink {
  struct Span *across, *down;
  u32 *sum;  /* two 16-bit sums in each: bytes 0 and 2, then 1 and 3 */
  u16 *line; /* the sums in their order */
  int n, tw, unit, skip; /* longs in a line; weight of a whole line; of very many lines only some are looked at */
};
static int shrink_start(struct Shrink *s, int bytes, u32 wide, u32 high, int tw, int th) {
  int most;
  s->across = s->down = 0, s->sum = 0, s->line = 0;
  if (wide < (u32)tw || high < (u32)th) return 0;
  s->n = (bytes + 3) >> 2, s->tw = tw;
  s->across = spans_of(wide, tw), s->down = spans_of(high, th);
  s->sum = mem_get((u32)s->n * 8), s->line = mem_get((u32)s->n * 8 + 16);
  most = (int)(high / (u32)th >> 8) + 2; /* so many lines at most */
  for (s->unit = 256; s->unit > 1 && s->unit * most > 256; s->unit >>= 1) {}
  s->skip = (most + 255) / 256;
  return s->across && s->down && s->sum && s->line;
}
static void shrink_end(struct Shrink *s) { mem_put(s->across), mem_put(s->down), mem_put(s->sum), mem_put(s->line); }

static __attribute__((noinline)) void lines_add(u32 *t, const u8 *s, int n, u32 weight, int first) {
  u32 mask = 0xFF00FF;
  __asm__("" : "+r"(mask));
  if (first) for (; n > 0; --n, s += 4) {
    const u32 v = r32(s);
    *t++ = (v >> 8 & mask) * weight, *t++ = (v & mask) * weight;
  } else for (; n > 0; --n, s += 4) {
    const u32 v = r32(s);
    *t++ += (v >> 8 & mask) * weight, *t++ += (v & mask) * weight;
  }
}
static u32 shrink_line(const struct Shrink *s, int y, const u8 *(*row)(const void *of, u32 line), const void *of) { /* returns the sum of the weights */
  const struct Span *d = &s->down[y];
  const int lines = (d->head != 0) + d->whole + (d->tail != 0);
  const u32 *t = s->sum;
  u16 *to = s->line;
  u32 all = 0;
  int i;
  for (i = 0; i < lines; i += s->skip) {
    const int part = i == 0 && d->head ? d->head : i < lines - 1 || !d->tail ? 256 : d->tail;
    const u32 weight = (u32)(part * s->unit + 128) >> 8;
    if (!weight && (all || i < lines - 1)) continue;
    lines_add(s->sum, row(of, d->at + (u32)i), s->n, MAX(weight, 1u), !all);
    all += MAX(weight, 1u);
  }
  for (i = s->n; i > 0; --i, to += 4) {
    const u32 a = *t++, b = *t++;
    to[0] = (u16)(a >> 16), to[1] = (u16)(b >> 16), to[2] = (u16)a, to[3] = (u16)b;
  }
  return all;
}
static __attribute__((noinline)) void across_line(const struct Shrink *s, u32 weight, const u16 *line, int step, u8 *to, int apart) {
  const struct Span *c = s->across;
  int x, n;
  for (x = s->tw; x > 0; --x, ++c, to += apart) {
    const u16 *p = line + c->at * (u32)step;
    u32 v = 0, r = 0, all = c->all;
    if (c->head) v = (u32)*p * c->head, p += step;
    for (n = c->whole; n > 0; --n, p += step) r += *p;
    if (c->tail) v += (u32)*p * c->tail;
    if (all < 65536) v += r << 8, all *= weight;
    else v = r + (v >> 8), all = (all >> 8) * weight;
    v = (v + all / 2) / all;
    *to = (u8)MIN(v, 255u);
  }
}

struct Plane { const u8 *p; u32 stride; };
static const u8 *plane_row(const void *of, u32 line) { return ((const struct Plane *)of)->p + line * ((const struct Plane *)of)->stride; }

/* One colour of a picture in another size. Each new pixel is the average of what it covers. */
static int plane_resize(const u8 *from, int stride, u32 wide, u32 high, u8 *to, int tw, int th) {
  const struct Plane of = {from, (u32)stride};
  struct Shrink s;
  const int ok = shrink_start(&s, (int)((wide + 255) >> 8), wide, high, tw, th);
  int y;
  for (y = 0; ok && y < th; ++y, to += tw) across_line(&s, shrink_line(&s, y, plane_row, &of), s.line, 1, to, 1);
  shrink_end(&s);
  return ok;
}

struct Rows { const struct Image *im; px *line; }; /* line: when the pixels have to be looked up */
static const u8 *image_row(const void *of, u32 line) {
  const struct Rows *r = of;
  const px *s = r->im->p + line * (u32)r->im->w;
  int x;
  if (!r->line) return (const u8 *)s;
  for (x = 0; x < r->im->w; ++x) r->line[x] = picture_px(r->im, s[x]);
  return (const u8 *)r->line;
}

/* area: what there is of the picture, in 256ths of a pixel. */
static const char *image_resize(struct Image *im, int tw, int th, const u32 *area) {
  const int plain = im->rgb && !im->masked;
  px *p = mem_get((u32)tw * (u32)th * 4), *line = plain ? 0 : mem_get((u32)im->w * 4);
  const struct Rows of = {im, line};
  const px where = 0x00010203; /* red is byte 1 on the Amiga */
  struct Shrink s;
  const int ok = shrink_start(&s, im->w * 4, area[0], area[1], tw, th) && p && (plain || line);
  int y, k;
  for (y = 0; ok && y < th; ++y) {
    const u32 weight = shrink_line(&s, y, image_row, &of);
    for (k = 0; k < 4; ++k)
      if (((const u8 *)&where)[k]) across_line(&s, weight, s.line + k, 4, (u8 *)(p + y * tw) + k, 4);
  }
  shrink_end(&s);
  mem_put(line);
  if (!ok) {
    mem_put(p);
    return no_memory;
  }
  mem_put(im->p);
  im->p = p;
  im->w = tw, im->h = th;
  im->rgb = 1, im->masked = 0, im->has_colours = 0;
  return 0;
}

static void fitted(int w, int h, const struct Room *fit, int *tw, int *th) { /* as large as it goes, in its proportions */
  const u32 wide = (u32)w * (u32)fit->ay, high = (u32)h * (u32)fit->ax;
  *tw = fit->w, *th = (int)((u64)(u32)fit->w * high / wide);
  if (*th > fit->h) *th = fit->h, *tw = (int)((u64)(u32)fit->h * wide / high);
  *tw = MAX(*tw, 1), *th = MAX(*th, 1);
}

/* ---- JPEG: what both ways share ---- */

static const u8 zigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                              35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

/* The cosine transform in the form of Loeffler, Ligtenberg and Moschytz. 4096 is 1.0. Calculated
 * without signs, so that nonsense in a file cannot overflow; the last step gives them back. */
#define K(x) ((u32)(int)((x) * 4096 + ((x) < 0 ? -0.5 : 0.5)))
#define DOWN(v, n) ((u32)((int)((v) + (1u << ((n) - 1))) >> (n)))

/* ---- reading ---- */

struct JHuff {
  u16 fast[512]; /* length and number of a code of up to 9 bits */
  s16 quick[512]; /* with the number that follows, when 9 bits hold both: number, zeros before it, bits */
  int top[18], first[17], at[17];
  u8 sym[256];
  int ok;
};
struct Comp {
  int id, h, v, tq, td, ta;
  int bw, bh, cw, ch; /* blocks there is room for, and blocks with a part of the picture */
  int pred, stride, size; /* size: of a block in out */
  int down, many;      /* bits after the point in a block; how many numbers of it are of use */
  u8 to[64];           /* where they go in it; 64: nowhere */
  s16 *coef;
  u8 *out;
};
struct Jpeg {
  const u8 *s, *first, *last;
  u32 b;
  int n, over;
  int w, h, nc, progressive, hmax, vmax, interval, turn, adobe, size; /* size: of a block in the picture, 8 or less */
  int eobrun;
  u16 q[4][64]; /* in the order of the file */
  struct JHuff dc[4], ac[4];
  struct Comp c[4];
  u8 lim[1024];
  int block[65];
  u32 mul[4][64];      /* of every component, in the order of the file: what a number counts for */
};

static int is_jpeg(const u8 *d, int n) { return n > 20 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF; }

static int exif_turn(const u8 *s, int n) { /* how the camera was held: 1..8 */
  u32 at;
  int i, count, le;
  if (n < 20 || r32(s) != ID('E', 'x', 'i', 'f')) return 0;
  s += 6, n -= 6;
  le = s[0] == 'I';
#define R16(p) (le ? (u32)(p)[1] << 8 | (p)[0] : r16(p))
  at = le ? R16(s + 6) << 16 | R16(s + 4) : r32(s + 4);
  if (at > (u32)n - 2) return 0;
  count = (int)R16(s + at);
  for (i = 0, at += 2; i < count && at + 12 <= (u32)n; ++i, at += 12)
    if (R16(s + at) == 0x112) return (int)R16(s + at + 8);
#undef R16
  return 0;
}

static int jhuff_make(struct JHuff *h, const u8 *bits_, const u8 *vals, int n) {
  int i, k, code = 0, at = 0;
  for (i = 0; i < 512; ++i) h->fast[i] = 0;
  for (i = 0; i < n; ++i) h->sym[i] = vals[i];
  for (i = 1; i <= 16; ++i) {
    h->first[i] = code;
    h->at[i] = at;
    for (k = 0; k < bits_[i - 1]; ++k, ++code, ++at) {
      if (code >= 1 << i) return 0;
      if (i <= 9) {
        int f = code << (9 - i);
        const int e = (code + 1) << (9 - i);
        for (; f < e; ++f) h->fast[f] = (u16)(i << 8 | h->sym[at]);
      }
    }
    h->top[i] = bits_[i - 1] ? code : -1; /* codes of this length are below it */
    code <<= 1;
  }
  for (i = 0; i < 512; ++i) {
    const int e = h->fast[i], size = e & 15, all = (e >> 8) + size;
    h->quick[i] = 0;
    if (e && size && size < 8 && all <= 9) {
      const int v = i >> (9 - all) & ((1 << size) - 1);
      h->quick[i] = (s16)((v < 1 << (size - 1) ? v - (1 << size) + 1 : v) * 256 | (e & 0xF0) | all);
    }
  }
  h->ok = 1;
  return 1;
}

static inline void jneed(struct Jpeg *j) { /* at least 25 bits; zeros after the end and after a marker */
  while (j->n <= 24) {
    u32 v = 0;
    if (j->s < j->last && (j->s[0] != 0xFF || (j->s + 1 < j->last && !j->s[1]))) {
      v = j->s[0];
      j->s += v == 0xFF ? 2 : 1;
    } else ++j->over;
    j->b |= v << (24 - j->n);
    j->n += 8;
  }
}
static inline int jtake(struct Jpeg *j, int n) { /* at most 16 */
  int v;
  if (!n) return 0;
  jneed(j);
  v = (int)(j->b >> (32 - n));
  j->b <<= n;
  j->n -= n;
  return v;
}
static inline int jsigned(struct Jpeg *j, int n) {
  const int v = jtake(j, n);
  return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}
static inline int jcode(struct Jpeg *j, const struct JHuff *h) {
  int e, i;
  jneed(j);
  e = h->fast[j->b >> 23];
  if (e) {
    j->b <<= e >> 8;
    j->n -= e >> 8;
    return e & 255;
  }
  for (i = 10; i <= 16; ++i) {
    const int c = (int)(j->b >> (32 - i));
    if (c < h->top[i] && c >= h->first[i]) {
      j->b <<= i;
      j->n -= i;
      return h->sym[h->at[i] + c - h->first[i]];
    }
  }
  j->over += 1000;
  return 0;
}

/* The same with the bits in variables */
#define JSTATE const u8 *s = j->s, *const last = j->last - 1; u32 b = j->b; int n = j->n
#define JSAVE() (j->s = s, j->b = b, j->n = n)
#define JNEED() do { /* at least 17 bits */ \
    if (n <= 16) { \
      const u32 v_ = s < last ? r16(s) : 0xFFFF; \
      if (v_ < 0xFF00 && (v_ & 255) != 255) b |= v_ << (16 - n), n += 16, s += 2; \
      else { \
        JSAVE(); \
        jneed(j); \
        s = j->s, b = j->b, n = j->n; \
      } \
    } \
  } while (0)
#define JCODE(c, h) do { \
    JNEED(); \
    c = (h)->fast[b >> 23]; \
    if (c) b <<= c >> 8, n -= c >> 8, c &= 255; \
    else { \
      JSAVE(); \
      c = jcode(j, h); \
      s = j->s, b = j->b, n = j->n; \
    } \
  } while (0)
#define JSIGNED(v, k) do { /* k: 1 to 15 */ \
    if (n < (k)) JNEED(); \
    v = (int)(b >> (32 - (k))); \
    if ((int)b >= 0) v -= (1 << (k)) - 1; \
    b <<= (k), n -= (k); \
  } while (0)
#define JBIT(v) do { \
    if (!n) JNEED(); \
    v = (int)b < 0; \
    b <<= 1, --n; \
  } while (0)

static void idct_1(const int *s, int step, u32 *t) { /* eight values, 2.83 times as large and 4096 times */
  const u32 s0 = (u32)s[0], s1 = (u32)s[step], s2 = (u32)s[2 * step], s3 = (u32)s[3 * step], s4 = (u32)s[4 * step], s5 = (u32)s[5 * step], s6 = (u32)s[6 * step], s7 = (u32)s[7 * step];
  const u32 z = (s2 + s6) * K(0.541196100), e2 = z - s6 * K(1.847759065), e3 = z + s2 * K(0.765366865);
  const u32 e0 = (s0 + s4) << 12, e1 = (s0 - s4) << 12;
  const u32 a = e0 + e3, d = e0 - e3, b = e1 + e2, c = e1 - e2;
  const u32 z5 = (s7 + s3 + s5 + s1) * K(1.175875602);
  const u32 z1 = (s7 + s1) * K(-0.899976223), z2 = (s5 + s3) * K(-2.562915447), z3 = (s7 + s3) * K(-1.961570560) + z5, z4 = (s5 + s1) * K(-0.390180644) + z5;
  const u32 o0 = s7 * K(0.298631336) + z1 + z3, o1 = s5 * K(2.053119869) + z2 + z4, o2 = s3 * K(3.072711026) + z2 + z3, o3 = s1 * K(1.501321110) + z1 + z4;
  t[0] = a + o3, t[7] = a - o3, t[1] = b + o2, t[6] = b - o2, t[2] = c + o1, t[5] = c - o1, t[3] = d + o0, t[4] = d - o0;
}

/* For a smaller picture only the lowest frequencies count. The ones of 4 x 4 come with the factors for this form. */
static void idct_4(const int *b, const u8 *lim, u8 *to, int stride) {
  u32 t[16];
  int i;
#define STEP(v0, v1, v2, v3) \
  const u32 s0 = (v0), s1 = (v1), s2 = (v2), s3 = (v3); \
  const u32 e0 = s0 + s2, e1 = s0 - s2, o0 = s1 + s3, o1 = (u32)((int)((s1 - s3) * 1448) >> 10) - o0
  for (i = 0; i < 4; ++i) {
    STEP((u32)b[i], (u32)b[4 + i], (u32)b[8 + i], (u32)b[12 + i]);
    t[i] = e0 + o0, t[4 + i] = e1 + o1, t[8 + i] = e1 - o1, t[12 + i] = e0 - o0;
  }
  for (i = 0; i < 16; i += 4, to += stride) {
    STEP(t[i] + 256, t[i + 1], t[i + 2], t[i + 3]);
    to[0] = lim[(e0 + o0) >> 9 & 1023], to[1] = lim[(e1 + o1) >> 9 & 1023], to[2] = lim[(e1 - o1) >> 9 & 1023], to[3] = lim[(e0 - o0) >> 9 & 1023];
  }
#undef STEP
}

static __attribute__((noinline)) void block_show(struct Jpeg *j, const struct Comp *c, int flat, u8 *to) { /* flat: there is only the first number. Clears the block. */
  const int size = c->size, stride = c->stride;
  int *const b = j->block;
  int tmp[64], x, y;
  u32 t[8];
  if (flat || size == 1) {
    const u32 v = j->lim[DOWN((u32)b[0], c->down) & 1023] * 0x01010101u;
    if (size == 8) for (y = 0; y < 8; ++y, to += stride) ((u32 *)(void *)to)[0] = ((u32 *)(void *)to)[1] = v;
    else if (size == 4) for (y = 0; y < 4; ++y, to += stride) *(u32 *)(void *)to = v;
    else for (y = 0; y < size; ++y, to += stride) for (x = 0; x < size; ++x) to[x] = (u8)v;
    b[0] = 0;
    return;
  }
  if (size == 2) { /* each way: 1/2 (0.707 a +- 0.707 b) */
    const u32 a = (u32)b[0], h = (u32)b[1], v = (u32)b[2], d = (u32)b[3];
    to[0] = j->lim[DOWN(a + h + v + d, 3) & 1023], to[1] = j->lim[DOWN(a - h + v - d, 3) & 1023];
    to[stride] = j->lim[DOWN(a + h - v - d, 3) & 1023], to[stride + 1] = j->lim[DOWN(a - h - v + d, 3) & 1023];
    b[0] = b[1] = b[2] = b[3] = 0;
    return;
  }
  if (size == 4) {
    idct_4(b, j->lim, to, stride);
    for (x = 0; x < 16; x += 4) b[x] = b[x + 1] = b[x + 2] = b[x + 3] = 0;
    return;
  }
  for (x = 0; x < 8; ++x) {
    if (!(b[8 + x] | b[16 + x] | b[24 + x] | b[32 + x] | b[40 + x] | b[48 + x] | b[56 + x])) {
      for (y = 0; y < 8; ++y) tmp[y * 8 + x] = b[x] * 4;
      continue;
    }
    idct_1(b + x, 8, t);
    for (y = 0; y < 8; ++y) tmp[y * 8 + x] = (int)DOWN(t[y], 10);
  }
  for (y = 0; y < 8; ++y, to += stride) {
    idct_1(tmp + y * 8, 1, t);
    for (x = 0; x < 8; ++x) to[x] = j->lim[DOWN(t[x], 17) & 1023];
  }
  for (x = 0; x < 64; x += 8) b[x] = b[x + 1] = b[x + 2] = b[x + 3] = b[x + 4] = b[x + 5] = b[x + 6] = b[x + 7] = 0;
}

static void factors(struct Jpeg *j, const struct Comp *c) {
  static const u16 f[4] = {23170, 30274, 23170, 12540}; /* 65536 times cos / 2 of the four frequencies; the last two with the turn that idct_4 leaves out */
  u32 *const m = j->mul[c - j->c];
  int k;
  for (k = 0; k < 64; ++k) {
    const int z = zigzag[k];
    m[k] = c->size != 4 ? j->q[c->tq][k] : (z & 4) || z > 31 ? 0 : (j->q[c->tq][k] * ((f[z & 3] * (u32)f[z >> 3] + 32768) >> 16) + 64) >> 7;
  }
}

static __attribute__((noinline)) void block_plain(struct Jpeg *j, struct Comp *c, int bx, int by) {
  const struct JHuff *const ac = &j->ac[c->ta], *const dc = &j->dc[c->td];
  const u32 *const m = j->mul[c - j->c];
  const u8 *const at = c->to;
  int *const to = j->block;
  int k, e, v, most = 0;
  JSTATE;
  JCODE(e, dc);
  e &= 15;
  if (e) {
    JSIGNED(v, e);
    c->pred = (s16)(c->pred + v);
  }
  to[0] = (int)((u32)c->pred * m[0]);
  for (k = 1; k < 64; ++k) {
    JNEED();
    e = ac->quick[b >> 23];
    if (e) {
      b <<= e & 15, n -= e & 15;
      k += e >> 4 & 15;
      v = e >> 8;
    } else {
      JCODE(e, ac);
      if (!(e & 15)) {
        if (e != 0xF0) break;
        k += 15;
        continue;
      }
      k += e >> 4;
      e &= 15;
      JSIGNED(v, e);
    }
    if (k > 63) break;
    to[at[k]] = (int)((u32)v * m[k]);
    if (!most) most = k;
  }
  JSAVE();
  block_show(j, c, !most || most >= c->many, c->out + (by * c->stride + bx) * c->size);
}

static __attribute__((noinline)) void block_step(struct Jpeg *j, struct Comp *c, s16 *to, int ss, int se, int ah, int al) { /* of a picture that comes in several passes */
  const struct JHuff *const ac = &j->ac[c->ta];
  const int one = 1 << al;
  int k, e, v;
  JSTATE;
  if (!ss) {
    if (ah) {
      JBIT(e);
      if (e) to[0] = (s16)(to[0] | one);
    } else {
      const struct JHuff *const dc = &j->dc[c->td];
      JCODE(e, dc);
      e &= 15;
      if (e) {
        JSIGNED(v, e);
        c->pred = (s16)(c->pred + v);
      }
      to[0] = (s16)(c->pred * one);
    }
    JSAVE();
    return;
  }
  if (!ah) {
    if (j->eobrun) {
      --j->eobrun;
      return;
    }
    for (k = ss; k <= se; ++k) {
      JNEED();
      e = ac->quick[b >> 23];
      if (e) {
        b <<= e & 15, n -= e & 15;
        k += e >> 4 & 15;
        v = e >> 8;
      } else {
        JCODE(e, ac);
        if (!(e & 15)) {
          e >>= 4;
          if (e < 15) {
            JSAVE();
            j->eobrun = (1 << e) - 1 + jtake(j, e);
            return;
          }
          k += 15;
          continue;
        }
        k += e >> 4;
        e &= 15;
        JSIGNED(v, e);
      }
      if (k > 63) break;
      to[k] = (s16)(v * one);
    }
    JSAVE();
    return;
  }
#define MORE(p) do { /* one more bit for a number that is not 0 */ \
    JBIT(e); \
    if (e && !(*(p) & one)) *(p) = (s16)(*(p) + (*(p) > 0 ? one : -one)); \
  } while (0)
  k = ss;
  if (!j->eobrun)
    for (; k <= se; ++k) {
      int r;
      JCODE(e, ac);
      r = e >> 4, v = 0;
      if (e & 15) {
        JBIT(e);
        v = e ? one : -one;
      } else if (r < 15) {
        JSAVE();
        j->eobrun = (1 << r) + jtake(j, r);
        s = j->s, b = j->b, n = j->n;
        break;
      }
      for (; k <= se; ++k) {
        s16 *const p = to + k;
        if (*p) MORE(p);
        else if (r-- == 0) {
          if (v) *p = (s16)v;
          break;
        }
      }
    }
  if (j->eobrun) {
    for (; k <= se; ++k) {
      s16 *const p = to + k;
      if (!(k & 1) && !*(const u32 *)(const void *)p) { /* two zeros */
        ++k;
        continue;
      }
      if (*p) MORE(p);
    }
    --j->eobrun;
  }
#undef MORE
  JSAVE();
}

static int scan(struct Jpeg *j, const u8 *head, int len, int *seen) { /* returns 0 when the file is no good from here on, -1 when stopped */
  struct Comp *c[4];
  const int n = head[0];
  int i, k, x, y, mx, my, ss, se, ah, al, left = j->interval;
  if (n < 1 || n > 4 || len < 4 + 2 * n) return 0;
  for (i = 0; i < n; ++i) {
    for (k = 0; k < j->nc && j->c[k].id != head[1 + i * 2]; ++k) {}
    if (k == j->nc) return 0;
    c[i] = &j->c[k];
    c[i]->td = head[2 + i * 2] >> 4 & 3;
    c[i]->ta = head[2 + i * 2] & 3;
    c[i]->pred = 0;
  }
  ss = head[1 + 2 * n], se = head[2 + 2 * n], ah = head[3 + 2 * n] >> 4, al = head[3 + 2 * n] & 15;
  if (!j->progressive) ss = 0, se = 63, ah = al = 0;
  if (ss > se || se > 63 || al > 13 || (j->progressive && ss && n > 1)) return 0;
  for (i = 0; i < n; ++i)
    if ((!ss && !ah && !j->dc[c[i]->td].ok) || (se && !j->ac[c[i]->ta].ok)) return 0;
  j->b = 0, j->n = j->over = j->eobrun = 0;
  for (i = 0; i < n; ++i) factors(j, c[i]);
  mx = n == 1 ? c[0]->cw : j->c[0].bw / j->c[0].h;
  my = n == 1 ? c[0]->ch : j->c[0].bh / j->c[0].v;
  for (y = 0; y < my; ++y) {
    /* of several passes nobody knows how many there will be */
    if (!(j->progressive ? going("Loading %", (int)(j->s - j->first), 2 * (int)(j->last - j->first)) : going("Loading %", y, my))) return -1;
    for (x = 0; x < mx; ++x) {
      if (j->interval && !left--) { /* look for the next marker to start afresh */
        while (j->s + 1 < j->last && !(j->s[0] == 0xFF && j->s[1] && j->s[1] != 0xFF)) ++j->s;
        if (j->s + 1 >= j->last || (j->s[1] & 0xF8) != 0xD0) return 0;
        j->s += 2;
        j->b = 0, j->n = j->over = j->eobrun = 0;
        left = j->interval - 1;
        for (i = 0; i < n; ++i) c[i]->pred = 0;
      }
      for (i = 0; i < n; ++i) {
        const int ch = n == 1 ? 1 : c[i]->h, cv = n == 1 ? 1 : c[i]->v;
        int a, b;
        for (b = 0; b < cv; ++b)
          for (a = 0; a < ch; ++a) {
            const int bx = x * ch + a, by = y * cv + b;
            if (j->progressive) block_step(j, c[i], c[i]->coef + (by * c[i]->bw + bx) * 64, ss, se, ah, al);
            else block_plain(j, c[i], bx, by);
          }
      }
      if (j->over > 16 && !j->interval) return 0;
      *seen |= 1;
    }
  }
  return 1;
}

static int frame_head(struct Jpeg *j, const u8 *s, int n) {
  int i;
  if (n < 6) return 0;
  j->h = (int)r16(s + 1), j->w = (int)r16(s + 3), j->nc = s[5];
  if (s[0] != 8 || (j->nc != 1 && j->nc != 3 && j->nc != 4) || n < 6 + 3 * j->nc) return 0;
  j->hmax = j->vmax = 1;
  for (i = 0; i < j->nc; ++i) {
    struct Comp *c = &j->c[i];
    c->id = s[6 + i * 3], c->h = s[7 + i * 3] >> 4, c->v = s[7 + i * 3] & 15, c->tq = s[8 + i * 3] & 3;
    if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) return 0;
    if (j->nc == 1) c->h = c->v = 1;
    j->hmax = MAX(j->hmax, c->h), j->vmax = MAX(j->vmax, c->v);
  }
  return j->w > 0 && j->h > 0;
}

static int room_make(struct Jpeg *j) {
  const int mw = (j->w + 8 * j->hmax - 1) / (8 * j->hmax), mh = (j->h + 8 * j->vmax - 1) / (8 * j->vmax);
  int i, k;
  for (i = 0; i < j->nc; ++i) {
    struct Comp *c = &j->c[i];
    u32 blocks;
    c->bw = mw * c->h, c->bh = mh * c->v;
    c->cw = ((j->w * c->h + j->hmax - 1) / j->hmax + 7) / 8, c->ch = ((j->h * c->v + j->vmax - 1) / j->vmax + 7) / 8;
    c->size = j->size < 4 && c->h * 2 == j->hmax && c->v * 2 == j->vmax ? j->size * 2 : j->size; /* in a much smaller picture colour has all its detail */
    c->stride = c->bw * c->size;
    c->down = c->size == 4 ? 9 : 3;
    for (k = 0; k < 64; ++k) {
      const int x = zigzag[k] & 7, y = zigzag[k] >> 3, in = x < c->size && y < c->size;
      c->to[k] = (u8)(in ? y * c->size + x : 64);
      if (in) c->many = k + 1;
    }
    blocks = (u32)c->bw * (u32)c->bh;
    c->out = mem_get(blocks * (u32)(c->size * c->size) + 4);
    if (j->progressive) c->coef = mem_get(blocks * 128);
    if (!c->out || (j->progressive && !c->coef)) return 0;
    fill32((px *)(void *)c->out, (int)(blocks * (u32)(c->size * c->size) / 4), 0x80808080); /* grey, where the file has nothing */
  }
  return 1;
}

static void wide_row(const struct Jpeg *j, const struct Comp *c, int y, int w, int h, u8 *to, u16 *t) { /* a row of a component in the size of the picture */
  const int full = c->size > j->size || (c->h == j->hmax && c->v == j->vmax);
  const int cw = MIN((w * c->h + j->hmax - 1) / j->hmax, c->stride), ch = MIN((h * c->v + j->vmax - 1) / j->vmax, c->bh * j->size);
  const u8 *s = c->out + (full ? y : MIN(y * c->v / j->vmax, ch - 1)) * c->stride;
  int x;
  if (full) {
    copy_mem(to, s, (u32)w);
    return;
  }
  if ((c->h * 2 == j->hmax || c->h == j->hmax) && (c->v * 2 == j->vmax || c->v == j->vmax)) { /* half the size: in between goes what is in between */
    const int cy = y * c->v / j->vmax, other = c->v == j->vmax ? cy : CLAMP(y & 1 ? cy + 1 : cy - 1, 0, ch - 1);
    const u8 *s2 = c->out + other * c->stride;
    for (x = 0; x < cw; ++x) t[x] = (u16)(3 * s[x] + s2[x]);
    if (c->h == j->hmax) {
      for (x = 0; x < w; ++x) to[x] = (u8)((t[x] + 2) >> 2);
      return;
    }
    {
      int before = t[0];
      t[cw] = t[cw - 1];
      for (x = 0; x < cw; ++x) { /* to has room for two more */
        const int v = t[x], three = 3 * v + 8;
        *to++ = (u8)((three + before) >> 4);
        *to++ = (u8)((three + t[x + 1]) >> 4);
        before = v;
      }
    }
    return;
  }
  for (x = 0; x < w; ++x) to[x] = s[MIN(x * c->h / j->hmax, cw - 1)];
}

static const char *jpeg_colours(struct Jpeg *j, struct Image *im, u8 *const *small) { /* small: the components in the size of the picture, or 0 */
  const int w = im->w, h = im->h;
  const int plain = j->nc == 3 ? j->adobe == 0 || (j->adobe < 0 && j->c[0].id == 'R' && j->c[1].id == 'G' && j->c[2].id == 'B') : j->adobe != 2;
  int *tab = mem_get(4 * 256 * sizeof(int));
  u8 *rows = mem_get((u32)w * 4 + 8), *lim = mem_get(768);
  u16 *t = mem_get((u32)(w + 8) * 2);
  int x, y, i;
  im->p = mem_get((u32)w * (u32)h * 4);
  if (!tab || !rows || !lim || !t || !im->p) {
    mem_put(tab), mem_put(rows), mem_put(lim), mem_put(t), mem_put(im->p);
    im->p = 0;
    return no_memory;
  }
  for (x = 0; x < 256; ++x) {
    const int v = x - 128;
    tab[x] = (v * 91881 + 32768) >> 16, tab[256 + x] = (v * 116130 + 32768) >> 16;
    tab[512 + x] = -v * 46802 + 32768, tab[768 + x] = -v * 22554;
  }
  for (x = 0; x < 768; ++x) lim[x] = (u8)CLAMP(x - 256, 0, 255);
  lim += 256;
  for (y = 0; y < h; ++y) {
    px *to = im->p + (u32)y * (u32)w;
    const u8 *a = rows, *b = rows + w, *c = rows + 2 * w, *k = rows + 3 * w;
    if (small) a = small[0] + y * w, b = small[1] + y * w, c = small[2] + y * w, k = small[3] + y * w;
    else for (i = 0; i < j->nc; ++i) wide_row(j, &j->c[i], y, w, h, rows + i * w, t);
    if (j->nc == 1) {
      for (x = 0; x < w; ++x) to[x] = a[x];
      continue;
    }
    if (plain) for (x = 0; x < w; ++x) to[x] = (u32)a[x] << 16 | (u32)b[x] << 8 | c[x];
    else
      for (x = 0; x < w; ++x) {
        const int l = a[x];
        to[x] = (u32)lim[l + tab[c[x]]] << 16 | (u32)lim[l + ((tab[512 + c[x]] + tab[768 + b[x]]) >> 16)] << 8 | lim[l + tab[256 + b[x]]];
      }
    if (j->nc == 4) /* inks; Adobe's programs write them upside down */
      for (x = 0; x < w; ++x) {
        const u32 v = j->adobe >= 0 ? k[x] : 255u - k[x], r = to[x] >> 16, g = to[x] >> 8 & 255, e = to[x] & 255;
        to[x] = j->adobe >= 0 ? r * v / 255 << 16 | g * v / 255 << 8 | e * v / 255 : (255 - r) * v / 255 << 16 | (255 - g) * v / 255 << 8 | (255 - e) * v / 255;
      }
  }
  lim -= 256;
  mem_put(tab), mem_put(rows), mem_put(lim), mem_put(t);
  return 0;
}

static void image_turn(struct Image *im, int how) { /* how: as cameras count */
  const int w = im->w, h = im->h, nw = how > 4 ? h : w, nh = how > 4 ? w : h;
  px *p;
  int x, y;
  if (how < 2 || how > 8) return;
  p = mem_get((u32)w * (u32)h * 4);
  if (!p) return;
  for (y = 0; y < nh; ++y)
    for (x = 0; x < nw; ++x) {
      int fx = how > 4 ? y : x, fy = how > 4 ? x : y;
      if (how == 2 || how == 3 || how == 7 || how == 8) fx = w - 1 - fx;
      if (how == 3 || how == 4 || how == 6 || how == 7) fy = h - 1 - fy;
      p[y * nw + x] = im->p[fy * w + fx];
    }
  mem_put(im->p);
  im->p = p;
  im->w = nw, im->h = nh;
}

/* Goes through the file. With only_head it ends when the size is known. */
static const char *jpeg_parts(struct Jpeg *j, const u8 *d, int n, int only_head, int mw, int mh) {
  const u8 *at = d + 2, *const last = d + n;
  int seen = 0, i, size = 8;
  j->first = d, j->last = last;
  j->adobe = -1;
  while (last - at >= 4) {
    const u8 *s;
    int len, m;
    if (at[0] != 0xFF || at[1] == 0xFF || !at[1] || (at[1] & 0xF8) == 0xD0) { /* on to the next marker */
      ++at;
      continue;
    }
    m = at[1];
    if (m == 0xD9) break;
    len = (int)r16(at + 2) - 2;
    s = at + 4;
    if (len < 0 || last - s < len) break;
    at = s + len;
    if (m == 0xE1 && !j->turn) j->turn = exif_turn(s, len);
    else if (m == 0xEE && len >= 12 && s[0] == 'A' && s[1] == 'd' && s[2] == 'o') j->adobe = s[11];
    else if (m == 0xDD && len >= 2) j->interval = (int)r16(s);
    else if (m == 0xDB)
      while (len > 64) {
        const int wide = s[0] >> 4 != 0, t = s[0] & 3;
        if (len < 1 + 64 * (wide + 1)) break;
        for (i = 0; i < 64; ++i) j->q[t][i] = (u16)(wide ? r16(s + 1 + 2 * i) : s[1 + i]);
        s += 1 + 64 * (wide + 1), len -= 1 + 64 * (wide + 1);
      }
    else if (m == 0xC4)
      while (len >= 17) {
        int count = 0;
        for (i = 0; i < 16; ++i) count += s[1 + i];
        if (count > 256 || len < 17 + count) break;
        if (!jhuff_make(s[0] >> 4 ? &j->ac[s[0] & 3] : &j->dc[s[0] & 3], s + 1, s + 17, count)) return seen ? 0 : file_cut;
        s += 17 + count, len -= 17 + count;
      }
    else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
      if (j->w) return seen ? 0 : file_cut;
      j->progressive = m == 0xC2;
      if (!frame_head(j, s, len)) return "This kind of JPEG is not known.";
      if (!size_fits(j->w, j->h)) return no_file_room;
      if (only_head) return 0;
      if (j->turn > 4) i = mw, mw = mh, mh = i;
      while (size > 1 && j->w * (size / 2) / 8 >= 2 * mw && j->h * (size / 2) / 8 >= 2 * mh) size /= 2; /* twice what is wanted, for the average */
      j->size = size;
      if (!room_make(j)) return no_memory;
    } else if (m >= 0xC3 && m <= 0xCF && m != 0xC8 && m != 0xCC) return "This kind of JPEG is not known.";
    else if (m == 0xDA) {
      if (!j->w) return file_cut;
      if (len < 6) break;
      j->s = at;
      i = scan(j, s, len, &seen);
      if (i < 0) return stopped;
      if (!i) break;
      at = j->s;
    }
  }
  return j->w && (seen || only_head) ? 0 : file_cut;
}

static const char *jpeg_read(const u8 *d, int n, struct Image *im, const struct Room *fit) {
  struct Jpeg *j = mem_get(sizeof(*j));
  u8 *small[4] = {0, 0, 0, 0};
  const char *e;
  int i, x, y, k, tw = 0, th = 0, less = 0;
  if (!j) return no_memory;
  for (i = 0; i < 1024; ++i) j->lim[i] = (u8)(i < 128 ? 128 + i : i < 512 ? 255 : i < 896 ? 0 : i - 896);
  e = jpeg_parts(j, d, n, 0, fit ? fit->w : MAXW * 16, fit ? fit->h : MAXH * 16);
  for (i = 0; !e && j->progressive && i < j->nc; ++i) {
    struct Comp *c = &j->c[i];
    const u32 *const m = j->mul[i];
    factors(j, c);
    for (y = 0; y < c->bh && !e; ++y) {
      if (!going("Loading %", j->nc * c->bh + i * c->bh + y, 2 * j->nc * c->bh)) e = stopped;
      for (x = 0; x < c->bw; ++x) {
        const s16 *s = c->coef + (y * c->bw + x) * 64;
        int flat = 1;
        j->block[0] = (int)((u32)s[0] * m[0]);
        if (s[1]) j->block[c->to[1]] = (int)((u32)s[1] * m[1]), flat = 0;
        for (k = 2; k < c->many; k += 2)
          if (*(const u32 *)(const void *)(s + k)) j->block[c->to[k]] = (int)((u32)s[k] * m[k]), j->block[c->to[k + 1]] = (int)((u32)s[k + 1] * m[k + 1]), flat = 0;
        block_show(j, c, flat, c->out + (y * c->stride + x) * c->size);
      }
    }
    mem_put(c->coef);
    c->coef = 0;
  }
  if (!e && fit) { /* smaller while the colours are still on their own: these may have less detail already */
    const int turned = j->turn > 4 && j->turn < 9;
    if (turned) fitted(j->h, j->w, fit, &th, &tw);
    else fitted(j->w, j->h, fit, &tw, &th);
    for (i = 0, less = 1; i < j->nc; ++i) less &= j->w * j->c[i].h / j->hmax * j->c[i].size >= tw * 8 && j->h * j->c[i].v / j->vmax * j->c[i].size >= th * 8;
    for (i = 0; less && i < j->nc && !e; ++i) {
      const struct Comp *c = &j->c[i];
      small[i] = mem_get((u32)tw * (u32)th);
      if (!small[i] || !plane_resize(c->out, c->stride, (u32)(j->w * c->size) * 32 * (u32)c->h / (u32)j->hmax, (u32)(j->h * c->size) * 32 * (u32)c->v / (u32)j->vmax, small[i], tw, th)) e = no_memory;
    }
  }
  if (!e) {
    im->w = less ? tw : (j->w * j->size + 7) / 8, im->h = less ? th : (j->h * j->size + 7) / 8;
    im->rgb = j->nc > 1;
    if (!im->rgb) { /* greys */
      for (i = 0; i < 256; ++i) im->c.rgb[i] = (u32)i * 0x10101u;
      im->has_colours = 256;
      im->depth = 8;
    }
    e = jpeg_colours(j, im, less ? small : 0);
  }
  if (!e && fit && !less && (tw != im->w || th != im->h)) {
    const u32 area[2] = {(u32)(j->w * j->size) * 32, (u32)(j->h * j->size) * 32};
    e = image_resize(im, tw, th, area);
  }
  if (!e) image_turn(im, j->turn);
  for (i = 0; i < 4; ++i) mem_put(j->c[i].coef), mem_put(j->c[i].out), mem_put(small[i]);
  mem_put(j);
  return e;
}

/* ---- writing ---- */

static const u8 quant_y[64] = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,  14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                               18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,  49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const u8 quant_c[16] = {17, 18, 24, 47, 18, 21, 26, 66, 24, 26, 56, 99, 47, 66, 99, 99}; /* its corner; the rest is 99 */

static void fdct_1(int *s, int step, int shift) {
  const int s0 = s[0], s1 = s[step], s2 = s[2 * step], s3 = s[3 * step], s4 = s[4 * step], s5 = s[5 * step], s6 = s[6 * step], s7 = s[7 * step];
  const u32 a = (u32)(s0 + s7), b = (u32)(s1 + s6), c = (u32)(s2 + s5), d = (u32)(s3 + s4);
  const u32 h = (u32)(s0 - s7), g = (u32)(s1 - s6), f = (u32)(s2 - s5), e = (u32)(s3 - s4);
  const u32 z = (b - c + a - d) * K(0.541196100), z5 = (e + g + f + h) * K(1.175875602);
  const u32 z1 = (e + h) * K(-0.899976223), z2 = (f + g) * K(-2.562915447), z3 = (e + g) * K(-1.961570560) + z5, z4 = (f + h) * K(-0.390180644) + z5;
  s[0] = (int)DOWN((a + b + c + d) << 12, shift), s[4 * step] = (int)DOWN((a + d - b - c) << 12, shift);
  s[2 * step] = (int)DOWN(z + (a - d) * K(0.765366865), shift), s[6 * step] = (int)DOWN(z - (b - c) * K(1.847759065), shift);
  s[7 * step] = (int)DOWN(e * K(0.298631336) + z1 + z3, shift), s[5 * step] = (int)DOWN(f * K(2.053119869) + z2 + z4, shift);
  s[3 * step] = (int)DOWN(g * K(3.072711026) + z2 + z3, shift), s[step] = (int)DOWN(h * K(1.501321110) + z1 + z4, shift);
}

struct Jout { /* the highest bit first */
  struct Out *o;
  u32 b;
  int n;
};
static void jbits(struct Jout *j, u32 v, int n) { /* at most 16 */
  j->b |= v << (32 - n - j->n);
  j->n += n;
  while (j->n >= 8) {
    w8(j->o, j->b >> 24);
    if (j->b >> 24 == 255) w8(j->o, 0);
    j->b <<= 8;
    j->n -= 8;
  }
}

struct Coder { u32 count[257]; u8 len[257]; u16 code[257]; };
static int size_of(int v) {
  int n = 0;
  for (v = ABS(v); v; v >>= 1) ++n;
  return n;
}
/* Without j only counts what would be written. */
static void block_write(struct Jout *j, struct Coder *dc, struct Coder *ac, const s16 *b, int *pred) {
  const int diff = b[0] - *pred, n = size_of(diff);
  int k, run = 0;
  *pred = b[0];
#define PUT(t, s) (j ? jbits(j, (t)->code[s], (t)->len[s]) : (void)++(t)->count[s])
#define PUTV(v, n) do { if (j && (n)) jbits(j, (u32)((v) < 0 ? (v) + (1 << (n)) - 1 : (v)), n); } while (0)
  PUT(dc, n);
  PUTV(diff, n);
  for (k = 1; k < 64; ++k) {
    const int v = b[k];
    int s;
    if (!v) {
      ++run;
      continue;
    }
    for (; run > 15; run -= 16) PUT(ac, 0xF0);
    s = size_of(v);
    PUT(ac, run << 4 | s);
    PUTV(v, s);
    run = 0;
  }
  if (run) PUT(ac, 0);
#undef PUT
#undef PUTV
}

static void table_out(struct Out *o, struct Coder *c, int id) {
  int i, k, n = 0;
  for (i = 0; i < 256; ++i) c->count[i] *= 2, n += c->count[i] != 0;
  c->count[256] = 1; /* takes the code of ones only, which is not allowed */
  code_lengths(c->count, 257, 16, c->len);
  codes_of(c->len, 257, c->code);
  w16(o, 0xFFC4);
  w16(o, (u32)(19 + n));
  w8(o, (u32)id);
  for (i = 1; i <= 16; ++i) {
    int per = 0;
    for (k = 0; k < 256; ++k) per += c->len[k] == i;
    w8(o, (u32)per);
  }
  for (i = 1; i <= 16; ++i)
    for (k = 0; k < 256; ++k)
      if (c->len[k] == i) w8(o, (u32)k);
}

static const char *jpeg_make(struct Out *o, const px *p, int w, int h, int rgb, int quality) {
  const int sub = quality < 90 ? 2 : 1; /* colour in half the detail for small files */
  const int mw = (w + 8 * sub - 1) / (8 * sub), mh = (h + 8 * sub - 1) / (8 * sub), per = sub * sub + 2, scale = quality < 50 ? 5000 / quality : 200 - 2 * quality;
  u8 q[2][64];
  u32 inverse[2][64];
  struct Coder *t = mem_get(4 * sizeof(*t));
  s16 *all = mem_get((u32)mw * (u32)mh * (u32)per * 128), *to = all;
  int *b = mem_get(6 * 64 * sizeof(int));
  struct Jout j = {o, 0, 0};
  int i, k, x, y, pass, mx, my;
  const char *e = 0;
  if (!t || !all || !b) {
    mem_put(t), mem_put(all), mem_put(b);
    return no_memory;
  }
  for (i = 0; i < 2; ++i)
    for (k = 0; k < 64; ++k) {
      const int v = i ? k >> 3 < 4 && (k & 7) < 4 ? quant_c[(k >> 3) * 4 + (k & 7)] : 99 : quant_y[k];
      q[i][k] = (u8)CLAMP((v * scale + 50) / 100, 1, 255);
      inverse[i][k] = (65536u / 8 + q[i][k] / 2) / q[i][k];
    }
  for (my = 0; my < mh && !e; ++my) {
    if (!going("Saving %", my, mh * 4 / 3)) e = stopped;
    for (mx = 0; mx < mw; ++mx) {
      for (i = sub * sub * 64; i < per * 64; ++i) b[i] = 0;
      for (y = 0; y < 8 * sub; ++y) {
        const px *s = p + (u32)MIN(my * 8 * sub + y, h - 1) * (u32)w;
        for (x = 0; x < 8 * sub; ++x) {
          px c = s[MIN(mx * 8 * sub + x, w - 1)];
          int r, g, l, at = (y / sub) * 8 + x / sub;
          if (c >> 24) { /* there is no clear: white paper below */
            const px v = rgb ? c : C.rgb[c & 255];
            c = c >> 24 == 255 ? 0xFFFFFF : mix(v & RGB_MASK, 0xFFFFFF, (int)(c >> 24) * 256 / 255);
          } else if (!rgb) c = C.rgb[c & 255];
          r = c >> 16 & 255, g = c >> 8 & 255, l = c & 255;
          b[((y >> 3) * sub + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)] = ((r * 19595 + g * 38470 + l * 7471 + 32768) >> 16) - 128;
          b[sub * sub * 64 + at] += -r * 11059 - g * 21709 + l * 32768;
          b[sub * sub * 64 + 64 + at] += r * 32768 - g * 27439 - l * 5329;
        }
      }
      for (i = sub * sub * 64; i < per * 64; ++i) b[i] = MIN((b[i] + (sub == 2 ? 131072 : 32768)) >> (sub == 2 ? 18 : 16), 127);
      for (i = 0; i < per; ++i, to += 64) {
        int *const s = b + i * 64;
        const int c = i >= sub * sub;
        for (k = 0; k < 8; ++k) fdct_1(s + k * 8, 1, 10);
        for (k = 0; k < 8; ++k) fdct_1(s + k, 8, 14);
        for (k = 0; k < 64; ++k) {
          const int v = s[zigzag[k]];
          const u32 a = ((u32)ABS(v) * inverse[c][zigzag[k]] + 32768) >> 16;
          to[k] = (s16)(v < 0 ? -(int)a : (int)a);
        }
      }
    }
  }
  /* twice through the numbers: first to count them for the best codes */
  for (pass = 0; pass < 2 && !e; ++pass) {
    int pred[3] = {0, 0, 0};
    if (pass) {
      static const u8 start[20] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
      for (i = 0; i < 20; ++i) w8(o, start[i]);
      for (i = 0; i < 2; ++i) {
        w16(o, 0xFFDB);
        w16(o, 67);
        w8(o, (u32)i);
        for (k = 0; k < 64; ++k) w8(o, q[i][zigzag[k]]);
      }
      w16(o, 0xFFC0);
      w16(o, 17);
      w8(o, 8);
      w16(o, (u32)h);
      w16(o, (u32)w);
      w8(o, 3);
      for (i = 0; i < 3; ++i) w8(o, (u32)i + 1), w8(o, i ? 0x11 : (u32)(sub * 17)), w8(o, i > 0);
      for (i = 0; i < 4; ++i) table_out(o, &t[i], (i & 1) << 4 | i >> 1);
      w16(o, 0xFFDA);
      w16(o, 12);
      w8(o, 3);
      for (i = 0; i < 3; ++i) w8(o, (u32)i + 1), w8(o, i ? 0x11 : 0);
      w8(o, 0), w8(o, 63), w8(o, 0);
    }
    for (my = 0, to = all; my < mh && !e; ++my) {
      if (!going("Saving %", mh + (my + pass * mh) / 6, mh * 4 / 3)) e = stopped;
      for (mx = 0; mx < mw; ++mx)
        for (i = 0; i < per; ++i, to += 64) {
          const int c = MAX(i - sub * sub + 1, 0);
          block_write(pass ? &j : 0, &t[c ? 2 : 0], &t[c ? 3 : 1], to, &pred[c]);
        }
    }
  }
  if (j.n) jbits(&j, 0xFF >> j.n, 8 - j.n);
  w16(o, 0xFFD9);
  mem_put(t), mem_put(all), mem_put(b);
  return e;
}

/* ---- for the program ---- */

int picture_size(const u8 *d, int n, int *w, int *h) { /* of a PNG or JPEG file; 0: it is neither */
  if (is_png(d, n)) *w = (int)(r32(d + 16) & 0x7FFFFFFF), *h = (int)(r32(d + 20) & 0x7FFFFFFF);
  else if (is_jpeg(d, n)) {
    struct Jpeg *j = mem_get(sizeof(*j));
    const int ok = j && !jpeg_parts(j, d, n, 1, 0, 0);
    if (ok) *w = j->turn > 4 && j->turn < 9 ? j->h : j->w, *h = j->turn > 4 && j->turn < 9 ? j->w : j->h;
    mem_put(j);
    return ok;
  } else return 0;
  return 1;
}

int size_fits(int w, int h) { return w > 0 && h > 0 && w <= 65535 && h <= 65535 && (u32)w <= 0x6000000u / (u32)h; }

const char *picture_read(const u8 *d, int n, struct Image *im, const struct Room *fit) {
  static const struct Room largest = {MAXW, MAXH, 1, 1};
  const char *e;
  const int png = is_png(d, n);
  im->ground = 0;
  if (!png && !is_jpeg(d, n)) {
    if (n >= 12 && r32(d) == ID('F', 'O', 'R', 'M')) return ilbm_read(d, n, im);
    im->p = 0;
    return "This is not a picture in the format\nIFF, PNG or JPEG.";
  }
  im->p = 0;
  im->c = C;
  im->has_colours = im->has_ranges = im->masked = im->trans = 0;
  im->ground = 0xFFFFFF;
  im->depth = 24;
  {
    int w, h;
    if (!picture_size(d, n, &w, &h)) w = h = 1; /* the reader says what is wrong */
    if (!fit && (w > MAXW || h > MAXH)) fit = &largest;
  }
  e = png ? png_read(d, n, im) : jpeg_read(d, n, im, fit);
  im->kind = im->rgb ? K_RGB24 : K_PLANAR;
  if (im->rgb) im->depth = 24;
  if (png && !e && fit) {
    const u32 area[2] = {(u32)im->w << 8, (u32)im->h << 8};
    int w, h;
    fitted(im->w, im->h, fit, &w, &h);
    if (w != im->w || h != im->h) e = image_resize(im, w, h, area);
  }
  if (e) mem_put(im->p), im->p = 0;
  return e;
}

const char *picture_load(const char *name, struct Image *im) {
  int n;
  const char *e;
  u8 *d = file_read(name, &n);
  im->p = 0;
  if (!d) return "The file cannot be read.";
  e = picture_read(d, n, im, 0);
  mem_put(d);
  return e;
}

int name_kind(const char *name) { /* what the end of a name stands for */
  int n = str_len(name);
  if (n >= 4 && str_same(name + n - 4, ".png")) return FILE_PNG;
  if ((n >= 4 && str_same(name + n - 4, ".jpg")) || (n >= 5 && str_same(name + n - 5, ".jpeg"))) return FILE_JPEG;
  if (n >= 4 && str_same(name + n - 4, ".pdf")) return FILE_PDF;
  if (n >= 8 && str_same(name + n - 8, ".nyxanim")) return FILE_NYXANIM;
  if (n >= 5 && str_same(name + n - 5, ".anim")) return FILE_ANIM;
  return FILE_IFF;
}

/* Puts another ending on the name of a picture, which has room for 108 characters. IFF files need none, so there only a wrong one goes away. */
static void other_ending(char *name, const char *ending) { /* in place of the one it has */
  int i, dot = -1, at = 0;
  for (i = 0; name[i]; ++i)
    if (name[i] == '/' || name[i] == ':') at = i + 1, dot = -1;
    else if (name[i] == '.' && i > at) dot = i;
  if (i == at) return;
  if (dot < 0 || i - dot > 8) dot = i;
  str_add(name + MIN(dot, at + 98), ending);
}
void name_ending(char *name, const char *ending) {
  static const char *const known[] = {".iff", ".ilbm", ".lbm", ".ham", ".ham8", ".png", ".jpg", ".jpeg", ".pdf", ".nyxanim", ".anim"};
  const int n = str_len(name), iff = name_kind(ending) == FILE_IFF;
  int i, cut = n;
  for (i = 0; i < COUNT(known) && !str_same(known[i], ending); ++i) {}
  if (i == COUNT(known)) {
    other_ending(name, ending);
    return;
  }
  if (!n || (name_kind(name) == name_kind(ending))) return;
  for (i = 0; i < COUNT(known); ++i) {
    const int k = str_len(known[i]);
    if (n > k && str_same(name + n - k, known[i])) cut = n - k;
  }
  if (cut == n && iff) return;
  str_add(name + MIN(cut, 102), ending);
}

const char *picture_save(const char *name, const px *p, int w, int h, int rgb, int kind, int quality, int brush) {
  struct Out o = {0, 0, 0, 0};
  const char *e = kind == FILE_PNG ? png_make(&o, p, w, h, rgb, brush) : jpeg_make(&o, p, w, h, rgb, CLAMP(quality, 1, 100));
  if (e) {
    mem_put(o.p);
    return e == stopped ? "Stopped. Nothing has been saved." : e;
  }
  return out_file(&o, name);
}

/* ---- PDF ---- */

static void put_text(struct Out *o, const char *s) {
  while (*s) w8(o, (u8)*s++);
}
static void put_num(struct Out *o, u32 v, int digits) { /* with zeros in front, if it is shorter */
  char b[12];
  int n = 0;
  do b[n++] = (char)('0' + v % 10), v /= 10;
  while (v || n < digits);
  while (n) w8(o, (u8)b[--n]);
}
static void put_cent(struct Out *o, u32 v) { /* hundredths */
  put_num(o, v / 100, 1);
  w8(o, '.');
  put_num(o, v % 100, 2);
}

/* The pictures keep every pixel: the packed data of a PNG file is just what PDF calls FlateDecode with a predictor. */
const char *pdf_save(const char *name, int from, int to, int paper) {
  struct Out o = {0, 0, 0, 0};
  const int n = to - from + 1;
  u32 *at = mem_get((u32)(n * 3 + 3) * 4), keep[256];
  const char *e = at ? 0 : no_memory;
  u32 w, h, pw, ph, iw, ih, big, xref;
  int i, k;
  copy_mem(keep, C.rgb, 1024);
  /* in hundredths of a point (1/72 inch) */
  w = (u32)P.w * (u32)MAX(D.ax, 1), h = (u32)P.h * (u32)MAX(D.ay, 1);
  if (paper == PAPER_PICTURE) { /* 72 pixels for an inch */
    const u32 one = (u32)MIN(MAX(D.ax, 1), MAX(D.ay, 1));
    pw = iw = (u32)((u64)w * 100 / one), ph = ih = (u32)((u64)h * 100 / one);
    big = MAX(pw, ph);
    if (big > 1440000) pw = iw = (u32)((u64)iw * 1440000 / big), ph = ih = (u32)((u64)ih * 1440000 / big);
  } else {
    const int wide = w > h;
    pw = paper == PAPER_A4 ? 59528 : 61200, ph = paper == PAPER_A4 ? 84189 : 79200;
    if (wide) i = (int)pw, pw = ph, ph = (u32)i;
    iw = pw - 7200, ih = (u32)((u64)iw * h / w); /* half an inch stays free */
    if (ih > ph - 7200) ih = ph - 7200, iw = (u32)((u64)ih * w / h);
  }
  put_text(&o, "%PDF-1.4\n%");
  w32(&o, 0xE2E3CFD3);
  w8(&o, '\n');
#define OBJECT(i) (at[(i)-1] = o.n, put_num(&o, (u32)(i), 1), put_text(&o, " 0 obj\n"))
  if (!e) {
    OBJECT(1);
    put_text(&o, "<</Type/Catalog/Pages 2 0 R>>\nendobj\n");
    OBJECT(2);
    put_text(&o, "<</Type/Pages/Count ");
    put_num(&o, (u32)n, 1);
    put_text(&o, "/Kids[");
    for (i = 0; i < n; ++i) put_num(&o, (u32)(3 + i * 3), 1), put_text(&o, " 0 R ");
    put_text(&o, "]>>\nendobj\n");
  }
  for (i = 0; i < n && !e; ++i) {
    struct Out png = {0, 0, 0, 0}, c = {0, 0, 0, 0};
    const px *p = n > 1 || from != frame ? frame_peek(from + i) : P.base;
    const u8 *d;
    u32 idat = 0, got = 0, plte = 0, colours = 0, x, l;
    if (frames[from + i].pal) copy_mem(C.rgb, frames[from + i].pal, 1024);
    e = png_make(&png, p, P.w, P.h, P.rgb, 0);
    if (!e && png.bad) e = no_memory;
    if (e) {
      mem_put(png.p);
      break;
    }
    d = png.p;
    for (x = 8; x + 12 <= png.n; x += l + 12) {
      l = r32(d + x);
      if (r32(d + x + 4) == ID('P', 'L', 'T', 'E')) plte = x + 8, colours = l / 3;
      if (r32(d + x + 4) == ID('I', 'D', 'A', 'T')) got += l, idat = idat ? idat : x;
    }
    OBJECT(3 + i * 3);
    put_text(&o, "<</Type/Page/Parent 2 0 R/MediaBox[0 0 ");
    put_cent(&o, pw);
    w8(&o, ' ');
    put_cent(&o, ph);
    put_text(&o, "]/Resources<</XObject<</P ");
    put_num(&o, (u32)(5 + i * 3), 1);
    put_text(&o, " 0 R>>>>/Contents ");
    put_num(&o, (u32)(4 + i * 3), 1);
    put_text(&o, " 0 R>>\nendobj\n");
    put_text(&c, "q ");
    put_cent(&c, iw);
    put_text(&c, " 0 0 ");
    put_cent(&c, ih);
    w8(&c, ' ');
    put_cent(&c, (pw - iw) / 2);
    w8(&c, ' ');
    put_cent(&c, (ph - ih) / 2);
    put_text(&c, " cm /P Do Q");
    OBJECT(4 + i * 3);
    put_text(&o, "<</Length ");
    put_num(&o, c.n, 1);
    put_text(&o, ">>\nstream\n");
    if (c.bad) o.bad = 1;
    for (x = 0; x < c.n && !c.bad; ++x) w8(&o, c.p[x]);
    mem_put(c.p);
    put_text(&o, "\nendstream\nendobj\n");
    OBJECT(5 + i * 3);
    put_text(&o, "<</Type/XObject/Subtype/Image/Width ");
    put_num(&o, (u32)P.w, 1);
    put_text(&o, "/Height ");
    put_num(&o, (u32)P.h, 1);
    put_text(&o, "/BitsPerComponent ");
    put_num(&o, d[24], 1);
    put_text(&o, "/ColorSpace");
    if (plte) {
      put_text(&o, "[/Indexed/DeviceRGB ");
      put_num(&o, colours - 1, 1);
      put_text(&o, "<");
      for (x = 0; x < colours * 3; ++x) {
        static const char hex[] = "0123456789ABCDEF";
        w8(&o, (u8)hex[d[plte + x] >> 4]), w8(&o, (u8)hex[d[plte + x] & 15]);
      }
      put_text(&o, ">]");
    } else put_text(&o, "/DeviceRGB");
    put_text(&o, "/Filter/FlateDecode/DecodeParms<</Predictor 15/Colors ");
    put_num(&o, plte ? 1 : 3, 1);
    put_text(&o, "/BitsPerComponent ");
    put_num(&o, d[24], 1);
    put_text(&o, "/Columns ");
    put_num(&o, (u32)P.w, 1);
    put_text(&o, ">>/Length ");
    put_num(&o, got, 1);
    put_text(&o, ">>\nstream\n");
    if (grow(&o, got + 16))
      for (x = idat; x + 12 <= png.n; x += l + 12) {
        l = r32(d + x);
        if (r32(d + x + 4) != ID('I', 'D', 'A', 'T')) continue;
        copy_mem(o.p + o.n, d + x + 8, l);
        o.n += l;
      }
    put_text(&o, "\nendstream\nendobj\n");
    mem_put(png.p);
    if (o.bad) e = no_memory;
  }
  copy_mem(C.rgb, keep, 1024);
  if (!e) {
    k = n * 3 + 3; /* with number 0 */
    xref = o.n;
    put_text(&o, "xref\n0 ");
    put_num(&o, (u32)k, 1);
    put_text(&o, "\n0000000000 65535 f \n");
    for (i = 1; i < k; ++i) put_num(&o, at[i - 1], 10), put_text(&o, " 00000 n \n");
    put_text(&o, "trailer\n<</Size ");
    put_num(&o, (u32)k, 1);
    put_text(&o, "/Root 1 0 R>>\nstartxref\n");
    put_num(&o, xref, 1);
    put_text(&o, "\n%%EOF\n");
  }
  mem_put(at);
  if (!e) return out_file(&o, name);
  mem_put(o.p);
  return e;
}
