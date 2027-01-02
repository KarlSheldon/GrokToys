/* The requesters. */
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

static int list_keys(struct List *l, struct Panel *p, struct Gad *g, struct Ev *e) { /* -1: not for the list */
  const struct Rect r = gad_rect(p, g);
  const int n = (r.y1 - r.y0 - 2 * sy) / (9 * sy);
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

int req_format(void) {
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
      CHECKBOX(38, y + 26, "24-bit page", &want_rgb),
      CHECKBOX(2, y + 38, "Keep the picture", &want_keep),
      CHECKBOX(38 + 4, y + 38, "Fit page to it", &want_page),
      OK_CANCEL(80, y + 52),
  };
  struct Panel p = {"Screen Format", 80, y + 68, g, COUNT(g), format_hit, format_key, 0, 0, 0, 0};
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

/* ---- the colours as a field of small boxes ---- */

static int swatch_cols(void) { return ncol <= 32 ? 16 : 32; }
static int swatch_rows(void) { return MAX(ncol, 16) / swatch_cols() + (ncol % swatch_cols() && ncol > 16 ? 1 : 0); }
static int marked_a = -1, marked_b = -1;
static const u8 *ticks_of;

static struct Rect swatch(struct Rect r, int i) {
  const int cols = swatch_cols(), rows = swatch_rows();
  struct Rect s;
  s.x0 = r.x0 + (i % cols) * (r.x1 - r.x0) / cols;
  s.x1 = r.x0 + (i % cols + 1) * (r.x1 - r.x0) / cols;
  s.y0 = r.y0 + (i / cols) * (r.y1 - r.y0) / rows;
  s.y1 = r.y0 + (i / cols + 1) * (r.y1 - r.y0) / rows;
  return s;
}
static void swatches_draw(struct Gad *g, struct Rect r) {
  int i;
  (void)g;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_MID]);
  for (i = 0; i < ncol; ++i) {
    const struct Rect s = swatch(r, i);
    box(s.x0, s.y0, s.x1 - sx, s.y1 - sy, UI_PX | (px)i);
    if (i == marked_a || i == marked_b) frame3d(s.x0, s.y0, s.x1 - sx, s.y1 - sy, i == marked_b);
    if (ticks_of && ticks_of[i]) {
      box(s.x0 + sx, s.y0 + sy, s.x0 + 4 * sx, s.y0 + 4 * sy, pens[PEN_DARK]);
      box(s.x0 + 2 * sx, s.y0 + 2 * sy, s.x0 + 3 * sx, s.y0 + 3 * sy, pens[PEN_LIGHT]);
    }
  }
}
static int swatch_at(struct Rect r, const struct Ev *e) {
  const int cols = swatch_cols();
  int i;
  if (!inside(&r, e->x, e->y)) return -1;
  i = (e->y - r.y0) * swatch_rows() / (r.y1 - r.y0) * cols + (e->x - r.x0) * cols / (r.x1 - r.x0);
  return i < ncol ? i : -1;
}

/* ---- palette mixer ---- */

static struct Panel *mixer;
static int rgbv[3], hsvv[3], waiting; /* waiting: for the second colour of copy, swap, spread */
static struct Colours before;
#define MIX_W 44
#define MIX_H 72
static u32 mixed[MIX_W * MIX_H];
static int mixed_ready;

