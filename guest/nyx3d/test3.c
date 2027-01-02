/* Tests on Linux: numbers, objects, motion, pictures, files. test3 DIRECTORY [picture NAME W H] */
#include "n3d.h"
#include "../paint/host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static long checks, bad;
#define OKAY(c) (++checks, (c) ? 0 : (++bad, printf("line %d: %s\n", __LINE__, #c)))
#define NEAR(a, b, e) (++checks, fabs((double)(a) - (double)(b)) <= (e) ? 0 : (++bad, printf("line %d: %s is %g, not %g\n", __LINE__, #a, (double)(a), (double)(b))))


static float rr(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }
static struct V rv(float k) { return v3(rr(-k, k), rr(-k, k), rr(-k, k)); }
static void maths(void) {
  int i;
  for (i = 0; i < 20000; ++i) {
    const float a = rr(-50, 50), b = rr(-5, 5), c = rr(0.001f, 200);
    NEAR(fsin(a), sin(a), 2e-5), NEAR(fcos(a), cos(a), 2e-5);
    NEAR(fatan2(a, b), atan2(a, b), 2e-5);
    NEAR(fexp(b) / exp(b), 1, 1e-4), NEAR(flog(c), log(c), 2e-5), NEAR(fpow(c, b) / pow(c, b), 1, 1e-3);
    NEAR(facos(sinf(a)), acos(sin(a)), 1e-3);
  }
  for (i = 0; i < 2000; ++i) {
    struct M m, n, k;
    struct V p = rv(10), q, a = rv(1), b = rv(1);
    float key[12], back[12], j;
    m = maxes(rv(5), rv(3), rv(3), rv(3));
    if (minv(&m, &n)) {
      const float det = vdot(v3(m.a[0][0], m.a[1][0], m.a[2][0]), vcross(v3(m.a[0][1], m.a[1][1], m.a[2][1]), v3(m.a[0][2], m.a[1][2], m.a[2][2])));
      q = point(&n, point(&m, p));
      if (fabsf(det) > 0.5f) NEAR(vlen(vsub(p, q)), 0, 2e-2);
      k = mmul(&m, &n), q = point(&k, p);
      if (fabsf(det) > 0.5f) NEAR(vlen(vsub(p, q)), 0, 2e-2);
    }
    k = mswing(a, b);
    NEAR(vdot(unit(turn(&k, a)), unit(b)), 1, 1e-4);
    for (j = 0; j < 12; ++j) key[(int)j] = j < 3 ? rr(-4, 4) : j < 6 ? rr(-400, 400) : j < 9 ? rr(0.3f, 3) : rr(-0.5f, 0.5f);
    if (fabsf(remainderf(key[4] - 90, 180)) < 2) key[4] += 5;
    m = key_matrix(key, p);
    copy_mem(back, key, 48);
    for (j = 3; j < 6; ++j) back[(int)j] += rr(-20, 20);
    key_split(&m, p, back);
    n = key_matrix(back, p);
    for (j = 0; j < 12; ++j) NEAR(m.a[(int)j / 4][(int)j % 4], n.a[(int)j / 4][(int)j % 4], 2e-2);
    for (j = 3; j < 6; ++j) NEAR(key[(int)j], back[(int)j], 0.3);
  }
  {
    char b[40];
    OKAY((str_float(b, 1.5f, 3), !strcmp(b, "1.5"))), OKAY((str_float(b, -0.25f, 2), !strcmp(b, "-0.25"))), OKAY((str_float(b, 2.9999f, 2), !strcmp(b, "3")));
    OKAY((str_float(b, 0.05f, 2), !strcmp(b, "0.05")));
    for (i = 0; i < 2000; ++i) {
      const float v = rr(-900, 900);
      str_float(b, v, 4);
      NEAR(str_float_val(b), v, 2e-4);
      snprintf(b, 40, "%g", (double)v * 1e-4), NEAR(str_float_val(b), v * 1e-4f, 1e-6);
    }
  }
  for (i = 0; i < 300; ++i) { /* the two ways to do the loops for the 68060-64 */
    static u32 r[300][2], a[600][2], b[600][2], c[600][2];
    static u16 o1[300], o2[300];
    const int n = 1 + rand() % 300, x = rand() % 1000, y = rand() % 800, shift = 1 + rand() % 7, ahead = rand() % ((1 << shift) - 1), step = 1 + rand() % 2;
    int k, n1, n2;
    for (k = 0; k < n; ++k) {
      const int x0 = rand() % 1000, y0 = rand() % 800, x1 = x0 + rand() % 500, y1 = y0 + rand() % 500;
      r[k][0] = (u32)(x0 << 16 | y0), r[k][1] = (u32)((RECT_BIAS - x1) << 16 | (RECT_BIAS - y1));
      o2[k] = x >= x0 && x <= x1 && y >= y0 && y <= y1;
    }
    has64 = i & 1;
    n1 = rects_hit((const u32 (*)[2])r, n, (u32)(x << 16 | y) | 0x80008000, (u32)((RECT_BIAS - x) << 16 | (RECT_BIAS - y)) | 0x80008000, o1);
    for (k = n2 = 0; k < n; ++k) n2 += o2[k];
    OKAY(n1 == n2);
    for (k = 0; k < n1; ++k) OKAY(o2[o1[k]]);
    for (k = 0; k < 600; ++k) a[k][0] = (u32)(rand() & 255), a[k][1] = (u32)((rand() & 255) << 16 | (rand() & 255));
    has64 = 0, blur_row((const u32 (*)[2])a, b, n, step, shift, ahead);
    has64 = 1, blur_row((const u32 (*)[2])a, c, n, step, shift, ahead);
    OKAY(!memcmp(b, c, (size_t)(n * step) * 0 + 8));
    for (k = 0; k < n; ++k) OKAY(b[k * step][0] == c[k * step][0] && b[k * step][1] == c[k * step][1]);
  }
  has64 = 0;
}

static struct Obj *put_at(int type, struct V o, struct V size, u32 rgb) {
  struct Obj *k = obj_new(type, 0);
  k->m = maxes(o, v3(size.x, 0, 0), v3(0, size.y, 0), v3(0, 0, size.z));
  k->rgb = rgb;
  obj_add(here, k);
  return k;
}
static struct Obj *pair(int type, struct V a, struct V b) {
  struct Obj *k = obj_new(type, 0);
  obj_points(k, 2, 1);
  k->p[0] = a, k->p[1] = b;
  k->par[0] = type == T_CAMERA ? 2 : 100;
  k->rgb = 0xFFFFFF;
  obj_add(here, k);
  return k;
}
static struct Obj *map_on(const char *m, int kind) {
  struct Obj *k = obj_new(T_MAP, m);
  k->kind = (u8)kind;
  k->mat = mat_find(m);
  obj_add(here, k);
  return k;
}
static void level_in(const char *n, int op) {
  struct Obj *l = obj_new(T_LEVEL, n);
  l->op = (u8)op;
  obj_add(here, l);
  here = l;
}
static void level_out(void) { here = here->up; }

