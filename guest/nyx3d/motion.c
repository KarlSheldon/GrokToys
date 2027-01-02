/* Methods. For a given time they say where everything is and what shape it has. */
#include "n3d.h"

int frames3 = 50, fps3 = 25, auto_key = 1;
float now3;
const char *const method_names[NMETHODS] = {"keyframes", "path", "rotation", "morph", "skeleton", "shrink", "surface", "time"};

/* ---- time ---- */

static float loop_time(const struct Obj *me, float frame, int *rounds) {
  const float from = me->par[0], to = me->par[1];
  float t = to > from ? (frame - from) / (to - from) : frame >= to ? 1 : 0;
  int whole_;
  if (!(me->flags & F_LOOP)) t = clampf(t, 0, 1);
  t = t * MAX(me->par[3], 0.0f) + me->par[2];
  whole_ = whole(t);
  if (whole_ && t == (float)whole_ && !(me->flags & F_LOOP)) --whole_; /* the end, not the start of another round */
  *rounds = whole_;
  return t - (float)whole_;
}
float method_time(const struct Obj *me, float frame) {
  int rounds;
  return loop_time(me, frame, &rounds);
}
static float key_time(const struct Obj *me, float frame) { /* the frame of the keys that it stands for */
  return me->par[0] + method_time(me, frame) * (me->par[1] - me->par[0]);
}

/* ---- keys ---- */

