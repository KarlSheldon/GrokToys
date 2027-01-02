/* Objects and projects of Real 3D 2 (FORM REAL). There is no description of this format; this comes from
 * looking at files that people have made with the program. What is understood:
 *   ROBJ  the tree, one record after another without a gap. Each begins with
 *           16 bytes name, a byte: 1 another one follows on this level, 2 a level, 4 a thing, 8 tags follow,
 *           two zeros, a byte with what it is, 4 bytes flags (1: turned inside out, for booleans, 8: a light), 8 zeros.
 *         A level with the number 1 is what all in it have in common, 2 everything in it. Then comes what is in it.
 *         A thing goes on with a byte, its colour in three, 6 zeros and its numbers as doubles; those with many
 *         points have their number there. Then the tags: a name of four letters, 4 bytes, and for S... the length
 *         of a text and the text, for D... a vector.
 *         With the tag SMAT it is not a surface, but shows how the material of that name lies on its level.
 *   RMTR  a material: 14 bytes, its name in 16, then words: highlight, its brightness, mirror, clear, turbid,
 *         refraction (the other way up), 100, 100, rough, bump; from 350 the name of a picture.
 * Attributes and motion are left out. What is not known is passed over: the next thing that looks like the
 * beginning of a record is taken.
 */
#include "form3.h"

struct Real { const u8 *p, *end; int left, bad; char mat[24]; }; /* mat: from the tag SMAT */

