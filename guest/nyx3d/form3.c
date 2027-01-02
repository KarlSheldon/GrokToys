/* The model files of other programs: STL, PLY, DXF, VRML, glTF, LightWave, Imagine, Videoscape, and 3D Studio out.
 * (OBJ, 3D Studio in and DXF out are in disk.c, the objects of Real 3D in real3.c.)
 *
 * Coming in, every point is put where it belongs in the world, and faces with the same colour become one
 * object. Going out, everything goes as triangles, the way it is at the current time.
 * Where z goes up in the other program, x y z becomes x z -y.
 * Nothing in a file is trusted: numbers are checked before they count or point to something.
 */
#include "form3.h"

const char not_mine[] = "This is no scene or model that Nyx3D knows.";
static const char damaged[] = "The file is damaged.";
#define ID(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
#define GREY 0xC0C0C0u

/* ---- growing ---- */

int more(void **at, int *room, int want, u32 size) {
  void *p;
  int n = *room ? *room : 256;
  if (want <= *room) return 1;
  if (want > 0x10000000) return 0;
  while (n < want) n *= 2;
  p = mem_get((u32)n * size);
  if (!p) return 0;
  copy_mem(p, *at, (u32)*room * size);
  mem_put(*at);
  *at = p, *room = n;
  return 1;
}
static u32 hash_of(struct V p) {
  u32 a[3];
  copy_mem(a, &p, 12);
  a[0] = (a[0] * 0x9E3779B1u) ^ (a[1] * 0x85EBCA77u) ^ (a[2] * 0xC2B2AE3Du);
  return a[0] ^ a[0] >> 15;
}
int grow_point(struct Grow *g, struct V p) {
  float *f = &p.x;
  int i;
  for (i = 0; i < 3; ++i)
    if (!(f[i] > -1e9f && f[i] < 1e9f) || f[i] == 0) f[i] = 0; /* no -0, and what is not a number */
  if (g->weld) {
    u32 k;
    if (g->np * 2 >= g->nhash) { /* a bigger table */
      const int n = g->nhash ? g->nhash * 2 : 1024;
      int *h = mem_get((u32)n * 4);
      if (!h) return -1;
      for (i = 0; i < g->np; ++i) {
        for (k = hash_of(g->p[i]) & (u32)(n - 1); h[k]; k = (k + 1) & (u32)(n - 1)) {}
        h[k] = i + 1;
      }
      mem_put(g->hash);
      g->hash = h, g->nhash = n;
    }
    for (k = hash_of(p) & (u32)(g->nhash - 1); g->hash[k]; k = (k + 1) & (u32)(g->nhash - 1)) {
      const struct V q = g->p[g->hash[k] - 1];
      if (q.x == p.x && q.y == p.y && q.z == p.z) return g->hash[k] - 1;
    }
    if (!more((void **)&g->p, &g->rp, g->np + 1, sizeof(p))) return -1;
    g->hash[k] = g->np + 1;
  } else if (!more((void **)&g->p, &g->rp, g->np + 1, sizeof(p))) return -1;
  g->p[g->np] = p;
  return g->np++;
}
static int add_tri(struct Grow *g, int a, int b, int c, u32 rgb) {
  int *t;
  if (a == b || b == c || a == c) return 1;
  if (!more((void **)&g->t, &g->rt, g->nt + 1, 12) || !more((void **)&g->c, &g->rc, g->nt + 1, 4)) return 0;
  t = g->t + g->nt * 3;
  t[0] = a, t[1] = b, t[2] = c;
  g->c[g->nt++] = rgb & RGB_MASK;
  return 1;
}
#define MAXCORNERS 1024
int grow_face(struct Grow *g, const int *v, int n, u32 rgb) {
  static float q[MAXCORNERS][2];
  static int next[MAXCORNERS];
  struct V s = v3(0, 0, 0);
  int i, a, left, misses;
  float area = 0;
  for (i = 0; i < n; ++i)
    if (v[i] < 0 || v[i] >= g->np) return 1;
  if (n < 3) return 1;
  if (n == 3) return add_tri(g, v[0], v[1], v[2], rgb);
  if (n > MAXCORNERS) {
    for (i = 1; i + 1 < n; ++i)
      if (!add_tri(g, v[0], v[i], v[i + 1], rgb)) return 0;
    return 1;
  }
  for (i = 0; i < n; ++i) { /* its normal, and it from there */
    const struct V p = vsub(g->p[v[i]], g->p[v[0]]), r = vsub(g->p[v[(i + 1) % n]], g->p[v[0]]);
    s = vadd(s, vcross(p, r));
  }
  for (i = 0; i < n; ++i) {
    const struct V p = g->p[v[i]];
    if (fabs1(s.x) >= fabs1(s.y) && fabs1(s.x) >= fabs1(s.z)) q[i][0] = p.y, q[i][1] = p.z;
    else if (fabs1(s.y) >= fabs1(s.z)) q[i][0] = p.z, q[i][1] = p.x;
    else q[i][0] = p.x, q[i][1] = p.y;
    next[i] = (i + 1) % n;
  }
  for (i = 0; i < n; ++i) area += (q[i][0] - q[0][0]) * (q[(i + 1) % n][1] - q[0][1]) - (q[(i + 1) % n][0] - q[0][0]) * (q[i][1] - q[0][1]);
#define SIDE(i, j, k) ((q[j][0] - q[i][0]) * (q[k][1] - q[i][1]) - (q[j][1] - q[i][1]) * (q[k][0] - q[i][0]))
  for (a = 0, left = n, misses = 0; left > 3;) { /* an ear: a corner that turns the right way with nothing inside */
    const int b = next[a], c = next[b];
    const float t = SIDE(a, b, c) * area;
    int ear = t >= 0, k;
    for (k = next[c]; k != a && ear && t > 0; k = next[k])
      if (SIDE(a, b, k) * area >= 0 && SIDE(b, c, k) * area >= 0 && SIDE(c, a, k) * area >= 0 && v[k] != v[a] && v[k] != v[b] && v[k] != v[c]) ear = 0;
    if (ear || misses > left) {
      if (!add_tri(g, v[a], v[b], v[c], rgb)) return 0;
      next[a] = c, --left, misses = 0;
    } else ++misses, a = b;
  }
  return add_tri(g, v[a], v[next[a]], v[next[next[a]]], rgb);
}
int grow_end(struct Obj *level, struct Grow *g, const char *name, const struct M *m) {
  u32 seen[65];
  int i, j, n = 0, k;
  if (!g->nt) return 1;
  for (i = 0; i < g->nt && n <= 64; ++i) {
    for (j = 0; j < n && seen[j] != g->c[i]; ++j) {}
    if (j == n) seen[n++] = g->c[i];
  }
  if (n > 64) { /* painted point by point: that would be too many objects. One, with the colour between them */
    u64 s[3] = {0, 0, 0};
    for (i = 0; i < g->nt; ++i)
      for (j = 0; j < 3; ++j) s[j] += g->c[i] >> (16 - 8 * j) & 255;
    n = 1, seen[0] = (u32)(s[0] / (u32)g->nt) << 16 | (u32)(s[1] / (u32)g->nt) << 8 | (u32)(s[2] / (u32)g->nt);
    for (i = 0; i < g->nt; ++i) g->c[i] = seen[0];
  }
  if (!more((void **)&g->to, &g->rto, g->np, 4)) return 0;
  for (k = 0; k < n; ++k) {
    struct Obj *o = obj_new(T_TRIS, name && *name ? name : 0);
    int np = 0, nt = 0, ok;
    if (!o) return 0;
    for (i = 0; i < g->nt; ++i) {
      if (g->c[i] != seen[k]) continue;
      ++nt;
      for (j = 0; j < 3; ++j)
        if (!g->to[g->t[i * 3 + j]]) g->to[g->t[i * 3 + j]] = ++np;
    }
    ok = obj_points(o, np, 1) && (o->tri = mem_get((u32)nt * 12)) != 0;
    for (i = 0; i < g->nt && ok; ++i) {
      if (g->c[i] != seen[k]) continue;
      for (j = 0; j < 3; ++j) {
        const int from = g->t[i * 3 + j], to = g->to[from] - 1;
        o->tri[o->ntri * 3 + j] = to;
        o->p[to] = m ? point(m, g->p[from]) : g->p[from];
      }
      ++o->ntri;
    }
    for (i = 0; i < g->nt; ++i)
      if (g->c[i] == seen[k])
        for (j = 0; j < 3; ++j) g->to[g->t[i * 3 + j]] = 0;
    if (!ok) return obj_free(o), 0;
    o->rgb = seen[k];
    o->flags = F_SMOOTH;
    obj_add(level, o);
  }
  g->nt = 0;
  return 1;
}
void grow_free(struct Grow *g) {
  static const struct Grow none;
  mem_put(g->p), mem_put(g->t), mem_put(g->c), mem_put(g->to), mem_put(g->hash);
  *g = none;
}

void name_of(char *to, const char *path) {
  int i, at = 0;
  for (i = 0; path[i]; ++i)
    if (path[i] == '/' || path[i] == ':') at = i + 1;
  for (i = 0; i < 23 && path[at + i] && path[at + i] != '.'; ++i) to[i] = path[at + i];
  to[i] = 0;
}
void beside(char *to, const char *path, const char *file) {
  int i, at = 0;
  for (i = 0; path[i] && i < PATH - 1; ++i)
    if (to[i] = path[i], path[i] == '/' || path[i] == ':') at = i + 1;
  for (i = 0; file[i] && at + i < PATH - 1; ++i) to[at + i] = file[i];
  to[at + i] = 0;
}

/* ---- numbers in files ---- */

static u32 l16(const u8 *p) { return (u32)(p[0] | p[1] << 8); }
static u32 l32(const u8 *p) { return l16(p) | l16(p + 2) << 16; }
static float as_float(u32 v) {
  float f;
  copy_mem(&f, &v, 4);
  return f > -1e9f && f < 1e9f ? f : 0;
}
static float bf(const u8 *p) { return as_float(r32(p)); }
static float lf(const u8 *p) { return as_float(l32(p)); }
static float double_of(u32 hi, u32 lo) { /* without a double: the 68060 does the rest in software */
  const int e = (int)(hi >> 20 & 2047) - 1023;
  if (e < -60) return 0;
  if (e > 30) return hi >> 31 ? -1e9f : 1e9f;
  return as_float((hi & 0x80000000u) | (u32)(e + 127) << 23 | (hi & 0xFFFFF) << 3 | lo >> 29);
}
static u32 colour_of(float r, float g, float b) { return (u32)(clampf(r, 0, 1) * 255 + 0.5f) << 16 | (u32)(clampf(g, 0, 1) * 255 + 0.5f) << 8 | (u32)(clampf(b, 0, 1) * 255 + 0.5f); }

struct Txt { const char *s, *end; char w[64]; }; /* w: the word that was read */
static int line_next(struct Txt *t) { /* the next word of this line; 0: there is none */
  int n = 0;
  while (t->s < t->end && (*t->s == ' ' || *t->s == '\t' || *t->s == ',' || *t->s == '\r')) ++t->s;
  while (t->s < t->end && *t->s != ' ' && *t->s != '\t' && *t->s != '\n' && *t->s != '\r' && *t->s != ',') {
    if (n < 63) t->w[n++] = *t->s;
    ++t->s;
  }
  t->w[n] = 0;
  return n;
}
static void line_end(struct Txt *t) {
  while (t->s < t->end && *t->s != '\n' && *t->s != '\r') ++t->s;
  while (t->s < t->end && (*t->s == '\n' || *t->s == '\r')) ++t->s;
}
static int word(struct Txt *t) { /* the next one wherever it is */
  while (!line_next(t)) {
    if (t->s >= t->end) return 0;
    line_end(t);
  }
  return 1;
}
static struct V three(struct Txt *t) {
  struct V p;
  float *f = &p.x;
  int i;
  for (i = 0; i < 3; ++i) word(t), f[i] = str_float_val(t->w);
  return p;
}
static struct V z_up(struct V p) { return v3(p.x, p.z, -p.y); }

/* ---- STL ---- */