struct M key_matrix(const float *k, struct V pivot) { /* place, turn, size, skew */
  const float d = PI / 180;
  const struct V o = v3(0, 0, 0);
  struct M s = maxes(o, v3(k[6], 0, 0), v3(k[9] * k[7], k[7], 0), v3(k[10] * k[8], k[11] * k[8], k[8])), r, m;
  r = mturn(o, v3(1, 0, 0), k[3] * d), s = mmul(&r, &s);
  r = mturn(o, v3(0, 1, 0), k[4] * d), s = mmul(&r, &s);
  r = mturn(o, v3(0, 0, 1), k[5] * d), s = mmul(&r, &s);
  m = mmove(vmul(pivot, -1)), m = mmul(&s, &m);
  r = mmove(v3(pivot.x + k[0], pivot.y + k[1], pivot.z + k[2]));
  return mmul(&r, &m);
}
void key_split(const struct M *m, struct V pivot, float *k) {
  struct V x = v3(m->a[0][0], m->a[1][0], m->a[2][0]), y = v3(m->a[0][1], m->a[1][1], m->a[2][1]), z = v3(m->a[0][2], m->a[1][2], m->a[2][2]);
  const struct V p = vsub(point(m, pivot), pivot);
  float a[3], xy, xz, yz;
  int i;
  k[0] = p.x, k[1] = p.y, k[2] = p.z;
  /* m = turn * triangle: the columns one after another */
  k[6] = vlen(x), x = unit(x);
  xy = vdot(x, y), y = vmad(y, x, -xy);
  k[7] = vlen(y), y = unit(y);
  xz = vdot(x, z), yz = vdot(y, z), z = vmad(vmad(z, x, -xz), y, -yz);
  k[8] = vlen(z), z = unit(z);
  if (vdot(vcross(x, y), z) < 0) k[8] = -k[8], z = vmul(z, -1);
  k[9] = k[7] > EPS ? xy / k[7] : 0;
  k[10] = fabs1(k[8]) > EPS ? xz / k[8] : 0, k[11] = fabs1(k[8]) > EPS ? yz / k[8] : 0;
  /* Rz * Ry * Rx */
  a[1] = fatan2(-x.z, root(x.x * x.x + x.y * x.y));
  if (fabs1(x.z) < 0.99999f) a[0] = fatan2(y.z, z.z), a[2] = fatan2(x.y, x.x);
  else a[0] = 0, a[2] = fatan2(-y.x, y.y);
  { /* of the two ways to say it, and of all the turns, the one nearest to before */
    float b[3] = {a[0] + PI, PI - a[1], a[2] + PI}, da = 0, db = 0;
    for (i = 0; i < 3; ++i) {
      const float was = k[3 + i];
      a[i] *= 180 / PI, b[i] *= 180 / PI;
      a[i] += 360 * (float)whole((was - a[i]) / 360 + 0.5f), b[i] += 360 * (float)whole((was - b[i]) / 360 + 0.5f);
      da += fabs1(a[i] - was), db += fabs1(b[i] - was);
    }
    for (i = 0; i < 3; ++i) k[3 + i] = db < da - 0.01f ? b[i] : a[i];
  }
}
struct Obj *key_at(const struct Obj *me, float frame) {
  struct Obj *k;
  const float t = key_time(me, frame);
  for (k = me->sub; k; k = k->next)
    if (k->type == T_KEY && fabs1(k->par[0] - t) < 0.01f) return k;
  return 0;
}
static void keys_now(const struct Obj *me, float t, float *out) {
  const struct Obj *k[4] = {0, 0, 0, 0}, *c; /* the two before and the two after */
  int i;
  for (c = me->sub; c; c = c->next) {
    if (c->type != T_KEY) continue;
    if (c->par[0] <= t) {
      if (!k[1] || c->par[0] > k[1]->par[0]) k[1] = c;
    } else if (!k[2] || c->par[0] < k[2]->par[0]) k[2] = c;
  }
  if (!k[1] && !k[2]) {
    for (i = 0; i < 12; ++i) out[i] = i >= 6 && i < 9 ? 1.0f : 0.0f;
    return;
  }
  if (!k[1] || !k[2] || me->mat == IP_STEP) {
    copy_mem(out, k[1] ? flat((struct M *)&k[1]->m) : flat((struct M *)&k[2]->m), 48);
    return;
  }
  for (c = me->sub; c; c = c->next) {
    if (c->type != T_KEY) continue;
    if (c->par[0] < k[1]->par[0] && (!k[0] || c->par[0] > k[0]->par[0])) k[0] = c;
    if (c->par[0] > k[2]->par[0] && (!k[3] || c->par[0] < k[3]->par[0])) k[3] = c;
  }
  {
    const float t1 = k[1]->par[0], t2 = k[2]->par[0], d = t2 - t1, f = (t - t1) / d;
    for (i = 0; i < 12; ++i) {
      const float a = flat((struct M *)&k[1]->m)[i], b = flat((struct M *)&k[2]->m)[i];
      if (me->mat == IP_LINEAR) out[i] = a + (b - a) * f;
      else { /* through the keys, without a jolt even where they are not evenly spaced */
        const float v = b - a;
        const float s1 = k[0] ? (b - flat((struct M *)&k[0]->m)[i]) * d / (t2 - k[0]->par[0]) : v, s2 = k[3] ? (flat((struct M *)&k[3]->m)[i] - a) * d / (k[3]->par[0] - t1) : v;
        const float s1_ = k[0] ? s1 : (3 * v - s2) * 0.5f, s2_ = k[3] ? s2 : (3 * v - s1) * 0.5f;
        out[i] = a + f * (s1_ + f * ((3 * v - 2 * s1_ - s2_) + f * (s1_ + s2_ - 2 * v)));
      }
    }
  }
}
struct Obj *key_add(struct Obj *me, float frame) {
  struct Obj *k = key_at(me, frame);
  char b[24];
  if (k) return k;
  k = obj_new(T_KEY, 0);
  if (!k) return 0;
  k->par[0] = key_time(me, frame);
  keys_now(me, k->par[0], flat((struct M *)&k->m));
  str_num(str_add(b, "key "), (int)(k->par[0] + 0.5f));
  obj_rename(k, b);
  obj_add(me, k);
  return k;
}

/* ---- skeletons ---- */

