/* Whole pictures: rays where they are needed, effects afterwards, and the quick solid view. */
#include "n3d.h"

struct Render R;
int render_stopped;

/* ---- the same as in fast64.S, for the other CPUs ---- */

int rects_hit64(const u32 (*r)[2], int n, u32 hi, u32 lo, u16 *out);
void blur_row64(const u32 (*from)[2], u32 (*to)[2], int n, int step, int shift, int ahead);

int rects_hit(const u32 (*r)[2], int n, u32 hi, u32 lo, u16 *out) {
  int i, k = 0;
  if (has64) return n ? rects_hit64(r, n, hi, lo, out) : 0;
  for (i = 0; i < n; ++i)
    if (((hi - r[i][0]) & (lo - r[i][1]) & 0x80008000) == 0x80008000) out[k++] = (u16)i;
  return k;
}
void blur_row(const u32 (*from)[2], u32 (*to)[2], int n, int step, int shift, int ahead) {
  const int size = 1 << shift;
  const u32 mask = (0xFFFFu >> shift) * 0x10001u, half = (u32)(size >> 1) * 0x10001u;
  const u32 (*in)[2] = from, (*out)[2] = from;
  u32 a = half + from[0][0] * (u32)(size - ahead), b = half + from[0][1] * (u32)(size - ahead);
  int i;
  if (has64 && n > size) {
    blur_row64(from, to, n, step, shift, ahead);
    return;
  }
  for (i = 0; i < ahead; ++i) a += in[0][0], b += in[0][1], in += i < n - 1 ? step : 0;
  for (i = 0; i < n; ++i) {
    to[0][0] = a >> shift & mask, to[0][1] = b >> shift & mask;
    to += step;
    a += in[0][0] - out[0][0], b += in[0][1] - out[0][1];
    if (i + ahead < n - 1) in += step;
    if (i >= size - ahead) out += step;
  }
}

/* ---- the eye ---- */

static void look(struct Eye *e, struct V from, struct V at, float roll) {
  const float a = roll * (PI / 180);
  struct V x, y;
  e->o = from;
  e->z = unit(vsub(at, from));
  x = fabs1(e->z.y) > 0.9999f ? v3(1, 0, 0) : unit(vcross(e->z, v3(0, 1, 0)));
  y = vcross(x, e->z);
  e->x = vmad(vmul(x, fcos(a)), y, fsin(a));
  e->y = vmad(vmul(y, fcos(a)), x, -fsin(a));
}
int eye_camera(struct Eye *e) {
  const struct Obj *o, *cam = 0;
  for (o = world; o && !cam; o = obj_walk((struct Obj *)o, world))
    if (o->type == T_CAMERA && o->nu > 1 && !(o->flags & F_GHOST)) cam = o;
  e->flat = 0, e->aperture = 0, e->focus = 1;
  if (!cam) { /* from the front, everything in view */
    struct V lo, hi, c;
    float r;
    if (!obj_bounds(world, &lo, &hi)) lo = v3(-1, -1, -1), hi = v3(1, 1, 1);
    c = vmix(lo, hi, 0.5f), r = MAX(vlen(vsub(hi, lo)), 1e-3f);
    r = MIN(r, 1000.0f);
    look(e, vadd(c, vmul(v3(0.45f, 0.4f, 0.95f), r)), c, 0);
    e->k = 0.6f;
    return 0;
  }
  {
    const struct V a = point(&cam->at, cam->q[0]), b = point(&cam->at, cam->q[1]);
    look(e, a, b, cam->npar[1]);
    e->k = 1 / MAX(cam->npar[0], 0.05f);
    e->focus = vlen(vsub(b, a));
    e->aperture = R.focus ? cam->npar[2] * 0.01f * e->focus : 0;
  }
  return 1;
}
void pixel_shape(int w, int h, int *ax, int *ay) { /* a size that somebody has typed in: the shape of the display that it is for */
  if (R.ax > 0 && R.ay > 0) *ax = R.ax, *ay = R.ay;
  else if (!R.w && D.ax > 0) *ax = D.ax, *ay = D.ay;
  else {
    *ax = *ay = 1;
    if (w <= 400 && h > 400) *ax = 2;
    if (w >= 600 && h < 300) *ay = 2;
  }
}