static u32 mixer_colour(void) { return P.rgb ? fg & RGB_MASK : C.rgb[fgi]; }
static void mixer_values(int hsv) {
  const u32 c = mixer_colour();
  int h, s, v;
  rgbv[0] = (int)(c >> 16 & 255);
  rgbv[1] = (int)(c >> 8 & 255);
  rgbv[2] = (int)(c & 255);
  if (!hsv) return;
  to_hsv(c, &h, &s, &v);
  if (v && s) hsvv[0] = h * 360 / 1536;
  if (v) hsvv[1] = s;
  hsvv[2] = v;
}
static void mixer_show(void) {
  int i;
  marked_a = fgi;
  marked_b = bgi;
  for (i = 0; i < mixer->n; ++i) gad_draw(mixer, &mixer->g[i]);
}
static void mixer_set(u32 c) { /* a page in true colour gets another paint, one with a palette another colour there */
  if (P.rgb) fg = c;
  else {
    C.rgb[fgi] = c;
    show_palette();
  }
}
static void fg_draw(struct Gad *g, struct Rect r) {
  (void)g;
  if (P.rgb && KIND_IS_RGB(D.kind)) box(r.x0, r.y0, r.x1, r.y1, fg & RGB_MASK);
  else box(r.x0, r.y0, r.x1, r.y1, UI_PX | (px)nearest_exact(mixer_colour()));
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
}
static void mix_draw(struct Gad *g, struct Rect r) {
  const int cw = (r.x1 - r.x0) / MIX_W, ch = MAX((r.y1 - r.y0) / MIX_H, 1);
  int x, y;
  (void)g;
  for (y = 0; y < MIX_H && y * ch < r.y1 - r.y0; ++y)
    for (x = 0; x < MIX_W; ++x) {
      const u32 c = mixed[y * MIX_W + x];
      box(r.x0 + x * cw, r.y0 + y * ch, r.x0 + (x + 1) * cw, r.y0 + (y + 1) * ch, P.rgb && KIND_IS_RGB(D.kind) ? c : UI_PX | (px)nearest(c));
    }
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
}
static int mix_event(struct Gad *g, struct Rect r, struct Ev *first) { /* paint with the left button, take with the right */
  const int cw = (r.x1 - r.x0) / MIX_W, ch = MAX((r.y1 - r.y0) / MIX_H, 1);
  struct Ev e = *first;
  if (e.type != EV_DOWN) return 0;
  while (e.type != EV_UP) {
    const int mx = (e.x - r.x0) / cw, my = (e.y - r.y0) / ch;
    int x, y;
    if (first->button == 1) {
      if ((u32)mx < MIX_W && (u32)my < MIX_H) {
        mixer_set(mixed[my * MIX_W + mx]);
        mixer_values(1);
        mixer_show();
      }
    } else {
      for (y = my - 4; y <= my + 4; ++y)
        for (x = mx - 4; x <= mx + 4; ++x)
          if ((u32)x < MIX_W && (u32)y < MIX_H && (x - mx) * (x - mx) + (y - my) * (y - my) < 20)
            mixed[y * MIX_W + x] = mix(mixed[y * MIX_W + x], mixer_colour(), 96);
      mix_draw(g, r);
    }
    flush();
    while (!sys_event(&e, 1)) {}
  }
  return 0;
}
static void spread(int a, int b) {
  const int n = ABS(b - a), d = b > a ? 1 : -1;
  const u32 from = C.rgb[a], to = C.rgb[b];
  int i;
  for (i = 1; i < n; ++i) C.rgb[a + i * d] = mix(from, to, i * 256 / n);
}
static int mixer_swatch(struct Gad *g, struct Rect r, struct Ev *e) {
  const int i = e->type == EV_DOWN ? swatch_at(r, e) : -1;
  (void)g;
  if (i < 0) return 0;
  if (e->button == 1) set_bg(i);
  else {
    const int from = fgi;
    const u32 c = C.rgb[from];
    if (waiting == 3) C.rgb[i] = P.rgb ? fg & RGB_MASK : c;
    else if (waiting == 4) C.rgb[from] = C.rgb[i], C.rgb[i] = c;
    else if (waiting == 5) spread(from, i);
    set_fg(i);
    if (waiting) show_palette();
    waiting = 0;
  }
  mixer_values(1);
  mixer_show();
  return 0;
}
static int mixer_hit(struct Panel *p, struct Gad *g) {
  (void)p;
  if (g->type == GD_SLIDE) {
    const int hsv = g->v >= hsvv && g->v < hsvv + 3;
    mixer_set(hsv ? from_hsv(hsvv[0] * 1536 / 360 % 1536, hsvv[1], hsvv[2]) : (u32)(rgbv[0] << 16 | rgbv[1] << 8 | rgbv[2]));
    if (hsv) mixer_values(0);
    else {
      int h, s, v;
      to_hsv(mixer_colour(), &h, &s, &v);
      if (s && v) hsvv[0] = h * 360 / 1536;
      if (v) hsvv[1] = s;
      hsvv[2] = v;
    }
    mixer_show();
    return 0;
  }
  if (g->id >= 3 && g->id <= 5) {
    waiting = g->id;
    bar_text(g->id == 3 ? "Copy to?" : g->id == 4 ? "Exchange with?" : "Spread to?");
  } else if (g->id == 6) {
    C = before;
    show_palette();
    mixer_values(1);
    mixer_show();
  } else return g->id;
  return 0;
}

void req_palette(void) {
  const int rows = ncol > 64 ? 6 : 12;
  struct Gad g[] = {
      CUSTOM(2, 2, 24, 10, 0, fg_draw, 0),
      SLIDER(4, 14, 22, "R", &rgbv[0], 0, 255),
      SLIDER(4, 26, 22, "G", &rgbv[1], 0, 255),
      SLIDER(4, 38, 22, "B", &rgbv[2], 0, 255),
      SLIDER(4, 50, 22, "H", &hsvv[0], 0, 359),
      SLIDER(4, 62, 22, "S", &hsvv[1], 0, 255),
      SLIDER(4, 74, 22, "V", &hsvv[2], 0, 255),
      CUSTOM(37, 2, 41, 84, 0, mix_draw, mix_event),
      CUSTOM(2, 89, 76, 0, 0, swatches_draw, mixer_swatch),
      BUTTON(2, 0, 12, "Copy", 3),
      BUTTON(15, 0, 8, "Ex", 4),
      BUTTON(24, 0, 16, "Spread", 5),
      BUTTON(41, 0, 14, "Undo", 6),
      BUTTON(56, 0, 8, "OK", OK),
      BUTTON(65, 0, 13, "Canc", CANCEL),
  };
  struct Panel p = {"Colour Mixer", 80, 0, g, COUNT(g), mixer_hit, 0, 0, 0, 0, 0};
  const px f = fg, b = bg;
  const int fi = fgi, bi = bgi;
  int i;
  g[8].h = swatch_rows() * rows;
  for (i = 9; i < COUNT(g); ++i) g[i].y = 92 + g[8].h;
  p.h = 108 + g[8].h;
  if (!mixed_ready) {
    for (i = 0; i < MIX_W * MIX_H; ++i) mixed[i] = 0xE8E8E8;
    mixed_ready = 1;
  }
  mixer = &p;
  before = C;
  waiting = 0;
  ticks_of = 0;
  marked_a = fgi;
  marked_b = bgi;
  hsvv[0] = hsvv[1] = 0;
  mixer_values(1);
  if (ui_run(&p) == CANCEL) {
    C = before;
    show_palette();
    fg = f, bg = b, fgi = fi, bgi = bi;
  } else last_colours = before;
  if (!P.rgb) return;
  fgi = nearest_exact(fg);
}