static void defaults(void) {
  memset(&R, 0, sizeof(R));
  R.mode = RM_NORMAL, R.aa = 3, R.limit = 24, R.depth = 6, R.ambient = 20, R.back = BG_FADE, R.sky = 0x6090D0, R.ground = 0xC0B8A8, R.gamma = 10, R.step = 1, R.glow = 1, R.flare = 1;
}
static void demo(void) {
  struct Obj *o;
  int i;
  scene_new(), mats_default(), defaults();
  pair(T_CAMERA, v3(1.5f, 3, 9), v3(0, 0.6f, 0));
  pair(T_LIGHT, v3(5, 8, 6), v3(5, 9, 6))->par[0] = 85;
  level_in("floor", 0);
  map_on("Checks", MAP_ALL)->m = mscale(v3(0, 0, 0), v3(2.5f, 2.5f, 2.5f));
  o = put_at(T_RECT, v3(0, -0.001f, 0), v3(6, 6, 1), 0xE0E0D0);
  { const struct M m = mturn(v3(0, 0, 0), v3(1, 0, 0), -PI / 2); o->m = mmul(&m, &o->m); }
  level_out();
  level_in("glass", 0), map_on("Glass", MAP_ALL), put_at(T_BALL, v3(0.2f, 0.8f, 2.2f), v3(0.8f, 0.8f, 0.8f), 0xF0FFF0), level_out();
  level_in("chrome", 0), map_on("Chrome", MAP_ALL), put_at(T_BALL, v3(-2.4f, 1, 0), v3(1, 1, 1), 0xFFFFFF), level_out();
  level_in("wood", 0), map_on("Wood", MAP_ALL);
  level_in("cut", OP_SUB), put_at(T_BOX, v3(2.4f, 0.8f, 0), v3(0.8f, 0.8f, 0.8f), 0xC08850), put_at(T_BALL, v3(2.4f, 1.2f, 0.4f), v3(0.85f, 0.85f, 0.85f), 0xC08850), level_out(), level_out();
  level_in("ring", 0), map_on("Gold", MAP_ALL);
  o = build_torus(v3(0, 1.3f, -0.6f), v3(0.3f, 0.5f, 1), 0.9f, 0.3f, 8, 12);
  o->rgb = 0xE0B040, obj_add(here, o);
  level_out();
  level_in("lamp", 0), map_on("Glowing", MAP_ALL), put_at(T_BALL, v3(-1.2f, 0.25f, 2.6f), v3(0.25f, 0.25f, 0.25f), 0xFF6040), level_out();
  o = put_at(T_CONE, v3(3.5f, 0, 2), v3(0.5f, 0.5f, 1.3f), 0x40A060);
  { const struct M m = maxes(v3(3.2f, 0, 2), v3(0.5f, 0, 0), v3(0, 0, -0.5f), v3(0, 1.3f, 0)); o->m = m; }
  level_in("vase", 0), map_on("Marble", MAP_ALL);
  {
    const struct V p[] = {{0, 0, 0}, {0.5f, 0, 0}, {0.5f, 0.1f, 0}, {0.1f, 0.2f, 0}, {0.1f, 0.5f, 0}, {0.5f, 0.9f, 0}, {0.4f, 1.3f, 0}, {0.2f, 1.5f, 0}, {0.35f, 1.7f, 0}};
    struct V q[9];
    for (i = 0; i < 9; ++i) q[i] = vadd(p[i], v3(-3.6f, 0, 2.4f));
    o = build_lathe(q, 9, v3(-3.6f, 0, 2.4f), v3(-3.6f, 1, 2.4f), 10, 2 * PI, 1);
    o->rgb = 0xE8E8F0, obj_add(here, o);
  }
  level_out();
}
static void save_ppm(const char *name, const px *p, int w, int h) {
  FILE *f = fopen(name, "wb");
  int i;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (i = 0; i < w * h; ++i) fputc((int)(p[i] >> 16 & 255), f), fputc((int)(p[i] >> 8 & 255), f), fputc((int)(p[i] & 255), f);
  fclose(f);
}
static double now(void) {
  struct timeval t;
  gettimeofday(&t, 0);
  return (double)t.tv_sec + (double)t.tv_usec * 1e-6;
}

