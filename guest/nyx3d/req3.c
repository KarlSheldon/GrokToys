/* Requesters. */
#include "view.h"

/* ---- forms: panels that are put together while the program runs ---- */

#define GADS 72
#define NUMS 20
struct Form {
  struct Gad g[GADS];
  struct Panel p;
  struct { char s[16]; float *v, lo, hi; } num[NUMS];
  struct { int *v; int was; } old[GADS];
  struct { char *s; char was[PATH]; } text[3];
  struct { u32 *flags, bit; int on, was; } flag[GADS];
  struct { float *v; float was; } oldf[NUMS];
  int nnum, nold, ntext, nflag;
  void (*changed)(void);
};
static struct Form *forms[3], *F;
static int deep;

static struct Gad *gad(int type, int x, int y, int w, int h, const char *label) {
  struct Gad *g = &F->g[F->p.n < GADS ? F->p.n++ : GADS - 1];
  g->type = type, g->x = x, g->y = y, g->w = w, g->h = h, g->text = label;
  return g;
}
static void old_int(int *v) {
  if (F->nold < GADS) F->old[F->nold].v = v, F->old[F->nold++].was = *v;
}
void form(const char *title, int w, int h) {
  static struct Form spare_; /* without memory: this one, which then holds no values */
  if (!forms[deep]) forms[deep] = mem_get(sizeof(struct Form));
  F = forms[deep] ? forms[deep] : &spare_;
  F->p.n = F->nnum = F->nold = F->ntext = F->nflag = 0;
  {
    static const struct Form none;
    int i;
    for (i = 0; i < GADS; ++i) F->g[i] = none.g[0];
    F->p = none.p;
  }
  F->p.g = F->g, F->p.title = title, F->p.w = w, F->p.h = h, F->changed = 0;
  ++deep;
}
void form_text(int x, int y, const char *s) { gad(GD_TEXT, x, y, 0, 8, s); }
void form_int(int x, int y, int w, const char *label, int *v, int lo, int hi) {
  struct Gad *g = gad(GD_NUM, x, y, w, BTN_H, label);
  g->v = v, g->lo = lo, g->hi = hi;
  old_int(v);
}
void form_slide(int x, int y, int w, const char *label, int *v, int lo, int hi) {
  struct Gad *g = gad(GD_SLIDE, x, y, w, BTN_H, label);
  g->v = v, g->lo = lo, g->hi = hi;
  old_int(v);
}
void form_float(int x, int y, int w, const char *label, float *v, float lo, float hi) {
  struct Gad *g;
  if (F->nnum == NUMS) return;
  g = gad(GD_STR, x, y, w, BTN_H, label);
  g->s = F->num[F->nnum].s, g->hi = 15;
  str_float(g->s, *v, 4);
  F->oldf[F->nnum].v = v, F->oldf[F->nnum].was = *v;
  F->num[F->nnum].v = v, F->num[F->nnum].lo = lo, F->num[F->nnum++].hi = hi;
}
void form_vec(int x, int y, const char *label, struct V *v) {
  form_float(x, y, 18, label, &v->x, -1e6f, 1e6f);
  form_float(x + 19, y, 18, 0, &v->y, -1e6f, 1e6f);
  form_float(x + 38, y, 18, 0, &v->z, -1e6f, 1e6f);
}
void form_str(int x, int y, int w, const char *label, char *s, int room) {
  struct Gad *g;
  if (F->ntext == COUNT(F->text)) return;
  g = gad(GD_STR, x, y, w, BTN_H, label);
  g->s = s, g->hi = room;
  F->text[F->ntext].s = s;
  copy_mem(F->text[F->ntext++].was, s, (u32)MIN(room, PATH));
}
void form_check(int x, int y, const char *label, int *v) {
  gad(GD_CHECK, x, y, 4, 10, label)->v = v;
  old_int(v);
}
void form_flag(int x, int y, const char *label, u32 *flags, u32 bit) {
  if (F->nflag == GADS) return;
  F->flag[F->nflag].flags = flags, F->flag[F->nflag].bit = bit, F->flag[F->nflag].on = F->flag[F->nflag].was = (*flags & bit) != 0;
  gad(GD_CHECK, x, y, 4, 10, label)->v = &F->flag[F->nflag++].on;
}
void form_radio(int x, int y, const char *label, int *v, int val) {
  struct Gad *g = gad(GD_RADIO, x, y, 4, 10, label);
  g->v = v, g->lo = val;
  old_int(v);
}
static void label_left(const struct Gad *g, struct Rect r) {
  if (g->text) text(r.x0 - str_len(g->text) * FW - 4 * sx, r.y0 + 2 * sy, g->text, PEN_DARK);
}
static void cycle_draw(struct Gad *g, struct Rect r) {
  const char *const *const names = (const char *const *)(const void *)g->s;
  label_left(g, r);
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_MID]);
  frame3d(r.x0, r.y0, r.x1, r.y1, 0);
  box(r.x0 + 4 * sx, r.y0 + 3 * sy, r.x0 + 9 * sx, r.y0 + 4 * sy, pens[PEN_DARK]);
  box(r.x0 + 4 * sx, r.y0 + 3 * sy, r.x0 + 5 * sx, r.y0 + 9 * sy, pens[PEN_DARK]);
  box(r.x0 + 4 * sx, r.y0 + 8 * sy, r.x0 + 9 * sx, r.y0 + 9 * sy, pens[PEN_DARK]);
  box(r.x0 + 12 * sx, r.y0 + 2 * sy, r.x0 + 13 * sx, r.y1 - 2 * sy, pens[PEN_DARK]);
  text_fit(r.x0 + 16 * sx, r.y0 + 2 * sy, names[CLAMP(*g->v, 0, g->hi - 1)], PEN_DARK, (r.x1 - r.x0 - 18 * sx) / FW);
}
static const char *const *cycle_names;
static const char *cycle_name(int i) { return cycle_names[i]; }
static int cycle_event(struct Gad *g, struct Rect r, struct Ev *e) {
  if (e->type != EV_DOWN) return 0;
  if (g->hi > 12) { /* too many to click through */
    cycle_names = (const char *const *)(const void *)g->s;
    if (!pick_one("Choose", cycle_name, g->hi, g->v, 0, 0, 0)) return 0;
  } else *g->v = (CLAMP(*g->v, 0, g->hi - 1) + (e->button || e->qual & Q_SHIFT ? g->hi - 1 : 1)) % g->hi;
  cycle_draw(g, r);
  if (F->changed) F->changed();
  return g->id; /* a change that needs another form */
}
void form_cycle(int x, int y, int w, const char *label, int *v, const char *const *names, int n) {
  struct Gad *g = gad(GD_CUSTOM, x, y, w, BTN_H, label);
  g->v = v, g->hi = n, g->s = (char *)(u64 *)(void *)(const char **)names;
  g->draw = cycle_draw, g->event = cycle_event;
  old_int(v);
}
static void rgb_draw(struct Gad *g, struct Rect r) {
  label_left(g, r);
  box(r.x0, r.y0, r.x1, r.y1, (px)*g->v & RGB_MASK);
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
}
static int rgb_event(struct Gad *g, struct Rect r, struct Ev *e) {
  struct Form *const was = F;
  u32 c = (u32)*g->v & RGB_MASK;
  if (e->type != EV_DOWN) return 0;
  if (req_colour(g->text ? g->text : "Colour", &c)) *g->v = (int)c;
  F = was;
  rgb_draw(g, r);
  if (F->changed) F->changed();
  return 0;
}
void form_rgb(int x, int y, int w, const char *label, u32 *rgb) {
  struct Gad *g = gad(GD_CUSTOM, x, y, w, BTN_H, label);
  g->v = (int *)(void *)rgb;
  g->draw = rgb_draw, g->event = rgb_event;
  old_int(g->v);
}
void form_button(int x, int y, int w, const char *s, int id) { gad(GD_BUTTON, x, y, w, BTN_H, s)->id = id; }
static void form_custom(int x, int y, int w, int h, void (*draw)(struct Gad *, struct Rect), int (*event)(struct Gad *, struct Rect, struct Ev *)) {
  struct Gad *g = gad(GD_CUSTOM, x, y, w, h, 0);
  g->draw = draw, g->event = event;
}
static void take(void) {
  int i;
  for (i = 0; i < F->nnum; ++i) *F->num[i].v = clampf(str_float_val(F->num[i].s), F->num[i].lo, F->num[i].hi);
  for (i = 0; i < F->nflag; ++i) *F->flag[i].flags = F->flag[i].on ? *F->flag[i].flags | F->flag[i].bit : *F->flag[i].flags & ~F->flag[i].bit;
}
static int form_hit(struct Panel *p, struct Gad *g) {
  (void)p;
  if (g->type == GD_BUTTON) return g->id;
  if (F->changed) take(), F->changed();
  return 0;
}
int form_run(void) {
  const int y = F->p.h - BTN_H - 4;
  int r, i;
  form_button(2, y, 12, "OK", OK), form_button(F->p.w - 18, y, 16, "Cancel", CANCEL);
  F->p.hit = form_hit;
  r = ui_run(&F->p);
  if (r != CANCEL) take();
  else {
    for (i = F->nold - 1; i >= 0; --i) *F->old[i].v = F->old[i].was;
    for (i = 0; i < F->nnum; ++i) *F->oldf[i].v = F->oldf[i].was;
    for (i = 0; i < F->nflag; ++i) *F->flag[i].flags = F->flag[i].was ? *F->flag[i].flags | F->flag[i].bit : *F->flag[i].flags & ~F->flag[i].bit;
    for (i = 0; i < F->ntext; ++i) str_add(F->text[i].s, F->text[i].was);
  }
  --deep;
  F = deep ? forms[deep - 1] : 0;
  return r == CANCEL ? 0 : r;
}