static struct Obj *next_bones(const struct Obj *me, const struct Obj *after) {
  struct Obj *c = after ? after->next : me->sub;
  while (c && c->type != T_BONES) c = c->next;
  return c;
}
static void fix_lengths(const struct Obj *rest, struct Obj *b) { /* bones do not stretch */
  const struct Obj *r;
  struct Obj *c;
  int i;
  for (i = 1; i < b->nu && i < rest->nu; ++i) {
    const struct V d = vsub(b->q[i], b->q[i - 1]);
    const float want = vlen(vsub(rest->p[i], rest->p[i - 1])), l = vlen(d);
    if (l > EPS && fabs1(l - want) > want * 1e-4f) {
      const struct V move = vmul(d, want / l - 1);
      int j;
      for (j = i; j < b->nu; ++j) b->q[j] = vadd(b->q[j], move);
    }
  }
  for (r = rest->sub, c = b->sub; r && c; r = r->next, c = c->next) fix_lengths(r, c);
}
static void own_points(struct Obj *o) {
  const u32 n = (u32)(o->nu * o->nv) * sizeof(*o->q);
  if (o->q_own || !n) return;
  o->q = mem_get(n);
  if (!o->q) {
    o->q = o->p;
    return;
  }
  copy_mem(o->q, o->p, n);
  o->q_own = 1;
}
static void pose_mix(struct Obj *to, const struct Obj *a, const struct Obj *b, float f) {
  struct Obj *c;
  const struct Obj *x, *y;
  int i;
  own_points(to);
  for (i = 0; i < to->nu && i < a->nu && i < b->nu && to->q_own; ++i) to->q[i] = vmix(a->p[i], b->p[i], f);
  for (c = to->sub, x = a->sub, y = b->sub; c && x && y; c = c->next, x = x->next, y = y->next) pose_mix(c, x, y, f);
}
#define MAXBONES 128
static struct Bone { struct V a, d; struct M m; float len2, tight; } bone[MAXBONES];
static int nbones;
static void bones_take(const struct Obj *rest, const struct Obj *b) {
  struct M turn_ = same;
  struct V was = v3(0, 0, 0);
  int i;
  for (i = 0; i + 1 < rest->nu && i + 1 < b->nu && nbones < MAXBONES; ++i) {
    struct Bone *k = &bone[nbones++];
    struct M t;
    const struct V d1 = vsub(b->q[i + 1], b->q[i]);
    k->a = rest->p[i], k->d = vsub(rest->p[i + 1], rest->p[i]);
    k->len2 = MAX(vdot(k->d, k->d), 1e-12f);
    k->tight = MAX(rest->w[i * BONE_W], 0.5f);
    t = mswing(i ? turn(&turn_, k->d) : k->d, d1); /* along the chain, so that nothing twists */
    turn_ = mmul(&t, &turn_);
    k->m = turn_;
    was = vsub(b->q[i], turn(&turn_, k->a));
    k->m.a[0][3] = was.x, k->m.a[1][3] = was.y, k->m.a[2][3] = was.z;
  }
  {
    const struct Obj *r, *c;
    for (r = rest->sub, c = b->sub; r && c; r = r->next, c = c->next) bones_take(r, c);
  }
}
static struct V bones_bend(struct V p) {
  struct V sum = v3(0, 0, 0);
  float all = 0;
  int i;
  for (i = 0; i < nbones; ++i) {
    const struct Bone *k = &bone[i];
    const struct V d = vsub(p, k->a);
    const float t = clampf(vdot(d, k->d) / k->len2, 0, 1), r2 = vdot(vmad(d, k->d, -t), vmad(d, k->d, -t)) / k->len2 + 1e-4f;
    float w = 1 / (r2 * r2);
    if (k->tight != 1) w = k->tight == 2 ? w * w : fpow(w, k->tight);
    sum = vmad(sum, point(&k->m, p), w);
    all += w;
  }
  return all > 0 ? vmul(sum, 1 / all) : p;
}
static struct M bones_rigid(struct V p) { /* for a thing without points: as the nearest bone moves */
  float best = FAR;
  int i, at = 0;
  for (i = 0; i < nbones; ++i) {
    const struct V d = vsub(p, bone[i].a), e = vmad(d, bone[i].d, -clampf(vdot(d, bone[i].d) / bone[i].len2, 0, 1));
    if (vdot(e, e) < best) best = vdot(e, e), at = i;
  }
  return nbones ? bone[at].m : same;
}
struct Obj *pose_at(struct Obj *me, float frame, int make) {
  struct Obj *rest = next_bones(me, 0), *b, *c;
  const float t = key_time(me, frame);
  if (!rest) return 0;
  for (b = next_bones(me, rest); b; b = next_bones(me, b))
    if (fabs1(b->par[0] - t) < 0.01f) return b;
  if (!make || !(b = obj_copy(rest))) return 0;
  b->par[0] = t;
  obj_add(me, b);
  scene_eval(frame); /* rest->q is how it is now */
  {
    struct Obj *r = rest;
    for (c = b; c && r; c = obj_walk(c, b), r = obj_walk(r, rest))
      if (c->nu == r->nu) copy_mem(c->p, r->q, (u32)c->nu * sizeof(*c->p));
  }
  return b;
}
void bones_limits(struct Obj *b) {
  int i;
  for (i = 0; i < b->nu; ++i) {
    float *w = b->w + i * BONE_W;
    w[0] = 2, w[1] = -180, w[2] = 180, w[3] = -180, w[4] = 180, w[5] = 0;
  }
}