static const char *stl_read(const u8 *d, int n, struct Obj *level, const char *name) {
  struct Grow g = {0};
  const char *e = 0;
  int i, j, c[3];
  g.weld = 1;
  if (n >= 84 && l32(d + 80) == (u32)(n - 84) / 50 && (n - 84) % 50 < 4) {
    const int nt = (n - 84) / 50;
    for (i = 0; i < nt && !e; ++i) {
      const u8 *p = d + 84 + i * 50;
      const u32 k = l16(p + 48);
      for (j = 0; j < 3; ++j) c[j] = grow_point(&g, z_up(v3(lf(p + 12 + j * 12), lf(p + 16 + j * 12), lf(p + 20 + j * 12))));
      if (c[0] < 0 || c[1] < 0 || c[2] < 0 || !add_tri(&g, c[0], c[1], c[2], k & 0x8000 ? (k >> 10 & 31) * 255 / 31 << 16 | (k >> 5 & 31) * 255 / 31 << 8 | (k & 31) * 255 / 31 : GREY)) e = no_memory;
    }
  } else {
    struct Txt t;
    t.s = (const char *)d, t.end = t.s + n;
    for (j = 0; word(&t) && !e;) {
      if (str_same(t.w, "loop")) j = 0;
      if (!str_same(t.w, "vertex")) continue;
      c[j % 3] = grow_point(&g, z_up(three(&t)));
      if (c[j % 3] < 0 || (++j == 3 && !add_tri(&g, c[0], c[1], c[2], GREY))) e = no_memory;
      if (j == 3) j = 0;
    }
  }
  if (!e && !grow_end(level, &g, name, 0)) e = no_memory;
  grow_free(&g);
  return e;
}

/* ---- PLY ---- */

enum { PT_I8, PT_U8, PT_I16, PT_U16, PT_I32, PT_U32, PT_F32, PT_F64 };
static int ply_type(const char *w) {
  static const char *const n[] = {"char", "uchar", "short", "ushort", "int", "uint", "float", "double", "int8", "uint8", "int16", "uint16", "int32", "uint32", "float32", "float64"};
  int i;
  for (i = 0; i < COUNT(n); ++i)
    if (str_same(w, n[i])) return i & 7;
  return -1;
}
struct Ply { struct Txt t; int kind, bad; }; /* kind: 0 text, 1 high byte first, 2 low byte first */
static float ply_get(struct Ply *f, int type) {
  static const u8 size[8] = {1, 1, 2, 2, 4, 4, 4, 8};
  const u8 *p = (const u8 *)f->t.s;
  u32 v;
  if (!f->kind) {
    if (!word(&f->t)) f->bad = 1;
    return str_float_val(f->t.w);
  }
  if (f->t.end - f->t.s < size[type]) return f->bad = 1, 0.0f;
  f->t.s += size[type];
  switch (type) {
    case PT_I8: return (float)(signed char)p[0];
    case PT_U8: return (float)p[0];
    case PT_I16:
    case PT_U16: v = f->kind == 1 ? r16(p) : l16(p); return type == PT_I16 ? (float)(short)v : (float)v;
    case PT_F64: return f->kind == 1 ? double_of(r32(p), r32(p + 4)) : double_of(l32(p + 4), l32(p));
  }
  v = f->kind == 1 ? r32(p) : l32(p);
  return type == PT_F32 ? as_float(v) : type == PT_I32 ? (float)(int)v : (float)v;
}
static int ply_index(struct Ply *f, int type) { /* whole numbers of more than 24 bits */
  if (f->kind && (type == PT_I32 || type == PT_U32) && f->t.end - f->t.s >= 4) {
    const u8 *p = (const u8 *)f->t.s;
    f->t.s += 4;
    return (int)(f->kind == 1 ? r32(p) : l32(p));
  }
  if (!f->kind) {
    if (!word(&f->t)) f->bad = 1;
    return str_val(f->t.w);
  }
  return (int)ply_get(f, type);
}
static const char *ply_read(const u8 *d, int n, struct Obj *level, const char *name) {
  struct Prop { int type, count, what; } pr[32]; /* count: the type of the number before a list, or -1 */
  struct El { int n, from, to, what; } el[8];
  static const char *const names[] = {"x", "y", "z", "red", "green", "blue", "diffuse_red", "diffuse_green", "diffuse_blue", "vertex_indices", "vertex_index"};
  struct Ply f;
  struct Grow g = {0};
  const char *e = 0;
  u32 *tint = 0;
  int npr = 0, nel = 0, i, j, k, c[MAXCORNERS], rtint = 0;
  f.t.s = (const char *)d, f.t.end = f.t.s + n, f.kind = f.bad = 0;
  for (line_end(&f.t);; line_end(&f.t)) {
    if (f.t.s >= f.t.end) return damaged;
    line_next(&f.t);
    if (str_same(f.t.w, "end_header")) break;
    if (str_same(f.t.w, "format")) line_next(&f.t), f.kind = str_same(f.t.w, "binary_big_endian") ? 1 : str_same(f.t.w, "binary_little_endian") ? 2 : 0;
    else if (str_same(f.t.w, "element")) {
      if (nel == 8) return damaged;
      line_next(&f.t);
      el[nel].what = str_same(f.t.w, "vertex") ? 1 : str_same(f.t.w, "face") ? 2 : 0;
      line_next(&f.t);
      el[nel].n = str_val(f.t.w), el[nel].from = el[nel].to = npr;
      if (el[nel].n < 0) return damaged;
      ++nel;
    } else if (str_same(f.t.w, "property")) {
      if (npr == 32 || !nel) return damaged;
      line_next(&f.t);
      pr[npr].count = -1, pr[npr].what = -1;
      if (str_same(f.t.w, "list")) {
        line_next(&f.t);
        if ((pr[npr].count = ply_type(f.t.w)) < 0) return damaged;
        line_next(&f.t);
      }
      if ((pr[npr].type = ply_type(f.t.w)) < 0) return damaged;
      line_next(&f.t);
      for (i = 0; i < COUNT(names); ++i)
        if (str_same(f.t.w, names[i])) pr[npr].what = i >= 9 ? 9 : i >= 6 ? i - 3 : i;
      el[nel - 1].to = ++npr;
    }
  }
  if (f.t.s < f.t.end && *f.t.s == '\r') ++f.t.s;
  if (f.t.s < f.t.end && *f.t.s == '\n') ++f.t.s; /* only this one: what follows may be binary */
  for (i = 0; i < nel && !e && !f.bad; ++i)
    for (j = 0; j < el[i].n && !e && !f.bad; ++j) {
      float v[6] = {0, 0, 0, -1, -1, -1};
      int corners = 0;
      if (el[i].to == el[i].from) break;
      for (k = el[i].from; k < el[i].to && !f.bad; ++k)
        if (pr[k].count >= 0) {
          const int m = ply_index(&f, pr[k].count);
          int q;
          if (m < 0 || m > f.t.end - f.t.s) f.bad = 1;
          for (q = 0; q < m && !f.bad; ++q)
            if (pr[k].what == 9) {
              const int x = ply_index(&f, pr[k].type);
              if (corners < MAXCORNERS) c[corners++] = x;
            } else ply_get(&f, pr[k].type);
        } else {
          const float x = ply_get(&f, pr[k].type);
          if (pr[k].what >= 0 && pr[k].what < 6) v[pr[k].what] = pr[k].what >= 3 && pr[k].type != PT_F32 && pr[k].type != PT_F64 ? x / 255 : x;
        }
      if (f.bad) break;
      if (el[i].what == 1) {
        if (!more((void **)&tint, &rtint, g.np + 1, 4)) e = no_memory;
        else tint[g.np] = v[3] >= 0 ? colour_of(v[3], v[4], v[5]) : GREY;
        if (!e && grow_point(&g, v3(v[0], v[1], v[2])) < 0) e = no_memory;
      } else if (el[i].what == 2 && corners) {
        const u32 rgb = v[3] >= 0 ? colour_of(v[3], v[4], v[5]) : c[0] >= 0 && c[0] < g.np ? tint[c[0]] : GREY;
        if (!grow_face(&g, c, corners, rgb)) e = no_memory;
      }
    }
  if (!e && f.bad && !g.nt) e = damaged;
  if (!e && !grow_end(level, &g, name, 0)) e = no_memory;
  grow_free(&g), mem_put(tint);
  return e;
}

/* ---- DXF: lines in pairs, a code and a value ---- */

static u32 aci(int c) { /* AutoCAD's colours */
  static const u32 first[10] = {GREY, 0xFF0000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF, 0xFFFFFF, 0x808080, 0xC0C0C0};
  static const u8 light[5] = {255, 189, 129, 104, 79};
  struct V h;
  float x;
  int k, v;
  if (c < 0) c = -c;
  if (c < 10) return first[c];
  if (c >= 250) return (u32)(51 + (c - 250) * 40) * 0x010101;
  k = (c - 10) / 10, v = light[c % 10 / 2];
  x = (float)k / 4; /* 24 of them around the circle */
  h = v3(clampf(fabs1(x - 3) - 1, 0, 1), clampf(2 - fabs1(x - 2), 0, 1), clampf(2 - fabs1(x - 4), 0, 1));
  if (c & 1) h = vadd(vmul(h, 0.5f), v3(0.5f, 0.5f, 0.5f));
  return colour_of(h.x * (float)v / 255, h.y * (float)v / 255, h.z * (float)v / 255);
}
struct DxfLayer { char name[24]; int c; };
static const char *dxf_read(const u8 *d, int n, struct Obj *level, const char *name) {
  struct Txt t;
  struct Grow g = {0};
  struct DxfLayer *layers = 0;
  int nlayers = 0, rlayers = 0, i, ok = 1;
  char what[16] = {0}, lay[24] = {0}, was[24] = {0};
  float v[4][3];
  int seen = 0, flags = 0, c = 256, mn[2] = {0, 0}, idx[4] = {0, 0, 0, 0}, poly = 0, first = 0, pc = 256; /* poly: 1 many faces, 2 a grid */
  t.s = (const char *)d, t.end = t.s + n;
  g.weld = 0;
  for (i = 0; i < 12; ++i) v[i / 3][i % 3] = 0;
  while (ok) {
    const char *at;
    int code, more_ = t.s < t.end;
    if (more_) line_next(&t);
    code = more_ ? str_val(t.w) : 0;
    while (t.s < t.end && *t.s != '\n' && *t.s != '\r') ++t.s;
    if (t.s < t.end && *t.s == '\r') ++t.s;
    if (t.s < t.end && *t.s == '\n') ++t.s;
    at = t.s;
    if (more_) line_next(&t); /* the value; its line ends below */
    if (code == 0) { /* the one before is complete */
      u32 rgb = GREY;
      int k = c, q[4];
      if (k == 256 || k == 0)
        for (i = 0; i < nlayers; ++i)
          if (str_same(layers[i].name, lay)) k = layers[i].c;
      rgb = aci(k == 256 ? 0 : k);
      if (str_same(what, "LAYER") && *was) {
        if (!more((void **)&layers, &rlayers, nlayers + 1, sizeof(*layers))) ok = 0;
        else copy_mem(layers[nlayers].name, was, 24), layers[nlayers++].c = c;
      } else if (str_same(what, "3DFACE")) {
        if (!(seen & 8)) copy_mem(v[3], v[2], 12);
        g.weld = 1;
        for (i = 0; i < 4; ++i)
          if ((q[i] = grow_point(&g, z_up(v3(v[i][0], v[i][1], v[i][2])))) < 0) ok = 0;
        ok = ok && grow_face(&g, q, q[3] == q[2] ? 3 : 4, rgb);
      } else if (str_same(what, "POLYLINE")) {
        poly = flags & 64 ? 1 : flags & 16 ? 2 : 0, pc = c;
        ok = ok && grow_end(level, &g, lay, 0);
        g.np = 0, first = flags, g.weld = 0;
        mem_put(g.hash), g.hash = 0, g.nhash = 0;
      } else if (str_same(what, "VERTEX") && poly) {
        if (poly == 1 && flags & 128 && !(flags & 64)) { /* a face */
          for (i = 0; i < 4 && idx[i]; ++i) q[i] = (idx[i] < 0 ? -idx[i] : idx[i]) - 1;
          ok = ok && grow_face(&g, q, i, c == 256 && pc != 256 ? aci(pc) : rgb);
        } else ok = ok && grow_point(&g, z_up(v3(v[0][0], v[0][1], v[0][2]))) >= 0;
      } else if (str_same(what, "SEQEND") && poly) {
        if (poly == 2 && mn[0] > 1 && mn[1] > 1 && mn[0] <= 32767 && mn[1] <= 32767 && mn[0] * mn[1] <= g.np) {
          int a, b;
          for (a = 0; a < mn[0] - !(first & 1) && ok; ++a)
            for (b = 0; b < mn[1] - !(first & 32) && ok; ++b) {
              const int a1 = (a + 1) % mn[0], b1 = (b + 1) % mn[1];
              q[0] = a * mn[1] + b, q[1] = a1 * mn[1] + b, q[2] = a1 * mn[1] + b1, q[3] = a * mn[1] + b1;
              ok = grow_face(&g, q, 4, pc == 256 ? rgb : aci(pc));
            }
        }
        ok = ok && grow_end(level, &g, lay, 0);
        poly = 0, g.np = 0;
      }
      if (!more_ || str_same(t.w, "EOF")) break;
      for (i = 0; i < 15 && t.w[i]; ++i) what[i] = t.w[i];
      what[i] = 0;
      flags = seen = 0, c = 256, idx[0] = idx[1] = idx[2] = idx[3] = 0, *was = 0;
      if (str_same(what, "POLYLINE")) mn[0] = mn[1] = 0;
    } else if (code == 8) {
      char now[24];
      for (i = 0; i < 23 && t.w[i]; ++i) now[i] = t.w[i];
      now[i] = 0;
      if (str_same(what, "3DFACE") && !str_same(now, lay)) ok = grow_end(level, &g, lay, 0); /* another layer: another object */
      copy_mem(lay, now, 24);
    } else if (code == 2) {
      for (i = 0; i < 23 && t.w[i]; ++i) was[i] = t.w[i];
      was[i] = 0;
    } else if (code == 62) c = str_val(t.w);
    else if (code == 70) flags = str_val(t.w);
    else if (code >= 71 && code <= 74) {
      idx[code - 71] = str_val(t.w);
      if (str_same(what, "POLYLINE") && code <= 72) mn[code - 71] = str_val(t.w);
    } else if (code >= 10 && code < 40 && code % 10 < 4) v[code % 10][code / 10 - 1] = str_float_val(t.w), seen |= 1 << code % 10;
    t.s = at;
    while (t.s < t.end && *t.s != '\n' && *t.s != '\r') ++t.s;
    if (t.s < t.end && *t.s == '\r') ++t.s;
    if (t.s < t.end && *t.s == '\n') ++t.s;
  }
  ok = ok && grow_end(level, &g, *lay ? lay : name, 0);
  grow_free(&g), mem_put(layers);
  return ok ? 0 : no_memory;
}

