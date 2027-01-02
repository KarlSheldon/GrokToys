/* The tree of objects, what each kind looks like, changes, undo. */
#include "n3d.h"

const char *const type_names[NTYPES] = {"level", "rectangle", "disc", "polygon", "box", "prism", "pyramid", "ball", "tube", "cone", "hyperboloid", "mesh", "triangles",
                                        "light", "camera", "mapping", "curve", "axis", "offset", "frame", "bones", "method", "key"};
struct Obj *world, *here;
int scene_changed;

/* ---- the tree ---- */

struct Obj *obj_new(int type, const char *name) {
  struct Obj *o = mem_get(sizeof(*o));
  int i;
  if (!o) return 0;
  o->type = (u8)type;
  o->rgb = o->nrgb = 0xC0C0C0;
  o->m = o->now = o->at = o->by = same;
  for (i = 0; i < 23 && name && name[i]; ++i) o->name[i] = name[i];
  if (!name) str_add(o->name, type_names[type]);
  return o;
}
int obj_points(struct Obj *o, int nu, int nv) {
  struct V *p;
  float *w;
  u8 *mark;
  const int n = nu * nv, per = o->type == T_BONES ? BONE_W : 1;
  p = mem_get((u32)n * sizeof(*p) + 1);
  w = mem_get((u32)(n * per) * sizeof(*w) + 1);
  mark = mem_get((u32)n + 1);
  if (!p || !w || !mark) {
    mem_put(p), mem_put(w), mem_put(mark);
    return 0;
  }
  if (o->q_own) mem_put(o->q);
  mem_put(o->p), mem_put(o->w), mem_put(o->mark);
  o->p = o->q = p, o->w = w, o->mark = mark;
  o->q_own = 0;
  o->nu = nu, o->nv = nv;
  return 1;
}
static void drop(struct Obj *o) {
  if (o->q_own) mem_put(o->q);
  mem_put(o->p), mem_put(o->w), mem_put(o->mark), mem_put(o->tri);
  mem_put(o);
}
void obj_free(struct Obj *o) {
  struct Obj *c, *n;
  if (!o) return;
  for (c = o->sub; c; c = n) {
    n = c->next;
    obj_free(c);
  }
  drop(o);
}
struct Obj *obj_copy(const struct Obj *o) {
  struct Obj *r = mem_get(sizeof(*r));
  const struct Obj *c;
  const int n = o->nu * o->nv, per = o->type == T_BONES ? BONE_W : 1;
  if (!r) return 0;
  *r = *o;
  r->up = r->sub = r->next = 0;
  r->p = r->q = 0, r->w = 0, r->mark = 0, r->tri = 0;
  r->q_own = r->sel = 0;
  if (n) {
    if (!obj_points(r, o->nu, o->nv)) goto bad;
    copy_mem(r->p, o->p, (u32)n * sizeof(*r->p));
    copy_mem(r->w, o->w, (u32)(n * per) * sizeof(*r->w));
  }
  if (o->ntri) {
    if (!(r->tri = mem_get((u32)o->ntri * 12))) goto bad;
    copy_mem(r->tri, o->tri, (u32)o->ntri * 12);
  }
  for (c = o->sub; c; c = c->next) {
    struct Obj *k = obj_copy(c);
    if (!k) goto bad;
    obj_add(r, k);
  }
  return r;
bad:
  obj_free(r);
  return 0;
}
void obj_add(struct Obj *level, struct Obj *o) {
  struct Obj **at = &level->sub;
  while (*at) at = &(*at)->next;
  *at = o;
  o->next = 0;
  o->up = level;
}
void obj_after(struct Obj *before, struct Obj *o) {
  o->next = before->next;
  before->next = o;
  o->up = before->up;
}
void obj_out(struct Obj *o) {
  struct Obj **at = &o->up->sub;
  while (*at != o) at = &(*at)->next;
  *at = o->next;
  o->next = o->up = 0;
}
struct Obj *obj_walk(struct Obj *o, const struct Obj *top) {
  if (o->sub) return o->sub;
  while (o != top && !o->next) o = o->up;
  return o == top ? 0 : o->next;
}
int obj_inside(const struct Obj *o, const struct Obj *level) {
  for (; o; o = o->up)
    if (o == level) return 1;
  return 0;
}
struct Obj *obj_find(struct Obj *top, int type, const char *name) {
  struct Obj *o;
  for (o = top; o; o = obj_walk(o, top))
    if (o != top && (type < 0 || o->type == type) && (!name || str_same(o->name, name))) return o;
  return 0;
}
struct Obj *obj_picked(struct Obj *o) {
  if (!o) o = world->sub;
  else { /* not what is in it */
    while (o != world && !o->next) o = o->up;
    o = o == world ? 0 : o->next;
  }
  while (o && !o->sel) o = obj_walk(o, world);
  return o;
}
int obj_count(void) {
  const struct Obj *o;
  int n = 0;
  for (o = world->sub; o; o = obj_walk((struct Obj *)o, world)) ++n;
  return n;
}
void obj_unpick(void) {
  struct Obj *o;
  for (o = world; o; o = obj_walk(o, world)) o->sel = 0;
}
void obj_rename(struct Obj *o, const char *name) {
  int i;
  for (i = 0; i < 23 && name[i]; ++i) o->name[i] = name[i];
  o->name[i] = 0;
}
void scene_new(void) {
  obj_free(world);
  world = here = obj_new(T_LEVEL, "Scene");
  world->flags |= F_OPEN;
  ++scene_changed;
}