/* ---- a picture ---- */

static u8 light8[1024]; /* 0..1 to 0..255, with the gamma */
static int gamma_for = -1;
static void gamma_table(void) {
  int i;
  if (gamma_for == R.gamma) return;
  gamma_for = R.gamma;
  for (i = 0; i < 1024; ++i) light8[i] = (u8)(R.gamma == 10 || R.gamma <= 0 ? i * 255 / 1023 : (int)(fpow((float)i * (1.0f / 1023), 10 / (float)R.gamma) * 255 + 0.5f));
}
static inline int level(float v) {
  const int i = (int)(v * 1023 + 0.5f);
  return light8[i < 0 ? 0 : i > 1023 ? 1023 : i];
}
static px pixel_of(const struct Shot *s) { return (px)((1 - clampf(s->a, 0, 1)) * 255) << 24 | (px)(level(s->r) << 16 | level(s->g) << 8 | level(s->b)); }

static int differ(px a, px b, int limit) {
  const int r = ABS((int)(a >> 16 & 255) - (int)(b >> 16 & 255)), g = ABS((int)(a >> 8 & 255) - (int)(b >> 8 & 255)), c = ABS((int)(a & 255) - (int)(b & 255));
  return r + g * 2 + c > limit * 4 || (a >> 24 != b >> 24 && ABS((int)(a >> 24) - (int)(b >> 24)) > limit);
}
static void finer(int x, int y, int n, px *to) { /* n * n rays for this pixel, never brighter than white each */
  struct Shot s, sum = {0, 0, 0, 0, 0, 0, 0};
  const float k = 1 / (float)n, all = k * k;
  int i, j;
  for (j = 0; j < n; ++j)
    for (i = 0; i < n; ++i) { /* turned a little, so that upright and level edges get all steps */
      trace_pixel((float)x + ((float)i + 0.5f) * k + ((float)j - (float)(n - 1) * 0.5f) * all, (float)y + ((float)j + 0.5f) * k - ((float)i - (float)(n - 1) * 0.5f) * all, &s);
      sum.r += MIN(s.r, 1.0f), sum.g += MIN(s.g, 1.0f), sum.b += MIN(s.b, 1.0f), sum.a += s.a;
    }
  sum.r *= all, sum.g *= all, sum.b *= all, sum.a *= all;
  *to = pixel_of(&sum);
}

static const struct Image *backdrop(const char **e) {
  static struct Image *im;
  static char name[PATH];
  if (im && str_same(name, R.backdrop)) return im;
  if (im) mem_put(im->p), mem_put(im);
  *name = 0;
  im = mem_get(sizeof(*im));
  if (!im) return *e = no_memory, (struct Image *)0;
  *e = picture_load(R.backdrop, im);
  if (*e) {
    mem_put(im->p), mem_put(im);
    return im = 0;
  }
  str_add(name, R.backdrop);
  return im;
}
static px back_px(const struct Image *im, int x, int y, int w, int h) {
  if (im) {
    const px c = im->p[y * im->h / h * im->w + x * im->w / w];
    return im->rgb ? c & RGB_MASK : im->c.rgb[c & 255];
  }
  return R.sky;
}

struct Extra { float *z; u8 *glow; }; /* for the effects: distance, and how much it glows */

static void behind(px *to, int w, int y, int h, const struct Image *im) { /* what is behind shows through */
  int x;
  for (x = 0; x < w; ++x) {
    const px c = to[x];
    const int k = (int)(c >> 24);
    if (k) {
      const u32 b = back_px(im, x, y, w, h);
      u32 o = 0;
      int i;
      for (i = 0; i < 24; i += 8) { /* the sky colour was in it already */
        const int v = (int)(c >> i & 255) + (((int)(b >> i & 255) - (int)(R.sky >> i & 255)) * k + 127) / 255;
        o |= (u32)CLAMP(v, 0, 255) << i;
      }
      to[x] = (c & CLEAR) | o;
    }
  }
}