static int same_tree(const struct Obj *a, const struct Obj *b) {
  const struct Obj *x = a->sub, *y = b->sub;
  const size_t n = (size_t)(a->nu * a->nv);
  if (a->type != b->type || a->op != b->op || a->kind != b->kind || a->flags != b->flags || a->rgb != b->rgb || a->fade != b->fade || strcmp(a->name, b->name) || memcmp(&a->m, &b->m, 48) || memcmp(a->par, b->par, 32)) return 0;
  if (a->nu != b->nu || a->nv != b->nv || a->ntri != b->ntri || a->mat != b->mat) return 0;
  if (n && (memcmp(a->p, b->p, n * 12) || memcmp(a->w, b->w, n * 4 * (a->type == T_BONES ? BONE_W : 1)) || memcmp(a->mark, b->mark, n))) return 0;
  if (a->ntri && memcmp(a->tri, b->tri, (size_t)a->ntri * 12)) return 0;
  for (; x && y; x = x->next, y = y->next)
    if (!same_tree(x, y)) return 0;
  return !x && !y;
}
static void files(const char *dir) {
  char a[300], b[300];
  struct Obj *k;
  struct Out o = {0, 0, 0, 0};
  int i;
  demo();
  k = obj_copy(world);
  OKAY(k && same_tree(k, world));
  snprintf(a, 300, "%s/demo.n3d", dir);
  strcpy(mats[3].file, "x.png");
  OKAY(!scene_save(a));
  R.ambient = 77;
  scene_new(), mats_default();
  OKAY(!scene_load(a, 0));
  OKAY(same_tree(k, world)), OKAY(R.ambient == 20), OKAY(!strcmp(mats[3].file, "x.png"));
  mats[3].file[0] = 0;
  i = obj_count();
  { const int m = nmats; OKAY(!scene_load(a, 1)); OKAY(nmats == m + 1); } /* only the one that is different */
  OKAY(obj_count() == 2 * i + 1), OKAY(obj_picked(0) && obj_picked(0)->up == world);
  OKAY(!scene_load(a, 0));
  snprintf(b, 300, "%s/demo.obj", dir);
  OKAY(!obj_save(b));
  scene_new();
  OKAY(!model_load(b));
  OKAY(world->sub && world->sub->sub && obj_count() == 10);
  {
    struct V lo, hi, l2, h2;
    scene_eval(0);
    obj_bounds(world, &lo, &hi);
    scene_load(a, 0), scene_eval(0);
    obj_free(k), k = obj_find(world, T_CAMERA, 0), obj_out(k), obj_free(k), k = obj_find(world, T_LIGHT, 0), obj_out(k), obj_free(k);
    scene_eval(0);
    obj_bounds(world, &l2, &h2);
    NEAR(vlen(vsub(lo, l2)), 0, 0.06), NEAR(vlen(vsub(hi, h2)), 0, 0.06);
  }
  snprintf(b, 300, "%s/demo.dxf", dir);
  OKAY(!dxf_save(b));
  /* undo goes back and forth */
  demo(), undo_forget();
  {
    struct Obj *s[6];
    for (i = 0; i < 5; ++i) {
      s[i] = obj_copy(world);
      undo_mark();
      put_at(T_BALL, rv(4), rv(1), (u32)rand() & 0xFFFFFF);
    }
    s[5] = obj_copy(world);
    for (i = 4; i >= 0; --i) OKAY(undo3(0)), OKAY(same_tree(s[i], world));
    OKAY(!undo3(0));
    for (i = 1; i <= 5; ++i) OKAY(undo3(1)), OKAY(same_tree(s[i], world));
    OKAY(!undo3(1));
    OKAY(undo3(0)), undo_mark(), put_at(T_BOX, rv(1), rv(1), 1), OKAY(!undo3(1)), OKAY(undo3(0)), OKAY(same_tree(s[4], world));
    for (i = 0; i < 6; ++i) obj_free(s[i]);
    for (i = 0; i < 60; ++i) undo_mark();
    for (i = 0; undo3(0); ++i) {}
    OKAY(i >= 38);
  }
  undo_forget();
  /* damaged files */
  demo();
  o.p = 0, o.n = o.room = 0, o.bad = 0;
  OKAY(scene_pack(&o));
  for (i = 0; i < 400; ++i) {
    u8 *d = malloc(o.n);
    int j, n = (int)o.n;
    memcpy(d, o.p, o.n);
    for (j = rand() % 6; j >= 0; --j) d[i & 1 ? (u32)rand() % o.n : (u32)rand() % 3000 % o.n] = (u8)rand();
    if (i % 5 == 0) n = (int)((u32)rand() % o.n);
    if (i % 7 == 0) host_limit = host_memory + rand() % 400000;
    scene_unpack(d, n, rand() & 1);
    OKAY(world && here && obj_inside(here, world) && nmats > 0);
    host_limit = 1L << 40;
    scene_eval((float)(rand() % 50));
    if (i % 10 == 0 && !trace_begin(world)) trace_end();
    free(d);
    if (i % 20 == 19) demo();
  }
  mem_put(o.p);
  { /* a cube with a material from 3D Studio, and damaged ones */
    u8 f[600];
    int n = 0, j, k2;
#define L16(v) (f[n++] = (u8)(v), f[n++] = (u8)((v) >> 8))
#define L32(v) (L16((v) & 0xFFFF), L16((u32)(v) >> 16))
    static const u8 faces[12][3] = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4}, {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
    const int mat = 6 + 6 + 4 + 6 + 9, verts = 8 + 8 * 12, group = 6 + 4 + 2 + 24, fac = 8 + 12 * 8 + group, mesh = 6 + verts + fac, ob = 6 + 5 + mesh, edit = 6 + mat + ob;
    L16(0x4D4D), L32(6 + edit), L16(0x3D3D), L32(edit);
    L16(0xAFFF), L32(mat), L16(0xA000), L32(6 + 4), memcpy(f + n, "red", 4), n += 4, L16(0xA020), L32(6 + 9), L16(0x11), L32(9), f[n++] = 200, f[n++] = 20, f[n++] = 10;
    L16(0x4000), L32(ob), memcpy(f + n, "cube", 5), n += 5, L16(0x4100), L32(mesh);
    L16(0x4110), L32(verts), L16(8);
    for (j = 0; j < 8; ++j)
      for (k2 = 0; k2 < 3; ++k2) {
        const float v = j >> k2 & 1 ? 2 : -1;
        u32 b2;
        memcpy(&b2, &v, 4), L32(b2);
      }
    L16(0x4120), L32(fac), L16(12);
    for (j = 0; j < 12; ++j) L16(faces[j][0]), L16(faces[j][1]), L16(faces[j][2]), L16(7);
    L16(0x4130), L32(group), memcpy(f + n, "red", 4), n += 4, L16(12);
    for (j = 0; j < 12; ++j) L16(j);
    snprintf(b, 300, "%s/cube.3ds", dir);
    for (i = 0; i < 200; ++i) {
      u8 g[600];
      FILE *q = fopen(b, "wb");
      memcpy(g, f, 600);
      if (i)
        for (j = rand() % 4; j >= 0; --j) g[rand() % n] = (u8)rand();
      fwrite(g, 1, (size_t)(i % 9 == 8 ? rand() % n : n), q), fclose(q);
      scene_new();
      if (i) model_load(b);
      else {
        OKAY(!model_load(b)), k = obj_find(world, T_TRIS, 0);
        OKAY(k && k->ntri == 12 && k->nu == 8 && k->rgb == 0xC8140A && !strcmp(k->name, "cube"));
      }
    }
  }
}