/* ---- changes ---- */

static void move_all(struct Obj *o, const struct M *m) { /* m is for the world without the methods around o */
  struct Obj *c;
  if (o->type == T_KEY) return; /* relative to the pivot */
  o->m = mmul(m, &o->m);
  for (c = o->sub; c; c = c->next) move_all(c, m);
}
void obj_move(struct Obj *o, const struct M *m) {
  struct M back, k, t;
  struct Obj *me = method_around(o, ME_KEYS), *key = !me ? 0 : auto_key ? key_add(me, now3) : key_at(me, now3);
  if (o->type == T_KEY) return;
  if (key && minv(&me->by, &back)) { /* the key for this moment takes it */
    const struct V pivot = obj_cog(me->up);
    k = key_matrix(flat((struct M *)&key->m), pivot);
    t = mmul(m, &me->by);
    t = mmul(&back, &t);
    k = mmul(&t, &k);
    key_split(&k, pivot, flat((struct M *)&key->m));
    return;
  }
  if (!minv(&o->by, &back)) return;
  t = mmul(m, &o->by);
  t = mmul(&back, &t);
  move_all(o, &t);
}
struct V obj_cog(const struct Obj *o) { /* without the methods */
  if (o->type == T_LEVEL && !(o->par[0] == 1)) { /* no pivot has been given */
    struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR);
    const struct Obj *c;
    int n = 0;
    for (c = o->sub; c; c = c->next) {
      struct V p;
      if (c->type == T_METHOD || c->type == T_KEY || c->type == T_MAP || (c->type == T_LEVEL && !c->sub)) continue;
      p = obj_cog(c);
      lo = v3(MIN(lo.x, p.x), MIN(lo.y, p.y), MIN(lo.z, p.z)), hi = v3(MAX(hi.x, p.x), MAX(hi.y, p.y), MAX(hi.z, p.z));
      ++n;
    }
    if (n) return vmix(lo, hi, 0.5f);
  } else if (HAS_POINTS(o->type) && o->nu) {
    struct V sum = v3(0, 0, 0);
    int i;
    const int n = o->nu * o->nv;
    for (i = 0; i < n; ++i) sum = vadd(sum, o->p[i]);
    return point(&o->m, vmul(sum, 1.0f / (float)n));
  } else if (o->type == T_TUBE || o->type == T_CONE || o->type == T_PRISM || o->type == T_PYRAMID) return point(&o->m, v3(0, 0, 0.5f));
  return point(&o->m, v3(0, 0, 0));
}
void obj_bend(struct Obj *o, struct V (*f)(struct V p, const float *k), const float *k) {
  struct Obj *c;
  const int n = o->nu * o->nv;
  int i;
  struct M back;
  if (n && minv(&o->at, &back)) {
    for (i = 0; i < n; ++i) o->p[i] = point(&back, f(point(&o->at, o->p[i]), k));
  } else if (o->type == T_OFFSET || o->type == T_BALL || o->type == T_BOX) { /* only the place */
    const struct V p = point(&o->at, v3(0, 0, 0));
    const struct M m = mmove(vsub(f(p, k), p));
    obj_move(o, &m);
  }
  for (c = o->sub; c; c = c->next) obj_bend(c, f, k);
}

