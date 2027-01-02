/* The windows into the scene. */
#include "view.h"

const char *const view_names[NVIEWS] = {"Top", "Front", "Right", "Free", "Camera"};
struct View views[4];
int active, four = 1, grid_on = 1, snap_on, pmode;
float grid_size = 1;
struct V cur;
px back_c, pick_c, dim_c;
static px grid_c, axis_c, method_c;

/* ---- where things are ---- */

static const float *pixel_aspect(void) {
  static float a;
  a = D.ax > 0 && D.ay > 0 ? (float)D.ay / (float)D.ax : 1;
  return &a;
}
void view_setup(struct View *v) {
  const int w = MAX(v->r.x1 - v->r.x0, 1), h = MAX(v->r.y1 - v->r.y0, 1);
  struct Eye *e = &v->e;
  v->aspect = (float)h / (float)w * *pixel_aspect();
  e->flat = v->kind < VW_FREE, e->aperture = 0, e->focus = 1;
  if (v->kind == VW_CAMERA) {
    int pw = R.w ? R.w : 4, ph = R.h ? R.h : 3, ax = 1, ay = 1;
    float want;
    eye_camera(e);
    e->aperture = 0;
    if (R.w && R.h) pixel_shape(pw, ph, &ax, &ay);
    want = (float)(ph * ay) / (float)(pw * ax); /* all of the picture is in the window */
    if (want > v->aspect) e->k *= want / v->aspect;
    return;
  }
  if (v->kind == VW_FREE) {
    const float a = v->turn_ * (PI / 180), b = v->tilt * (PI / 180), c = fcos(b);
    e->z = v3(-fsin(a) * c, -fsin(b), -fcos(a) * c);
    e->x = v3(fcos(a), 0, -fsin(a));
    e->y = vcross(e->x, e->z);
    e->k = 0.45f;
    e->o = vmad(v->c, e->z, -v->k / e->k);
    return;
  }
  e->x = v->kind == VW_RIGHT ? v3(0, 0, -1) : v3(1, 0, 0);
  e->y = v->kind == VW_TOP ? v3(0, 0, -1) : v3(0, 1, 0);
  e->z = v->kind == VW_TOP ? v3(0, -1, 0) : v->kind == VW_FRONT ? v3(0, 0, -1) : v3(-1, 0, 0);
  e->k = v->k;
  e->o = vmad(v->c, e->z, -(v->k * 20 + 100));
}
int view_xy(const struct View *v, struct V p, float *x, float *y) {
  const struct V d = vsub(p, v->e.o);
  const float z = vdot(d, v->e.z), w = (float)(v->r.x1 - v->r.x0) * 0.5f, h = (float)(v->r.y1 - v->r.y0) * 0.5f;
  const float k = v->e.flat ? 1 / v->e.k : z > 1e-3f ? 1 / (v->e.k * z) : 0;
  *x = (float)v->r.x0 + w + vdot(d, v->e.x) * k * w, *y = (float)v->r.y0 + h - vdot(d, v->e.y) * k * h / v->aspect;
  return k > 0;
}
void view_ray(const struct View *v, int x, int y, struct V *o, struct V *d) {
  const float fx = ((float)(x - v->r.x0) + 0.5f) * 2 / (float)MAX(v->r.x1 - v->r.x0, 1) - 1, fy = (1 - ((float)(y - v->r.y0) + 0.5f) * 2 / (float)MAX(v->r.y1 - v->r.y0, 1)) * v->aspect;
  const struct V side = vmad(vmul(v->e.x, fx * v->e.k), v->e.y, fy * v->e.k);
  if (v->e.flat) *o = vadd(v->e.o, side), *d = v->e.z;
  else *o = v->e.o, *d = unit(vadd(v->e.z, side));
}
static float snap1(float v) { return (float)whole(v / grid_size + 0.5f) * grid_size; }
struct V view_point(const struct View *v, int x, int y) {
  struct V o, d, n = v->e.z, p;
  float k;
  view_ray(v, x, y, &o, &d);
  if (!v->e.flat && fabs1(d.y) > 0.08f) n = v3(0, 1, 0); /* on the ground, as high as the cursor */
  k = vdot(d, n);
  p = vmad(o, d, fabs1(k) > 1e-6f ? vdot(vsub(cur, o), n) / k : 1);
  if (v->e.flat) { /* exactly as deep as the cursor */
    if (v->kind == VW_TOP) p.y = cur.y;
    else if (v->kind == VW_FRONT) p.z = cur.z;
    else p.x = cur.x;
  } else if (n.y == 1) p.y = cur.y;
  if (snap_on && grid_size > 0) p = v3(v->kind == VW_RIGHT ? p.x : snap1(p.x), v->kind == VW_TOP || n.y == 1 ? p.y : snap1(p.y), v->kind == VW_FRONT ? p.z : snap1(p.z));
  p = v3(clampf(p.x, -1e6f, 1e6f), clampf(p.y, -1e6f, 1e6f), clampf(p.z, -1e6f, 1e6f));
  return p;
}
struct V view_axis(const struct View *v, int a, int ground) {
  if (!v->e.flat && ground) return a == 0 ? v3(1, 0, 0) : a == 1 ? v3(0, 0, -1) : v3(0, 1, 0);
  return a == 0 ? v->e.x : a == 1 ? v->e.y : vmul(v->e.z, -1);
}
int view_at(int x, int y) {
  int i;
  for (i = 0; i < (four ? 4 : 1); ++i)
    if (inside(&views[four ? i : active].r, x, y)) return four ? i : active;
  return -1;
}
void view_fit(struct View *v, int picked) {
  struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR), a, b;
  struct Obj *o;
  int i;
  float x = 0, y = 0;
  if (picked) {
    for (o = obj_picked(0); o; o = obj_picked(o))
      if (obj_bounds(o, &a, &b)) lo = v3(MIN(lo.x, a.x), MIN(lo.y, a.y), MIN(lo.z, a.z)), hi = v3(MAX(hi.x, b.x), MAX(hi.y, b.y), MAX(hi.z, b.z));
  } else
    for (o = world->sub; o; o = obj_walk(o, world)) /* lamps and cameras may be far away */
      if (IS_SOLID(o->type) && obj_bounds(o, &a, &b)) lo = v3(MIN(lo.x, a.x), MIN(lo.y, a.y), MIN(lo.z, a.z)), hi = v3(MAX(hi.x, b.x), MAX(hi.y, b.y), MAX(hi.z, b.z));
  if (lo.x > hi.x && !obj_bounds(world, &lo, &hi)) lo = v3(-5, -5, -5), hi = v3(5, 5, 5);
  v->c = vmix(lo, hi, 0.5f);
  view_setup(v);
  for (i = 0; i < 8; ++i) {
    const struct V d = vsub(v3(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z), v->c);
    x = MAX(x, fabs1(vdot(d, v->e.x))), y = MAX(y, fabs1(vdot(d, v->e.y)));
  }
  v->k = clampf(MAX(x, y / MAX(v->aspect, 0.01f)) * (v->kind == VW_FREE ? 1.05f : 1.15f), 0.01f, 1e6f);
}