/* The joint goes to a place, and the others follow: each in turn, from the last to the first, turns so that it points there. */
static void limb_turn(struct Obj *b, int from, const struct M *m) {
  struct Obj *c;
  int i;
  struct V anchor[16];
  int n = 0, at[16];
  for (c = b->sub; c && n < 16; c = c->next, ++n) { /* the joint that a branch hangs on */
    float best = FAR;
    at[n] = 0;
    if (c->type != T_BONES || !c->nu) continue;
    anchor[n] = c->p[0];
    for (i = 0; i < b->nu; ++i) {
      const struct V d = vsub(b->p[i], anchor[n]);
      if (vdot(d, d) < best) best = vdot(d, d), at[n] = i;
    }
  }
  for (i = from + 1; i < b->nu; ++i) b->p[i] = point(m, b->p[i]);
  for (c = b->sub, i = 0; c && i < n; c = c->next, ++i)
    if (c->type == T_BONES && c->nu && at[i] > from) {
      c->p[0] = point(m, c->p[0]);
      limb_turn(c, 0, m);
    }
}
int reach(struct Obj *b, int joint, struct V to) {
  int round_, i;
  struct M back;
  if (!b->nu || joint < 0 || joint >= b->nu || !minv(&b->at, &back)) return 0;
  to = point(&back, to);
  if (!joint) { /* the root takes all along */
    const struct M m = mmove(vsub(to, b->p[0]));
    b->p[0] = to;
    limb_turn(b, 0, &m);
    return 1;
  }
  for (round_ = 0; round_ < 24; ++round_) {
    const struct V left = vsub(to, b->p[joint]);
    if (vdot(left, left) < 1e-8f) break;
    for (i = joint - 1; i >= 0; --i) {
      const float *w = b->w + i * BONE_W;
      const struct V a = vsub(b->p[joint], b->p[i]), c = vsub(to, b->p[i]), axis = vcross(a, c);
      const float s = vlen(axis), full = fatan2(s, vdot(a, c)), angle = full * (1 - clampf(w[5], 0, 0.98f));
      const struct M m = mturn(b->p[i], axis, angle);
      if (s < 1e-9f) continue;
      if (i && (w[1] > -179 || w[2] < 179)) { /* the angle to the bone before, seen in the plane of the bend */
        const struct V u = vsub(b->p[i], b->p[i - 1]), v = vsub(point(&m, b->p[i + 1]), b->p[i]), n = vcross(u, v);
        float bend = fatan2(vlen(n), vdot(u, v)) * (180 / PI);
        const float big = fabs1(n.x) > fabs1(n.y) && fabs1(n.x) > fabs1(n.z) ? n.x : fabs1(n.y) > fabs1(n.z) ? n.y : n.z;
        if (big < 0) bend = -bend;
        if (bend < w[1] || bend > w[2]) continue;
      }
      limb_turn(b, i, &m);
    }
  }
  return 1;
}

/* ---- what the methods do ---- */

