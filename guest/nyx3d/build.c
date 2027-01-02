/* Freeforms and fractals, and everything as triangles. */
#include "n3d.h"

/* ---- triangles ---- */

void tris_free(struct Tris *t) {
  mem_put(t->p), mem_put(t->n), mem_put(t->uv), mem_put(t->t);
  t->p = t->n = 0, t->uv = 0, t->t = 0;
  t->np = t->nt = t->room_p = t->room_t = 0;
}
static int room(struct Tris *t, int np, int nt, int normals, int uv) {
  t->np = t->nt = t->bad = 0;
  t->n = 0, t->uv = 0;
  t->room_p = np, t->room_t = nt;
  t->p = mem_get((u32)np * sizeof(*t->p) + 4);
  t->t = mem_get((u32)nt * 12 + 4);
  if (normals) t->n = mem_get((u32)np * sizeof(*t->n) + 4);
  if (uv) t->uv = mem_get((u32)np * 8 + 4);
  if (t->p && t->t && (!normals || t->n) && (!uv || t->uv)) return 1;
  tris_free(t);
  return 0;
}
static int pt(struct Tris *t, float x, float y, float z) {
  t->p[t->np] = v3(x, y, z);
  return t->np++;
}
static void tri(struct Tris *t, int a, int b, int c) {
  int *const q = t->t + t->nt++ * 3;
  q[0] = a, q[1] = b, q[2] = c;
}
static void quad(struct Tris *t, int a, int b, int c, int d) {
  tri(t, a, b, c);
  tri(t, a, c, d);
}

static float cross2(const struct V *a, const struct V *b, const struct V *c) { return (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x); }
/* Cuts one corner after another from a flat outline. first: number of its first point. */
static void outline(struct Tris *t, const struct V *p, int n, int first, int flip) {
  int *v = mem_get((u32)n * sizeof(*v) + 4), i, left = n, at = 0, misses = 0;
  float area = 0;
  if (!v) {
    t->bad = 1;
    return;
  }
  for (i = 0; i < n; ++i) {
    const struct V *a = &p[i], *b = &p[(i + 1) % n];
    area += a->x * b->y - b->x * a->y;
    v[i] = i;
  }
  while (left > 2) {
    const int a = v[at % left], b = v[(at + 1) % left], c = v[(at + 2) % left];
    const float turn_ = cross2(&p[a], &p[b], &p[c]) * (area < 0 ? -1.0f : 1.0f);
    int ear = turn_ >= 0;
    for (i = 0; i < left && ear && turn_ > 0; ++i) {
      const int k = v[i];
      if (k == a || k == b || k == c) continue;
      if (cross2(&p[a], &p[b], &p[k]) * area >= 0 && cross2(&p[b], &p[c], &p[k]) * area >= 0 && cross2(&p[c], &p[a], &p[k]) * area >= 0) ear = 0;
    }
    if (ear || misses > left) {
      if (turn_ != 0) {
        if ((area < 0) != flip) tri(t, first + a, first + c, first + b);
        else tri(t, first + a, first + b, first + c);
      }
      for (i = (at + 1) % left; i + 1 < left; ++i) v[i] = v[i + 1];
      --left;
      misses = 0;
      if (at >= left) at = 0;
    } else {
      at = (at + 1) % left;
      ++misses;
    }
  }
  mem_put(v);
}

static void smooth_normals(struct Tris *t) {
  int i, k;
  for (i = 0; i < t->np; ++i) t->n[i] = v3(0, 0, 0);
  for (i = 0; i < t->nt; ++i) {
    const int *q = t->t + i * 3;
    const struct V n = vcross(vsub(t->p[q[1]], t->p[q[0]]), vsub(t->p[q[2]], t->p[q[0]]));
    for (k = 0; k < 3; ++k) t->n[q[k]] = vadd(t->n[q[k]], n);
  }
  for (i = 0; i < t->np; ++i) t->n[i] = unit(t->n[i]);
}