/* ---- curves ---- */

static struct V spline_part(const struct V *p, int n, int i, float f, int closed) { /* uniform cubic B-spline between the knots i and i + 1 */
  struct V r = v3(0, 0, 0);
  float w[4];
  int k;
  const float g = 1 - f;
  w[0] = g * g * g * (1.0f / 6);
  w[1] = (3 * f * f * f - 6 * f * f + 4) * (1.0f / 6);
  w[2] = (3 * g * g * g - 6 * g * g + 4) * (1.0f / 6);
  w[3] = f * f * f * (1.0f / 6);
  for (k = 0; k < 4; ++k) {
    int j = i - 1 + k;
    if (closed) j = (j % n + n) % n;
    else if (j < 0) { /* beyond the ends it goes on straight, so that the curve starts at its first point */
      r = vmad(r, vsub(vmul(p[0], 2), p[n > 1]), w[k]);
      continue;
    } else if (j >= n) {
      r = vmad(r, vsub(vmul(p[n - 1], 2), p[n > 1 ? n - 2 : 0]), w[k]);
      continue;
    }
    r = vmad(r, p[j], w[k]);
  }
  return r;
}
struct V spline_at(const struct V *p, int n, float t, int closed, int spline) {
  const int parts = closed ? n : n - 1;
  int i;
  float f;
  if (n < 2) return n ? p[0] : v3(0, 0, 0);
  f = clampf(t, 0, 1) * (float)parts;
  i = MIN(whole(f), parts - 1);
  f -= (float)i;
  return spline ? spline_part(p, n, i, f, closed) : vmix(p[i], p[(i + 1) % n], f);
}
float curve_time(const struct Obj *c, float t, int ip) {
  const int n = c->nu, parts = c->flags & F_CLOSED ? n : n - 1;
  int i;
  float a, b;
  if (n < 2) return 0;
  for (i = 0; i < parts - 1 && t >= c->w[i + 1]; ++i) {}
  a = c->w[i];
  b = i + 1 < n ? c->w[i + 1] : 1;
  t = b > a ? clampf((t - a) / (b - a), 0, 1) : 1;
  if (ip == IP_STEP) t = t >= 1 ? 1 : 0;
  return ((float)i + t) / (float)parts;
}
struct V curve_at(const struct Obj *c, float t) { return spline_at(c->q, c->nu, t, c->flags & F_CLOSED, c->flags & F_SPLINE); }

/* ---- what is to be seen of an object ---- */

