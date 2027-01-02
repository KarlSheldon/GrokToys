/* Scene files, and the models of other programs.
 *
 * A scene is "FORM" size "NY3D" with these chunks, numbers with the high byte first, fractions as
 * IEEE single:
 *   HEAD  version (1), frames, frames in a second, current frame
 *   REND  the settings for pictures
 *   MATS  number of materials, and each of them
 *   TREE  the objects: what it is, its name, place and points, the number of things in it, then those
 * A reader takes as many numbers as a chunk has, so that later versions can add some.
 */
#include "n3d.h"

char scene_name[PATH];

/* ---- writing and reading the same list ---- */

struct Pipe { struct Out *out; const u8 *p; int left, bad; }; /* out: writes, else reads */
static void io32(struct Pipe *f, void *v) {
  u32 x;
  if (f->out) {
    copy_mem(&x, v, 4);
    w32(f->out, x);
  } else if (f->left < 4) f->bad = 1, f->left = 0;
  else {
    x = r32(f->p), f->p += 4, f->left -= 4;
    copy_mem(v, &x, 4);
  }
}
static void io32s(struct Pipe *f, void *v, int n) {
  u8 *p = v;
  for (; n > 0 && !f->bad; --n, p += 4) io32(f, p);
}
static void io_floats(struct Pipe *f, float *v, int n) {
  io32s(f, v, n);
  if (!f->out)
    for (; n > 0; --n, ++v)
      if (!(*v > -1e12f && *v < 1e12f)) *v = 0; /* what is not a number, too */
}
static void io_text(struct Pipe *f, char *s, int n) { /* n: a multiple of four */
  int i;
  if (f->out) {
    int end = 0;
    for (i = 0; i < n; ++i) {
      if (!s[i]) end = 1;
      w8(f->out, end ? 0 : (u8)s[i]);
    }
  } else if (f->left < n) f->bad = 1;
  else {
    copy_mem(s, f->p, (u32)n);
    s[n - 1] = 0;
    f->p += n, f->left -= n;
  }
}
static u32 chunk(struct Out *o, const char *id) {
  w32(o, r32((const u8 *)id)), w32(o, 0);
  return o->n;
}
static void chunk_end(struct Out *o, u32 at) { patch32(o, at - 4, o->n - at); }