/* ---- VRML: nodes in braces. In version 1 a node changes what comes after it, in 2 what is in it ---- */

struct Vrml { struct Txt t; struct Grow g; struct Obj *level; int two, back, left; const char *e; }; /* back: the word is still to be used */
struct VState { struct M m; u32 rgb; int from, n; float fade; };
static int vr_word(struct Vrml *f) { /* brackets are words of their own */
  struct Txt *t = &f->t;
  int n = 0;
  if (f->back) return f->back = 0, 1;
  for (;;) {
    while (t->s < t->end && (*t->s <= ' ' || *t->s == ',')) ++t->s;
    if (t->s >= t->end || *t->s != '#') break;
    while (t->s < t->end && *t->s != '\n' && *t->s != '\r') ++t->s;
  }
  if (t->s >= t->end) return *t->w = 0, 0;
  if (*t->s == '"') { /* a text: nothing of it is needed */
    for (++t->s; t->s < t->end && *t->s != '"'; ++t->s)
      if (*t->s == '\\' && t->s + 1 < t->end) ++t->s;
    if (t->s < t->end) ++t->s;
    t->w[0] = '"', t->w[1] = 0;
    return 1;
  }
#define BRACKET(c) ((c) == '{' || (c) == '}' || (c) == '[' || (c) == ']')
  if (BRACKET(*t->s)) return t->w[0] = *t->s++, t->w[1] = 0, 1;
  while (t->s < t->end && *t->s > ' ' && *t->s != ',' && *t->s != '#' && !BRACKET(*t->s)) {
    if (n < 63) t->w[n++] = *t->s;
    ++t->s;
  }
  t->w[n] = 0;
  return 1;
}
static float vr_num(struct Vrml *f) {
  vr_word(f);
  if (BRACKET(*f->t.w) && *f->t.w != '[') return f->back = 1, 0.0f;
  if (*f->t.w == '[') vr_word(f);
  return str_float_val(f->t.w);
}
static struct V vr_three(struct Vrml *f) {
  const float x = vr_num(f), y = vr_num(f);
  return v3(x, y, vr_num(f));
}
static void vr_shape(struct Vrml *f, const struct VState *st, int type, struct M own, const char *name) {
  struct Obj *o = obj_new(type, *name ? name : 0);
  if (!o) {
    f->e = no_memory;
    return;
  }
  o->m = mmul(&st->m, &own), o->rgb = st->rgb, o->fade = (int)(st->fade * 255);
  obj_add(f->level, o);
}
static void vr_node(struct Vrml *f, const char *node, struct VState *st, const char *name, int depth) { /* after its opening brace */
  struct VState own = *st;
  const int faces = str_same(node, "IndexedFaceSet"), apart = str_same(node, "Separator") || str_same(node, "TransformSeparator") || str_same(node, "Shape") || (f->two && (str_same(node, "Transform") || str_same(node, "Group")));
  const int moves = str_same(node, "Transform") || str_same(node, "Translation") || str_same(node, "Rotation") || str_same(node, "Scale") || str_same(node, "MatrixTransform");
  struct V tr = v3(0, 0, 0), sc = v3(1, 1, 1), axis = v3(0, 0, 1), cen = v3(0, 0, 0), size = v3(2, 2, 2);
  float turn_ = 0, r = 1, h = 2;
  struct M mat = same;
  char w[32], def[24] = {0};
  int *ix = 0, nix = 0, rix = 0, i, moved = 0;
  if (depth > 60 || --f->left < 0) {
    f->e = damaged;
    return;
  }
  if (apart) st = &own;
#define MOVE() do { if (moves && !moved) { struct M a = mmove(vadd(tr, cen)), b = mturn(v3(0, 0, 0), vlen(axis) > 0 ? axis : v3(0, 0, 1), turn_), c = mscale(v3(0, 0, 0), sc), k = mmove(vmul(cen, -1)); \
    a = mmul(&a, &b), a = mmul(&a, &c), a = mmul(&a, &k), a = mmul(&a, &mat), st->m = mmul(&st->m, &a), moved = 1; } } while (0)
  while (!f->e && vr_word(f)) {
    if (*f->t.w == '}') break;
    if (BRACKET(*f->t.w) || *f->t.w == '"') {
      if (*f->t.w == '{') vr_node(f, "", st, "", depth + 1);
      continue;
    }
    for (i = 0; i < 31 && f->t.w[i]; ++i) w[i] = f->t.w[i];
    w[i] = 0;
    if (str_same(w, "DEF") || str_same(w, "USE")) {
      vr_word(f);
      if (*w == 'D')
        for (i = 0; i < 24; ++i) def[i] = i < 23 ? f->t.w[i] : 0;
      continue;
    }
    if (str_same(w, "point") || (faces && str_same(w, "coordIndex"))) {
      const int pts = *w == 'p';
      if (!vr_word(f)) break;
      if (*f->t.w != '[') f->back = 1;
      if (pts) st->from = f->g.np;
      while (!f->e && vr_word(f)) {
        if (BRACKET(*f->t.w)) {
          if (*f->t.w != ']') f->back = 1;
          break;
        }
        if (pts) {
          f->back = 1;
          if (grow_point(&f->g, vr_three(f)) < 0) f->e = no_memory;
        } else if (!more((void **)&ix, &rix, nix + 1, 4)) f->e = no_memory;
        else ix[nix++] = str_val(f->t.w);
      }
      if (pts) st->n = f->g.np - st->from;
      continue;
    }
    if (str_same(w, "translation")) { tr = vr_three(f); continue; }
    if (str_same(w, "center") && moves) { cen = vr_three(f); continue; }
    if (str_same(w, "scale") || str_same(w, "scaleFactor")) { sc = vr_three(f); continue; }
    if (str_same(w, "rotation")) { axis = vr_three(f), turn_ = vr_num(f); continue; }
    if (str_same(w, "matrix") && moves) { /* rows of points, so the other way round */
      for (i = 0; i < 16; ++i) {
        const float x = vr_num(f);
        if (i % 4 < 3) mat.a[i % 4][i / 4] = x;
      }
      continue;
    }
    if (str_same(w, "diffuseColor")) { const struct V c = vr_three(f); st->rgb = colour_of(c.x, c.y, c.z); continue; }
    if (str_same(w, "transparency")) { st->fade = clampf(vr_num(f), 0, 1); continue; }
    if (str_same(w, "size")) { size = vr_three(f); continue; }
    if (str_same(w, "width")) { size.x = vr_num(f); continue; }
    if (str_same(w, "depth")) { size.z = vr_num(f); continue; }
    if (str_same(w, "height")) { h = size.y = vr_num(f); continue; }
    if (str_same(w, "radius") || str_same(w, "bottomRadius")) { r = vr_num(f); continue; }
    if (!vr_word(f)) break;
    if (*f->t.w == '{') {
      MOVE();
      vr_node(f, w, st, *def ? def : name, depth + 1);
      *def = 0;
    } else f->back = 1;
  }
  MOVE();
  if (!f->e) {
    const struct M up = maxes(v3(0, -h / 2, 0), v3(r, 0, 0), v3(0, 0, -r), v3(0, h, 0));
    if (str_same(node, "Sphere")) vr_shape(f, st, T_BALL, mscale(v3(0, 0, 0), v3(r, r, r)), name);
    else if (str_same(node, "Box") || str_same(node, "Cube")) vr_shape(f, st, T_BOX, mscale(v3(0, 0, 0), vmul(size, 0.5f)), name);
    else if (str_same(node, "Cylinder")) vr_shape(f, st, T_TUBE, up, name);
    else if (str_same(node, "Cone")) vr_shape(f, st, T_CONE, up, name);
  }
  if (faces && !f->e) {
    int c[MAXCORNERS], n = 0;
    for (i = 0; i <= nix && !f->e; ++i)
      if (i == nix || ix[i] < 0) {
        if (n && !grow_face(&f->g, c, n, st->rgb)) f->e = no_memory;
        n = 0;
      } else if (n < MAXCORNERS) c[n++] = ix[i] < st->n ? st->from + ix[i] : -1;
    i = f->level->sub != 0;
    if (!f->e && !grow_end(f->level, &f->g, name, &st->m)) f->e = no_memory;
    (void)i;
  }
  mem_put(ix);
}
static const char *vrml_read(const u8 *d, int n, struct Obj *level, const char *name) {
  struct Vrml f = {{0, 0, {0}}, {0}, 0, 0, 0, 200000, 0};
  struct VState st = {{{{0}}}, GREY, 0, 0, 0};
  f.t.s = (const char *)d, f.t.end = f.t.s + n, f.level = level;
  f.two = n > 8 && d[7] == '2';
  st.m = same;
  while (!f.e && f.t.s < f.t.end) vr_node(&f, "", &st, name, 0);
  grow_free(&f.g);
  return f.e;
}

/* ---- glTF: JSON, and the numbers in binary ---- */

