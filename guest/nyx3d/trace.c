/* The ray tracer. Simple solids stay what they are, freeforms become triangles. A tree of boxes
 * finds what a ray can meet; for rays from the eye the boxes are laid onto the picture instead,
 * which saves most of that work. Levels with a boolean operation go along the whole ray and
 * combine the pieces that are inside. */
#include "n3d.h"

struct Ray { struct V o, d, i; }; /* i: 1 / d */
struct Node { float lo[3], hi[3]; int a; s16 n, axis; }; /* n > 0: the items from a on; else the other half is at a */
struct Tri { struct V a, e1, e2; int c[3]; };
struct Map { const struct Obj *o; struct M inv; const struct Mat *m; };
struct Prim {
  struct Obj *o;
  struct M inv;
  u8 type, clear, noshadow, smooth;
  int map0, nmap;
  float r, g, b, fade, k;
  const struct V *pts;
  int npts;
  struct Tri *tri;
  struct V *n;
  float (*uv)[2];
  struct Node *node;
  int *order, ntri;
};
struct Hit { float t, u, v; const struct Prim *p; int part; };
struct Thing { struct V lo, hi; struct Prim *p; int op, kid, nkid; u8 clear; }; /* p, or a boolean level with kids */
struct Lamp { int kind; struct V p, d; float r, g, b, cos1_, cos2_, fall; const struct Prim *last; struct Obj *o; };

static struct Thing *thing, *kid;
static struct Prim *prim;
static struct Map *map;
static struct Lamp *lamp;
static struct Node *top_node;
static int *top_order;
static int nthing, nkids, nprim, nmap, nlamp, nclear, nendless;
static struct Prim *endless[16];
static struct Hit *pool; /* for the lists of hits in boolean levels */
static int pool_n;
#define POOL 6000
#define HITS 400
long trace_rays;
static float eps = 1e-4f;
static struct V eye_at;
static int is_building_ok;

int trace_prims(void) { return nprim; }

/* ---- trees of boxes ---- */

static const float (*bx)[6]; /* the boxes while a tree is built */
static int grow_tree(struct Node *node, int *order, int from, int n, int room, int leaf) { /* returns how many nodes */
  float lo[3] = {FAR, FAR, FAR}, hi[3] = {-FAR, -FAR, -FAR}, clo[3] = {FAR, FAR, FAR}, chi[3] = {-FAR, -FAR, -FAR}, mid;
  int i, k, axis = 0, a, b, used;
  for (i = from; i < from + n; ++i) {
    const float *q = bx[order[i]];
    for (k = 0; k < 3; ++k) {
      const float c = q[k] + q[k + 3];
      if (q[k] < lo[k]) lo[k] = q[k];
      if (q[k + 3] > hi[k]) hi[k] = q[k + 3];
      if (c < clo[k]) clo[k] = c;
      if (c > chi[k]) chi[k] = c;
    }
  }
  for (k = 0; k < 3; ++k) node->lo[k] = lo[k], node->hi[k] = hi[k];
  for (k = 1; k < 3; ++k)
    if (chi[k] - clo[k] > chi[axis] - clo[axis]) axis = k;
  node->axis = (s16)axis;
  node->a = from, node->n = (s16)n;
  if (n <= leaf || room < 3) return 1;
  mid = (clo[axis] + chi[axis]) * 0.5f;
  for (a = from, b = from + n - 1; a <= b;) {
    const float *q = bx[order[a]];
    if (q[axis] + q[axis + 3] < mid) ++a;
    else k = order[a], order[a] = order[b], order[b--] = k;
  }
  a -= from;
  if (!a || a == n) a = n / 2; /* all in one place */
  node->n = 0;
  used = 1 + grow_tree(node + 1, order, from, a, room - 2, leaf);
  node->a = used;
  return used + grow_tree(node + used, order, from + a, n - a, room - used, leaf);
}
static struct Node *tree_of(const float (*boxes)[6], int n, int **order, int leaf) {
  struct Node *node = mem_get((u32)(2 * n + 1) * sizeof(*node));
  int i;
  *order = mem_get((u32)n * 4 + 4);
  if (!node || !*order) return mem_put(node), (struct Node *)0;
  for (i = 0; i < n; ++i) (*order)[i] = i;
  bx = boxes;
  grow_tree(node, *order, 0, n, 2 * n + 1, leaf);
  return node;
}

static inline int box_hit(const struct Node *b, const struct Ray *r, float far) {
  float t0 = (b->lo[0] - r->o.x) * r->i.x, t1 = (b->hi[0] - r->o.x) * r->i.x, a, c, t;
  if (t0 > t1) t = t0, t0 = t1, t1 = t;
  if (t1 < 0 || t0 > far) return 0;
  a = (b->lo[1] - r->o.y) * r->i.y, c = (b->hi[1] - r->o.y) * r->i.y;
  if (a > c) t = a, a = c, c = t;
  if (a > t0) t0 = a;
  if (c < t1) t1 = c;
  if (t0 > t1 || t1 < 0) return 0;
  a = (b->lo[2] - r->o.z) * r->i.z, c = (b->hi[2] - r->o.z) * r->i.z;
  if (a > c) t = a, a = c, c = t;
  if (a > t0) t0 = a;
  if (c < t1) t1 = c;
  return t0 <= t1 && t1 >= 0 && t0 <= far;
}
static inline float one_over(float v) { return fabs1(v) > 1e-20f ? 1 / v : v < 0 ? -1e20f : 1e20f; }
static struct Ray ray_of(struct V o, struct V d) {
  struct Ray r;
  r.o = o, r.d = d;
  r.i = v3(one_over(d.x), one_over(d.y), one_over(d.z));
  return r;
}

/* ---- where a ray meets a solid ---- */