static void io_render(struct Pipe *f, struct Render *r) {
  int *const v[] = {&r->mode, &r->w, &r->h, &r->aa, &r->limit, &r->super, &r->step, &r->depth, &r->ambient, &r->back, (int *)&r->sky, (int *)&r->ground,
                    &r->fog, &r->fog_from, &r->fog_to, (int *)&r->fog_rgb, &r->glow, &r->blur, &r->flare, &r->fields, &r->focus, &r->gamma, &r->ax, &r->ay};
  int i;
  io_text(f, r->backdrop, PATH), io_text(f, r->around, PATH);
  for (i = 0; i < COUNT(v) && (f->out || f->left >= 4); ++i) io32(f, v[i]);
  if (!f->out) {
    r->mode = CLAMP(r->mode, 0, RM_NORMAL), r->w = CLAMP(r->w, 0, MAXW), r->h = CLAMP(r->h, 0, MAXH), r->aa = CLAMP(r->aa, 1, 8), r->limit = CLAMP(r->limit, 1, 255);
    r->super = CLAMP(r->super, 0, 8), r->step = CLAMP(r->step, 1, 16), r->depth = CLAMP(r->depth, 0, 20), r->ambient = CLAMP(r->ambient, 0, 100), r->back = CLAMP(r->back, 0, BG_AROUND);
    r->blur = CLAMP(r->blur, 0, 100), r->gamma = CLAMP(r->gamma, 1, 40), r->ax = CLAMP(r->ax, 0, 100), r->ay = CLAMP(r->ay, 0, 100), r->fog = CLAMP(r->fog, 0, 100);
    r->sky &= RGB_MASK, r->ground &= RGB_MASK, r->fog_rgb &= RGB_MASK;
    if (r->ax * r->ay == 0 || r->ax > r->ay * 4 || r->ay > r->ax * 4) r->ax = r->ay = 0;
  }
}
static void io_mat(struct Pipe *f, struct Mat *m) {
  int *const v[] = {(int *)&m->flags, (int *)&m->rgb, (int *)&m->cut, &m->spec, &m->shine, &m->mirror, &m->clear, &m->bend, &m->fog, &m->bump, &m->glow, &m->glow_b, &m->edge, &m->col, &m->bum, &m->sco};
  float *const k[] = {&m->freq_x, &m->freq_y, &m->ca, &m->cb, &m->ba, &m->bb, &m->sa, &m->sb};
  int i;
  io_text(f, m->name, 24), io_text(f, m->file, PATH);
  for (i = 0; i < COUNT(v); ++i) io32(f, v[i]);
  for (i = 0; i < COUNT(k); ++i) io_floats(f, k[i], 1);
  if (!f->out) {
    m->tex = -1;
    m->spec = CLAMP(m->spec, 0, 100), m->shine = CLAMP(m->shine, 0, 100), m->mirror = CLAMP(m->mirror, 0, 100), m->clear = CLAMP(m->clear, 0, 100), m->bend = CLAMP(m->bend, 20, 400);
    m->fog = CLAMP(m->fog, 0, 100), m->bump = CLAMP(m->bump, -100, 100), m->glow = CLAMP(m->glow, 0, 100), m->glow_b = CLAMP(m->glow_b, 0, 100), m->edge = CLAMP(m->edge, 0, 50);
    m->col = CLAMP(m->col, 0, NHC - 1), m->bum = CLAMP(m->bum, 0, NHB - 1), m->sco = CLAMP(m->sco, 0, NHS - 1);
    m->rgb &= RGB_MASK, m->cut &= RGB_MASK;
  }
}

static int objects_left;
static int io_obj(struct Pipe *f, struct Obj **at, int depth) { /* with all in it; 0: no memory or a bad file */
  struct Obj *o = *at, *c;
  int head[8], n, per, kids = 0, i, h;
  char name[24] = {0};
  if (f->out) {
    for (c = o->sub; c; c = c->next) ++kids;
    head[0] = o->type | o->op << 8 | o->kind << 16 | o->sel << 24, head[1] = (int)(o->flags | (o == here ? 0x80000000u : 0)), head[2] = (int)o->rgb, head[3] = o->fade, head[4] = o->nu, head[5] = o->nv, head[6] = o->ntri, head[7] = o->mat;
    copy_mem(name, o->name, 24);
  }
  io32s(f, head, 8), io_text(f, name, 24);
  if (f->bad || depth > 60 || --objects_left < 0) return 0;
  if (!f->out) {
    if ((head[0] & 255) >= NTYPES) return 0;
    o = *at = obj_new(head[0] & 255, name);
    if (!o) return 0;
    o->op = (u8)CLAMP(head[0] >> 8 & 255, 0, OP_SUB), o->kind = (u8)(head[0] >> 16 & 255), o->sel = head[0] >> 24 != 0;
    o->flags = (u32)head[1] & 0x7FFFFFFF, o->rgb = (u32)head[2] & RGB_MASK, o->fade = CLAMP(head[3], 0, 255), o->mat = head[7];
    if (head[1] < 0 && o->type == T_LEVEL) here = o;
    if (o->type == T_METHOD && o->kind >= NMETHODS) return 0;
    if (o->type == T_MAP && (o->kind > MAP_DISC || o->mat < 0)) return 0;
    if (o->type == T_LIGHT && o->kind > L_SPOT) o->kind = 0;
    n = head[4] > 0 && head[5] > 0 ? head[4] * head[5] : 0;
    if (head[4] < 0 || head[5] < 0 || head[4] > 1000000 || head[5] > 1000000 || (u64)head[4] * (u64)head[5] > (u64)(f->left / 12) || head[6] < 0 || head[6] > f->left / 12) return 0;
    if (o->type != T_MESH && head[5] > 1) return 0;
    if (n && !obj_points(o, head[4], head[5])) return 0;
    if ((o->ntri = o->type == T_TRIS ? head[6] : 0) != 0 && !(o->tri = mem_get((u32)o->ntri * 12))) return 0;
  }
  n = o->nu * o->nv, per = o->type == T_BONES ? BONE_W : 1;
  io_floats(f, flat(&o->m), 12), io_floats(f, o->par, 8);
  if (n) io_floats(f, &o->p[0].x, n * 3), io_floats(f, o->w, n * per);
  if (o->ntri) io32s(f, o->tri, o->ntri * 3);
  for (i = 0; i < n; i += 32) { /* marks */
    int b = 0;
    if (f->out)
      for (h = 0; h < 32 && i + h < n; ++h) b |= (int)((u32)(o->mark[i + h] != 0) << h);
    io32(f, &b);
    if (!f->out)
      for (h = 0; h < 32 && i + h < n; ++h) o->mark[i + h] = (u8)((u32)b >> h & 1);
  }
  io32(f, &kids);
  if (f->bad) return 0;
  if (!f->out) {
    for (i = 0; i < o->ntri * 3; ++i)
      if (o->tri[i] < 0 || o->tri[i] >= n) return 0;
    for (i = 0; i < kids; ++i) {
      struct Obj *k = 0;
      const int ok = io_obj(f, &k, depth + 1);
      if (k) obj_add(o, k);
      if (!ok) return 0;
    }
  } else
    for (c = o->sub; c; c = c->next)
      if (!io_obj(f, &c, depth + 1)) return 0;
  return 1;
}