struct J { char type; int next, n; const char *s; }; /* { [ " or 0 for a number or word; next: the one after it with all in it */
struct Json { struct J *j; int n, room; const char *s, *end; int bad; };
static void json_value(struct Json *f, int depth) {
  const int me = f->n;
  char close;
#define SPACES() while (f->s < f->end && (*f->s == ' ' || *f->s == '\n' || *f->s == '\r' || *f->s == '\t' || *f->s == ',' || *f->s == ':')) ++f->s
  SPACES();
  if (f->s >= f->end || depth > 60 || !more((void **)&f->j, &f->room, f->n + 1, sizeof(*f->j))) {
    f->bad = 1;
    return;
  }
  ++f->n;
  f->j[me].type = *f->s == '{' || *f->s == '[' || *f->s == '"' ? *f->s : 0;
  if (*f->s == '"') {
    f->j[me].s = ++f->s;
    while (f->s < f->end && *f->s != '"') f->s += *f->s == '\\' && f->s + 1 < f->end ? 2 : 1;
    f->j[me].n = (int)(f->s - f->j[me].s);
    if (f->s < f->end) ++f->s;
    else f->bad = 1;
  } else if (f->j[me].type) {
    close = *f->s == '{' ? '}' : ']';
    f->j[me].n = 0, ++f->s;
    for (;;) {
      SPACES();
      if (f->s >= f->end) f->bad = 1;
      if (f->bad || *f->s == close) break;
      json_value(f, depth + 1);
      ++f->j[me].n;
    }
    if (!f->bad) ++f->s;
  } else {
    f->j[me].s = f->s;
    while (f->s < f->end && *f->s > ' ' && *f->s != ',' && *f->s != '}' && *f->s != ']' && *f->s != ':') ++f->s;
    f->j[me].n = (int)(f->s - f->j[me].s);
    if (!f->j[me].n) f->bad = 1;
  }
  f->j[me].next = f->n;
}
static int j_key(const struct Json *f, int o, const char *key) { /* what has this name in an object, or -1 */
  int i, k;
  if (o < 0 || f->j[o].type != '{') return -1;
  for (i = 0, k = o + 1; i + 1 < f->j[o].n; i += 2) {
    const int v = f->j[k].next;
    if (f->j[k].type == '"' && str_len(key) == f->j[k].n && v < f->n) {
      int c = 0;
      while (c < f->j[k].n && key[c] == f->j[k].s[c]) ++c;
      if (c == f->j[k].n) return v;
    }
    if (v >= f->n) break;
    k = f->j[v].next;
  }
  return -1;
}
static int j_at(const struct Json *f, int a, int i) {
  int k;
  if (a < 0 || f->j[a].type != '[' || i < 0 || i >= f->j[a].n) return -1;
  for (k = a + 1; i > 0; --i) k = f->j[k].next;
  return k;
}
static void j_text(const struct Json *f, int v, char *to, int room) {
  int i = 0;
  if (v >= 0 && f->j[v].type == '"')
    for (; i < f->j[v].n && i < room - 1; ++i) to[i] = f->j[v].s[i];
  to[i] = 0;
}
static float j_num(const struct Json *f, int v, float other) {
  char b[40];
  int i;
  if (v < 0 || f->j[v].type) return other;
  for (i = 0; i < f->j[v].n && i < 39; ++i) b[i] = f->j[v].s[i];
  b[i] = 0;
  return str_float_val(b);
}
static int j_int(const struct Json *f, int v, int other) {
  int i = 0, n = 0;
  if (v < 0 || f->j[v].type) return other;
  if (f->j[v].s[0] == '-') return -1;
  for (; i < f->j[v].n && f->j[v].s[i] >= '0' && f->j[v].s[i] <= '9' && n < 200000000; ++i) n = n * 10 + f->j[v].s[i] - '0';
  return n;
}
static int base64(const char *s, int n, u8 *to) {
  u32 v = 0;
  int i, bits = 0, k = 0;
  for (i = 0; i < n; ++i) {
    const char c = s[i];
    const int x = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
    if (x < 0) continue;
    v = v << 6 | (u32)x, bits += 6;
    if (bits >= 8) bits -= 8, to[k++] = (u8)(v >> bits);
  }
  return k;
}
struct Gltf { struct Json j; int acc, views, meshes, nodes, mats, left; struct { const u8 *p; int n; u8 *own; } buf[16]; int nbuf; struct Grow g; struct Obj *level; const char *e; };
struct Acc { const u8 *p; int n, step, type; }; /* type: 5121 byte, 5123 word, 5125 long, 5126 float */
static int acc_get(struct Gltf *f, int i, int parts, struct Acc *a) {
  const int o = j_at(&f->j, f->acc, i), v = j_at(&f->j, f->views, j_int(&f->j, j_key(&f->j, o, "bufferView"), -1));
  const int b = j_int(&f->j, j_key(&f->j, v, "buffer"), -1);
  int from, len, size;
  a->n = j_int(&f->j, j_key(&f->j, o, "count"), 0), a->type = j_int(&f->j, j_key(&f->j, o, "componentType"), 0);
  size = (a->type == 5121 ? 1 : a->type == 5123 ? 2 : a->type == 5125 || a->type == 5126 ? 4 : 0) * parts;
  if (v < 0 || b < 0 || b >= f->nbuf || !f->buf[b].p || a->n < 1 || !size) return 0;
  a->step = j_int(&f->j, j_key(&f->j, v, "byteStride"), 0);
  if (!a->step) a->step = size;
  from = j_int(&f->j, j_key(&f->j, v, "byteOffset"), 0), len = j_int(&f->j, j_key(&f->j, v, "byteLength"), 0);
  if (from < 0 || len < 0 || from > f->buf[b].n || len > f->buf[b].n - from) return 0;
  a->p = f->buf[b].p + from;
  from = j_int(&f->j, j_key(&f->j, o, "byteOffset"), 0);
  if (from < 0 || from > len || a->step < 1 || a->step > 4096) return 0;
  a->p += from;
  return (u64)(u32)(a->n - 1) * (u32)a->step + (u32)size <= (u64)(u32)(len - from);
}
static void gltf_mesh(struct Gltf *f, int mesh, const struct M *m, const char *name) {
  const struct Json *j = &f->j;
  const int prims = j_key(j, mesh, "primitives");
  int i, k;
  for (i = 0; prims >= 0 && i < j->j[prims].n && !f->e; ++i) {
    const int pr = j_at(j, prims, i), mode = j_int(j, j_key(j, pr, "mode"), 4), ix = j_int(j, j_key(j, pr, "indices"), -1);
    const int mat = j_at(j, f->mats, j_int(j, j_key(j, pr, "material"), -1)), pbr = j_key(j, mat, "pbrMetallicRoughness"), base = j_key(j, pbr, "baseColorFactor");
    const int first = f->g.np;
    u32 rgb = GREY;
    struct Acc p, q = {0, 0, 0, 0};
    struct Obj *last;
    int n, c[3] = {0, 0, 0};
    if (mode < 4 || mode > 6) continue; /* points and lines */
    if (!acc_get(f, j_int(j, j_key(j, j_key(j, pr, "attributes"), "POSITION"), -1), 3, &p) || p.type != 5126 || (ix >= 0 && (!acc_get(f, ix, 1, &q) || q.type == 5126))) {
      f->e = damaged;
      return;
    }
    if (base >= 0) { /* light, not what goes to a display */
      float v[3];
      for (k = 0; k < 3; ++k) v[k] = fpow(clampf(j_num(j, j_at(j, base, k), 1), 0, 1), 1 / 2.2f);
      rgb = colour_of(v[0], v[1], v[2]);
    }
    for (k = 0; k < p.n && !f->e; ++k) {
      const u8 *s = p.p + k * p.step;
      if (grow_point(&f->g, v3(lf(s), lf(s + 4), lf(s + 8))) < 0) f->e = no_memory;
    }
    n = ix >= 0 ? q.n : p.n;
    for (k = 0; k < n && !f->e; ++k) {
      const u8 *s = q.p ? q.p + k * q.step : 0;
      const u32 v = !s ? (u32)k : q.type == 5121 ? *s : q.type == 5123 ? l16(s) : l32(s);
      const int w = v < (u32)p.n ? first + (int)v : first;
      if (mode == 4) {
        c[k % 3] = w;
        if (k % 3 == 2 && !add_tri(&f->g, c[0], c[1], c[2], rgb)) f->e = no_memory;
      } else if (mode == 5) {
        if (k > 1 && !(k & 1 ? add_tri(&f->g, c[1], c[0], w, rgb) : add_tri(&f->g, c[0], c[1], w, rgb))) f->e = no_memory;
        c[0] = c[1], c[1] = w;
      } else {
        if (!k) c[0] = w;
        if (k > 1 && !add_tri(&f->g, c[0], c[1], w, rgb)) f->e = no_memory;
        c[1] = w;
      }
    }
    if (!f->e && !grow_end(f->level, &f->g, name, m)) f->e = no_memory;
    for (last = f->level->sub; last && last->next; last = last->next) {}
    if (last && base >= 0 && mat >= 0) {
      const int am = j_key(j, mat, "alphaMode");
      if (am >= 0 && j->j[am].n == 5) last->fade = (int)((1 - clampf(j_num(j, j_at(j, base, 3), 1), 0, 1)) * 255); /* BLEND */
    }
    f->g.np = 0;
  }
}
static void gltf_node(struct Gltf *f, int i, const struct M *up, int depth) {
  const struct Json *j = &f->j;
  const int o = j_at(j, f->nodes, i), mat = j_key(j, o, "matrix"), kids = j_key(j, o, "children"), mesh = j_at(j, f->meshes, j_int(j, j_key(j, o, "mesh"), -1));
  struct M m = same;
  char name[24];
  int k;
  if (o < 0 || f->e) return;
  if (depth > 60 || --f->left < 0) {
    f->e = damaged;
    return;
  }
  if (mat >= 0)
    for (k = 0; k < 16; ++k) {
      if (k % 4 < 3) m.a[k % 4][k / 4] = j_num(j, j_at(j, mat, k), 0);
    }
  else {
    const int t = j_key(j, o, "translation"), r = j_key(j, o, "rotation"), s = j_key(j, o, "scale");
    const float x = j_num(j, j_at(j, r, 0), 0), y = j_num(j, j_at(j, r, 1), 0), z = j_num(j, j_at(j, r, 2), 0), w = j_num(j, j_at(j, r, 3), 1);
    const float sx = j_num(j, j_at(j, s, 0), 1), sy = j_num(j, j_at(j, s, 1), 1), sz = j_num(j, j_at(j, s, 2), 1);
    m = maxes(v3(j_num(j, j_at(j, t, 0), 0), j_num(j, j_at(j, t, 1), 0), j_num(j, j_at(j, t, 2), 0)), vmul(v3(1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)), sx),
              vmul(v3(2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)), sy), vmul(v3(2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)), sz));
  }
  m = mmul(up, &m);
  j_text(j, j_key(j, o, "name"), name, 24);
  if (!*name) j_text(j, j_key(j, mesh, "name"), name, 24);
  if (mesh >= 0) gltf_mesh(f, mesh, &m, name);
  for (k = 0; kids >= 0 && k < j->j[kids].n; ++k) gltf_node(f, j_int(j, j_at(j, kids, k), -1), &m, depth + 1);
}
static const char *gltf_read(const char *path, const u8 *d, int n, struct Obj *level, const char *name) {
  static struct Gltf f;
  static const struct Gltf none;
  const u8 *bin = 0;
  int nbin = 0, i, b, scene;
  f = none;
  f.level = level, f.left = 100000;
  f.j.s = (const char *)d, f.j.end = f.j.s + n;
  if (n >= 20 && r32(d) == ID('g', 'l', 'T', 'F')) { /* all in one file */
    const u32 k = l32(d + 12);
    if (l32(d + 16) != 0x4E4F534A || k > (u32)n - 20) return damaged;
    f.j.s = (const char *)d + 20, f.j.end = f.j.s + k;
    if ((u32)n - 20 - k >= 8) bin = d + 28 + k, nbin = (int)MIN(l32(d + 20 + k), (u32)n - 28 - k);
  }
  json_value(&f.j, 0);
  if (f.j.bad) {
    mem_put(f.j.j);
    return damaged;
  }
  b = j_key(&f.j, 0, "buffers");
  for (i = 0; b >= 0 && i < f.j.j[b].n && i < 16; ++i) {
    const int u = j_key(&f.j, j_at(&f.j, b, i), "uri");
    f.nbuf = i + 1;
    if (u < 0) f.buf[i].p = bin, f.buf[i].n = nbin;
    else {
      const char *s = f.j.j[u].s;
      const int len = f.j.j[u].n;
      if (len > 5 && s[0] == 'd' && s[1] == 'a' && s[2] == 't' && s[3] == 'a' && s[4] == ':') {
        int c = 0;
        while (c < len && s[c] != ',') ++c;
        if ((f.buf[i].own = mem_get((u32)len + 4)) != 0) f.buf[i].n = base64(s + c, len - c, f.buf[i].own);
      } else {
        char file[PATH], full[PATH];
        int c, k = 0;
        for (c = 0; c < len && k < PATH - 1; ++c, ++k)
          if (s[c] == '%' && c + 2 < len) { /* %20 */
            int q, v = 0;
            for (q = 1; q < 3; ++q) v = v * 16 + (s[c + q] >= 'a' ? s[c + q] - 'a' + 10 : s[c + q] >= 'A' ? s[c + q] - 'A' + 10 : s[c + q] - '0');
            file[k] = (char)v, c += 2;
          } else file[k] = s[c];
        file[k] = 0;
        beside(full, path, file);
        f.buf[i].own = file_read(full, &f.buf[i].n);
        if (!f.buf[i].own && !f.e) f.e = "The .bin file that belongs to it is not there.";
      }
      f.buf[i].p = f.buf[i].own;
    }
  }
  f.acc = j_key(&f.j, 0, "accessors"), f.views = j_key(&f.j, 0, "bufferViews"), f.meshes = j_key(&f.j, 0, "meshes"), f.nodes = j_key(&f.j, 0, "nodes"), f.mats = j_key(&f.j, 0, "materials");
  if (!f.e && j_key(&f.j, 0, "extensionsRequired") >= 0) {
    const int x = j_key(&f.j, 0, "extensionsRequired");
    for (i = 0; i < f.j.j[x].n; ++i) {
      char w[32];
      j_text(&f.j, j_at(&f.j, x, i), w, 32);
      if (str_same(w, "KHR_draco_mesh_compression") || str_same(w, "EXT_meshopt_compression")) f.e = "Its points are packed in a way that Nyx3D does not know. Save it without compression.";
    }
  }
  scene = j_key(&f.j, j_at(&f.j, j_key(&f.j, 0, "scenes"), j_int(&f.j, j_key(&f.j, 0, "scene"), 0)), "nodes");
  if (!f.e) {
    if (scene >= 0)
      for (i = 0; i < f.j.j[scene].n; ++i) gltf_node(&f, j_int(&f.j, j_at(&f.j, scene, i), -1), &same, 0);
    else
      for (i = 0; f.meshes >= 0 && i < f.j.j[f.meshes].n; ++i) gltf_mesh(&f, j_at(&f.j, f.meshes, i), &same, name);
  }
  grow_free(&f.g), mem_put(f.j.j);
  for (i = 0; i < f.nbuf; ++i) mem_put(f.buf[i].own);
  return f.e;
}