static void glow_all(px *p, const struct Extra *x, int w, int h) { /* light around what glows */
  u32 (*a)[2] = mem_get((u32)(w * h) * 8), (*b)[2] = mem_get((u32)(w * h) * 8);
  int i, shift = 1, y, most = 0;
  if (a && b) {
    for (i = 0; i < w * h; ++i) {
      const u32 k = x->glow[i * 2 + 1];
      const px c = p[i];
      if (!k) continue;
      most = MAX(most, x->glow[i * 2]);
      a[i][0] = (c >> 16 & 255) * k >> 7, a[i][1] = ((c >> 8 & 255) * k >> 7) << 16 | (c & 255) * k >> 7;
    }
    while ((2 << shift) < w * most / 400 && shift < 7) ++shift;
    if (most) {
      for (i = 0; i < 2; ++i) { /* twice in each direction is round enough */
        for (y = 0; y < h; ++y) blur_row((const u32 (*)[2])a + y * w, b + y * w, w, 1, shift, (1 << shift >> 1) + i);
        for (y = 0; y < w; ++y) blur_row((const u32 (*)[2])b + y, a + y, h, w, shift, (1 << shift >> 1) + i);
      }
      for (i = 0; i < w * h; ++i) {
        const px c = p[i];
        u32 r = a[i][0] & 0xFFFF, g = a[i][1] >> 16, d = a[i][1] & 0xFFFF;
        if (!(r | g | d)) continue;
        r += c >> 16 & 255, g += c >> 8 & 255, d += c & 255;
        {
          const int k = 255 - (int)MIN(a[i][0] | a[i][1] >> 16 | (a[i][1] & 0xFFFF), 255u); /* light covers what is behind */
          p[i] = (u32)MIN((int)(c >> 24), k) << 24 | MIN(r, 255u) << 16 | MIN(g, 255u) << 8 | MIN(d, 255u);
        }
      }
    }
  }
  mem_put(a), mem_put(b);
}

static void blur_far(px *p, const struct Extra *x, int w, int h, float sharp) { /* the more the farther from the place that is sharp */
  px *from = mem_get((u32)(w * h) * 4);
  int i, j, y, k;
  if (!from) return;
  copy_mem(from, p, (u32)(w * h) * 4);
  for (y = 0; y < h; ++y)
    for (i = 0; i < w; ++i) {
      const float z = x->z[y * w + i], f = z >= FAR ? 1 : fabs1(1 - sharp / MAX(z, 1e-6f));
      const int r = MIN((int)(f * (float)(R.blur * w) * (1.0f / 8000) + 0.5f), 12);
      int n = 0, s[3] = {0, 0, 0};
      if (r < 1) continue;
      for (k = -r; k <= r; k += MAX(r / 3, 1))
        for (j = -r; j <= r; j += MAX(r / 3, 1)) {
          const int X = CLAMP(i + j, 0, w - 1), Y = CLAMP(y + k, 0, h - 1);
          const px c = from[Y * w + X];
          if (j * j + k * k > r * r + 1) continue;
          if (x->z[Y * w + X] < z * 0.9f && fabs1(1 - sharp / MAX(x->z[Y * w + X], 1e-6f)) < f * 0.5f) continue; /* sharp things in front do not run into it */
          s[0] += (int)(c >> 16 & 255), s[1] += (int)(c >> 8 & 255), s[2] += (int)(c & 255), ++n;
        }
      if (n) p[y * w + i] = (from[y * w + i] & CLEAR) | (u32)(s[0] / n) << 16 | (u32)(s[1] / n) << 8 | (u32)(s[2] / n);
    }
  mem_put(from);
}