int scene_pack(struct Out *o) {
  struct Pipe f = {0, 0, 0, 0};
  u32 form, at;
  int i, v[4];
  struct Obj *top = world;
  f.out = o;
  form = chunk(o, "FORM"), w32(o, r32((const u8 *)"NY3D"));
  at = chunk(o, "HEAD");
  v[0] = 1, v[1] = frames3, v[2] = fps3, v[3] = (int)now3;
  io32s(&f, v, 4);
  chunk_end(o, at), at = chunk(o, "REND");
  io_render(&f, &R);
  chunk_end(o, at), at = chunk(o, "MATS");
  w32(o, (u32)nmats);
  for (i = 0; i < nmats; ++i) io_mat(&f, &mats[i]);
  chunk_end(o, at), at = chunk(o, "TREE");
  objects_left = 0x7FFFFFFF;
  if (!io_obj(&f, &top, 0)) o->bad = 1;
  chunk_end(o, at), chunk_end(o, form);
  return !o->bad;
}

static void set_here(struct Obj *top) { here = top; }
const char *scene_unpack(const u8 *d, int n, int insert) {
  static struct Mat got[MAXMATS];
  int ngot = 0, i, to[MAXMATS];
  const u8 *end = d + n;
  struct Obj *tree_ = 0, *was_here = here, *o;
  struct Render r = R;
  int v[4] = {1, frames3, fps3, (int)now3}, ok = 1;
  if (n < 12 || r32(d) != r32((const u8 *)"FORM") || r32(d + 8) != r32((const u8 *)"NY3D")) return "This is no scene.";
  for (d += 12; end - d >= 8 && ok;) {
    const u32 id = r32(d), size = r32(d + 4);
    struct Pipe f = {0, 0, 0, 0};
    d += 8;
    if (size > (u32)(end - d)) return obj_free(tree_), here = was_here, file_cut;
    f.p = d, f.left = (int)size;
    if (id == r32((const u8 *)"HEAD")) {
      io32s(&f, v, MIN((int)size / 4, 4));
      if (v[0] > 1) ok = 0;
    } else if (id == r32((const u8 *)"REND")) io_render(&f, &r), ok = !f.bad;
    else if (id == r32((const u8 *)"MATS")) {
      io32(&f, &ngot);
      if (ngot < 0 || ngot > MAXMATS) ok = 0, ngot = 0;
      for (i = 0; i < ngot && !f.bad; ++i) io_mat(&f, &got[i]);
      ok &= !f.bad;
    } else if (id == r32((const u8 *)"TREE") && !tree_) {
      objects_left = 200000;
      ok = io_obj(&f, &tree_, 0);
    }
    d += size;
  }
  if (!ok || !tree_ || tree_->type != T_LEVEL) {
    obj_free(tree_), here = was_here;
    return ok && !tree_ ? "There are no objects in it." : "The scene is damaged, or there is not enough memory.";
  }
  if (insert) { /* next to what is there, with its materials; those that are the same are not taken twice */
    for (i = 0; i < ngot; ++i) {
      const int k = mat_find(got[i].name);
      to[i] = k;
      if (k >= 0) {
        struct Mat a = mats[k];
        a.tex = got[i].tex, a.used = got[i].used;
        if (!same_longs((const u32 *)(void *)&a.flags, (const u32 *)(void *)&got[i].flags, 4) || a.col != got[i].col || a.mirror != got[i].mirror || a.clear != got[i].clear || !str_same(a.file, got[i].file)) to[i] = -1;
      }
      if (to[i] < 0) to[i] = mat_add(&got[i]);
      if (to[i] < 0) to[i] = 0;
    }
    for (o = tree_; o; o = obj_walk(o, tree_))
      if (o->type == T_MAP) o->mat = o->mat < ngot ? to[o->mat] : 0;
    here = was_here;
    obj_unpick();
    tree_->flags &= ~(u32)F_OPEN;
    tree_->sel = 1;
    obj_add(here, tree_);
    return 0;
  }
  {
    struct Obj *level = obj_inside(here, tree_) ? here : tree_;
    obj_free(world);
    world = tree_;
    set_here(level);
  }
  frames3 = CLAMP(v[1], 1, 100000), fps3 = CLAMP(v[2], 1, 100), now3 = (float)CLAMP(v[3], 0, 100000);
  R = r;
  if (ngot) {
    nmats = ngot;
    for (i = 0; i < ngot; ++i) mats[i] = got[i];
  } else mats_default();
  mat_now = MIN(mat_now, nmats - 1);
  return 0;
}