/* ---- a list ---- */

static struct List list3;
static int list_key3(struct Panel *p, struct Ev *e) { return list_keys(&list3, p, &p->g[0], e); }
int pick_one(const char *title, const char *(*name)(int), int n, int *sel, const char *b1, const char *b2, const char *b3) {
  const int tall = CLAMP(D.h / sy - 70, 64, 150), w = 76;
  struct Gad g[] = {LIST(2, 2, w - 4, tall, &list3), BUTTON(2, tall + 6, 8, "OK", OK), BUTTON(w - 16, tall + 6, 14, "Cancel", CANCEL), BUTTON(11, tall + 6, 12, b1, 3), BUTTON(24, tall + 6, 12, b2, 4), BUTTON(37, tall + 6, w - 54, b3, 5)};
  struct Panel p = {title, w, tall + 22, g, 3 + (b1 != 0) + (b2 != 0) + (b3 != 0), 0, list_key3, 0, 0, 0, 0};
  int r;
  list3.n = n, list3.name = name, list3.pick = 0;
  list3.sel = CLAMP(*sel, 0, MAX(n - 1, 0));
  list3.top = CLAMP(list3.sel - 3, 0, MAX(n - tall / 9, 0));
  r = ui_run(&p);
  *sel = list3.sel;
  return r == CANCEL ? 0 : r;
}

/* ---- colours ---- */

