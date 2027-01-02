/* Nyx3D itself: what is around the view windows, tools, menus, commands, keys. */
#include "view.h"
#include "rpl.h"
#include "rplui.h"
#include "../paint/rexx.h"

const char program[] = "Nyx3D", version[] = "Nyx3D 1.0";
const char version_tag[] __attribute__((used, aligned(4))) = "$VER: Nyx3D 1.0 (2.1.2027)";
const char *app_trouble;
static int quit;

/* ---- tools ---- */

enum {
  TL_SELECT, TL_MOVE, TL_TURN, TL_SIZE, TL_STRETCH, TL_SKEW, TL_MIRROR, TL_BEND, TL_TWIST, TL_MAGNET, TL_REACH, TL_CURSOR,
  TL_RECT, TL_DISC, TL_POLY, TL_BOX, TL_PRISM, TL_PYRAMID, TL_BALL, TL_TUBE, TL_CONE, TL_HYPER, TL_MESH, TL_TORUS,
  TL_CURVE, TL_LINES, TL_HELIX, TL_AXIS, TL_BONES, TL_LAMP, TL_SPOT, TL_SUN, TL_CAMERA, TL_MAP, TL_LAND, TL_TREE, TL_OFFSET, NTOOLS
};
static const struct ToolInfo { const char *label; u8 shape; s8 n; const char *hint[3]; } tools[NTOOLS] = { /* shape: of the object type; n: points, or less than 0 for as many as the user wants and then so many */
    {"Select", 0, 0, {"Click on an object, or draw a box around some. Shift adds.", 0, 0}},
    {"Move", 0, 2, {"From where?", "To where?", 0}},
    {"Turn", 0, 2, {"Start of the angle?", "End of the angle?", 0}},
    {"Size", 0, 2, {"First distance from the middle?", "New distance?", 0}},
    {"Strtch", 0, 2, {"Start?", "How much in both directions?", 0}},
    {"Skew", 0, 2, {"Start?", "How much?", 0}},
    {"Mirror", 0, 2, {"Mirror line: from?", "to?", 0}},
    {"Bend", 0, 3, {"Foot of the axis?", "Its top?", "How far is the top to go?"}},
    {"Twist", 0, 3, {"Foot of the axis?", "Its top?", "How much? To the right or left"}},
    {"Magnet", 0, 2, {"Pull what is near here...", "to where?", 0}},
    {"Reach", 0, 2, {"Which joint of the selected skeleton?", "Where is it to go?", 0}},
    {"Cursor", 0, 1, {"Where? New points are as deep as the cursor.", 0, 0}},
    {"Rect", T_RECT, 2, {"One corner?", "The other corner?", 0}},
    {"Disc", T_DISC, 2, {"Middle?", "Radius?", 0}},
    {"Polygn", T_POLY, -1, {"Corners; the right button ends", 0, 0}},
    {"Box", T_BOX, 3, {"One corner?", "The other corner?", "How deep?"}},
    {"Prism", T_PRISM, -2, {"Corners; the right button ends", "How deep?", 0}},
    {"Pyramd", T_PYRAMID, -2, {"Corners; the right button ends", "How high?", 0}},
    {"Ball", T_BALL, 2, {"Middle?", "Radius?", 0}},
    {"Tube", T_TUBE, 3, {"Middle?", "Radius?", "How long?"}},
    {"Cone", T_CONE, 3, {"Middle?", "Radius?", "How high?"}},
    {"Hyper", T_HYPER, 3, {"Middle?", "Radius?", "How long?"}},
    {"Mesh", T_MESH, 2, {"One corner?", "The other corner?", 0}},
    {"Torus", T_MESH, 3, {"Middle?", "Radius?", "How thick?"}},
    {"Curve", T_CURVE, -1, {"Points; the right button ends", 0, 0}},
    {"Lines", T_CURVE, -1, {"Points; the right button ends", 0, 0}},
    {"Helix", T_CURVE, 3, {"Axis: from?", "to?", "Radius?"}},
    {"Axis", T_AXIS, 2, {"From?", "To?", 0}},
    {"Bones", T_BONES, -1, {"Joints from the root on; the right button ends", 0, 0}},
    {"Lamp", T_LIGHT, 1, {"Where?", 0, 0}},
    {"Spot", T_LIGHT, 2, {"Where?", "It shines at?", 0}},
    {"Sun", T_LIGHT, 2, {"It shines from?", "to?", 0}},
    {"Camera", T_CAMERA, 2, {"Where?", "It looks at?", 0}},
    {"Mappng", T_MAP, 3, {"Middle, or one corner?", "Radius, or the other corner?", "How long?"}},
    {"Land", T_MESH, 2, {"One corner?", "The other corner?", 0}},
    {"Tree", T_LEVEL, 2, {"Root?", "Top?", 0}},
    {"Offset", T_OFFSET, 1, {"Where?", 0, 0}},
};
static int tool, map_kind = MAP_FLAT, copy_mode, pivot_mode; /* pivot_mode: 0 own middle, 1 the cursor, 2 the first click */
u32 new_rgb = 0xC0C0C0;
#define MAXPT 256
static struct V pt[MAXPT];
static int npt, phase2; /* phase2: the points of an outline are complete */
static struct View *pt_view;
static int mouse_x, mouse_y, down_x, down_y, pressed;

/* ---- the screen around ---- */

static int tools_on = 1, list_on = 1, time_on = 1;
static struct Rect r_tools, r_list, r_time, r_say, r_views;
extern const char *const *const tool_pictures[];
static int list_top, bar_choice, bar_style; /* of the tools: what the user chose, and what that is on this display */
static struct ToolSize tsize;
static void tool_draw(int i, struct Rect r) { tool_button(r.x0, r.y0, &tsize, r.x1 - r.x0, r.y1 - r.y0, tool_pictures[i], tools[i].label, i == tool); }
static struct ToolStrip strip = {.n = NTOOLS, .draw = tool_draw};

static int later; /* commands come one after the other: what is to be drawn when there is time. 1: on */
#define LATER(bit)   \
  if (later) {       \
    later |= (bit);  \
    return;          \
  }
static char message[120];

static const char *const menu_long[8] = {"Project", "Edit", "Create", "Change", "Motion", "Material", "View", "Picture"};
static const char *const menu_short[8] = {"Proj", "Edit", "New", "Chng", "Motn", "Mat", "View", "Pic"};
static int menu_at[9];

static void bar_draw(void) {
  LATER(16)
  const int narrow = D.w / FW < 78;
  const char *const *names = narrow ? menu_short : menu_long;
  int i, x = 4 * sx;
  box(0, 0, D.w, 10 * sy, pens[PEN_LIGHT]);
  for (i = 0; i < 8; ++i) {
    menu_at[i] = x - 4 * sx;
    text(x, sy, names[i], PEN_DARK);
    x += str_len(names[i]) * FW + (D.w < 400 ? 6 * sx : FW * 3 / 2);
  }
  menu_at[8] = x;
  if (D.w / FW >= 64) {
    char b[40];
    str_add(str_add(b, "in "), here->name);
    i = D.w - 8 * sx - str_len(b) * FW;
    if (i > x) text(i, sy, b, PEN_ACC);
  }
  box(0, 9 * sy, D.w, 10 * sy, pens[PEN_DARK]);
}
static void say_draw(void) {
  box(r_say.x0, r_say.y0, r_say.x1, r_say.y1, pens[PEN_MID]);
  text_fit(r_say.x0 + 4 * sx, r_say.y0 + sy, message, PEN_DARK, (r_say.x1 - r_say.x0) / FW - 1);
}
void say(const char *s) {
  int i;
  for (i = 0; s[i] && i < 119; ++i) message[i] = s[i];
  message[i] = 0;
  say_draw();
}
void bar_text(const char *s) { say(s), flush(); }
void redraw_all(void) { draw_all(); }
void show_palette(void) { design_colours(); }
void hover_off(void) { over_end(); }
void tell(const char *e) {
  sys_pointer(PTR_CROSS);
  if (e) ui_tell(e);
}

int stop_asked(void) {
  struct Ev e;
  int stop = 0;
  while (sys_event(&e, 0))
    if (e.type == EV_KEY && (e.key == KEY_ESC || e.key == ' ')) stop = 1;
  return stop;
}
int busy_step(const char *what, int done, int of) {
  static u32 last;
  char b[80], *p;
  if (sys_ticks() - last < 10) return 1;
  last = sys_ticks();
  p = str_num(str_add(str_add(b, what), " "), done);
  str_add(str_num(str_add(p, " / "), of), "   Esc stops");
  say(b);
  flush();
  return !stop_asked();
}

static void layout(void) {
  int y0 = 10 * sy, y1 = D.h;
  int list_w;
  bar_style = bar_choice ? bar_choice : D.w >= 600 ? BAR_BOTH : BAR_ICONS;
  tsize = tool_size(bar_style, 6, D.ax, D.ay);
  list_w = MIN((bar_style == BAR_BOTH && D.w < 800 ? 17 : 20) * FW, D.w / 3);
  r_say.x0 = 0, r_say.x1 = D.w, r_say.y1 = y1, r_say.y0 = y1 -= 10 * sy;
  r_time.x0 = 0, r_time.x1 = D.w, r_time.y1 = y1, r_time.y0 = time_on ? y1 - 12 * sy : y1;
  y1 = r_time.y0;
  if (bar_style == BAR_ICONS && strip_fits(NTOOLS, tsize.h * 2 - 2 * sy, y1 - y0)) tsize.w = tsize.w * 2 - 4 * sx, tsize.h = tsize.h * 2 - 2 * sy, tsize.kx *= 2, tsize.ky *= 2;
  strip.h = tsize.h;
  r_tools.x0 = 0, r_tools.y0 = y0, r_tools.y1 = y1;
  r_tools.x1 = !tools_on ? 0 : tsize.w + (strip_fits(NTOOLS, tsize.h, y1 - y0) ? 0 : STRIP_BAR);
  strip_place(&strip, r_tools);
  r_list.x1 = D.w, r_list.x0 = list_on ? D.w - list_w : D.w, r_list.y0 = y0, r_list.y1 = y1;
  r_views.x0 = r_tools.x1, r_views.x1 = r_list.x0, r_views.y0 = y0, r_views.y1 = y1;
  if (four) {
    const int mx = (r_views.x0 + r_views.x1) / 2, my = (r_views.y0 + r_views.y1) / 2;
    int i;
    for (i = 0; i < 4; ++i) {
      struct Rect *r = &views[i].r;
      r->x0 = i & 1 ? mx + sx : r_views.x0, r->x1 = i & 1 ? r_views.x1 : mx;
      r->y0 = i & 2 ? my + sy : r_views.y0, r->y1 = i & 2 ? r_views.y1 : my;
    }
  } else views[active].r = r_views;
}

static void tools_draw(void) {
  if (!tools_on) return;
  box(r_tools.x0, r_tools.y0, r_tools.x1, r_tools.y1, pens[PEN_MID]);
  strip_show(&strip);
}

/* ---- the list of objects ---- */

static struct Obj *list_next(struct Obj *o) { /* only what is open */
  if (o->sub && o->flags & F_OPEN) return o->sub;
  while (o != world && !o->next) o = o->up;
  return o == world ? 0 : o->next;
}
static int depth_of(const struct Obj *o) {
  int n = 0;
  while (o->up) o = o->up, ++n;
  return n;
}
static int list_rows(void) { return MAX((r_list.y1 - r_list.y0 - 2 * sy) / (9 * sy), 1); }
static void list_draw(void) {
  LATER(4)
  struct Obj *o = world;
  int i, n = 0;
  const int rows = list_rows(), chars = (r_list.x1 - r_list.x0) / FW;
  if (!list_on) return;
  for (o = world; o; o = list_next(o)) ++n;
  list_top = CLAMP(list_top, 0, MAX(n - rows, 0));
  box(r_list.x0, r_list.y0, r_list.x1, r_list.y1, pens[PEN_LIGHT]);
  frame3d(r_list.x0, r_list.y0, r_list.x1, r_list.y1, 1);
  for (i = 0, o = world; o && i < list_top + rows; o = list_next(o), ++i) {
    const int y = r_list.y0 + sy + (i - list_top) * 9 * sy, in = MIN(depth_of(o), chars - 8);
    const int x = r_list.x0 + 3 * sx + in * FW / 2, pen = o->sel ? PEN_LIGHT : PEN_DARK;
    static const char *const signs[NTYPES] = {"", "", "", "", "", "", "", "", "", "", "", "", "", "*", "@", "%", "~", "|", "+", "+", "Y", "!", "'"};
    if (i < list_top) continue;
    if (o->sel) box(r_list.x0 + sx, y, r_list.x1 - 5 * sx, y + 9 * sy, pens[PEN_ACC]);
    if (o->sub) text(x, y, o->flags & F_OPEN ? "-" : "+", pen);
    text(x + FW, y, signs[o->type], pen);
    text_fit(x + FW + (*signs[o->type] ? FW : FW / 2), y, o->name, pen, chars - (x + 2 * FW - r_list.x0) / FW - 1);
    if (o == here) box(r_list.x0 + sx, y, r_list.x0 + 3 * sx, y + 9 * sy, pens[PEN_ACC]);
    if (o->flags & F_HIDE) box(x + 2 * FW, y + 4 * sy, r_list.x1 - 8 * sx, y + 5 * sy, pens[pen]);
  }
  {
    const int h = r_list.y1 - r_list.y0 - 2 * sy, a = list_top * h / MAX(n, 1), b = MIN(list_top + rows, n) * h / MAX(n, 1);
    box(r_list.x1 - 5 * sx, r_list.y0 + sy, r_list.x1 - sx, r_list.y1 - sy, pens[PEN_MID]);
    box(r_list.x1 - 4 * sx, r_list.y0 + sy + a, r_list.x1 - 2 * sx, r_list.y0 + sy + MAX(b, a + 3 * sy), pens[PEN_ACC]);
  }
}
static void list_to(const struct Obj *o) { /* so that it can be seen */
  struct Obj *p;
  int i = 0;
  for (p = o->up; p; p = p->up) p->flags |= F_OPEN;
  for (p = world; p && p != o; p = list_next(p)) ++i;
  if (i < list_top || i >= list_top + list_rows()) list_top = MAX(i - list_rows() / 2, 0);
}

/* ---- time ---- */