static int round_tris(const struct Obj *o, struct Tris *t, int sides) { /* ball, tube, cone, hyperboloid: rings along z */
  const int rings = o->type == T_BALL ? sides / 2 + 1 : o->type == T_HYPER ? 9 : 2, caps = o->type != T_BALL;
  int i, j;
  if (!room(t, (rings + 2 * caps) * (sides + 1) + 2, rings * sides * 2 + 2 * sides, 1, 0)) return 0;
  for (j = 0; j < rings; ++j)
    for (i = 0; i <= sides; ++i) {
      const float a = (float)(i % sides) * (2 * PI / (float)sides), c = fcos(a), s = fsin(a), f = (float)j / (float)(rings - 1);
      float r, z, nz;
      if (o->type == T_BALL) z = -fcos(f * PI), r = fsin(f * PI), nz = z;
      else if (o->type == T_HYPER) {
        const float w = o->npar[0] * o->npar[0];
        z = f * 2 - 1, r = root(w + (1 - w) * z * z), nz = -(1 - w) * z / MAX(r, 0.001f);
      } else {
        const float top = o->type == T_TUBE ? 1 : o->npar[0];
        z = f, r = 1 + (top - 1) * f, nz = 1 - top;
      }
      t->n[t->np] = unit(o->type == T_BALL ? v3(c * r, s * r, z) : v3(c, s, nz));
      pt(t, c * r, s * r, z);
    }
  for (j = 0; j + 1 < rings; ++j)
    for (i = 0; i < sides; ++i) {
      const int a = j * (sides + 1) + i;
      if (o->type != T_BALL || j) tri(t, a, a + 1, a + sides + 2);
      if (o->type != T_BALL || j + 2 < rings) tri(t, a, a + sides + 2, a + sides + 1);
    }
  for (j = 0; j < 2 && caps; ++j) {
    const int from = j ? (rings - 1) * (sides + 1) : 0, first = t->np;
    if (j && o->type == T_CONE && o->npar[0] <= 0) break;
    for (i = 0; i <= sides; ++i) {
      t->n[t->np] = v3(0, 0, j ? 1 : -1);
      pt(t, t->p[from + i].x, t->p[from + i].y, t->p[from + i].z);
    }
    for (i = 1; i + 1 < sides; ++i) {
      if (j) tri(t, first, first + i, first + i + 1);
      else tri(t, first, first + i + 1, first + i);
    }
  }
  return 1;
}

static int mesh_tris(const struct Obj *o, struct Tris *t, int fine) {
  const int cu = (o->flags & F_CLOSED_U) != 0, cv = (o->flags & F_CLOSED_V) != 0, sp = (o->flags & F_SPLINE) != 0, smooth = (o->flags & F_SMOOTH) != 0;
  const int pu = cu ? o->nu : o->nu - 1, pv = cv ? o->nv : o->nv - 1;
  int s, gu, gv, i, j;
  struct V *half, *line;
  if (o->nu < 2 || o->nv < 2) return room(t, 0, 0, 0, 0);
  s = !sp ? 1 : !fine ? 2 : pu * pv < 300 ? 4 : pu * pv < 1500 ? 3 : 2;
  gu = pu * s + 1, gv = pv * s + 1;
  if (!room(t, gu * gv, (gu - 1) * (gv - 1) * 2, smooth, 1)) return 0;
  half = mem_get((u32)(gu * o->nv) * sizeof(*half));
  line = mem_get((u32)o->nv * sizeof(*line));
  if (!half || !line) {
    mem_put(half), mem_put(line);
    tris_free(t);
    return 0;
  }
  for (j = 0; j < o->nv; ++j)
    for (i = 0; i < gu; ++i) half[j * gu + i] = spline_at(o->q + j * o->nu, o->nu, (float)i / (float)(gu - 1), cu, sp);
  for (i = 0; i < gu; ++i) {
    for (j = 0; j < o->nv; ++j) line[j] = half[j * gu + i];
    for (j = 0; j < gv; ++j) t->p[j * gu + i] = spline_at(line, o->nv, (float)j / (float)(gv - 1), cv, sp);
  }
  mem_put(half), mem_put(line);
  t->np = gu * gv;
  for (j = 0; j < gv; ++j)
    for (i = 0; i < gu; ++i) {
      const int k = j * gu + i;
      t->uv[k][0] = (float)i / (float)(gu - 1), t->uv[k][1] = (float)j / (float)(gv - 1);
      if (smooth) {
        const int a = i ? k - 1 : cu ? k + gu - 2 : k, b = i + 1 < gu ? k + 1 : cu ? k - gu + 2 : k;
        const int c = j ? k - gu : cv ? k + gu * (gv - 2) : k, d = j + 1 < gv ? k + gu : cv ? k - gu * (gv - 2) : k;
        struct V n = vcross(vsub(t->p[b], t->p[a]), vsub(t->p[d], t->p[c]));
        if (vdot(n, n) < 1e-20f) { /* a pole: the next row knows better */
          const int e = j ? k - gu : k + gu, e2 = e + (i + 1 < gu ? 1 : -1);
          const struct V u = vsub(t->p[e2], t->p[e]), w = vsub(t->p[k], t->p[e]);
          n = vcross(i + 1 < gu ? u : vmul(u, -1), j ? w : vmul(w, -1));
        }
        t->n[k] = unit(n);
      }
    }
  for (j = 0; j + 1 < gv; ++j)
    for (i = 0; i + 1 < gu; ++i) quad(t, j * gu + i, j * gu + i + 1, (j + 1) * gu + i + 1, (j + 1) * gu + i);
  return 1;
}