static void carry(struct Obj *o, const struct M *m) { /* everything in it moves */
  struct Obj *c;
  o->at = mmul(m, &o->at);
  o->by = mmul(m, &o->by);
  for (c = o->sub; c; c = c->next) carry(c, m);
}
static void bend_all(struct Obj *o, struct V (*f)(struct V p), struct M (*rigid)(struct V p)) {
  struct Obj *c;
  struct M back;
  int i;
  const int n = o->nu * o->nv;
  if (o->type == T_METHOD || o->type == T_KEY) return;
  if (n && o->type != T_PRISM && o->type != T_PYRAMID && o->type != T_POLY && minv(&o->at, &back)) {
    own_points(o);
    for (i = 0; i < n && o->q_own; ++i) o->q[i] = point(&back, f(point(&o->at, o->q[i])));
  } else if (o->type != T_LEVEL && rigid) {
    const struct V p = point(&o->at, v3(0, 0, o->type == T_TUBE || o->type == T_CONE || o->type == T_PRISM || o->type == T_PYRAMID ? 0.5f : 0));
    const struct M m = rigid(p);
    o->at = mmul(&m, &o->at);
    o->by = mmul(&m, &o->by);
  }
  for (c = o->sub; c; c = c->next) bend_all(c, f, rigid);
}

static u32 rgb_mix(u32 a, u32 b, float f) { return mix(a, b, (int)(f * 256 + 0.5f)); }
static void morph_one(struct Obj *o, const struct Obj *a, const struct Obj *b, float f, int what) {
  const struct Obj *x, *y;
  struct Obj *c;
  int i, j;
  const int n = o->nu * o->nv;
  if (o->type != a->type || o->type != b->type) return;
  if (what & MO_SHAPE) {
    for (i = 0; i < 3; ++i)
      for (j = 0; j < 4; ++j) o->now.a[i][j] = a->m.a[i][j] + (b->m.a[i][j] - a->m.a[i][j]) * f;
    o->at = o->now;
    for (i = 0; i < 8; ++i) o->npar[i] = a->par[i] + (b->par[i] - a->par[i]) * f;
    if (n && n == a->nu * a->nv && n == b->nu * b->nv) {
      own_points(o);
      for (i = 0; i < n && o->q_own; ++i) o->q[i] = vmix(a->p[i], b->p[i], f);
    }
  }
  if (what & MO_COLOUR) o->nrgb = rgb_mix(a->rgb, b->rgb, f);
  if (what & MO_FADE) o->nfade = a->fade + (int)((float)(b->fade - a->fade) * f);
  for (c = o->sub, x = a->sub, y = b->sub; c && x && y; c = c->next, x = x->next, y = y->next) morph_one(c, x, y, f, what);
}
static void morph3(struct Obj *me, struct Obj *level, float t) { /* the things in the level are the first shape, what the method holds the others */
  const struct Obj *shape[64];
  struct Obj *o, *c;
  int n = 1, i, j = 0;
  const int closed = (me->flags & F_LOOP) != 0;
  float f;
  shape[0] = 0;
  for (c = me->sub; c && n < 64; c = c->next)
    if (c->type != T_KEY) shape[n++] = c;
  if (n < 2) return;
  f = t * (float)(closed ? n : n - 1);
  i = CLAMP(whole(f), 0, n - 1);
  f = me->mat == IP_STEP ? 0 : f - (float)i;
  if (me->mat == IP_SMOOTH) f = f * f * (3 - 2 * f);
  for (o = level->sub; o; o = o->next) {
    const struct Obj *pair[2];
    int k;
    if (o->type == T_METHOD) continue;
    for (k = 0; k < 2; ++k) {
      const struct Obj *s = shape[(i + k) % n];
      int skip = j;
      if (!s) s = o;
      else if (s->type == T_LEVEL && (o->type != T_LEVEL || j || o->next)) {
        for (s = s->sub; s && (s->type == T_METHOD || skip); s = s->next)
          if (s->type != T_METHOD) --skip;
      } else if (j) s = 0;
      pair[k] = s;
    }
    ++j;
    if (i == n - 1 && !closed) pair[1] = pair[0];
    if (pair[0] && pair[1]) morph_one(o, pair[0], pair[1], f, (int)me->par[7] ? (int)me->par[7] : MO_SHAPE | MO_COLOUR | MO_FADE);
  }
}