/* ---- ranges ---- */

static struct Panel *range_panel;
static int hand, range_no, show_fade;
static struct Range rg;

static void range_pull(void) { rg = C.range[range_no]; }
static void range_push(void) { C.range[range_no] = rg; ++colours_version; }
static void range_show(void) {
  int i;
  marked_a = hand;
  marked_b = -1;
  for (i = 0; i < range_panel->n; ++i) gad_draw(range_panel, &range_panel->g[i]);
}
static void beads_draw(struct Gad *g, struct Rect r) {
  const int w = (r.x1 - r.x0) / BEADS, mid = (r.y0 + r.y1) / 2;
  u32 rgb[BEADS];
  u8 idx[BEADS], fade[BEADS];
  const int n = (range_push(), range_steps(range_no, rgb, idx, fade));
  int i;
  (void)g;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_DARK]);
  for (i = 0; i < BEADS; ++i) {
    const int x = r.x0 + i * w;
    if (i < n) box(r.x0 + i * (r.x1 - r.x0) / n, r.y0, r.x0 + (i + 1) * (r.x1 - r.x0) / n, mid - sy, UI_PX | idx[i]);
    if (rg.bead[i] >= 0) {
      box(x, mid + sy, x + w, r.y1 - sy, UI_PX | (px)rg.bead[i]);
      box(x, mid, x + w, mid + sy, pens[PEN_LIGHT]);
    }
    if (show_fade && rg.fade[i] >= 0) {
      const int y = r.y1 - 2 * sy - rg.fade[i] * (r.y1 - mid - 3 * sy) / 255;
      box(x, y, x + w, y + 2 * sy, pens[PEN_LIGHT]);
    }
  }
}
static int beads_event(struct Gad *g, struct Rect r, struct Ev *first) {
  const int w = (r.x1 - r.x0) / BEADS, mid = (r.y0 + r.y1) / 2;
  struct Ev e = *first;
  if (e.type != EV_DOWN) return 0;
  while (e.type != EV_UP) {
    const int i = (e.x - r.x0) / w;
    if (i >= 0 && i < BEADS) {
      if (show_fade) rg.fade[i] = (s16)(first->button ? -1 : CLAMP((r.y1 - 2 * sy - e.y) * 255 / (r.y1 - mid - 3 * sy), 0, 255));
      else rg.bead[i] = (s16)(first->button ? -1 : hand);
      beads_draw(g, r);
      flush();
    }
    while (!sys_event(&e, 1)) {}
  }
  return 0;
}
static int range_swatch(struct Gad *g, struct Rect r, struct Ev *first) { /* drag over several colours to take them all */
  struct Ev e = *first;
  int from, to, i;
  (void)g;
  if (e.type != EV_DOWN || (from = swatch_at(r, &e)) < 0) return 0;
  to = from;
  while (e.type != EV_UP) {
    i = swatch_at(r, &e);
    if (i >= 0) to = i;
    while (!sys_event(&e, 1)) {}
  }
  hand = from;
  if (to != from) {
    const int n = MIN(ABS(to - from) + 1, BEADS);
    for (i = 0; i < BEADS; ++i) rg.bead[i] = -1;
    for (i = 0; i < n; ++i) rg.bead[i] = (s16)(from + (to > from ? i : -i));
  }
  range_show();
  return 0;
}
static int range_hit(struct Panel *p, struct Gad *g) {
  int i, n = 0;
  s16 b[BEADS];
  (void)p;
  if (g->v == &range_no) range_pull();
  else if (g->id == 3) {
    for (i = 0; i < BEADS; ++i)
      if (show_fade) rg.fade[i] = -1;
      else rg.bead[i] = -1;
  } else if (g->id == 4) { /* the other way round */
    for (i = 0; i < BEADS; ++i)
      if (rg.bead[i] >= 0) b[n++] = rg.bead[i];
    for (i = 0; i < BEADS; ++i)
      if (rg.bead[i] >= 0) rg.bead[i] = b[--n];
  } else if (g->id == 5) { /* the same distance between all */
    for (i = 0; i < BEADS; ++i)
      if (rg.bead[i] >= 0) b[n++] = rg.bead[i], rg.bead[i] = -1;
    for (i = 0; i < n; ++i) rg.bead[n > 1 ? i * (BEADS - 1) / (n - 1) : 0] = b[i];
  } else if (g->type == GD_BUTTON) return g->id;
  range_push();
  range_show();
  return 0;
}