#define ARC 24
static void (*pen)(struct V p, int down);
static const struct M *pen_m;
static void dot(float x, float y, float z, int down) { pen(point(pen_m, v3(x, y, z)), down); }
static void circle(float r, float z) {
  int i;
  for (i = 0; i <= ARC; ++i) dot(r * fcos((float)i * (2 * PI / ARC)), r * fsin((float)i * (2 * PI / ARC)), z, i > 0);
}
static void ray(float x0, float y0, float z0, float x1, float y1, float z1) {
  dot(x0, y0, z0, 0);
  dot(x1, y1, z1, 1);
}
static void curve_wire(const struct Obj *o, const struct V *p, int n, int stride, int closed, int spline, int fine) {
  int i;
  const int parts = closed ? n : n - 1;
  (void)o;
  if (n < 2) return;
  if (!spline) {
    for (i = 0; i <= parts; ++i) pen(point(pen_m, p[(i % n) * stride]), i > 0);
    return;
  }
  {
    struct V row[64], *q = n <= 64 ? row : mem_get((u32)n * sizeof(*q));
    const int steps = MIN(parts * (fine ? 4 : 2), 400);
    if (!q) return;
    for (i = 0; i < n; ++i) q[i] = p[i * stride];
    for (i = 0; i <= steps; ++i) pen(point(pen_m, spline_at(q, n, (float)i / (float)steps, closed, 1)), i > 0);
    if (q != row) mem_put(q);
  }
}
static void box_wire(struct V lo, struct V hi) {
  int i;
  for (i = 0; i < 2; ++i) {
    const float z = i ? hi.z : lo.z;
    dot(lo.x, lo.y, z, 0), dot(hi.x, lo.y, z, 1), dot(hi.x, hi.y, z, 1), dot(lo.x, hi.y, z, 1), dot(lo.x, lo.y, z, 1);
  }
  for (i = 0; i < 4; ++i) {
    const float x = i & 1 ? hi.x : lo.x, y = i & 2 ? hi.y : lo.y;
    ray(x, y, lo.z, x, y, hi.z);
  }
}
void obj_wires(const struct Obj *o, void (*line)(struct V, int), int fine) {
  int i, j;
  const int n = o->nu * o->nv;
  const struct V *p = o->q;
  const float r = o->npar[0];
  pen = line, pen_m = &o->at;
  if (o->flags & F_BOUNDS) {
    struct V lo, hi;
    if (obj_bounds(o, &lo, &hi)) {
      pen_m = &same;
      box_wire(lo, hi);
    }
    return;
  }
  switch (o->type) {
    case T_RECT: dot(-1, -1, 0, 0), dot(1, -1, 0, 1), dot(1, 1, 0, 1), dot(-1, 1, 0, 1), dot(-1, -1, 0, 1); break;
    case T_DISC: circle(1, 0); break;
    case T_BOX: box_wire(v3(-1, -1, -1), v3(1, 1, 1)); break;
    case T_BALL:
      circle(1, 0);
      for (i = 0; i <= ARC; ++i) dot(fcos((float)i * (2 * PI / ARC)), 0, fsin((float)i * (2 * PI / ARC)), i > 0);
      for (i = 0; i <= ARC; ++i) dot(0, fcos((float)i * (2 * PI / ARC)), fsin((float)i * (2 * PI / ARC)), i > 0);
      break;
    case T_TUBE:
    case T_CONE:
      circle(1, 0);
      if (o->type == T_TUBE || r > 0) circle(o->type == T_TUBE ? 1 : r, 1);
      for (i = 0; i < 8; ++i) {
        const float x = fcos((float)i * (PI / 4)), y = fsin((float)i * (PI / 4)), k = o->type == T_TUBE ? 1 : r;
        ray(x, y, 0, x * k, y * k, 1);
      }
      break;
    case T_HYPER:
      for (i = -1; i <= 1; ++i) circle(i ? 1 : r, (float)i);
      for (i = 0; i < 8; ++i)
        for (j = -4; j <= 4; ++j) {
          const float z = (float)j * 0.25f, k = root(r * r + (1 - r * r) * z * z);
          dot(k * fcos((float)i * (PI / 4)), k * fsin((float)i * (PI / 4)), z, j > -4);
        }
      break;
    case T_POLY: curve_wire(o, p, n, 1, 1, 0, fine); break;
    case T_PRISM:
    case T_PYRAMID: {
      const float k = o->type == T_PRISM ? 1 : r;
      for (i = 0; i <= n && n; ++i) dot(p[i % n].x, p[i % n].y, 0, i > 0);
      for (i = 0; i <= n && n && k > 0; ++i) dot(p[i % n].x * k, p[i % n].y * k, 1, i > 0);
      for (i = 0; i < n; ++i) ray(p[i].x, p[i].y, 0, p[i].x * k, p[i].y * k, 1);
      break;
    }
    case T_MESH: {
      const int su = fine ? 1 : (o->nu + 15) / 16, sv = fine ? 1 : (o->nv + 15) / 16;
      for (j = 0; j < o->nv; j += sv) curve_wire(o, p + j * o->nu, o->nu, 1, o->flags & F_CLOSED_U, o->flags & F_SPLINE, fine);
      for (i = 0; i < o->nu; i += su) curve_wire(o, p + i, o->nv, o->nu, o->flags & F_CLOSED_V, o->flags & F_SPLINE, fine);
      break;
    }
    case T_TRIS: {
      const int step = fine ? 1 : (o->ntri + 1499) / 1500;
      for (i = 0; i < o->ntri; i += MAX(step, 1))
        for (j = 0; j < 4; ++j) pen(point(pen_m, p[o->tri[i * 3 + j % 3]]), j > 0);
      break;
    }
    case T_CURVE: curve_wire(o, p, n, 1, o->flags & F_CLOSED, o->flags & F_SPLINE, 1); break;
    case T_AXIS:
    case T_BONES:
      for (i = 0; i < n; ++i) pen(point(pen_m, p[i]), i > 0);
      if (o->type == T_BONES)
        for (i = 0; i + 1 < n; ++i) { /* bones have a thick end */
          const struct V a = point(pen_m, p[i]), d = vsub(point(pen_m, p[i + 1]), a), s = vmul(aside(d), vlen(d) * 0.08f), t = vmul(vcross(unit(d), s), 1), c = vmad(a, d, 0.15f);
          pen(a, 0), pen(vadd(c, s), 1), pen(vadd(a, d), 1), pen(vsub(c, s), 1), pen(a, 1), pen(vadd(c, t), 1), pen(vadd(a, d), 1), pen(vsub(c, t), 1), pen(a, 1);
        }
      else if (n > 1) {
        const struct V b = point(pen_m, p[1]), d = vsub(b, point(pen_m, p[0])), s = vmul(aside(d), vlen(d) * 0.1f);
        pen(vadd(vmad(b, d, -0.2f), s), 0), pen(b, 1), pen(vsub(vmad(b, d, -0.2f), s), 1);
      }
      break;
    case T_OFFSET: ray(-1, 0, 0, 1, 0, 0), ray(0, -1, 0, 0, 1, 0), ray(0, 0, -1, 0, 0, 1); break;
    case T_FRAME: ray(0, 0, 0, 1, 0, 0), ray(0, 0, 0, 0, 1, 0), ray(0, 0, 0, 0, 0, 1), dot(0.9f, 0.05f, 0, 0), dot(1, 0, 0, 1), dot(0.9f, -0.05f, 0, 1); break;
    case T_LIGHT:
      if (n < 2) break;
      if (o->kind != L_POINT) {
        pen(point(pen_m, p[0]), 0);
        pen(point(pen_m, p[1]), 1);
      }
      {
        const struct V c = point(pen_m, p[0]);
        const float s = vlen(vsub(point(pen_m, p[1]), c)) * (o->kind == L_POINT ? 1 : 0.15f);
        for (i = 0; i < 13; ++i) {
          const struct V d = v3((float)(i % 3 - 1), (float)(i / 3 % 3 - 1), (float)(i / 9 - 1));
          pen(vmad(c, d, s * 0.3f), 0), pen(vmad(c, d, s), 1), pen(vmad(c, d, -s * 0.3f), 0), pen(vmad(c, d, -s), 1);
        }
      }
      break;
    case T_CAMERA: {
      struct Eye e;
      if (n < 2) break;
      pen(point(pen_m, p[0]), 0), pen(point(pen_m, p[1]), 1);
      {
        const struct V a = point(pen_m, p[0]), d = vsub(point(pen_m, p[1]), a), z = unit(d), x = fabs1(z.y) > 0.999f ? v3(1, 0, 0) : unit(vcross(z, v3(0, 1, 0))), y = vcross(x, z);
        const float l = vlen(d) * 0.2f, k = l / MAX(r, 0.05f);
        const struct V c = vmad(a, z, l);
        for (i = 0; i < 4; ++i) {
          const struct V q = vmad(vmad(c, x, i == 1 || i == 2 ? k : -k), y, (i >= 2 ? k : -k) * 0.75f), t = vmad(vmad(c, x, i == 0 || i == 1 ? k : -k), y, (i == 1 || i == 2 ? k : -k) * 0.75f);
          pen(a, 0), pen(q, 1), pen(t, 1);
        }
        (void)e;
      }
      break;
    }
    case T_MAP:
      if (o->kind == MAP_FLAT) {
        dot(-1, -1, 0, 0), dot(1, -1, 0, 1), dot(1, 1, 0, 1), dot(-1, 1, 0, 1), dot(-1, -1, 0, 1), dot(1, 1, 0, 1);
        ray(0, 0, 0, 0, 0, 0.3f);
      } else if (o->kind == MAP_DISC) circle(1, 0), ray(0, 0, 0, 1, 0, 0);
      else if (o->kind == MAP_TUBE) circle(1, 0), circle(1, 1), ray(1, 0, 0, 1, 0, 1), ray(-1, 0, 0, -1, 0, 1);
      else if (o->kind == MAP_BALL) {
        circle(1, 0);
        for (i = 0; i <= ARC / 2; ++i) dot(fsin((float)i * (2 * PI / ARC)), 0, fcos((float)i * (2 * PI / ARC)), i > 0);
        ray(0, 0, -1.2f, 0, 0, 1.2f);
      }
      break;
    default: break;
  }
}