static inline int tri_hit(const struct Tri *t, const struct Ray *r, struct Hit *h) { /* h->t is the farthest that counts */
  const struct V p = vcross(r->d, t->e2), s = vsub(r->o, t->a);
  const float det = vdot(t->e1, p), u = vdot(s, p);
  struct V q;
  float v, k;
  if (det > 0) {
    if (u < 0 || u > det) return 0;
    q = vcross(s, t->e1), v = vdot(r->d, q);
    if (v < 0 || u + v > det) return 0;
  } else {
    if (det == 0 || u > 0 || u < det) return 0;
    q = vcross(s, t->e1), v = vdot(r->d, q);
    if (v > 0 || u + v < det) return 0;
  }
  k = 1 / det;
  h->t = vdot(t->e2, q) * k, h->u = u * k, h->v = v * k;
  return 1;
}
static int mesh_nearest(const struct Prim *p, const struct Ray *r, float near, struct Hit *best, int any) {
  const struct Node *stack[40], *b = p->node;
  int n = 0, i, found = 0;
  struct Hit h;
  for (;;) {
    if (box_hit(b, r, best->t)) {
      if (b->n) {
        for (i = b->a; i < b->a + b->n; ++i) {
          const int k = p->order[i];
          if (tri_hit(&p->tri[k], r, &h) && h.t > near && h.t < best->t) {
            best->t = h.t, best->u = h.u, best->v = h.v, best->p = p, best->part = k;
            if (any) return 1;
            found = 1;
          }
        }
      } else {
        const float d = b->axis == 0 ? r->d.x : b->axis == 1 ? r->d.y : r->d.z;
        if (n < 39) stack[n++] = d > 0 ? b + b->a : b + 1;
        b = d > 0 ? b + 1 : b + b->a;
        continue;
      }
    }
    if (!n) return found;
    b = stack[--n];
  }
}
static void sort_hits(struct Hit *h, int n) {
  int i, k;
  for (i = 1; i < n; ++i) {
    const struct Hit x = h[i];
    for (k = i; k > 0 && h[k - 1].t > x.t; --k) h[k] = h[k - 1];
    h[k] = x;
  }
}
static int mesh_all(const struct Prim *p, const struct Ray *r, struct Hit *out, int room) { /* also what is behind */
  struct Ray back = *r;
  const struct Node *stack[40], *b;
  int n, i, got = 0, turn_;
  struct Hit h;
  back.d = vmul(r->d, -1), back.i = vmul(r->i, -1);
  for (turn_ = 0; turn_ < 2; ++turn_) {
    const struct Ray *q = turn_ ? &back : r;
    b = p->node, n = 0;
    for (;;) {
      if (box_hit(b, q, FAR)) {
        if (!b->n) {
          if (n < 39) stack[n++] = b + b->a;
          ++b;
          continue;
        }
        for (i = b->a; i < b->a + b->n && got < room; ++i) {
          const int k = p->order[i];
          if (!tri_hit(&p->tri[k], q, &h) || (turn_ ? h.t <= 0 : h.t < 0)) continue;
          h.p = p, h.part = k;
          if (turn_) h.t = -h.t;
          out[got++] = h;
        }
      }
      if (!n) break;
      b = stack[--n];
    }
  }
  sort_hits(out, got);
  for (i = 1, n = MIN(got, 1); i < got; ++i) /* an edge that two triangles share counts once */
    if (out[i].t - out[n - 1].t > fabs1(out[i].t) * 1e-6f + eps * 0.01f) out[n++] = out[i];
  return n;
}

static int in_outline(const struct V *p, int n, float x, float y) {
  int i, k = n - 1, in = 0;
  for (i = 0; i < n; k = i++)
    if ((p[i].y > y) != (p[k].y > y) && x < (p[k].x - p[i].x) * (y - p[i].y) / (p[k].y - p[i].y) + p[i].x) in = !in;
  return in;
}
/* All places where the ray goes in or out, in order; also behind its start. */
static int leaf_hits(const struct Prim *p, const struct Ray *r, struct Hit *h, int room) {
  const struct V o = point(&p->inv, r->o), d = turn(&p->inv, r->d);
  int n = 0, i;
  float a, b, c, s, z0, z1;
  switch (p->type) {
    case T_BALL:
      a = vdot(d, d), b = vdot(o, d), c = vdot(o, o) - 1;
      s = b * b - a * c;
      if (s <= 0 || a == 0) return 0;
      s = root(s), a = 1 / a;
      h[0].t = (-b - s) * a, h[1].t = (s - b) * a;
      h[0].p = h[1].p = p;
      return 2;
    case T_BOX: {
      const float *fo = &o.x, *fd = &d.x;
      float t0 = -FAR, t1 = FAR;
      int p0 = 0, p1 = 0;
      for (i = 0; i < 3; ++i) {
        float u, v;
        if (fabs1(fd[i]) < 1e-12f) {
          if (fabs1(fo[i]) > 1) return 0;
          continue;
        }
        s = 1 / fd[i];
        u = (-1 - fo[i]) * s, v = (1 - fo[i]) * s;
        if (u > v) {
          const float t = u;
          u = v, v = t;
        }
        if (u > t0) t0 = u, p0 = i;
        if (v < t1) t1 = v, p1 = i;
      }
      if (t0 >= t1) return 0;
      h[0].t = t0, h[0].part = p0, h[1].t = t1, h[1].part = p1;
      h[0].p = h[1].p = p;
      return 2;
    }
    case T_RECT:
    case T_DISC:
    case T_POLY:
      if (fabs1(d.z) < 1e-12f) return 0;
      s = -o.z / d.z;
      a = o.x + d.x * s, b = o.y + d.y * s;
      if (p->o->flags & F_INFINITE) {
      } else if (p->type == T_RECT ? fabs1(a) > 1 || fabs1(b) > 1 : p->type == T_DISC ? a * a + b * b > 1 : !in_outline(p->pts, p->npts, a, b)) return 0;
      h[0].t = s, h[0].p = p, h[0].part = 0, h[0].u = a * 0.5f + 0.5f, h[0].v = b * 0.5f + 0.5f;
      return 1;
    case T_TUBE:
    case T_CONE:
    case T_HYPER: { /* x^2 + y^2 = A + B z + C z^2 */
      const float k = p->k - 1, A = p->type == T_HYPER ? p->k * p->k : 1, B = p->type == T_CONE ? 2 * k : 0, C_ = p->type == T_CONE ? k * k : p->type == T_HYPER ? 1 - A : 0;
      z0 = p->type == T_HYPER ? -1 : 0, z1 = 1;
      a = d.x * d.x + d.y * d.y - C_ * d.z * d.z;
      b = o.x * d.x + o.y * d.y - (B * 0.5f + C_ * o.z) * d.z;
      c = o.x * o.x + o.y * o.y - (A + (B + C_ * o.z) * o.z);
      if (fabs1(a) > 1e-12f) {
        s = b * b - a * c;
        if (s > 0) {
          s = root(s);
          for (i = 0; i < 2; ++i) {
            const float t = (i ? s - b : -b - s) / a, z = o.z + d.z * t;
            if (z >= z0 && z <= z1) h[n].t = t, h[n].p = p, h[n++].part = 0;
          }
        }
      } else if (fabs1(b) > 1e-12f) {
        const float t = -c / (2 * b), z = o.z + d.z * t;
        if (z >= z0 && z <= z1) h[n].t = t, h[n].p = p, h[n++].part = 0;
      }
      if (fabs1(d.z) > 1e-12f && n < 2 + (p->type == T_HYPER) * 2)
        for (i = 0; i < 2; ++i) {
          const float z = i ? z1 : z0, t = (z - o.z) / d.z, x = o.x + d.x * t, y = o.y + d.y * t;
          if (x * x + y * y <= A + (B + C_ * z) * z) h[n].t = t, h[n].p = p, h[n++].part = 1 + i;
        }
      sort_hits(h, n);
      return n & ~1;
    }
    case T_PRISM:
    case T_PYRAMID: {
      const float k = p->k - 1;
      const struct V *q = p->pts;
      int j = p->npts - 1;
      if (fabs1(d.z) > 1e-12f)
        for (i = 0; i < 2; ++i) {
          const float t = ((float)i - o.z) / d.z, m = 1 + k * (float)i;
          if (m > 0 && in_outline(q, p->npts, (o.x + d.x * t) / m, (o.y + d.y * t) / m)) h[n].t = t, h[n].p = p, h[n++].part = -1 - i;
        }
      for (i = 0; i < p->npts && n < room; j = i++) {
        const float ex = q[i].x - q[j].x, ey = q[i].y - q[j].y, nq = ey * q[j].x - ex * q[j].y;
        const float den = ey * d.x - ex * d.y - nq * k * d.z;
        float t, m, u, z;
        if (fabs1(den) < 1e-14f) continue;
        t = (nq * (1 + k * o.z) - ey * o.x + ex * o.y) / den;
        z = o.z + d.z * t;
        if (z < 0 || z > 1) continue;
        m = 1 + k * z;
        u = ex * (o.x + d.x * t - q[j].x * m) + ey * (o.y + d.y * t - q[j].y * m);
        if (u < 0 || u >= (ex * ex + ey * ey) * m) continue;
        h[n].t = t, h[n].p = p, h[n++].part = j;
      }
      sort_hits(h, n);
      return n & ~1;
    }
    default: return 0;
  }
}