int tris_of(const struct Obj *o, struct Tris *t, int fine) {
  const int n = o->nu * o->nv;
  int i;
  t->p = t->n = 0, t->uv = 0, t->t = 0, t->np = t->nt = t->bad = 0;
  switch (o->type) {
    case T_RECT:
      if (!room(t, 4, 2, 0, 0)) return 0;
      pt(t, -1, -1, 0), pt(t, 1, -1, 0), pt(t, 1, 1, 0), pt(t, -1, 1, 0);
      quad(t, 0, 1, 2, 3);
      return 1;
    case T_DISC: {
      const int sides = fine ? 48 : 16;
      if (!room(t, sides, sides, 0, 0)) return 0;
      for (i = 0; i < sides; ++i) pt(t, fcos((float)i * (2 * PI / (float)sides)), fsin((float)i * (2 * PI / (float)sides)), 0);
      for (i = 1; i + 1 < sides; ++i) tri(t, 0, i, i + 1);
      return 1;
    }
    case T_BOX:
      if (!room(t, 8, 12, 0, 0)) return 0;
      for (i = 0; i < 8; ++i) pt(t, i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1);
      quad(t, 0, 2, 3, 1), quad(t, 4, 5, 7, 6), quad(t, 0, 1, 5, 4), quad(t, 2, 6, 7, 3), quad(t, 0, 4, 6, 2), quad(t, 1, 3, 7, 5);
      return 1;
    case T_BALL:
    case T_TUBE:
    case T_CONE:
    case T_HYPER: return round_tris(o, t, fine ? 32 : 12);
    case T_POLY:
      if (!room(t, n, n, 0, 0)) return 0;
      for (i = 0; i < n; ++i) pt(t, o->q[i].x, o->q[i].y, 0);
      outline(t, o->q, n, 0, 0);
      break;
    case T_PRISM:
    case T_PYRAMID: {
      const float k = o->type == T_PRISM ? 1 : o->npar[0];
      float area = 0;
      if (!room(t, n * 2, n * 4, 0, 0)) return 0;
      for (i = 0; i < n; ++i) pt(t, o->q[i].x, o->q[i].y, 0);
      for (i = 0; i < n; ++i) pt(t, o->q[i].x * k, o->q[i].y * k, 1);
      outline(t, o->q, n, 0, 1);
      if (k > 0) outline(t, o->q, n, n, 0);
      for (i = 0; i < n; ++i) area += o->q[i].x * o->q[(i + 1) % n].y - o->q[(i + 1) % n].x * o->q[i].y;
      for (i = 0; i < n; ++i) {
        const int a = area > 0 ? i : (i + 1) % n, b = area > 0 ? (i + 1) % n : i;
        tri(t, a, b, b + n);
        if (k > 0) tri(t, a, b + n, a + n);
      }
      break;
    }
    case T_MESH: return mesh_tris(o, t, fine);
    case T_TRIS:
      if (!room(t, n, o->ntri, (o->flags & F_SMOOTH) != 0, 0)) return 0;
      copy_mem(t->p, o->q, (u32)n * sizeof(*t->p));
      copy_mem(t->t, o->tri, (u32)o->ntri * 12);
      t->np = n, t->nt = o->ntri;
      if (t->n) smooth_normals(t);
      return 1;
    default: return room(t, 0, 0, 0, 0);
  }
  if (!t->bad) return 1;
  tris_free(t);
  return 0;
}