static void add_light(px *p, int w, int h, float cx, float cy, float r, float ry, float edge, struct V col, float k) { /* a soft disc, or with edge a ring */
  int x, y;
  for (y = MAX((int)(cy - ry), 0); y <= MIN((int)(cy + ry), h - 1); ++y)
    for (x = MAX((int)(cx - r), 0); x <= MIN((int)(cx + r), w - 1); ++x) {
      const float dx = ((float)x - cx) / r, dy = ((float)y - cy) / ry, d = root(dx * dx + dy * dy);
      float v;
      px c;
      if (d >= 1) continue;
      v = edge > 0 ? (d > edge ? (1 - d) / (1 - edge) : d * d * 0.5f / MAX(edge, 0.1f)) : (1 - d) * (1 - d);
      v *= k * 255;
      c = p[y * w + x];
      p[y * w + x] = (c & CLEAR) | (u32)MIN((int)(c >> 16 & 255) + (int)(col.x * v), 255) << 16 | (u32)MIN((int)(c >> 8 & 255) + (int)(col.y * v), 255) << 8 | (u32)MIN((int)(c & 255) + (int)(col.z * v), 255);
    }
}
static void flares(px *p, int w, int h, const struct Eye *e, float aspect) { /* what a bright lamp does in a lens */
  const struct Obj *o;
  for (o = world; o; o = obj_walk((struct Obj *)o, world)) {
    struct V a, d, hit, n;
    float z, x, y, cx, cy, kx;
    struct V c;
    int i;
    if (o->type != T_LIGHT || !o->nu || !(o->flags & F_FLARE) || o->flags & F_GHOST) continue;
    a = point(&o->at, o->q[0]), d = vsub(a, e->o);
    if (o->kind == L_FAR && o->nu > 1) d = vmul(vsub(a, point(&o->at, o->q[1])), 1000);
    z = vdot(d, e->z);
    if (z <= 0) continue;
    x = vdot(d, e->x) / (z * e->k), y = vdot(d, e->y) / (z * e->k);
    if (fabs1(x) > 1.1f || fabs1(y) > aspect * 1.1f) continue;
    if (trace_pick(e->o, d, &hit, &n) && vlen(vsub(hit, e->o)) < vlen(d) * 0.999f) continue;
    kx = (float)w * 0.5f, cx = (x + 1) * kx, cy = (1 - y / aspect) * 0.5f * (float)h;
    c = v3((float)(o->nrgb >> 16 & 255) * (1.0f / 255), (float)(o->nrgb >> 8 & 255) * (1.0f / 255), (float)(o->nrgb & 255) * (1.0f / 255));
    {
      const float s = MAX(o->npar[0], 20.0f) * 0.01f, ky = (float)h / (float)w / aspect;
      const float r = kx * 0.25f * s;
      add_light(p, w, h, cx, cy, r, r * ky, 0, c, 1);
      add_light(p, w, h, cx, cy, r * 0.25f, r * 0.25f * ky, 0, v3(1, 1, 1), 1.5f);
      add_light(p, w, h, cx, cy, r * 2.2f, r * 0.03f * ky + 1, 0, c, 0.7f);
      for (i = 0; i < 6; ++i) { /* along the line through the middle */
        static const float at[6] = {0.5f, 0.3f, -0.25f, -0.55f, -0.9f, -1.4f}, size[6] = {0.05f, 0.03f, 0.07f, 0.04f, 0.14f, 0.24f};
        static const struct V tint[6] = {{0.4f, 0.6f, 1}, {1, 0.7f, 0.4f}, {0.5f, 1, 0.6f}, {1, 0.5f, 0.5f}, {0.5f, 0.6f, 1}, {0.6f, 1, 0.9f}};
        const float q = kx * size[i] * s;
        add_light(p, w, h, kx + (cx - kx) * at[i], (float)h * 0.5f + (cy - (float)h * 0.5f) * at[i], q, q * ky, 0.85f, tint[i], 0.18f);
      }
    }
  }
}