/* ---- boolean levels ---- */

static int thing_hits(const struct Thing *t, const struct Ray *r, struct Hit *out, int room) {
  struct Node b;
  int i, n;
  b.lo[0] = t->lo.x, b.lo[1] = t->lo.y, b.lo[2] = t->lo.z, b.hi[0] = t->hi.x, b.hi[1] = t->hi.y, b.hi[2] = t->hi.z;
  if (!(t->p && t->p->o->flags & F_INFINITE) && !box_hit(&b, r, FAR)) return 0;
  if (t->p) {
    n = t->p->type == T_MESH ? mesh_all(t->p, r, out, room) : leaf_hits(t->p, r, out, room);
    if (n == 1 && room > 1 && t->p->type <= T_POLY) { /* an endless plane is solid below, others are thin */
      out[1] = out[0];
      if (t->p->o->flags & F_INFINITE) {
        const int up = turn(&t->p->inv, r->d).z > 0;
        out[up ? 0 : 1].t = up ? -FAR : FAR;
      }
      n = 2;
    }
    return n & ~1;
  }
  if (pool_n + 2 * HITS > POOL) return 0;
  {
    struct Hit *a = pool + pool_n, *c = a + HITS;
    int na = 0, k;
    pool_n += 2 * HITS;
    for (k = 0; k < t->nkid; ++k) {
      const int nc = thing_hits(&kid[t->kid + k], r, c, HITS);
      int ia = 0, ic = 0, in_a = 0, in_c = 0, now, was = 0;
      if (!k) {
        for (i = 0; i < nc; ++i) a[i] = c[i];
        na = nc;
      } else {
        n = 0;
        while (ia < na || ic < nc) {
          const struct Hit *h;
          if (ic >= nc || (ia < na && a[ia].t <= c[ic].t)) h = &a[ia++], in_a = !in_a;
          else h = &c[ic++], in_c = !in_c;
          now = t->op == OP_AND ? in_a && in_c : t->op == OP_SUB ? in_a && !in_c : in_a || in_c;
          if (now != was && n < room && n < HITS) {
            if (n && h->t - out[n - 1].t <= 0) --n; /* nothing in between */
            else out[n++] = *h;
          }
          was = now;
        }
        for (i = 0; i < n; ++i) a[i] = out[i];
        na = n;
      }
      if (!na && t->op != OP_NONE) break;
    }
    for (i = 0; i < na && i < room; ++i) out[i] = a[i];
    pool_n -= 2 * HITS;
    return MIN(na, room) & ~1;
  }
}

/* ---- the whole scene ---- */

static inline int thing_nearest(const struct Thing *t, const struct Ray *r, float near, struct Hit *best, int any) {
  struct Hit few[8], *h = few;
  int n, i;
  if (t->p && t->p->type == T_MESH) return mesh_nearest(t->p, r, near, best, any);
  if (t->p && t->p->type != T_PRISM && t->p->type != T_PYRAMID) n = leaf_hits(t->p, r, h, 8);
  else {
    h = pool + pool_n;
    if (pool_n + HITS > POOL) return 0;
    pool_n += HITS;
    n = t->p ? leaf_hits(t->p, r, h, HITS) : thing_hits(t, r, h, HITS);
    pool_n -= HITS;
  }
  for (i = 0; i < n; ++i)
    if (h[i].t > near) {
      if (h[i].t >= best->t) return 0;
      *best = h[i];
      return 1;
    }
  return 0;
}
static int endless_nearest(const struct Ray *r, float near, struct Hit *best, int shadows) {
  struct Hit h;
  int i, found = 0;
  for (i = 0; i < nendless; ++i)
    if (!(shadows && (endless[i]->noshadow || endless[i]->clear)) && leaf_hits(endless[i], r, &h, 1) && h.t > near && h.t < best->t) *best = h, found = 1;
  return found;
}
static int nearest_hit(const struct Ray *r, float near, struct Hit *best) {
  const struct Node *stack[40], *b = top_node;
  int n = 0, i, found = endless_nearest(r, near, best, 0);
  ++trace_rays;
  if (!b) return found;
  for (;;) {
    if (box_hit(b, r, best->t)) {
      if (b->n)
        for (i = b->a; i < b->a + b->n; ++i) found |= thing_nearest(&thing[top_order[i]], r, near, best, 0);
      else {
        const float d = b->axis == 0 ? r->d.x : b->axis == 1 ? r->d.y : r->d.z;
        if (n < 39) stack[n++] = d > 0 ? b + b->a : b + 1;
        b = d > 0 ? b + 1 : b + b->a;
        continue;
      }
    }
    if (!n) return found;
    b = stack[--n];
  }
}
static const struct Thing *last_shade[8];
static int blocked(const struct Ray *r, float far, int l) { /* by something that lets no light through */
  const struct Node *stack[40], *b = top_node;
  struct Hit h;
  int n = 0, i;
  ++trace_rays;
  h.t = far;
  if (l < 8 && last_shade[l] && thing_nearest(last_shade[l], r, 0, &h, 1)) return 1; /* most often it is the same as for the pixel before */
  h.t = far;
  if (endless_nearest(r, 0, &h, 1)) return 1;
  if (!b) return 0;
  for (;;) {
    if (box_hit(b, r, far)) {
      if (!b->n) {
        if (n < 39) stack[n++] = b + b->a;
        ++b;
        continue;
      }
      for (i = b->a; i < b->a + b->n; ++i) {
        const struct Thing *t = &thing[top_order[i]];
        if (t->clear || (t->p && t->p->noshadow)) continue;
        h.t = far;
        if (thing_nearest(t, r, 0, &h, 1)) {
          if (l < 8) last_shade[l] = t;
          return 1;
        }
      }
    }
    if (!n) return 0;
    b = stack[--n];
  }
}