struct Obj *to_tris(const struct Obj *o) {
  struct Tris t;
  struct Obj *r;
  if (!tris_of(o, &t, 1)) return 0;
  r = obj_new(T_TRIS, o->name);
  if (r && obj_points(r, t.np, 1) && (r->tri = mem_get((u32)t.nt * 12 + 4)) != 0) {
    copy_mem(r->p, t.p, (u32)t.np * sizeof(*r->p));
    copy_mem(r->tri, t.t, (u32)t.nt * 12);
    r->ntri = t.nt;
    r->m = r->now = o->m, r->at = o->at, r->by = o->by;
    r->rgb = r->nrgb = o->rgb, r->fade = o->fade;
    r->flags = (o->flags & ~(u32)(F_CLOSED_U | F_CLOSED_V | F_SPLINE | F_SMOOTH)) | (t.n && o->type == T_MESH ? F_SMOOTH : 0);
  } else if (r) obj_free(r), r = 0;
  tris_free(&t);
  return r;
}

/* ---- freeforms ---- */

static float ring_k(int n) { return 3 / (2 + fcos(2 * PI / (float)n)); } /* how far out the control points of a round spline are */

struct Obj *build_mesh(struct V o, struct V u, struct V v, int nu, int nv) {
  struct Obj *r = obj_new(T_MESH, "mesh");
  int i, j;
  if (!r || !obj_points(r, nu, nv)) return obj_free(r), (struct Obj *)0;
  for (j = 0; j < nv; ++j)
    for (i = 0; i < nu; ++i) r->p[j * nu + i] = vmad(vmad(o, u, (float)i / (float)(nu - 1)), v, (float)j / (float)(nv - 1));
  r->flags = F_SPLINE | F_SMOOTH;
  return r;
}
struct Obj *build_torus(struct V c, struct V axis, float big, float small, int nu, int nv) {
  struct Obj *r = obj_new(T_MESH, "torus");
  const struct V z = unit(axis), x = aside(z), y = vcross(z, x);
  int i, j;
  if (!r || !obj_points(r, nu, nv)) return obj_free(r), (struct Obj *)0;
  for (j = 0; j < nv; ++j)
    for (i = 0; i < nu; ++i) {
      const float a = (float)j * (2 * PI / (float)nv), b = -(float)i * (2 * PI / (float)nu), k = ring_k(nv);
      const struct V d = vmad(vmul(x, fcos(a)), y, fsin(a));
      r->p[j * nu + i] = vadd(c, vmad(vmul(d, (big + small * ring_k(nu) * fcos(b)) * k), z, small * ring_k(nu) * fsin(b)));
    }
  r->flags = F_SPLINE | F_SMOOTH | F_CLOSED_U | F_CLOSED_V;
  return r;
}
struct Obj *build_lathe(const struct V *p, int n, struct V a, struct V b, int around, float angle, int spline) {
  struct Obj *r = obj_new(T_MESH, "lathe");
  const int all = angle > 2 * PI - 0.01f;
  const float k = spline && all ? ring_k(around) : 1;
  const struct V z = unit(vsub(b, a));
  int i, j;
  if (!r || n < 2 || !obj_points(r, around, n)) return obj_free(r), (struct Obj *)0;
  for (i = 0; i < around; ++i) {
    const struct M m = mturn(a, z, angle * (float)i / (float)(all ? around : around - 1));
    for (j = 0; j < n; ++j) {
      const struct V foot = vmad(a, z, vdot(vsub(p[j], a), z));
      r->p[j * around + i] = point(&m, vmad(foot, vsub(p[j], foot), k));
    }
  }
  r->flags = (spline ? F_SPLINE : 0) | F_SMOOTH | (all ? F_CLOSED_U : 0);
  return r;
}
static struct V middle(const struct V *p, int n) {
  struct V s = v3(0, 0, 0);
  int i;
  for (i = 0; i < n; ++i) s = vadd(s, p[i]);
  return vmul(s, 1.0f / (float)MAX(n, 1));
}
struct Obj *build_sweep(const struct Obj *shape, const struct Obj *path) {
  struct Obj *r = obj_new(T_MESH, "sweep");
  const int nu = shape->nu, nv = path->nu, closed = (path->flags & F_CLOSED) != 0;
  struct M m = same;
  struct V c, was;
  int i, j;
  if (!r || nu < 2 || nv < 2 || !obj_points(r, nu, nv)) return obj_free(r), (struct Obj *)0;
  for (i = 0; i < nu; ++i) r->p[i] = point(&shape->at, shape->q[i]);
  c = middle(r->p, nu);
  was = unit(vsub(point(&path->at, path->q[1]), point(&path->at, path->q[0])));
  for (j = nv - 1; j >= 1; --j)
    for (i = 0; i < nu; ++i) r->p[j * nu + i] = r->p[i];
  for (j = 0; j < nv; ++j) {
    const struct V at = point(&path->at, path->q[j]), before = point(&path->at, path->q[j ? j - 1 : closed ? nv - 1 : 0]), after = point(&path->at, path->q[j + 1 < nv ? j + 1 : closed ? 0 : nv - 1]);
    struct V d = vsub(after, before);
    struct M s;
    if (vdot(d, d) < 1e-20f) d = was;
    d = unit(d);
    s = mswing(was, d);
    m = mmul(&s, &m);
    was = d;
    for (i = 0; i < nu; ++i) r->p[j * nu + i] = vadd(at, turn(&m, vsub(r->p[j * nu + i], c)));
  }
  r->flags = F_SMOOTH | ((shape->flags | path->flags) & F_SPLINE) | (shape->flags & F_CLOSED ? F_CLOSED_U : 0) | (closed ? F_CLOSED_V : 0);
  return r;
}
struct Obj *build_skin(struct Obj *const *curves, int n) {
  struct Obj *r = obj_new(T_MESH, "skin");
  int nu = 0, i, j, even = 1;
  for (i = 0; i < n; ++i) {
    nu = MAX(nu, curves[i]->nu);
    even &= curves[i]->nu == curves[0]->nu;
  }
  if (!r || nu < 2 || n < 2 || !obj_points(r, nu, n)) return obj_free(r), (struct Obj *)0;
  for (j = 0; j < n; ++j) {
    const struct Obj *c = curves[j];
    for (i = 0; i < nu; ++i) r->p[j * nu + i] = point(&c->at, even ? c->q[i] : curve_at(c, (float)i / (float)(c->flags & F_CLOSED ? nu : nu - 1)));
  }
  r->flags = F_SMOOTH | (curves[0]->flags & F_SPLINE) | (curves[0]->flags & F_CLOSED ? F_CLOSED_U : 0);
  return r;
}
static void times_even(struct Obj *c) {
  int i;
  const int parts = c->flags & F_CLOSED ? c->nu : c->nu - 1;
  for (i = 0; i < c->nu; ++i) c->w[i] = (float)i / (float)MAX(parts, 1);
}
struct Obj *build_helix(struct V a, struct V b, float r, float turns, int per) {
  struct Obj *c = obj_new(T_CURVE, "helix");
  const struct V z = unit(vsub(b, a)), x = aside(z), y = vcross(z, x);
  const int n = CLAMP((int)(turns * (float)per) + 1, 2, 2000);
  int i;
  if (!c || !obj_points(c, n, 1)) return obj_free(c), (struct Obj *)0;
  for (i = 0; i < n; ++i) {
    const float f = (float)i / (float)(n - 1), t = f * turns * 2 * PI;
    c->p[i] = vadd(vmix(a, b, f), vmad(vmul(x, r * fcos(t) * ring_k(per)), y, r * fsin(t) * ring_k(per)));
  }
  c->flags = F_SPLINE;
  times_even(c);
  return c;
}