static int col[6]; /* r g b, h s v */
static void col_show(struct Gad *g, struct Rect r) {
  (void)g;
  box(r.x0, r.y0, r.x1, r.y1, (px)(col[0] << 16 | col[1] << 8 | col[2]));
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
}
static int col_hit(struct Panel *p, struct Gad *g) {
  int i, k = -1;
  if (g->type == GD_BUTTON) return g->id;
  for (i = 0; i < 6; ++i)
    if (g->v == &col[i]) k = i;
  if (k < 0) return 0;
  if (k < 3) {
    const int h = col[3];
    to_hsv((u32)(col[0] << 16 | col[1] << 8 | col[2]), &col[3], &col[4], &col[5]);
    if (!col[4]) col[3] = h;
  } else {
    const u32 c = from_hsv(col[3], col[4], col[5]);
    col[0] = (int)(c >> 16 & 255), col[1] = (int)(c >> 8 & 255), col[2] = (int)(c & 255);
  }
  for (i = 0; i < p->n; ++i)
    if (p->g[i].type != GD_BUTTON) gad_draw(p, &p->g[i]);
  return 0;
}
static const u32 swatch[16] = {0xFFFFFF, 0xC0C0C0, 0x808080, 0x202020, 0xE03020, 0xF08020, 0xF0D040, 0x80C030, 0x208040, 0x30B0A0, 0x40A0F0, 0x3050C0, 0x8040C0, 0xE060B0, 0xC08850, 0x704020};
static void sw_show(struct Gad *g, struct Rect r) {
  int i;
  const int w = r.x1 - r.x0;
  (void)g;
  for (i = 0; i < 16; ++i) box(r.x0 + w * i / 16, r.y0, r.x0 + w * (i + 1) / 16, r.y1, swatch[i]);
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
}
static struct Panel *col_panel;
static int sw_hit(struct Gad *g, struct Rect r, struct Ev *e) {
  const int i = CLAMP((e->x - r.x0) * 16 / MAX(r.x1 - r.x0, 1), 0, 15);
  (void)g;
  if (e->type != EV_DOWN) return 0;
  col[0] = (int)(swatch[i] >> 16 & 255), col[1] = (int)(swatch[i] >> 8 & 255), col[2] = (int)(swatch[i] & 255);
  to_hsv(swatch[i], &col[3], &col[4], &col[5]);
  {
    int k;
    for (k = 0; k < col_panel->n; ++k)
      if (col_panel->g[k].type != GD_BUTTON) gad_draw(col_panel, &col_panel->g[k]);
  }
  return 0;
}
int req_colour(const char *title, u32 *rgb) {
  struct Gad g[] = {SLIDER(14, 4, 38, "Red", &col[0], 0, 255), SLIDER(14, 17, 38, "Green", &col[1], 0, 255), SLIDER(14, 30, 38, "Blue", &col[2], 0, 255), SLIDER(14, 46, 38, "Hue", &col[3], 0, 1535), SLIDER(14, 59, 38, "Satur", &col[4], 0, 255),
                    SLIDER(14, 72, 38, "Value", &col[5], 0, 255), CUSTOM(2, 88, 62, 12, 0, sw_show, sw_hit), CUSTOM(18, 104, 24, 12, 0, col_show, 0), OK_CANCEL(66, 104)};
  struct Panel p = {title, 66, 120, g, COUNT(g), col_hit, 0, 0, 0, 0, 0};
  col[0] = (int)(*rgb >> 16 & 255), col[1] = (int)(*rgb >> 8 & 255), col[2] = (int)(*rgb & 255);
  to_hsv(*rgb, &col[3], &col[4], &col[5]);
  col_panel = &p;
  if (ui_run(&p) != OK) return 0;
  *rgb = (u32)(col[0] << 16 | col[1] << 8 | col[2]);
  return 1;
}

/* ---- what an object is ---- */

static const char *mat_name_(int i) { return mats[i].name; }
static const char *const op_names[] = {"all of it", "what all share", "first minus the rest"};
static const char *const light_names[] = {"lamp", "sun", "spot"};
static const char *const map_names[] = {"all over", "flat", "around a tube", "around a ball", "as a disc"};
static const char *const ip_names[] = {"even", "smooth", "in steps"};
static const char *const shrink_names[] = {"in one direction", "to the centre", "to the axis"};