/* ---- setting it up ---- */

static void wrap(struct V p, struct V *lo, struct V *hi) {
  *lo = v3(MIN(lo->x, p.x), MIN(lo->y, p.y), MIN(lo->z, p.z));
  *hi = v3(MAX(hi->x, p.x), MAX(hi->y, p.y), MAX(hi->z, p.z));
}
static int is_bool(const struct Obj *o) { return o->type == T_LEVEL && o->op != OP_NONE; }
static int is_seen(const struct Obj *o) { /* methods keep things as well: only surfaces belong to the picture */
  return o->type != T_METHOD || o->kind == ME_GROUND || o->kind == ME_SHRINK;
}
static int count_in(const struct Obj *o, int *prims, int *lamps, int *maps) {
  const struct Obj *c;
  if (o->flags & F_GHOST) return 0;
  *prims += IS_SOLID(o->type), *lamps += o->type == T_LIGHT, *maps += o->type == T_MAP;
  if (is_seen(o))
    for (c = o->sub; c; c = c->next) count_in(c, prims, lamps, maps);
  return 1;
}

static int maps_of(const struct Obj *level, int room) { /* of the outer levels first */
  const struct Obj *c;
  if (!level) return 1;
  if (!maps_of(level->up, room)) return 0;
  for (c = level->sub; c; c = c->next) {
    struct Map *m = &map[nmap];
    if (c->type != T_MAP || c->flags & F_GHOST || c->mat < 0 || (c->mat >= nmats && c->mat != MAT_TRY)) continue;
    if (nmap >= room) return 0;
    if (!minv(&c->at, &m->inv)) continue;
    m->o = c, m->m = &mats[c->mat];
    ++nmap;
  }
  return 1;
}
static int map_room;
static int prim_make(struct Prim *p, struct Obj *o, struct Thing *t) { /* 0: no memory, -1: nothing to see */
  struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR);
  int i;
  static const struct Prim none;
  *p = none;
  p->o = o, p->type = o->type;
  p->r = (float)(o->nrgb >> 16 & 255) * (1.0f / 255), p->g = (float)(o->nrgb >> 8 & 255) * (1.0f / 255), p->b = (float)(o->nrgb & 255) * (1.0f / 255);
  p->fade = (float)o->nfade * (1.0f / 255), p->k = o->npar[0];
  if (o->type == T_PRISM) p->k = 1;
  p->noshadow = (o->flags & F_NOSHADOW) != 0;
  p->pts = o->q, p->npts = o->nu * o->nv;
  p->clear = o->nfade > 0;
  if (o->nfade >= 255) return -1;
  if (o->up && nmap > 0 && prim != p && p[-1].o->up == o->up) p->map0 = p[-1].map0, p->nmap = p[-1].nmap; /* the same as for its neighbour */
  else {
    p->map0 = nmap;
    if (!maps_of(o->up, map_room)) return 0;
    p->nmap = nmap - p->map0;
  }
  for (i = 0; i < p->nmap; ++i) {
    const struct Mat *m = map[p->map0 + i].m;
    if (m->clear || m->flags & MF_CLIP) p->clear = 1;
  }
  if (o->type == T_MESH || o->type == T_TRIS) {
    struct Tris s;
    struct M back;
    float (*boxes)[6];
    minv(&o->at, &back);
    if (!tris_of(o, &s, 1)) return 0;
    p->type = T_MESH;
    if (!s.nt) {
      tris_free(&s);
      return -1;
    }
    for (i = 0; i < s.np; ++i) {
      s.p[i] = point(&o->at, s.p[i]);
      wrap(s.p[i], &lo, &hi);
      if (s.n) s.n[i] = unit(turn_back(&back, s.n[i]));
    }
    p->ntri = s.nt;
    p->tri = mem_get((u32)s.nt * sizeof(*p->tri));
    boxes = mem_get((u32)s.nt * 24);
    p->n = s.n, p->uv = s.uv;
    s.n = 0, s.uv = 0;
    for (i = 0; i < p->ntri && p->tri && boxes; ++i) {
      const int *c = s.t + i * 3;
      struct V l = s.p[c[0]], h = l;
      struct Tri *q = &p->tri[i];
      q->a = s.p[c[0]], q->e1 = vsub(s.p[c[1]], q->a), q->e2 = vsub(s.p[c[2]], q->a);
      q->c[0] = c[0], q->c[1] = c[1], q->c[2] = c[2];
      wrap(s.p[c[1]], &l, &h), wrap(s.p[c[2]], &l, &h);
      boxes[i][0] = l.x, boxes[i][1] = l.y, boxes[i][2] = l.z, boxes[i][3] = h.x, boxes[i][4] = h.y, boxes[i][5] = h.z;
    }
    if (p->tri && boxes) p->node = tree_of((const float (*)[6])boxes, p->ntri, &p->order, 3);
    mem_put(boxes);
    tris_free(&s);
    if (!p->node) return 0;
  } else {
    if (!minv(&o->at, &p->inv)) { /* flat things have no thickness, but need one direction more */
      struct M m = o->at;
      const struct V n = vcross(v3(m.a[0][0], m.a[1][0], m.a[2][0]), v3(m.a[0][1], m.a[1][1], m.a[2][1]));
      const struct V u = unit(n);
      if (o->type > T_POLY || vdot(n, n) < 1e-20f) return -1;
      m.a[0][2] = u.x, m.a[1][2] = u.y, m.a[2][2] = u.z;
      if (!minv(&m, &p->inv)) return -1;
    }
    if ((o->type == T_POLY || o->type == T_PRISM || o->type == T_PYRAMID) && o->nu < 3) return -1;
    if (p->npts)
      for (i = 0; i < p->npts; ++i) {
        wrap(point(&o->at, v3(o->q[i].x, o->q[i].y, 0)), &lo, &hi);
        if (o->type != T_POLY) wrap(point(&o->at, v3(o->q[i].x * p->k, o->q[i].y * p->k, 1)), &lo, &hi);
      }
    else {
      const float z0 = o->type == T_TUBE || o->type == T_CONE ? 0 : o->type == T_RECT || o->type == T_DISC ? 0 : -1, z1 = o->type == T_RECT || o->type == T_DISC ? 0 : 1;
      const float top = o->type == T_CONE ? p->k : 1, mid = o->type == T_HYPER ? MAX(p->k, 1.0f) : 1; /* how wide */
      for (i = 0; i < 8; ++i) {
        const float q = i & 4 ? MAX(top, mid) : mid;
        wrap(point(&o->at, v3(i & 1 ? q : -q, i & 2 ? q : -q, i & 4 ? z1 : z0)), &lo, &hi);
      }
    }
  }
  t->lo = lo, t->hi = hi, t->p = p, t->clear = p->clear;
  return 1;
}