static int time_x(float f) {
  const int x0 = 30 * sx + 4 * FW, x1 = D.w - 8 * sx;
  return x0 + (int)(clampf(f / (float)MAX(frames3, 1), 0, 1) * (float)(x1 - x0));
}
static void time_draw(void) {
  LATER(8)
  struct Obj *o, *c;
  char b[16];
  int i, step = 1;
  const int y0 = r_time.y0, y1 = r_time.y1;
  if (!time_on) return;
  box(0, y0, D.w, y1, pens[PEN_MID]);
  frame3d(0, y0, 13 * sx, y1, 0), text(3 * sx, y0 + 2 * sy, ">", PEN_DARK);
  str_num(b, (int)(now3 + 0.5f));
  text(18 * sx, y0 + 2 * sy, b, PEN_DARK);
  box(time_x(0) - 2 * sx, y0 + sy, time_x((float)frames3) + 3 * sx, y1 - sy, pens[PEN_LIGHT]);
  while (time_x((float)step) - time_x(0) < 5 * sx) step *= step % 3 == 2 ? 5 : 2;
  for (i = 0; i <= frames3; i += step) box(time_x((float)i), y1 - (i % (step * 5) ? 3 : 5) * sy, time_x((float)i) + sx, y1 - sy, pens[PEN_MID]);
  for (o = obj_picked(0); o; o = obj_picked(o)) { /* its keys, and those of what it is in */
    struct Obj *l;
    for (l = o; l; l = l->up) {
      struct Obj *me;
      int first = 1;
      if (l->type != T_LEVEL && l->type != T_METHOD) continue;
      for (me = l->type == T_METHOD ? l : l->sub; me; me = l->type == T_METHOD ? 0 : me->next)
        if (me->type == T_METHOD)
          for (c = me->sub, first = 1; c; c = c->next) {
            if (c->type != T_KEY && c->type != T_BONES) continue;
            if (c->type == T_BONES && first) {
              first = 0;
              continue;
            }
            box(time_x(c->par[0]) - sx, y0 + 2 * sy, time_x(c->par[0]) + 2 * sx, y0 + 6 * sy, pens[PEN_ACC]);
          }
      if (l != o) break;
    }
  }
  i = time_x(now3);
  box(i - sx, y0 + sy, i + 2 * sx, y1 - sy, pens[PEN_DARK]);
}

/* ---- everything ---- */

static void views_draw(void) {
  LATER(2)
  int i;
  over_end();
  if (!four) view_draw(&views[active]);
  else {
    box((r_views.x0 + r_views.x1) / 2, r_views.y0, (r_views.x0 + r_views.x1) / 2 + sx, r_views.y1, pens[PEN_LIGHT]);
    box(r_views.x0, (r_views.y0 + r_views.y1) / 2, r_views.x1, (r_views.y0 + r_views.y1) / 2 + sy, pens[PEN_LIGHT]);
    for (i = 0; i < 4; ++i) view_draw(&views[i]);
  }
}
void draw_all(void) {
  over_end();
  layout();
  bar_draw();
  tools_draw();
  views_draw();
  list_draw();
  time_draw();
  say_draw();
}
void refresh_all(void) {
  scene_eval(now3);
  views_draw();
  list_draw();
  time_draw();
  bar_draw();
}
static u32 later_shown;
static int commands; /* since the last tick */
static void show_now(void) {
  const int what = later;
  later = 0, later_shown = sys_ticks();
  if (what & 2) views_draw();
  if (what & 4) list_draw();
  if (what & 8) time_draw();
  if (what & 16) bar_draw();
}
static void picks_changed(void) {
  views_draw();
  list_draw();
  time_draw();
}
static void hint(void) {
  const struct ToolInfo *t = &tools[tool];
  int i = t->n < 0 ? phase2 : MIN(npt, 2);
  if (pmode && tool == TL_SELECT) say("Click on points, or draw a box around some. Shift adds.");
  else say(t->hint[i] ? t->hint[i] : "");
}
static void drop_points(void) {
  over_end();
  npt = phase2 = 0;
  hint();
}
static void tool_set(int t) {
  tool = CLAMP(t, 0, NTOOLS - 1);
  drop_points();
  strip_to(&strip, tool);
  tools_draw();
}

/* ---- making objects ---- */

static void put_in(struct Obj *o) { /* as the newest in the current level, and selected */
  if (!o) {
    tell(no_memory);
    return;
  }
  obj_unpick();
  obj_add(here, o);
  o->sel = 1;
  list_to(o);
  scene_eval(now3);
}
/* How far along the line through base the mouse is. Seen from the end of the line: the distance. */
static float along(const struct View *v, struct V base, struct V dir, int x, int y) {
  struct V o, d, n;
  float k;
  view_ray(v, x, y, &o, &d);
  n = vcross(dir, d);
  k = vdot(n, n) / MAX(vdot(dir, dir) * vdot(d, d), 1e-20f);
  if (k < 0.02f) {
    const struct V p = view_point(v, x, y);
    return vlen(vsub(p, base));
  }
  {
    const struct V w = vsub(o, base);
    const float a = vdot(dir, dir), b = vdot(dir, d), c = vdot(d, d), e = vdot(dir, w), f = vdot(d, w);
    float t = (c * e - b * f) / (a * c - b * b) * root(a);
    if (snap_on && grid_size > 0) t = (float)whole(t / grid_size + 0.5f) * grid_size;
    return clampf(t, -1e6f, 1e6f);
  }
}
static struct V ax_x, ax_y, ax_z; /* of the window in which the first point was given */
static float third; /* the number that the third point stands for */
static struct Obj *outline_obj(int type, const struct V *p, int n, float deep) { /* polygon, prism, pyramid: the points are in its own plane */
  struct Obj *o = obj_new(type, 0);
  struct V c = v3(0, 0, 0);
  float size = 0;
  int i;
  if (!o || !obj_points(o, n, 1)) {
    obj_free(o);
    return 0;
  }
  for (i = 0; i < n; ++i) c = vadd(c, p[i]);
  c = vmul(c, 1 / (float)n);
  for (i = 0; i < n; ++i) size = MAX(size, vlen(vsub(p[i], c)));
  if (size < 1e-6f) size = 1;
  for (i = 0; i < n; ++i) {
    const struct V d = vmul(vsub(p[i], c), 1 / size);
    o->p[i] = v3(vdot(d, ax_x), vdot(d, ax_y), 0);
  }
  o->m = maxes(c, vmul(ax_x, size), vmul(ax_y, size), vmul(ax_z, fabs1(deep) < 1e-6f ? size : deep));
  return o;
}
static struct Obj *points_obj(int type, const struct V *p, int n) {
  struct Obj *o = obj_new(type, 0);
  int i;
  if (!o || !obj_points(o, n, 1)) {
    obj_free(o);
    return 0;
  }
  for (i = 0; i < n; ++i) o->p[i] = p[i], o->w[i] = n > 1 ? (float)i / (float)(n - 1) : 0;
  return o;
}
static struct Obj *make(int t, const struct V *p, int n) { /* from the points so far; also for the picture while the mouse moves */
  struct Obj *o = 0;
  const struct V d = n > 1 ? vsub(p[1], p[0]) : v3(1, 0, 0);
  const float dx = vdot(d, ax_x) * 0.5f, dy = vdot(d, ax_y) * 0.5f, r = MAX(vlen(d), 1e-4f), deep = fabs1(third) < 1e-5f ? r : third;
  const struct V mid = vadd(p[0], vadd(vmul(ax_x, dx), vmul(ax_y, dy)));
  const float hx = MAX(fabs1(dx), 1e-4f), hy = MAX(fabs1(dy), 1e-4f);
  int i;
  switch (t) {
    case TL_RECT:
      if ((o = obj_new(T_RECT, 0)) != 0) o->m = maxes(mid, vmul(ax_x, hx), vmul(ax_y, hy), ax_z);
      break;
    case TL_DISC:
      if ((o = obj_new(T_DISC, 0)) != 0) o->m = maxes(p[0], vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, r));
      break;
    case TL_BALL:
      if ((o = obj_new(T_BALL, 0)) != 0) o->m = maxes(p[0], vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, r));
      break;
    case TL_BOX: {
      const float h = n > 2 ? deep * 0.5f : MIN(hx, hy);
      if ((o = obj_new(T_BOX, 0)) != 0) o->m = maxes(vmad(mid, ax_z, n > 2 || n < 3 ? h : 0), vmul(ax_x, hx), vmul(ax_y, hy), vmul(ax_z, fabs1(h)));
      break;
    }
    case TL_TUBE:
    case TL_CONE:
    case TL_HYPER: {
      const float h = n > 2 ? deep : r;
      if (!(o = obj_new(t == TL_TUBE ? T_TUBE : t == TL_CONE ? T_CONE : T_HYPER, 0))) break;
      if (t == TL_HYPER) o->par[0] = 0.4f, o->m = maxes(vmad(p[0], ax_z, h * 0.5f), vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, h * 0.5f));
      else o->m = maxes(p[0], vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, h));
      break;
    }
    case TL_POLY: return n > 1 ? outline_obj(T_POLY, p, n, 0) : 0;
    case TL_PRISM:
    case TL_PYRAMID: return n > 1 ? outline_obj(t == TL_PRISM ? T_PRISM : T_PYRAMID, p, n, third) : 0;
    case TL_MESH:
      o = build_mesh(vsub(vsub(mid, vmul(ax_x, hx)), vmul(ax_y, hy)), vmul(ax_x, hx * 2), vmul(ax_y, hy * 2), N.nu, N.nv);
      if (o) o->flags = (o->flags & ~(u32)F_SPLINE) | F_SMOOTH | (N.spline ? F_SPLINE : 0);
      break;
    case TL_TORUS: o = build_torus(p[0], ax_z, r, n > 2 ? MIN(fabs1(r - vlen(vsub(p[2], p[0]))), r) : r * 0.3f, MAX(N.nu, 6), MAX(N.around, 6)); break;
    case TL_CURVE:
    case TL_LINES:
      if (n < 2) break;
      o = points_obj(T_CURVE, p, n);
      if (o && t == TL_CURVE) o->flags |= F_SPLINE;
      break;
    case TL_HELIX: o = build_helix(p[0], p[1], n > 2 ? MAX(fabs1(third), 1e-4f) : r * 0.2f, N.turns, 8); break;
    case TL_AXIS: o = points_obj(T_AXIS, p, MIN(n, 2)); break;
    case TL_BONES:
      if (n < 2) break;
      o = points_obj(T_BONES, p, n);
      if (o) bones_limits(o);
      break;
    case TL_LAMP:
    case TL_SPOT:
    case TL_SUN:
    case TL_CAMERA:
      if (!(o = points_obj(t == TL_CAMERA ? T_CAMERA : T_LIGHT, p, 2))) break;
      if (t == TL_LAMP) o->p[1] = vadd(p[0], vmul(ax_y, grid_size * 0.5f));
      if (t != TL_CAMERA) o->kind = t == TL_LAMP ? L_POINT : t == TL_SUN ? L_FAR : L_SPOT, o->par[0] = 100, o->par[1] = 40;
      else o->par[0] = 2, o->par[2] = 2;
      o->rgb = 0xFFFFFF;
      return o;
    case TL_MAP:
      if (!(o = obj_new(T_MAP, mats[mat_now].name))) break;
      o->kind = (u8)map_kind, o->mat = mat_now;
      if (map_kind == MAP_FLAT) o->m = maxes(mid, vmul(ax_x, hx), vmul(ax_y, hy), vmul(ax_z, MAX(hx, hy)));
      else o->m = maxes(p[0], vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, map_kind == MAP_TUBE ? (n > 2 ? deep : r) : r));
      return o;
    case TL_OFFSET:
      if ((o = obj_new(T_OFFSET, 0)) != 0) o->m = mmove(p[0]);
      break;
    case TL_LAND: {
      struct Land l = land;
      o = build_land(vsub(vsub(mid, vmul(ax_x, hx)), vmul(ax_y, hy)), vmul(ax_x, hx * 2), vmul(ax_y, hy * 2), &l);
      break;
    }
    case TL_TREE: {
      const struct Obj *leaf = obj_picked(0);
      o = build_tree(p[0], p[1], r * 0.05f, &tree, leaf);
      return o;
    }
    default: break;
  }
  if (o)
    for (i = 0; i < 1; ++i) o->rgb = o->nrgb = new_rgb;
  return o;
}

/* ---- changing what is selected ---- */

static int any_picked(void) {
  if (obj_picked(0)) return 1;
  say("Select something first.");
  return 0;
}
static struct V middle_of(void) { /* around which it is turned */
  struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR), sum = v3(0, 0, 0);
  struct Obj *o;
  int n = 0, i;
  if (pivot_mode == 1) return cur;
  if (pmode) {
    for (o = obj_picked(0); o; o = obj_picked(o))
      for (i = 0; i < o->nu * o->nv; ++i)
        if (o->mark[i]) sum = vadd(sum, point(&o->at, o->q[i])), ++n;
    if (n) return vmul(sum, 1 / (float)n);
  }
  for (o = obj_picked(0); o; o = obj_picked(o)) {
    const struct V p = point(&o->by, obj_cog(o));
    lo = v3(MIN(lo.x, p.x), MIN(lo.y, p.y), MIN(lo.z, p.z)), hi = v3(MAX(hi.x, p.x), MAX(hi.y, p.y), MAX(hi.z, p.z));
  }
  return lo.x > hi.x ? cur : vmix(lo, hi, 0.5f);
}
static struct Obj *copies(void) { /* the copies take the selection over, the originals stay */
  struct Obj *o, *n, *first = 0;
  for (o = obj_picked(0); o; o = n) {
    struct Obj *k;
    n = obj_picked(o);
    if (o == world || !(k = obj_copy(o))) continue;
    obj_after(o, k);
    o->sel = 0, k->sel = 2; /* not to be found by this loop again */
    while (n && n->sel == 2) n = obj_picked(n);
    if (!first) first = k;
  }
  for (o = world; o; o = obj_walk(o, world)) o->sel = o->sel != 0;
  return first;
}
static void apply(const struct M *m) {
  struct Obj *o;
  int i;
  undo_mark();
  if (pmode) {
    for (o = obj_picked(0); o; o = obj_picked(o)) {
      struct M back, k;
      if (!o->nu || !minv(&o->at, &back)) continue;
      k = mmul(m, &o->at), k = mmul(&back, &k);
      for (i = 0; i < o->nu * o->nv; ++i)
        if (o->mark[i]) o->p[i] = point(&k, o->p[i]);
    }
  } else {
    if (copy_mode) copies(), scene_eval(now3);
    for (o = obj_picked(0); o; o = obj_picked(o)) obj_move(o, m);
  }
  refresh_all();
}