void req_ranges(void) {
  struct Gad g[] = {
      CUSTOM(4, 2, 64, 28, 0, beads_draw, beads_event),
      RADIO(4, 33, "1", &range_no, 0), RADIO(13, 33, "2", &range_no, 1), RADIO(22, 33, "3", &range_no, 2), RADIO(31, 33, "4", &range_no, 3),
      RADIO(40, 33, "5", &range_no, 4), RADIO(49, 33, "6", &range_no, 5), RADIO(58, 33, "7", &range_no, 6), RADIO(67, 33, "8", &range_no, 7),
      CUSTOM(2, 46, 76, 0, 0, swatches_draw, range_swatch),
      SLIDER(14, 0, 30, "Speed", &rg.rate, -60, 60),
      CHECKBOX(58, 0, "Cycle", &rg.active),
      SLIDER(14, 0, 30, "Dither", &rg.amount, 0, 100),
      CHECKBOX(58, 0, "Fade", &show_fade),
      RADIO(2, 0, "Smooth", &rg.dither, 0), RADIO(22, 0, "Pattern", &rg.dither, 1), RADIO(44, 0, "Random", &rg.dither, 2),
      BUTTON(2, 0, 12, "Clear", 3), BUTTON(15, 0, 10, "Flip", 4), BUTTON(26, 0, 14, "Spread", 5),
      BUTTON(46, 0, 14, "OK", OK), BUTTON(62, 0, 16, "Cancel", CANCEL),
  };
  struct Panel p = {"Colour Ranges", 80, 0, g, COUNT(g), range_hit, 0, 0, 0, 0, 0};
  const struct Colours was = C;
  int y, i;
  g[9].h = swatch_rows() * (ncol > 64 ? 6 : 12);
  y = 49 + g[9].h;
  g[10].y = g[11].y = y;
  g[12].y = g[13].y = y + 13;
  g[14].y = g[15].y = g[16].y = y + 27;
  for (i = 17; i < COUNT(g); ++i) g[i].y = y + 40;
  p.h = y + 55;
  hand = fgi;
  range_no = cur_range;
  range_pull();
  range_panel = &p;
  ticks_of = 0;
  marked_a = hand;
  marked_b = -1;
  show_fade = 0;
  if (ui_run(&p) == CANCEL) C = was;
  else {
    range_push();
    cur_range = range_no;
  }
  ++colours_version;
}

/* ---- stencil ---- */

u8 locked[256];
int tolerance = 4;

static int stencil_swatch(struct Gad *g, struct Rect r, struct Ev *first) {
  struct Ev e = *first;
  int i = swatch_at(r, &e), to;
  if (e.type != EV_DOWN || i < 0) return 0;
  to = !locked[i];
  while (e.type != EV_UP) {
    i = swatch_at(r, &e);
    if (i >= 0 && locked[i] != to) {
      locked[i] = (u8)to;
      swatches_draw(g, r);
      flush();
    }
    while (!sys_event(&e, 1)) {}
  }
  return 0;
}
static int stencil_hit(struct Panel *p, struct Gad *g) {
  int i;
  if (g->type == GD_SLIDE) return 0;
  if (g->id < 3) return g->id;
  for (i = 0; i < 256; ++i) locked[i] = g->id == 3 ? 0 : !locked[i];
  ui_redraw(p);
  return 0;
}
int req_stencil(void) {
  struct Gad g[] = {
      TEXT(2, 2, "Click the colours to protect:"),
      CUSTOM(2, 13, 76, 0, 0, swatches_draw, stencil_swatch),
      BUTTON(2, 0, 14, "Clear", 3), BUTTON(18, 0, 16, "Invert", 4),
      BUTTON(40, 0, 14, "Make", OK), BUTTON(62, 0, 16, "Cancel", CANCEL),
      SLIDER(24, 0, 40, "Tolerance", &tolerance, 0, 48),
  };
  struct Panel p = {"Stencil", 80, 0, g, COUNT(g) - !P.rgb, stencil_hit, 0, 0, 0, 0, 0};
  int i, r;
  g[1].h = swatch_rows() * (ncol > 64 ? 6 : 12);
  g[6].y = 16 + g[1].h;
  for (i = 2; i < 6; ++i) g[i].y = 16 + g[1].h + (P.rgb ? 14 : 0);
  p.h = g[2].y + 16;
  ticks_of = locked;
  marked_a = marked_b = -1;
  r = ui_run(&p);
  ticks_of = 0;
  return r == OK;
}

/* ---- small ones ---- */