static int make_all(struct Obj *o, struct Thing *list, int *n); /* adds what it consists of */
static int make_kids(struct Obj *o, struct Thing *list, int *n) {
  struct Obj *c;
  for (c = o->sub; c; c = c->next)
    if (!make_all(c, list, n)) return 0;
  return 1;
}
static int make_bool(struct Obj *o, struct Thing *t) {
  struct Obj *c;
  int i, n = 0, from, want = 0;
  for (c = o->sub; c; c = c->next) want += (c->type == T_LEVEL || IS_SOLID(c->type)) && !(c->flags & F_GHOST);
  from = nkids, nkids += want;
  t->p = 0, t->op = o->op, t->kid = from, t->clear = 0;
  t->lo = v3(FAR, FAR, FAR), t->hi = v3(-FAR, -FAR, -FAR);
  for (c = o->sub; c; c = c->next) {
    struct Thing *k = &kid[from + n];
    int ok;
    if (c->flags & F_GHOST) continue;
    if (c->type == T_LEVEL) {
      ok = make_bool(c, k);
      if (ok < 0 && !n && o->op == OP_SUB) return ok;
    } else if (IS_SOLID(c->type)) {
      ok = prim_make(&prim[nprim], c, k);
      if (ok > 0) ++nprim;
      if (ok < 0 && !n && o->op == OP_SUB) return -1; /* there is nothing to take away from */
    } else continue;
    if (!ok) return 0;
    if (ok < 0) continue;
    ++n;
    t->clear |= k->clear;
  }
  t->nkid = n;
  for (i = 0; i < n; ++i) {
    const struct Thing *k = &kid[from + i];
    if (k->p && k->p->o->flags & F_INFINITE) { /* cuts, but has no size */
      if (!i && o->op != OP_AND) t->lo = v3(-FAR, -FAR, -FAR), t->hi = v3(FAR, FAR, FAR);
      continue;
    }
    if (o->op == OP_SUB && i) break;
    wrap(k->lo, &t->lo, &t->hi), wrap(k->hi, &t->lo, &t->hi);
  }
  if (o->op == OP_AND) /* the part that all boxes have in common */
    for (i = 0; i < n; ++i) {
      const struct Thing *k = &kid[from + i];
      if (k->p && k->p->o->flags & F_INFINITE) continue;
      t->lo = v3(MAX(t->lo.x, k->lo.x), MAX(t->lo.y, k->lo.y), MAX(t->lo.z, k->lo.z)), t->hi = v3(MIN(t->hi.x, k->hi.x), MIN(t->hi.y, k->hi.y), MIN(t->hi.z, k->hi.z));
    }
  return n && t->lo.x <= t->hi.x && t->lo.y <= t->hi.y && t->lo.z <= t->hi.z ? 1 : -1;
}
static int make_all(struct Obj *o, struct Thing *list, int *n) {
  int ok;
  if (o->flags & F_GHOST) return 1;
  if (o->type == T_LIGHT) {
    struct Lamp *l = &lamp[nlamp];
    const float k = o->npar[0] * 0.01f / 255;
    if (o->nu < 1) return 1;
    l->o = o, l->kind = o->kind;
    l->p = point(&o->at, o->q[0]);
    l->d = o->nu > 1 ? unit(vsub(point(&o->at, o->q[1]), l->p)) : v3(0, -1, 0);
    l->r = (float)(o->nrgb >> 16 & 255) * k, l->g = (float)(o->nrgb >> 8 & 255) * k, l->b = (float)(o->nrgb & 255) * k;
    l->cos1_ = fcos(MAX(o->npar[1], 1.0f) * (PI / 360)), l->cos2_ = fcos(MAX(o->npar[1], 1.0f) * 0.7f * (PI / 360));
    l->fall = o->npar[2];
    ++nlamp;
    return 1;
  }
  if (is_bool(o)) {
    ok = make_bool(o, &list[*n]);
    if (ok > 0) ++*n;
    return ok != 0;
  }
  if (IS_SOLID(o->type)) {
    ok = prim_make(&prim[nprim], o, &list[*n]);
    if (ok > 0) {
      struct Prim *p = &prim[nprim++];
      if (o->flags & F_INFINITE && o->type <= T_POLY && nendless < COUNT(endless)) endless[nendless++] = p;
      else ++*n;
    }
    return ok != 0;
  }
  return !is_seen(o) || make_kids(o, list, n);
}

void trace_end(void) {
  int i;
  for (i = 0; i < nprim + 1 && prim; ++i) /* the last one may be half done */
    if (prim[i].o && prim[i].type == T_MESH) mem_put(prim[i].tri), mem_put(prim[i].n), mem_put(prim[i].uv), mem_put(prim[i].node), mem_put(prim[i].order);
  mem_put(prim), mem_put(thing), mem_put(kid), mem_put(map), mem_put(lamp), mem_put(top_node), mem_put(top_order), mem_put(pool);
  prim = 0, thing = kid = 0, map = 0, lamp = 0, top_node = 0, top_order = 0, pool = 0;
  nprim = nthing = nkids = nmap = nlamp = nclear = nendless = pool_n = 0;
  trace_eye(0, 0, 0, 1);
}
const char *trace_begin(struct Obj *top) {
  int prims = 0, lamps = 0, maps = 0, levels = 0, i;
  const struct Obj *o;
  float (*boxes)[6];
  const char *e = 0;
  trace_end();
  for (i = 0; i < nmats; ++i) {
    struct Mat *m = &mats[i];
    m->tex = -1;
    if (*m->file && m->flags & (MF_COLOUR | MF_BUMP | MF_CLIP)) { /* without its picture it is plain, but the rest goes on */
      const char *trouble;
      m->tex = tex_get(m->file, &trouble);
      (void)trouble;
    }
  }
  count_in(top, &prims, &lamps, &maps);
  for (o = top; o; o = obj_walk((struct Obj *)o, top)) levels += o->type == T_LEVEL;
  for (o = top->up; o; o = o->up) {
    const struct Obj *c;
    for (c = o->sub; c; c = c->next) maps += c->type == T_MAP;
  }
  map_room = 0;
  for (o = top; o; o = obj_walk((struct Obj *)o, top)) /* every thing could have its own list, but neighbours share theirs */
    if (o->type == T_LEVEL || o == top || o->type == T_METHOD || IS_SOLID(o->type)) map_room += maps;
  map_room = MIN(map_room, 20000) + 1;
  prim = mem_get((u32)(prims + 1) * sizeof(*prim)), thing = mem_get((u32)(prims + levels + 1) * sizeof(*thing)), kid = mem_get((u32)(prims + levels + 1) * sizeof(*kid));
  map = mem_get((u32)map_room * sizeof(*map)), lamp = mem_get((u32)(lamps + 1) * sizeof(*lamp)), pool = mem_get(POOL * sizeof(*pool));
  if (!prim || !thing || !kid || !map || !lamp || !pool || !make_all(top, thing, &nthing)) e = no_memory;
  if (!e && nthing) {
    struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR);
    boxes = mem_get((u32)nthing * 24);
    for (i = 0; i < nthing && boxes; ++i) {
      const struct Thing *t = &thing[i];
      boxes[i][0] = t->lo.x, boxes[i][1] = t->lo.y, boxes[i][2] = t->lo.z, boxes[i][3] = t->hi.x, boxes[i][4] = t->hi.y, boxes[i][5] = t->hi.z;
      wrap(t->lo, &lo, &hi), wrap(t->hi, &lo, &hi);
      nclear += t->clear;
    }
    if (boxes) top_node = tree_of((const float (*)[6])boxes, nthing, &top_order, 2);
    mem_put(boxes);
    if (!top_node) e = no_memory;
    eps = clampf(vlen(vsub(hi, lo)) * 2e-6f, 1e-7f, 1);
  }
  for (i = 0; i < nendless; ++i) nclear += endless[i]->clear;
  for (i = 0; i < 8; ++i) last_shade[i] = 0;
  if (e) trace_end();
  is_building_ok = !e;
  return e;
}