static struct Obj *shrink_to;
static int shrink_kind;
static float shrink_t;
static struct V shrink_dir, shrink_at;
static void shrink_all(struct Obj *o) {
  struct Obj *c;
  const int n = o->nu * o->nv;
  int i;
  if (o->type == T_METHOD) return;
  if (n && (o->type == T_MESH || o->type == T_TRIS || o->type == T_CURVE)) {
    struct V *t = mem_get((u32)n * sizeof(*t));
    own_points(o);
    if (t && o->q_own) {
      copy_mem(t, o->q, (u32)n * sizeof(*t));
      if (shrink_onto(t, n, &o->at, shrink_to, shrink_kind, shrink_dir, shrink_at))
        for (i = 0; i < n; ++i) o->q[i] = vmix(o->q[i], t[i], shrink_t);
    }
    mem_put(t);
  }
  for (c = o->sub; c; c = c->next) shrink_all(c);
}

/* How far down it can go until it touches the surface, seen from its lowest points. */
static struct V *feet;
static int nfeet, feet_room;
static void foot(struct V p, int down) {
  (void)down;
  if (nfeet < feet_room) feet[nfeet++] = p;
}
static struct M stand_on(struct Obj *level, struct Obj *floor_, int follow) {
  struct Obj *c;
  struct V up = v3(0, 1, 0), lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR), a, b;
  struct M r = same;
  float best = FAR;
  int i, step;
  for (c = level->sub; c; c = c->next)
    if (c->type != T_METHOD && obj_bounds(c, &a, &b)) lo = v3(MIN(lo.x, a.x), MIN(lo.y, a.y), MIN(lo.z, a.z)), hi = v3(MAX(hi.x, b.x), MAX(hi.y, b.y), MAX(hi.z, b.z));
  if (lo.x > hi.x || trace_begin(floor_)) return r;
  if (follow) { /* upright on the surface below its middle */
    struct V hit, n;
    const struct V mid = v3((lo.x + hi.x) * 0.5f, hi.y + 1e4f, (lo.z + hi.z) * 0.5f);
    if (trace_pick(mid, v3(0, -1, 0), &hit, &n)) {
      if (n.y < 0) n = vmul(n, -1);
      r = mswing(up, n);
      up = n;
      r = mturn(vmix(lo, hi, 0.5f), vcross(v3(0, 1, 0), n), facos(n.y));
      if (n.y > 0.99999f) r = same;
    }
  }
  feet_room = 4000, nfeet = 0;
  feet = mem_get((u32)feet_room * sizeof(*feet));
  for (c = level->sub; c && feet; c = c->next) {
    struct Obj *o;
    if (c->type == T_METHOD) continue;
    for (o = c; o; o = obj_walk(o, c)) obj_wires(o, foot, 0);
  }
  step = MAX(nfeet / 250, 1);
  for (i = 0; i < nfeet; i += step) {
    const struct V p = point(&r, feet[i]);
    struct V hit, n;
    if (trace_pick(vmad(p, up, 1e4f), vmul(up, -1), &hit, &n)) best = MIN(best, vdot(vsub(p, hit), up));
  }
  mem_put(feet);
  trace_end();
  if (best < FAR) {
    const struct M m = mmove(vmul(up, -best));
    r = mmul(&m, &r);
  }
  return r;
}