/* k: foot, axis (unit), length, direction, amount */
static struct V bend_f(struct V p, const float *k) {
  const struct V a = v3(k[0], k[1], k[2]), u = v3(k[3], k[4], k[5]), s = v3(k[7], k[8], k[9]), d = vsub(p, a);
  const float t = vdot(d, u) / k[6], f = clampf(t, 0, 1), w = k[10] * f, x = vdot(d, s);
  const struct V rest = vsub(vsub(d, vmul(u, vdot(d, u))), vmul(s, x));
  float r, c, n;
  if (fabs1(k[10]) < 1e-4f) return p;
  r = k[6] / k[10], c = fcos(w), n = fsin(w); /* the axis becomes a part of a circle with this radius */
  {
    const float over_ = (t - f) * k[6];
    struct V q = vadd(a, rest);
    q = vmad(q, u, (r - x) * n + over_ * c);
    return vmad(q, s, r - (r - x) * c + over_ * n);
  }
}
static struct V twist_f(struct V p, const float *k) {
  const struct V a = v3(k[0], k[1], k[2]), u = v3(k[3], k[4], k[5]);
  const struct M m = mturn(a, u, clampf(vdot(vsub(p, a), u) / k[6], 0, 1) * k[10]);
  return point(&m, p);
}
static struct V pull_f(struct V p, const float *k) { /* k: from, by, radius */
  const float d = vlen(vsub(p, v3(k[0], k[1], k[2]))) / k[6], f = d < 1 ? (1 - d * d) * (1 - d * d) : 0;
  return v3(p.x + k[3] * f, p.y + k[4] * f, p.z + k[5] * f);
}
static float warp_k[11];
static struct V (*warp_f)(struct V p, const float *k);
static void warp_set(const struct V *p, int n, int x) {
  const struct V u = n > 1 ? vsub(p[1], p[0]) : v3(0, 1, 0);
  warp_k[0] = p[0].x, warp_k[1] = p[0].y, warp_k[2] = p[0].z;
  if (tool == TL_MAGNET) {
    warp_k[3] = u.x, warp_k[4] = u.y, warp_k[5] = u.z, warp_k[6] = MAX(N.radius, 1e-4f), warp_f = pull_f;
    return;
  }
  {
    const struct V e = unit(u), d = n > 2 ? vsub(p[2], p[1]) : v3(0, 0, 0);
    struct V s = vmad(d, e, -vdot(d, e));
    const float l = MAX(vlen(u), 1e-4f), q = vlen(s);
    s = q > 1e-5f ? unit(s) : aside(e);
    warp_k[3] = e.x, warp_k[4] = e.y, warp_k[5] = e.z, warp_k[6] = l, warp_k[7] = s.x, warp_k[8] = s.y, warp_k[9] = s.z;
    warp_k[10] = tool == TL_BEND ? MIN(2 * q / l, 6.0f) : (float)(x - down_x) * (PI / 150) / (float)sx;
    warp_f = tool == TL_BEND ? bend_f : twist_f;
  }
}
static void warp_line(struct V p, int pen) { over_line(warp_f(p, warp_k), pen); }

/* What the tool does to the selection, from the points that are there; 0: not yet. */
static int change_of(const struct V *p, int n, struct M *m) {
  const struct View *v = pt_view;
  struct V c;
  *m = same;
  if (n < 2) return 0;
  c = pivot_mode == 2 && tool != TL_MOVE ? p[0] : middle_of();
  switch (tool) {
    case TL_MOVE: *m = mmove(vsub(p[1], p[0])); return 1;
    case TL_TURN: {
      const struct V z = ax_z, a = vsub(p[0], c), b = vsub(p[1], c);
      float w;
      if (pivot_mode == 2) w = (float)(mouse_x - down_x) * (PI / 180) / (float)sx * 0.5f;
      else w = fatan2(vdot(b, ax_y), vdot(b, ax_x)) - fatan2(vdot(a, ax_y), vdot(a, ax_x));
      if (snap_on) w = (float)whole(w * (12 / PI) + 0.5f) * (PI / 12);
      *m = mturn(c, z, w);
      return 1;
    }
    case TL_SIZE: {
      const float a = pivot_mode == 2 ? 1 : vlen(vsub(p[0], c)), b = pivot_mode == 2 ? fpow(2, (float)(mouse_x - down_x) * 0.01f / (float)sx) : vlen(vsub(p[1], c)), k = clampf(a > 1e-5f ? b / a : 1, 1e-3f, 1e3f);
      *m = mscale(c, v3(k, k, k));
      return 1;
    }
    case TL_STRETCH:
    case TL_SKEW: {
      const float kx = (float)(mouse_x - down_x) * 0.01f / (float)sx, ky = (float)(down_y - mouse_y) * 0.01f / (float)sy;
      const struct M in = maxes(c, ax_x, ax_y, ax_z);
      struct M s = same, back;
      if (tool == TL_STRETCH) s.a[0][0] = fpow(2, kx), s.a[1][1] = fpow(2, ky);
      else s.a[0][1] = ky ? 0 : 0, s.a[0][1] = kx, s.a[1][0] = 0;
      if (!minv(&in, &back)) return 0;
      *m = mmul(&s, &back), *m = mmul(&in, m);
      return 1;
    }
    case TL_MIRROR: {
      const struct V d = unit(vcross(vsub(p[1], p[0]), v->e.flat ? v->e.z : v3(0, 1, 0)));
      struct M in, back, s = same;
      const struct V a = aside(d);
      in = maxes(p[0], d, a, vcross(d, a));
      s.a[0][0] = -1;
      if (!minv(&in, &back)) return 0;
      *m = mmul(&s, &back), *m = mmul(&in, m);
      return 1;
    }
    default: return 0;
  }
}

/* ---- selecting ---- */

static float near_x, near_y, near_d, near_lx, near_ly;
static const struct View *near_v;
static int near_was;
static void near_line(struct V p, int down) {
  float x, y;
  const int ok = view_xy(near_v, p, &x, &y);
  if (down && ok && near_was) {
    const float dx = x - near_lx, dy = y - near_ly, l = dx * dx + dy * dy;
    const float t = l > 0 ? clampf(((near_x - near_lx) * dx + (near_y - near_ly) * dy) / l, 0, 1) : 0;
    const float ex = near_lx + dx * t - near_x, ey = near_ly + dy * t - near_y, d = ex * ex + ey * ey;
    near_d = MIN(near_d, d);
  } else if (ok && !down) near_d = MIN(near_d, (x - near_x) * (x - near_x) + (y - near_y) * (y - near_y));
  near_lx = x, near_ly = y, near_was = ok;
}
static int can_pick(const struct Obj *o) {
  const struct Obj *p;
  if (o->type == T_LEVEL || o->type == T_METHOD || o->type == T_KEY || !obj_inside(o, here) || o == here) return 0;
  for (p = o; p; p = p->up)
    if (p->flags & F_HIDE) return 0;
  return o->type != T_BONES || skeleton_shown(o);
}
static struct Obj *below_here(struct Obj *o) { /* of a group: all of it */
  while (o && o->up != here) o = o->up;
  return o;
}
static struct Obj *pick_at(const struct View *v, int x, int y) {
  struct Obj *o, *best = 0;
  float least = (float)(36 * sx * sx);
  near_v = v, near_x = (float)x, near_y = (float)y;
  for (o = world->sub; o; o = obj_walk(o, world)) {
    if (!can_pick(o)) continue;
    near_d = FAR, near_was = 0;
    obj_wires(o, near_line, 0);
    if (near_d < least - 1) least = near_d, best = o;
  }
  if (!best && !trace_begin(world)) { /* in the middle of a surface */
    struct V p, d;
    view_ray(v, x, y, &p, &d);
    best = trace_pick(p, d, 0, 0);
    trace_end();
    if (best && !can_pick(best)) best = 0;
  }
  return below_here(best);
}
static void pick_box(const struct View *v, int x0, int y0, int x1, int y1, int add) {
  struct Obj *o;
  int i;
  float x, y;
  if (x0 > x1) i = x0, x0 = x1, x1 = i;
  if (y0 > y1) i = y0, y0 = y1, y1 = i;
  if (pmode) {
    for (o = obj_picked(0); o; o = obj_picked(o))
      for (i = 0; i < o->nu * o->nv; ++i) {
        const int in = view_xy(v, point(&o->at, o->q[i]), &x, &y) && x >= (float)x0 && x <= (float)x1 + 1 && y >= (float)y0 && y <= (float)y1 + 1;
        o->mark[i] = (u8)(add ? o->mark[i] | in : in);
      }
    return;
  }
  if (!add) obj_unpick();
  for (o = here->sub; o; o = o->next) { /* what is in the box as a whole */
    struct V a, b;
    int in = 1;
    if (o->type == T_METHOD || o->type == T_KEY || o->flags & F_HIDE || !obj_bounds(o, &a, &b)) continue;
    for (i = 0; i < 8 && in; ++i) in = view_xy(v, v3(i & 1 ? b.x : a.x, i & 2 ? b.y : a.y, i & 4 ? b.z : a.z), &x, &y) && x >= (float)x0 && x <= (float)x1 && y >= (float)y0 && y <= (float)y1;
    if (in) o->sel = 1;
  }
}
static int point_near(const struct View *v, int mx, int my, struct Obj **of) { /* of the selected objects */
  struct Obj *o;
  int i, best = -1;
  float least = (float)(64 * sx * sx), x, y;
  for (o = obj_picked(0); o; o = obj_picked(o)) {
    struct Obj *k;
    for (k = o; k; k = obj_walk(k, o)) {
      if (!k->nu || (k != o && k->type != T_BONES) || (k->type == T_BONES && !skeleton_shown(k))) continue;
      for (i = 0; i < k->nu * k->nv; ++i) {
        float d;
        if (!view_xy(v, point(&k->at, k->q[i]), &x, &y)) continue;
        d = (x - (float)mx) * (x - (float)mx) + (y - (float)my) * (y - (float)my);
        if (d < least) least = d, best = i, *of = k;
      }
    }
  }
  return best;
}
static void click_select(const struct View *v, int add) {
  if (pmode) {
    struct Obj *o = 0, *k;
    const int i = point_near(v, mouse_x, mouse_y, &o);
    if (i < 0 && !add) {
      for (k = obj_picked(0); k; k = obj_picked(k)) { int j; for (j = 0; j < k->nu * k->nv; ++j) k->mark[j] = 0; }
      return;
    }
    if (i < 0) return;
    if (!add)
      for (k = obj_picked(0); k; k = obj_picked(k)) { int j; for (j = 0; j < k->nu * k->nv; ++j) k->mark[j] = 0; }
    o->mark[i] = (u8)(add ? !o->mark[i] : 1);
  } else {
    struct Obj *o = pick_at(v, mouse_x, mouse_y);
    const int was = o ? o->sel : 0;
    if (!add) obj_unpick();
    if (o) o->sel = (u8)(add ? !was : 1), list_to(o);
    if (o) {
      char b[80];
      str_add(str_add(str_add(str_add(b, o->name), " ("), type_names[o->type]), ")");
      say(b);
    } else hint();
  }
}

/* ---- the picture while points are given ---- */

static void preview(void) {
  struct V p[MAXPT];
  const struct View *v = &views[active];
  const struct ToolInfo *t = &tools[tool];
  int n = npt, i;
  if (!npt) return;
  for (i = 0; i < npt; ++i) p[i] = pt[i];
  over_begin(v);
  if (!(t->n < 0 && phase2) && n < MAXPT) p[n++] = view_point(v, mouse_x, mouse_y);
  if (tool == TL_SELECT) {
    over_box(down_x, down_y, CLAMP(mouse_x, v->r.x0, v->r.x1 - 1), CLAMP(mouse_y, v->r.y0, v->r.y1 - 1));
    return;
  }
  if (t->shape || tool >= TL_RECT) {
    struct Obj *o;
    third = 0;
    if (t->n == 3 && n == 3) third = tool == TL_HELIX ? vlen(vsub(p[2], p[1])) : along(v, p[0], ax_z, mouse_x, mouse_y);
    if (t->n < 0 && phase2) third = along(v, p[0], ax_z, mouse_x, mouse_y);
    if (tool == TL_LAND || tool == TL_TREE || (tool == TL_MAP && map_kind == MAP_ALL)) {
      over_line(p[0], 0), over_line(p[1], 1);
      return;
    }
    if (n < 2) return;
    o = make(tool, p, n);
    if (!o) return;
    o->at = o->now = o->m;
    for (i = 0; i < 8; ++i) o->npar[i] = o->par[i];
    over_wires(o, 0);
    obj_free(o);
    return;
  }
  if (tool == TL_BEND || tool == TL_TWIST || tool == TL_MAGNET) {
    struct Obj *o, *k;
    over_line(p[0], 0), over_line(p[1], 1);
    if (tool != TL_MAGNET && n < 3) return;
    warp_set(p, n, mouse_x);
    for (o = obj_picked(0); o; o = obj_picked(o))
      for (k = o; k; k = obj_walk(k, o))
        if (k->nu) obj_wires(k, warp_line, 0);
    return;
  }
  if (tool == TL_REACH) {
    over_line(p[0], 0), over_line(p[1], 1);
    return;
  }
  {
    struct M m;
    struct Obj *o;
    if (tool == TL_MIRROR) over_line(p[0], 0), over_line(p[1], 1);
    if (!change_of(p, n, &m)) return;
    if (pmode) { /* only the points */
      for (o = obj_picked(0); o; o = obj_picked(o))
        for (i = 0; i < o->nu * o->nv; ++i)
          if (o->mark[i]) {
            const struct V q = point(&m, point(&o->at, o->q[i]));
            const float s = v->e.flat ? v->e.k * 0.015f : 0.02f * v->k;
            over_line(vmad(q, v->e.x, -s), 0), over_line(vmad(q, v->e.x, s), 1), over_line(vmad(q, v->e.y, -s), 0), over_line(vmad(q, v->e.y, s), 1);
          }
      return;
    }
    for (o = obj_picked(0); o; o = obj_picked(o)) over_wires(o, &m);
  }
}

