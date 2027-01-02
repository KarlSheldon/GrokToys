/* Materials and textures. Several can lie on a surface, one on top of the other. */
#include "n3d.h"

const char *const hc_names[NHC] = {"none", "replace", "checks", "wood", "marble", "clouds", "bricks", "spots", "fade", "rings",
                                      "granite", "veins", "cracks", "cells", "mosaic", "layers", "rust", "grain", "stripes", "zebra", "leopard",
                                      "tartan", "cloth", "boards", "parquet", "tiles", "hexagons", "scales", "dots", "camouflage", "stars", "flames", "sand"};
const char *const hb_names[NHB] = {"none", "rough", "waves", "dents", "joints",
                                      "as the colours", "grain", "lumps", "cells", "cracks", "hammered", "ripples", "ribs", "cloth", "boards", "parquet", "tiles", "hexagons", "scales"};
const char *const hs_names[NHS] = {"everywhere", "distance", "angle", "holes", "circle"};
struct Mat mats[MAXMATS + 1];
int nmats, mat_now;

/* ---- the ones that a new scene has ---- */

static struct Mat *stock(const char *name, int spec, int shine, int mirror) {
  static const struct Mat none;
  struct Mat *m = &mats[nmats++];
  *m = none;
  str_add(m->name, name);
  m->spec = spec, m->shine = shine, m->mirror = mirror;
  m->bend = 100, m->tex = -1, m->flags = MF_TILE;
  m->freq_x = m->freq_y = 1, m->rgb = 0xFFFFFF;
  m->ca = 1, m->ba = 1, m->bb = 0.5f, m->sb = 1;
  return m;
}
void mats_default(void) {
  struct Mat *m;
  nmats = mat_now = 0;
  stock("Matt", 0, 0, 0);
  stock("Plastic", 55, 70, 0);
  stock("Polished", 80, 90, 15);
  m = stock("Chrome", 90, 100, 85), m->col = HC_REPLACE, m->rgb = 0xE0E4F0;
  m = stock("Gold", 65, 80, 45), m->col = HC_REPLACE, m->rgb = 0xE0A030;
  m = stock("Copper", 60, 70, 35), m->col = HC_REPLACE, m->rgb = 0xC87040;
  m = stock("Glass", 90, 100, 12), m->clear = 90, m->bend = 150;
  m = stock("Water", 90, 90, 25), m->clear = 70, m->bend = 133, m->bum = HB_WAVES, m->bump = 15, m->ba = 3;
  m = stock("Diamond", 95, 100, 20), m->clear = 90, m->bend = 240;
  m = stock("Smoke Glass", 85, 90, 15), m->clear = 75, m->bend = 100, m->fog = 50;
  m = stock("One-way Mirror", 90, 90, 90), m->sco = HS_ANGLE, m->sa = 0, m->sb = 0.9f;
  m = stock("Wood", 35, 25, 0), m->col = HC_WOOD, m->rgb = 0x70401C, m->ca = 6, m->cb = 0.4f;
  m = stock("Marble", 80, 60, 8), m->col = HC_MARBLE, m->rgb = 0x405068, m->ca = 2, m->cb = 1.2f;
  m = stock("Checks", 60, 40, 10), m->col = HC_CHECK, m->rgb = 0x202020, m->ca = 4;
  m = stock("Clouds", 0, 0, 0), m->col = HC_CLOUDS, m->ca = 2, m->cb = 0.45f;
  m = stock("Bricks", 10, 10, 0), m->flags |= MF_BOX, m->col = HC_BRICK, m->rgb = 0xC8C0B0, m->ca = 3, m->bum = HB_BRICK, m->bump = 40, m->ba = 3;
  m = stock("Golf Ball", 60, 60, 0), m->bum = HB_DENTS, m->bump = 60, m->ba = 8;
  m = stock("Rough", 20, 20, 0), m->bum = HB_ROUGH, m->bump = 40, m->ba = 12;
  m = stock("Glowing", 0, 0, 0), m->flags |= MF_FLAT, m->glow = 40, m->glow_b = 90;
}
int mat_add(const struct Mat *m) {
  if (nmats == MAXMATS) return -1;
  mats[nmats] = *m;
  return nmats++;
}
int mat_find(const char *name) {
  int i;
  for (i = 0; i < nmats && !str_same(mats[i].name, name); ++i) {}
  return i < nmats ? i : -1;
}
static void mats_count(void) {
  struct Obj *o;
  int i;
  for (i = 0; i < nmats; ++i) mats[i].used = 0;
  for (o = world; o; o = obj_walk(o, world))
    if (o->type == T_MAP && o->mat < nmats) mats[o->mat].used = 1;
}
void mats_purge(void) {
  int to[MAXMATS], i, n = 0;
  struct Obj *o;
  mats_count();
  for (i = 0; i < nmats; ++i) {
    to[i] = n;
    if (mats[i].used) mats[n++] = mats[i];
  }
  for (o = world; o; o = obj_walk(o, world))
    if (o->type == T_MAP && o->mat < nmats) o->mat = to[o->mat];
  if (!n) mats_default();
  else nmats = n;
  mat_now = 0;
}