static int solid_at(const struct Obj *o, struct V p) { /* whether a point is inside, the slow way */
  const struct Obj *c;
  struct M b;
  int v = 0, n = 0;
  if (o->type == T_LEVEL) {
    for (c = o->sub; c; c = c->next) {
      const int k = solid_at(c, p);
      v = !n++ ? k : o->op == OP_AND ? v && k : o->op == OP_SUB ? v && !k : v || k;
    }
    return v;
  }
  if (!minv(&o->at, &b)) return 0;
  p = point(&b, p);
  switch (o->type) {
    case T_BALL: return vdot(p, p) < 1;
    case T_BOX: return fabs1(p.x) < 1 && fabs1(p.y) < 1 && fabs1(p.z) < 1;
    case T_TUBE: return p.x * p.x + p.y * p.y < 1 && p.z > 0 && p.z < 1;
    case T_CONE: { const float r = 1 + (o->npar[0] - 1) * p.z; return p.x * p.x + p.y * p.y < r * r && p.z > 0 && p.z < 1; }
    case T_HYPER: { const float w = o->npar[0] * o->npar[0]; return p.x * p.x + p.y * p.y < w + (1 - w) * p.z * p.z && fabs1(p.z) < 1; }
    case T_PRISM: case T_PYRAMID: {
      const float k = o->type == T_PRISM ? 1 : 1 + (o->npar[0] - 1) * p.z;
      int i, j = o->nu - 1, in = 0;
      if (p.z < 0 || p.z > 1 || k <= 0) return 0;
      p.x /= k, p.y /= k;
      for (i = 0; i < o->nu; j = i++)
        if ((o->q[i].y > p.y) != (o->q[j].y > p.y) && p.x < (o->q[j].x - o->q[i].x) * (p.y - o->q[i].y) / (o->q[j].y - o->q[i].y) + o->q[i].x) in = !in;
      return in;
    }
    default: return 0;
  }
}
static void random_solid(struct Obj *level) {
  static const int kinds[] = {T_BALL, T_BOX, T_TUBE, T_CONE, T_HYPER, T_PRISM, T_PYRAMID, T_BALL};
  struct Obj *o = obj_new(kinds[rand() % 8], 0);
  struct M m = mturn(v3(0, 0, 0), rv(1), rr(0, 6));
  const float s = rr(0.5f, 1.5f);
  m = mmul(&m, &(struct M){{{s, 0, 0, 0}, {0, s * rr(0.6f, 1.4f), 0, 0}, {0, 0, s * rr(0.6f, 1.6f), 0}}});
  { const struct V p = rv(0.8f); m.a[0][3] = p.x, m.a[1][3] = p.y, m.a[2][3] = p.z; }
  o->m = m;
  o->par[0] = o->type == T_HYPER ? rr(0.2f, 1.3f) : o->type == T_CONE || o->type == T_PYRAMID ? (rand() & 1 ? 0 : rr(0.1f, 2)) : 0;
  if (HAS_POINTS(o->type)) {
    static const struct V star[] = {{1, 0, 0}, {0.3f, 0.3f, 0}, {0, 1, 0}, {-0.3f, 0.3f, 0}, {-1, 0, 0}, {-0.2f, -0.4f, 0}, {0, -1, 0}};
    obj_points(o, 7, 1), memcpy(o->p, star, sizeof(star));
  }
  obj_add(level, o);
}
static void solids(void) { /* the first surface that a ray meets, against small steps along it */
  int i, j, k;
  for (i = 0; i < 150; ++i) {
    struct Obj *l = obj_new(T_LEVEL, 0);
    scene_new(), defaults();
    l->op = (u8)(i % 3);
    obj_add(world, l);
    random_solid(l);
    for (j = i % 4; j > 0; --j) random_solid(l);
    if (i % 5 == 4) { /* one inside the other */
      struct Obj *m = obj_new(T_LEVEL, 0);
      m->op = (u8)(rand() % 3), obj_add(l, m);
      random_solid(m), random_solid(m);
    }
    if (i % 2) { /* as triangles: the same, nearly */
      struct Obj *o = l->sub, *t;
      if (o->type == T_BOX || o->type == T_PRISM || (o->type == T_PYRAMID && o->par[0] == 0)) {
        o->q = o->p, t = to_tris(o);
        OKAY(t != 0);
        t->flags |= F_GHOST, obj_add(world, t);
      }
    }
    scene_eval(0);
    OKAY(!trace_begin(world));
    for (k = 0; k < 40; ++k) {
      const struct V o = vmul(unit(rv(1)), 6), d = unit(vsub(rv(1), o));
      struct V hit, n;
      const struct Obj *got = trace_pick(o, d, &hit, &n);
      const float at = got ? vlen(vsub(hit, o)) : 12;
      float t;
      int wrong = 0;
      for (t = 0; t < at - 0.01f; t += 0.02f) wrong += solid_at(l, vmad(o, d, t));
      OKAY(wrong <= 0);
      if (got) OKAY(solid_at(l, vmad(o, d, at + 0.0005f)) || solid_at(l, vmad(o, d, at + 0.002f)) || solid_at(l, vmad(o, d, at + 0.0001f)) || fabs1(vdot(n, d)) < 0.1f), OKAY(vdot(n, d) <= 0), NEAR(vlen(n), 1, 1e-3);
    }
    trace_end();
    { /* triangles turn their faces outwards, and there is no gap */
      struct Obj *o = l->sub;
      struct Tris t;
      float vol = 0;
      int c;
      OKAY(tris_of(o, &t, 1));
      for (c = 0; c < t.nt; ++c) vol += vdot(t.p[t.t[c * 3]], vcross(t.p[t.t[c * 3 + 1]], t.p[t.t[c * 3 + 2]])) / 6;
      {
        const double r = o->npar[0], want = o->type == T_BALL ? 4.18879 : o->type == T_BOX ? 8 : o->type == T_TUBE ? 3.14159 : o->type == T_CONE ? 3.14159 * (1 + r + r * r) / 3 : o->type == T_HYPER ? 3.14159 * (2 * r * r + (1 - r * r) * 2 / 3) : o->type == T_PRISM ? 1.26 : 1.26 * (1 + r + r * r) / 3;
        double area = 0;
        if (o->nu) {
          for (c = 0; c < o->nu; ++c) area += (double)(o->q[c].x * o->q[(c + 1) % o->nu].y - o->q[(c + 1) % o->nu].x * o->q[c].y) / 2;
          NEAR(vol, want / 1.26 * area, 1e-3);
        } else NEAR(vol / want, 1, 0.03);
      }
      tris_free(&t);
    }
  }
}

