/* Lists, and the requester for the screen format: for every program here that opens a display. */
#include "app.h"

/* ---- a list to choose from ---- */

void list_show(struct Gad *g, struct Rect r) {
  struct List *l = (struct List *)(void *)g->v;
  const int row = 9 * sy, n = (r.y1 - r.y0 - 2 * sy) / row;
  int i;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_LIGHT]);
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
  for (i = 0; i < n && l->top + i < l->n; ++i) {
    const int y = r.y0 + sy + i * row, on = l->top + i == l->sel;
    if (on) box(r.x0 + sx, y, r.x1 - sx * 7, y + row, pens[PEN_ACC]);
    text_fit(r.x0 + 4 * sx, y, l->name(l->top + i), on ? PEN_LIGHT : PEN_DARK, (r.x1 - r.x0) / FW - 2);
  }
  {
    const int x = r.x1 - 6 * sx, h = r.y1 - r.y0 - 2 * sy, m = MAX(l->n, 1), a = l->top * h / m, b = MIN(l->top + n, m) * h / m;
    box(x, r.y0 + sy, r.x1 - sx, r.y1 - sy, pens[PEN_MID]);
    box(x + sx, r.y0 + sy + a, r.x1 - 2 * sx, r.y0 + sy + MAX(b, a + 3 * sy), pens[PEN_ACC]);
  }
}

int list_click(struct Gad *g, struct Rect r, struct Ev *e) {
  struct List *l = (struct List *)(void *)g->v;
  const int n = (r.y1 - r.y0 - 2 * sy) / (9 * sy);
  static u32 last;
  int i;
  if (e->type != EV_DOWN) return 0;
  if (e->x >= r.x1 - 6 * sx) {
    struct Ev m = *e;
    do {
      if (m.type == EV_MOVE || m.type == EV_DOWN) {
        l->top = CLAMP((m.y - r.y0) * l->n / MAX(r.y1 - r.y0, 1) - n / 2, 0, MAX(l->n - n, 0));
        list_show(g, r);
        flush();
      }
      while (!sys_event(&m, 1)) {}
    } while (m.type != EV_UP);
    return 0;
  }
  i = (e->y - r.y0 - sy) / (9 * sy) + l->top;
  if (i < 0 || i >= l->n) return 0;
  if (i == l->sel && sys_ticks() - last < 30) return OK;
  last = sys_ticks();
  l->sel = i;
  list_show(g, r);
  return l->pick ? l->pick() : 0;
}

int list_keys(struct List *l, struct Panel *p, struct Gad *g, struct Ev *e) { /* -1: not for the list */
  const struct Rect r = gad_rect(p, g);
  const int n = (r.y1 - r.y0 - 2 * sy) / (9 * sy);
  if (IS_WHEEL(e->key)) { /* only looks */
    l->top = CLAMP(l->top + (e->key == KEY_WHEEL_UP ? -3 : 3), 0, MAX(l->n - n, 0));
    list_show(g, r);
    return 0;
  }
  if (e->key == KEY_UP) l->sel = MAX(l->sel - 1, 0);
  else if (e->key == KEY_DOWN) l->sel = MIN(l->sel + 1, l->n - 1);
  else return -1;
  if (l->sel < l->top) l->top = l->sel;
  if (l->sel >= l->top + n) l->top = l->sel - n + 1;
  list_show(g, r);
  return l->pick ? l->pick() : 0;
}

/* ---- screen format ---- */

struct Mode modes[MAXMODES], mode_now, want_mode;
int nmodes, want_w, want_h, want_depth, want_rgb, want_keep = 1, want_page = 1;
static int over;
static struct Panel *format_panel;
static struct List mode_list;
static char about_mode[64];

int colours_of(int kind, int depth) {
  return kind == K_HAM6 ? 16 : kind == K_HAM8 || kind == K_EHB ? 64 : kind == K_PLANAR ? 1 << MIN(depth, 8) : 256;
}

static const char *mode_name(int i) { return modes[i].name; }