static struct V b_lo, b_hi;
static void b_add(struct V p, int down) {
  (void)down;
  b_lo = v3(MIN(b_lo.x, p.x), MIN(b_lo.y, p.y), MIN(b_lo.z, p.z));
  b_hi = v3(MAX(b_hi.x, p.x), MAX(b_hi.y, p.y), MAX(b_hi.z, p.z));
}
static void bounds_in(const struct Obj *o) {
  const struct Obj *c;
  const u32 flags = o->flags;
  int i;
  if (o->type == T_METHOD || o->type == T_KEY || o->type == T_MAP) return;
  if (o->type == T_MESH || o->type == T_TRIS) {
    for (i = 0; i < o->nu * o->nv; ++i) b_add(point(&o->at, o->q[i]), 1);
    return;
  }
  ((struct Obj *)o)->flags &= ~(u32)F_BOUNDS;
  obj_wires(o, b_add, 0);
  ((struct Obj *)o)->flags = flags;
  for (c = o->sub; c; c = c->next) bounds_in(c);
}
int obj_bounds(const struct Obj *o, struct V *lo, struct V *hi) {
  void (*const was)(struct V, int) = pen;
  const struct M *const was_m = pen_m;
  b_lo = v3(FAR, FAR, FAR), b_hi = v3(-FAR, -FAR, -FAR);
  bounds_in(o);
  pen = was, pen_m = was_m;
  *lo = b_lo, *hi = b_hi;
  return b_lo.x <= b_hi.x;
}