/* ---- light and colour ---- */

static void surface(const struct Hit *h, const struct Ray *r, float way, float spread, struct Surf *s) { /* way: the length of the path to the start of this ray */
  const struct Prim *p = h->p;
  int i;
  s->p = vmad(r->o, r->d, h->t);
  s->u = s->v = 0;
  if (p->type == T_MESH) {
    const struct Tri *t = &p->tri[h->part];
    const float w = 1 - h->u - h->v;
    if (p->n) s->n = unit(vmad(vmad(vmul(p->n[t->c[0]], w), p->n[t->c[1]], h->u), p->n[t->c[2]], h->v));
    else s->n = unit(vcross(t->e1, t->e2));
    if (p->uv) s->u = p->uv[t->c[0]][0] * w + p->uv[t->c[1]][0] * h->u + p->uv[t->c[2]][0] * h->v, s->v = p->uv[t->c[0]][1] * w + p->uv[t->c[1]][1] * h->u + p->uv[t->c[2]][1] * h->v;
    if (p->n) { /* the face decides which side it is */
      const struct V f = vcross(t->e1, t->e2);
      if ((vdot(f, r->d) > 0) != (vdot(f, s->n) < 0)) {
        if (vdot(f, r->d) * vdot(s->n, r->d) < 0) s->n = unit(vmad(s->n, r->d, -vdot(s->n, r->d))); /* smoothing has turned it over the edge */
      }
    }
  } else {
    const struct V q = point(&p->inv, s->p);
    struct V n;
    s->u = q.x * 0.5f + 0.5f, s->v = q.y * 0.5f + 0.5f;
    switch (p->type) {
      case T_BALL: n = q; break;
      case T_BOX:
        n = v3(0, 0, 0);
        if (h->part == 0) n.x = q.x, s->u = q.z * 0.5f + 0.5f;
        else if (h->part == 1) n.y = q.y, s->v = q.z * 0.5f + 0.5f;
        else n.z = q.z;
        break;
      case T_TUBE: n = h->part ? v3(0, 0, h->part == 2 ? 1 : -1) : v3(q.x, q.y, 0); break;
      case T_CONE: n = h->part ? v3(0, 0, h->part == 2 ? 1 : -1) : v3(q.x, q.y, -(p->k - 1) * (1 + (p->k - 1) * q.z)); break;
      case T_HYPER: n = h->part ? v3(0, 0, h->part == 2 ? 1 : -1) : v3(q.x, q.y, -(1 - p->k * p->k) * q.z); break;
      case T_PRISM:
      case T_PYRAMID:
        if (h->part < 0) n = v3(0, 0, h->part == -2 ? 1 : -1);
        else {
          const struct V *a = &p->pts[h->part], *b = &p->pts[(h->part + 1) % p->npts];
          const float nx = b->y - a->y, ny = a->x - b->x;
          n = v3(nx, ny, -(nx * a->x + ny * a->y) * (p->k - 1));
        }
        break;
      default: n = v3(0, 0, 1);
    }
    s->n = unit(turn_back(&p->inv, n));
  }
  if (vdot(s->n, r->d) > 0) s->n = vmul(s->n, -1);
  way += h->t;
  s->d = vmul(r->d, way);
  s->r = p->r, s->g = p->g, s->b = p->b;
  s->spec = s->shine = s->mirror = s->fog = s->glow = s->glow_b = 0;
  s->clear = p->fade, s->bend = 1;
  s->size = way * spread;
  s->flat = s->gone = 0;
  for (i = 0; i < p->nmap && !s->gone; ++i) surf_map(s, map[p->map0 + i].o, &map[p->map0 + i].inv, map[p->map0 + i].m);
  if (p->fade > 0) s->clear = 1 - (1 - s->clear) * (1 - p->fade);
}

static struct Tex *sky_tex(void) {
  const char *e;
  static char asked[PATH];
  static int bad;
  int i;
  if (!*R.around || R.back != BG_AROUND) return 0;
  if (bad && str_same(asked, R.around)) return 0; /* not for every ray */
  i = tex_get(R.around, &e);
  bad = i < 0;
  *asked = 0;
  if (bad) str_add(asked, R.around);
  return bad ? 0 : texs[i];
}
static void sky(struct V d, struct Shot *s) {
  const struct Tex *t = R.back == BG_AROUND ? sky_tex() : 0;
  u32 c = R.sky;
  if (t) c = tex_at(t, fatan2(d.x, -d.z) * (0.5f / PI) + 0.5f, facos(-d.y) * (1 / PI), 0);
  else if (R.back == BG_FADE || R.back == BG_AROUND) c = mix(R.ground, R.sky, (int)(clampf(d.y * 1.2f + 0.3f, 0, 1) * 256));
  s->r = (float)(c >> 16 & 255) * (1.0f / 255), s->g = (float)(c >> 8 & 255) * (1.0f / 255), s->b = (float)(c & 255) * (1.0f / 255);
  s->z = FAR, s->a = 0, s->glow = s->glow_b = 0;
}