int req_object(struct Obj *o) {
  static char name[24], title[48];
  struct Obj k;
  int kind, op, mat, pivot, morph[3], what, r, y, i, fade;
  static float w[BONE_W];
again:
  k = *o;
  kind = o->kind, op = o->op, mat = CLAMP(o->mat, 0, MAX(nmats - 1, 0)), pivot = o->par[0] == 1, what = (int)o->par[7] ? (int)o->par[7] : 7;
  fade = o->fade * 100 / 255;
  for (i = 0; i < 3; ++i) morph[i] = what >> i & 1;
  str_add(name, o->name);
  str_add(str_add(title, "Object: "), o->type == T_METHOD ? method_names[o->kind % NMETHODS] : type_names[o->type]);
  form(title, 78, 160);
  form_str(12, 4, 40, "Name", name, 24);
  y = 20;
  if (o->type != T_METHOD && o->type != T_KEY && o->type != T_MAP) form_rgb(66, 4, 10, "Colour", &k.rgb);
  if (o->type == T_LEVEL || IS_SOLID(o->type)) {
    form_slide(24, y, 30, "See-through", &fade, 0, 100);
    form_text(66, y + 2, "%"), y += 16;
  }
  switch (o->type) {
    case T_LEVEL: form_cycle(24, y, 48, "What counts", &op, op_names, 3), y += 15, form_check(2, y, "Own pivot, where the cursor is", &pivot), y += 14; break;
    case T_CONE:
    case T_PYRAMID: form_float(38, y, 16, "Size of the top", &k.par[0], 0, 100), y += 15; break;
    case T_HYPER: form_float(38, y, 16, "Width of the waist", &k.par[0], 0, 100), y += 15; break;
    case T_MESH:
      form_flag(2, y, "Smooth curves", &k.flags, F_SPLINE), form_flag(38, y, "Closed across", &k.flags, F_CLOSED_U), y += 13;
      form_flag(2, y, "Rounded shading", &k.flags, F_SMOOTH), form_flag(38, y, "Closed along", &k.flags, F_CLOSED_V), y += 13;
      break;
    case T_TRIS: form_flag(2, y, "Rounded shading", &k.flags, F_SMOOTH), y += 13; break;
    case T_RECT: form_flag(2, y, "Without end", &k.flags, F_INFINITE), y += 13; break;
    case T_CURVE: form_flag(2, y, "Smooth", &k.flags, F_SPLINE), form_flag(38, y, "Closed", &k.flags, F_CLOSED), y += 13; break;
    case T_LIGHT:
      form_cycle(24, y, 30, "Kind", &kind, light_names, 3), y += 15;
      form_float(24, y, 16, "Brightness", &k.par[0], -1000, 10000), form_text(42, y + 2, "%"), y += 15;
      form_float(24, y, 16, "Cone", &k.par[1], 0, 180), form_text(42, y + 2, "degrees (spot)"), y += 15;
      form_float(24, y, 16, "Falls off", &k.par[2], 0, 10000), form_text(42, y + 2, "0: not at all"), y += 15;
      form_flag(2, y, "Flares in the lens", &k.flags, F_FLARE), y += 13;
      break;
    case T_CAMERA:
      form_float(24, y, 16, "Zoom", &k.par[0], 0.05f, 1000), y += 15;
      form_float(24, y, 16, "Tilted by", &k.par[1], -360, 360), form_text(42, y + 2, "degrees"), y += 15;
      form_float(24, y, 16, "Lens opening", &k.par[2], 0, 100), form_text(42, y + 2, "% (focus effect)"), y += 15;
      break;
    case T_MAP:
      form_cycle(24, y, 40, "How", &kind, map_names, 5), y += 15;
      form_text(2, y + 2, "Material"), form_button(24, y, 50, mat < nmats ? mats[mat].name : "-", 10), y += 15;
      form_text(2, y + 2, "For all that is in the same level."), y += 13;
      break;
    case T_METHOD:
      form_float(16, y, 14, "From", &k.par[0], -1e5f, 1e5f), form_float(38, y, 14, "to", &k.par[1], -1e5f, 1e5f), form_text(54, y + 2, "frame"), y += 14;
      form_float(16, y, 14, "Times", &k.par[3], 0, 1000), form_float(52, y, 14, "Starts at", &k.par[2], -1000, 1000), y += 14;
      form_cycle(16, y, 28, "Goes", &k.mat, ip_names, 3), y += 15;
      form_flag(2, y, "Goes on for ever", &k.flags, F_LOOP), form_flag(40, y, "Adds up", &k.flags, F_SUM), y += 13;
      if (o->kind == ME_PATH) form_flag(2, y, "Turns along the path", &k.flags, F_FOLLOW), y += 13;
      if (o->kind == ME_GROUND) form_flag(2, y, "Tilts with the ground", &k.flags, F_FOLLOW), y += 13;
      if (o->kind == ME_TURN) form_float(16, y, 14, "Turns", &k.par[4], -1000, 1000), y += 14;
      if (o->kind == ME_TIME) form_float(28, y, 14, "Inner time", &k.par[5], -1e5f, 1e5f), form_float(50, y, 14, "to", &k.par[6], -1e5f, 1e5f), y += 14;
      if (o->kind == ME_SHRINK) kind = (int)o->par[4], form_cycle(16, y, 44, "How", &kind, shrink_names, 3), y += 14;
      if (o->kind == ME_MORPH) form_check(2, y, "Shape", &morph[0]), form_check(24, y, "Colour", &morph[1]), form_check(46, y, "See-through", &morph[2]), y += 13;
      break;
    case T_KEY: {
      float *const v = flat(&k.m);
      form_float(28, y, 14, "Frame", &k.par[0], -1e5f, 1e5f), y += 14;
      for (i = 0; i < 4; ++i, y += 14) {
        static const char *const names[4] = {"Place", "Turn", "Size", "Skew"};
        form_float(16, y, 18, names[i], &v[i * 3], -1e6f, 1e6f), form_float(36, y, 18, 0, &v[i * 3 + 1], -1e6f, 1e6f), form_float(56, y, 18, 0, &v[i * 3 + 2], -1e6f, 1e6f);
      }
      break;
    }
    case T_BONES: {
      int at = 0;
      for (i = 0; i < o->nu; ++i)
        if (o->mark[i]) at = i;
      for (i = 0; i < BONE_W; ++i) w[i] = o->nu ? o->w[at * BONE_W + i] : 0;
      form_text(2, y + 2, "For the joints that are selected, or all:"), y += 13;
      form_float(40, y, 14, "How close it holds", &w[0], 0.1f, 20), y += 14;
      form_float(40, y, 14, "Bends from", &w[1], -180, 180), form_float(60, y, 14, "to", &w[2], -180, 180), y += 14;
      form_float(40, y, 14, "Stiff (0..1)", &w[5], 0, 1), y += 14;
      break;
    }
    default: break;
  }
  if (o->type != T_KEY && o->type != T_METHOD) {
    form_flag(2, y, "Hidden here", &k.flags, F_HIDE), form_flag(38, y, "Not in pictures", &k.flags, F_GHOST), y += 13;
    if (o->type == T_LEVEL || IS_SOLID(o->type)) form_flag(2, y, "As a box here", &k.flags, F_BOUNDS), form_flag(38, y, "No shadow", &k.flags, F_NOSHADOW), y += 13;
  } else if (o->type == T_METHOD) form_flag(40, o->kind == ME_TURN || o->kind == ME_TIME || o->kind == ME_SHRINK || o->kind == ME_MORPH ? y : y - 13 * (o->kind == ME_PATH || o->kind == ME_GROUND), "Switched off", &k.flags, F_HIDE), y += 13;
  F->p.h = y + 20;
  r = form_run();
  if (!r) return 0;
  undo_mark();
  obj_rename(o, name);
  o->flags = k.flags, o->rgb = k.rgb & RGB_MASK, o->fade = (fade * 255 + 50) / 100;
  for (i = 0; i < 8; ++i) o->par[i] = k.par[i];
  if (o->type == T_LIGHT || o->type == T_MAP) o->kind = (u8)kind;
  if (o->type == T_LEVEL) {
    o->op = (u8)op;
    if (pivot && o->par[0] != 1) {
      struct M back;
      const struct V c = minv(&o->by, &back) ? point(&back, cur) : cur;
      o->m.a[0][3] = c.x, o->m.a[1][3] = c.y, o->m.a[2][3] = c.z;
    }
    o->par[0] = (float)pivot;
  }
  if (o->type == T_METHOD) {
    o->mat = k.mat;
    if (o->kind == ME_MORPH) o->par[7] = (float)(morph[0] | morph[1] << 1 | morph[2] << 2);
    if (o->kind == ME_SHRINK) o->par[4] = (float)kind;
  }
  if (o->type == T_KEY) o->m = k.m;
  if (o->type == T_BONES) {
    int any = 0, j;
    for (i = 0; i < o->nu; ++i) any |= o->mark[i];
    for (i = 0; i < o->nu; ++i)
      if (o->mark[i] || !any)
        for (j = 0; j < BONE_W; ++j) o->w[i * BONE_W + j] = w[j];
  }
  if (r == 10) { /* another material */
    i = mat;
    if (pick_one("Material", mat_name_, nmats, &i, 0, 0, 0)) {
      o->mat = i;
      obj_rename(o, mats[i].name);
    }
    goto again;
  }
  return 1;
}

int req_place(struct V *move, struct V *turn_, struct V *size, int *about) {
  form("Move, Turn, Size", 82, 84);
  form_text(22, 3, "x"), form_text(41, 3, "y"), form_text(60, 3, "z");
  form_vec(20, 13, "Move", move), form_vec(20, 27, "Turn", turn_), form_vec(20, 41, "Size", size);
  form_check(2, 54, "About the cursor, not its own middle", about);
  return form_run() == OK;
}