static struct Obj *ball_at(struct V p) { return put_at(T_BALL, p, v3(1, 1, 1), 0xFF0000); }
static struct V where(const struct Obj *o) { return point(&o->at, v3(0, 0, 0)); }
#define AT(o, X, Y, Z, e) NEAR(vlen(vsub(where(o), v3(X, Y, Z))), 0, e)
static void motion(void) {
  struct Obj *b, *me, *k, *c;
  int i;
  scene_new(), defaults(), mats_default();
  frames3 = 50, now3 = 0;
  b = ball_at(v3(1, 2, 3));
  me = animate(b, ME_KEYS);
  OKAY(b->up->type == T_LEVEL && b->up->up == world);
  me->mat = IP_LINEAR;
  scene_eval(0);
  { const struct M m = mmove(v3(0, 0, 0)); obj_move(b->up, &m); } /* makes a key at 0 */
  now3 = 50, scene_eval(50);
  { const struct M m = mmove(v3(10, 0, 0)); obj_move(b->up, &m); }
  OKAY(key_at(me, 0) && key_at(me, 50));
  scene_eval(25), AT(b, 6, 2, 3, 1e-4), scene_eval(50), AT(b, 11, 2, 3, 1e-4), scene_eval(80), AT(b, 11, 2, 3, 1e-4);
  me->flags |= F_LOOP, scene_eval(75), AT(b, 6, 2, 3, 1e-4), me->flags |= F_SUM, scene_eval(75), AT(b, 16, 2, 3, 1e-4), scene_eval(125), AT(b, 26, 2, 3, 1e-4);
  me->flags &= ~(u32)(F_LOOP | F_SUM);
  me->mat = IP_SMOOTH, scene_eval(25), AT(b, 6, 2, 3, 1e-3);
  now3 = 25; /* a turn in the middle does not move it */
  { const struct M m = mturn(obj_cog(b), v3(0, 1, 0), 1); struct M t = mturn(where(b), v3(0, 1, 0), 1); (void)m; obj_move(b->up, &t); }
  scene_eval(25), AT(b, 6, 2, 3, 1e-3);
  NEAR(key_at(me, 25)->m.a[1][0], 180 / PI, 0.01);
  /* inside another level that moves: dragging it still goes where the mouse goes */
  c = animate(b->up, ME_TURN);
  OKAY(c && c->up == b->up), c->par[4] = 1;
  now3 = 20, scene_eval(20);
  { const struct V p = where(b); const struct M m = mmove(v3(0.5f, 1, -2)); obj_move(b->up, &m), scene_eval(20), AT(b, p.x + 0.5f, p.y + 1, p.z - 2, 1e-3); }
  /* path */
  scene_new(), b = ball_at(v3(0, 1, 0)), me = animate(b, ME_PATH);
  k = obj_new(T_CURVE, 0), obj_points(k, 3, 1), k->p[1] = v3(4, 0, 0), k->p[2] = v3(4, 0, 8), k->w[1] = 0.25f, k->w[2] = 1, obj_add(me, k);
  scene_eval(0), AT(b, 0, 1, 0, 1e-4), scene_eval(12.5f), AT(b, 4, 1, 0, 1e-3), scene_eval(50), AT(b, 4, 1, 8, 1e-3), scene_eval(31.25f), AT(b, 4, 1, 4, 1e-3);
  me->flags |= F_FOLLOW, scene_eval(40);
  { const struct V x = turn(&b->at, v3(1, 0, 0)); NEAR(x.z, 1, 1e-2); }
  /* rotation about an axis */
  scene_new(), b = ball_at(v3(2, 0, 0)), me = animate(b, ME_TURN), k = pair(T_AXIS, v3(0, 0, 0), v3(0, 1, 0)), obj_out(k), obj_add(me, k);
  scene_eval(25), AT(b, -2, 0, 0, 1e-3), scene_eval(12.5f), AT(b, 0, 0, -2, 1e-3);
  /* time: twice as fast, and back */
  me = method_new(b->up, ME_TIME), me->par[5] = 50, me->par[6] = 0, scene_eval(37.5f), AT(b, 0, 0, -2, 1e-3);
  /* morph: shape, colour, and being gone */
  scene_new(), b = build_mesh(v3(0, 0, 0), v3(1, 0, 0), v3(0, 1, 0), 4, 4), obj_add(world, b), me = animate(b, ME_MORPH);
  k = build_mesh(v3(0, 0, 4), v3(3, 0, 0), v3(0, 1, 0), 4, 4), k->rgb = 0x404040, k->fade = 200, obj_add(me, k);
  scene_eval(25);
  NEAR(b->q[3].x, 2, 1e-4), NEAR(b->q[3].z, 2, 1e-4), OKAY(b->nrgb == 0x808080 && b->nfade == 100), NEAR(b->p[3].x, 1, 0);
  scene_eval(50), NEAR(b->q[3].z, 4, 1e-4), scene_eval(0), NEAR(b->q[3].z, 0, 1e-4);
  /* skeleton: bones keep their length, and what is near goes along */
  scene_new(), b = build_mesh(v3(-0.2f, 0, 0), v3(0.4f, 0, 0), v3(0, 3, 0), 3, 13), obj_add(world, b), me = animate(b, ME_BONES);
  k = obj_new(T_BONES, 0), obj_points(k, 4, 1);
  for (i = 0; i < 4; ++i) k->p[i] = v3(0, (float)i, 0);
  bones_limits(k), obj_add(me, k);
  scene_eval(0);
  OKAY(pose_at(me, 0, 1) != 0), c = pose_at(me, 50, 1), OKAY(c != 0);
  scene_eval(50);
  OKAY(reach(c, 3, v3(1.5f, 1.5f, 0)));
  NEAR(vlen(vsub(c->p[3], v3(1.5f, 1.5f, 0))), 0, 0.02);
  for (i = 0; i < 3; ++i) NEAR(vlen(vsub(c->p[i + 1], c->p[i])), 1, 1e-3);
  scene_eval(50);
  NEAR(vlen(vsub(point(&b->at, b->q[12 * 3 + 1]), v3(1.5f, 1.5f, 0))), 0, 0.05);
  scene_eval(0), NEAR(vlen(vsub(point(&b->at, b->q[12 * 3 + 1]), v3(0, 3, 0))), 0, 1e-3);
  for (i = 5; i < 50; i += 9) {
    int j;
    scene_eval((float)i);
    for (j = 0; j < 3; ++j) NEAR(vlen(vsub(k->q[j + 1], k->q[j])), 1, 1e-3);
  }
  reach(c, 3, v3(20, 0, 0)), NEAR(c->p[3].x, 3, 0.1); /* as far as it can */
  for (i = 0; i < 4; ++i) c->p[i] = v3(0, (float)i, 0), c->w[i * BONE_W + 1] = -30, c->w[i * BONE_W + 2] = 30;
  for (i = 0; i < 20; ++i) {
    int j;
    reach(c, 3, rv(3));
    for (j = 1; j < 3; ++j) OKAY(facos(vdot(vsub(c->p[j], c->p[j - 1]), vsub(c->p[j + 1], c->p[j]))) < 75 * PI / 180);
  }
  /* shrink a net onto a ball */
  scene_new(), b = build_mesh(v3(-0.5f, 3, -0.5f), v3(1, 0, 0), v3(0, 0, 1), 5, 5), obj_add(world, b), me = animate(b, ME_SHRINK);
  k = ball_at(v3(0, 0, 0)), obj_out(k), obj_add(me, k), k = pair(T_AXIS, v3(0, 3, 0), v3(0, -3, 0)), obj_out(k), obj_add(me, k);
  scene_eval(50);
  for (i = 0; i < 25; ++i) NEAR(vlen(b->q[i]), 1, 1e-3);
  scene_eval(25), NEAR(b->q[12].y, 2, 1e-3);
  me->par[4] = SH_BALL, k->p[0] = v3(0, 0, 0), scene_eval(50);
  for (i = 0; i < 25; ++i) NEAR(vlen(b->q[i]), 1, 1e-3);
  /* a cube that turns stands on its edge */
  scene_new(), b = put_at(T_BOX, v3(0, 7, 0), v3(1, 1, 1), 1), me = animate(b, ME_TURN), k = pair(T_AXIS, v3(0, 7, 0), v3(0, 7, 1)), obj_out(k), obj_add(me, k), me->par[4] = 0.25f;
  c = obj_new(T_METHOD, "stand"), c->kind = ME_GROUND, c->par[1] = 50, c->par[3] = 1, obj_after(me, c);
  k = put_at(T_RECT, v3(0, 1, 0), v3(9, 9, 1), 1), obj_out(k), k->m = maxes(v3(0, 1, 0), v3(9, 0, 0), v3(0, 0, -9), v3(0, 1, 0)), obj_add(c, k);
  scene_eval(0), AT(b, 0, 2, 0, 1e-3), scene_eval(25), AT(b, 0, 1 + 1.41421f, 0, 1e-3), scene_eval(50), AT(b, 0, 2, 0, 1e-3);
}