const char *scene_save(const char *name) {
  struct Out o = {0, 0, 0, 0};
  if (!scene_pack(&o)) {
    mem_put(o.p);
    return no_memory;
  }
  return out_file(&o, name);
}
const char *scene_load(const char *name, int insert) {
  int n;
  u8 *d = file_read(name, &n);
  const char *e;
  if (!d) return "The file cannot be read.";
  e = n > 12 && r32(d) == r32((const u8 *)"FORM") && r32(d + 8) == r32((const u8 *)"NY3D") ? scene_unpack(d, n, insert) : 0;
  if (!e && !(n > 12 && r32(d) == r32((const u8 *)"FORM") && r32(d + 8) == r32((const u8 *)"NY3D"))) {
    mem_put(d);
    return model_load(name);
  }
  mem_put(d);
  ++scene_changed;
  return e;
}

/* ---- models: a list of points and faces grows while the file is read ---- */

struct Grow { struct V *p; int np, rp; int *t; int nt, rt; };
static int more(void **at, int *room, int want, u32 size) {
  void *p;
  int n = *room ? *room : 256;
  if (want <= *room) return 1;
  while (n < want) n *= 2;
  p = mem_get((u32)n * size);
  if (!p) return 0;
  copy_mem(p, *at, (u32)*room * size);
  mem_put(*at);
  *at = p, *room = n;
  return 1;
}
static int part_end(struct Obj *level, const struct Grow *g, int from, const char *name, u32 rgb) { /* the faces from `from` on become an object, with the points that they use */
  struct Obj *o;
  int *to, i, n = 0;
  if (g->nt <= from) return 1;
  o = obj_new(T_TRIS, name && *name ? name : 0);
  to = mem_get((u32)g->np * 4 + 4);
  if (!o || !to) return obj_free(o), mem_put(to), 0;
  for (i = from * 3; i < g->nt * 3; ++i)
    if (!to[g->t[i]]) to[g->t[i]] = ++n;
  if (!obj_points(o, n, 1) || !(o->tri = mem_get((u32)(g->nt - from) * 12))) return obj_free(o), mem_put(to), 0;
  o->ntri = g->nt - from;
  for (i = from * 3; i < g->nt * 3; ++i) {
    o->tri[i - from * 3] = to[g->t[i]] - 1;
    o->p[to[g->t[i]] - 1] = g->p[g->t[i]];
  }
  o->rgb = rgb;
  o->flags = F_SMOOTH;
  mem_put(to);
  obj_add(level, o);
  return 1;
}