/* The matrix of a method; 0 when it has done its work in another way. */
static int method_matrix(struct Obj *me, struct Obj *level, float frame, struct M *m) {
  int rounds, k;
  const float t = loop_time(me, frame, &rounds);
  struct Obj *c;
  float v[12];
  struct M end;
  *m = same;
  switch (me->kind) {
    case ME_KEYS:
      if (!key_at(me, me->par[0]) && !obj_find(me, T_KEY, 0)) return 0;
      keys_now(me, me->par[0] + t * (me->par[1] - me->par[0]), v);
      *m = key_matrix(v, obj_cog(level));
      if (rounds > 0 && me->flags & F_SUM) keys_now(me, me->par[1], v), end = key_matrix(v, obj_cog(level));
      break;
    case ME_PATH: {
      struct V from, p, was;
      struct M r = same, s;
      int i, n;
      for (c = me->sub; c && c->type != T_CURVE && c->type != T_AXIS; c = c->next) {}
      if (!c || c->nu < 2) return 0;
      from = point(&c->at, curve_at(c, 0));
      p = point(&c->at, curve_at(c, c->type == T_CURVE ? curve_time(c, t, me->mat) : t));
      if (me->flags & F_FOLLOW) {
        was = vsub(point(&c->at, curve_at(c, 0.01f)), from);
        n = 2 + (int)(t * 48);
        for (i = 1; i <= n; ++i) { /* little by little, so that it does not roll */
          const float f = clampf(t * (float)i / (float)n, 0.005f, 0.995f);
          const struct V d = vsub(point(&c->at, curve_at(c, f + 0.005f)), point(&c->at, curve_at(c, f - 0.005f)));
          if (vdot(d, d) < 1e-16f) continue;
          s = mswing(was, d);
          r = mmul(&s, &r);
          was = d;
        }
        {
          const struct V q = obj_cog(level), a = vsub(q, turn(&r, q));
          r.a[0][3] = a.x, r.a[1][3] = a.y, r.a[2][3] = a.z;
        }
      }
      s = mmove(vsub(p, from));
      *m = mmul(&s, &r);
      if (rounds > 0 && me->flags & F_SUM) end = mmove(vsub(point(&c->at, curve_at(c, 1)), from));
      break;
    }
    case ME_TURN: {
      struct V o = obj_cog(level), d = v3(0, 1, 0);
      for (c = me->sub; c && c->type != T_AXIS; c = c->next) {}
      if (c && c->nu > 1) o = point(&c->at, c->q[0]), d = vsub(point(&c->at, c->q[1]), o);
      *m = mturn(o, d, t * me->par[4] * (2 * PI));
      end = mturn(o, d, me->par[4] * (2 * PI));
      break;
    }
    case ME_GROUND:
      for (c = me->sub; c && !IS_SOLID(c->type) && c->type != T_LEVEL; c = c->next) {}
      if (!c) return 0;
      *m = stand_on(level, c, (me->flags & F_FOLLOW) != 0);
      return 1;
    default: return 0;
  }
  if (me->flags & F_SUM && (me->kind == ME_KEYS || me->kind == ME_PATH || me->kind == ME_TURN))
    for (k = 0; k < rounds && k < 1000; ++k) *m = mmul(&end, m);
  return 1;
}