/* ---- lines ---- */

px wire_px(u32 rgb) {
  const int l = (int)(rgb >> 16 & 255) * 3 + (int)(rgb >> 8 & 255) * 6 + (int)(rgb & 255);
  if (l < 700) rgb = mix(rgb, 0xFFFFFF, 80); /* it has to be seen on the dark ground */
  return D.kind == K_RGB16 || D.kind == K_RGB24 ? rgb & RGB_MASK : UI_PX | (px)nearest(rgb);
}
void view_colours(void) {
  back_c = UI_PX | (px)nearest_exact(0x202830), grid_c = UI_PX | (px)nearest_exact(0x404850), axis_c = UI_PX | (px)nearest_exact(0x707880);
  pick_c = UI_PX | (px)nearest_exact(0xFFF060), dim_c = UI_PX | (px)nearest_exact(0x60A0A0), method_c = UI_PX | (px)nearest_exact(0x50C0B0);
  if (grid_c == back_c) grid_c = UI_PX | (px)nearest_exact(0x585858);
  if (axis_c == back_c || axis_c == grid_c) axis_c = UI_PX | (px)nearest_exact(0x909090);
  if (pick_c == pens[PEN_MID]) pick_c = pens[PEN_LIGHT];
}

static struct { px *at, was; } *over; /* what is below the lines for the moment */
static int nover, room_over, overlay;
static const struct View *vw;
static px vc;
static float last_x, last_y, last_z, half_w, half_h, mid_x, mid_y, scale_x, scale_y;
static struct V last_p;