static const char *line_word(const char *s, const char *end, char *to, int room) { /* the next word of this line */
  while (s < end && (*s == ' ' || *s == '\t')) ++s;
  while (s < end && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') {
    if (room > 1) *to++ = *s, --room;
    ++s;
  }
  *to = 0;
  return s;
}
struct Kd { char name[32]; u32 rgb; };
static struct Kd *kds;
static int nkds, rkds;
static void mtl_read(const char *obj_name, const char *file) { /* only the colours */
  char path[PATH], w[64];
  int i, n, at = 0;
  char *d, *end;
  const char *s;
  for (i = 0; obj_name[i] && i < PATH - 1; ++i)
    if (path[i] = obj_name[i], obj_name[i] == '/' || obj_name[i] == ':') at = i + 1;
  for (i = 0; file[i] && at + i < PATH - 1; ++i) path[at + i] = file[i];
  path[at + i] = 0;
  d = (char *)file_read(path, &n);
  if (!d) return;
  for (s = d, end = d + n; s < end;) {
    const char *q = line_word(s, end, w, sizeof(w));
    if (str_same(w, "newmtl") && more((void **)&kds, &rkds, nkds + 1, sizeof(*kds))) line_word(q, end, kds[nkds].name, 32), kds[nkds++].rgb = 0xC0C0C0;
    else if (str_same(w, "Kd") && nkds) {
      u32 c = 0;
      for (i = 0; i < 3; ++i) q = line_word(q, end, w, sizeof(w)), c = c << 8 | (u32)(clampf(str_float_val(w), 0, 1) * 255);
      kds[nkds - 1].rgb = c;
    }
    for (s = q; s < end && *s != '\n'; ++s) {}
    ++s;
  }
  mem_put(d);
}
static const char *obj_read(const char *name, const char *s, const char *end, struct Obj *level) {
  struct Grow g = {0, 0, 0, 0, 0, 0};
  char w[64], part[24] = {0};
  int from = 0, ok = 1;
  u32 rgb = 0xC0C0C0;
  nkds = 0;
  while (s < end && ok) {
    const char *q = line_word(s, end, w, sizeof(w));
    if (!w[1] && w[0] == 'v') {
      struct V p;
      float *f = &p.x;
      int i;
      if (!(ok = more((void **)&g.p, &g.rp, g.np + 1, sizeof(*g.p)))) break;
      for (i = 0; i < 3; ++i) q = line_word(q, end, w, sizeof(w)), f[i] = clampf(str_float_val(w), -1e9f, 1e9f);
      g.p[g.np++] = p;
    } else if (!w[1] && w[0] == 'f') {
      int c[3], n = 0;
      for (;;) {
        int v;
        q = line_word(q, end, w, sizeof(w));
        if (!*w) break;
        v = str_val(w); /* 1/2/3: the point, and things that we do not need */
        v = v < 0 ? g.np + v : v - 1;
        if (v < 0 || v >= g.np) continue;
        if (n < 2) c[n++] = v;
        else {
          c[2] = v;
          if (!(ok = more((void **)&g.t, &g.rt, g.nt + 1, 12))) break;
          copy_mem(g.t + g.nt++ * 3, c, 12);
          c[1] = v;
        }
      }
    } else if ((!w[1] && (w[0] == 'g' || w[0] == 'o')) || str_same(w, "usemtl")) {
      const int mtl = w[0] == 'u';
      ok = part_end(level, &g, from, part, rgb), from = g.nt;
      q = line_word(q, end, w, sizeof(w));
      if (mtl) {
        int i;
        for (i = 0; i < nkds; ++i)
          if (w[0] && str_same(kds[i].name, w)) rgb = kds[i].rgb;
      } else w[23] = 0, str_add(part, w);
    } else if (str_same(w, "mtllib")) line_word(q, end, w, sizeof(w)), mtl_read(name, w);
    for (s = q; s < end && *s != '\n'; ++s) {}
    ++s;
  }
  ok = ok && part_end(level, &g, from, part, rgb);
  mem_put(g.p), mem_put(g.t), mem_put(kds);
  kds = 0, rkds = nkds = 0;
  return ok ? 0 : no_memory;
}