static struct Obj *curve_of(const struct V *p, int n, u32 flags) {
  struct Obj *c = obj_new(T_CURVE, 0);
  obj_points(c, n, 1), memcpy(c->p, p, (size_t)n * sizeof(*p)), c->flags = flags;
  obj_add(world, c);
  return c;
}
static void builders(void) { /* shapes made from others, against what they should measure */
  const struct V line[3] = {{2, 0, 0}, {2, 1, 0}, {2, 3, 0}}, square[4] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}}, way[4] = {{0, 0, 0}, {0, 0, 4}, {0, 0, 7}, {0, 0, 9}};
  struct Obj *o, *c, *d, *two[2], *l;
  struct Tris t = {0};
  struct V lo, hi;
  float area = 0, volume = 0;
  int i, k, n;
  scene_new();
  /* lathe: a tube of radius 2, straight and rounded; half around it is open */
  for (k = 0; k < 2; ++k) {
    o = build_lathe(line, 3, v3(0, 0, 0), v3(0, 1, 0), 24, 2 * PI, k), OKAY(o && o->nu == 24 && o->nv == 3 && (o->flags & F_CLOSED_U));
    obj_add(world, o), scene_eval(0), OKAY(tris_of(o, &t, 1)), OKAY(!t.bad && t.nt > 90);
    for (i = 0; i < t.np; ++i) NEAR(hypot((double)t.p[i].x, (double)t.p[i].z), 2, k ? 0.01 : 1e-4), OKAY(t.p[i].y > -1e-4f && t.p[i].y < 3.0001f);
    for (i = 0; i < t.np && t.n; ++i) NEAR(vlen(t.n[i]), 1, 1e-3), OKAY(fabs1(vdot(t.n[i], unit(v3(t.p[i].x, 0, t.p[i].z)))) > 0.98f);
    tris_free(&t);
  }
  o = build_lathe(line, 3, v3(0, 0, 0), v3(0, 1, 0), 7, PI, 0), OKAY(!(o->flags & F_CLOSED_U)), NEAR(o->p[6].x, -2, 1e-4), obj_free(o);
  /* sweep: a square along a line is a box; each section stays as large */
  c = curve_of(square, 4, F_CLOSED), d = curve_of(way, 4, 0), scene_eval(0);
  o = build_sweep(c, d), OKAY(o && o->nu == 4 && o->nv == 4);
  for (i = 0; i < 16; ++i) NEAR(hypot((double)o->p[i].x, (double)o->p[i].y), 1.41421, 1e-3), NEAR(o->p[i].z, way[i / 4].z, 1e-3);
  obj_free(o);
  /* skin: through two squares, also when they do not have the same number of points */
  obj_out(d), obj_free(d), d = curve_of(square, 4, F_CLOSED), d->m = mmove(v3(0, 0, 5)), scene_eval(0);
  two[0] = c, two[1] = d, o = build_skin(two, 2), OKAY(o && o->nu == 4 && o->nv == 2), NEAR(o->p[5].z, 5, 1e-4), NEAR(o->p[5].x, 1, 1e-4), obj_free(o);
  OKAY(mesh_finer(d)), scene_eval(0), OKAY(d->nu == 8), o = build_skin(two, 2), OKAY(o && o->nu == 8 && (o->flags & F_CLOSED_U)), obj_free(o);
  /* helix */
  o = build_helix(v3(0, 0, 0), v3(0, 6, 0), 2, 3, 24), OKAY(o && o->nu == 73);
  obj_add(world, o), scene_eval(0);
  for (i = 2; i < 99; ++i) { const struct V p = curve_at(o, (float)i / 100); NEAR(hypot((double)p.x, (double)p.z), 2, 0.02), NEAR(p.y, 0.06 * i, 0.08); }
  /* torus: surface and volume */
  o = build_torus(v3(1, 2, 3), v3(0, 0, 1), 3, 1, 24, 32), obj_add(world, o), scene_eval(0), OKAY(tris_of(o, &t, 0));
  for (i = 0; i < t.nt; ++i) {
    const struct V a = vsub(t.p[t.t[i * 3]], v3(1, 2, 3)), b = vsub(t.p[t.t[i * 3 + 1]], v3(1, 2, 3)), e = vsub(t.p[t.t[i * 3 + 2]], v3(1, 2, 3));
    area += vlen(vcross(vsub(b, a), vsub(e, a))) / 2, volume += vdot(a, vcross(b, e)) / 6;
  }
  NEAR(area, 4 * PI * PI * 3, 3), NEAR(fabs1(volume), 2 * PI * PI * 3, 2), tris_free(&t);
  OKAY(obj_bounds(o, &lo, &hi)), NEAR(lo.x, -3, 0.3), NEAR(hi.x, 5, 0.3), NEAR(hi.z, 4, 0.2);
  /* finer: the same surface with more points; its sections are curves on it */
  n = o->nu, k = o->nv, OKAY(mesh_finer(o)), OKAY(o->nu == n * 2 && o->nv == k * 2), scene_eval(0);
  for (i = 0; i < o->nu * o->nv; ++i) {
    const struct V a = vsub(o->p[i], v3(1, 2, 3));
    NEAR(hypot(hypot((double)a.x, (double)a.y) - 3, (double)a.z), 1, 0.03);
  }
  l = obj_new(T_LEVEL, 0), obj_add(world, l), OKAY(mesh_curves(o, l) == o->nv), OKAY(l->sub->nu == o->nu && (l->sub->flags & F_CLOSED));
  /* every solid as triangles; they all have an area, and the corners are on the solid */
  for (k = T_RECT; k <= T_HYPER; ++k) {
    d = put_at(k, v3(0, 0, 0), v3(1, 1, 1), 1);
    if (HAS_POINTS(k)) obj_points(d, 4, 1), memcpy(d->p, square, sizeof(square));
    scene_eval(0), o = to_tris(d), OKAY(o && o->ntri > 0);
    for (i = 0; o && i < o->ntri * 3; ++i) OKAY(o->tri[i] >= 0 && o->tri[i] < o->nu);
    for (i = 0; o && i < o->nu; ++i) OKAY(fabs1(o->p[i].x) < 1.01f && fabs1(o->p[i].y) < 1.01f && fabs1(o->p[i].z) < 1.01f);
    obj_free(o);
  }
  /* curve through its points: where the knots are; and round corners */
  for (k = 0; k < 2; ++k) {
    struct V p[6];
    for (i = 0; i < 6; ++i) p[i] = v3((float)i, rr(-2, 2), rr(-2, 2));
    c = curve_of(p, 6, k ? F_CLOSED : 0), OKAY(curve_through(c)), OKAY(c->flags & F_SPLINE), scene_eval(0);
    for (i = k; i < 6 - k; ++i) NEAR(vlen(vsub(spline_at(c->p, 6, (float)i / (k ? 6.0f : 5.0f), k, 1), p[i])), 0, 1e-3);
  }
  c = curve_of(square, 4, F_CLOSED), memset(c->mark, 1, 4), OKAY(points_round(c, 0.5f, 6)), OKAY(c->nu == 24);
  for (i = 0; i < c->nu; ++i) {
    const double x = fabs((double)c->p[i].x) - 0.5, y = fabs((double)c->p[i].y) - 0.5;
    NEAR(hypot(x, y), 0.5, 1e-3);
  }
  /* the same seed gives the same landscape and tree; other ones differ. Water is flat */
  {
    struct Land a = land;
    struct Tree e = tree;
    a.size = 4, a.seed = 3, a.water = 0.3f;
    o = build_land(v3(0, 0, 0), v3(8, 0, 0), v3(0, 0, -8), &a), d = build_land(v3(0, 0, 0), v3(8, 0, 0), v3(0, 0, -8), &a);
    OKAY(o && d && o->nu == 17 && !memcmp(o->p, d->p, 289 * sizeof(struct V))), obj_free(d);
    a.seed = 4, d = build_land(v3(0, 0, 0), v3(8, 0, 0), v3(0, 0, -8), &a), OKAY(memcmp(o->p, d->p, 289 * sizeof(struct V)) != 0), obj_free(d);
    for (i = 0; i < 289; ++i) OKAY(o->p[i].x > -0.01f && o->p[i].x < 8.01f && fabs1(o->p[i].y) < 20);
    obj_free(o);
    e.seed = 2, o = build_tree(v3(0, 0, 0), v3(0, 3, 0), 0.2f, &e, 0), OKAY(o && o->sub);
    for (n = 0, c = o->sub; c; c = obj_walk(c, o)) ++n;
    OKAY(n > 10), d = build_tree(v3(0, 0, 0), v3(0, 3, 0), 0.2f, &e, 0), OKAY(same_tree(o, d)), obj_free(d);
    e.levels = 9, e.twigs = 6, d = build_tree(v3(0, 0, 0), v3(0, 3, 0), 0.2f, &e, 0), OKAY(d != 0); /* it stops in time */
    for (n = 0, c = d->sub; c; c = obj_walk(c, d)) ++n;
    OKAY(n <= 6001), obj_free(d), obj_free(o);
  }
}