static int options_run(const char *title, int w, int h, struct Gad *g, int n) { /* cancel puts everything back */
  const struct Options was = O;
  struct Panel p = {title, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  p.w = w;
  p.h = h;
  p.g = g;
  p.n = n;
  if (ui_run(&p) == OK) return 1;
  O = was;
  return 0;
}

void req_spacing(void) {
  struct Gad g[] = {
      RADIO(2, 4, "Continuous", &O.spacing, SP_CONT),
      RADIO(2, 18, "Every", &O.spacing, SP_EVERY), NUMBER(20, 17, 12, 0, &O.every, 1, 999), TEXT(34, 19, "dots"),
      RADIO(2, 32, "Total", &O.spacing, SP_TOTAL), NUMBER(20, 31, 12, 0, &O.total, 1, 9999), TEXT(34, 33, "dots"),
      RADIO(2, 46, "Airbrush", &O.spacing, SP_AIR),
      OK_CANCEL(46, 62),
  };
  options_run("Spacing of Lines", 46, 78, g, COUNT(g));
}

void req_fill(void) {
  struct Gad g[] = {
      RADIO(2, 3, "Solid", &O.fill, F_SOLID), RADIO(2, 15, "Brush", &O.fill, F_BRUSH), RADIO(2, 27, "Wrap", &O.fill, F_WRAP),
      RADIO(2, 39, "Perspective", &O.fill, F_PERSP), RADIO(36, 3, "Rub Thru", &O.fill, F_RUB), RADIO(36, 15, "Half Bright", &O.fill, F_HBRITE),
      RADIO(36, 27, "Pattern", &O.fill, F_PATTERN), RADIO(36, 39, "Range:", &O.fill, F_RANGE),
      {GD_LINE, 2, 52, 66, 2, 0, 0, 0, 0, 0, 0, 0, 0},
      RADIO(2, 57, "Left to right", &O.grad, G_HORIZ), RADIO(2, 69, "Top to bottom", &O.grad, G_VERT), RADIO(2, 81, "Each row", &O.grad, G_HLINE),
      RADIO(2, 93, "Linear", &O.grad, G_LINE), RADIO(36, 57, "Shaped", &O.grad, G_SHAPED), RADIO(36, 69, "Circular", &O.grad, G_CIRC),
      RADIO(36, 81, "Contour", &O.grad, G_CONT), RADIO(36, 93, "Highlight", &O.grad, G_HIGH),
      OK_CANCEL(70, 108),
  };
  options_run("Fill Type", 70, 124, g, COUNT(g));
}

void req_air(void) {
  struct Gad g[] = {
      RADIO(2, 4, "Spray the brush", &O.air_type, 0), RADIO(2, 17, "Fine mist", &O.air_type, 1),
      SLIDER(16, 31, 30, "Radius", &O.air_radius, 1, 100), SLIDER(16, 45, 30, "Flow", &O.air_flow, 1, 100),
      SLIDER(16, 59, 30, "Dots", &O.sprays, 1, 20), OK_CANCEL(60, 75),
  };
  options_run("Airbrush", 60, 91, g, COUNT(g));
}

void req_grid(void) {
  struct Gad g[] = {
      NUMBER(20, 4, 12, "Width", &O.gx, 1, 999), NUMBER(20, 18, 12, "Height", &O.gy, 1, 999),
      NUMBER(20, 32, 12, "Left", &O.gox, 0, 999), NUMBER(20, 46, 12, "Top", &O.goy, 0, 999),
      CHECKBOX(2, 61, "Grid on", &O.grid), OK_CANCEL(44, 76),
  };
  options_run("Grid", 44, 92, g, COUNT(g));
}

void req_symmetry(void) {
  struct Gad g[] = {
      RADIO(2, 4, "Cyclic", &O.sym, SYM_CYCLIC), RADIO(2, 17, "Mirror", &O.sym, SYM_MIRROR), RADIO(2, 30, "Tile", &O.sym, SYM_TILE),
      RADIO(2, 43, "Off", &O.sym, SYM_OFF), NUMBER(40, 4, 10, "Order", &O.sym_order, 1, 40),
      NUMBER(40, 17, 10, "X", &O.sym_x, 0, MAXW), NUMBER(40, 30, 10, "Y", &O.sym_y, 0, MAXH),
      NUMBER(40, 43, 10, "Width", &O.sym_w, 4, MAXW), NUMBER(40, 56, 10, "Height", &O.sym_h, 4, MAXH), OK_CANCEL(52, 73),
  };
  options_run("Symmetry", 52, 89, g, COUNT(g));
}

int req_size(const char *title, int *w, int *h, int max_w, int max_h) {
  int a = *w, b = *h;
  struct Gad g[] = {NUMBER(18, 4, 14, "Width", &a, 1, max_w), NUMBER(18, 18, 14, "Height", &b, 1, max_h), OK_CANCEL(44, 36)};
  struct Panel p = {title, 44, 52, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  if (ui_run(&p) != OK) return 0;
  *w = a;
  *h = b;
  return 1;
}

int move_trails, move_fill;
int req_move(int camera) {
  static int turn[3];
  struct Gad g[] = {
      TEXT(18, 2, "X"), TEXT(34, 2, "Y"), TEXT(50, 2, "Z"),
      NUMBER(14, 11, 14, "Dist", &MV.d[0], -30000, 30000), NUMBER(30, 11, 14, 0, &MV.d[1], -30000, 30000), NUMBER(46, 11, 14, 0, &MV.d[2], -30000, 30000),
      NUMBER(14, 25, 14, "Turn", &turn[0], -3600, 3600), NUMBER(30, 25, 14, 0, &turn[1], -3600, 3600), NUMBER(46, 25, 14, 0, &turn[2], -3600, 3600),
      CHECKBOX(62, 12, "Brush", &MV.brush_d), CHECKBOX(62, 26, "Brush", &MV.brush_a),
      NUMBER(14, 41, 10, "Count", &MV.count, 1, 9999), NUMBER(40, 41, 10, "In", &MV.slow_in, 0, 9999), NUMBER(62, 41, 10, "Out", &MV.slow_out, 0, 9999),
      RADIO(2, 56, "Go from here", &MV.come_to, 0), RADIO(2, 68, "Come to here", &MV.come_to, 1), CHECKBOX(2, 80, "Cyclic", &MV.cyclic),
      RADIO(40, 56, "Forward", &MV.record, 0), RADIO(40, 68, "In place", &MV.record, 1), RADIO(40, 80, "Backward", &MV.record, 2),
      BUTTON(2, 109, 12, "Draw", OK), BUTTON(15, 109, 18, "Preview", 3), BUTTON(34, 109, 14, "Clear", 4), BUTTON(62, 109, 16, "Cancel", CANCEL),
      CHECKBOX(2, 94, "Fill", &move_fill),
      CHECKBOX(17, 94, "Trails", &move_trails), RADIO(35, 94, "Plain", &MV.fade, 0), RADIO(51, 94, "In", &MV.fade, 1), RADIO(61, 94, "Out", &MV.fade, 2),
  };
  struct Panel p = {camera ? "Camera Move" : "Move", 80, 125, g, COUNT(g) - (camera ? 4 : 0), 0, 0, 0, 0, 0, 0};
  int i, r;
  if (MV.count < 1) MV.count = MAX(nframes, 10);
  for (i = 0; i < 3; ++i) turn[i] = MV.a[i] / 10;
  for (;;) {
    r = ui_run(&p);
    if (r == CANCEL) return 0;
    if (r == 4) {
      const int n = MV.count;
      struct Move none = {{0, 0, 0}, {0, 0, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, 0, 0};
      MV = none;
      MV.count = n;
      turn[0] = turn[1] = turn[2] = 0;
      continue;
    }
    for (i = 0; i < 3; ++i) MV.a[i] = turn[i] * 10;
    return r == OK ? 1 : 2;
  }
}

void req_animbrush(void) {
  struct Gad g[] = {
      NUMBER(24, 4, 12, "Duration", &cel_duration, 1, 9999),
      RADIO(2, 20, "Forward", &cel_dir, 1), RADIO(2, 32, "Backward", &cel_dir, -1), RADIO(2, 44, "Back and forth", &cel_dir, 2), OK_CANCEL(44, 60),
  };
  struct Panel p = {"Animated Brush", 44, 76, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  const int a = cel_duration, b = cel_dir;
  if (ui_run(&p) != OK) cel_duration = a, cel_dir = b;
}

void req_light(void) {
  struct Gad g[] = {
      CHECKBOX(2, 4, "Light table on", &L.on), CHECKBOX(40, 4, "Fixed frames", &L.lock), TEXT(16, 17, "Frame     Dim (0-3)"),
      CHECKBOX(2, 28, "1", &L.layer[0]), NUMBER(16, 27, 12, 0, &L.frame[0], -9999, 9999), SLIDER(36, 27, 24, 0, &L.dim[0], 0, 3),
      CHECKBOX(2, 42, "2", &L.layer[1]), NUMBER(16, 41, 12, 0, &L.frame[1], -9999, 9999), SLIDER(36, 41, 24, 0, &L.dim[1], 0, 3),
      CHECKBOX(2, 56, "3", &L.layer[2]), NUMBER(16, 55, 12, 0, &L.frame[2], -9999, 9999), SLIDER(36, 55, 24, 0, &L.dim[2], 0, 3),
      CHECKBOX(2, 70, "4", &L.layer[3]), NUMBER(16, 69, 12, 0, &L.frame[3], -9999, 9999), SLIDER(36, 69, 24, 0, &L.dim[3], 0, 3),
      OK_CANCEL(76, 86),
  };
  struct Panel p = {"Light Table", 76, 102, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  const struct Light was = L;
  if (ui_run(&p) != OK) L = was;
}

void req_persp(void) {
  static int step, ang[3];
  int i;
  struct Gad g[] = {
      TEXT(18, 2, "X"), TEXT(34, 2, "Y"), TEXT(50, 2, "Z"),
      NUMBER(14, 11, 14, "Angle", &ang[0], -360, 360), NUMBER(30, 11, 14, 0, &ang[1], -360, 360), NUMBER(46, 11, 14, 0, &ang[2], -360, 360),
      NUMBER(14, 25, 14, "Grid", &V.gx, 1, 9999), NUMBER(30, 25, 14, 0, &V.gy, 1, 9999), NUMBER(46, 25, 14, 0, &V.gz, 1, 9999),
      NUMBER(14, 39, 14, "Mid", &V.cx, -9999, 9999), NUMBER(30, 39, 14, 0, &V.cy, -9999, 9999),
      NUMBER(24, 53, 12, "Distance", &V.dist, 8, 20000), NUMBER(54, 53, 10, "Step", &step, 1, 180),
      CHECKBOX(2, 68, "Turn about the axes of the brush", &V.by_brush), OK_CANCEL(70, 83),
  };
  struct Panel p = {"Perspective", 70, 99, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  const struct Persp was = V;
  ang[0] = V.at.ax / 10, ang[1] = V.at.ay / 10, ang[2] = V.at.az / 10;
  step = V.step / 10;
  if (ui_run(&p) != OK) {
    V = was;
    return;
  }
  V.step = step * 10;
  i = ang[0] != was.at.ax / 10 || ang[1] != was.at.ay / 10 || ang[2] != was.at.az / 10;
  if (i) {
    V.at.ax = ang[0] * 10, V.at.ay = ang[1] * 10, V.at.az = ang[2] * 10;
    persp_matrix(V.m, V.at.ax, V.at.ay, V.at.az);
  }
}

void req_effects(void) {
  struct Gad g[] = {
      TEXT(2, 3, "Smooth edges"), RADIO(2, 13, "None", &O.aa, 0), RADIO(20, 13, "Low", &O.aa, 1), RADIO(36, 13, "High", &O.aa, 2),
      CHECKBOX(2, 29, "Translucent", &O.trans_on), SLIDER(24, 42, 28, "Percent", &O.trans, 0, 100),
      CHECKBOX(2, 58, "Process", &O.process_on), RADIO(2, 70, "Tint", &O.process, PR_TINT), RADIO(20, 70, "Hue", &O.process, PR_HUE), RADIO(36, 70, "Value", &O.process, PR_VALUE),
      OK_CANCEL(64, 86),
  };
  options_run("Effects", 64, 102, g, COUNT(g));
}

void req_medium(void) {
  static const struct { int grain, wet; } kinds[5] = {{0, 1}, {60, 0}, {130, 0}, {170, 0}, {200, 1}};
  static int kind;
  struct Gad g[] = {
      RADIO(2, 4, "Paint", &kind, 0), RADIO(2, 16, "Felt pen", &kind, 1), RADIO(2, 28, "Crayon", &kind, 2), RADIO(2, 40, "Chalk", &kind, 3), RADIO(2, 52, "Watercolour", &kind, 4),
      CHECKBOX(2, 67, "Paper texture on", &O.texture_on), OK_CANCEL(44, 82),
  };
  if (!options_run("Medium", 44, 98, g, COUNT(g))) return;
  media_grain = kinds[kind].grain;
  media_wet = kinds[kind].wet;
}

int play_from = 1, play_to;
void req_anim(void) {
  int a = play_from, b = MIN(play_to ? play_to : nframes, nframes), r = play_rate;
  struct Gad g[] = {NUMBER(30, 4, 12, "From frame", &a, 1, nframes), NUMBER(30, 18, 12, "To frame", &b, 1, nframes),
                    NUMBER(30, 32, 12, "Per second", &r, 1, 60), OK_CANCEL(48, 50)};
  struct Panel p = {"Playing", 48, 66, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  if (ui_run(&p) != OK) return;
  play_from = MIN(a, b);
  play_to = MAX(a, b) == nframes ? 0 : MAX(a, b); /* 0: all there are */
  play_rate = r;
}

int req_span(const char *title, int *from, int *to) {
  int a = *from, b = *to;
  struct Gad g[] = {NUMBER(24, 4, 12, "From frame", &a, 1, nframes), NUMBER(24, 18, 12, "To frame", &b, 1, nframes), OK_CANCEL(42, 36)};
  struct Panel p = {title, 42, 52, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  if (ui_run(&p) != OK) return 0;
  *from = MIN(a, b), *to = MAX(a, b);
  return 1;
}

int req_save_anim(int *format, int *from, int *to) {
  int f = *format, a = *from, b = *to;
  struct Gad g[] = {TEXT(2, 4, "NyxAnim, plays smoothly:"), RADIO(4, 15, "for this screen", &f, SA_NYX), RADIO(4, 26, "in 24 bits", &f, SA_NYX24),
                    TEXT(2, 40, "IFF ANIM, as DeluxePaint:"), RADIO(4, 51, "in the format of the page", &f, SA_ANIM), RADIO(4, 62, "HAM8", &f, SA_HAM8), RADIO(30, 62, "HAM6", &f, SA_HAM6),
                    TEXT(2, 76, "One picture for each frame:"), RADIO(4, 87, "IFF", &f, SA_IFF), RADIO(22, 87, "PNG", &f, SA_PNG), RADIO(40, 87, "JPEG", &f, SA_JPEG),
                    NUMBER(12, 102, 12, "From", &a, 1, nframes), NUMBER(40, 102, 12, "to", &b, 1, nframes), OK_CANCEL(64, 120)};
  struct Panel p = {"Save Animation", 64, 136, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  for (;;) {
    if (ui_run(&p) != OK) return 0;
    if ((f != SA_HAM8 && f != SA_HAM6) || P.rgb) break;
    ui_tell("HAM is for pages in true colour.");
  }
  *format = f, *from = MIN(a, b), *to = MAX(a, b);
  return 1;
}

int req_rate(int *which, int *rate, int *delay, int *from, int *to) {
  struct Gad g[] = {RADIO(2, 4, "The same for all:", which, 0), NUMBER(42, 3, 12, 0, rate, 1, 60), TEXT(56, 5, "a second"),
                    TEXT(2, 22, "Or some longer than others:"), NUMBER(42, 32, 12, "Time of a frame", delay, 1, 9999), TEXT(56, 34, "/60 sec"),
                    RADIO(4, 47, "only this frame", which, 1), RADIO(4, 59, "frames", which, 2), NUMBER(20, 58, 12, 0, from, 1, nframes), TEXT(34, 60, "to"), NUMBER(40, 58, 12, 0, to, 1, nframes), OK_CANCEL(74, 76)};
  struct Panel p = {"Speed", 74, 92, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  int t;
  if (ui_run(&p) != OK) return 0;
  if (*from > *to) t = *from, *from = *to, *to = t;
  return 1;
}

int req_pdf(int *paper, int *all) {
  int none = 0;
  struct Gad g[] = {TEXT(2, 4, "Paper:"), RADIO(4, 15, "A4", paper, PAPER_A4), RADIO(4, 27, "Letter", paper, PAPER_LETTER), RADIO(4, 39, "As large as the picture", paper, PAPER_PICTURE),
                    OK_CANCEL(56, 74), RADIO(4, 54, "This frame", all ? all : &none, 0), RADIO(30, 54, "All frames", all ? all : &none, 1)};
  struct Panel p = {"Save PDF", 56, 90, g, all ? COUNT(g) : COUNT(g) - 2, 0, 0, 0, 0, 0, 0};
  return ui_run(&p) == OK;
}

/* ---- fonts ---- */

char font_name[40] = "topaz";
int font_size = 8;
static struct FontInfo *fonts;
static int nfonts;
static struct List name_list, size_list;
static struct Panel *font_panel;
static char names[200][40];
static int nnames, sizes[64], nsizes;

static const char *font_item(int i) { return names[i]; }
static const char *size_item(int i) {
  static char b[12];
  str_num(b, sizes[i]);
  return b;
}
static int font_pick(void) {
  int i;
  nsizes = 0;
  for (i = 0; i < nfonts; ++i)
    if (str_same(fonts[i].name, names[name_list.sel]) && nsizes < 64) sizes[nsizes++] = fonts[i].size;
  size_list.n = nsizes;
  size_list.sel = size_list.top = 0;
  for (i = 0; i < nsizes; ++i)
    if (sizes[i] == font_size) size_list.sel = i;
  if (nsizes) font_size = sizes[size_list.sel];
  if (font_panel) ui_redraw(font_panel);
  return 0;
}
static int size_pick(void) {
  font_size = sizes[size_list.sel];
  ui_redraw(font_panel);
  return 0;
}

int req_font(void) {
  const int tall = CLAMP(D.h / sy - 90, 72, 160);
  struct Gad g[] = {
      LIST(2, 2, 46, tall, &name_list), LIST(50, 2, 18, tall, &size_list),
      CHECKBOX(2, tall + 6, "Bold", &text_bold), CHECKBOX(18, tall + 6, "Italic", &text_italic), CHECKBOX(38, tall + 6, "Under", &text_under),
      NUMBER(14, tall + 20, 10, "Size", &font_size, 4, 200), BUTTON(26, tall + 20, 14, "OK", OK), BUTTON(52, tall + 20, 16, "Cancel", CANCEL),
  };
  struct Panel p = {"Font", 70, tall + 36, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  int i, k, ok;
  fonts = mem_get(600 * sizeof(*fonts));
  if (!fonts) return 0;
  nfonts = font_list(fonts, 600);
  nnames = 0;
  for (i = 0; i < nfonts; ++i) {
    for (k = 0; k < nnames && !str_same(names[k], fonts[i].name); ++k) {}
    if (k == nnames && nnames < 200) str_add(names[nnames++], fonts[i].name);
  }
  name_list.n = nnames;
  name_list.name = font_item;
  name_list.pick = font_pick;
  size_list.name = size_item;
  size_list.pick = size_pick;
  name_list.sel = name_list.top = 0;
  for (i = 0; i < nnames; ++i)
    if (str_same(names[i], font_name)) name_list.sel = i;
  name_list.top = CLAMP(name_list.sel - 3, 0, MAX(nnames - tall / 9, 0));
  font_panel = 0;
  font_pick();
  font_panel = &p;
  ok = nnames && ui_run(&p) == OK;
  if (ok) {
    str_add(font_name, names[name_list.sel]);
    sys_pointer(PTR_BUSY);
    if (!font_open(font_name, font_size)) ui_tell(font_error()), ok = 0;
  }
  mem_put(fonts);
  fonts = 0;
  return ok;
}

void req_about(void) {
  static char t[600];
  char *p = str_add(t, version);
  p = str_add(p, "\nPaint and animation for AAA/Nyx,\nAGA and ECS displays\n\nChip memory:  ");
  p = str_add(str_num(p, (int)mem_free(0)), " KB free\nFast memory:  ");
  p = str_add(str_num(p, (int)(mem_free(1) >> 10)), " MB free\nAbove 4 GB:   ");
  if (has64) p = str_add(str_num(p, (int)(mem_free(2) >> 10)), " MB free");
  else p = str_add(p, "none");
  p = str_add(p, "\n\nPage ");
  p = str_add(str_num(str_add(str_num(p, P.w), " x "), P.h), P.rgb ? ", 24-bit colour" : ", ");
  if (!P.rgb) p = str_add(str_num(p, ncol), " colours");
  p = str_num(str_add(p, "\nFrames: "), nframes);
  p = str_num(str_add(p, ", steps to undo: "), undo_steps());
  p = str_add(p, "\nProcessor: ");
  str_add(p, has64 ? "68060-64" : "32 bits");
  ui_tell(t);
}