/* ---- undo: the whole scene as a file, kept above 4 GB when there is memory ---- */

#define UNDOS 40
static struct Store past[UNDOS];
static int npast, at_past; /* past[at_past..] can be done again */

static int keep(int slot) {
  struct Out o = {0, 0, 0, 0};
  int ok = scene_pack(&o) && store_new(&past[slot], o.n);
  if (ok) store_put(&past[slot], 0, o.p, o.n);
  mem_put(o.p);
  return ok;
}
void undo_mark(void) {
  int i;
  while (npast > at_past) store_drop(&past[--npast]);
  if (npast == UNDOS) {
    store_drop(&past[0]);
    for (i = 1; i < UNDOS; ++i) past[i - 1] = past[i];
    --npast;
  }
  while (!keep(npast)) { /* rather fewer steps than none */
    if (!npast) return;
    store_drop(&past[0]);
    for (i = 1; i < npast; ++i) past[i - 1] = past[i];
    --npast;
  }
  at_past = ++npast;
  ++scene_changed;
}
static const char *bring(int slot) {
  u8 *d = mem_get(past[slot].bytes);
  const char *e;
  if (!d) return no_memory;
  store_take(&past[slot], 0, d, past[slot].bytes);
  e = scene_unpack(d, (int)past[slot].bytes, 0);
  mem_put(d);
  ++scene_changed;
  return e;
}
int undo3(int redo) {
  if (redo) {
    if (at_past + 1 >= npast) return 0;
    if (bring(at_past + 1)) return 0;
    ++at_past;
    return 1;
  }
  if (!at_past) return 0;
  if (at_past == npast) { /* the scene as it is now, to come back to */
    if (npast == UNDOS) {
      int i;
      store_drop(&past[0]);
      for (i = 1; i < UNDOS; ++i) past[i - 1] = past[i];
      --npast, --at_past;
    }
    if (!keep(npast)) return 0;
    ++npast;
  }
  if (bring(at_past - 1)) return 0;
  --at_past;
  return 1;
}
void undo_forget(void) {
  while (npast) store_drop(&past[--npast]);
  at_past = 0;
}