int mesh_curves(const struct Obj *o, struct Obj *level) {
  int j, n = 0;
  for (j = 0; j < o->nv; ++j) {
    struct Obj *c = obj_new(T_CURVE, "section");
    if (!c || !obj_points(c, o->nu, 1)) return obj_free(c), n;
    copy_mem(c->p, o->p + j * o->nu, (u32)o->nu * sizeof(*c->p));
    c->m = o->m;
    c->flags = (o->flags & F_SPLINE) | (o->flags & F_CLOSED_U ? F_CLOSED : 0);
    times_even(c);
    obj_add(level, c);
    ++n;
  }
  return n;
}

/* A closer net of control points for the same surface. Works along one direction. */
static void finer(const struct V *p, int n, int from, struct V *to, int step, int closed, int spline) {
  int i;
  const int out = closed ? n * 2 : n * 2 - 1;
  for (i = 0; i < out; ++i) {
    const int k = i / 2;
    const struct V a = p[k * from], b = p[(k + 1) % n * from];
    struct V r;
    if (i & 1) r = vmix(a, b, 0.5f);
    else if (!spline || (!closed && (k == 0 || k == n - 1))) r = a;
    else r = vmad(vmul(a, 0.75f), vadd(p[(k + n - 1) % n * from], b), 0.125f);
    to[i * step] = r;
  }
}
int mesh_finer(struct Obj *o) {
  const int cu = (o->flags & F_CLOSED_U) != 0, cv = o->type == T_MESH && (o->flags & F_CLOSED_V), sp = (o->flags & F_SPLINE) != 0;
  const int nu = cu ? o->nu * 2 : o->nu * 2 - 1, nv = o->type != T_MESH ? 1 : cv ? o->nv * 2 : o->nv * 2 - 1;
  struct V *h, *r;
  int i, was_v = o->nv, was_u = o->nu;
  if (o->nu < 2 || (o->type == T_MESH && o->nv < 2) || nu * nv > 40000) return 0;
  h = mem_get((u32)(nu * was_v) * sizeof(*h));
  r = mem_get((u32)(nu * nv) * sizeof(*r));
  if (h && r) {
    for (i = 0; i < was_v; ++i) finer(o->p + i * was_u, was_u, 1, h + i * nu, 1, cu, sp);
    if (o->type == T_MESH)
      for (i = 0; i < nu; ++i) finer(h + i, was_v, nu, r + i, nu, cv, sp);
    else copy_mem(r, h, (u32)nu * sizeof(*r));
    if (obj_points(o, nu, nv)) copy_mem(o->p, r, (u32)(nu * nv) * sizeof(*r));
    if (o->type == T_CURVE) times_even(o);
  }
  mem_put(h), mem_put(r);
  return h && r;
}