static inline void dot2(int x, int y, px *row) {
  if (overlay) {
    if (nover >= room_over) return;
    over[nover].at = row + x, over[nover++].was = row[x];
  }
  row[x] = vc;
  (void)y;
}
static void line2(int x0, int y0, int x1, int y1) { /* inside the window already */
  int dx, dy, e, i, step, lo, hi;
  if (y0 > y1) i = x0, x0 = x1, x1 = i, i = y0, y0 = y1, y1 = i;
  dx = ABS(x1 - x0), dy = y1 - y0, step = x1 > x0 ? 1 : -1;
  if (!overlay) { /* the whole window is being drawn: nothing to remember */
    px *p = scr + y0 * scr_w + x0;
    const px c = vc;
    if (!dy) {
      fill32(MIN(p, p + dx * step), dx + 1, c);
    } else if (dx > dy) {
      const int down = scr_w;
      for (e = dx >> 1, i = dx + 1; i; --i) {
        *p = c, p += step;
        if (e < dy) e += dx, p += down;
        e -= dy;
      }
    } else {
      const int down = scr_w;
      for (e = dy >> 1, i = dy + 1; i; --i) {
        *p = c, p += down;
        if (e < dx) e += dy, p += step;
        e -= dx;
      }
    }
  } else {
    px *row = scr + y0 * scr_w;
    lo = hi = x0;
    if (dx > dy) {
      e = dx >> 1;
      for (i = dx; i >= 0; --i) {
        dot2(x0, y0, row);
        hi = x0;
        x0 += step;
        if ((e -= dy) < 0 && i) {
          e += dx;
          dirty_add(&shown, y0, MIN(lo, hi), MAX(lo, hi) + 1);
          ++y0, row += scr_w, lo = hi = x0;
        }
      }
      if (y0 < D.h) dirty_add(&shown, MIN(y0, y1), MIN(lo, hi), MAX(lo, hi) + 1);
    } else {
      e = dy >> 1;
      for (i = dy; i >= 0; --i) {
        dot2(x0, y0, row);
        dirty_add(&shown, y0, x0, x0 + 1);
        ++y0, row += scr_w;
        if ((e -= dx) < 0) e += dy, x0 += step;
      }
    }
  }
}
static void clip_line(float x0, float y0, float x1, float y1) {
  const float l = (float)vw->r.x0, t = (float)vw->r.y0, r = (float)vw->r.x1 - 1, b = (float)vw->r.y1 - 1;
  float a = 0, c = 1, k;
  const float dx = x1 - x0, dy = y1 - y0;
#define CUT(p, q)                 \
  if ((p) == 0) {                 \
    if ((q) < 0) return;          \
  } else {                        \
    k = (q) / (p);                \
    if ((p) < 0) a = MAX(a, k);   \
    else c = MIN(c, k);           \
  }
  if (x0 < l || x0 > r || y0 < t || y0 > b || x1 < l || x1 > r || y1 < t || y1 > b) {
    CUT(-dx, x0 - l) CUT(dx, r - x0) CUT(-dy, y0 - t) CUT(dy, b - y0)
    if (a > c) return;
    x1 = x0 + dx * c, y1 = y0 + dy * c, x0 += dx * a, y0 += dy * a;
    x0 = clampf(x0, l, r), x1 = clampf(x1, l, r), y0 = clampf(y0, t, b), y1 = clampf(y1, t, b);
  }
  line2((int)x0, (int)y0, (int)x1, (int)y1);
}
static void lines_for(const struct View *v) {
  vw = v;
  half_w = (float)(v->r.x1 - v->r.x0) * 0.5f, half_h = (float)(v->r.y1 - v->r.y0) * 0.5f;
  mid_x = (float)v->r.x0 + half_w, mid_y = (float)v->r.y0 + half_h;
  scale_x = half_w / v->e.k, scale_y = half_h / (v->e.k * v->aspect);
}
static void wire(struct V p, int down) {
  const struct V d = vsub(p, vw->e.o);
  const float near = 0.01f;
  float x = vdot(d, vw->e.x), y = vdot(d, vw->e.y), z = 1;
  if (vw->e.flat) x = mid_x + x * scale_x, y = mid_y - y * scale_y;
  else {
    const struct V q = v3(x, y, vdot(d, vw->e.z)), from = last_p; /* as the eye sees them */
    z = q.z;
    if (z >= near) x = mid_x + x / z * scale_x, y = mid_y - y / z * scale_y;
    if (down && (z < near) != (last_z < near)) { /* cut where it goes through the plane of the eye */
      const float f = clampf((near - from.z) / (q.z - from.z), 0, 1);
      const float cx = clampf(mid_x + (from.x + (q.x - from.x) * f) / near * scale_x, -1e7f, 1e7f), cy = clampf(mid_y - (from.y + (q.y - from.y) * f) / near * scale_y, -1e7f, 1e7f);
      if (z < near) x = cx, y = cy;
      else last_x = cx, last_y = cy;
    } else if (z < near) down = 0;
    last_p = q;
  }
  x = clampf(x, -1e7f, 1e7f), y = clampf(y, -1e7f, 1e7f);
  if (down) clip_line(last_x, last_y, x, y);
  last_x = x, last_y = y, last_z = z;
}