static float power(float v, float spec) { /* v to the power of 4..1024 */
  const float e = 2 + spec * 0.08f;
  int k = (int)e;
  const float f = e - (float)k;
  while (k-- > 0) v *= v;
  return v * (1 - f) + v * v * f;
}
static void shade(const struct Hit *h, const struct Ray *r, float way, float spread, int depth, int in, float weight, struct Shot *out);
static void send(struct V o, struct V d, float way, float spread, int depth, int in, float weight, struct Shot *out) {
  const struct Ray r = ray_of(o, d);
  struct Hit h;
  h.t = FAR;
  if (nearest_hit(&r, 0, &h)) shade(&h, &r, way, spread, depth, in, weight, out);
  else sky(d, out);
}
static void shade(const struct Hit *h, const struct Ray *r, float way, float spread, int depth, int in, float weight, struct Shot *out) {
  struct Surf s;
  float lr, lg, lb, sr = 0, sg = 0, sb = 0, cosv;
  struct V off;
  float away;
  int i;
  surface(h, r, way, spread, &s);
  way += h->t;
  away = (fabs1(s.p.x) + fabs1(s.p.y) + fabs1(s.p.z) + h->t) * 2e-5f + eps; /* rounding leaves the point a little beside the surface */
  if (s.gone) { /* a hole */
    if (depth > -20) send(vmad(s.p, r->d, away), r->d, way, spread, depth - 1, in, weight, out);
    else sky(r->d, out);
    return;
  }
  cosv = -vdot(r->d, s.n);
  off = vmad(s.p, s.n, away);
  lr = lg = lb = (float)R.ambient * 0.01f;
  if (s.flat) lr = lg = lb = 1;
  else if (R.mode == RM_LAMPLESS || (!nlamp && R.mode != RM_LAMPLESS)) {
    const float k = 0.15f + 0.85f * fabs1(cosv);
    lr = lg = lb = k;
    if (s.shine > 0) sr = sg = sb = s.shine * power(fabs1(cosv), s.spec);
  } else if (s.mirror < 0.99f || s.shine > 0) {
    for (i = 0; i < nlamp; ++i) {
      const struct Lamp *l = &lamp[i];
      struct V d;
      float far = FAR, k, c, tr = 1, tg = 1, tb = 1;
      if (l->kind == L_FAR) d = vmul(l->d, -1), k = 1;
      else {
        d = vsub(l->p, s.p), far = vlen(d), k = 1;
        if (far < 1e-9f) continue;
        d = vmul(d, 1 / far);
        if (l->fall > 0) k = far / l->fall, k = 1 / (1 + k * k) * 2, k = MIN(k, 1.0f);
        if (l->kind == L_SPOT) {
          c = -vdot(d, l->d);
          if (c < l->cos1_) continue;
          if (c < l->cos2_) k *= (c - l->cos1_) / MAX(l->cos2_ - l->cos1_, 1e-6f);
        }
      }
      c = vdot(d, s.n);
      if (c <= 0) continue;
      if (R.mode == RM_NORMAL) {
        const struct Ray q = ray_of(off, d);
        if (blocked(&q, far, i)) continue;
        if (nclear) { /* glass colours the light */
          struct Ray g = q;
          float left = far;
          int n;
          for (n = 0; n < 8 && left > 0; ++n) {
            struct Hit t;
            struct Surf u;
            float top, e;
            t.t = left;
            if (!nearest_hit(&g, 0, &t)) break;
            surface(&t, &g, way, spread, &u);
            if (!t.p->noshadow && !u.gone) {
              top = MAX(MAX(u.r, u.g), MAX(u.b, 0.01f));
              tr *= u.clear * u.r / top, tg *= u.clear * u.g / top, tb *= u.clear * u.b / top;
            }
            if (tr + tg + tb < 0.02f) break;
            e = (fabs1(u.p.x) + fabs1(u.p.y) + fabs1(u.p.z) + t.t) * 2e-5f + eps;
            g.o = vmad(u.p, g.d, e), left -= t.t + e;
          }
          if (tr + tg + tb < 0.02f) continue;
        }
      }
      lr += l->r * c * k * tr, lg += l->g * c * k * tg, lb += l->b * c * k * tb;
      if (s.shine > 0) {
        const struct V half = unit(vsub(d, r->d));
        const float p = vdot(half, s.n);
        if (p > 0) {
          const float q = s.shine * power(p, s.spec) * k;
          sr += l->r * q * tr, sg += l->g * q * tg, sb += l->b * q * tb;
        }
      }
    }
  }
  {
    float m = s.mirror, c = s.clear, body;
    if (c > 0.05f && m > 0) { /* clear things reflect more at a flat angle */
      const float k = 1 - clampf(cosv, 0, 1), k2 = k * k;
      m += (1 - m) * k2 * k2 * k * 0.9f;
    }
    body = (1 - m) * (1 - c);
    out->r = s.r * lr * body + sr, out->g = s.g * lg * body + sg, out->b = s.b * lb * body + sb;
    out->a = 1 - c * (1 - m);
    if (c > 0.004f && weight * c * (1 - m) > 0.008f && depth > 0) {
      struct Shot t;
      struct V d = r->d;
      float top = MAX(MAX(s.r, s.g), MAX(s.b, 0.01f)), k = c * (1 - m);
      int turn_in = h->p->type > T_POLY ? !in : in, lost = 0;
      if (fabs1(s.bend - 1) > 0.004f && h->p->type > T_POLY) {
        const float e = in ? s.bend : 1 / s.bend, q = 1 - e * e * (1 - cosv * cosv);
        if (q < 0) lost = 1;
        else d = unit(vmad(vmul(r->d, e), s.n, e * cosv - root(q)));
      }
      if (lost) m += k; /* nothing gets out */
      else {
        send(vmad(s.p, s.n, -away), d, way, spread, depth - 1, turn_in, weight * k, &t);
        if (s.fog > 0 && turn_in && t.z < FAR) k *= fexp(-s.fog * s.fog * 8 * t.z / MAX(way, 1e-6f) * 4);
        out->r += t.r * k * s.r / top, out->g += t.g * k * s.g / top, out->b += t.b * k * s.b / top;
        if (t.a > 0) out->a += (1 - out->a) * t.a;
      }
    } else if (c > 0.004f && depth <= 0) {
      struct Shot t;
      const float k = c * (1 - m);
      sky(r->d, &t);
      out->r += t.r * k, out->g += t.g * k, out->b += t.b * k;
    }
    if (m > 0.004f && weight * m > 0.008f) {
      struct Shot t;
      const struct V d = unit(vmad(r->d, s.n, 2 * cosv));
      float tr = 1, tg = 1, tb = 1;
      if (depth > 0) send(off, d, way, spread, depth - 1, in, weight * m, &t);
      else sky(d, &t);
      if (c < 0.1f) tr = s.r, tg = s.g, tb = s.b; /* metal has coloured reflections */
      out->r += t.r * m * tr, out->g += t.g * m * tg, out->b += t.b * m * tb;
    }
  }
  if (R.fog) {
    const float k = clampf((way - (float)R.fog_from) / MAX((float)(R.fog_to - R.fog_from), 1e-3f), 0, 1) * (float)R.fog * 0.01f;
    out->r += ((float)(R.fog_rgb >> 16 & 255) * (1.0f / 255) - out->r) * k, out->g += ((float)(R.fog_rgb >> 8 & 255) * (1.0f / 255) - out->g) * k, out->b += ((float)(R.fog_rgb & 255) * (1.0f / 255) - out->b) * k;
  }
  out->z = h->t;
  out->glow = s.glow, out->glow_b = s.glow_b;
}