/* ---- LightWave: z goes away from the viewer ---- */

struct Surf3 { char name[40]; u32 rgb; int fade; };
static int padded(const u8 *p, const u8 *end, char *to, int room) { /* a name; how many bytes it takes */
  int n = 0;
  while (p + n < end && p[n]) {
    if (n < room - 1) to[n] = (char)p[n];
    ++n;
  }
  to[MIN(n, room - 1)] = 0;
  return (n + 2) & ~1;
}
static int surf_named(struct Surf3 **s, int *n, int *room, const char *name) { /* its number; a new one if there is none */
  static const struct Surf3 none = {{0}, GREY, 0};
  int i;
  for (i = 0; i < *n; ++i)
    if (str_same((*s)[i].name, name)) return i;
  if (!more((void **)s, room, *n + 1, sizeof(**s))) return -1;
  (*s)[*n] = none;
  str_add((*s)[*n].name, name);
  return (*n)++;
}
static int vx(const u8 **p, const u8 *end) { /* a number of a point in two or four bytes */
  int v;
  if (end - *p < 2) return *p = end, -1;
  if (**p != 255) return v = (int)r16(*p), *p += 2, v;
  if (end - *p < 4) return *p = end, -1;
  return v = (int)(r32(*p) & 0xFFFFFF), *p += 4, v;
}
static const char *lwo_read(const u8 *d, int n, struct Obj *level, const char *name) {
  const int two = d[11] == '2';
  struct Surf3 *s = 0;
  struct Grow g = {0};
  int ns = 0, rs = 0, *tags = 0, ntags = 0, rtags = 0, pass, i, ok = 1, first = 0;
  const char *e = 0;
  for (pass = 0; pass < 2 && ok; ++pass) { /* the colours come after the polygons */
    const u8 *p = d + 12, *const end = d + n;
    int npol = 0, list = 0; /* of the last list of polygons: where its triangles begin */
    int *pol = 0, rpol = 0; /* LWO2: the first triangle of each polygon */
    while (end - p >= 8 && ok) {
      const u32 id = r32(p), size = MIN(r32(p + 4), (u32)(end - p - 8));
      const u8 *q = p + 8, *const stop = q + size;
      if (!pass && (id == ID('S', 'R', 'F', 'S') || id == ID('T', 'A', 'G', 'S'))) {
        while (q < stop && ok) {
          char w[40];
          q += padded(q, stop, w, 40);
          if (!more((void **)&tags, &rtags, ntags + 1, 4) || (tags[ntags++] = surf_named(&s, &ns, &rs, w)) < 0) ok = 0;
        }
      } else if (!pass && id == ID('S', 'U', 'R', 'F')) {
        char w[40];
        int k;
        q += padded(q, stop, w, 40);
        if (two && q < stop) q += padded(q, stop, w + 39, 1);
        if ((k = surf_named(&s, &ns, &rs, w)) < 0) ok = 0;
        while (stop - q >= 6 && ok) {
          const u32 i2 = r32(q), n2 = r16(q + 4);
          q += 6;
          if (n2 > (u32)(stop - q)) break;
          if (i2 == ID('C', 'O', 'L', 'R') && !two && n2 >= 3) s[k].rgb = r32(q - 1) & RGB_MASK;
          if (i2 == ID('C', 'O', 'L', 'R') && two && n2 >= 12) s[k].rgb = colour_of(bf(q), bf(q + 4), bf(q + 8));
          if (i2 == ID('T', 'R', 'A', 'N') && n2 >= 2) s[k].fade = two && n2 >= 4 ? (int)(clampf(bf(q), 0, 1) * 255) : two ? 0 : MIN((int)r16(q), 255);
          q += (n2 + 1) & ~1u;
        }
      } else if (pass && id == ID('P', 'N', 'T', 'S')) {
        ok = grow_end(level, &g, name, 0);
        g.np = 0, first = 0;
        for (; stop - q >= 12 && ok; q += 12) ok = grow_point(&g, v3(bf(q), bf(q + 4), -bf(q + 8))) >= 0;
      } else if (pass && id == ID('P', 'O', 'L', 'S')) {
        int c[MAXCORNERS];
        list = g.nt, npol = 0;
        if (two) {
          const u32 kind = size >= 4 ? r32(q) : 0;
          q += 4;
          while (stop - q >= 2 && ok) {
            const int m = (int)(r16(q) & 1023);
            q += 2;
            for (i = 0; i < m; ++i) c[i] = first + vx(&q, stop);
            for (i = 0; i < m / 2; ++i) { const int k = c[i]; c[i] = c[m - 1 - i], c[m - 1 - i] = k; } /* turned over, like z */
            ok = more((void **)&pol, &rpol, npol + 2, 4);
            if (!ok) break;
            pol[npol++] = g.nt;
            if (kind == ID('F', 'A', 'C', 'E') || kind == ID('P', 'T', 'C', 'H') || kind == ID('S', 'U', 'B', 'D')) ok = grow_face(&g, c, m, ntags ? 0 : GREY); /* 0: the number of its surface */
            pol[npol] = g.nt;
          }
        } else {
          int detail = 0;
          while (stop - q >= 4 && ok) {
            const int m = (int)r16(q);
            int k;
            q += 2;
            if (m * 2 + 2 > stop - q) break;
            for (i = 0; i < m; ++i, q += 2)
              if (i < MAXCORNERS) c[m <= MAXCORNERS ? m - 1 - i : i] = (int)r16(q);
            k = (int)(short)r16(q), q += 2;
            if (k < 0 && !detail && stop - q >= 2) detail = (int)r16(q), q += 2; /* polygons on this one come next */
            else if (detail) --detail;
            k = (k < 0 ? -k : k) - 1;
            ok = grow_face(&g, c, MIN(m, MAXCORNERS), k >= 0 && k < ntags ? s[tags[k]].rgb : GREY);
          }
        }
      } else if (pass && id == ID('P', 'T', 'A', 'G') && size >= 4) {
        const int surf = r32(q) == ID('S', 'U', 'R', 'F');
        for (q += 4; q < stop && surf;) {
          const int k = vx(&q, stop), t = stop - q >= 2 ? (int)r16(q) : -1;
          q += 2;
          if (k >= 0 && k < npol && t >= 0 && t < ntags)
            for (i = pol[k]; i < pol[k + 1]; ++i) g.c[i] = s[tags[t]].rgb;
        }
      }
      if (size == (u32)(end - p - 8)) break;
      p += 8 + ((size + 1) & ~1u);
    }
    (void)list;
    mem_put(pol);
  }
  ok = ok && grow_end(level, &g, name, 0);
  if (!ok) e = no_memory;
  grow_free(&g), mem_put(s), mem_put(tags);
  return e;
}

/* ---- Imagine and Turbo Silver (TDDD): z goes up, fractions of 65536 ---- */