/* ---- materials ---- */

static struct Obj *ball_world;
static int ball_y, ball_step, ball_open, ball_w, ball_h;
static struct Rect ball_r;
static struct Mat *ball_mat;

static struct Obj *ball_scene(void) { /* a ball on a chequered floor */
  struct Obj *w = obj_new(T_LEVEL, 0), *l = obj_new(T_LEVEL, 0), *b = obj_new(T_BALL, 0), *m = obj_new(T_MAP, 0), *f = obj_new(T_RECT, 0), *l2 = obj_new(T_LEVEL, 0), *k = obj_new(T_MAP, 0), *s = obj_new(T_LIGHT, 0);
  int i;
  if (!w || !l || !b || !m || !f || !l2 || !k || !s || !obj_points(s, 2, 1)) {
    obj_free(w), obj_free(l), obj_free(b), obj_free(m), obj_free(f), obj_free(l2), obj_free(k), obj_free(s);
    return 0;
  }
  for (i = 0; i < nmats && mats[i].col != HC_CHECK; ++i) {}
  m->kind = *ball_mat->file ? MAP_BALL : MAP_ALL, m->mat = (int)(ball_mat - mats), b->rgb = 0xC05040;
  m->m = mturn(v3(0, 0, 0), v3(1, 0, 0), -PI / 2);
  k->kind = MAP_ALL, k->mat = MIN(i, nmats - 1);
  f->m = maxes(v3(0, -1, 0), v3(6, 0, 0), v3(0, 0, -6), v3(0, 1, 0)), f->rgb = 0xC8C8C0;
  s->kind = L_FAR, s->p[0] = v3(-4, 6, 5), s->par[0] = 90, s->rgb = 0xFFFFFF;
  obj_add(l, m), obj_add(l, b), obj_add(l2, k), obj_add(l2, f), obj_add(w, s), obj_add(w, l), obj_add(w, l2);
  return w;
}
static void ball_stop(void) {
  if (ball_open) trace_end();
  ball_open = 0;
  obj_free(ball_world), ball_world = 0;
}
static void ball_again(void) {
  struct Obj *const was = world;
  const struct Render r = R;
  ball_stop();
  ball_world = ball_scene();
  if (!ball_world) return;
  world = ball_world;
  scene_eval(0);
  world = was;
  R.depth = MIN(R.depth, 4), R.back = BG_FADE, R.sky = 0x5080C0, R.ground = 0xB0A898, R.fog = 0, R.ambient = 25, R.mode = RM_NORMAL;
  ball_open = trace_begin(ball_world) == 0;
  R = r;
  ball_y = 0, ball_step = 8;
}
static void ball_show(struct Gad *g, struct Rect r) {
  (void)g;
  ball_r = r;
  ball_r.x0 += sx, ball_r.x1 -= sx, ball_r.y0 += sy, ball_r.y1 -= sy;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_DARK]);
  ball_y = 0, ball_step = 8;
}
static int ball_tick(struct Gad *g, struct Rect r, struct Ev *e) { /* a few rows each time, finer and finer */
  const u32 began = sys_ticks();
  const struct Render keep = R;
  (void)g, (void)r;
  ball_w = ball_r.x1 - ball_r.x0, ball_h = ball_r.y1 - ball_r.y0;
  if (e->type != EV_TICK || !ball_open || !ball_step || ball_w < 8 || ball_h < 8) return 0;
  {
    struct Eye eye;
    eye.o = v3(0.4f, 1.4f, 4.6f), eye.z = unit(v3(-0.085f, -0.31f, -1)), eye.x = unit(vcross(eye.z, v3(0, 1, 0))), eye.y = vcross(eye.x, eye.z);
    eye.k = 0.33f, eye.aperture = 0, eye.focus = 1, eye.flat = 0;
    R.depth = MIN(R.depth, 4), R.back = BG_FADE, R.sky = 0x5080C0, R.ground = 0xB0A898, R.fog = 0, R.ambient = 25, R.mode = RM_NORMAL;
    {
      const float aspect = (float)(ball_h * D.ay) / (float)(ball_w * D.ax);
      if (aspect > 1) eye.k /= 1;
      else eye.k /= aspect;
      trace_eye(&eye, ball_w, ball_h, aspect);
    }
    do {
      int x;
      trace_row(ball_y, 0, ball_w, ball_step);
      for (x = 0; x < ball_w; x += ball_step) {
        struct Shot s;
        u32 c;
        trace_pixel((float)x + (float)ball_step * 0.5f, (float)ball_y + (float)ball_step * 0.5f, &s);
        c = (u32)(clampf(s.r, 0, 1) * 255) << 16 | (u32)(clampf(s.g, 0, 1) * 255) << 8 | (u32)(clampf(s.b, 0, 1) * 255);
        box(ball_r.x0 + x, ball_r.y0 + ball_y, MIN(ball_r.x0 + x + ball_step, ball_r.x1), MIN(ball_r.y0 + ball_y + ball_step, ball_r.y1), c);
      }
      ball_y += ball_step;
      if (ball_y >= ball_h) ball_y = 0, ball_step = ball_step == 1 ? 0 : ball_step == 2 ? 1 : ball_step / 2;
    } while (ball_step && sys_ticks() - began < 6);
  }
  R = keep;
  return 0;
}

/* ---- the library ---- */