static px *wire_to;
static int wire_w, wire_h;
static struct Eye wire_eye;
static float wire_aspect;
static px wire_c;
static struct V wire_at;
static void wire_line(struct V p, int down) { /* in the space of the eye, cut at its plane */
  const struct V d = vsub(p, wire_eye.o), q = v3(vdot(d, wire_eye.x), vdot(d, wire_eye.y), vdot(d, wire_eye.z));
  struct V a = wire_at, b = q;
  float x0, y0, x1, y1, n, k, t0 = 0, t1 = 1, c[4], m[4];
  int i, j;
  wire_at = q;
  if (!down) return;
  if (a.z < 0.001f && b.z < 0.001f) return;
  if (a.z < 0.001f) a = vmix(a, b, (0.001f - a.z) / (b.z - a.z));
  if (b.z < 0.001f) b = vmix(b, a, (0.001f - b.z) / (a.z - b.z));
  k = (float)wire_w * 0.5f / wire_eye.k, n = (float)wire_h * 0.5f / (wire_eye.k * wire_aspect);
  x0 = (float)wire_w * 0.5f + a.x / a.z * k, y0 = (float)wire_h * 0.5f - a.y / a.z * n;
  x1 = (float)wire_w * 0.5f + b.x / b.z * k, y1 = (float)wire_h * 0.5f - b.y / b.z * n;
  c[0] = x0 - x1, m[0] = x0, c[1] = x1 - x0, m[1] = (float)wire_w - 1 - x0, c[2] = y0 - y1, m[2] = y0, c[3] = y1 - y0, m[3] = (float)wire_h - 1 - y0;
  for (i = 0; i < 4; ++i) {
    if (fabs1(c[i]) < 1e-9f) {
      if (m[i] < 0) return;
    } else if (c[i] < 0) t0 = MAX(t0, m[i] / c[i]);
    else t1 = MIN(t1, m[i] / c[i]);
  }
  if (t0 > t1) return;
  {
    const float ax = x0 + (x1 - x0) * t0, ay = y0 + (y1 - y0) * t0, ex = x0 + (x1 - x0) * t1, ey = y0 + (y1 - y0) * t1;
    const int steps = MAX((int)MAX(fabs1(ex - ax), fabs1(ey - ay)), 1);
    int fx = (int)(ax * 65536) + 32768, fy = (int)(ay * 65536) + 32768;
    const int gx = (int)((ex - ax) * 65536 / (float)steps), gy = (int)((ey - ay) * 65536 / (float)steps);
    for (j = 0; j <= steps; ++j, fx += gx, fy += gy)
      if ((u32)(fx >> 16) < (u32)wire_w && (u32)(fy >> 16) < (u32)wire_h) wire_to[(fy >> 16) * wire_w + (fx >> 16)] = wire_c;
  }
}
static void wire_picture(const struct Eye *e, px *to, int w, int h, float aspect) {
  const struct Obj *o;
  wire_to = to, wire_w = w, wire_h = h, wire_eye = *e, wire_aspect = aspect;
  fill32(to, w * h, R.sky | CLEAR);
  for (o = world; o; o = obj_walk((struct Obj *)o, world)) {
    if (!IS_SOLID(o->type) || o->flags & F_GHOST) continue;
    wire_c = o->nrgb;
    obj_wires(o, wire_line, 1);
  }
}