static void pictures(void) { /* every mode and effect gives a picture, the same one each time, and stays in its memory */
  enum { W = 48, H = 40 };
  px *const p = mem_get(W * H * 4 + 16), *const q = mem_get(W * H * 4 + 16);
  int i, k;
  struct Eye e;
  demo(), scene_eval(0);
  p[W * H] = 0x12345678;
  for (k = 0; k < 14; ++k) {
    long sum = 0;
    u32 first;
    int differs = 0;
    defaults(), R.aa = 1;
    if (k < 5) R.mode = k;
    if (k == 6) R.step = 2;
    if (k == 7) R.super = 2;
    if (k == 8) R.fog = 1;
    if (k == 9) R.aa = 3;
    if (k == 10) R.depth = 1;
    if (k == 11) R.back = BG_FADE + 1;
    if (k == 12) R.gamma = 22;
    if (k == 13) R.limit = 0;
    OKAY(!render_picture(0, p, W, H, 1, 1, 0)), OKAY(!render_picture(0, q, W, H, 1, 1, 0));
    OKAY(!memcmp(p, q, W * H * 4) && p[W * H] == 0x12345678);
    for (first = p[0], i = 0; i < W * H; ++i) differs += p[i] != first, sum += (p[i] & 255) + (p[i] >> 8 & 255) + (p[i] >> 16 & 255);
    OKAY(differs > W * H / (k == RM_WIRE ? 20 : 4)), OKAY(sum / (W * H) > 30 && sum / (W * H) < 740);
  }
  OKAY(eye_camera(&e)), p[W * H] = 0x12345678, solid_picture(&e, p, W, W, H, 1, 0x203040);
  for (i = k = 0; i < W * H; ++i) k += p[i] != 0x203040;
  OKAY(k > W * H / 4 && k < W * H && p[W * H] == 0x12345678);
  mem_put(p), mem_put(q);
}

static float area_of_all(void) {
  struct Obj *o;
  float a = 0;
  int i;
  for (o = world; o; o = obj_walk(o, world))
    if (IS_SOLID(o->type)) {
      struct Tris t;
      OKAY(tris_of(o, &t, 1));
      for (i = 0; i < t.np; ++i) t.p[i] = point(&o->at, t.p[i]);
      for (i = 0; i < t.nt; ++i) a += vlen(vcross(vsub(t.p[t.t[i * 3 + 1]], t.p[t.t[i * 3]]), vsub(t.p[t.t[i * 3 + 2]], t.p[t.t[i * 3]]))) / 2;
      tris_free(&t);
    }
  return a;
}
static void damage(const char *from, const char *to, int times) { /* nothing may happen but a message, and all memory comes back */
  int n, i, k;
  u8 *const d = file_read(from, &n);
  long was;
  OKAY(d != 0);
  scene_new(), mats_default();
  was = host_memory;
  for (i = 0; i < times && d; ++i) {
    const int cut = i % 4 ? n : rand() % n;
    FILE *const f = fopen(to, "wb");
    u8 *const c = mem_get((u32)n);
    memcpy(c, d, (size_t)n);
    for (k = rand() % 8; k >= 0; --k) c[rand() % (k & 1 ? MIN(n, 400) : n)] = (u8)(i & 1 ? rand() : "0123456789 \n-.e"[rand() % 15]);
    fwrite(c, 1, (size_t)cut, f), fclose(f);
    mem_put(c);
    host_limit = i % 5 ? 1L << 40 : host_memory + n * 2 + rand() % (n * 8 + 100000);
    scene_load(to, 0);
    host_limit = 1L << 40;
    if (i % 3 == 0) scene_eval(0), scene_load(to, 1);
    scene_new(), mats_default();
  }
  mem_put(d);
  undo_forget();
  OKAY(host_memory <= was);
  if (host_memory > was) printf("  %ld bytes are lost with %s\n", host_memory - was, from);
}
static void formats(const char *dir) { /* out to every format and back in again */
  int i;
  for (i = 0; i < NFORMS3; ++i) {
    char a[300], b[300];
    struct V lo, hi, l2, h2;
    float size, size2;
    struct Obj *o;
    const char *e;
    demo();
    while ((o = obj_find(world, T_CAMERA, 0)) || (o = obj_find(world, T_LIGHT, 0))) obj_out(o), obj_free(o);
    scene_eval(0);
    obj_bounds(world, &lo, &hi), size = area_of_all();
    snprintf(a, 300, "%s/all%s", dir, forms3[i].ending), snprintf(b, 300, "%s/bad%s", dir, forms3[i].ending);
    e = model_save(a);
    if (e) printf("  %s: %s\n", a, e);
    OKAY(!e);
    scene_new(), mats_default();
    e = scene_load(a, 0);
    if (e) printf("  %s: %s\n", a, e);
    OKAY(!e);
    scene_eval(0);
    obj_bounds(world, &l2, &h2), size2 = area_of_all();
    NEAR(vlen(vsub(lo, l2)), 0, 0.06), NEAR(vlen(vsub(hi, h2)), 0, 0.06), NEAR(size2 / size, 1, 0.01);
    e = scene_load(a, 1); /* beside it */
    OKAY(!e), scene_eval(0);
    NEAR(area_of_all() / size, 2, 0.02);
    demo();
    while (world->sub->next) o = world->sub->next, obj_out(o), obj_free(o); /* something small, for more rounds */
    obj_unpick(), world->sub->sel = 1;
    put_at(T_BOX, v3(0, 0, 0), v3(1, 1, 1), 0x3060C0), put_at(T_TUBE, v3(2, 0, 0), v3(1, 1, 1), 0xC06030);
    OKAY(!model_save(a));
    damage(a, b, 120);
  }
}
static void file_kept(const char *dir) { /* what cannot be written does not harm what is there */
  char a[300], b[300];
  struct Out o = {0, 0, 0, 0};
  u8 *d;
  int n, i;
  snprintf(a, 300, "%s/kept", dir), snprintf(b, 300, "%s/nyx-new.tmp", dir);
  for (i = 0; i < 3000; ++i) w8(&o, 7);
  OKAY(!out_file(&o, a)), OKAY(file_read(b, &n) == 0);
  o.p = 0, o.n = o.room = 0;
  for (i = 0; i < 5000; ++i) w8(&o, 9);
  OKAY(!out_file(&o, a)), OKAY(file_read(b, &n) == 0);
  d = file_read(a, &n);
  OKAY(d && n == 5000 && d[4999] == 9), mem_put(d);
  o.p = 0, o.n = o.room = 0;
  for (i = 0; i < 100; ++i) w8(&o, 5);
  OKAY(!out_file(&o, a)), d = file_read(a, &n);
  OKAY(d && n == 100 && d[99] == 5), mem_put(d);
  OKAY(!mkdir(b, 0777)); /* now the new one cannot be written: the old one stays */
  o.p = 0, o.n = o.room = 0;
  for (i = 0; i < 200; ++i) w8(&o, 4);
  OKAY(out_file(&o, a) != 0), d = file_read(a, &n);
  OKAY(d && n == 100 && d[99] == 5), mem_put(d);
  OKAY(!rmdir(b));
}