int curve_through(struct Obj *o) {
  const int n = o->nu, closed = (o->flags & F_CLOSED) != 0;
  struct V *want = mem_get((u32)n * sizeof(*want) * 2 + 4), *next = want + n;
  int i, k;
  if (!want) return 0;
  copy_mem(want, o->p, (u32)n * sizeof(*want));
  for (k = 0; k < 40 && n > 2; ++k) {
    for (i = 0; i < n; ++i) {
      if (!closed && (i == 0 || i == n - 1)) next[i] = want[i];
      else next[i] = vmul(vsub(vmul(want[i], 6), vadd(o->p[(i + n - 1) % n], o->p[(i + 1) % n])), 0.25f);
    }
    copy_mem(o->p, next, (u32)n * sizeof(*want));
  }
  o->flags |= F_SPLINE;
  mem_put(want);
  return 1;
}

int points_round(struct Obj *o, float r, int count) {
  const int n = o->nu, closed = o->type != T_CURVE || (o->flags & F_CLOSED);
  struct V *p;
  int i, k, at = 0;
  if (o->type == T_MESH || o->type == T_TRIS || n < 3) return 0;
  count = CLAMP(count, 2, 32);
  p = mem_get((u32)(n * count) * sizeof(*p));
  if (!p) return 0;
  for (i = 0; i < n; ++i) {
    const struct V c = o->p[i], a = vsub(o->p[(i + n - 1) % n], c), b = vsub(o->p[(i + 1) % n], c);
    const struct V ua = unit(a), ub = unit(b);
    const float half = facos(vdot(ua, ub)) * 0.5f, t = fsin(half) / MAX(fcos(half), 0.001f);
    float cut = t > 0.001f ? r / t : 0;
    if (!o->mark[i] || (!closed && (i == 0 || i == n - 1)) || half > PI / 2 - 0.01f || cut <= 0) {
      p[at++] = c;
      continue;
    }
    cut = MIN(cut, MIN(vlen(a), vlen(b)) * 0.499f); /* as much as there is room for */
    {
      const float rr = cut * t, far = root(cut * cut + rr * rr);
      const struct V mid = vmad(c, unit(vadd(ua, ub)), far), from = vsub(vmad(c, ua, cut), mid), to = vsub(vmad(c, ub, cut), mid);
      for (k = 0; k < count; ++k) {
        const struct V d = vmix(from, to, (float)k / (float)(count - 1));
        const float ang = facos(vdot(unit(from), unit(to))), f = (float)k / (float)(count - 1), s = fsin(ang);
        p[at++] = vadd(mid, s > 0.001f ? vmad(vmul(from, fsin(ang * (1 - f)) / s), to, fsin(ang * f) / s) : d);
      }
    }
  }
  k = obj_points(o, at, 1);
  if (k) copy_mem(o->p, p, (u32)at * sizeof(*p));
  if (k && o->type == T_CURVE) times_even(o);
  mem_put(p);
  return k;
}