void trace_ray(struct V o, struct V d, float spread, struct Shot *out) { send(o, unit(d), 0, spread, R.depth, 0, 1, out); }

struct Obj *trace_pick(struct V o, struct V d, struct V *hit, struct V *normal) {
  const struct Ray r = ray_of(o, unit(d));
  struct Hit h;
  struct Surf s;
  h.t = FAR;
  if (!is_building_ok || !nearest_hit(&r, 0, &h)) return 0;
  {
    const int maps = h.p->nmap;
    ((struct Prim *)h.p)->nmap = 0;
    surface(&h, &r, 0, 0, &s);
    ((struct Prim *)h.p)->nmap = maps;
  }
  if (hit) *hit = s.p;
  if (normal) *normal = s.n;
  return h.p->o;
}

/* ---- rays from the eye ---- */

static struct Eye eye;
static int pic_w, pic_h;
static float pic_aspect, pic_sx, pic_sy, pic_spread;
static u32 (*rects)[2], (*row_rects)[2];
static u16 *row_ids, *found_ids;
static int row_n, by_rects;

void trace_eye(const struct Eye *e, int w, int h, float aspect) {
  int i, k;
  mem_put(rects), mem_put(row_rects), mem_put(row_ids), mem_put(found_ids);
  rects = row_rects = 0, row_ids = found_ids = 0;
  by_rects = row_n = 0;
  if (!e) return;
  eye = *e, pic_w = w, pic_h = h, pic_aspect = aspect;
  pic_sx = 2 / (float)w, pic_sy = 2 / (float)h * aspect;
  pic_spread = e->flat ? 0 : pic_sx * e->k;
  eye_at = e->o;
  if (!nthing || nthing > 30000 || w > 4096 || h > 4096) return;
  rects = mem_get((u32)nthing * 8), row_rects = mem_get((u32)nthing * 8), row_ids = mem_get((u32)nthing * 2), found_ids = mem_get((u32)nthing * 2);
  if (!rects || !row_rects || !row_ids || !found_ids) return;
  for (i = 0; i < nthing; ++i) {
    float x0 = FAR, x1 = -FAR, y0 = FAR, y1 = -FAR;
    int all = 0, a, b, c, d;
    for (k = 0; k < 8 && !all; ++k) {
      const struct V p = vsub(v3(k & 1 ? thing[i].hi.x : thing[i].lo.x, k & 2 ? thing[i].hi.y : thing[i].lo.y, k & 4 ? thing[i].hi.z : thing[i].lo.z), e->o);
      const float z = vdot(p, e->z);
      float q, x, y;
      if (!e->flat && z < 1e-4f) {
        all = 1;
        break;
      }
      q = e->flat ? 1 / e->k : 1 / (z * e->k);
      x = vdot(p, e->x) * q, y = vdot(p, e->y) * q / aspect;
      x0 = MIN(x0, x), x1 = MAX(x1, x), y0 = MIN(y0, y), y1 = MAX(y1, y);
    }
    if (all) a = 0, b = 0, c = w, d = h;
    else {
      a = (int)clampf((x0 + 1) * 0.5f * (float)w - 2, 0, (float)w), c = (int)clampf((x1 + 1) * 0.5f * (float)w + 2, 0, (float)w);
      b = (int)clampf((1 - y1) * 0.5f * (float)h - 2, 0, (float)h), d = (int)clampf((1 - y0) * 0.5f * (float)h + 2, 0, (float)h);
    }
    rects[i][0] = (u32)a << 16 | (u32)b, rects[i][1] = (u32)(RECT_BIAS - c) << 16 | (u32)(RECT_BIAS - d);
  }
  by_rects = 1;
}
void trace_row(int y, int x0, int x1, int n) {
  int i;
  row_n = 0;
  if (!by_rects) return;
  for (i = 0; i < nthing; ++i) {
    const int b = (int)(rects[i][0] & 0xFFFF), d = RECT_BIAS - (int)(rects[i][1] & 0xFFFF), a = (int)(rects[i][0] >> 16), c = RECT_BIAS - (int)(rects[i][1] >> 16);
    if (y + n < b || y > d || x1 < a || x0 > c) continue;
    row_rects[row_n][0] = rects[i][0], row_rects[row_n][1] = rects[i][1];
    row_ids[row_n++] = (u16)i;
  }
}
void trace_pixel(float x, float y, struct Shot *out) {
  const float fx = x * pic_sx - 1, fy = pic_aspect - y * pic_sy;
  struct Ray r;
  struct Hit h;
  int found, i;
  if (eye.flat) r = ray_of(vmad(vmad(eye.o, eye.x, fx * eye.k), eye.y, fy * eye.k), eye.z);
  else r = ray_of(eye.o, unit(vmad(vmad(eye.z, eye.x, fx * eye.k), eye.y, fy * eye.k)));
  h.t = FAR;
  if (eye.aperture > 0) { /* through any point of the lens, to the same point in the distance that is sharp */
    const struct V p = vmad(eye.o, r.d, eye.focus / MAX(vdot(r.d, eye.z), 0.01f));
    const float a = frnd() * 2 * PI, l = root(frnd()) * eye.aperture;
    const struct V o = vmad(vmad(eye.o, eye.x, fcos(a) * l), eye.y, fsin(a) * l);
    send(o, unit(vsub(p, o)), 0, pic_spread, R.depth, 0, 1, out);
    return;
  }
  if (!by_rects || row_n > (has64 ? 200 : 60)) found = nearest_hit(&r, 0, &h);
  else {
    const int ix = CLAMP((int)x, 0, 0x1FFF), iy = CLAMP((int)y, 0, 0x1FFF);
    const int n = rects_hit((const u32 (*)[2])row_rects, row_n, (u32)ix << 16 | (u32)iy | 0x80008000, (u32)(RECT_BIAS - ix) << 16 | (u32)(RECT_BIAS - iy) | 0x80008000, found_ids);
    found = endless_nearest(&r, 0, &h, 0);
    ++trace_rays;
    for (i = 0; i < n; ++i) found |= thing_nearest(&thing[row_ids[found_ids[i]]], &r, 0, &h, 0);
  }
  if (found) shade(&h, &r, 0, pic_spread, R.depth, 0, 1, out);
  else sky(r.d, out);
}