/* ---- textures ---- */

struct Tex *texs[64];

static void tex_free(struct Tex *t) {
  int i;
  for (i = 0; t && i < t->levels; ++i) mem_put(t->p[i]);
  mem_put(t);
}
int tex_get(const char *file, const char **trouble) {
  struct Image im;
  struct Tex *t;
  int i, at = -1;
  const char *e;
  *trouble = 0;
  for (i = 0; i < COUNT(texs); ++i) {
    if (texs[i] && str_same(texs[i]->file, file)) return i;
    if (!texs[i] && at < 0) at = i;
  }
  if (at < 0) return *trouble = "There are too many textures.", -1;
  {
    struct Image *big = mem_get(sizeof(*big)); /* it holds colour ranges as well */
    if (!big) return *trouble = no_memory, -1;
    e = picture_load(file, big);
    t = e ? 0 : mem_get(sizeof(*t));
    if (!e && !t) e = no_memory;
    if (e) {
      mem_put(big->p);
      mem_put(big);
      return *trouble = e, -1;
    }
    str_add(t->file, file);
    t->w = big->w, t->h = big->h, t->levels = 1;
    t->p[0] = big->p;
    for (i = 0; i < t->w * t->h; ++i) { /* 00RRGGBB, with what is clear above */
      const px c = big->p[i], k = c & CLEAR;
      t->p[0][i] = (big->rgb ? c & RGB_MASK : big->c.rgb[c & 255]) | k;
      if (k) t->clip = 1;
    }
    mem_put(big);
  }
  (void)im;
  while (t->levels < 12 && (t->w >> t->levels || t->h >> t->levels)) { /* smaller ones, for the distance */
    const int k = t->levels, w0 = MAX(t->w >> (k - 1), 1), h0 = MAX(t->h >> (k - 1), 1), w = MAX(w0 / 2, 1), h = MAX(h0 / 2, 1);
    const px *from = t->p[k - 1];
    px *to = mem_get((u32)(w * h) * 4);
    int x, y;
    if (!to) break;
    for (y = 0; y < h; ++y)
      for (x = 0; x < w; ++x) {
        const px a = from[y * 2 * w0 + x * 2], b = from[y * 2 * w0 + MIN(x * 2 + 1, w0 - 1)], c = from[MIN(y * 2 + 1, h0 - 1) * w0 + x * 2], d = from[MIN(y * 2 + 1, h0 - 1) * w0 + MIN(x * 2 + 1, w0 - 1)];
        to[y * w + x] = ((a & 0xFCFCFCFC) >> 2) + ((b & 0xFCFCFCFC) >> 2) + ((c & 0xFCFCFCFC) >> 2) + ((d & 0xFCFCFCFC) >> 2) + (((a & 0x03030303) + (b & 0x03030303) + (c & 0x03030303) + (d & 0x03030303)) >> 2 & 0x03030303);
      }
    t->p[t->levels++] = to;
    if (w == 1 && h == 1) break;
  }
  texs[at] = t;
  return at;
}
void tex_drop(void) {
  int i, k;
  for (i = 0; i < COUNT(texs); ++i) {
    int used = 0;
    for (k = 0; k < nmats; ++k) used |= *mats[k].file && texs[i] && str_same(mats[k].file, texs[i]->file);
    if (used || !texs[i]) continue;
    tex_free(texs[i]);
    texs[i] = 0;
    for (k = 0; k < nmats; ++k)
      if (mats[k].tex == i) mats[k].tex = -1;
  }
}
static u32 mix4(u32 a, u32 b, int t) { /* t: 0..256; all four bytes */
  const u32 ab = (a >> 8 & 0xFF00FF) * (u32)(256 - t) + (b >> 8 & 0xFF00FF) * (u32)t, cd = (a & 0xFF00FF) * (u32)(256 - t) + (b & 0xFF00FF) * (u32)t;
  return (ab & 0xFF00FF00) | (cd >> 8 & 0xFF00FF);
}
u32 tex_at(const struct Tex *t, float u, float v, float size) {
  int k = 0, w, h, x, y, x1, y1, fx, fy;
  const px *p;
  float s = size * (float)MAX(t->w, t->h);
  u -= (float)whole(u), v -= (float)whole(v);
  v = 1 - v; /* pictures start at the top */
  while (s > 1.5f && k + 1 < t->levels) s *= 0.5f, ++k;
  w = MAX(t->w >> k, 1), h = MAX(t->h >> k, 1), p = t->p[k];
  x = (int)(u * (float)(w << 8)) - 128, y = (int)(v * (float)(h << 8)) - 128;
  fx = x & 255, fy = y & 255, x >>= 8, y >>= 8;
  if (x < 0) x += w;
  if (y < 0) y += h;
  if (x >= w) x -= w;
  if (y >= h) y -= h;
  x1 = x + 1 < w ? x + 1 : 0, y1 = y + 1 < h ? y + 1 : 0;
  if (t->clip) return p[(fy > 127 ? y1 : y) * w + (fx > 127 ? x1 : x)]; /* hard edges */
  return mix4(mix4(p[y * w + x], p[y * w + x1], fx), mix4(p[y1 * w + x], p[y1 * w + x1], fx), fy);
}