static void scene_for_disk(const char *name) { /* the example that comes with the program: the demo, and things move */
  struct Obj *me, *k;
  int i;
  demo();
  me = animate(obj_find(world, T_LEVEL, "ring"), ME_TURN), me->par[4] = 1;
  k = pair(T_AXIS, v3(0, 1.3f, -0.6f), v3(0, 2.3f, -0.6f)), obj_out(k), obj_add(me, k);
  me = animate(obj_find(world, T_LEVEL, "lamp"), ME_PATH), me->flags |= F_LOOP;
  k = obj_new(T_CURVE, "way"), obj_points(k, 8, 1), k->flags = F_SPLINE | F_CLOSED;
  for (i = 0; i < 8; ++i) k->p[i] = v3(0.2f + 1.9f * sinf((float)i * PI / 4), 0.5f + 0.35f * (float)(i & 1), 2.2f + 1.9f * cosf((float)i * PI / 4));
  for (i = 0; i < 8 && k->w; ++i) k->w[i] = (float)i / 8;
  obj_add(me, k);
  R.aa = 2, now3 = 0, scene_eval(0);
  { const char *const e = scene_save(name); printf("%s\n", e ? e : "fine"); }
}

#define W0 128
static void library(const char *dir) { /* the materials that come with the program */
  static px pic[W0 * W0];
  char a[300];
  int g, i, k, all = 0, room;
  struct Mat m, old;
  struct Obj *l, *o;
  for (g = 0; g < lib_groups(); ++g)
    for (i = 0; i < lib_count(g); ++i, ++all) {
      int g2, i2, same_ = 0, dull = 1, x;
      const char *const n = lib_name(g, i);
      OKAY(strlen(n) < 24);
      for (g2 = 0; g2 < lib_groups(); ++g2)
        for (i2 = 0; i2 < lib_count(g2); ++i2) same_ += str_same(lib_name(g2, i2), n);
      if (same_ != 1) printf("%s: %d times\n", n, same_);
      OKAY(same_ == 1);
      OKAY(lib_find(n, &m) && !strcmp(m.name, n) && m.col < NHC && m.bum < NHB);
      OKAY(!mat_picture(&m, 0xC05040, pic, W0, W0));
      for (x = 1; x < W0 * W0; ++x) dull &= pic[x] == pic[0];
      if (dull && (m.col || m.bum)) printf("%s: %06x\n", n, pic[0]);
      OKAY(!dull || (!m.col && !m.bum));
      if (dull && m.flags & MF_BASE) OKAY(pic[0] == m.base);
      if (m.col || m.bum) { /* side by side there is no seam: the step over the edge is not larger than others */
        long edge = 0, inner = 0, e2 = 0, in2 = 0;
        int y, q;
#define STEP(p, q) (labs((long)((p) >> 16 & 255) - (long)((q) >> 16 & 255)) + labs((long)((p) >> 8 & 255) - (long)((q) >> 8 & 255)))
        for (y = 0; y < W0; ++y) {
          long most = 0, most2 = 0;
          edge += STEP(pic[y * W0], pic[y * W0 + W0 - 1]), e2 += STEP(pic[y], pic[(W0 - 1) * W0 + y]);
          for (q = 0; q < W0 - 1; ++q) {
            const long s1 = STEP(pic[y * W0 + q], pic[y * W0 + q + 1]), s2 = STEP(pic[q * W0 + y], pic[q * W0 + W0 + y]);
            if (s1 > most) most = s1;
            if (s2 > most2) most2 = s2;
          }
          inner += most, in2 += most2;
        }
        OKAY(edge <= inner + W0 && e2 <= in2 + W0);
      }
    }
  OKAY(all > 200);
  /* a colour that it has, in the scene, in the quick picture, after saving */
  scene_new(), mats_default();
  room = nmats;
  OKAY(lib_find("Oak Boards", &m) && mat_use(&m) == room && mat_use(&m) == room && nmats == room + 1);
  mats[room].mirror = 50;
  OKAY(mat_use(&m) == room + 1 && !strcmp(mats[room + 1].name, "Oak Boards 2"));
  l = obj_new(T_LEVEL, 0), o = obj_new(T_MAP, 0), o->mat = room, obj_add(l, o), o = obj_new(T_BALL, 0), obj_add(l, o), obj_add(world, l);
  scene_eval(0);
  OKAY(look_of(o) == m.base);
  snprintf(a, 300, "%s/own.nmat", dir);
  old = mats[room];
  OKAY(!mats_save(a));
  mats_default(), mats[2].shine = 1;
  k = nmats;
  OKAY(!mats_load(a) && nmats == k + 3);
  i = mat_find("Oak Boards");
  OKAY(i >= 0 && mats[i].base == old.base && mats[i].rgb3 == old.rgb3 && mats[i].mirror == 50 && mats[i].col == HC_PLANKS && mats[i].bum == HB_PLANKS && mats[i].ca == old.ca);
  OKAY(!mats_load(a) && nmats == k + 3); /* they are there already */
  OKAY(scene_load(a, 0) != 0);           /* but it is no scene */
  for (i = 0; i < 400; ++i) { /* damaged */
    FILE *f = fopen(a, "r+b");
    const int at = rand() % 2000, c0 = (fseek(f, at, SEEK_SET), fgetc(f));
    fseek(f, at, SEEK_SET), fputc(rand() & 255, f), fclose(f);
    mats_default(), mats_load(a);
    OKAY(nmats >= 19 && nmats <= MAXMATS);
    f = fopen(a, "r+b"), fseek(f, at, SEEK_SET), fputc(c0, f), fclose(f);
  }
  /* only the texture */
  mats_default(), lib_find("Ruby", &m), lib_find("Red Bricks", &old), mat_texture(&m, &old);
  OKAY(m.clear == 72 && m.col == HC_BRICK && m.base == old.base && m.flags & MF_BOX && !strcmp(m.name, "Ruby"));
  while (mat_add(&m) >= 0) {}
  OKAY(nmats == MAXMATS && mat_use(&old) == -1);
  scene_new(), mats_default();
}

int main(int argc, char **argv) {
  if (argc == 3) return scene_for_disk(argv[2]), 0;
  if (argc == 4) return damage(argv[2], argv[3], 150), printf("%ld checks, %ld failed\n", checks, bad), bad != 0; /* any other model: test3 DIRECTORY FILE DAMAGED */
  if (argc < 5) {
    const char *const d = argc > 1 ? argv[1] : ".";
    maths(), solids(), motion(), builders(), pictures(), files(d), formats(d), file_kept(d), library(d);
  }
  else {
    demo();
    const int w = atoi(argv[3]), h = atoi(argv[4]);
    px *p = mem_get((u32)(w * h) * 4);
    double t = now();
    const char *e;
    if (argc > 5) R.mode = atoi(argv[5]);
    if (argc > 6) now3 = (float)atof(argv[6]);
    e = render_picture(0, p, w, h, 1, 1, 0);
    printf("%s: %.2f s, %ld rays\n", e ? e : "fine", now() - t, trace_rays);
    save_ppm(argv[2], p, w, h);
    mem_put(p);
  }
  printf("%ld checks, %ld failed\n", checks, bad);
  return bad != 0;
}