/* 3D Studio: chunks with the low byte first, each with an id and a size that counts from its start. */
static u32 l16(const u8 *p) { return (u32)(p[0] | p[1] << 8); }
static u32 l32(const u8 *p) { return l16(p) | l16(p + 2) << 16; }
static float lf(const u8 *p) {
  const u32 v = l32(p);
  float f;
  copy_mem(&f, &v, 4);
  return f > -1e9f && f < 1e9f ? f : 0;
}
static u32 tds_colour(const u8 *p, const u8 *end) {
  while (end - p >= 6) {
    const u32 id = l16(p), n = l32(p + 2);
    if (n < 6 || n > (u32)(end - p)) break;
    if ((id == 0x11 || id == 0x12) && n >= 9) return (u32)p[6] << 16 | (u32)p[7] << 8 | p[8];
    if ((id == 0x10 || id == 0x13) && n >= 18) return (u32)(clampf(lf(p + 6), 0, 1) * 255) << 16 | (u32)(clampf(lf(p + 10), 0, 1) * 255) << 8 | (u32)(clampf(lf(p + 14), 0, 1) * 255);
    p += n;
  }
  return 0xC0C0C0;
}
struct Tds { struct Obj *level; char name[24]; struct Grow g; u32 rgb; };
static int tds_read(const u8 *p, const u8 *end, struct Tds *t, int depth) {
  while (end - p >= 6) {
    const u32 id = l16(p), n = l32(p + 2);
    const u8 *q = p + 6, *const e = p + n;
    if (n < 6 || n > (u32)(end - p)) break;
    if (depth > 12) return 1;
    if (id == 0x4D4D || id == 0x3D3D) {
      if (!tds_read(q, e, t, depth + 1)) return 0;
    } else if (id == 0xAFFF) { /* a material */
      struct Kd k = {{0}, 0xC0C0C0};
      while (e - q >= 6) {
        const u32 i2 = l16(q), n2 = l32(q + 2);
        if (n2 < 6 || n2 > (u32)(e - q)) break;
        if (i2 == 0xA000) {
          int i;
          for (i = 0; i < 31 && 6 + i < (int)n2 && q[6 + i]; ++i) k.name[i] = (char)q[6 + i];
        } else if (i2 == 0xA020) k.rgb = tds_colour(q + 6, q + n2);
        q += n2;
      }
      if (!more((void **)&kds, &rkds, nkds + 1, sizeof(*kds))) return 0;
      kds[nkds++] = k;
    } else if (id == 0x4000) { /* an object: its name, then more chunks */
      int i = 0;
      while (q < e && *q) {
        if (i < 23) t->name[i++] = (char)*q;
        ++q;
      }
      t->name[i] = 0;
      if (q < e && !tds_read(q + 1, e, t, depth + 1)) return 0;
    } else if (id == 0x4100) {
      int ok;
      t->g.np = t->g.nt = 0, t->rgb = 0xC0C0C0;
      ok = tds_read(q, e, t, depth + 1) && part_end(t->level, &t->g, 0, t->name, t->rgb);
      if (!ok) return 0;
    } else if (id == 0x4110 && e - q >= 2) {
      const int count = MIN((int)l16(q), (int)((e - q - 2) / 12));
      int i;
      if (!more((void **)&t->g.p, &t->g.rp, count, sizeof(struct V))) return 0;
      for (i = 0, q += 2; i < count; ++i, q += 12) t->g.p[i] = v3(lf(q), lf(q + 8), -lf(q + 4)); /* there z goes up */
      t->g.np = count;
    } else if (id == 0x4120 && e - q >= 2) {
      const int count = MIN((int)l16(q), (int)((e - q - 2) / 8));
      int i;
      if (!more((void **)&t->g.t, &t->g.rt, count, 12)) return 0;
      for (i = 0, q += 2; i < count; ++i, q += 8) {
        const int a = (int)l16(q), b = (int)l16(q + 2), c = (int)l16(q + 4);
        if (a >= t->g.np || b >= t->g.np || c >= t->g.np) continue;
        t->g.t[t->g.nt * 3] = a, t->g.t[t->g.nt * 3 + 1] = b, t->g.t[t->g.nt++ * 3 + 2] = c;
      }
      if (!tds_read(q, e, t, depth + 1)) return 0;
    } else if (id == 0x4130) {
      int i;
      for (i = 0; i < nkds; ++i) {
        int k = 0;
        while (q + k < e && q[k] && k < 31 && q[k] == (u8)kds[i].name[k]) ++k;
        if (q + k < e && (k == 31 || (!q[k] && !kds[i].name[k]))) t->rgb = kds[i].rgb;
      }
    }
    p += n;
  }
  return 1;
}