static void finish(void) { /* all points are there */
  const struct ToolInfo *t = &tools[tool];
  const int n = npt, kind = tool;
  struct Obj *o;
  int i;
  over_end();
  if (tool == TL_CURSOR) {
    npt = phase2 = 0;
    views_draw(), hint();
    return;
  }
  if (t->shape) {
    if (t->n < 0 && n < (t->shape == T_CURVE || t->shape == T_BONES ? 2 : 3)) {
      drop_points();
      say("That needs more points.");
      return;
    }
    if (kind == TL_TREE || kind == TL_LAND) sys_pointer(PTR_BUSY);
    undo_mark();
    put_in(make(kind, pt, n));
    sys_pointer(PTR_CROSS);
  } else if (tool == TL_BEND || tool == TL_TWIST || tool == TL_MAGNET) {
    warp_set(pt, n, mouse_x);
    undo_mark();
    if (copy_mode && !pmode) copies(), scene_eval(now3);
    for (o = obj_picked(0); o; o = obj_picked(o)) {
      if (!pmode) {
        obj_bend(o, warp_f, warp_k);
        continue;
      }
      {
        struct M back;
        if (!o->nu || !minv(&o->at, &back)) continue;
        for (i = 0; i < o->nu * o->nv; ++i)
          if (o->mark[i]) o->p[i] = point(&back, warp_f(point(&o->at, o->p[i]), warp_k));
      }
    }
  } else if (tool == TL_REACH) {
    struct Obj *b = 0, *me;
    const int mx = mouse_x, my = mouse_y;
    int joint;
    float x, y;
    if (view_xy(pt_view, pt[0], &x, &y)) mouse_x = (int)x, mouse_y = (int)y;
    joint = point_near(pt_view, mouse_x, mouse_y, &b);
    mouse_x = mx, mouse_y = my;
    if (joint < 0 || b->type != T_BONES) {
      drop_points();
      say("Select a skeleton, or what it moves, and click on a joint.");
      return;
    }
    undo_mark();
    for (me = b; me && me->type == T_BONES; me = me->up) {}
    if (me && me->type == T_METHOD) { /* a new position for this moment */
      struct Obj *pose, *rest = b, *root_ = b;
      while (root_->up->type == T_BONES) root_ = root_->up;
      pose = pose_at(me, now3, 1);
      for (rest = root_; rest && pose && rest != b; rest = obj_walk(rest, root_), pose = obj_walk(pose, me)) {}
      if (pose && rest) pose->at = b->at, reach(pose, joint, pt[1]);
    } else reach(b, joint, pt[1]);
  } else {
    struct M m;
    if (change_of(pt, n, &m)) {
      npt = phase2 = 0;
      apply(&m);
      hint();
      return;
    }
  }
  npt = phase2 = 0;
  refresh_all();
  hint();
}

static void give_point(const struct View *v, int x, int y) {
  const struct ToolInfo *t = &tools[tool];
  const struct V p = view_point(v, x, y);
  if (!npt) {
    pt_view = (struct View *)v;
    if (tool < TL_CURSOR && !any_picked()) return;
    ax_x = view_axis(v, 0, t->shape || tool == TL_TURN || tool == TL_SIZE), ax_y = view_axis(v, 1, t->shape || tool == TL_TURN || tool == TL_SIZE), ax_z = view_axis(v, 2, t->shape || tool == TL_TURN || tool == TL_SIZE);
    if (v->e.flat == 0 && t->shape == 0 && tool != TL_TURN && tool != TL_SIZE && tool != TL_CURSOR) ax_x = v->e.x, ax_y = v->e.y, ax_z = vmul(v->e.z, -1);
    third = 0;
  }
  if (t->n < 0 && phase2) {
    third = along(v, pt[0], ax_z, x, y);
    finish();
    return;
  }
  if (npt == MAXPT) return;
  if (t->n == 3 && npt == 2) third = tool == TL_HELIX ? vlen(vsub(p, pt[1])) : along(v, pt[0], ax_z, x, y);
  pt[npt++] = p;
  if (t->shape || tool == TL_CURSOR) cur = npt < 3 || t->n < 0 ? p : cur;
  {
    int need = t->n;
    if (tool == TL_MAP && map_kind != MAP_TUBE) need = map_kind == MAP_ALL ? 1 : 2;
    if (need > 0 && npt >= need) {
      if (tool == TL_MAP && map_kind == MAP_ALL) pt[1] = vadd(pt[0], ax_x), npt = 2;
      if (tool == TL_LAMP) pt[1] = vadd(pt[0], ax_y);
      finish();
      return;
    }
  }
  hint();
  preview();
}
static void end_outline(void) { /* the right button, or Return */
  const struct ToolInfo *t = &tools[tool];
  if (t->n >= 0 || !npt || phase2) {
    drop_points();
    return;
  }
  while (npt > 1 && vlen(vsub(pt[npt - 1], pt[npt - 2])) < 1e-6f) --npt;
  if (t->n == -1) finish();
  else if (npt < 3) drop_points(), say("That needs more points.");
  else phase2 = 1, hint(), preview();
}

/* ---- commands ---- */