/* ---- over the window ---- */

void over_begin(const struct View *v) {
  over_end();
  if (!over) {
    room_over = 60000;
    over = mem_get((u32)room_over * sizeof(*over));
    if (!over) room_over = 0;
  }
  lines_for(v);
  vc = pick_c;
  overlay = 1;
}
void over_line(struct V p, int down) { wire(p, down); }
void over_wires(struct Obj *o, const struct M *m) {
  struct Obj *c;
  const struct M was = o->at;
  if (o->type == T_KEY) return;
  if (m) o->at = mmul(m, &o->at);
  obj_wires(o, wire, 0);
  o->at = was;
  for (c = o->sub; c; c = c->next)
    if (nover < 20000) over_wires(c, m);
}
void over_box(int x0, int y0, int x1, int y1) {
  const float l = (float)x0, t = (float)y0, r = (float)x1, b = (float)y1;
  clip_line(l, t, r, t), clip_line(r, t, r, b), clip_line(r, b, l, b), clip_line(l, b, l, t);
}
void over_end(void) {
  while (nover) {
    const int i = --nover, at = (int)(over[i].at - scr), y = at / scr_w, x = at - y * scr_w;
    *over[i].at = over[i].was;
    dirty_add(&shown, y, x, x + 1);
  }
  overlay = 0;
}

/* ---- a window ---- */