const char *render_picture(const struct Eye *given, px *to, int w, int h, int ax, int ay, int (*done)(int, int)) {
  const float aspect = (float)(h * ay) / (float)(w * ax);
  const int step = R.super > 1 ? 1 : MAX(R.step, 1), effects = (R.glow || R.blur) && step == 1 && R.mode > RM_SOLID;
  const int fields = R.fields && !given && step == 1 && R.mode > RM_SOLID, aa = MAX(R.aa, 1);
  struct Extra x = {0, 0};
  struct Eye e;
  const struct Image *im = 0;
  const char *bad = 0;
  px *refined = 0;
  int y, i, f;
  float sharp = 1;
  render_stopped = 0;
  gamma_table();
  if (R.back == BG_PICTURE && *R.backdrop) {
    im = backdrop(&bad);
    if (bad) return bad;
  }
  if (effects) {
    x.z = mem_get((u32)(w * h) * 4), x.glow = mem_get((u32)(w * h) * 2);
    if (!x.z || !x.glow) bad = no_memory;
  }
  if (aa > 1 && step == 1 && R.super <= 1 && !(refined = mem_get((u32)w * 12))) bad = no_memory;
  for (f = 0; f < (fields ? 2 : 1) && !bad && !render_stopped; ++f) {
    const int by = fields ? 2 : step;
    px *row[2];
    row[0] = refined, row[1] = refined + w;
    scene_eval(now3 + (float)f * 0.5f);
    if (given) e = *given;
    else eye_camera(&e);
    sharp = e.focus;
    if (R.mode == RM_WIRE || R.mode == RM_SOLID) {
      if (R.mode == RM_WIRE) wire_picture(&e, to, w, h, aspect);
      else solid_picture(&e, to, w, w, h, aspect, R.sky | CLEAR);
      if (R.back == BG_PICTURE)
        for (y = 0; y < h; ++y) behind(to + y * w, w, y, h, im);
      if (done && !done(0, h)) render_stopped = 1;
      break;
    }
    if ((bad = trace_begin(world)) != 0) break;
    trace_eye(&e, w, h, aspect);
    for (y = f; y < h && !render_stopped; y += by) {
      px *const line = to + y * w;
      struct Shot s;
      trace_row(y, 0, w, step);
      if (R.super > 1) {
        for (i = 0; i < w; ++i) {
          if (effects) {
            trace_pixel((float)i + 0.5f, (float)y + 0.5f, &s);
            x.z[y * w + i] = s.z, x.glow[(y * w + i) * 2] = (u8)clampf(s.glow, 0, 255), x.glow[(y * w + i) * 2 + 1] = (u8)(clampf(s.glow_b, 0, 1) * 255);
          }
          finer(i, y, R.super, &line[i]);
        }
      } else
        for (i = 0; i < w; i += step) {
          const float mid = (float)step * 0.5f;
          trace_pixel((float)i + mid, (float)y + mid, &s);
          line[i] = pixel_of(&s);
          if (effects) x.z[y * w + i] = s.z, x.glow[(y * w + i) * 2] = (u8)clampf(s.glow, 0, 255), x.glow[(y * w + i) * 2 + 1] = (u8)(clampf(s.glow_b, 0, 1) * 255);
          if (step > 1) {
            int a, b;
            for (b = 0; b < step && y + b < h; ++b)
              for (a = 0; a < step && i + a < w; ++a) line[b * w + i + a] = line[i];
          }
        }
      if (refined) { /* the row before this one has its neighbours now */
        const int last = y + by >= h, here_ = y - by;
        int pass;
        for (pass = here_ >= 0 ? 0 : 1; pass < (last ? 2 : 1); ++pass) {
          const int yy = pass ? y : here_;
          const px *c = to + yy * w, *up = yy - by >= 0 ? to + (yy - by) * w : c, *dn = yy + by < h ? to + (yy + by) * w : c;
          px *const t = row[pass];
          trace_row(yy, 0, w, 1);
          for (i = 0; i < w; ++i) {
            const px m = c[i];
            if ((i && differ(m, c[i - 1], R.limit)) || (i + 1 < w && differ(m, c[i + 1], R.limit)) || differ(m, up[i], R.limit) || differ(m, dn[i], R.limit)) finer(i, yy, aa, &t[i]);
            else t[i] = m;
          }
        }
        /* rows are only replaced when nobody compares with them any more */
        {
          px *const keep = refined + 2 * w;
          {
            if (here_ - by >= 0) {
              copy_mem(to + (here_ - by) * w, keep, (u32)w * 4);
              behind(to + (here_ - by) * w, w, here_ - by, h, im);
              if (done && !done(here_ - by, here_ - by + 1)) render_stopped = 1;
            }
            if (here_ >= 0) copy_mem(keep, row[0], (u32)w * 4);
            if (last && here_ >= 0) {
              copy_mem(to + here_ * w, keep, (u32)w * 4);
              behind(to + here_ * w, w, here_, h, im);
              if (done && !done(here_, here_ + 1)) render_stopped = 1;
            }
            if (last) {
              copy_mem(to + y * w, row[1], (u32)w * 4);
              behind(to + y * w, w, y, h, im);
              if (done && !done(y, y + 1)) render_stopped = 1;
            }
          }
        }
      } else {
        for (i = y; i < MIN(y + step, h); ++i) behind(to + i * w, w, i, h, im);
        if (done && !done(y, MIN(y + step, h))) render_stopped = 1;
      }
    }
    if (f == (fields ? 1 : 0) && !render_stopped && step == 1) {
      if (effects && R.blur) blur_far(to, &x, w, h, sharp);
      if (effects && R.glow) glow_all(to, &x, w, h);
      if (R.flare) flares(to, w, h, &e, aspect);
      if (done && (effects || R.flare) && !done(0, h)) render_stopped = 1;
    }
    trace_end();
  }
  mem_put(x.z), mem_put(x.glow), mem_put(refined);
  return bad;
}