static float real_num(const u8 *p) { /* a double */
  const u32 hi = r32(p), lo = r32(p + 4);
  const int e = (int)(hi >> 20 & 2047) - 1023;
  u32 v;
  float f;
  if (e < -40) return 0;
  if (e > 29) return hi >> 31 ? -1e9f : 1e9f;
  v = (hi & 0x80000000u) | (u32)(e + 127) << 23 | (hi & 0xFFFFF) << 3 | lo >> 29;
  copy_mem(&f, &v, 4);
  return f;
}
static struct V real_vec(const u8 *p) { return v3(real_num(p), real_num(p + 8), real_num(p + 16)); }
static int is_record(const u8 *p, const u8 *end) {
  int i, n = 0;
  if (end - p < 32 || p[16] < 2 || p[16] > 15 || !(p[16] & 2) == !(p[16] & 4) || p[17] || p[18] || !p[19] || p[19] > 0x3F) return 0;
  if (p[16] & 2 && p[19] > 8) return 0;
  while (n < 16 && p[n]) {
    if (p[n] < 32 || (p[n] >= 127 && p[n] < 160)) return 0;
    ++n;
  }
  if (!n || n == 16) return 0;
  for (i = 24; i < 32; ++i)
    if (p[i]) return 0;
  return 1;
}
static int is_tag(const u8 *p, const u8 *end) {
  int i;
  if (end - p < 8) return 0;
  for (i = 0; i < 4; ++i)
    if (!((p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= '0' && p[i] <= '9'))) return 0;
  return r32(p + 4) != 0 && p[4] < 32;
}
static void tags(struct Real *f) { /* passes over them */
  while (is_tag(f->p, f->end)) {
    if (r32(f->p) == r32((const u8 *)"SMAT") && f->end - f->p > 12) {
      int i;
      for (i = 0; i < 23 && f->p + 12 + i < f->end && f->p[12 + i]; ++i) f->mat[i] = (char)f->p[12 + i];
      f->mat[i] = 0;
    }
    const int left = (int)(f->end - f->p), len = f->p[0] != 'S' ? 32 : left >= 12 ? (int)MIN(r32(f->p + 8), 4096u) + 12 : 12;
    f->p += MIN(len, left);
  }
}
static struct Obj *solid(int type, struct M m) {
  struct Obj *o = obj_new(type, 0);
  if (o) o->m = m;
  return o;
}
static struct Obj *flat_shape(const u8 *p, int n, int type, struct V by) { /* T_POLY, T_PRISM: points in a plane */
  struct Obj *o = obj_new(type, 0);
  struct V c = v3(0, 0, 0), x = v3(1, 0, 0), y, z;
  int i;
  if (!o || n < 3 || !obj_points(o, n, 1)) return obj_free(o), (struct Obj *)0;
  for (i = 0; i < n; ++i) o->p[i] = real_vec(p + i * 24);
  for (i = 0; i < n; ++i) c = vadd(c, vcross(vsub(o->p[i], o->p[0]), vsub(o->p[(i + 1) % n], o->p[0])));
  z = unit(c), c = o->p[0];
  for (i = 1; i < n; ++i)
    if (vlen(vsub(o->p[i], c)) > 1e-6f) break;
  if (i < n) x = vsub(o->p[i], c);
  x = unit(vmad(x, z, -vdot(x, z))), y = vcross(z, x);
  for (i = 0; i < n; ++i) { const struct V d = vsub(o->p[i], c); o->p[i] = v3(vdot(d, x), vdot(d, y), 0); }
  o->m = maxes(c, x, y, type == T_PRISM && vlen(by) > 1e-9f ? by : z);
  return o;
}
static struct Obj *block(const struct V *p, int top) { /* four corners below; above four or one */
  static const u8 t8[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
  static const u8 t5[6][3] = {{0, 2, 1}, {0, 3, 2}, {0, 1, 4}, {1, 2, 4}, {2, 3, 4}, {3, 0, 4}};
  struct Obj *o = obj_new(T_TRIS, 0);
  const int nt = top == 4 ? 12 : 6;
  int i;
  if (!o || !obj_points(o, 4 + top, 1) || !(o->tri = mem_get((u32)nt * 12))) return obj_free(o), (struct Obj *)0;
  for (i = 0; i < 4 + top; ++i) o->p[i] = p[i];
  for (i = 0; i < nt * 3; ++i) o->tri[i] = top == 4 ? t8[i / 3][i % 3] : t5[i / 3][i % 3];
  o->ntri = nt;
  return o;
}
static struct Obj *round_cut(struct V c, struct V a, struct V b, struct V up, float h0, float h1, int kind) { /* a closed surface between two heights; kind: of a ball, or a hyperboloid */
  struct V p[16];
  int i;
  struct Obj *o;
  for (i = 0; i < 12; ++i) { /* the edges twice: they stay sharp */
    const float h = h0 + (h1 - h0) * (float)i / 11, r = kind ? root(1 + h * h) : root(1 - h * h);
    p[2 + i] = v3(r, 0, h);
  }
  p[0] = v3(0, 0, h0), p[1] = p[2], p[14] = p[13], p[15] = v3(0, 0, h1);
  o = build_lathe(p, 16, v3(0, 0, 0), v3(0, 0, 1), 24, 2 * PI, 0);
  if (o) o->m = maxes(c, a, b, up);
  return o;
}

static int real_level(struct Real *f, struct Obj *to, int depth);
static int real_one(struct Real *f, struct Obj *to, int depth, int *last, int *inside_out) { /* one record with all in it; 0: no memory or the end */
  const u8 *p = f->p;
  const u8 *const end = f->end;
  const int flags = p[16], type = p[19];
  const u32 rgb = r32(p + 32 > end - 4 ? p : p + 32) & RGB_MASK;
  char name[24] = {0};
  struct Obj *o = 0;
  int i, size = 0, n, known = 1;
  copy_mem(name, p, 16);
  *last = !(flags & 1), *inside_out = (int)(r32(p + 20) & 1);
  if (depth > 60 || --f->left < 0) return 0;
#define VEC(k) real_vec(p + 42 + (k) * 24)
#define NEED(n) do { size = (n); if (end - p < size) return 0; } while (0)
  if (flags & 2) { /* a level */
    struct Obj *l = obj_new(T_LEVEL, name);
    if (!l) return 0;
    obj_add(to, l);
    f->p += 32;
    if (type == 1) l->op = OP_AND;
    if (flags & 8) tags(f);
    return real_level(f, l, depth + 1);
  }
  switch (type) {
    case 0x0A: {
      struct V c, u, v;
      NEED(138);
      c = VEC(0), u = vmul(vsub(VEC(1), c), 0.5f), v = vmul(vsub(VEC(2), c), 0.5f);
      o = solid(T_RECT, maxes(vadd(vadd(c, u), v), u, v, VEC(3)));
      break;
    }
    case 0x0B: {
      struct V c, u, v, w;
      NEED(138);
      c = VEC(0), u = vmul(vsub(VEC(1), c), 0.5f), v = vmul(vsub(VEC(2), c), 0.5f), w = vmul(VEC(3), 0.5f);
      o = solid(T_BOX, maxes(vadd(vadd(vadd(c, u), v), w), u, v, w));
      break;
    }
    case 0x0C:
    case 0x0D: {
      struct V q[8];
      NEED(type == 0x0C ? 138 : 186);
      q[0] = VEC(0), q[1] = VEC(1), q[3] = VEC(2), q[2] = vadd(q[1], vsub(q[3], q[0]));
      q[4] = VEC(3);
      if (type == 0x0D) q[5] = VEC(4), q[7] = VEC(5), q[6] = vadd(q[5], vsub(q[7], q[4]));
      o = block(q, type == 0x0C ? 1 : 4);
      break;
    }
    case 0x0E:
    case 0x0F: {
      const int prism = type == 0x0F, skip = p[20] & 0x10 ? 10 : 0; /* rounded outlines have something before the points */
      NEED(72 + 10);
      n = (int)MIN(r32(p + 40), 100000u);
      NEED(48 + (n + prism) * 24 + skip);
      o = flat_shape(p + 48 + prism * 24 + skip, n, prism ? T_PRISM : T_POLY, prism ? real_vec(p + 48) : v3(0, 0, 0));
      break;
    }
    case 0x12: NEED(156); o = solid(T_DISC, maxes(VEC(0), VEC(1), VEC(2), VEC(3))); break;
    case 0x13:
    case 0x14:
    case 0x15:
    case 0x17:
    case 0x18: {
      struct V c, a, b, up;
      float h0, h1, k;
      NEED(298);
      if (type < 0x17 && r32(p + 20) & 8) goto lamp;
      c = VEC(0), a = VEC(1), b = VEC(2), up = VEC(3), k = MAX(vdot(up, up), 1e-20f);
      h0 = clampf(vdot(vsub(VEC(4), c), up) / k, -1e6f, 1e6f), h1 = clampf(vdot(vsub(VEC(7), c), up) / k, -1e6f, 1e6f);
      if (type == 0x13) o = solid(T_TUBE, maxes(vmad(c, up, h0), a, b, vmul(up, h1 - h0)));
      else if (type >= 0x17) o = round_cut(c, a, b, up, type == 0x18 ? clampf(h0, -1, 1) : h0, type == 0x18 ? clampf(h1, -1, 1) : h1, type == 0x17);
      else { /* the radius grows with the distance from the tip */
        if (type == 0x14) { /* a whole one: one of the planes counts */
          if (fabs1(h0) > 1e4f || fabs1(h0) < 1e-4f) h0 = 0;
          if (fabs1(h1) > 1e4f || fabs1(h1) < 1e-4f) h1 = 0;
          if (h0 == 0 && h1 == 0) h1 = 1;
          if (fabs1(h0) > fabs1(h1)) h1 = 0;
          else h0 = 0;
        }
        {
        const float big = fabs1(h0) > fabs1(h1) ? h0 : h1, small = fabs1(h0) > fabs1(h1) ? h1 : h0;
        o = solid(T_CONE, maxes(vmad(c, up, big), vmul(a, big), vmul(b, big), vmul(up, small - big)));
        if (o) o->par[0] = big * small > 0 ? small / big : 0;
        }
      }
      break;
    }
    case 0x16: NEED(154); o = solid(T_BALL, maxes(VEC(0), VEC(1), VEC(2), VEC(3))); break;
    case 0x1A: {
      int nu, nv;
      NEED(54);
      nu = (int)r32(p + 40), nv = (int)r16(p + 44);
      if (nu < 1 || nv < 1 || nu > 10000 || nv > 10000 || nu * nv > (end - p - 54) / 24) return f->bad = 1, 0;
      NEED(54 + nu * nv * 24);
      o = obj_new(T_MESH, 0);
      if (!o || !obj_points(o, nu, nv)) return obj_free(o), 0;
      for (i = 0; i < nu * nv; ++i) o->p[i] = real_vec(p + 54 + i * 24);
      o->flags = F_SMOOTH | (r16(p + 52) ? F_SPLINE : 0) | (r16(p + 50) & 1 && nu > 2 ? F_CLOSED_U : 0) | (r16(p + 50) & 2 && nv > 2 ? F_CLOSED_V : 0);
      break;
    }
    lamp:
    case 0x21: { /* a place; with flag 8 a light */
      struct V c;
      NEED(type == 0x21 ? 66 : 298);
      if (!(r32(p + 20) & 8)) break;
      c = VEC(0);
      o = obj_new(T_LIGHT, 0);
      if (!o || !obj_points(o, 2, 1)) return obj_free(o), 0;
      o->p[0] = c, o->p[1] = type == 0x21 ? vadd(c, v3(0, 0.3f, 0)) : vadd(c, VEC(3)), o->par[0] = 100;
      if (type != 0x21) o->kind = L_SPOT, o->par[1] = 30;
      break;
    }
    case 0x22: {
      NEED(52);
      n = (int)MIN(r32(p + 40), 100000u);
      NEED(52 + n * 24);
      o = obj_new(T_CURVE, 0);
      if (!o || n < 1 || !obj_points(o, n, 1)) return obj_free(o), 0;
      for (i = 0; i < n; ++i) o->p[i] = real_vec(p + 52 + i * 24), o->w[i] = (float)i / (float)MAX(n - 1, 1);
      break;
    }
    case 0x24: NEED(138); break;
    case 0x25: NEED(66); break;
    case 0x26: NEED(32); break;
    default: NEED(32); known = 0;
  }
  if (!o && ((type >= 0x0A && type <= 0x0D) || (type >= 0x12 && type <= 0x1A)) && known) return 0;
  f->p = p + size, *f->mat = 0;
  if (flags & 8) tags(f);
  if (*f->mat) { /* a mapping, with the same place and shape */
    struct Obj *k = obj_new(T_MAP, f->mat);
    if (!k) return obj_free(o), 0;
    k->kind = !o ? MAP_ALL : o->type == T_RECT ? MAP_FLAT : o->type == T_TUBE ? MAP_TUBE : o->type == T_BALL ? MAP_BALL : o->type == T_DISC ? MAP_DISC : MAP_ALL;
    k->mat = mat_find(f->mat);
    if (o && k->kind != MAP_ALL) k->m = o->m;
    obj_free(o), o = k;
    if (k->mat < 0) obj_free(o), o = 0;
  } else if (o) obj_rename(o, name), o->rgb = o->type == T_LIGHT && !rgb ? 0xFFFFFF : rgb;
  if (o) obj_add(to, o);
  return 1;
}
static int real_level(struct Real *f, struct Obj *to, int depth) { /* all on this level */
  struct Obj *in = 0, *out = 0, *o, *next;
  int ok = 1, last = 0, turned = 0, nin = 0, nout = 0;
  while (ok && !last) {
    struct Obj *was;
    for (was = to->sub; was && was->next; was = was->next) {}
    while (f->p < f->end && !is_record(f->p, f->end)) ++f->p; /* something unknown */
    if (f->p >= f->end) break;
    ok = real_one(f, to, depth, &last, &turned);
    o = was ? was->next : to->sub;
    if (o) o->sel = turned != 0; /* for a moment */
  }
  if (to->op != OP_AND || !to->sub) {
    for (o = to->sub; o; o = o->next) o->sel = 0;
    return ok;
  }
  for (o = to->sub; o; o = next) { /* in common with what is not in something: take that away */
    struct Obj **at = o->sel ? &out : &in, *q;
    next = o->next;
    if (!IS_SOLID(o->type) && o->type != T_LEVEL) continue;
    o->sel ? ++nout : ++nin;
    o->sel = 0;
    obj_out(o), o->next = 0;
    if (!*at) *at = o;
    else {
      for (q = *at; q->next; q = q->next) {}
      q->next = o;
    }
  }
  if (nin > 1 && nout) { /* first what the others have in common */
    struct Obj *l = obj_new(T_LEVEL, "body");
    if (l) {
      l->op = OP_AND;
      for (o = in; o; o = next) next = o->next, o->next = 0, obj_add(l, o);
      in = l, l->next = 0;
    } else ok = 0;
  }
  for (o = in; o; o = next) next = o->next, o->next = 0, obj_add(to, o);
  for (o = out; o; o = next) next = o->next, o->next = 0, obj_add(to, o);
  to->op = nin + nout < 2 ? OP_NONE : nout && nin ? OP_SUB : nout ? OP_NONE : OP_AND;
  return ok;
}

static void real_mat(const char *path, const u8 *p, int n) {
  static const struct Mat none;
  struct Mat m = none;
  int i;
  if (n < 56) return;
  for (i = 0; i < 16; ++i) m.name[i] = (char)p[14 + i];
  if (!*m.name || mat_find(m.name) >= 0) return;
#define W(at) CLAMP((int)(short)r16(p + (at)), 0, 100)
  m.spec = W(30), m.shine = W(32) ? W(32) : m.spec / 2, m.mirror = W(34), m.clear = W(36), m.fog = W(38);
  i = CLAMP((int)r16(p + 40), 25, 100), m.bend = 10000 / i;
  m.freq_x = m.freq_y = 1, m.tex = -1, m.rgb = 0xFFFFFF;
  if (W(48)) m.bum = HB_ROUGH, m.bump = W(48), m.ba = 12;
  if (n > 420 && p[350]) { /* its picture, if it is beside the object */
    char w[72], full[PATH];
    int at = 0, f;
    for (i = 0; i < 71 && p[350 + i]; ++i)
      if (w[i] = (char)p[350 + i], w[i] == '/' || w[i] == ':') at = i + 1;
    w[i] = 0;
    beside(full, path, w + at);
    if ((f = f_open(full, 0)) != 0) {
      f_close(f);
      str_add(m.file, full);
      m.flags = MF_TILE | (r16(p + 50) ? MF_BUMP : MF_COLOUR), m.bump = r16(p + 50) ? 30 : m.bump;
    }
  }
  mat_add(&m);
}
const char *real_read(const char *path, const u8 *d, int n, struct Obj *level) {
  const u8 *p = d + 12, *const end = d + n;
  int ok = 1;
  while (end - p >= 8 && ok) {
    const u32 size = MIN(r32(p + 4), (u32)(end - p - 8));
    if (r32(p) == r32((const u8 *)"RMTR")) real_mat(path, p + 8, (int)size);
    if (r32(p) == r32((const u8 *)"ROBJ")) {
      struct Real f;
      f.p = p + 8, f.end = p + 8 + size, f.left = 100000, f.bad = 0;
      ok = real_level(&f, level, 0);
      if (!ok && level->sub && (f.bad || f.end - f.p < 64)) ok = 1; /* what could be read */
    }
    p += 8 + MIN((size + 1) & ~1u, (u32)(end - p - 8));
  }
  return ok ? 0 : "The file is damaged, or there is not enough memory.";
}