static float fract(const u8 *p) { return (float)(int)r32(p) / 65536; }
static struct V fract3(const u8 *p) { return v3(fract(p), fract(p + 4), fract(p + 8)); }
static const char *tddd_desc(const u8 *p, const u8 *end, struct Obj *level) {
  struct Grow g = {0};
  struct V pos = v3(0, 0, 0), ax[3], size = v3(32, 32, 32);
  const u8 *edges = 0, *faces = 0, *tint = 0;
  int nedges = 0, nfaces = 0, ntint = 0, shape = 2, lamp = 0, i, ok = 1;
  u32 rgb = 0xF0F0F0;
  float shine = 300;
  char name[24] = {0};
  struct M m;
  ax[0] = v3(1, 0, 0), ax[1] = v3(0, 1, 0), ax[2] = v3(0, 0, 1);
  while (end - p >= 8 && ok) {
    const u32 id = r32(p), n = MIN(r32(p + 4), (u32)(end - p - 8));
    const u8 *q = p + 8;
    if (id == ID('N', 'A', 'M', 'E'))
      for (i = 0; i < 18 && (u32)i < n && q[i]; ++i) name[i] = (char)q[i];
    else if (id == ID('S', 'H', 'A', 'P') && n >= 4) shape = (int)r16(q), lamp = (int)r16(q + 2);
    else if (id == ID('P', 'O', 'S', 'I') && n >= 12) pos = fract3(q);
    else if (id == ID('A', 'X', 'I', 'S') && n >= 36) ax[0] = fract3(q), ax[1] = fract3(q + 12), ax[2] = fract3(q + 24);
    else if (id == ID('S', 'I', 'Z', 'E') && n >= 12) size = fract3(q);
    else if (id == ID('P', 'N', 'T', 'S') && n >= 2) {
      const int k = MIN((int)r16(q), (int)((n - 2) / 12));
      for (i = 0; i < k && ok; ++i) ok = grow_point(&g, fract3(q + 2 + i * 12)) >= 0;
    } else if (id == ID('E', 'D', 'G', 'E') && n >= 2) edges = q + 2, nedges = MIN((int)r16(q), (int)((n - 2) / 4));
    else if (id == ID('F', 'A', 'C', 'E') && n >= 2) faces = q + 2, nfaces = MIN((int)r16(q), (int)((n - 2) / 6));
    else if (id == ID('C', 'L', 'S', 'T') && n >= 2) tint = q + 2, ntint = MIN((int)r16(q), (int)((n - 2) / 3));
    else if (id == ID('C', 'O', 'L', 'R') && n >= 4) rgb = r32(q) & RGB_MASK;
    else if ((id == ID('I', 'N', 'T', 'S') && n >= 4) || (id == ID('I', 'N', 'T', '1') && n >= 12)) shine = fract(q);
    if (n == (u32)(end - p - 8)) break;
    p += 8 + ((n + 1) & ~1u);
  }
  for (i = 0; i < 3; ++i) ax[i] = z_up(ax[i]);
  pos = z_up(pos);
  m = maxes(pos, ax[0], ax[1], ax[2]);
  for (i = 0; i < nfaces && ok; ++i) { /* three edges, of two points each */
    int c[6], k, t[3], nt = 0;
    for (k = 0; k < 3; ++k) {
      const int a = (int)r16(faces + i * 6 + k * 2);
      if (a >= nedges) break;
      c[k * 2] = (int)r16(edges + a * 4), c[k * 2 + 1] = (int)r16(edges + a * 4 + 2);
    }
    if (k < 3) continue;
    for (k = 0; k < 6; ++k) {
      int h = 0;
      while (h < nt && t[h] != c[k]) ++h;
      if (h == nt && nt < 3) t[nt++] = c[k];
    }
    if (nt == 3 && ntint == nfaces && tint) ok = grow_face(&g, t, 3, r32(tint + i * 3 - 1) & RGB_MASK); /* the count is before it, so there is a byte */
    else if (nt == 3) ok = grow_face(&g, t, 3, rgb);
  }
  ok = ok && grow_end(level, &g, name, &m);
  grow_free(&g);
  if (ok && (shape == 0 || shape == 5 || lamp & 3)) {
    struct Obj *o = obj_new(lamp & 3 ? T_LIGHT : shape ? T_RECT : T_BALL, *name ? name : 0);
    if (!o) return no_memory;
    o->rgb = rgb;
    if (lamp & 3) {
      if (!obj_points(o, 2, 1)) return obj_free(o), no_memory;
      o->kind = (u8)((lamp & 3) == 1 ? L_FAR : (lamp & 24) == 16 ? L_SPOT : L_POINT);
      o->p[0] = pos, o->p[1] = vadd(pos, vmul(ax[1], MAX(size.y, 1)));
      o->par[0] = clampf(shine / 3, 1, 400), o->par[1] = 30;
    } else if (shape) o->m = maxes(pos, v3(1000, 0, 0), v3(0, 0, -1000), v3(0, 1, 0)), o->flags |= F_INFINITE;
    else o->m = maxes(pos, vmul(ax[0], size.x), vmul(ax[1], size.x), vmul(ax[2], size.x));
    obj_add(level, o);
  }
  return ok ? 0 : no_memory;
}
static const char *tddd_read(const u8 *d, int n, struct Obj *level) {
  const u8 *p = d + 12, *end = d + n;
  const char *e = 0;
  int depth = 0;
  struct Obj *in[32];
  while (end - p >= 8 && !e) {
    const u32 id = r32(p), size = MIN(r32(p + 4), (u32)(end - p - 8));
    const u8 *const next = size == (u32)(end - p - 8) ? end : p + 8 + ((size + 1) & ~1u);
    if (id == ID('O', 'B', 'J', ' ')) { /* go into it */
      p += 8, depth = 0;
      continue;
    }
    if (id == ID('D', 'E', 'S', 'C')) {
      struct Obj *to = depth ? in[depth - 1] : level;
      if (end - next >= 8 && r32(next) == ID('D', 'E', 'S', 'C') && depth < 31) { /* more in it: a level */
        struct Obj *l = obj_new(T_LEVEL, 0);
        const u8 *q = p + 8;
        int i;
        if (!l) return no_memory;
        while (next - q >= 8) { /* with its name */
          const u32 k = MIN(r32(q + 4), (u32)(next - q - 8));
          if (r32(q) == ID('N', 'A', 'M', 'E')) {
            char w[24] = {0};
            for (i = 0; i < 18 && (u32)i < k && q[8 + i]; ++i) w[i] = (char)q[8 + i];
            obj_rename(l, w);
            break;
          }
          if (k == (u32)(next - q - 8)) break;
          q += 8 + ((k + 1) & ~1u);
        }
        obj_add(to, l), to = l;
      }
      if (depth < 32) in[depth++] = to;
      e = tddd_desc(p + 8, p + 8 + size, to);
    } else if (id == ID('T', 'O', 'B', 'J') && depth) --depth;
    p = next;
  }
  return e;
}

/* ---- Videoscape: text, z goes up ---- */

static const u32 geo_colours[16] = {0x000000, 0x0000C0, 0x00C000, 0x00C0C0, 0xC00000, 0xC000C0, 0xC08000, 0xC0C0C0, 0x606060, 0x4060FF, 0x60FF60, 0x60FFFF, 0xFF6060, 0xFF60FF, 0xFFFF60, 0xFFFFFF};
static const char *geo_read(const u8 *d, int n, struct Obj *level, const char *name) {
  struct Txt t;
  struct Grow g = {0};
  int count, i, k, ok = 1, c[MAXCORNERS];
  t.s = (const char *)d + 4, t.end = (const char *)d + n;
  word(&t), count = str_val(t.w);
  for (i = 0; i < count && ok && t.s < t.end; ++i) ok = grow_point(&g, z_up(three(&t))) >= 0;
  while (ok && word(&t)) {
    const int m = str_val(t.w);
    int v = 0;
    if (m < 1) break;
    for (i = 0; i < m && word(&t); ++i)
      if (i < MAXCORNERS) c[i] = str_val(t.w);
    if (!word(&t)) break;
    if (t.w[0] == '0' && (t.w[1] == 'x' || t.w[1] == 'X'))
      for (k = 2; t.w[k]; ++k) v = v * 16 + (t.w[k] <= '9' ? t.w[k] - '0' : (t.w[k] | 32) - 'a' + 10);
    else v = str_val(t.w);
    ok = grow_face(&g, c, MIN(m, MAXCORNERS), geo_colours[v & 15]);
  }
  ok = ok && grow_end(level, &g, name, 0);
  grow_free(&g);
  return ok ? 0 : no_memory;
}

/* ---- which one is it? ---- */

static int has(const u8 *d, int n, const char *w, int within) { /* this word near the beginning */
  const int k = str_len(w);
  int i, j;
  for (i = 0; i + k <= n && i < within; ++i) {
    for (j = 0; j < k && d[i + j] == (u8)w[j]; ++j) {}
    if (j == k) return 1;
  }
  return 0;
}
const char *form_read(const char *path, const u8 *d, int n, struct Obj *level) {
  char name[24];
  int i = 0;
  name_of(name, path);
  if (n < 16) return not_mine;
  if (r32(d) == ID('F', 'O', 'R', 'M')) {
    const u32 k = r32(d + 8);
    if (k == ID('L', 'W', 'O', 'B') || k == ID('L', 'W', 'L', 'O') || k == ID('L', 'W', 'O', '2')) return lwo_read(d, n, level, name);
    if (k == ID('T', 'D', 'D', 'D')) return tddd_read(d, n, level);
    if (k == ID('R', 'E', 'A', 'L')) return real_read(path, d, n, level);
    return not_mine;
  }
  if (r32(d) == ID('g', 'l', 'T', 'F')) return gltf_read(path, d, n, level, name);
  if (r32(d) == ID('3', 'D', 'G', '1')) return geo_read(d, n, level, name);
  if (r32(d) == ID('#', 'V', 'R', 'M')) return vrml_read(d, n, level, name);
  if (d[0] == 'p' && d[1] == 'l' && d[2] == 'y' && d[3] <= ' ') return ply_read(d, n, level, name);
  if (has(d, n, "AutoCAD Binary DXF", 1)) return "This is a binary DXF. Save it as text.";
  if (n >= 84 && l32(d + 80) == (u32)(n - 84) / 50 && (n - 84) % 50 < 4 && !has(d, n, "facet", 400)) return stl_read(d, n, level, name);
  while (i < n && d[i] <= ' ') ++i;
  if (i < n && d[i] == '{' && has(d, n, "\"", 64 + i)) return gltf_read(path, d, n, level, name);
  if (has(d + i, n - i, "solid", 1) && has(d, n, "facet", 2000)) return stl_read(d, n, level, name);
  if (i < n && ((d[i] >= '0' && d[i] <= '9')) && has(d, n, "SECTION", 2000)) return dxf_read(d, n, level, name);
  return not_mine;
}

/* ==== out ==== */

struct Part { char name[24]; u32 rgb; int p0, np, t0, nt, fade; };
struct All { struct Grow g; struct Part *part; int n, room; }; /* everything in the world as triangles; the corners count from the first point of all */
static const char *gather(struct All *a, int up) { /* up: z goes up there */
  const struct Obj *k;
  static const struct All none;
  *a = none;
  scene_eval(now3);
  for (k = world; k; k = obj_walk((struct Obj *)k, world)) {
    struct Tris t;
    struct Part *p;
    int i, ok;
    if (!IS_SOLID(k->type) || k->flags & F_GHOST) continue;
    if (!tris_of(k, &t, 1)) return no_memory;
    ok = more((void **)&a->part, &a->room, a->n + 1, sizeof(*a->part)) && more((void **)&a->g.p, &a->g.rp, a->g.np + t.np, sizeof(struct V)) && more((void **)&a->g.t, &a->g.rt, a->g.nt + t.nt, 12);
    if (ok && t.nt) {
      p = &a->part[a->n++];
      str_add(p->name, k->name);
      p->rgb = k->nrgb, p->fade = k->nfade, p->p0 = a->g.np, p->np = t.np, p->t0 = a->g.nt, p->nt = t.nt;
      for (i = 0; i < t.np; ++i) {
        const struct V v = point(&k->at, t.p[i]);
        a->g.p[a->g.np++] = up ? v3(v.x, -v.z, v.y) : v;
      }
      for (i = 0; i < t.nt * 3; ++i) a->g.t[a->g.nt * 3 + i] = p->p0 + t.t[i];
      a->g.nt += t.nt;
    }
    tris_free(&t);
    if (!ok) return no_memory;
    if (progress && !progress("Object", a->n, a->n)) return "Stopped.";
  }
  return a->n ? 0 : "There are no surfaces to save.";
}
static const char *all_done(struct All *a, struct Out *o, const char *e, const char *name) {
  grow_free(&a->g), mem_put(a->part);
  if (e) {
    mem_put(o->p);
    return e;
  }
  return out_file(o, name);
}
static u32 bits(float v) {
  u32 x;
  copy_mem(&x, &v, 4);
  return x;
}
static void wl16(struct Out *o, u32 v) { w8(o, v & 255), w8(o, v >> 8 & 255); }
static void wl32(struct Out *o, u32 v) { w32(o, v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24); }
static void wlf(struct Out *o, float v) { wl32(o, bits(v)); }
static void wf(struct Out *o, float v) { w32(o, bits(v)); }
static void patch_l32(struct Out *o, u32 at, u32 v) { patch32(o, at, v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24); }
static void out_num(struct Out *o, int v) {
  char b[16];
  str_num(b, v), out_str(o, b);
}
static void out_float(struct Out *o, float v) {
  char b[40];
  str_float(b, v, 5), out_str(o, b);
}
static void out_point(struct Out *o, struct V p) { out_float(o, p.x), out_str(o, " "), out_float(o, p.y), out_str(o, " "), out_float(o, p.z); }