/* ---- the quick solid view ---- */

struct Corner { int x, y; int z; }; /* 1/16 pixels; z: nearer is larger */

static void flat_tri(px *to, int *zb, int stride, int w, int h, const struct Corner *a, const struct Corner *b, const struct Corner *c, px col) {
  const struct Corner *t;
  int y, y0, y1;
  float dzdx, dzdy, det;
  if (b->y < a->y) t = a, a = b, b = t;
  if (c->y < a->y) t = a, a = c, c = t;
  if (c->y < b->y) t = b, b = c, c = t;
  det = (float)(b->x - a->x) * (float)(c->y - a->y) - (float)(c->x - a->x) * (float)(b->y - a->y);
  if (det == 0) return;
  det = 16 / det;
  dzdx = ((float)(b->z - a->z) * (float)(c->y - a->y) - (float)(c->z - a->z) * (float)(b->y - a->y)) * det;
  dzdy = ((float)(c->z - a->z) * (float)(b->x - a->x) - (float)(b->z - a->z) * (float)(c->x - a->x)) * det;
  y0 = MAX((a->y + 7) >> 4, 0), y1 = MIN((c->y + 7) >> 4, h);
  for (y = y0; y < y1; ++y) {
    const int yy = y * 16 + 8;
    const float k = (float)(yy - a->y) / (float)MAX(c->y - a->y, 1);
    float xa = (float)a->x + (float)(c->x - a->x) * k, xb;
    int x0, x1, x;
    if (yy < b->y) xb = (float)a->x + (float)(b->x - a->x) * (float)(yy - a->y) / (float)MAX(b->y - a->y, 1);
    else xb = (float)b->x + (float)(c->x - b->x) * (float)(yy - b->y) / (float)MAX(c->y - b->y, 1);
    if (xa > xb) {
      const float q = xa;
      xa = xb, xb = q;
    }
    x0 = MAX(((int)xa + 7) >> 4, 0), x1 = MIN(((int)xb + 7) >> 4, w);
    if (x0 < x1) {
      int z = a->z + (int)(clampf(((float)(x0 * 16 + 8 - a->x) * dzdx + (float)(yy - a->y) * dzdy) * (1.0f / 16), -1e9f, 1e9f));
      const int dz = (int)clampf(dzdx, -1e9f, 1e9f);
      px *p = to + y * stride + x0;
      int *q = zb + y * w + x0;
      for (x = x1 - x0; x > 0; --x, z += dz, ++p, ++q)
        if (z > *q) *q = z, *p = col;
    }
  }
}
void solid_picture(const struct Eye *e, px *to, int stride, int w, int h, float aspect, u32 back) {
  int *zb = mem_get((u32)(w * h) * 4);
  struct Obj *o;
  int i, y;
  const float kx = (float)w * 8 / e->k, ky = (float)h * 8 / (e->k * aspect);
  for (y = 0; y < h; ++y) fill32(to + y * stride, w, back);
  if (!zb) return;
  for (o = world; o; o = obj_walk(o, world)) {
    struct Tris t;
    struct M m;
    struct Corner *c;
    const struct Obj *q;
    int skip = 0;
    if (!IS_SOLID(o->type) || o->flags & F_GHOST || o->nfade >= 255) continue;
    for (q = o; q->up && !skip; q = q->up) { /* what is cut away is not seen */
      if (q->type == T_METHOD && q->kind != ME_GROUND && q->kind != ME_SHRINK) skip = 1;
      if (q->flags & F_GHOST) skip = 1;
      if (q->up->type == T_LEVEL && q->up->op == OP_SUB) {
        const struct Obj *first = q->up->sub;
        while (first && !(IS_SOLID(first->type) || first->type == T_LEVEL)) first = first->next;
        if (first != q) skip = 1;
      }
    }
    if (skip || !tris_of(o, &t, w > 500)) continue;
    m = o->at;
    if (o->flags & F_INFINITE)
      for (i = 0; i < t.np; ++i) t.p[i] = vmul(t.p[i], 20);
    c = mem_get((u32)t.np * sizeof(*c) + 4);
    if (c) {
      const u32 rgb_ = look_of(o);
      const int r = (int)(rgb_ >> 16 & 255), g = (int)(rgb_ >> 8 & 255), b = (int)(rgb_ & 255);
      for (i = 0; i < t.np; ++i) {
        const struct V p = point(&m, t.p[i]), d = vsub(p, e->o);
        const float z = vdot(d, e->z), n = e->flat ? 1 : z > 1e-3f ? 1 / z : 0;
        t.p[i] = p;
        c[i].x = (int)clampf((float)(w * 8) + vdot(d, e->x) * n * kx, -4e5f, 4e5f), c[i].y = (int)clampf((float)(h * 8) - vdot(d, e->y) * n * ky, -4e5f, 4e5f);
        c[i].z = e->flat ? 0x20000000 - (int)clampf(z * 65536, -5e8f, 5e8f) : n > 0 ? (int)clampf(n * 1e7f, 1, 1e9f) : 0;
      }
      for (i = 0; i < t.nt; ++i) {
        const int *v = t.t + i * 3;
        struct V n, d;
        float l;
        int s;
        if (!c[v[0]].z || !c[v[1]].z || !c[v[2]].z) continue;
        n = vcross(vsub(t.p[v[1]], t.p[v[0]]), vsub(t.p[v[2]], t.p[v[0]]));
        d = e->flat ? e->z : vsub(t.p[v[0]], e->o);
        l = root(vdot(n, n) * vdot(d, d));
        if (l < 1e-20f) continue;
        l = vdot(n, d) / l;
        s = (int)((0.2f + 0.8f * fabs1(l)) * 256); /* a lamp at the eye */
        {
          const float side = vdot(n, e->x) / MAX(vlen(n), 1e-20f) * (l > 0 ? -1.0f : 1.0f); /* and a little from the right */
          s += (int)(side * 30);
        }
        s = CLAMP(s, 0, 256);
        flat_tri(to, zb, stride, w, h, &c[v[0]], &c[v[1]], &c[v[2]], (px)(r * s >> 8 << 16 | g * s >> 8 << 8 | b * s >> 8));
      }
      mem_put(c);
    }
    tris_free(&t);
  }
  mem_put(zb);
}