static void eval(struct Obj *o, float frame);
static void eval_level(struct Obj *level, float frame) {
  struct Obj *c, *me;
  struct M m;
  for (me = level->sub; me; me = me->next)
    if (me->type == T_METHOD && me->kind == ME_TIME && !(me->flags & F_HIDE)) {
      float t = method_time(me, frame);
      if (me->mat == IP_SMOOTH) t = t * t * (3 - 2 * t);
      frame = me->par[5] + t * (me->par[6] - me->par[5]);
    }
  for (c = level->sub; c; c = c->next) eval(c, frame);
  for (me = level->sub; me; me = me->next) {
    if (me->type != T_METHOD || me->flags & F_HIDE) continue;
    if (me->kind == ME_MORPH) morph3(me, level, method_time(me, frame));
    else if (me->kind == ME_BONES) {
      struct Obj *rest = next_bones(me, 0), *a = 0, *b = 0, *k;
      const float t = key_time(me, frame);
      if (!rest) continue;
      for (k = next_bones(me, rest); k; k = next_bones(me, k)) {
        if (k->par[0] <= t) {
          if (!a || k->par[0] > a->par[0]) a = k;
        } else if (!b || k->par[0] < b->par[0]) b = k;
      }
      if (!a && !b) continue;
      if (!a) a = b;
      if (!b) b = a;
      {
        float f = b == a ? 0 : (t - a->par[0]) / (b->par[0] - a->par[0]);
        if (me->mat == IP_SMOOTH) f = f * f * (3 - 2 * f);
        pose_mix(rest, a, b, me->mat == IP_STEP ? 0 : f);
      }
      fix_lengths(rest, rest);
      nbones = 0;
      bones_take(rest, rest);
      for (c = level->sub; c; c = c->next) bend_all(c, bones_bend, bones_rigid);
    } else if (me->kind == ME_SHRINK) {
      struct Obj *to, *axis;
      for (to = me->sub; to && !IS_SOLID(to->type) && to->type != T_LEVEL; to = to->next) {}
      for (axis = me->sub; axis && axis->type != T_AXIS; axis = axis->next) {}
      if (!to) continue;
      shrink_to = to;
      shrink_kind = me->kind == ME_SHRINK ? (int)me->par[4] : 0;
      shrink_t = method_time(me, frame);
      if (me->mat == IP_SMOOTH) shrink_t = shrink_t * shrink_t * (3 - 2 * shrink_t);
      shrink_at = axis && axis->nu > 1 ? point(&axis->at, axis->q[0]) : obj_cog(to);
      shrink_dir = axis && axis->nu > 1 ? vsub(point(&axis->at, axis->q[1]), shrink_at) : v3(0, -1, 0);
      if (shrink_t > 0)
        for (c = level->sub; c; c = c->next) shrink_all(c);
    }
  }
  for (me = level->sub; me; me = me->next) {
    if (me->type != T_METHOD || me->flags & F_HIDE || !method_matrix(me, level, frame, &m)) continue;
    for (c = level->sub; c && c != me; c = c->next) carry(c, &m); /* methods before it too */
    for (c = me->next; c; c = c->next)
      if (c->type != T_METHOD) carry(c, &m);
  }
}
static void eval(struct Obj *o, float frame) {
  int i;
  if (o->q_own) mem_put(o->q);
  o->q = o->p;
  o->q_own = 0;
  o->now = o->at = o->m;
  o->by = same;
  for (i = 0; i < 8; ++i) o->npar[i] = o->par[i];
  o->nrgb = o->rgb, o->nfade = o->fade;
  if (o->type == T_KEY) return;
  eval_level(o, frame);
}
void scene_eval(float frame) { eval(world, frame); }

/* ---- making them ---- */

struct Obj *method_new(struct Obj *level, int kind) {
  struct Obj *me = obj_new(T_METHOD, method_names[kind]), *c, *last = 0;
  if (!me) return 0;
  me->kind = (u8)kind;
  me->par[1] = (float)frames3, me->par[3] = 1;
  me->par[4] = kind == ME_TURN ? 1 : 0;
  me->par[5] = 0, me->par[6] = (float)frames3;
  me->mat = kind == ME_KEYS || kind == ME_BONES ? IP_SMOOTH : IP_LINEAR;
  for (c = level->sub; c && c->type == T_METHOD; c = c->next) last = c;
  if (last) obj_after(last, me);
  else me->next = level->sub, level->sub = me, me->up = level;
  return me;
}
struct Obj *method_around(const struct Obj *o, int kind) {
  const struct Obj *l = o->type == T_LEVEL ? o : o->up;
  if (l && o->up && o->type != T_LEVEL) { /* only if it is the level of this thing, not of many others */
    const struct Obj *c;
    int n = 0;
    for (c = l->sub; c; c = c->next) n += c->type != T_METHOD && c->type != T_MAP;
    if (n > 1) return 0;
  }
  if (l) {
    struct Obj *c;
    for (c = l->sub; c; c = c->next)
      if (c->type == T_METHOD && c->kind == kind && !(c->flags & F_HIDE)) return c;
  }
  return 0;
}
struct Obj *animate(struct Obj *o, int kind) {
  struct Obj *level = o;
  if (o->type != T_LEVEL) {
    struct Obj *before, *up = o->up;
    level = obj_new(T_LEVEL, o->name);
    if (!level) return 0;
    for (before = up->sub; before != o && before->next != o; before = before->next) {}
    if (before == o) obj_out(o), level->next = up->sub, up->sub = level, level->up = up;
    else obj_out(o), obj_after(before, level);
    obj_add(level, o);
  }
  return method_new(level, kind);
}