enum {
  C_NEW = 1, C_OPEN, C_INSERT, C_SAVE, C_SAVE_AS, C_EXPORT, C_EXPORT_LAST = C_EXPORT + NFORMS3, C_ABOUT, C_QUIT, C_REXX, C_REXX_AGAIN, C_RPL, C_RPL_AGAIN, C_CONSOLE, C_RPL_ITEM, C_RPL_LAST = C_RPL_ITEM + RPL_ITEMS,
  C_UNDO, C_REDO, C_COPY, C_PASTE, C_DUP, C_DELETE, C_ALL, C_NONE, C_INVERT, C_GROUP, C_UNGROUP, C_AND, C_SUB, C_INFO, C_PLACE, C_POINTS, C_IN, C_OUT, C_INTO,
  C_LATHE, C_SWEEP, C_SKIN, C_EXTRUDE, C_LAND, C_TREE, C_NUMBERS, C_NEW_RGB, C_FRAME,
  C_FINER, C_CURVES, C_TRIS, C_THROUGH, C_ROUND, C_CLOSE, C_COPYMODE, C_PIV0, C_PIV1, C_PIV2, C_TO_CURSOR, C_CURSOR, C_REVERSE, C_COLOUR, C_SPLIT,
  C_TIME, C_SOUND, C_PLAY, C_AUTO, C_KEY, C_KEY_DEL, C_KEYS, C_ME, C_ME_LAST = C_ME + NMETHODS,
  C_MATS, C_LIBRARY, C_MATS_LOAD, C_MATS_SAVE, C_TEXTURE, C_MATS_CLEAN, C_MAPALL, C_MAPFLAT, C_MAPTUBE, C_MAPBALL, C_MAPDISC, C_MAT_COLOUR,
  C_FOUR, C_FIT, C_FITSEL, C_IN2, C_OUT2, C_GRID, C_GRIDSET, C_SNAP, C_SOLID, C_TOOLS, C_LIST, C_TIMEBAR, C_BAR_BOTH, C_BAR_ICONS, C_BAR_TEXT, C_DESIGN, C_VIEW, C_VIEW_LAST = C_VIEW + NVIEWS, C_CAM_HERE,
  C_RENDER, C_EFFECTS, C_BACK, C_PIC, C_PIC_LAST = C_PIC + PIC_DISPLAY + 1,
  C_TOOL, C_TOOL_LAST = C_TOOL + NTOOLS
};
static int solid_now, view_now; /* for the ticks in the menu */
#define TOOLI(n, t) {n, 0, C_TOOL + t, &tool, t, 0}
static struct Item m_export[NFORMS3 + 1]; /* from forms3 */
static struct Item m_script[6 + RPL_ITEMS] = {{"ARexx script...", "X", C_REXX, 0, 0, 0}, {"The same again", "E", C_REXX_AGAIN, 0, 0, 0}, {"RPL script...", "L", C_RPL, 0, 0, 0}, {"The same again", "l", C_RPL_AGAIN, 0, 0, 0}, {"RPL console...", "y", C_CONSOLE, 0, 0, 0}}; /* and those of ADDMENU */
static const struct Item m_project[] = {{"New", 0, C_NEW, 0, 0, 0}, {"Open...", "o", C_OPEN, 0, 0, 0}, {"Insert or import...", "i", C_INSERT, 0, 0, 0}, {"Save", "s", C_SAVE, 0, 0, 0}, {"Save as...", "S", C_SAVE_AS, 0, 0, 0},
                                        {"Export", 0, 0, 0, 0, m_export}, {"Scripts", 0, 0, 0, 0, m_script}, {"Design display...", "F8", C_DESIGN, 0, 0, 0}, {"About...", 0, C_ABOUT, 0, 0, 0}, {"Quit", "Q", C_QUIT, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_group[] = {{"Group", "g", C_GROUP, 0, 0, 0}, {"Ungroup", "G", C_UNGROUP, 0, 0, 0}, {"What all share", 0, C_AND, 0, 0, 0}, {"First minus the rest", 0, C_SUB, 0, 0, 0}, {"Go into the group", "Tab", C_IN, 0, 0, 0}, {"Out of it", "<-", C_OUT, 0, 0, 0}, {"Put into current level", 0, C_INTO, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_edit[] = {{"Undo", "u", C_UNDO, 0, 0, 0}, {"Redo", "U", C_REDO, 0, 0, 0}, {"Copy", "c", C_COPY, 0, 0, 0}, {"Paste", "v", C_PASTE, 0, 0, 0}, {"Duplicate", "d", C_DUP, 0, 0, 0}, {"Delete", "Del", C_DELETE, 0, 0, 0},
                                     {"Select all", "a", C_ALL, 0, 0, 0}, {"Select nothing", "n", C_NONE, 0, 0, 0}, {"Select the others", 0, C_INVERT, 0, 0, 0}, {"Groups and solids", 0, 0, 0, 0, m_group}, {"Object...", "Ret", C_INFO, 0, 0, 0},
                                     {"By numbers...", "N", C_PLACE, 0, 0, 0}, {"Points, not objects", "p", C_POINTS, &pmode, 1, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_solids[] = {TOOLI("Rectangle", TL_RECT), TOOLI("Disc", TL_DISC), TOOLI("Polygon", TL_POLY), TOOLI("Box", TL_BOX), TOOLI("Prism", TL_PRISM), TOOLI("Pyramid", TL_PYRAMID), TOOLI("Ball", TL_BALL), TOOLI("Tube", TL_TUBE), TOOLI("Cone", TL_CONE), TOOLI("Hyperboloid", TL_HYPER), {0, 0, 0, 0, 0, 0}};
static const struct Item m_free[] = {TOOLI("Curve", TL_CURVE), TOOLI("Lines", TL_LINES), TOOLI("Helix", TL_HELIX), TOOLI("Mesh", TL_MESH), TOOLI("Torus", TL_TORUS), {"Lathe: curve around axis", 0, C_LATHE, 0, 0, 0}, {"Sweep: curve along curve", 0, C_SWEEP, 0, 0, 0}, {"Skin through curves", 0, C_SKIN, 0, 0, 0}, {"Extrude a curve", 0, C_EXTRUDE, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_others[] = {TOOLI("Axis", TL_AXIS), TOOLI("Skeleton", TL_BONES), TOOLI("Offset", TL_OFFSET), {"Frame at the cursor", 0, C_FRAME, 0, 0, 0}, TOOLI("Lamp", TL_LAMP), TOOLI("Spot light", TL_SPOT), TOOLI("Sun", TL_SUN), TOOLI("Camera", TL_CAMERA), {0, 0, 0, 0, 0, 0}};
static const struct Item m_create[] = {{"Solids", 0, 0, 0, 0, m_solids}, {"Curves and freeforms", 0, 0, 0, 0, m_free}, {"Lights, camera, helpers", 0, 0, 0, 0, m_others}, {"Landscape...", 0, C_LAND, 0, 0, 0}, {"Tree...", 0, C_TREE, 0, 0, 0}, {"Colour for new ones...", 0, C_NEW_RGB, 0, 0, 0}, {"Numbers for tools...", "#", C_NUMBERS, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_edits[] = {TOOLI("Select", TL_SELECT), TOOLI("Move", TL_MOVE), TOOLI("Turn", TL_TURN), TOOLI("Size", TL_SIZE), TOOLI("Stretch", TL_STRETCH), TOOLI("Skew", TL_SKEW), TOOLI("Mirror", TL_MIRROR), TOOLI("Bend", TL_BEND), TOOLI("Twist", TL_TWIST), TOOLI("Magnet", TL_MAGNET), TOOLI("Reach", TL_REACH), {0, 0, 0, 0, 0, 0}};
static const struct Item m_shape[] = {{"Finer mesh", 0, C_FINER, 0, 0, 0}, {"Curves of a mesh", 0, C_CURVES, 0, 0, 0}, {"To triangles", 0, C_TRIS, 0, 0, 0}, {"Curve through its points", 0, C_THROUGH, 0, 0, 0}, {"Round the corners", 0, C_ROUND, 0, 0, 0}, {"Close or open", 0, C_CLOSE, 0, 0, 0}, {"Turn around the order", 0, C_REVERSE, 0, 0, 0}, {"More points", 0, C_SPLIT, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_change[] = {{"Tools", 0, 0, 0, 0, m_edits}, {"Shape", 0, 0, 0, 0, m_shape}, {"Colour...", "C", C_COLOUR, 0, 0, 0}, {"Tools change copies", "K", C_COPYMODE, &copy_mode, 1, 0}, {"Around its middle", 0, C_PIV0, &pivot_mode, 0, 0}, {"Around the cursor", 0, C_PIV1, &pivot_mode, 1, 0}, {"Around the first click", 0, C_PIV2, &pivot_mode, 2, 0},
                                       TOOLI("Set the cursor", TL_CURSOR), {"Cursor by numbers...", 0, C_CURSOR, 0, 0, 0}, {"Move to the cursor", 0, C_TO_CURSOR, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_methods[] = {{"Keyframes", 0, C_ME + ME_KEYS, 0, 0, 0}, {"Path: along a curve", 0, C_ME + ME_PATH, 0, 0, 0}, {"Rotation: about an axis", 0, C_ME + ME_TURN, 0, 0, 0}, {"Morph: into others", 0, C_ME + ME_MORPH, 0, 0, 0}, {"Skeleton", 0, C_ME + ME_BONES, 0, 0, 0},
                                        {"Shrink onto another", 0, C_ME + ME_SHRINK, 0, 0, 0}, {"Stand on a surface", 0, C_ME + ME_GROUND, 0, 0, 0}, {"Time of its own", 0, C_ME + ME_TIME, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_motion[] = {{"Play", ">", C_PLAY, 0, 0, 0}, {"Animate the selection", 0, 0, 0, 0, m_methods}, {"Key for this frame", "k", C_KEY, 0, 0, 0}, {"Delete this key", 0, C_KEY_DEL, 0, 0, 0}, {"Keys...", 0, C_KEYS, 0, 0, 0}, {"Changes make keys", 0, C_AUTO, &auto_key, 1, 0}, {"Frames and speed...", "t", C_TIME, 0, 0, 0}, {"Sound...", 0, C_SOUND, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_material[] = {{"Library...", "M", C_LIBRARY, 0, 0, 0}, {"Those of the scene...", "m", C_MATS, 0, 0, 0}, {"Lay on all over", 0, C_MAPALL, 0, 0, 0}, {"Lay on flat", 0, C_MAPFLAT, 0, 0, 0}, {"Around a tube", 0, C_MAPTUBE, 0, 0, 0}, {"Around a ball", 0, C_MAPBALL, 0, 0, 0}, {"As a disc", 0, C_MAPDISC, 0, 0, 0}, {"Colour of the objects...", "C", C_COLOUR, 0, 0, 0},
                                         {"Add those of a file...", 0, C_MATS_LOAD, 0, 0, 0}, {"Save as own library...", 0, C_MATS_SAVE, 0, 0, 0}, {"Texture as picture...", 0, C_TEXTURE, 0, 0, 0}, {"Forget unused ones", 0, C_MATS_CLEAN, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_look[] = {{"Top", "1", C_VIEW + VW_TOP, &view_now, VW_TOP, 0}, {"Front", "2", C_VIEW + VW_FRONT, &view_now, VW_FRONT, 0}, {"Right", "3", C_VIEW + VW_RIGHT, &view_now, VW_RIGHT, 0}, {"Free", "4", C_VIEW + VW_FREE, &view_now, VW_FREE, 0}, {"Camera", "5", C_VIEW + VW_CAMERA, &view_now, VW_CAMERA, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_bar[] = {{"Icons and text", 0, C_BAR_BOTH, &bar_style, BAR_BOTH, 0}, {"Icons only", 0, C_BAR_ICONS, &bar_style, BAR_ICONS, 0}, {"Text only", 0, C_BAR_TEXT, &bar_style, BAR_TEXT, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_view[] = {{"Look from", 0, 0, 0, 0, m_look}, {"Four windows", "j", C_FOUR, &four, 1, 0}, {"Solid", "b", C_SOLID, &solid_now, 1, 0}, {"Render in the window", "r", C_PIC + PIC_VIEW, 0, 0, 0}, {"Show everything", "f", C_FIT, 0, 0, 0}, {"Show the selection", "F", C_FITSEL, 0, 0, 0}, {"Nearer", "+", C_IN2, 0, 0, 0}, {"Farther", "-", C_OUT2, 0, 0, 0},
                                     {"Camera to this view", 0, C_CAM_HERE, 0, 0, 0}, {"Grid", 0, C_GRID, &grid_on, 1, 0}, {"Points stick to it", "x", C_SNAP, &snap_on, 1, 0}, {"Grid...", 0, C_GRIDSET, 0, 0, 0}, {"Tools", "F9", C_TOOLS, &tools_on, 1, 0}, {"Tools with", 0, 0, 0, 0, m_bar}, {"Objects", "F10", C_LIST, &list_on, 1, 0}, {"Time line", 0, C_TIMEBAR, &time_on, 1, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_save[] = {{"IFF...", 0, C_PIC + PIC_SAVE_IFF, 0, 0, 0}, {"PNG...", 0, C_PIC + PIC_SAVE_PNG, 0, 0, 0}, {"JPEG...", 0, C_PIC + PIC_SAVE_JPEG, 0, 0, 0}, {"PDF...", 0, C_PIC + PIC_SAVE_PDF, 0, 0, 0}, {"Brush for NyxPaint...", 0, C_PIC + PIC_BRUSH, 0, 0, 0}, {"Brush to the clipboard", 0, C_PIC + PIC_COPY, 0, 0, 0}, {"Animation...", 0, C_PIC + PIC_SAVE_ANIM, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item m_picture[] = {{"Render", "R", C_PIC + PIC_RENDER, 0, 0, 0}, {"Render in the window", "r", C_PIC + PIC_VIEW, 0, 0, 0}, {"Render the animation...", "A", C_PIC + PIC_ANIM, 0, 0, 0}, {"To numbered pictures...", 0, C_PIC + PIC_NUMBERED, 0, 0, 0}, {"Show the picture", "w", C_PIC + PIC_SHOW, 0, 0, 0}, {"Play the animation", "P", C_PIC + PIC_PLAY, 0, 0, 0}, {"Save", 0, 0, 0, 0, m_save},
                                        {"Quality and size...", "F2", C_RENDER, 0, 0, 0}, {"Effects...", "F3", C_EFFECTS, 0, 0, 0}, {"Background...", "F4", C_BACK, 0, 0, 0}, {"Output display...", "F7", C_PIC + PIC_DISPLAY, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
static const struct Item *const menus[8] = {m_project, m_edit, m_create, m_change, m_motion, m_material, m_view, m_picture};

static int unsaved_at; /* scene_changed when it was saved */
static struct Obj *clip3; /* what has been copied */

static void defaults3(void) {
  static const struct Render none;
  R = none;
  R.mode = RM_NORMAL, R.aa = 2, R.limit = 24, R.depth = 6, R.ambient = 20, R.back = BG_FADE, R.sky = 0x6090D0, R.ground = 0xB0A898, R.gamma = 10, R.step = R.super = 1, R.glow = 1, R.flare = 1, R.fog_rgb = 0xC0C8D0, R.fog_from = 10, R.fog_to = 100;
}
static void views_default(void) {
  int i;
  static const u8 kinds[4] = {VW_TOP, VW_FREE, VW_FRONT, VW_RIGHT};
  for (i = 0; i < 4; ++i) views[i].kind = kinds[i], views[i].mode = VM_WIRE, views[i].c = v3(0, 0, 0), views[i].k = i == 1 ? 9 : 8, views[i].turn_ = -30, views[i].tilt = 25;
}
static int may_lose(void) { return scene_changed == unsaved_at || ui_ask("The scene has been changed.\nForget the changes?", "Forget", "Cancel"); }

static struct Obj *picked_one(int type, struct Obj *except) { /* the first selected one of this type; also inside of groups */
  struct Obj *o;
  for (o = world->sub; o; o = obj_walk(o, world))
    if (o->type == type && o->sel && o != except) return o;
  return 0;
}
static void group(int op) { /* what is selected into a level of its own, where the first one is */
  struct Obj *o = obj_picked(0), *l, *n, *before;
  if (!any_picked()) return;
  undo_mark();
  l = obj_new(T_LEVEL, op == OP_AND ? "shared" : op == OP_SUB ? "cut" : "group");
  if (!l) return;
  l->op = (u8)op;
  for (before = o->up->sub; before != o && before->next != o; before = before->next) {}
  if (before == o) l->up = o->up, l->next = o, o->up->sub = l;
  else obj_after(before, l);
  for (; o; o = n) {
    n = obj_picked(o);
    if (o == here || obj_inside(here, o)) here = l->up; /* the current level has gone along */
    obj_out(o), obj_add(l, o), o->sel = 0;
  }
  l->sel = 1;
  list_to(l);
  refresh_all();
}
static void ungroup(void) {
  struct Obj *o, *n;
  undo_mark();
  for (o = obj_picked(0); o; o = n) {
    struct Obj *c, *k, *after = o;
    n = obj_picked(o);
    if (o->type != T_LEVEL) continue;
    if (obj_inside(here, o)) here = o->up;
    for (c = o->sub; c; c = k) {
      k = c->next;
      if (c->type == T_METHOD) continue; /* it goes with the level */
      obj_out(c), obj_after(after, c), after = c, c->sel = 2;
    }
    obj_out(o), obj_free(o);
  }
  for (o = world; o; o = obj_walk(o, world)) o->sel = o->sel != 0;
  refresh_all();
}
static void delete_picked(void) {
  struct Obj *o, *n;
  if (!any_picked()) return;
  undo_mark();
  if (pmode) { /* points, where that makes sense */
    for (o = obj_picked(0); o; o = obj_picked(o)) {
      const int least = o->type == T_CURVE || o->type == T_BONES ? 2 : 3, per = o->type == T_BONES ? BONE_W : 1;
      int i, j, k = 0, left = 0;
      if (o->type != T_CURVE && o->type != T_POLY && o->type != T_PRISM && o->type != T_PYRAMID && o->type != T_BONES) continue;
      for (i = 0; i < o->nu; ++i) left += !o->mark[i];
      if (left < least) continue;
      for (i = 0; i < o->nu; ++i)
        if (!o->mark[i]) {
          o->p[k] = o->p[i], o->mark[k] = 0;
          for (j = 0; j < per; ++j) o->w[k * per + j] = o->w[i * per + j];
          ++k;
        }
      o->nu = k;
    }
  } else
    for (o = obj_picked(0); o; o = n) {
      n = obj_picked(o);
      if (o == world) continue;
      if (obj_inside(here, o)) here = o->up;
      obj_out(o), obj_free(o);
    }
  refresh_all();
}
static void paste(int from_picks) {
  struct Obj *o, *last = 0;
  if (from_picks) {
    if (!any_picked()) return;
    undo_mark();
    copies();
  } else {
    if (!clip3) return;
    undo_mark();
    obj_unpick();
    for (o = clip3->sub; o; o = o->next) {
      struct Obj *k = obj_copy(o);
      if (!k) break;
      obj_add(here, k), k->sel = 1, last = k;
    }
    if (last) list_to(last);
  }
  refresh_all();
}

static void freeform(int cmd) {
  struct Obj *c[64], *o, *r = 0, *axis = picked_one(T_AXIS, 0);
  int n = 0;
  for (o = world->sub; o; o = obj_walk(o, world))
    if (o->sel && (o->type == T_CURVE || o->type == T_POLY) && n < 64) c[n++] = o;
  if (cmd == C_LATHE) {
    struct V *p;
    int i;
    if (!n) {
      say("Select a curve, and an axis if it is not to turn about the upright one.");
      return;
    }
    p = mem_get((u32)c[0]->nu * sizeof(*p));
    if (!p) return;
    for (i = 0; i < c[0]->nu; ++i) p[i] = point(&c[0]->at, c[0]->q[i]);
    if (axis) r = build_lathe(p, c[0]->nu, point(&axis->at, axis->q[0]), point(&axis->at, axis->q[1]), N.around, (float)N.lathe * (PI / 180), (c[0]->flags & F_SPLINE) != 0);
    else r = build_lathe(p, c[0]->nu, cur, vadd(cur, v3(0, 1, 0)), N.around, (float)N.lathe * (PI / 180), (c[0]->flags & F_SPLINE) != 0);
    mem_put(p);
  } else if (cmd == C_SWEEP) {
    if (n < 2) {
      say("Select two curves: first the shape, then the path, in the order of the list.");
      return;
    }
    r = build_sweep(c[0], c[1]);
  } else if (cmd == C_SKIN) {
    if (n < 2) {
      say("Select two or more curves with the same number of points.");
      return;
    }
    r = build_skin(c, n);
  } else { /* along the axis, or as deep as the grid is wide */
    struct Obj *k;
    struct V d = v3(0, 0, grid_size * 2);
    if (!n) {
      say("Select a curve, and an axis for the direction.");
      return;
    }
    if (axis) d = vsub(point(&axis->at, axis->q[1]), point(&axis->at, axis->q[0]));
    k = obj_copy(c[0]);
    if (k) {
      const struct M m = mmove(d);
      k->at = mmul(&m, &c[0]->at);
      if (!k->q_own) k->q = k->p;
      c[1] = k;
      r = build_skin(c, 2);
      if (r && !(c[0]->flags & F_SPLINE)) r->flags &= ~(u32)F_SPLINE;
      obj_free(k);
    }
  }
  if (!r) {
    say("That does not work with these curves.");
    return;
  }
  r->rgb = new_rgb, r->flags |= F_SMOOTH;
  undo_mark();
  put_in(r);
  refresh_all();
}
static void reshape(int cmd) {
  struct Obj *o, *n;
  int done = 0;
  if (!any_picked()) return;
  undo_mark();
  for (o = obj_picked(0); o; o = n) {
    n = obj_picked(o);
    if (cmd == C_FINER && o->type == T_MESH) done |= mesh_finer(o);
    else if (cmd == C_CURVES && o->type == T_MESH) {
      struct Obj *l = obj_new(T_LEVEL, "curves");
      if (l && mesh_curves(o, l)) obj_after(o, l), o->sel = 0, l->sel = 1, done = 1;
      else obj_free(l);
    } else if (cmd == C_TRIS && IS_SOLID(o->type) && o->type != T_TRIS) {
      struct Obj *t = to_tris(o);
      if (t) obj_rename(t, o->name), t->flags |= F_SMOOTH, obj_after(o, t), obj_out(o), obj_free(o), t->sel = 1, done = 1;
    } else if (cmd == C_THROUGH && o->type == T_CURVE) done |= curve_through(o);
    else if (cmd == C_ROUND && o->nu && o->type != T_MESH) done |= points_round(o, N.corner, N.round_);
    else if (cmd == C_CLOSE && (o->type == T_CURVE || o->type == T_MESH)) o->flags ^= F_CLOSED, done = 1;
    else if (cmd == C_REVERSE && o->type == T_CURVE) {
      int i;
      for (i = 0; i < o->nu / 2; ++i) {
        const struct V p = o->p[i];
        o->p[i] = o->p[o->nu - 1 - i], o->p[o->nu - 1 - i] = p;
      }
      done = 1;
    } else if (cmd == C_SPLIT && (o->type == T_CURVE || o->type == T_POLY || o->type == T_PRISM || o->type == T_PYRAMID) && o->nu > 1 && o->nu < 2000) { /* one more between each two */
      const int closed = o->type != T_CURVE || o->flags & F_CLOSED, m = o->nu, k = closed ? m * 2 : m * 2 - 1;
      struct Obj *t = obj_new(o->type, 0);
      int i;
      if (t && obj_points(t, k, 1)) {
        for (i = 0; i < k; ++i) t->p[i] = i & 1 ? vmix(o->p[i / 2], o->p[(i / 2 + 1) % m], 0.5f) : o->p[i / 2], t->w[i] = (float)i / (float)(k - 1);
        if (obj_points(o, k, 1)) {
          for (i = 0; i < k; ++i) o->p[i] = t->p[i], o->w[i] = t->w[i];
          done = 1;
        }
      }
      obj_free(t);
    }
  }
  refresh_all();
  if (!done) say("There is nothing selected for which that works.");
}

static void lay_on(int kind) { /* the material on what is selected: into its level, or a new one around it */
  struct Obj *o = obj_picked(0), *k;
  if (!o) {
    say("Select what it is to be laid on.");
    return;
  }
  if (kind != MAP_ALL) { /* where it lies is shown with the mouse: in the level of the thing */
    map_kind = kind;
    if (o->type != T_LEVEL) group(OP_NONE), o = obj_picked(0);
    if (!o) return;
    here = o;
    obj_unpick();
    tool_set(TL_MAP);
    draw_all();
    return;
  }
  if (o->type != T_LEVEL || obj_picked(o)) group(OP_NONE), o = obj_picked(0);
  else undo_mark();
  if (!o) return;
  for (k = o->sub; k && !(k->type == T_MAP && k->kind == MAP_ALL); k = k->next) {}
  if (k) k->mat = mat_now, obj_rename(k, mats[mat_now].name); /* in place of the one before */
  else {
    k = obj_new(T_MAP, mats[mat_now].name);
    if (!k) return;
    k->kind = MAP_ALL, k->mat = mat_now;
    k->m = mmove(obj_cog(o));
    k->up = o, k->next = o->sub, o->sub = k;
  }
  refresh_all();
}

static struct Obj *method_picked(void) {
  struct Obj *o = obj_picked(0), *c;
  for (c = o; c; c = c->up) {
    struct Obj *m;
    if (c->type == T_METHOD) return c;
    for (m = c->type == T_LEVEL ? c->sub : 0; m; m = m->next)
      if (m->type == T_METHOD && (m->kind == ME_KEYS || m->kind == ME_BONES)) return m;
    if (c == here) break;
  }
  return 0;
}
static void animate_picked(int kind) { /* the first one selected moves; the others are what the method works with */
  struct Obj *o = obj_picked(0), *me, *k, *n, *with[64];
  int nwith = 0, i;
  static const char *const needs[NMETHODS] = {0, "Select the object, and the curve for its path.", 0, "Select the object, and what it is to become.", "Select the object, and its skeleton.", "Select the object, and onto what it is to shrink.", "Select the object, and on what it is to stand.", 0};
  if (!o) {
    say("Select something first.");
    return;
  }
  /* helpers are never what moves */
  for (k = o; k && (k->type == T_CURVE || k->type == T_AXIS || k->type == T_BONES); k = obj_picked(k)) {}
  if (k) o = k;
  for (k = obj_picked(0); k; k = obj_picked(k))
    if (k != o && nwith < 64) with[nwith++] = k;
  if (needs[kind] && !nwith) {
    say(needs[kind]);
    return;
  }
  if (kind == ME_KEYS || kind == ME_TIME) { /* all of them together */
    if (nwith) {
      group(OP_NONE), o = obj_picked(0), nwith = 0;
      if (!o) return;
    }
  }
  undo_mark();
  scene_eval(now3);
  me = animate(o, kind);
  if (!me) {
    tell(no_memory);
    return;
  }
  for (i = 0; i < nwith; ++i) {
    k = with[i];
    if (obj_inside(me, k)) continue;
    if (obj_inside(here, k)) here = world;
    if (kind == ME_GROUND || kind == ME_SHRINK) { /* it stays where it is as well: the method gets a copy */
      if (k->type == T_AXIS) obj_out(k);
      else if (!(k = obj_copy(k))) continue;
      k->flags |= F_HIDE;
    } else obj_out(k);
    obj_add(me, k), k->sel = 0;
  }
  obj_unpick();
  me->up->sel = 1;
  me->up->flags |= F_OPEN;
  if (kind == ME_KEYS) key_add(me, 0);
  for (n = me->sub; n; n = n->next)
    if (n->type == T_BONES) pose_at(me, 0, 1);
  list_to(me->up);
  refresh_all();
  say(kind == ME_KEYS ? "Go to another frame and move it: that makes a key." : kind == ME_BONES ? "Go to another frame and use Reach." : "Return shows the numbers of the method, when it is selected.");
}

static void time_set(float f) {
  now3 = clampf(f, 0, (float)frames3);
  scene_eval(now3);
  views_draw();
  time_draw();
}
static void play3(void) { /* in the active window, as fast as it goes, but not faster than it should */
  struct Ev e;
  const float was = now3;
  u32 began;
  const int keep = four, n = frame_samples(frames3, fps3);
  s16 *const pcm = sound_fit(&SND, 0, n, frame_samples(MAX(SND.start, 1) - 1, fps3));
  int stop = 0;
  say("Any key stops.");
  sys_pointer(PTR_ARROW);
  feed_start(pcm, n, 0, 65536, 1);
  began = sys_ticks();
  while (!stop) {
    float f = (float)((sys_ticks() - began) * (u32)fps3 / 50);
    now3 = f - (float)whole(f / (float)MAX(frames3, 1)) * (float)MAX(frames3, 1);
    scene_eval(now3);
    view_draw(&views[active]);
    time_draw();
    flush();
    while (sys_event(&e, 0))
      if (e.type == EV_KEY || e.type == EV_DOWN) stop = 1;
      else if (e.type == EV_NONE) break;
    feed();
    if (!stop) sys_frame();
  }
  feed_end();
  mem_put(pcm);
  four = keep;
  if (e.type == EV_KEY && e.key == KEY_ESC) now3 = was;
  now3 = (float)(int)now3;
  sys_pointer(PTR_CROSS);
  refresh_all();
  hint();
}

static void new_scene(void) {
  scene_new(), mats_default(), tex_drop(), defaults3(), undo_forget();
  sound_drop(&SND);
  *scene_name = 0, now3 = 0, frames3 = 50, fps3 = 25, cur = v3(0, 0, 0), here = world;
  unsaved_at = scene_changed;
  views_default();
}
static const char *open_scene(const char *name) {
  const char *e;
  int i;
  sys_pointer(PTR_BUSY);
  i = f_open(name, 0);
  if (!i) return "The file cannot be read.";
  f_close(i);
  if (!is_scene(name)) { /* a model of another program: a new scene with it, which has no name yet, so that Save does not replace the model */
    new_scene();
    e = scene_load(name, 1);
    undo_forget();
  } else if (!(e = scene_load(name, 0))) {
    *scene_name = 0, str_add(scene_name, name);
    undo_forget();
    unsaved_at = scene_changed;
  }
  here = world;
  scene_eval(now3);
  for (i = 0; i < 4; ++i) view_fit(&views[i], 0);
  draw_all();
  return e;
}
static void export_as(const struct Form3 *f) { /* the name of the scene with the other ending is offered */
  static char name[PATH];
  char title[40];
  if (!*name) str_add(name, scene_name), name_ending(name, f->ending);
  *title = 0, str_add(title, "Export as "), str_add(title, f->name);
  if (!ui_file(title, "Save", name, 0, f->ending)) return;
  sys_pointer(PTR_BUSY);
  say("Writing...");
  tell(f->save(name));
  hint();
}
static void save_scene(int ask) {
  const char *e;
  if ((ask || !*scene_name) && !ui_file("Save the Scene", "Save", scene_name, 0, ".n3d")) return;
  sys_pointer(PTR_BUSY);
  e = scene_save(scene_name);
  if (!e) unsaved_at = scene_changed, say("Saved.");
  tell(e);
}

static void script_do(int c);
static void command(int c) {
  struct Obj *o, *n;
  struct View *v = &views[active];
  if (c != C_UNDO) drop_points();
  if (c >= C_TOOL && c < C_TOOL_LAST) {
    tool_set(c - C_TOOL);
    return;
  }
  if (c >= C_PIC && c < C_PIC_LAST) {
    picture_do(c - C_PIC);
    return;
  }
  if (c >= C_VIEW && c < C_VIEW_LAST) {
    v->kind = c - C_VIEW, v->mode = v->mode == VM_PICTURE ? VM_WIRE : v->mode;
    views_draw();
    return;
  }
  if (c >= C_EXPORT && c < C_EXPORT_LAST) {
    export_as(&forms3[c - C_EXPORT]);
    return;
  }
  if (c >= C_REXX && c < C_RPL_LAST) {
    script_do(c);
    return;
  }
  if (c >= C_ME && c < C_ME_LAST) {
    animate_picked(c - C_ME);
    return;
  }
  switch (c) {
    case C_NEW:
      if (!may_lose()) break;
      new_scene();
      scene_eval(0), draw_all();
      break;
    case C_OPEN: {
      static char name[PATH];
      if (!may_lose()) break;
      str_add(name, scene_name);
      if (ui_file("Open a Scene or Model", "Open", name, 1, 0)) tell(open_scene(name));
      break;
    }
    case C_INSERT: {
      static char name[PATH];
      const char *e;
      if (!ui_file("Insert a Scene or Model", "Insert", name, 1, 0)) break;
      sys_pointer(PTR_BUSY);
      undo_mark();
      if ((e = scene_load(name, 1)) != 0) undo3(0);
      refresh_all();
      tell(e);
      break;
    }
    case C_SAVE:
    case C_SAVE_AS: save_scene(c == C_SAVE_AS); break;
    case C_ABOUT: req_about3(); break;
    case C_QUIT: quit = may_lose(); break;
    case C_UNDO:
    case C_REDO:
      if (npt) { /* the last point */
        --npt, phase2 = 0;
        if (npt) preview();
        else over_end();
        hint();
        break;
      }
      if (undo3(c == C_REDO)) refresh_all();
      else say(c == C_UNDO ? "There is nothing to take back." : "There is nothing to do again.");
      break;
    case C_COPY:
      if (!any_picked()) break;
      obj_free(clip3);
      clip3 = obj_new(T_LEVEL, 0);
      for (o = obj_picked(0); o && clip3; o = obj_picked(o))
        if ((n = obj_copy(o)) != 0) obj_add(clip3, n);
      say("Copied.");
      break;
    case C_PASTE: paste(0); break;
    case C_DUP: paste(1); break;
    case C_DELETE: delete_picked(); break;
    case C_ALL:
    case C_NONE:
    case C_INVERT:
      if (pmode) {
        int i;
        for (o = obj_picked(0); o; o = obj_picked(o))
          for (i = 0; i < o->nu * o->nv; ++i) o->mark[i] = (u8)(c == C_ALL ? 1 : c == C_NONE ? 0 : !o->mark[i]);
      } else {
        if (c != C_INVERT) obj_unpick();
        if (c != C_NONE)
          for (o = here->sub; o; o = o->next)
            if (o->type != T_METHOD && !(o->flags & F_HIDE)) o->sel = c == C_ALL || !o->sel;
      }
      picks_changed();
      break;
    case C_GROUP: group(OP_NONE); break;
    case C_AND: group(OP_AND); break;
    case C_SUB: group(OP_SUB); break;
    case C_UNGROUP:
      if (any_picked()) ungroup();
      break;
    case C_IN:
      o = obj_picked(0);
      if (o && (o->type == T_LEVEL || o->type == T_METHOD)) {
        here = o, o->flags |= F_OPEN, obj_unpick();
        draw_all();
      } else say("Select a group.");
      break;
    case C_OUT:
      if (here->up) {
        obj_unpick(), here->sel = 1, here = here->up;
        draw_all();
      }
      break;
    case C_INTO:
      if (!any_picked()) break;
      undo_mark();
      for (o = obj_picked(0); o; o = n) {
        n = obj_picked(o);
        if (o == world || obj_inside(here, o)) continue;
        obj_out(o), obj_add(here, o), o->sel = 2;
        while (n && n->sel == 2) n = obj_picked(n);
      }
      for (o = world; o; o = obj_walk(o, world)) o->sel = o->sel != 0;
      refresh_all();
      break;
    case C_INFO:
      o = obj_picked(0);
      if (o) {
        if (req_object(o)) refresh_all();
      } else say("Select something first.");
      break;
    case C_PLACE: {
      struct V mv = v3(0, 0, 0), tn = v3(0, 0, 0), sz = v3(1, 1, 1);
      int about = 0;
      float k[12];
      struct M m;
      if (!any_picked() || !req_place(&mv, &tn, &sz, &about)) break;
      k[0] = mv.x, k[1] = mv.y, k[2] = mv.z, k[3] = tn.x, k[4] = tn.y, k[5] = tn.z, k[6] = sz.x, k[7] = sz.y, k[8] = sz.z, k[9] = k[10] = k[11] = 0;
      m = key_matrix(k, about ? cur : middle_of());
      apply(&m);
      break;
    }
    case C_POINTS:
      pmode = !pmode;
      picks_changed(), hint();
      break;
    case C_LATHE:
    case C_SWEEP:
    case C_SKIN:
    case C_EXTRUDE: freeform(c); break;
    case C_LAND:
      if (req_land()) tool_set(TL_LAND);
      break;
    case C_TREE:
      if (req_tree()) tool_set(TL_TREE);
      break;
    case C_NUMBERS: req_numbers(); break;
    case C_NEW_RGB: req_colour("Colour for New Objects", &new_rgb); break;
    case C_FRAME:
      undo_mark();
      if ((o = obj_new(T_FRAME, 0)) != 0) o->m = mmove(cur);
      put_in(o);
      refresh_all();
      break;
    case C_FINER:
    case C_CURVES:
    case C_TRIS:
    case C_THROUGH:
    case C_ROUND:
    case C_CLOSE:
    case C_REVERSE:
    case C_SPLIT: reshape(c); break;
    case C_COPYMODE: copy_mode = !copy_mode, say(copy_mode ? "The tools leave the original and change a copy." : "The tools change the object itself."); break;
    case C_PIV0:
    case C_PIV1:
    case C_PIV2: pivot_mode = c - C_PIV0; break;
    case C_CURSOR:
      if (req_cursor()) views_draw();
      break;
    case C_TO_CURSOR: {
      struct M m;
      const int was = pivot_mode;
      if (!any_picked()) break;
      pivot_mode = 0;
      m = mmove(vsub(cur, middle_of()));
      pivot_mode = was;
      apply(&m);
      break;
    }
    case C_COLOUR: {
      u32 rgb;
      if (!any_picked()) break;
      o = obj_picked(0);
      for (n = o; n && !IS_SOLID(n->type); n = obj_walk(n, o)) {}
      rgb = n ? n->rgb : o->rgb;
      if (!req_colour("Colour", &rgb)) break;
      undo_mark();
      for (o = obj_picked(0); o; o = obj_picked(o))
        for (n = o; n; n = obj_walk(n, o)) n->rgb = rgb;
      new_rgb = rgb;
      refresh_all();
      break;
    }
    case C_TIME:
      if (req_time()) refresh_all();
      break;
    case C_SOUND:
      if (req_sound(&SND, frames3, fps3)) ++scene_changed;
      break;
    case C_PLAY: play3(); break;
    case C_AUTO: auto_key = !auto_key, say(auto_key ? "Changes of animated things make keys." : "Changes do not make keys."); break;
    case C_KEY:
    case C_KEY_DEL: {
      struct Obj *me = method_picked(), *k;
      if (!me || (me->kind != ME_KEYS && me->kind != ME_BONES)) {
        say("Select something with keyframes or a skeleton.");
        break;
      }
      undo_mark();
      if (c == C_KEY) k = me->kind == ME_KEYS ? key_add(me, now3) : pose_at(me, now3, 1);
      else {
        k = me->kind == ME_KEYS ? key_at(me, now3) : pose_at(me, now3, 0);
        if (k) obj_out(k), obj_free(k);
      }
      refresh_all();
      say(!k ? "There is no key at this frame." : c == C_KEY ? "Key set." : "Key deleted.");
      break;
    }
    case C_KEYS: {
      struct Obj *me = method_picked();
      if (!me) say("Select something with keyframes or a skeleton.");
      else if (req_keys(me)) refresh_all();
      break;
    }
    case C_MATS:
      if (req_materials()) lay_on(MAP_ALL);
      else refresh_all();
      break;
    case C_LIBRARY:
      if (!req_library()) refresh_all();
      else if (obj_picked(0)) lay_on(MAP_ALL);
      else refresh_all(), say("It is in the scene now. Select what it is to be laid on.");
      break;
    case C_MATS_LOAD:
    case C_MATS_SAVE: {
      static char name[PATH];
      if (!ui_file(c == C_MATS_LOAD ? "Add the Materials of a Library or Scene" : "Save the Materials as a Library", c == C_MATS_LOAD ? "Add" : "Save", name, c == C_MATS_LOAD, c == C_MATS_LOAD ? 0 : ".nmat")) break;
      sys_pointer(PTR_BUSY);
      tell(c == C_MATS_LOAD ? mats_load(name) : mats_save(name));
      hint();
      break;
    }
    case C_TEXTURE: req_texture(), hint(); break;
    case C_MATS_CLEAN:
      if (ui_ask("Forget all materials that no\nmapping uses?", "Forget", "Cancel")) mats_purge(), ++scene_changed;
      break;
    case C_MAPALL:
    case C_MAPFLAT:
    case C_MAPTUBE:
    case C_MAPBALL:
    case C_MAPDISC: lay_on(c - C_MAPALL); break;
    case C_FOUR: four = !four, draw_all(); break;
    case C_FIT:
    case C_FITSEL: {
      int i;
      if (c == C_FITSEL && !any_picked()) break;
      for (i = 0; i < 4; ++i)
        if (four || i == active) view_fit(&views[i], c == C_FITSEL);
      views_draw();
      break;
    }
    case C_IN2:
    case C_OUT2:
      if (v->kind == VW_CAMERA) {
        say("The zoom of the camera is in its own window: select it, Return.");
        break;
      }
      v->k = clampf(v->k * (c == C_IN2 ? 0.7071f : 1.4142f), 1e-3f, 1e6f);
      view_draw(v);
      break;
    case C_CAM_HERE: { /* the free view becomes what the camera sees */
      struct Obj *cam = obj_find(world, T_CAMERA, 0);
      struct Eye e;
      struct M back;
      if (v->kind != VW_FREE) {
        say("This is for the free view.");
        break;
      }
      view_setup(v), e = v->e;
      undo_mark();
      if (!cam) {
        struct V p[2];
        p[0] = e.o, p[1] = v->c;
        cam = points_obj(T_CAMERA, p, 2);
        if (!cam) break;
        cam->rgb = 0xFFFFFF, cam->par[2] = 2;
        obj_add(world, cam);
        cam->at = cam->m;
      }
      if (minv(&cam->at, &back)) cam->p[0] = point(&back, e.o), cam->p[1] = point(&back, v->c), cam->par[0] = 1 / e.k, cam->par[1] = 0;
      refresh_all();
      break;
    }
    case C_GRID: grid_on = !grid_on, views_draw(); break;
    case C_GRIDSET:
      if (req_grid3()) views_draw();
      break;
    case C_SNAP: snap_on = !snap_on, say(snap_on ? "Points stick to the grid." : "Points can be anywhere."); break;
    case C_SOLID: v->mode = v->mode == VM_SOLID ? VM_WIRE : VM_SOLID, view_draw(v); break;
    case C_BAR_BOTH:
    case C_BAR_ICONS:
    case C_BAR_TEXT: bar_choice = c - C_BAR_BOTH + BAR_BOTH, tools_on = 1, draw_all(); break;
    case C_TOOLS: tools_on = !tools_on, draw_all(); break;
    case C_LIST: list_on = !list_on, draw_all(); break;
    case C_TIMEBAR: time_on = !time_on, draw_all(); break;
    case C_DESIGN:
      if (!req_format("Design Display", 0)) break;
      if (!design_open(&want_mode, want_w, want_h, want_depth) && !app_trouble) ui_tell("There is not enough Chip memory\nfor this display.");
      if (app_trouble) {
        quit = 1;
        break;
      }
      tools_on = 1, list_on = D.w >= 600;
      draw_all();
      sys_pointer(PTR_CROSS);
      break;
    case C_RENDER: req_render(), views_draw(); break;
    case C_EFFECTS: req_effects3(); break;
    case C_BACK: req_background(); break;
    default: break;
  }
}

#include "cmds3.h"

/* ---- scripts ---- */

static void script_redraw(void) {
  if (rplui_open) rplui_wanted = 1;
  else if (!quit) later = 0, refresh_all();
}
static int script_poll(void) { return !quit && !stop_asked(); }
static int script_number(const char *title, float *v, int is_int) {
  int i = (int)*v;
  const int wide = MAX(str_len(title) * 2 + 24, 44);
  form(title, wide, 26);
  if (is_int) form_int(wide - 22, 6, 18, "Value", &i, -999999999, 999999999);
  else form_float(wide - 22, 6, 18, "Value", v, -1e9f, 1e9f);
  if (!form_run()) return 0;
  if (is_int) *v = (float)i;
  return 1;
}
static int script_text(const char *title, char *s, int room) {
  form(title, 66, 26);
  form_str(3, 6, 60, 0, s, MIN(room, 200));
  return form_run() != 0;
}
static int script_file(const char *title, char *path) { return ui_file(title, "OK", path, 0, 0); }
static int script_question(const char *s, const char *buttons) { /* A|B|C */
  char names[3][20];
  struct Gad g[13];
  char line[9][64];
  struct Panel p = {"RPL", 0, 0, g, 0, 0, 0, 0, 0, 0, 0};
  int n = 0, k, i, wide = 20, x = 2, r;
  while (*s && p.n < 9) {
    const int at = p.n;
    for (k = 0; *s && *s != '\n' && k < 63; ++k) line[at][k] = *s++;
    line[at][k] = 0, wide = MAX(wide, k);
    while (*s && *s != '\n') ++s;
    if (*s) ++s;
    {
      const struct Gad t = TEXT(2, 4 + at * 10, line[at]);
      g[p.n++] = t;
    }
  }
  k = p.n;
  while (n < 3 && (*buttons || !n)) {
    for (i = 0; *buttons && *buttons != '|'; ++buttons)
      if (i < 19) names[n][i++] = *buttons;
    names[n++][i] = 0;
    if (*buttons) ++buttons;
  }
  for (i = 0; i < n; ++i) x += MAX(str_len(names[i]) * 2 + 4, 12) + 2;
  p.w = MAX(MIN(wide, D.w / FW - 3) * 2 + 4, x), p.h = 12 + k * 10 + BTN_H;
  for (i = 0, x = n == 1 ? p.w / 2 - MAX(str_len(names[0]) + 2, 6) : 2; i < n; ++i) {
    const int w = MAX(str_len(names[i]) * 2 + 4, 12);
    const struct Gad b = BUTTON(i && i == n - 1 ? p.w - 2 - w : x, 8 + k * 10, w, names[i], i ? i == n - 1 ? CANCEL : 20 + i : OK);
    g[p.n++] = b, x += w + 2;
  }
  r = ui_run(&p);
  return r == OK ? 1 : r == CANCEL ? n > 1 ? 0 : 1 : r - 19; /* as the system does it: the last one is 0 */
}
static int script_command(const char *line, char *result) {
  const struct Answers keep = AN;
  const int rc = rexx_do(line, result);
  AN = keep;
  if (rplui_open) rplui_wanted = 1;
  return rc;
}
static void scripts_begin(void) {
  static const char *const port[] = {"NYX3D"};
  static const char first[] = "PROGDIR:Nyx3D-startup.rpl";
  rpl_host.poll = script_poll, rpl_host.number = script_number, rpl_host.text = script_text, rpl_host.file = script_file, rpl_host.question = script_question;
  rpl_host.command = script_command, rpl_host.redraw = script_redraw, rpl_host.clock = sys_clock, rpl_host.window = rplui_window;
  rexx_open(port, 1);
  if (there3(first)) rplui_result(rpl_file(first));
}
static void script_menu(void) { /* those of ADDMENU */
  int i;
  for (i = 0; i <= rpl_nitems; ++i) {
    static const struct Item none;
    struct Item *const m = &m_script[5 + i];
    *m = none;
    if (i == rpl_nitems) break;
    m->name = rpl_items[i].name, m->cmd = C_RPL_ITEM + i;
  }
}
static void script_do(int c) {
  static char rexx_name[PATH], rpl_name[PATH];
  const char *e;
  switch (c) {
    case C_REXX: rexx_menu(rexx_name); break;
    case C_REXX_AGAIN:
      if (!*rexx_name) rexx_menu(rexx_name);
      else if ((e = rexx_start(rexx_name)) != 0) ui_tell(e);
      break;
    case C_RPL:
    case C_RPL_AGAIN:
      if (c == C_RPL || !*rpl_name) {
        const int first = !*rpl_name;
        if (first) str_add(rpl_name, "S:");
        if (!ui_file("RPL Script", "Run", rpl_name, 1, 0)) {
          if (first) *rpl_name = 0;
          break;
        }
      }
      say("Esc stops the script.");
      if (rplui_result(rpl_file(rpl_name)) && !quit) rplui_console();
      break;
    case C_CONSOLE: rplui_console(); break;
    default:
      if (rplui_result(rpl_item(c - C_RPL_ITEM)) && !quit) rplui_console();
      break;
  }
  if (!quit) sys_pointer(PTR_CROSS), hint();
}
static int script_mouse(struct Ev *e, int ev) { /* 1: a script has taken it */
  const int i = view_at(e->x, e->y);
  const char *bad = 0;
  if (i < 0 || !rpl_mouse(view_point(&views[i], e->x, e->y), ev, &bad)) return 0;
  active = i;
  if (bad) ui_tell(bad);
  return 1;
}

/* ---- keys ---- */

static void key(struct Ev *e) {
  static const struct { int key, cmd; } keys[] = {
      {'X', C_REXX}, {'E', C_REXX_AGAIN}, {'L', C_RPL}, {'l', C_RPL_AGAIN}, {'y', C_CONSOLE}, {'o', C_OPEN}, {'i', C_INSERT}, {'s', C_SAVE}, {'S', C_SAVE_AS}, {'Q', C_QUIT}, {'u', C_UNDO}, {'U', C_REDO}, {KEY_BS, C_OUT}, {'c', C_COPY}, {'v', C_PASTE}, {'d', C_DUP}, {KEY_DEL, C_DELETE}, {'a', C_ALL}, {'n', C_NONE}, {'g', C_GROUP}, {'G', C_UNGROUP}, {KEY_TAB, C_IN},
      {'N', C_PLACE}, {'p', C_POINTS}, {'#', C_NUMBERS}, {'C', C_COLOUR}, {'K', C_COPYMODE}, {'>', C_PLAY}, {'k', C_KEY}, {'t', C_TIME}, {'m', C_MATS}, {'M', C_LIBRARY}, {'1', C_VIEW}, {'2', C_VIEW + 1}, {'3', C_VIEW + 2}, {'4', C_VIEW + 3}, {'5', C_VIEW + 4},
      {'j', C_FOUR}, {'b', C_SOLID}, {'r', C_PIC + PIC_VIEW}, {'R', C_PIC + PIC_RENDER}, {'f', C_FIT}, {'F', C_FITSEL}, {'+', C_IN2}, {'=', C_IN2}, {'-', C_OUT2}, {'x', C_SNAP}, {'A', C_PIC + PIC_ANIM}, {'w', C_PIC + PIC_SHOW}, {'P', C_PIC + PIC_PLAY},
      {KEY_F1, C_ABOUT}, {KEY_HELP, C_ABOUT}, {KEY_F1 + 1, C_RENDER}, {KEY_F1 + 2, C_EFFECTS}, {KEY_F1 + 3, C_BACK}, {KEY_F1 + 6, C_PIC + PIC_DISPLAY}, {KEY_F1 + 7, C_DESIGN}, {KEY_F1 + 8, C_TOOLS}, {KEY_F1 + 9, C_LIST}};
  struct View *v = &views[active];
  int i;
  if (IS_WHEEL(e->key)) { /* for what the mouse is on */
    const int d = e->key == KEY_WHEEL_UP ? -1 : 1;
    i = view_at(e->x, e->y);
    if (tools_on && inside(&r_tools, e->x, e->y)) strip_wheel(&strip, e->key);
    else if (list_on && inside(&r_list, e->x, e->y)) list_top += d * 3, list_draw();
    else if (time_on && inside(&r_time, e->x, e->y)) time_set(now3 + (float)d);
    else if (i >= 0 && views[i].kind != VW_CAMERA) { /* nearer and farther */
      over_end();
      views[i].k = clampf(views[i].k * (d < 0 ? 0.8f : 1.25f), 1e-3f, 1e6f);
      if (views[i].mode == VM_PICTURE) views[i].mode = VM_WIRE;
      view_draw(&views[i]);
      preview();
    }
    return;
  }
  if (e->key == KEY_ESC) {
    if (npt) drop_points();
    else if (tool != TL_SELECT) tool_set(TL_SELECT);
    return;
  }
  if (e->key == KEY_RET) {
    if (npt) end_outline();
    else command(C_INFO);
    return;
  }
  if (e->key == ',' || e->key == '.') {
    time_set(now3 + (e->key == '.' ? 1.0f : -1.0f));
    return;
  }
  if (e->key == '<') {
    time_set(0);
    return;
  }
  if (e->key == ' ') { /* the next window */
    active = (active + 1) & 3;
    if (!four) layout();
    views_draw();
    return;
  }
  if (e->key >= KEY_UP && e->key <= KEY_LEFT) {
    const float dx = e->key == KEY_RIGHT ? 1 : e->key == KEY_LEFT ? -1 : 0, dy = e->key == KEY_UP ? 1 : e->key == KEY_DOWN ? -1 : 0;
    if (v->kind == VW_CAMERA) return;
    if (v->kind == VW_FREE && !(e->qual & Q_SHIFT)) v->turn_ += dx * 15, v->tilt = clampf(v->tilt + dy * 10, -90, 90);
    else v->c = vadd(v->c, vadd(vmul(v->e.x, dx * v->k * 0.25f), vmul(v->e.y, dy * v->k * 0.25f)));
    v->mode = v->mode == VM_PICTURE ? VM_WIRE : v->mode;
    view_draw(v);
    preview();
    return;
  }
  for (i = 0; i < COUNT(keys); ++i)
    if (keys[i].key == e->key) {
      command(keys[i].cmd);
      return;
    }
}

/* ---- mouse ---- */

static void wait_up(void (*f)(struct Ev *e), struct Ev *first) {
  struct Ev e = *first;
  f(&e);
  flush();
  while (e.type != EV_UP) {
    if (!sys_event(&e, 1)) continue;
    if (e.type == EV_MOVE) {
      struct Ev k; /* only the newest place counts */
      int ended = 0;
      while (sys_event(&k, 0))
        if (k.type == EV_MOVE) e = k;
        else if (k.type == EV_UP) {
          ended = 1, e.x = k.x, e.y = k.y;
          break;
        }
      f(&e);
      if (ended) e.type = EV_UP;
      flush();
    }
  }
}
static void time_drag(struct Ev *e) {
  const int a = time_x(0), b = time_x((float)frames3);
  const float f = (float)((CLAMP(e->x, a, b) - a) * frames3 + (b - a) / 2) / (float)MAX(b - a, 1);
  if ((float)(int)f != now3) time_set((float)(int)f);
}
static int pan_x, pan_y, pan_turn;
static void pan_drag(struct Ev *e) { /* the free view turns, the others move */
  struct View *v = &views[active];
  const float dx = (float)(e->x - pan_x), dy = (float)(e->y - pan_y);
  pan_x = e->x, pan_y = e->y;
  if ((dx == 0 && dy == 0) || v->kind == VW_CAMERA) return;
  if (v->kind == VW_FREE && pan_turn) v->turn_ -= dx * 0.5f / (float)sx, v->tilt = clampf(v->tilt + dy * 0.7f / (float)sy, -90, 90);
  else {
    const float w = (float)MAX(v->r.x1 - v->r.x0, 1), h = (float)MAX(v->r.y1 - v->r.y0, 1);
    v->c = vsub(v->c, vmul(v->e.x, dx * 2 * v->k / w)), v->c = vadd(v->c, vmul(v->e.y, dy * 2 * v->k * v->aspect / h));
  }
  if (v->mode == VM_PICTURE) v->mode = VM_WIRE;
  view_draw(v);
}
static void list_scroll(struct Ev *e) {
  struct Obj *o;
  int n = 0;
  for (o = world; o; o = list_next(o)) ++n;
  list_top = (e->y - r_list.y0) * n / MAX(r_list.y1 - r_list.y0, 1) - list_rows() / 2;
  list_draw();
}
static void list_mouse(struct Ev *e) {
  static u32 last;
  static struct Obj *last_o;
  struct Obj *o;
  int row = (e->y - r_list.y0 - sy) / (9 * sy) + list_top, x;
  if (e->x >= r_list.x1 - 6 * sx) {
    wait_up(list_scroll, e);
    return;
  }
  for (o = world; o && row > 0; o = list_next(o)) --row;
  if (!o) return;
  drop_points();
  x = r_list.x0 + 3 * sx + MIN(depth_of(o), (r_list.x1 - r_list.x0) / FW - 8) * FW / 2;
  if (o->sub && e->x < x + FW) {
    o->flags ^= F_OPEN;
    list_draw();
    return;
  }
  if (o == last_o && sys_ticks() - last < 25 && !(e->qual & Q_SHIFT)) { /* twice: into it, or its numbers */
    last_o = 0;
    if (o->type == T_LEVEL) {
      here = o, obj_unpick(), o->flags |= F_OPEN;
      draw_all();
    } else command(C_INFO);
    return;
  }
  last = sys_ticks(), last_o = o;
  if (o == world) {
    here = world, obj_unpick();
    draw_all();
    return;
  }
  {
    const int was = o->sel;
    if (!(e->qual & Q_SHIFT)) obj_unpick();
    o->sel = (u8)(e->qual & Q_SHIFT ? !was : 1);
  }
  picks_changed();
}

static void mouse(struct Ev *e) {
  int i;
  mouse_x = e->x, mouse_y = e->y;
  if (!e->button && !npt && !pressed && script_mouse(e, e->type == EV_MOVE ? 1 : e->type == EV_DOWN ? 2 : 3)) return;
  if (e->type == EV_MOVE) {
    if (npt && view_at(e->x, e->y) >= 0) {
      if (view_at(e->x, e->y) != active && tool != TL_SELECT) active = view_at(e->x, e->y);
      preview();
    } else if (npt && tool == TL_SELECT) preview();
    return;
  }
  if (e->type == EV_UP) {
    if (!pressed) return;
    pressed = 0;
    if (tool == TL_SELECT && npt) {
      const struct View *v = pt_view;
      npt = 0;
      over_end();
      if (ABS(e->x - down_x) > 3 * sx || ABS(e->y - down_y) > 3 * sy) pick_box(v, down_x, down_y, CLAMP(e->x, v->r.x0, v->r.x1 - 1), CLAMP(e->y, v->r.y0, v->r.y1 - 1), e->qual & Q_SHIFT);
      else click_select(v, e->qual & Q_SHIFT);
      picks_changed();
    } else if (npt && tools[tool].n != 0 && (ABS(e->x - down_x) > 4 * sx || ABS(e->y - down_y) > 4 * sy) && view_at(e->x, e->y) == active) give_point(&views[active], e->x, e->y); /* drawn with the button held */
    return;
  }
  if (e->button) {
    i = view_at(e->x, e->y);
    if (npt) end_outline();
    else if (i >= 0) { /* looks from elsewhere */
      if (i != active) active = i, views_draw();
      pan_x = e->x, pan_y = e->y, pan_turn = !(e->qual & Q_SHIFT);
      wait_up(pan_drag, e);
    } else if (e->y < 10 * sy) goto menu;
    return;
  }
  if (e->y < 10 * sy) {
  menu:
    over_end();
    solid_now = views[active].mode == VM_SOLID, view_now = views[active].kind;
    script_menu();
    i = ui_menu(menus, menu_at, 8, e);
    if (i) command(i);
    return;
  }
  if (tools_on && inside(&r_tools, e->x, e->y)) {
    i = strip_click(&strip, e);
    if (i >= 0) tool_set(i);
    return;
  }
  if (list_on && inside(&r_list, e->x, e->y)) {
    list_mouse(e);
    return;
  }
  if (time_on && inside(&r_time, e->x, e->y)) {
    if (e->x < 13 * sx) command(C_PLAY);
    else if (e->x >= time_x(0) - 2 * sx) wait_up(time_drag, e);
    return;
  }
  i = view_at(e->x, e->y);
  if (i < 0) return;
  if (i != active) {
    const int was = active;
    active = i;
    if (!npt) view_draw(&views[was]), view_draw(&views[i]);
  }
  pressed = 1, down_x = e->x, down_y = e->y;
  if (tool == TL_SELECT) {
    pt_view = &views[active];
    npt = 1, pt[0] = view_point(pt_view, e->x, e->y);
    return;
  }
  give_point(&views[active], e->x, e->y);
}

/* ---- the program ---- */

static const char prefs3[] = "PROGDIR:Nyx3D.prefs";
struct Prefs3 { u32 magic, id[2]; int kind[2], w[2], h[2], depth[2], four, grid, snap, bar; float size; };
#define PREFS3 0x4E334431u
static int mode_of(u32 id, int kind, int w) {
  int i;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].id == id && modes[i].kind == kind && (modes[i].w == w || modes[i].ow == w)) return i;
  return -1;
}
static int plain_mode(void) {
  int i;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].kind == K_PLANAR && modes[i].w == 640 && modes[i].h < 300) return i;
  return 0;
}
static int best_output(void) { /* without settings: what shows a picture best without much memory */
  static const u8 order[] = {K_RGB16, K_HAM8, K_HAM6};
  int i, k;
  for (k = 0; k < COUNT(order); ++k)
    for (i = 0; i < nmodes; ++i)
      if (modes[i].kind == order[k] && modes[i].w >= 300 && modes[i].w <= (k ? 400 : 700) && modes[i].h >= 200) return i;
  return plain_mode();
}
static void settings_save(void) {
  struct Prefs3 p = {PREFS3, {mode_now.id, out_mode.id}, {mode_now.kind, out_mode.kind}, {D.w, out_w}, {D.h, out_h}, {D.depth, out_depth}, four, grid_on, snap_on, bar_choice, grid_size};
  const int f = f_open(prefs3, 1);
  if (!f) return;
  f_write(f, &p, sizeof(p));
  f_close(f);
}

void app_run(const char *file) {
  struct Prefs3 pr;
  struct Ev e;
  int i, f, have = 0;
  progress = busy_step;
  quit = 0;
  nmodes = sys_modes(modes, MAXMODES);
  if (!nmodes) {
    app_trouble = "There is no display mode to use.";
    return;
  }
  f = f_open(prefs3, 0);
  if (f) {
    have = f_read(f, &pr, sizeof(pr)) == sizeof(pr) && pr.magic == PREFS3;
    f_close(f);
  }
  i = have ? mode_of(pr.id[0], pr.kind[0], pr.w[0]) : -1;
  {
    const struct Mode *m = &modes[i >= 0 ? i : plain_mode()];
    int w = i >= 0 ? CLAMP(pr.w[0], 320, MAX(m->ow, m->w)) : m->w, h = i >= 0 ? CLAMP(pr.h[0], 200, MAX(m->oh, m->h)) : m->h, depth = i >= 0 ? CLAMP(pr.depth[0], 1, m->depth) : m->kind == K_PLANAR ? MIN(m->depth, 4) : m->depth;
    while (!design_open(m, w, h, depth)) {
      if (m->kind != K_PLANAR || i >= 0) {
        if (i < 0) return;
        i = -1;
        m = &modes[plain_mode()];
        w = m->w, h = m->h, depth = MIN(m->depth, 4);
      } else if (--depth < 2) return;
      app_trouble = 0;
    }
  }
  i = have ? mode_of(pr.id[1], pr.kind[1], pr.w[1]) : -1;
  {
    const struct Mode *m = &modes[i >= 0 ? i : best_output()];
    out_mode = *m;
    out_w = i >= 0 ? CLAMP(pr.w[1], 320, MAX(m->ow, m->w)) : m->w, out_h = i >= 0 ? CLAMP(pr.h[1], 200, MAX(m->oh, m->h)) : m->h, out_depth = i >= 0 ? CLAMP(pr.depth[1], 1, m->depth) : m->depth;
  }
  if (have) four = pr.four != 0, grid_on = pr.grid != 0, snap_on = pr.snap != 0, bar_choice = CLAMP(pr.bar, BAR_AUTO, BAR_TEXT), grid_size = pr.size > 0 && pr.size < 1e5f ? pr.size : 1;
  for (i = 0; i < NFORMS3; ++i) {
    static char text[NFORMS3][20];
    str_add(str_add(text[i], forms3[i].name), "...");
    m_export[i].name = text[i], m_export[i].cmd = C_EXPORT + i;
  }
  tools_on = 1, list_on = D.w >= 600, time_on = 1;
  tool = npt = phase2 = pressed = 0, active = 1, pmode = 0;
  scene_new(), mats_default(), defaults3(), views_default();
  frames_reset();
  unsaved_at = scene_changed;
  scene_eval(0);
  layout();
  draw_all();
  hint();
  sys_pointer(PTR_CROSS);
  if (file && *file) {
    char name[PATH];
    if (str_len(file) < PATH) str_add(name, file), tell(open_scene(name));
  }
  ui_opens = show_now;
  scripts_begin();
  while (!quit) {
    const int got = (flush(), sys_event(&e, 2));
    if (!got || e.type == EV_TICK || e.type == EV_PORT) {
      rexx_poll();
      if (later && !quit && (e.type == EV_TICK || sys_ticks() - later_shown > 50)) {
        if (!commands || sys_ticks() - later_shown > 50) show_now(); /* a script sees no less than once in a second */
        commands = 0;
      }
      continue;
    }
    show_now();
    if (e.type == EV_MOVE) { /* only the newest place counts */
      struct Ev k;
      int other = 0;
      while (sys_event(&k, 0)) {
        if (k.type == EV_MOVE) {
          e = k;
          continue;
        }
        other = 1;
        break;
      }
      mouse(&e);
      if (!other) continue;
      e = k;
    }
    if (e.type == EV_MOVE || e.type == EV_DOWN || e.type == EV_UP) mouse(&e);
    else if (e.type == EV_KEY) key(&e);
    else if (e.type == EV_ACTIVE) draw_all();
  }
  rexx_close(), rpl_end();
  if (!app_trouble) settings_save();
  over_end();
  undo_forget();
  obj_free(clip3), clip3 = 0;
  obj_free(world), world = here = 0;
  for (i = 0; i < nmats; ++i) mats[i].tex = -1, *mats[i].file = 0;
  tex_drop();
  picture_free();
  sound_drop(&SND);
  enc_close();
  sys_close();
}