static struct List groups_l, names_l;
static int lib_g, lib_i, lib_side; /* lib_side: 0 the groups, 1 the names have the arrow keys */
static struct Panel *lib_panel;
static const char *lib_name_(int i) { return lib_name(lib_g, i); }
static int lib_try(void) { /* the one that is chosen, on the ball */
  lib_i = names_l.sel;
  lib_get(lib_g, lib_i, &mats[MAT_TRY]);
  ball_again();
  return 0;
}
static int lib_pick_group(void) {
  lib_g = groups_l.sel, lib_side = 0;
  names_l.n = lib_count(lib_g), names_l.sel = names_l.top = 0;
  gad_draw(lib_panel, &lib_panel->g[1]);
  return lib_try();
}
static int lib_pick_name(void) { return lib_side = 1, lib_try(); }
static int lib_key(struct Panel *p, struct Ev *e) {
  const int side = lib_side;
  if (e->key == KEY_LEFT || e->key == KEY_RIGHT) return lib_side = e->key == KEY_RIGHT, 0;
  if (IS_WHEEL(e->key)) {
    const struct Rect r = gad_rect(p, &p->g[0]);
    return list_keys(e->x < r.x1 ? &groups_l : &names_l, p, &p->g[e->x < r.x1 ? 0 : 1], e);
  }
  return list_keys(side ? &names_l : &groups_l, p, &p->g[side], e);
}
/* texture: only for the patterns. Returns 0, or 1 lay it on, 3 take it along, 4 only its texture, for the material that is chosen in the scene */
static int lib_run(int texture) {
  const int tall = CLAMP(D.h / sy - 70, 64, 150), big = D.w >= 132 * 4 * sx; /* or it is a narrow display */
  const int gw = big ? 40 : 22, nw = big ? 42 : 26, bw = big ? 40 : 26, wide = gw + nw + bw + 8;
  struct Gad g[] = {LIST(2, 2, gw, tall, &groups_l), LIST(gw + 4, 2, nw, tall, &names_l), CUSTOM(gw + nw + 6, 2, bw, MIN(tall, big ? 110 : 80), 0, ball_show, ball_tick), BUTTON(2, tall + 6, big ? 20 : 16, texture ? "Take" : "Lay on", OK),
                    BUTTON(wide - 20, tall + 6, 18, "Cancel", CANCEL), BUTTON(big ? 24 : 19, tall + 6, big ? 32 : 18, big ? "To the scene" : "Scene", 3), BUTTON(big ? 58 : 38, tall + 6, big ? 40 : 20, big ? "Only its texture" : "Texture", 4)};
  struct Panel p = {texture ? "Textures" : "Materials and Textures", wide, tall + 22, g, texture ? 5 : 7, 0, lib_key, 0, 0, 0, 0};
  const struct List none = {0, 0, 0, 0, 0};
  int res;
  groups_l = names_l = none;
  groups_l.n = lib_groups(), groups_l.name = lib_group, groups_l.pick = lib_pick_group, groups_l.sel = lib_g, groups_l.top = CLAMP(lib_g - 3, 0, MAX(groups_l.n - tall / 9, 0));
  names_l.n = lib_count(lib_g), names_l.name = lib_name_, names_l.pick = lib_pick_name, names_l.sel = lib_i, names_l.top = CLAMP(lib_i - 3, 0, MAX(names_l.n - tall / 9, 0));
  lib_panel = &p, lib_side = 1;
  ball_mat = &mats[MAT_TRY];
  lib_try();
  res = ui_run(&p);
  ball_stop();
  return res == CANCEL ? 0 : res;
}
int req_library(void) { /* 1: lay mat_now on the selection */
  const int res = lib_run(0);
  int k;
  if (!res) return 0;
  if (res == 4) {
    mat_texture(&mats[mat_now], &mats[MAT_TRY]), ++scene_changed;
    return 0;
  }
  k = mat_use(&mats[MAT_TRY]);
  if (k < 0) return ui_tell("There is no room for more materials.\nForget those that are not used."), 0;
  mat_now = k, ++scene_changed;
  return res == OK;
}

static void mat_edit(int i) {
  struct Mat *m = &mats[i];
  const struct Mat was = *m;
  int page = 0, r;
  ball_mat = m;
  for (;;) {
    ball_again();
    form(page ? "Material: Patterns and Texture" : "Material: Surface", 80, page ? 166 : 160);
    if (!page) {
      form_str(20, 3, 28, "Name", m->name, 24);
      form_slide(20, 17, 18, "Highlight", &m->shine, 0, 100);
      form_slide(20, 30, 18, "Sharp", &m->spec, 0, 100);
      form_slide(20, 43, 18, "Mirror", &m->mirror, 0, 100);
      form_slide(20, 56, 18, "Clear", &m->clear, 0, 100);
      form_slide(20, 69, 18, "Refraction", &m->bend, 50, 300);
      form_slide(20, 82, 18, "Murky", &m->fog, 0, 100);
      form_slide(20, 95, 18, "Bumps", &m->bump, -100, 100);
      form_slide(20, 108, 18, "Glow size", &m->glow, 0, 100);
      form_slide(20, 121, 18, "Glow", &m->glow_b, 0, 100);
      form_flag(52, 3, "its own colour", &m->flags, MF_BASE), form_rgb(68, 15, 10, 0, &m->base);
      form_custom(50, 29, 28, 100, ball_show, ball_tick);
      form_button(30, 144, 24, "Patterns...", 10);
    } else {
      form_cycle(14, 3, 24, "Colour", &m->col, hc_names, NHC), form_float(40, 3, 12, 0, &m->ca, -1000, 1000), form_float(53, 3, 12, 0, &m->cb, -1000, 1000), form_rgb(67, 3, 11, 0, &m->rgb), form_rgb(67, 17, 11, 0, &m->rgb3);
      form_cycle(14, 17, 24, "Bumps", &m->bum, hb_names, NHB), form_float(40, 17, 12, 0, &m->ba, -1000, 1000), form_float(53, 17, 12, 0, &m->bb, -1000, 1000);
      form_cycle(14, 31, 24, "Where", &m->sco, hs_names, NHS), form_float(40, 31, 12, 0, &m->sa, -1000, 1000), form_float(53, 31, 12, 0, &m->sb, -1000, 1000);
      form_str(14, 48, 50, "Picture", m->file, PATH), form_button(66, 48, 12, "Get", 11);
      form_float(18, 62, 12, "Repeat", &m->freq_x, -1000, 1000), form_float(31, 62, 12, 0, &m->freq_y, -1000, 1000);
      form_slide(20, 76, 12, "Soft edge", &m->edge, 0, 50);
      form_flag(2, 90, "gives the colour", &m->flags, MF_COLOUR), form_flag(2, 101, "gives the bumps", &m->flags, MF_BUMP);
      form_flag(2, 112, "as a reflection", &m->flags, MF_ENV), form_flag(2, 123, "without end", &m->flags, MF_TILE);
      form_flag(2, 134, "one colour cut out", &m->flags, MF_CLIP), form_rgb(42, 133, 7, 0, &m->cut);
      form_flag(44, 112, "box", &m->flags, MF_BOX);
      form_flag(44, 90, "alone", &m->flags, MF_ALONE), form_flag(44, 101, "unshaded", &m->flags, MF_FLAT);
      form_custom(66, 64, 12, 66, ball_show, ball_tick);
      form_button(20, 150, 18, "Surface...", 10), form_button(40, 150, 18, "Library...", 12);
    }
    F->changed = ball_again;
    {
      const struct Mat before = *m;
      r = form_run();
      if (!r) *m = was;
      else if (r == 11) {
        char name[PATH];
        str_add(name, m->file);
        if (ui_file("Picture for the Texture", "Load", name, 1, 0)) {
          const char *e;
          str_add(m->file, name);
          sys_pointer(PTR_BUSY);
          if (tex_get(name, &e) < 0) ui_tell(e), *m = before;
          else if (!(m->flags & (MF_COLOUR | MF_BUMP | MF_ENV))) m->flags |= MF_COLOUR;
        }
      } else if (r == 12) {
        if (lib_run(1)) mat_texture(m, &mats[MAT_TRY]);
        ball_mat = m;
      } else if (r == 10) page = !page;
    }
    m->name[23] = 0;
    if (!*m->name) str_add(m->name, "Unnamed");
    if (r != 10 && r != 11 && r != 12) break;
  }
  ball_stop();
  ++scene_changed;
}
int req_materials(void) {
  for (;;) {
    const int r = pick_one("Materials of the Scene", mat_name_, nmats, &mat_now, "Edit", "Copy", "Library...");
    if (r == 3) mat_edit(mat_now);
    else if (r == 4) {
      struct Mat m = mats[mat_now];
      const int n = str_len(m.name);
      int k;
      str_add(m.name + MIN(n, 18), " 2");
      if ((k = mat_add(&m)) < 0) ui_tell("There is no room for more materials.");
      else mat_edit(mat_now = k);
    } else if (r == 5) {
      if (req_library()) return 1;
    } else return r == OK;
  }
}