int shrink_onto(struct V *p, int n, const struct M *at, struct Obj *target, int kind, struct V dir, struct V centre) {
  struct M back;
  const float all = vlen(dir);
  int i;
  if (!minv(at, &back) || trace_begin(target)) return 0;
  for (i = 0; i < n; ++i) {
    const struct V a = point(at, p[i]);
    struct V d = dir, hit, normal;
    if (kind == SH_BALL) d = vsub(centre, a);
    else if (kind == SH_TUBE) {
      const struct V z = unit(dir), c = vmad(centre, z, vdot(vsub(a, centre), z));
      d = vsub(c, a);
    }
    if (vdot(d, d) < 1e-20f) continue;
    if (trace_pick(a, d, &hit, &normal)) {
      const struct V way = vsub(hit, a);
      if (vlen(way) <= (kind == SH_FLAT ? all : vlen(d))) {
        p[i] = point(&back, hit);
        continue;
      }
    }
    if (kind == SH_FLAT) p[i] = point(&back, vadd(a, d));
  }
  trace_end();
  return 1;
}

/* ---- fractals ---- */

struct Land land = {5, 1, 0.5f, 0.55f, 0};
struct Tree tree = {1, 5, 3, 0.75f, 35, 0.65f, 15};

struct Obj *build_land(struct V o, struct V u, struct V v, const struct Land *l) {
  const int k = CLAMP(l->size, 2, 7), n = (1 << k) + 1;
  struct Obj *r = build_mesh(o, u, v, n, n);
  const struct V up = vmul(unit(vcross(u, v)), (vlen(u) + vlen(v)) * 0.25f * l->height);
  float *h = mem_get((u32)(n * n) * 4), amp = 1;
  int step, x, y;
  if (!r || !h) return mem_put(h), obj_free(r), (struct Obj *)0;
  seed3 = (u32)l->seed * 7919 + 13;
  for (step = n - 1; step > 1; step /= 2) {
    const int half = step / 2;
    for (y = half; y < n; y += step)
      for (x = half; x < n; x += step)
        h[y * n + x] = (h[(y - half) * n + x - half] + h[(y - half) * n + x + half] + h[(y + half) * n + x - half] + h[(y + half) * n + x + half]) * 0.25f + (frnd() - 0.5f) * amp;
    for (y = 0; y < n; y += half)
      for (x = (y / half & 1) ? 0 : half; x < n; x += step) {
        float s = 0;
        int c = 0;
        if (x >= half) s += h[y * n + x - half], ++c;
        if (x + half < n) s += h[y * n + x + half], ++c;
        if (y >= half) s += h[(y - half) * n + x], ++c;
        if (y + half < n) s += h[(y + half) * n + x], ++c;
        h[y * n + x] = s / (float)c + (frnd() - 0.5f) * amp;
      }
    amp *= l->rough;
  }
  for (x = 0; x < n * n; ++x) r->p[x] = vmad(r->p[x], up, MAX(h[x] * 2, l->water));
  mem_put(h);
  r->flags = F_SMOOTH;
  obj_rename(r, "landscape");
  return r;
}