const char *model_load(const char *name) {
  int n, i, at = 0, text_ = 1;
  u8 *d = file_read(name, &n);
  struct Obj *level;
  const char *e = 0;
  char b[24];
  if (!d) return "The file cannot be read.";
  for (i = 0; name[i]; ++i)
    if (name[i] == '/' || name[i] == ':') at = i + 1;
  for (i = 0; i < 23 && name[at + i] && name[at + i] != '.'; ++i) b[i] = name[at + i];
  b[i] = 0;
  level = obj_new(T_LEVEL, b);
  if (!level) return mem_put(d), no_memory;
  for (i = 0; i < n && i < 512; ++i) text_ &= d[i] >= 9 && d[i] != 127;
  if (n > 6 && d[0] == 'M' && d[1] == 'M') {
    struct Tds t = {0, {0}, {0, 0, 0, 0, 0, 0}, 0};
    t.level = level;
    nkds = 0;
    if (!tds_read(d, d + n, &t, 0)) e = no_memory;
    mem_put(t.g.p), mem_put(t.g.t), mem_put(kds);
    kds = 0, rkds = nkds = 0;
  } else if (text_ && n) e = obj_read(name, (const char *)d, (const char *)d + n, level);
  else e = "This is no scene, OBJ or 3DS file.";
  mem_put(d);
  if (!e && !level->sub) e = "There are no surfaces in it.";
  if (e) {
    obj_free(level);
    return e;
  }
  obj_unpick();
  level->sel = 1;
  obj_add(here, level);
  ++scene_changed;
  return 0;
}

/* ---- to other programs: all as triangles, the way it is now ---- */