/* ---- pictures ---- */

static const char *const mode_names3[] = {"wire", "solid, quick", "traced, no lamps", "traced, no shadows", "traced"};
static const char *const aa_names[] = {"none", "2 x 2", "3 x 3", "4 x 4"};
static const char *const step_names[] = {"every pixel", "blocks of 2", "blocks of 4", "blocks of 8"};
static const char *const back_names[] = {"one colour", "sky and ground", "picture", "picture around"};

int req_render(void) {
  int aa = CLAMP(R.aa, 1, 4) - 1, step = R.step >= 8 ? 3 : R.step >= 4 ? 2 : R.step >= 2 ? 1 : 0, all = R.super > 1;
  form("Picture", 82, 152);
  form_cycle(24, 3, 46, "Quality", &R.mode, mode_names3, 5);
  form_cycle(24, 17, 46, "Rays", &step, step_names, 4);
  form_cycle(24, 31, 24, "Soft edges", &aa, aa_names, 4), form_check(52, 32, "everywhere", &all);
  form_int(24, 45, 12, "from contrast", &R.limit, 1, 255);
  form_int(24, 62, 12, "Width", &R.w, 0, 4096), form_int(50, 62, 12, "Height", &R.h, 0, 4096);
  form_text(2, 76, "0: as the output display");
  form_int(24, 88, 12, "Pixel shape", &R.ax, 0, 100), form_int(50, 88, 12, "to", &R.ay, 0, 100), form_text(64, 90, "0: auto");
  form_slide(24, 103, 24, "Bounces", &R.depth, 0, 16);
  form_slide(24, 117, 24, "Ambient", &R.ambient, 0, 100);
  form_slide(24, 131, 24, "Gamma x 10", &R.gamma, 5, 30);
  F->p.h = 164;
  if (!form_run()) return 0;
  R.aa = aa + 1, R.step = 1 << step, R.super = all && aa ? aa + 1 : 1;
  if (!R.w != !R.h) R.w = R.h = 0;
  if (R.w) R.w = MAX(R.w, 16), R.h = MAX(R.h, 16);
  return 1;
}
int req_effects3(void) {
  form("Effects", 76, 142);
  form_check(2, 3, "Things glow", &R.glow), form_check(38, 3, "Lamps flare", &R.flare);
  form_check(2, 16, "Lens (slow)", &R.focus), form_check(38, 16, "Two fields", &R.fields);
  form_slide(28, 31, 30, "Blur by depth", &R.blur, 0, 100);
  form_check(2, 49, "Fog", &R.fog), form_rgb(40, 48, 12, "Colour", &R.fog_rgb);
  form_int(28, 62, 14, "from", &R.fog_from, 0, 1000000), form_int(50, 62, 14, "to", &R.fog_to, 0, 1000000);
  form_text(2, 80, "Lens: the opening is in the camera."), form_text(2, 91, "Two fields: half a frame apart,"), form_text(2, 102, "for interlaced displays.");
  return form_run() == OK;
}
int req_background(void) {
  for (;;) {
    int r;
    form("Background", 78, 84);
    form_cycle(18, 3, 40, "Kind", &R.back, back_names, 4);
    form_rgb(18, 18, 14, "Sky", &R.sky), form_rgb(50, 18, 14, "Ground", &R.ground);
    form_str(18, 33, 44, "Picture", R.backdrop, PATH), form_button(64, 33, 12, "Get", 10);
    form_str(18, 47, 44, "Around", R.around, PATH), form_button(64, 47, 12, "Get", 11);
    r = form_run();
    if (r != 10 && r != 11) return r == OK;
    if (ui_file(r == 10 ? "Picture behind Everything" : "Picture around the Scene", "Load", r == 10 ? R.backdrop : R.around, 1, 0)) R.back = r == 10 ? BG_PICTURE : BG_AROUND;
  }
}

/* ---- keys and time ---- */