static void describe(void) {
  const struct Mode *m = &modes[mode_list.sel];
  char *p = str_num(about_mode, over ? m->ow : m->w);
  p = str_num(str_add(p, " x "), over ? m->oh : m->h);
  p = str_add(p, ", ");
  if (m->kind == K_HAM6) str_add(p, "4096 colours");
  else if (m->kind == K_HAM8) str_add(p, "262144 colours");
  else if (m->kind == K_RGB16) str_add(p, "32768 colours");
  else if (m->kind == K_HAM10 || m->kind == K_RGB24) str_add(p, "16 million");
  else str_add(str_num(p, colours_of(m->kind, MIN(want_depth, m->depth))), " colours");
}
static int format_pick(void) {
  const struct Mode *m = &modes[mode_list.sel];
  if (KIND_IS_RGB(m->kind)) want_rgb = 1;
  describe();
  ui_redraw(format_panel);
  return 0;
}

/* The long list has buttons to its parts. */
enum { TO_PAL = 10, TO_NTSC, TO_NYX, TO_OTHER };
static int part_of(const struct Mode *m) { /* "PAL ...", "NTSC ...", "Nyx ..." or another monitor */
  return m->name[0] == 'P' ? TO_PAL : m->name[0] != 'N' ? TO_OTHER : m->name[1] == 'T' ? TO_NTSC : TO_NYX;
}
static int format_hit(struct Panel *p, struct Gad *g) {
  const struct Mode *m = &modes[mode_list.sel];
  if (g->type == GD_BUTTON && g->id >= TO_PAL) {
    int i;
    for (i = 0; i < nmodes && part_of(&modes[i]) != g->id; ++i) {}
    if (i < nmodes) {
      mode_list.sel = mode_list.top = i;
      return format_pick();
    }
    return 0;
  }
  if (g->v == &want_rgb && (m->kind == K_HAM6 || m->kind == K_HAM8 || m->kind == K_HAM10)) want_rgb = 1; /* there is no other way */
  if (g->type == GD_BUTTON) return g->id;
  want_depth = CLAMP(want_depth, 1, 8);
  describe();
  ui_redraw(p);
  return 0;
}
static int format_key(struct Panel *p, struct Ev *e) { return list_keys(&mode_list, p, &p->g[0], e); }

int req_format(const char *title, int page) { /* page: there is one that can change as well */
  const int tall = CLAMP(D.h / sy - 134, 55, 190), y = tall + 18;
  struct Gad g[] = {
      LIST(2, 16, 76, tall, &mode_list),
      BUTTON(2, 2, 16, "PAL", TO_PAL),
      BUTTON(20, 2, 16, "NTSC", TO_NTSC),
      BUTTON(38, 2, 16, "Nyx", TO_NYX),
      BUTTON(56, 2, 22, "Others", TO_OTHER),
      {GD_TEXT, 2, y, 76, 8, 0, 0, 0, 0, 0, about_mode, 0, 0},
      SLIDER(14, y + 11, 44, "Planes", &want_depth, 1, 8),
      CHECKBOX(2, y + 26, "Overscan", &over),
      BUTTON(2, y + (page ? 52 : 40), 14, "OK", OK),
      BUTTON(62, y + (page ? 52 : 40), 16, "Cancel", CANCEL),
      CHECKBOX(38, y + 26, "24-bit page", &want_rgb),
      CHECKBOX(2, y + 38, "Keep the picture", &want_keep),
      CHECKBOX(38 + 4, y + 38, "Fit page to it", &want_page),
  };
  struct Panel p = {title, 80, y + (page ? 68 : 56), g, page ? COUNT(g) : COUNT(g) - 3, format_hit, format_key, 0, 0, 0, 0};
  int i;
  mode_list.n = nmodes;
  mode_list.name = mode_name;
  mode_list.pick = format_pick;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].id == mode_now.id && modes[i].kind == mode_now.kind && modes[i].w == mode_now.w && modes[i].h == mode_now.h) mode_list.sel = i;
  mode_list.top = CLAMP(mode_list.sel - 3, 0, MAX(nmodes - tall / 9, 0));
  want_rgb = P.rgb;
  want_depth = MIN(D.depth, 8);
  format_panel = &p;
  describe();
  if (ui_run(&p) != OK) return 0;
  want_mode = modes[mode_list.sel];
  want_w = over ? want_mode.ow : want_mode.w;
  want_h = over ? want_mode.oh : want_mode.h;
  if (want_mode.kind != K_PLANAR) want_depth = want_mode.depth;
  want_depth = MIN(want_depth, want_mode.depth);
  if (want_mode.kind == K_HAM6 || want_mode.kind == K_HAM8 || want_mode.kind == K_HAM10) want_rgb = 1;
  return 1;
}