static const char *stl_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 1);
  int i, j, k;
  if (!e) {
    out_str(&o, "Nyx3D");
    while (o.n < 80 && !o.bad) w8(&o, 0);
    wl32(&o, (u32)a.g.nt);
    for (k = 0; k < a.n && !o.bad; ++k)
      for (i = a.part[k].t0; i < a.part[k].t0 + a.part[k].nt; ++i) {
        const struct V *p = a.g.p;
        const int *t = a.g.t + i * 3;
        const struct V n = unit(vcross(vsub(p[t[1]], p[t[0]]), vsub(p[t[2]], p[t[0]])));
        const u32 c = a.part[k].rgb;
        wlf(&o, n.x), wlf(&o, n.y), wlf(&o, n.z);
        for (j = 0; j < 3; ++j) wlf(&o, p[t[j]].x), wlf(&o, p[t[j]].y), wlf(&o, p[t[j]].z);
        wl16(&o, 0x8000 | (c >> 19 & 31) << 10 | (c >> 11 & 31) << 5 | (c >> 3 & 31));
      }
  }
  return all_done(&a, &o, e, name);
}
static const char *ply_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 0);
  int i, k;
  if (!e) {
    out_str(&o, "ply\nformat binary_little_endian 1.0\ncomment Nyx3D\nelement vertex "), out_num(&o, a.g.np);
    out_str(&o, "\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nelement face "), out_num(&o, a.g.nt);
    out_str(&o, "\nproperty list uchar int vertex_indices\nend_header\n");
    for (k = 0; k < a.n && !o.bad; ++k)
      for (i = a.part[k].p0; i < a.part[k].p0 + a.part[k].np; ++i) {
        const u32 c = a.part[k].rgb;
        wlf(&o, a.g.p[i].x), wlf(&o, a.g.p[i].y), wlf(&o, a.g.p[i].z), w8(&o, c >> 16 & 255), w8(&o, c >> 8 & 255), w8(&o, c & 255);
      }
    for (i = 0; i < a.g.nt && !o.bad; ++i) w8(&o, 3), wl32(&o, (u32)a.g.t[i * 3]), wl32(&o, (u32)a.g.t[i * 3 + 1]), wl32(&o, (u32)a.g.t[i * 3 + 2]);
  }
  return all_done(&a, &o, e, name);
}
static const char *geo_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 1);
  int i, j, k;
  if (!e) {
    out_str(&o, "3DG1\n"), out_num(&o, a.g.np), out_str(&o, "\n");
    for (i = 0; i < a.g.np && !o.bad; ++i) out_point(&o, a.g.p[i]), out_str(&o, "\n");
    for (k = 0; k < a.n && !o.bad; ++k) {
      int best = 7, was = 0x7FFFFFFF;
      for (i = 0; i < 16; ++i) { /* the nearest of its colours */
        int s = 0;
        for (j = 0; j < 24; j += 8) { const int x = (int)(geo_colours[i] >> j & 255) - (int)(a.part[k].rgb >> j & 255); s += x * x; }
        if (s < was) was = s, best = i;
      }
      for (i = a.part[k].t0; i < a.part[k].t0 + a.part[k].nt; ++i) {
        out_str(&o, "3");
        for (j = 0; j < 3; ++j) out_str(&o, " "), out_num(&o, a.g.t[i * 3 + j]);
        out_str(&o, " "), out_num(&o, best), out_str(&o, "\n");
      }
    }
  }
  return all_done(&a, &o, e, name);
}
static const char *wrl_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 0);
  int i, j, k;
  if (!e) {
    out_str(&o, "#VRML V2.0 utf8\n# Nyx3D\n");
    for (k = 0; k < a.n && !o.bad; ++k) {
      const struct Part *p = &a.part[k];
      out_str(&o, "DEF o"), out_num(&o, k + 1), out_str(&o, "_");
      for (i = 0; p->name[i]; ++i) w8(&o, (p->name[i] | 32) >= 'a' && (p->name[i] | 32) <= 'z' ? (u8)p->name[i] : p->name[i] >= '0' && p->name[i] <= '9' ? (u8)p->name[i] : '_');
      out_str(&o, " Shape {\n appearance Appearance { material Material { diffuseColor ");
      out_point(&o, v3((float)(p->rgb >> 16 & 255) / 255, (float)(p->rgb >> 8 & 255) / 255, (float)(p->rgb & 255) / 255));
      if (p->fade) out_str(&o, " transparency "), out_float(&o, (float)p->fade / 255);
      out_str(&o, " } }\n geometry IndexedFaceSet {\n  solid FALSE\n  coord Coordinate { point [\n");
      for (i = 0; i < p->np && !o.bad; ++i) out_point(&o, a.g.p[p->p0 + i]), out_str(&o, ",\n");
      out_str(&o, "  ] }\n  coordIndex [\n");
      for (i = p->t0; i < p->t0 + p->nt && !o.bad; ++i) {
        for (j = 0; j < 3; ++j) out_num(&o, a.g.t[i * 3 + j] - p->p0), out_str(&o, " ");
        out_str(&o, "-1,\n");
      }
      out_str(&o, "  ]\n }\n}\n");
    }
  }
  return all_done(&a, &o, e, name);
}
static const char *glb_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0}, b = {0, 0, 0, 0};
  const char *e = gather(&a, 0);
  int i, j, k;
  u32 at;
  if (!e) {
    u32 from = 0;
    wl32(&o, 0x46546C67), wl32(&o, 2), wl32(&o, 0), wl32(&o, 0), wl32(&o, 0x4E4F534A);
    out_str(&o, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Nyx3D\"},\"scene\":0,\"scenes\":[{\"nodes\":[");
    for (k = 0; k < a.n; ++k) out_str(&o, k ? "," : ""), out_num(&o, k);
    out_str(&o, "]}],\"nodes\":[");
    for (k = 0; k < a.n; ++k) {
      out_str(&o, k ? ",{\"name\":\"" : "{\"name\":\"");
      for (i = 0; a.part[k].name[i]; ++i) w8(&o, a.part[k].name[i] >= ' ' && a.part[k].name[i] < 127 && a.part[k].name[i] != '"' && a.part[k].name[i] != '\\' ? (u8)a.part[k].name[i] : '_');
      out_str(&o, "\",\"mesh\":"), out_num(&o, k), out_str(&o, "}");
    }
    out_str(&o, "],\"meshes\":[");
    for (k = 0; k < a.n; ++k) out_str(&o, k ? ",{\"primitives\":[{\"attributes\":{\"POSITION\":" : "{\"primitives\":[{\"attributes\":{\"POSITION\":"), out_num(&o, k * 2), out_str(&o, "},\"indices\":"), out_num(&o, k * 2 + 1), out_str(&o, ",\"material\":"), out_num(&o, k), out_str(&o, "}]}");
    out_str(&o, "],\"materials\":[");
    for (k = 0; k < a.n; ++k) {
      out_str(&o, k ? ",{\"doubleSided\":true," : "{\"doubleSided\":true,");
      if (a.part[k].fade) out_str(&o, "\"alphaMode\":\"BLEND\",");
      out_str(&o, "\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"roughnessFactor\":0.6,\"baseColorFactor\":[");
      for (j = 16; j >= 0; j -= 8) out_float(&o, fpow((float)(a.part[k].rgb >> j & 255) / 255, 2.2f)), out_str(&o, ",");
      out_float(&o, 1 - (float)a.part[k].fade / 255), out_str(&o, "]}}");
    }
    out_str(&o, "],\"accessors\":[");
    for (k = 0; k < a.n; ++k) {
      struct V lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
      for (i = a.part[k].p0; i < a.part[k].p0 + a.part[k].np; ++i) {
        const struct V p = a.g.p[i];
        lo = v3(MIN(lo.x, p.x), MIN(lo.y, p.y), MIN(lo.z, p.z)), hi = v3(MAX(hi.x, p.x), MAX(hi.y, p.y), MAX(hi.z, p.z));
        wlf(&b, p.x), wlf(&b, p.y), wlf(&b, p.z);
      }
      for (i = a.part[k].t0 * 3; i < (a.part[k].t0 + a.part[k].nt) * 3; ++i) wl32(&b, (u32)(a.g.t[i] - a.part[k].p0));
      out_str(&o, k ? ",{\"bufferView\":" : "{\"bufferView\":"), out_num(&o, k * 2), out_str(&o, ",\"componentType\":5126,\"type\":\"VEC3\",\"count\":"), out_num(&o, a.part[k].np);
      out_str(&o, ",\"min\":["), out_float(&o, lo.x), out_str(&o, ","), out_float(&o, lo.y), out_str(&o, ","), out_float(&o, lo.z);
      out_str(&o, "],\"max\":["), out_float(&o, hi.x), out_str(&o, ","), out_float(&o, hi.y), out_str(&o, ","), out_float(&o, hi.z);
      out_str(&o, "]},{\"bufferView\":"), out_num(&o, k * 2 + 1), out_str(&o, ",\"componentType\":5125,\"type\":\"SCALAR\",\"count\":"), out_num(&o, a.part[k].nt * 3), out_str(&o, "}");
    }
    out_str(&o, "],\"bufferViews\":[");
    for (k = 0; k < a.n; ++k) {
      out_str(&o, k ? ",{\"buffer\":0,\"target\":34962,\"byteOffset\":" : "{\"buffer\":0,\"target\":34962,\"byteOffset\":"), out_num(&o, (int)from), out_str(&o, ",\"byteLength\":"), out_num(&o, a.part[k].np * 12);
      from += (u32)a.part[k].np * 12;
      out_str(&o, "},{\"buffer\":0,\"target\":34963,\"byteOffset\":"), out_num(&o, (int)from), out_str(&o, ",\"byteLength\":"), out_num(&o, a.part[k].nt * 12), out_str(&o, "}");
      from += (u32)a.part[k].nt * 12;
    }
    out_str(&o, "],\"buffers\":[{\"byteLength\":"), out_num(&o, (int)from), out_str(&o, "}]}");
    while (o.n & 3 && !o.bad) w8(&o, ' ');
    patch_l32(&o, 12, o.n - 20);
    at = o.n;
    wl32(&o, b.n), wl32(&o, 0x004E4942);
    if (b.bad || !grow(&o, b.n)) o.bad = 1;
    else copy_mem(o.p + o.n, b.p, b.n), o.n += b.n;
    (void)at;
    patch_l32(&o, 8, o.n);
  }
  mem_put(b.p);
  return all_done(&a, &o, e, name);
}
static u32 tag(struct Out *o, u32 id) { return w32(o, id), w32(o, 0), o->n; }
static void tag_end(struct Out *o, u32 at) {
  patch32(o, at - 4, o->n - at);
  if (o->n & 1) w8(o, 0);
}
static void surf_name(struct Out *o, u32 rgb) { /* each colour is a surface */
  char b[12];
  out_str(o, "c"), str_hex(b, rgb, 6), out_str(o, b), w8(o, 0);
  if (o->n & 1) w8(o, 0);
}
static const char *lwo_save(const char *name) { /* LWOB, which every LightWave reads; LWO2 when there are too many points for it */
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 0);
  int i, j, k, two;
  u32 form, at;
  if (!e) {
    int *surf = mem_get((u32)a.n * 4 + 4), ns = 0; /* the number of its surface, and for that the first part with it */
    two = a.g.np > 65000;
    form = tag(&o, ID('F', 'O', 'R', 'M')), w32(&o, two ? ID('L', 'W', 'O', '2') : ID('L', 'W', 'O', 'B'));
    if (!surf) o.bad = 1;
    else {
      at = tag(&o, two ? ID('T', 'A', 'G', 'S') : ID('S', 'R', 'F', 'S'));
      for (k = 0; k < a.n; ++k) {
        for (j = 0; j < k && a.part[j].rgb != a.part[k].rgb; ++j) {}
        if (j < k) surf[k] = surf[j];
        else surf[k] = ns++, surf_name(&o, a.part[k].rgb);
      }
      tag_end(&o, at);
      if (two) at = tag(&o, ID('L', 'A', 'Y', 'R')), w32(&o, 0), w32(&o, 0), w32(&o, 0), w32(&o, 0), w16(&o, 0), tag_end(&o, at);
      at = tag(&o, ID('P', 'N', 'T', 'S'));
      for (i = 0; i < a.g.np && !o.bad; ++i) wf(&o, a.g.p[i].x), wf(&o, a.g.p[i].y), wf(&o, -a.g.p[i].z);
      tag_end(&o, at);
      at = tag(&o, ID('P', 'O', 'L', 'S'));
      if (two) w32(&o, ID('F', 'A', 'C', 'E'));
      for (k = 0; k < a.n; ++k)
        for (i = a.part[k].t0; i < a.part[k].t0 + a.part[k].nt && !o.bad; ++i) {
          w16(&o, 3);
          for (j = 2; j >= 0; --j) {
            const u32 v = (u32)a.g.t[i * 3 + j];
            if (v >= 0xFF00) w32(&o, v | 0xFF000000u);
            else w16(&o, v);
          }
          if (!two) w16(&o, (u32)surf[k] + 1);
        }
      tag_end(&o, at);
      if (two) {
        at = tag(&o, ID('P', 'T', 'A', 'G')), w32(&o, ID('S', 'U', 'R', 'F'));
        for (k = 0; k < a.n; ++k)
          for (i = a.part[k].t0; i < a.part[k].t0 + a.part[k].nt && !o.bad; ++i) {
            if (i >= 0xFF00) w32(&o, (u32)i | 0xFF000000u);
            else w16(&o, (u32)i);
            w16(&o, (u32)surf[k]);
          }
        tag_end(&o, at);
      }
      for (k = ns = 0; k < a.n; ++k) {
        const u32 c = a.part[k].rgb;
        if (surf[k] != ns) continue;
        ++ns;
        at = tag(&o, ID('S', 'U', 'R', 'F')), surf_name(&o, c);
        if (two) w16(&o, 0), w32(&o, ID('C', 'O', 'L', 'R')), w16(&o, 14), wf(&o, (float)(c >> 16 & 255) / 255), wf(&o, (float)(c >> 8 & 255) / 255), wf(&o, (float)(c & 255) / 255), w16(&o, 0);
        else w32(&o, ID('C', 'O', 'L', 'R')), w16(&o, 4), w32(&o, c << 8);
        tag_end(&o, at);
      }
    }
    tag_end(&o, form);
    mem_put(surf);
  }
  return all_done(&a, &o, e, name);
}