static void out_str(struct Out *o, const char *s) {
  const int n = str_len(s);
  if (!grow(o, (u32)n)) return;
  copy_mem(o->p + o->n, s, (u32)n);
  o->n += (u32)n;
}
static const char *each_solid(struct Out *o, int (*f)(struct Out *o, const struct Obj *k, const struct Tris *t, int base)) {
  const struct Obj *k;
  int base = 1;
  scene_eval(now3);
  for (k = world; k; k = obj_walk((struct Obj *)k, world)) {
    struct Tris t;
    int i;
    if (!IS_SOLID(k->type) || k->flags & F_GHOST) continue;
    if (!tris_of(k, &t, 1)) return no_memory;
    for (i = 0; i < t.np; ++i) t.p[i] = point(&k->at, t.p[i]);
    f(o, k, &t, base);
    base += t.np;
    tris_free(&t);
    if (o->bad) return no_memory;
    if (progress && !progress("Object", base, base)) return "Stopped.";
  }
  return 0;
}
static int obj_part(struct Out *o, const struct Obj *k, const struct Tris *t, int base) {
  char b[80], *p;
  int i, j;
  out_str(o, "o "), out_str(o, k->name), out_str(o, "\n");
  for (i = 0; i < t->np; ++i) {
    p = str_float(str_add(b, "v "), t->p[i].x, 5), p = str_float(str_add(p, " "), t->p[i].y, 5), p = str_float(str_add(p, " "), t->p[i].z, 5);
    str_add(p, "\n"), out_str(o, b);
  }
  out_str(o, "usemtl c"), str_hex(b, k->nrgb, 6), out_str(o, b), out_str(o, "\n");
  for (i = 0; i < t->nt; ++i) {
    p = str_add(b, "f");
    for (j = 0; j < 3; ++j) p = str_num(str_add(p, " "), base + t->t[i * 3 + j]);
    str_add(p, "\n"), out_str(o, b);
  }
  return 1;
}
const char *obj_save(const char *name) { /* the colours go into a second file beside it */
  struct Out o = {0, 0, 0, 0}, m = {0, 0, 0, 0};
  char mtl[PATH + 8], b[80], *p;
  const struct Obj *k;
  const char *e;
  int i, at = 0;
  str_add(mtl, name), name_ending(mtl, ".mtl");
  for (i = 0; mtl[i]; ++i)
    if (mtl[i] == '/' || mtl[i] == ':') at = i + 1;
  out_str(&o, "# Nyx3D\nmtllib "), out_str(&o, mtl + at), out_str(&o, "\n");
  e = each_solid(&o, obj_part);
  if (e) {
    mem_put(o.p);
    return e;
  }
  e = out_file(&o, name);
  for (k = world; k; k = obj_walk((struct Obj *)k, world)) {
    if (!IS_SOLID(k->type)) continue;
    out_str(&m, "newmtl c"), str_hex(b, k->nrgb, 6), out_str(&m, b), out_str(&m, "\nKd");
    for (i = 16; i >= 0; i -= 8) p = str_float(str_add(b, " "), (float)(k->nrgb >> i & 255) / 255, 4), *p = 0, out_str(&m, b);
    out_str(&m, "\n");
  }
  if (!m.p) return e;
  if (e) {
    mem_put(m.p);
    return e;
  }
  return out_file(&m, mtl);
}
static int dxf_part(struct Out *o, const struct Obj *k, const struct Tris *t, int base) {
  char b[40], name[24];
  int i, j, c;
  (void)base;
  for (i = 0; k->name[i]; ++i) name[i] = (char)((k->name[i] | 32) >= 'a' && (k->name[i] | 32) <= 'z' ? k->name[i] & ~32 : k->name[i] >= '0' && k->name[i] <= '9' ? k->name[i] : '_');
  name[i] = 0;
  for (i = 0; i < t->nt; ++i) {
    out_str(o, "0\n3DFACE\n8\n"), out_str(o, name), out_str(o, "\n");
    for (j = 0; j < 4; ++j) {
      const struct V p = t->p[t->t[i * 3 + MIN(j, 2)]];
      const float v[3] = {p.x, -p.z, p.y}; /* there z goes up */
      for (c = 0; c < 3; ++c) {
        char *q = str_add(str_num(b, (c + 1) * 10 + j), "\n");
        str_add(str_float(q, v[c], 5), "\n"), out_str(o, b);
      }
    }
  }
  return 1;
}
const char *dxf_save(const char *name) {
  struct Out o = {0, 0, 0, 0};
  const char *e;
  out_str(&o, "0\nSECTION\n2\nENTITIES\n");
  e = each_solid(&o, dxf_part);
  out_str(&o, "0\nENDSEC\n0\nEOF\n");
  if (e) {
    mem_put(o.p);
    return e;
  }
  return out_file(&o, name);
}