static struct Obj *key_list[200];
static int nkeys;
static const char *key_name(int i) {
  static char b[80];
  const struct Obj *k = key_list[i];
  char *p = str_add(b, "frame ");
  p = str_float(p, k->par[0], 1);
  p = str_add(p, "  ");
  if (k->type == T_KEY) {
    const float *v = flat((struct M *)&k->m);
    int j;
    for (j = 0; j < 6; ++j) {
      if (j == 3) p = str_add(p, "| ");
      p = str_float(p, v[j], j < 3 ? 2 : 0), p = str_add(p, " ");
    }
  } else str_add(p, k->name);
  return b;
}
int req_keys(struct Obj *me) {
  int changed_ = 0, sel = 0;
  for (;;) {
    struct Obj *c;
    int i, j, r, first = 1;
    nkeys = 0;
    for (c = me->sub; c && nkeys < COUNT(key_list); c = c->next) {
      if (c->type == T_BONES && first) { /* as it is at rest */
        first = 0;
        continue;
      }
      if (c->type == T_KEY || c->type == T_BONES) key_list[nkeys++] = c;
    }
    for (i = 1; i < nkeys; ++i) /* by time */
      for (j = i; j && key_list[j]->par[0] < key_list[j - 1]->par[0]; --j) c = key_list[j], key_list[j] = key_list[j - 1], key_list[j - 1] = c;
    r = pick_one("Keys", key_name, nkeys, &sel, "Edit", "Copy", "Delete");
    if (!r || r == OK) return changed_;
    if (!nkeys) continue;
    sel = CLAMP(sel, 0, nkeys - 1);
    c = key_list[sel];
    if (r == 3 && c->type == T_KEY) changed_ |= req_object(c);
    else if (r == 3 || r == 4) {
      int at = (int)(c->par[0] + (r == 4 ? 10 : 0));
      if (!ui_number(r == 4 ? "Copy of the Key" : "Key", "Frame", &at, -99999, 99999)) continue;
      undo_mark();
      if (r == 4) {
        struct Obj *k = obj_copy(c);
        if (!k) continue;
        obj_add(me, k), c = k;
      }
      c->par[0] = (float)at, changed_ = 1;
    } else if (r == 5) undo_mark(), obj_out(c), obj_free(c), changed_ = 1;
  }
}
int req_time(void) {
  int at = (int)now3;
  form("Time", 60, 62);
  form_int(34, 3, 14, "Frames", &frames3, 1, 9999), form_int(34, 17, 14, "in a second", &fps3, 1, 60), form_int(34, 31, 14, "Now at", &at, 0, 9999);
  if (!form_run()) return 0;
  now3 = (float)MIN(at, frames3);
  return 1;
}

/* ---- numbers for the tools ---- */

struct Numbers N = {5, 5, 12, 360, 3, 2, 1, 3, 0.2f};
int req_numbers(void) {
  form("Numbers for the Tools", 84, 124);
  form_int(40, 3, 12, "Mesh: points across", &N.nu, 2, 64), form_int(62, 3, 12, "along", &N.nv, 2, 64);
  form_check(40, 17, "with smooth curves", &N.spline);
  form_int(40, 31, 12, "Around, for lathe", &N.around, 3, 64), form_int(62, 31, 12, "angle", &N.lathe, 1, 360);
  form_float(40, 45, 12, "Helix: turns", &N.turns, 0.1f, 50);
  form_float(40, 59, 12, "Magnet: radius", &N.radius, 0.001f, 1e6f);
  form_float(40, 76, 12, "Rounding: radius", &N.corner, 0.0001f, 1e6f), form_int(62, 76, 12, "steps", &N.round_, 1, 16);
  return form_run() == OK;
}
int req_land(void) {
  form("Landscape", 64, 92);
  form_int(34, 3, 14, "Number", &land.seed, 0, 99999), form_int(34, 17, 14, "Points", &land.size, 4, 128);
  form_float(34, 31, 14, "Height", &land.height, 0, 100), form_float(34, 45, 14, "Roughness", &land.rough, 0, 2), form_float(34, 59, 14, "Water level", &land.water, -100, 100);
  return form_run() == OK;
}
int req_tree(void) {
  form("Tree", 72, 92);
  form_int(26, 3, 12, "Number", &tree.seed, 0, 99999);
  form_int(26, 17, 12, "Generations", &tree.levels, 1, 7), form_int(56, 17, 12, "Twigs", &tree.twigs, 1, 6);
  form_float(26, 31, 12, "Shorter", &tree.shrink, 0.1f, 0.95f), form_float(56, 31, 12, "Thinner", &tree.thin, 0.1f, 0.95f);
  form_float(26, 45, 12, "Angle", &tree.angle, 0, 120), form_float(56, 45, 12, "Chance", &tree.bend, 0, 60);
  form_text(2, 61, "The selected object is the leaf.");
  return form_run() == OK;
}
int req_cursor(void) {
  form("Cursor", 78, 34);
  form_vec(20, 3, "x y z", &cur);
  return form_run() == OK;
}
int req_grid3(void) {
  form("Grid", 56, 50);
  form_float(24, 3, 16, "Size", &grid_size, 0.0001f, 1e5f);
  form_check(2, 18, "Shown", &grid_on), form_check(24, 18, "Points stick", &snap_on);
  return form_run() == OK;
}
int req_frames(const char *title, int *from, int *to) {
  form(title, 52, 48);
  form_int(24, 3, 14, "From frame", from, 0, 9999), form_int(24, 17, 14, "to", to, 0, 9999);
  if (!form_run()) return 0;
  if (*from > *to) {
    const int t = *from;
    *from = *to, *to = t;
  }
  return 1;
}
int req_anim_format(int *f) {
  struct Gad g[] = {TEXT(2, 4, "NyxAnim, for NyxPlay and NyxPaint:"), RADIO(4, 15, "for the output display", f, SA_NYX), RADIO(4, 26, "in 24 bits", f, SA_NYX24), TEXT(2, 40, "IFF ANIM, as other programs use:"),
                    RADIO(4, 51, "HAM8", f, SA_HAM8), RADIO(24, 51, "HAM6", f, SA_HAM6), RADIO(44, 51, "24 bits", f, SA_ANIM), OK_CANCEL(74, 68)};
  struct Panel p = {"Save Animation", 74, 84, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  return ui_run(&p) == OK;
}
void req_about3(void) {
  char b[300], *p = str_add(b, version);
  p = str_add(p, "\nmodelling, animation and ray tracing\n\nObjects: ");
  p = str_add(str_num(p, obj_count()), "   Materials: ");
  p = str_add(str_num(p, nmats), "\nChip: ");
  p = str_add(str_num(p, (int)mem_free(0)), " KB  Fast: ");
  p = str_add(str_num(p, (int)(mem_free(1) / 1024)), " MB\nAbove 4 GB: ");
  p = str_add(str_num(p, (int)(mem_free(2) / 1024)), " MB\n");
  str_add(p, has64 ? "The 68060-64 helps." : "No 64-bit extensions.");
  ui_tell(b);
}