/* ---- on a surface ---- */

static float brick(float u, float v, float *du, float *dv) { /* 0 in the joints, 1 on a brick */
  const float row = (float)whole(v * 2), x = u + row * 0.5f, fx = x - (float)whole(x), fy = v * 2 - row;
  const float a = MIN(fx, 1 - fx) * 2, b = MIN(fy, 1 - fy), e = 0.06f;
  *du = a < e && a <= b ? (fx < 0.5f ? 1.0f : -1.0f) : 0, *dv = b < e && b < a ? (fy < 0.5f ? 1.0f : -1.0f) : 0;
  return a < e || b < e ? 0 : 1;
}
static float pattern3(int kind, const struct Mat *m, struct V p, float u, float v) { /* how much of the second colour */
  const float a = m->ca > 0 ? m->ca : 1, b = m->cb;
  float du, dv, f;
  switch (kind) {
    case HC_REPLACE: return 1;
    case HC_CHECK: return (float)((whole(p.x * a + 1e-3f) + whole(p.y * a + 1e-3f) + whole(p.z * a + 1e-3f)) & 1);
    case HC_WOOD: {
      const float n = noise3(v3(p.x * 2, p.y * 2, p.z * 0.5f)) * b, r = root(p.x * p.x + p.y * p.y) * a + n * 2;
      f = r - (float)whole(r);
      f = f < 0.7f ? f / 0.7f : (1 - f) / 0.3f;
      return clampf(f * f * 0.85f + noise3(v3(p.x * 40, p.y * 40, p.z * 3)) * 0.2f, 0, 1);
    }
    case HC_MARBLE:
      f = fsin((p.x + p.y * 0.4f) * a * PI + clouds(vmul(p, a * 1.5f), 5) * b * 6);
      f = 1 - fabs1(f);
      return f * f;
    case HC_CLOUDS: return clampf((clouds(vmul(p, a), 5) - b) * 3, 0, 1);
    case HC_BRICK: return 1 - brick(u * a, v * a, &du, &dv);
    case HC_SPOTS: {
      const struct V q = vmul(p, a), c = v3((float)whole(q.x) + 0.5f, (float)whole(q.y) + 0.5f, (float)whole(q.z) + 0.5f);
      const float r = 0.2f + 0.3f * noise3(vmul(c, 7.3f));
      return vlen(vsub(q, c)) < r ? 1 : 0;
    }
    case HC_FADE: return clampf(v * a + b, 0, 1);
    case HC_RINGS:
      f = root(p.x * p.x + p.y * p.y) * a * 2;
      return (float)(whole(f) & 1);
    default: return 0;
  }
}