/* Formats with numbers of 16 bits: a part with more points than that goes in several pieces. */
struct Piece { int *p, np, t0, nt; int *at; }; /* p: the points of it; at: for each point of the part its number in the piece plus 1 */
static int piece_next(const struct All *a, const struct Part *part, struct Piece *w, int limit) { /* 0: that was all */
  int i, j;
  if (!w->p) {
    w->p = mem_get((u32)part->np * 4 + 4), w->at = mem_get((u32)part->np * 4 + 4);
    w->t0 = part->t0, w->nt = 0;
    if (!w->p || !w->at) return 0;
  }
  for (i = 0; i < w->np; ++i) w->at[w->p[i]] = 0;
  w->t0 += w->nt, w->nt = w->np = 0;
  for (i = w->t0; i < part->t0 + part->nt && w->np + 3 <= limit && w->nt < limit; ++i, ++w->nt)
    for (j = 0; j < 3; ++j) {
      const int v = a->g.t[i * 3 + j] - part->p0;
      if (!w->at[v]) w->p[w->np++] = v, w->at[v] = w->np;
    }
  return w->nt;
}
static u32 tds(struct Out *o, u32 id) { return wl16(o, id), wl32(o, 0), o->n; }
static void tds_end(struct Out *o, u32 at) { patch_l32(o, at - 4, o->n - at + 6); }
static const char *tds_save(const char *name) {
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 1);
  int i, j, k, count = 0;
  u32 all, ed, x, y, z;
  if (!e) {
    all = tds(&o, 0x4D4D), x = tds(&o, 0x0002), wl32(&o, 3), tds_end(&o, x);
    ed = tds(&o, 0x3D3D), x = tds(&o, 0x3D3E), wl32(&o, 3), tds_end(&o, x);
    for (k = 0; k < a.n && !o.bad; ++k) {
      const u32 c = a.part[k].rgb;
      for (j = 0; j < k && a.part[j].rgb != c; ++j) {}
      if (j < k) continue;
      x = tds(&o, 0xAFFF), y = tds(&o, 0xA000), surf_name(&o, c);
      o.n = y + 8, tds_end(&o, y); /* cRRGGBB and one zero, without the even length */
      y = tds(&o, 0xA020), z = tds(&o, 0x0011), w8(&o, c >> 16 & 255), w8(&o, c >> 8 & 255), w8(&o, c & 255), tds_end(&o, z), tds_end(&o, y);
      tds_end(&o, x);
    }
    for (k = 0; k < a.n && !o.bad; ++k) {
      struct Piece w = {0, 0, 0, 0, 0};
      while (piece_next(&a, &a.part[k], &w, 65535) && !o.bad) {
        char b[16], *q;
        x = tds(&o, 0x4000);
        q = str_num(b, ++count), q[0] = '_';
        for (i = 0; a.part[k].name[i] && q + 1 + i < b + 10; ++i) q[1 + i] = a.part[k].name[i]; /* ten letters, and no two the same */
        q[1 + i] = 0;
        out_str(&o, b), w8(&o, 0);
        y = tds(&o, 0x4100), z = tds(&o, 0x4110), wl16(&o, (u32)w.np);
        for (i = 0; i < w.np; ++i) { const struct V p = a.g.p[a.part[k].p0 + w.p[i]]; wlf(&o, p.x), wlf(&o, p.y), wlf(&o, p.z); }
        tds_end(&o, z), z = tds(&o, 0x4120), wl16(&o, (u32)w.nt);
        for (i = w.t0; i < w.t0 + w.nt && !o.bad; ++i) {
          for (j = 0; j < 3; ++j) wl16(&o, (u32)w.at[a.g.t[i * 3 + j] - a.part[k].p0] - 1);
          wl16(&o, 7);
        }
        {
          const u32 m = tds(&o, 0x4130);
          surf_name(&o, a.part[k].rgb), o.n = m + 8;
          wl16(&o, (u32)w.nt);
          for (i = 0; i < w.nt; ++i) wl16(&o, (u32)i);
          tds_end(&o, m);
        }
        tds_end(&o, z), tds_end(&o, y), tds_end(&o, x);
      }
      if (!w.p || !w.at) o.bad = 1;
      mem_put(w.p), mem_put(w.at);
    }
    tds_end(&o, ed), tds_end(&o, all);
  }
  return all_done(&a, &o, e, name);
}
static void w_fract(struct Out *o, float v) { w32(o, (u32)(int)(clampf(v, -32767, 32767) * 65536)); }
static const char *iob_save(const char *name) { /* Imagine: triangles by their edges */
  struct All a;
  struct Out o = {0, 0, 0, 0};
  const char *e = gather(&a, 1);
  int i, j, k;
  u32 form, x, y, z;
  if (!e) {
    form = tag(&o, ID('F', 'O', 'R', 'M')), w32(&o, ID('T', 'D', 'D', 'D'));
    for (k = 0; k < a.n && !o.bad; ++k) {
      struct Piece w = {0, 0, 0, 0, 0};
      const u32 c = a.part[k].rgb;
      while (piece_next(&a, &a.part[k], &w, 21000) && !o.bad) {
        struct V lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f), mid;
        const int nt = w.nt, slots = 65536 * 2;
        int ne = 0, *table = mem_get((u32)slots * 8), *edge = mem_get((u32)nt * 24 + 8);
        if (!table || !edge) {
          mem_put(table), mem_put(edge), o.bad = 1;
          break;
        }
        for (i = 0; i < w.np; ++i) { const struct V p = a.g.p[a.part[k].p0 + w.p[i]]; lo = v3(MIN(lo.x, p.x), MIN(lo.y, p.y), MIN(lo.z, p.z)), hi = v3(MAX(hi.x, p.x), MAX(hi.y, p.y), MAX(hi.z, p.z)); }
        mid = vmix(lo, hi, 0.5f);
        x = tag(&o, ID('O', 'B', 'J', ' ')), y = tag(&o, ID('D', 'E', 'S', 'C'));
        z = tag(&o, ID('N', 'A', 'M', 'E'));
        for (i = 0; i < 18; ++i) w8(&o, i < 17 && i < str_len(a.part[k].name) ? (u8)a.part[k].name[i] : 0);
        tag_end(&o, z);
        z = tag(&o, ID('S', 'H', 'A', 'P')), w16(&o, 2), w16(&o, 0), tag_end(&o, z);
        z = tag(&o, ID('P', 'O', 'S', 'I')), w_fract(&o, mid.x), w_fract(&o, mid.y), w_fract(&o, mid.z), tag_end(&o, z);
        z = tag(&o, ID('A', 'X', 'I', 'S'));
        for (i = 0; i < 9; ++i) w_fract(&o, i % 4 ? 0 : 1);
        tag_end(&o, z);
        z = tag(&o, ID('S', 'I', 'Z', 'E')), w_fract(&o, (hi.x - lo.x) / 2), w_fract(&o, (hi.y - lo.y) / 2), w_fract(&o, (hi.z - lo.z) / 2), tag_end(&o, z);
        z = tag(&o, ID('P', 'N', 'T', 'S')), w16(&o, (u32)w.np);
        for (i = 0; i < w.np; ++i) { const struct V p = vsub(a.g.p[a.part[k].p0 + w.p[i]], mid); w_fract(&o, p.x), w_fract(&o, p.y), w_fract(&o, p.z); }
        tag_end(&o, z);
        z = tag(&o, ID('E', 'D', 'G', 'E')), w16(&o, 0);
        for (i = 0; i < nt; ++i)
          for (j = 0; j < 3; ++j) {
            const u32 p = (u32)w.at[a.g.t[(w.t0 + i) * 3 + j] - a.part[k].p0] - 1, q = (u32)w.at[a.g.t[(w.t0 + i) * 3 + (j + 1) % 3] - a.part[k].p0] - 1;
            const u32 key = MIN(p, q) << 16 | MAX(p, q);
            u32 h = key * 0x9E3779B1u >> 15;
            while (table[h * 2 + 1] && (u32)table[h * 2] != key) h = (h + 1) & (u32)(slots - 1);
            if (!table[h * 2 + 1]) table[h * 2] = (int)key, table[h * 2 + 1] = ++ne, w16(&o, key >> 16), w16(&o, key & 0xFFFF);
            edge[i * 3 + j] = table[h * 2 + 1] - 1;
          }
        if (!o.bad) o.p[z] = (u8)(ne >> 8), o.p[z + 1] = (u8)ne;
        tag_end(&o, z);
        z = tag(&o, ID('F', 'A', 'C', 'E')), w16(&o, (u32)nt);
        for (i = 0; i < nt * 3; ++i) w16(&o, (u32)edge[i]);
        tag_end(&o, z);
        mem_put(table), mem_put(edge);
        z = tag(&o, ID('C', 'O', 'L', 'R')), w32(&o, c), tag_end(&o, z);
        for (j = 0; j < 3; ++j) { /* each face: its colour, what it mirrors, what it lets through */
          z = tag(&o, j == 0 ? ID('C', 'L', 'S', 'T') : j == 1 ? ID('R', 'L', 'S', 'T') : ID('T', 'L', 'S', 'T')), w16(&o, (u32)nt);
          for (i = 0; i < nt && !o.bad; ++i) {
            const u32 v = j == 0 ? c : j == 1 ? 0 : (u32)a.part[k].fade * 0x010101u;
            w8(&o, v >> 16 & 255), w8(&o, v >> 8 & 255), w8(&o, v & 255);
          }
          tag_end(&o, z);
        }
        tag_end(&o, y), y = tag(&o, ID('T', 'O', 'B', 'J')), tag_end(&o, y), tag_end(&o, x);
      }
      if (!w.p || !w.at) o.bad = 1;
      mem_put(w.p), mem_put(w.at);
    }
    tag_end(&o, form);
  }
  return all_done(&a, &o, e, name);
}

const struct Form3 forms3[NFORMS3] = {
    {"Wavefront OBJ", ".obj", obj_save}, {"3D Studio 3DS", ".3ds", tds_save}, {"glTF (GLB)", ".glb", glb_save}, {"STL for 3D printers", ".stl", stl_save}, {"PLY", ".ply", ply_save},
    {"AutoCAD DXF", ".dxf", dxf_save}, {"VRML", ".wrl", wrl_save}, {"LightWave LWO", ".lwo", lwo_save}, {"Imagine IOB", ".iob", iob_save}, {"Videoscape GEO", ".geo", geo_save},
};
const char *model_save(const char *name) { /* the ending says what it will be */
  const int n = str_len(name);
  int i, k;
  for (i = 0; i < NFORMS3; ++i) {
    const int m = str_len(forms3[i].ending);
    for (k = 0; k < m && n > m && (name[n - m + k] | 32) == (forms3[i].ending[k] | 32); ++k) {}
    if (k == m) return forms3[i].save(name);
  }
  return "The ending of the name does not say which format it should be.";
}