static int twig(struct Obj *level, struct V a, struct V b, float r, const struct Tree *t, int depth, const struct Obj *leaf, int *left) {
  struct Obj *c;
  const struct V d = vsub(b, a), z = unit(d), x = aside(z);
  const float thin = clampf(t->thin, 0.1f, 1);
  int i;
  if (--*left < 0) return 1;
  c = obj_new(T_CONE, "branch");
  if (!c) return 0;
  c->par[0] = c->npar[0] = thin;
  c->m = maxes(a, vmul(x, r), vmul(vcross(z, x), r), d);
  c->rgb = 0x806040;
  obj_add(level, c);
  if (depth <= 1) {
    if (leaf) { /* it stands on the end of the twig */
      struct Obj *k = obj_copy(leaf);
      struct M m, s;
      if (!k) return 0;
      m = mswing(v3(0, 1, 0), d);
      s = mmove(vsub(b, turn(&m, obj_cog(leaf))));
      m = mmul(&s, &m);
      obj_add(level, k);
      {
        struct Obj *o;
        for (o = k; o; o = obj_walk(o, k)) o->m = mmul(&m, &o->m);
      }
    }
    return 1;
  }
  for (i = 0; i < t->twigs; ++i) {
    const float around_ = ((float)i + frnd() * 0.5f) * (2 * PI / (float)t->twigs), lean = (t->angle + (frnd() - 0.5f) * t->bend * 2) * (PI / 180);
    const struct M m1 = mturn(v3(0, 0, 0), x, t->twigs == 1 ? lean * (frnd() - 0.5f) : lean), m2 = mturn(v3(0, 0, 0), z, around_);
    const struct V e = turn(&m2, turn(&m1, d));
    if (!twig(level, b, vmad(b, e, t->shrink * (0.85f + frnd() * 0.3f)), r * thin, t, depth - 1, leaf, left)) return 0;
  }
  return 1;
}
struct Obj *build_tree(struct V a, struct V b, float r, const struct Tree *t, const struct Obj *leaf) {
  struct Obj *level = obj_new(T_LEVEL, "tree");
  int left = 3000;
  if (!level) return 0;
  seed3 = (u32)t->seed * 104729 + 7;
  if (!twig(level, a, b, r, t, CLAMP(t->levels, 1, 9), leaf, &left)) return obj_free(level), (struct Obj *)0;
  return level;
}