u32 look_of(const struct Obj *o) {
  const struct Obj *l, *c;
  for (l = o->up; l; l = l->up) {
    u32 got = 0xFFFFFFFF;
    for (c = l->sub; c; c = c->next) {
      const struct Mat *m;
      if (c->type != T_MAP || c->flags & F_GHOST || c->mat < 0 || c->mat >= nmats) continue;
      m = &mats[c->mat];
      if (m->flags & (MF_SCOPE | MF_CLIP) || m->sco) continue;
      if (m->col == HC_REPLACE) got = m->rgb;
      else if (m->flags & MF_BASE) got = m->base;
    }
    if (got != 0xFFFFFFFF) return got;
  }
  return o->nrgb;
}

void surf_map(struct Surf *s, const struct Obj *map, const struct M *inv, const struct Mat *m) {
  const struct V p = point(inv, s->p);
  struct V n;
  float u = 0, v = 0, w = 1, f;
  u32 c = 0;
  const int flat2 = m->col > HC_RINGS || (m->col == HC_BRICK && m->flags & MF_BOX), bump2 = m->bum > HB_BRICK || (m->bum == HB_BRICK && m->flags & MF_BOX); /* those of patt.c */
  int side = 2;
  const struct Tex *t = m->tex >= 0 && m->tex < COUNT(texs) ? texs[m->tex] : 0;
  if (t || m->col == HC_BRICK || m->col == HC_FADE || m->bum == HB_BRICK || m->flags & MF_SCOPE)
    switch (map->kind) {
      case MAP_FLAT: u = p.x * 0.5f + 0.5f, v = p.y * 0.5f + 0.5f; break;
      case MAP_TUBE: u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, v = p.z; break;
      case MAP_BALL: u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, v = facos(p.z / MAX(vlen(p), 1e-9f)) * (-1 / PI) + 1; break;
      case MAP_DISC: u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, v = root(p.x * p.x + p.y * p.y); break;
      default: u = s->u, v = s->v;
    }
  if (m->flags & MF_ENV && t) { /* as if the picture was all around and the surface a mirror */
    const struct V r = vmad(s->d, s->n, -2 * vdot(s->d, s->n));
    u = fatan2(r.x, r.z) * (0.5f / PI) + 0.5f, v = facos(-r.y / MAX(vlen(r), 1e-9f)) * (1 / PI);
  } else {
    u *= m->freq_x, v *= m->freq_y;
    if (!(m->flags & MF_TILE) && (t || m->flags & MF_SCOPE) && (u < 0 || u > 1 || v < 0 || v > 1)) return;
    if (m->flags & MF_MIRROR) {
      if (whole(u) & 1) u = 1 - (u - (float)whole(u));
      if (whole(v) & 1) v = 1 - (v - (float)whole(v));
    }
    if (m->edge && !(m->flags & MF_TILE)) {
      const float e = (float)m->edge * 0.01f, q = MIN(MIN(u, 1 - u), MIN(v, 1 - v));
      if (q < e) w = q / e;
    }
  }
  switch (m->sco) {
    case HS_DEPTH: w *= clampf((vlen(s->d) - m->sa) / MAX(m->sb - m->sa, 1e-6f), 0, 1); break; /* d is as long as the way from the eye */
    case HS_ANGLE: f = fabs1(vdot(unit(s->d), s->n)), w *= clampf(1 - (f - m->sa) / MAX(m->sb - m->sa, 1e-6f), 0, 1); break;
    case HS_HOLES:
      if (clouds(vmul(p, m->sa > 0 ? m->sa : 3), 3) < m->sb * 0.5f) return;
      break;
    case HS_CIRCLE:
      f = vlen(p);
      if (f < m->sa || f > m->sb) return;
      break;
    default: break;
  }
  if (t) {
    const float scale = vlen(v3(inv->a[0][0], inv->a[1][0], inv->a[2][0])) * (map->kind == MAP_FLAT ? 0.5f : 0.3f) * MAX(m->freq_x, m->freq_y);
    c = tex_at(t, u, v, map->kind == MAP_ALL ? 0 : s->size * scale);
    if (m->flags & MF_CLIP && (c >> 24 > 127 || (!t->clip && ABS((int)(c >> 16 & 255) - (int)(m->cut >> 16 & 255)) + ABS((int)(c >> 8 & 255) - (int)(m->cut >> 8 & 255)) + ABS((int)(c & 255) - (int)(m->cut & 255)) < 48))) {
      if (m->flags & MF_SCOPE) return; /* the surface below shows */
      s->gone = 1;
      return;
    }
  }
  if (m->flags & MF_ALONE) s->spec = s->shine = s->mirror = s->clear = s->glow = s->glow_b = s->fog = 0, s->bend = 1, s->flat = 0;
  if (m->flags & MF_BASE) s->r += ((float)(m->base >> 16 & 255) * (1.0f / 255) - s->r) * w, s->g += ((float)(m->base >> 8 & 255) * (1.0f / 255) - s->g) * w, s->b += ((float)(m->base & 255) * (1.0f / 255) - s->b) * w;
  if (t && m->flags & MF_COLOUR) {
    const float k = w * (1.0f / 255);
    s->r += ((float)(c >> 16 & 255) * (1.0f / 255) - s->r) * w, s->g += ((float)(c >> 8 & 255) * (1.0f / 255) - s->g) * w, s->b += ((float)(c & 255) * (1.0f / 255) - s->b) * w;
    (void)k;
  }
  if ((flat2 || bump2) && map->kind == MAP_ALL) { /* which side is it? */
    const struct V q = turn(inv, s->n);
    const float x = fabs1(q.x), y = fabs1(q.y), z = fabs1(q.z);
    side = x > y && x > z ? 0 : y > z ? 1 : 2;
  }
  if (flat2) {
    const float a = m->ca > 0 ? m->ca : 1, fine = patt_fine(m->col, 0);
    float third;
    u = v = 0;
    if (patt_flat(m->col, 0)) flat_at(map->kind, side, p, &u, &v);
    f = patt_colour(m->col, vmul(p, a), u * m->freq_x * a, v * m->freq_y * a, m->cb, &third);
    if (fine > 0) { /* what is smaller than a pixel would flicker */
      const float seen = clampf(1.6f - s->size * vlen(v3(inv->a[0][0], inv->a[1][0], inv->a[2][0])) * a * fine, 0, 1);
      f = 0.35f + (f - 0.35f) * seen, third *= seen;
    }
    f *= w, third *= w;
    s->r += ((float)(m->rgb >> 16 & 255) * (1.0f / 255) - s->r) * f, s->g += ((float)(m->rgb >> 8 & 255) * (1.0f / 255) - s->g) * f, s->b += ((float)(m->rgb & 255) * (1.0f / 255) - s->b) * f;
    s->r += ((float)(m->rgb3 >> 16 & 255) * (1.0f / 255) - s->r) * third, s->g += ((float)(m->rgb3 >> 8 & 255) * (1.0f / 255) - s->g) * third, s->b += ((float)(m->rgb3 & 255) * (1.0f / 255) - s->b) * third;
  } else if (m->col) {
    f = pattern3(m->col, m, p, u, v) * w;
    s->r += ((float)(m->rgb >> 16 & 255) * (1.0f / 255) - s->r) * f, s->g += ((float)(m->rgb >> 8 & 255) * (1.0f / 255) - s->g) * f, s->b += ((float)(m->rgb & 255) * (1.0f / 255) - s->b) * f;
  }
  if (m->bump && (m->bum || (t && m->flags & MF_BUMP))) { /* the slope of the height, in the space of the mapping */
    const float k = (float)m->bump * 0.01f * w;
    n = v3(0, 0, 0);
    if (t && m->flags & MF_BUMP) {
      const float e = 1.0f / (float)MAX(t->w, 8), e2 = 1.0f / (float)MAX(t->h, 8);
      const u32 a = tex_at(t, u + e, v, 0), b = tex_at(t, u, v + e2, 0);
      const float h = (float)((c >> 16 & 255) + (c >> 8 & 255) + (c & 255));
      const float hu = (float)((a >> 16 & 255) + (a >> 8 & 255) + (a & 255)) - h, hv = (float)((b >> 16 & 255) + (b >> 8 & 255) + (b & 255)) - h;
      n = v3(-hu * k * 0.008f, -hv * k * 0.008f, 0);
      if (map->kind == MAP_TUBE || map->kind == MAP_BALL) n = v3(-hu * k * 0.008f * p.y, hu * k * 0.008f * p.x, -hv * k * 0.008f);
    }
    if (bump2) { /* how the height changes, in all three directions */
      const float a = m->bum == HB_PATTERN ? (m->ca > 0 ? m->ca : 1) : m->ba > 0 ? m->ba : 1, e = m->bum == HB_GRAIN ? 0.006f : 0.02f;
      const float seen = k * clampf(1.6f - s->size * vlen(v3(inv->a[0][0], inv->a[1][0], inv->a[2][0])) * a * patt_fine(m->bum, 1), 0, 1);
      const struct V at[4] = {p, v3(p.x + e / a, p.y, p.z), v3(p.x, p.y + e / a, p.z), v3(p.x, p.y, p.z + e / a)};
      const int flat3 = patt_flat(m->bum, 1) || m->bum == HB_BRICK || (m->bum == HB_PATTERN && patt_flat(m->col, 0));
      float h[4];
      int i;
      for (i = 0; i < 4 && seen != 0; ++i) {
        u = v = 0;
        if (flat3) flat_at(map->kind, side, at[i], &u, &v);
        h[i] = patt_height(m->bum, m, vmul(at[i], a), u * m->freq_x * a, v * m->freq_y * a);
      }
      if (seen != 0) {
        n = vadd(n, vmul(v3(h[0] - h[1], h[0] - h[2], h[0] - h[3]), seen / e));
        f = vlen(n);
        if (f > 2.5f) n = vmul(n, 2.5f / f);
      }
    } else if (m->bum == HB_ROUGH) {
      const struct V q = vmul(p, m->ba);
      n = vadd(n, vmul(v3(noise3(q) - 0.5f, noise3(vadd(q, v3(31.7f, 0, 0))) - 0.5f, noise3(vadd(q, v3(0, 47.3f, 0))) - 0.5f), 2 * k));
    } else if (m->bum == HB_WAVES) {
      const float q = m->ba * 2 * PI;
      n = vadd(n, v3(k * 0.5f * (fcos(p.x * q + 3 * noise3(vmul(p, m->ba))) + fcos((p.x + p.z * 0.7f) * q * 1.7f)), k * 0.5f * fcos(p.y * q), k * 0.5f * (fcos(p.z * q + 3 * noise3(vmul(p, m->ba * 0.7f))) + fcos((p.z - p.x * 0.6f) * q * 1.3f))));
    } else if (m->bum == HB_DENTS) {
      const struct V q = vmul(p, m->ba), d = vsub(q, v3((float)whole(q.x) + 0.5f, (float)whole(q.y) + 0.5f, (float)whole(q.z) + 0.5f));
      const float r = vlen(d);
      if (r < 0.45f) n = vadd(n, vmul(d, -2.2f * k));
    } else if (m->bum == HB_BRICK) {
      float du, dv;
      if (!brick(u * m->ba, v * m->ba, &du, &dv)) n = vadd(n, v3(-du * k, -dv * k, 0));
    }
    if (vdot(n, n) > 0) { /* to the world: a slope turns like a normal */
      const float was = vdot(s->d, s->n);
      struct V q = turn_back(inv, n);
      const float l = vlen(q);
      struct V to;
      if (l > 1e-12f) {
        q = vmul(q, vlen(n) / l);
        to = unit(vadd(s->n, q));
        if (vdot(s->d, to) * was > 0) s->n = to;
      }
    }
  }
  s->spec += ((float)m->spec - s->spec) * w;
  s->shine += ((float)m->shine * 0.01f - s->shine) * w;
  s->mirror += ((float)m->mirror * 0.01f - s->mirror) * w;
  s->clear += ((float)m->clear * 0.01f - s->clear) * w;
  s->bend += ((float)m->bend * 0.01f - s->bend) * w;
  s->fog += ((float)m->fog * 0.01f - s->fog) * w;
  s->glow = MAX(s->glow, (float)m->glow * w), s->glow_b = MAX(s->glow_b, (float)m->glow_b * 0.01f * w);
  if (m->flags & MF_FLAT && w > 0.5f) s->flat = 1;
}