static void mark_points(const struct View *v, const struct Obj *o) {
  const int n = o->nu * o->nv;
  int i;
  float x, y;
  for (i = 0; i < n; ++i) {
    int ix, iy;
    if (!view_xy(v, point(&o->at, o->q[i]), &x, &y) || x < (float)v->r.x0 + 2 || y < (float)v->r.y0 + 2 || x > (float)v->r.x1 - 3 || y > (float)v->r.y1 - 3) continue;
    ix = (int)x, iy = (int)y;
    if (o->mark[i]) box(ix - 1, iy - 1, ix + 2, iy + 2, pick_c);
    else box(ix - 1, iy, ix + 2, iy + 1, pens[PEN_LIGHT]), box(ix, iy - 1, ix + 1, iy + 2, pens[PEN_LIGHT]);
  }
}
static void grid_draw(const struct View *v) {
  const float px_per = (float)(v->r.x1 - v->r.x0) * 0.5f / v->e.k;
  float g = grid_size > 0 ? grid_size : 1;
  int i, k;
  if (v->kind == VW_FREE) { /* a floor */
    int n;
    while (g * 12 < v->k) g *= 10;
    n = CLAMP((int)(v->k * 1.5f / g), 4, 12);
    for (i = -n; i <= n; ++i) {
      const float a = (float)i * g, b = (float)n * g, cx = snap1(v->c.x), cz = snap1(v->c.z);
      vc = fabs1(cx + a) < g * 0.01f ? axis_c : grid_c;
      wire(v3(cx + a, 0, cz - b), 0), wire(v3(cx + a, 0, cz + b), 1);
      vc = fabs1(cz + a) < g * 0.01f ? axis_c : grid_c;
      wire(v3(cx - b, 0, cz + a), 0), wire(v3(cx + b, 0, cz + a), 1);
    }
    return;
  }
  while (g * px_per < 7) g *= g * px_per * 2 < 7 ? 10 : 2;
  for (k = 0; k < 2; ++k) {
    const struct V u = k ? v->e.y : v->e.x;
    const float c = vdot(v->c, u), h = v->e.k * (k ? v->aspect : 1);
    for (i = whole((c - h) / g); (float)i * g <= c + h; ++i) {
      const float at = ((float)i * g - c) * (k ? scale_y : scale_x);
      vc = i ? grid_c : axis_c;
      if (k) clip_line((float)v->r.x0, mid_y - at, (float)v->r.x1 - 1, mid_y - at);
      else clip_line(mid_x + at, (float)v->r.y0, mid_x + at, (float)v->r.y1 - 1);
    }
  }
}
int skeleton_shown(const struct Obj *o) { /* the first one, as it is at the moment; the others are only its keys */
  const struct Obj *c;
  while (o->up && o->up->type == T_BONES) o = o->up;
  if (!o->up || o->up->type != T_METHOD) return 1;
  for (c = o->up->sub; c && c->type != T_BONES; c = c->next) {}
  return c == o;
}
static int is_shown(const struct Obj *o, int *method) { /* what methods hold is seen when there is a reason */
  const struct Obj *p;
  int picked = 0;
  *method = 0;
  if (o->flags & F_HIDE) return 0;
  for (p = o; p; p = p->up) {
    picked |= p->sel;
    if (p != o && p->flags & F_HIDE) return 0;
    if (p->type != T_METHOD) continue;
    *method = 1;
    if (p->kind == ME_GROUND) *method = 0;
    if (p->kind == ME_MORPH && !picked && !p->sel && !(p->flags & F_OPEN)) return 0;
  }
  return o->type != T_BONES || skeleton_shown(o);
}
static void name_tag(const struct View *v) {
  const char *s = view_names[v->kind];
  const int w = str_len(s) * FW + 4 * sx;
  if (v->r.x1 - v->r.x0 < w + 8 || v->r.y1 - v->r.y0 < FH + 8) return;
  box(v->r.x0, v->r.y0, v->r.x0 + w, v->r.y0 + 10 * sy, pens[v == &views[active] ? PEN_ACC : PEN_MID]);
  text(v->r.x0 + 2 * sx, v->r.y0 + sy, s, v == &views[active] ? PEN_LIGHT : PEN_DARK);
}
void view_draw(struct View *v) {
  struct Obj *o;
  int pass, method, w = v->r.x1 - v->r.x0, h = v->r.y1 - v->r.y0, i;
  over_end();
  if (w < 4 || h < 4) return;
  view_setup(v);
  lines_for(v);
  if (v->mode == VM_PICTURE) v->mode = VM_WIRE;
  if (v->mode == VM_SOLID) {
    solid_picture(&v->e, scr + v->r.y0 * scr_w + v->r.x0, scr_w, w, h, v->aspect, back_c);
    for (i = v->r.y0; i < v->r.y1; ++i) dirty_add(&shown, i, v->r.x0, v->r.x1);
  } else {
    box(v->r.x0, v->r.y0, v->r.x1, v->r.y1, back_c);
    if (grid_on && v->kind != VW_CAMERA) grid_draw(v);
  }
  for (pass = 0; pass < 2; ++pass)
    for (o = world->sub; o; o = obj_walk(o, world)) {
      const struct Obj *p = o;
      if (o->type == T_KEY || !is_shown(o, &method)) continue;
      while (p && !p->sel) p = p->up;
      if ((p != 0) != pass || (v->mode == VM_SOLID && !pass && IS_SOLID(o->type))) continue;
      if (v->kind == VW_CAMERA && (o->type == T_CAMERA || (!pass && (o->type == T_MAP || o->type == T_LIGHT)))) continue;
      vc = pass ? pick_c : method ? method_c : o->type == T_MAP ? dim_c : wire_px(o->nrgb);
      obj_wires(o, wire, o->ntri < 3000 && o->nu * o->nv < 600);
    }
  if (pmode)
    for (o = world->sub; o; o = obj_walk(o, world))
      if (o->sel && o->nu && is_shown(o, &method)) mark_points(v, o);
  if (v->kind == VW_CAMERA && R.w && R.h) { /* the edge of the picture */
    int ax, ay;
    float want;
    pixel_shape(R.w, R.h, &ax, &ay);
    want = (float)(R.h * ay) / (float)(R.w * ax);
    vc = dim_c;
    if (want < v->aspect) clip_line((float)v->r.x0, mid_y - half_h * want / v->aspect, (float)v->r.x1, mid_y - half_h * want / v->aspect), clip_line((float)v->r.x0, mid_y + half_h * want / v->aspect - 1, (float)v->r.x1, mid_y + half_h * want / v->aspect - 1);
    else clip_line(mid_x - half_w * v->aspect / want, (float)v->r.y0, mid_x - half_w * v->aspect / want, (float)v->r.y1), clip_line(mid_x + half_w * v->aspect / want - 1, (float)v->r.y0, mid_x + half_w * v->aspect / want - 1, (float)v->r.y1);
  }
  if (v->kind != VW_CAMERA) { /* the cursor in space */
    float x, y;
    vc = pens[PEN_LIGHT];
    if (view_xy(v, cur, &x, &y)) {
      const float s = 4 * (float)sx, t = 3 * (float)sy;
      clip_line(x - s, y, x + s, y), clip_line(x, y - t, x, y + t);
    }
  }
  name_tag(v);
}
