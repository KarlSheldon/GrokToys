#include "ui.h"

px pens[NPENS];
/* the letters in the pictures of the toolbars */
static const struct { char c; u32 rgb; } paints[] = {{'w', 0xFFFFFF}, {'s', 0x707880}, {'r', 0xE04030}, {'o', 0xF09030}, {'y', 0xFFF060}, {'g', 0x40B040}, {'c', 0x50C0B0}, {'b', 0x5090F0}, {'p', 0xB060D0}, {'n', 0xA07040}};
static px paint_px[COUNT(paints)];
int sx = 1, sy = 1;
struct Dirty shown;

void flush(void) {
  int y;
  for (y = shown.y0; y < shown.y1; ++y) {
    int lo = shown.lo[y], hi = shown.hi[y];
    if (D.kind == K_PACK) /* four rows are one */
      while ((y & 3) != 3 && y + 1 < shown.y1) {
        ++y;
        lo = MIN(lo, shown.lo[y]);
        hi = MAX(hi, shown.hi[y]);
      }
    if (lo < hi) enc_span(y, lo, hi);
  }
  dirty_none(&shown);
}

void ui_setup(void) {
  sx = D.w >= 1024 ? 2 : 1;
  sy = D.h >= 768 ? 2 : 1;
  dirty_none(&shown);
  ui_colours();
}

static int light_of(u32 c) { return (int)((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10; }

void ui_colours(void) {
  static const u32 want[NPENS] = {0x000000, 0xFFFFFF, 0xA8A8A8, 0x3858A8};
  int i, lo = 0, hi = 0;
  for (i = 0; i < NPENS; ++i) pens[i] = UI_PX | (px)nearest_exact(want[i]);
  for (i = 0; i < COUNT(paints); ++i) paint_px[i] = UI_PX | (px)nearest_exact(paints[i].rgb);
  if (light_of(C.rgb[pens[1] & 255]) - light_of(C.rgb[pens[0] & 255]) < 90) { /* an odd palette: what can be told apart best */
    for (i = 1; i < ncol; ++i) {
      if (light_of(C.rgb[i]) < light_of(C.rgb[lo])) lo = i;
      if (light_of(C.rgb[i]) > light_of(C.rgb[hi])) hi = i;
    }
    pens[PEN_DARK] = UI_PX | (px)lo;
    pens[PEN_LIGHT] = UI_PX | (px)hi;
  }
  {
    const int d = light_of(C.rgb[pens[PEN_DARK] & 255]), l = light_of(C.rgb[pens[PEN_LIGHT] & 255]);
    const int m = light_of(C.rgb[pens[PEN_MID] & 255]), a = light_of(C.rgb[pens[PEN_ACC] & 255]);
    if (m - d < (l - d) / 3) pens[PEN_MID] = pens[PEN_LIGHT]; /* black letters must be readable on it */
    if (l - a < (l - d) / 3) pens[PEN_ACC] = pens[PEN_DARK];  /* and white ones on this */
  }
}

/* ---- drawing ---- */

void box(int x0, int y0, int x1, int y1, px c) {
  x0 = MAX(x0, 0);
  y0 = MAX(y0, 0);
  x1 = MIN(x1, D.w);
  y1 = MIN(y1, D.h);
  if (x0 >= x1) return;
  for (; y0 < y1; ++y0) {
    fill32(scr + y0 * scr_w + x0, x1 - x0, c);
    dirty_add(&shown, y0, x0, x1);
  }
}

void frame3d(int x0, int y0, int x1, int y1, int in) {
  const px a = pens[in ? PEN_DARK : PEN_LIGHT], b = pens[in ? PEN_LIGHT : PEN_DARK];
  box(x0, y0, x1, y0 + sy, a);
  box(x0, y0, x0 + sx, y1, a);
  box(x0, y1 - sy, x1, y1, b);
  box(x1 - sx, y0, x1, y1, b);
}

void text_fit(int x, int y, const char *s, int pen, int chars) {
  const px c = pens[pen];
  int i, j, k, l;
  for (; *s && chars-- > 0; ++s, x += FW) {
    const u8 *g = sys_glyph((u8)*s);
    if (x < 0 || x + FW > D.w) continue;
    for (j = 0; j < 8; ++j) {
      if (!g[j]) continue;
      for (l = 0; l < sy; ++l) {
        const int ty = y + j * sy + l;
        px *p = scr + ty * scr_w + x;
        if ((u32)ty >= (u32)D.h) continue;
        for (i = 0; i < 8; ++i, p += sx)
          if (g[j] & 0x80 >> i)
            for (k = 0; k < sx; ++k) p[k] = c;
        dirty_add(&shown, ty, x, x + FW);
      }
    }
  }
}
void text(int x, int y, const char *s, int pen) { text_fit(x, y, s, pen, 200); }

void icon(int x, int y, const char *const *rows, int kx, int ky, int pen) {
  int i, j;
  for (j = 0; rows[j]; ++j)
    for (i = 0; rows[j][i]; ++i)
      if (rows[j][i] != '.') box(x + i * kx, y + j * ky, x + (i + 1) * kx, y + (j + 1) * ky, rows[j][i] == 'o' ? pens[PEN_LIGHT] : pens[pen]);
}

/* ax, ay: shape of a pixel, so that the pictures are as wide as they should be */
struct ToolSize tool_size(int style, int letters, int ax, int ay) {
  struct ToolSize t;
  t.style = style;
  t.kx = sx * MAX(1, (ay + ax / 2) / MAX(ax, 1));
  t.ky = sy * MAX(1, (ax + ay / 2) / MAX(ay, 1));
  t.w = style == BAR_TEXT ? letters * FW + 3 * sx : style == BAR_ICONS ? ICON_W * t.kx + 4 * sx : ICON_W * t.kx + letters * FW + 6 * sx;
  t.h = style == BAR_TEXT ? 10 * sy : MAX(ICON_H * t.ky + 2 * sy, 10 * sy);
  return t;
}
void tool_button(int x, int y, const struct ToolSize *t, int w, int h, const char *const *rows, const char *label, int on) {
  const int iw = ICON_W * t->kx, ih = ICON_H * t->ky, pen = on ? PEN_LIGHT : PEN_DARK;
  const int ix = t->style == BAR_ICONS ? x + (w - iw) / 2 : x + 2 * sx, iy = y + (h - ih) / 2;
  int i, j, k;
  box(x, y, x + w, y + h, pens[on ? PEN_ACC : PEN_MID]);
  frame3d(x, y, x + w, y + h, on);
  if (t->style != BAR_TEXT)
    for (j = 0; rows[j]; ++j)
      for (i = 0; rows[j][i]; i = k) { /* dots of one colour together */
        const char c = rows[j][i];
        px p = pens[pen];
        int n;
        for (k = i + 1; rows[j][k] == c; ++k) {}
        if (c == '.') continue;
        for (n = 0; n < COUNT(paints); ++n)
          if (paints[n].c == c) p = paint_px[n];
        box(ix + i * t->kx, iy + j * t->ky, ix + k * t->kx, iy + (j + 1) * t->ky, p);
      }
  if (t->style != BAR_ICONS) {
    const int tx = t->style == BAR_TEXT ? x + 2 * sx : ix + iw + 2 * sx;
    text_fit(tx, y + (h - 8 * sy) / 2, label, pen, (x + w - tx) / FW);
  }
}

int strip_fits(int n, int h, int height) { return n * h <= height; }
void strip_place(struct ToolStrip *s, struct Rect r) {
  s->r = r;
  s->bar = strip_fits(s->n, s->h, r.y1 - r.y0) ? 0 : STRIP_BAR;
  s->rows = CLAMP((r.y1 - r.y0) / s->h, 1, s->n);
  s->top = CLAMP(s->top, 0, s->n - s->rows);
}
struct Rect strip_rect(const struct ToolStrip *s, int i) {
  struct Rect r = {0, 0, 0, 0};
  if (i < s->top || i >= s->top + s->rows) return r;
  r.x0 = s->r.x0, r.x1 = s->r.x1 - s->bar;
  r.y0 = s->r.y0 + (i - s->top) * s->h, r.y1 = r.y0 + s->h;
  return r;
}
/* the slider runs between two arrows, each as high as a letter and its frame */
static void strip_knob(const struct ToolStrip *s, int *a, int *b) {
  const int y0 = s->r.y0 + 10 * sy, room = s->rows * s->h - 20 * sy, size = MAX(room * s->rows / s->n, 6 * sy);
  *a = y0 + (room - size) * s->top / MAX(s->n - s->rows, 1);
  *b = *a + size;
}
void strip_show(const struct ToolStrip *s) {
  static const char *const up[] = {"..#..", ".###.", "#####", 0}, *const down[] = {"#####", ".###.", "..#..", 0};
  const int x0 = s->r.x1 - s->bar, x1 = s->r.x1, y0 = s->r.y0, y1 = y0 + s->rows * s->h;
  int i, a, b;
  for (i = s->top; i < s->top + s->rows; ++i) s->draw(i, strip_rect(s, i));
  if (!s->bar) return;
  box(x0, y0, x1, y1, pens[PEN_LIGHT]);
  for (i = 0; i < 2; ++i) {
    const int y = i ? y1 - 10 * sy : y0;
    box(x0, y, x1, y + 10 * sy, pens[PEN_MID]);
    frame3d(x0, y, x1, y + 10 * sy, 0);
    icon(x0 + 2 * sx, y + 3 * sy, i ? down : up, sx, sy, PEN_DARK);
  }
  strip_knob(s, &a, &b);
  box(x0 + sx, a, x1 - sx, b, pens[PEN_ACC]);
}
int strip_to(struct ToolStrip *s, int i) {
  const int was = s->top;
  if (i < s->top) s->top = i;
  if (i >= s->top + s->rows) s->top = i - s->rows + 1;
  return s->top != was;
}
void strip_wheel(struct ToolStrip *s, int key) {
  const int was = s->top;
  s->top = CLAMP(s->top + (key == KEY_WHEEL_UP ? -3 : 3), 0, s->n - s->rows);
  if (s->top != was) strip_show(s);
}
int strip_click(struct ToolStrip *s, const struct Ev *e) {
  const int y1 = s->r.y0 + s->rows * s->h;
  struct Ev m = *e;
  int a, b, grab, step = 0;
  u32 next = sys_ticks() + 15;
  if (!inside(&s->r, e->x, e->y) || e->y >= y1) return -1;
  if (e->x < s->r.x1 - s->bar) return (e->y - s->r.y0) / s->h + s->top;
  strip_knob(s, &a, &b);
  grab = e->y >= a && e->y < b ? e->y - a : (b - a) / 2;
  if (e->y < s->r.y0 + 10 * sy) step = -1;
  else if (e->y >= y1 - 10 * sy) step = 1;
  for (;;) {
    const int was = s->top, most = s->n - s->rows;
    if (step) {
      if (m.type == EV_DOWN || sys_ticks() >= next) {
        if (m.type != EV_DOWN) next = sys_ticks() + 4; /* held: goes on */
        s->top = CLAMP(s->top + step, 0, most);
      }
    } else if (m.type == EV_DOWN || m.type == EV_MOVE) {
      const int room = s->rows * s->h - 20 * sy - (b - a);
      s->top = CLAMP(((m.y - grab - s->r.y0 - 10 * sy) * most + room / 2) / MAX(room, 1), 0, most);
    }
    if (s->top != was) strip_show(s), flush();
    if (step) {
      if (!sys_event(&m, 0)) m.type = EV_NONE, sys_frame();
    } else
      while (!sys_event(&m, 1)) {}
    if (m.type == EV_UP) return -1;
    if (step && m.type == EV_DOWN) m.type = EV_NONE;
  }
}

#define MAXUNDER 12
static struct { struct Rect r; px *p; } unders[MAXUNDER];
static int nunder;
void under_save(struct Rect r) {
  int y, w;
  px *p;
  r.x0 = MAX(r.x0, 0);
  r.y0 = MAX(r.y0, 0);
  r.x1 = MIN(r.x1, D.w);
  r.y1 = MIN(r.y1, D.h);
  w = r.x1 - r.x0;
  p = w > 0 && r.y1 > r.y0 ? mem_get((u32)(w * (r.y1 - r.y0)) * 4) : 0;
  if (nunder == MAXUNDER) --nunder;
  unders[nunder].r = r;
  unders[nunder++].p = p;
  if (p)
    for (y = r.y0; y < r.y1; ++y) copy_mem(p + (y - r.y0) * w, scr + y * scr_w + r.x0, (u32)w * 4);
}
void under_back(void) {
  struct Rect r;
  px *p;
  int y, w;
  if (!nunder) return;
  r = unders[--nunder].r;
  p = unders[nunder].p;
  w = r.x1 - r.x0;
  if (!p) return;
  for (y = r.y0; y < r.y1; ++y) {
    copy_mem(scr + y * scr_w + r.x0, p + (y - r.y0) * w, (u32)w * 4);
    dirty_add(&shown, y, r.x0, r.x1);
  }
  mem_put(p);
}

int inside(const struct Rect *r, int x, int y) { return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1; }

/* ---- panels ---- */

#define UX(v) ((v) * 4 * sx)
#define UY(v) ((v) * sy)
#define TITLE_H 11

static struct Gad *active; /* the string or number that gets the keys */
static char edit[PATH];
static int edit_n, edit_at;

struct Rect gad_rect(const struct Panel *p, const struct Gad *g) {
  struct Rect r;
  r.x0 = p->x + UX(g->x);
  r.y0 = p->y + UY(g->y + TITLE_H);
  r.x1 = r.x0 + UX(g->w);
  r.y1 = r.y0 + UY(g->h);
  return r;
}

static void label_before(const struct Gad *g, struct Rect r) {
  if (g->text) text(r.x0 - str_len(g->text) * FW - 4 * sx, r.y0 + 2 * sy, g->text, PEN_DARK);
}

void gad_draw(struct Panel *p, struct Gad *g) {
  struct Rect r = gad_rect(p, g);
  char b[16];
  const int cy = r.y0 + (r.y1 - r.y0 - FH) / 2;
  switch (g->type) {
    case GD_TEXT:
      if (g->w) box(r.x0, r.y0, r.x1, r.y1, pens[PEN_MID]);
      text_fit(r.x0, r.y0, g->s ? g->s : g->text, PEN_DARK, g->w ? g->w / 2 : 200);
      break;
    case GD_LINE: frame3d(r.x0, r.y0, r.x1, r.y0 + 2 * sy, 1); break;
    case GD_BUTTON:
      box(r.x0, r.y0, r.x1, r.y1, pens[PEN_MID]);
      frame3d(r.x0, r.y0, r.x1, r.y1, 0);
      text(r.x0 + (r.x1 - r.x0 - str_len(g->text) * FW) / 2, cy, g->text, PEN_DARK);
      break;
    case GD_CHECK:
    case GD_RADIO: {
      const int on = g->type == GD_CHECK ? *g->v != 0 : *g->v == g->lo;
      box(r.x0, r.y0, r.x1, r.y1, on ? pens[PEN_ACC] : pens[PEN_MID]);
      frame3d(r.x0, r.y0, r.x1, r.y1, on);
      if (on) box(r.x0 + 5 * sx, r.y0 + 3 * sy, r.x1 - 5 * sx, r.y1 - 3 * sy, pens[PEN_LIGHT]);
      text(r.x1 + 4 * sx, r.y0 + sy, g->text, PEN_DARK);
      break;
    }
    case GD_SLIDE: {
      const int w = r.x1 - r.x0 - 4 * sx, at = g->hi > g->lo ? (CLAMP(*g->v, g->lo, g->hi) - g->lo) * (w - 6 * sx) / (g->hi - g->lo) : 0;
      label_before(g, r);
      box(r.x0, r.y0, r.x1 + 5 * FW, r.y1, pens[PEN_MID]);
      box(r.x0 + 2 * sx, r.y0 + sy, r.x0 + 2 * sx + at, r.y1 - sy, pens[PEN_ACC]);
      frame3d(r.x0, r.y0, r.x1, r.y1, 1);
      box(r.x0 + 2 * sx + at, r.y0 + sy, r.x0 + 8 * sx + at, r.y1 - sy, pens[PEN_LIGHT]);
      box(r.x0 + 7 * sx + at, r.y0 + sy, r.x0 + 8 * sx + at, r.y1 - sy, pens[PEN_DARK]);
      str_num(b, *g->v);
      text(r.x1 + 4 * sx, cy, b, PEN_DARK);
      break;
    }
    case GD_NUM:
    case GD_STR: {
      const int room = (r.x1 - r.x0) / FW - 1;
      const char *s = b;
      int from = 0;
      label_before(g, r);
      box(r.x0, r.y0, r.x1, r.y1, pens[PEN_LIGHT]);
      frame3d(r.x0, r.y0, r.x1, r.y1, 1);
      if (active == g) {
        s = edit;
        if (edit_at >= room) from = edit_at - room + 1;
        box(r.x0 + 4 * sx + (edit_at - from) * FW, r.y0 + sy, r.x0 + 4 * sx + (edit_at - from + 1) * FW, r.y1 - sy, pens[PEN_MID]);
      } else if (g->type == GD_NUM) str_num(b, *g->v);
      else s = g->s;
      text_fit(r.x0 + 4 * sx, cy, s + MIN(from, str_len(s)), PEN_DARK, room);
      break;
    }
    default:
      if (g->draw) g->draw(g, r);
  }
}

static void panel_draw(struct Panel *p) {
  const int x1 = p->x + UX(p->w), y1 = p->y + UY(p->h + TITLE_H);
  int i;
  box(p->x, p->y, x1, y1, pens[PEN_MID]);
  box(p->x, p->y, x1, p->y + UY(TITLE_H - 1), pens[PEN_ACC]);
  text_fit(p->x + 4 * sx, p->y + sy, p->title, PEN_LIGHT, p->w / 2 - 1);
  frame3d(p->x, p->y, x1, y1, 0);
  for (i = 0; i < p->n; ++i) gad_draw(p, &p->g[i]);
}

static void panel_open(struct Panel *p) {
  struct Rect r;
  const int w = UX(p->w), h = UY(p->h + TITLE_H);
  if (!p->placed) {
    p->x = (D.w - w) / 2;
    p->y = p->top ? UY(12) : (D.h - h) / 2;
  }
  p->x = CLAMP(p->x, 0, MAX(D.w - w, 0));
  p->y = CLAMP(p->y, 0, MAX(D.h - h, 0));
  p->placed = 1;
  r.x0 = p->x;
  r.y0 = p->y;
  r.x1 = p->x + w;
  r.y1 = p->y + h;
  under_save(r);
  panel_draw(p);
}

void ui_redraw(struct Panel *p) { panel_draw(p); }

static void edit_begin(struct Gad *g) {
  active = g;
  if (g->type == GD_NUM) str_num(edit, *g->v);
  else {
    int i;
    for (i = 0; g->s[i] && i < PATH - 1; ++i) edit[i] = g->s[i];
    edit[i] = 0;
  }
  edit_n = edit_at = str_len(edit);
}

static int call_hit(struct Panel *p, struct Gad *g) { return p->hit ? p->hit(p, g) : g->type == GD_BUTTON ? g->id : 0; }

static int edit_end(struct Panel *p, int take) {
  struct Gad *g = active;
  int i;
  if (!g) return 0;
  active = 0;
  if (take) {
    if (g->type == GD_NUM) *g->v = CLAMP(str_val(edit), g->lo, g->hi);
    else {
      for (i = 0; edit[i] && i < g->hi - 1; ++i) g->s[i] = edit[i];
      g->s[i] = 0;
    }
  }
  gad_draw(p, g);
  return take ? call_hit(p, g) : 0;
}

static void edit_key(struct Panel *p, struct Ev *e) {
  int i;
  const int k = e->key;
  if (k == KEY_LEFT) edit_at = e->qual & Q_SHIFT ? 0 : MAX(edit_at - 1, 0);
  else if (k == KEY_RIGHT) edit_at = e->qual & Q_SHIFT ? edit_n : MIN(edit_at + 1, edit_n);
  else if (k == KEY_BS && edit_at) {
    for (i = --edit_at; i < edit_n; ++i) edit[i] = edit[i + 1];
    --edit_n;
  } else if (k == KEY_DEL && edit_at < edit_n) {
    for (i = edit_at; i < edit_n; ++i) edit[i] = edit[i + 1];
    --edit_n;
  } else if ((k | 32) == 'x' && e->qual & Q_AMIGA) edit_n = edit_at = edit[0] = 0;
  else if (k >= 32 && k < 256 && k != 127 && edit_n < MIN(active->type == GD_NUM ? 8 : active->hi, PATH) - 1) {
    if (active->type == GD_NUM && k != '-' && (k < '0' || k > '9')) return;
    for (i = ++edit_n; i > edit_at; --i) edit[i] = edit[i - 1];
    edit[edit_at++] = (char)k;
  }
  gad_draw(p, active);
}

static int press_button(struct Panel *p, struct Gad *g) { /* pressed until the mouse button is released */
  const struct Rect r = gad_rect(p, g);
  struct Ev e;
  int in = 1;
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
  flush();
  for (;;) {
    if (!sys_event(&e, 1)) continue;
    if (e.type == EV_MOVE && inside(&r, e.x, e.y) != in) {
      in = !in;
      frame3d(r.x0, r.y0, r.x1, r.y1, in);
      flush();
    }
    if (e.type == EV_UP) break;
  }
  frame3d(r.x0, r.y0, r.x1, r.y1, 0);
  return in ? call_hit(p, g) : 0;
}

static int slide(struct Panel *p, struct Gad *g, struct Ev *first) {
  const struct Rect r = gad_rect(p, g);
  const int w = r.x1 - r.x0 - 10 * sx, range = g->hi - g->lo;
  struct Ev e = *first;
  int out = 0;
  if (range <= 0) return 0;
  do {
    const int v = g->lo + (CLAMP(e.x - r.x0 - 5 * sx, 0, w) * range + w / 2) / w;
    if (v != *g->v) {
      *g->v = v;
      gad_draw(p, g);
      out = call_hit(p, g);
      flush();
    }
    while (!sys_event(&e, 1)) {}
  } while (e.type != EV_UP && !out);
  return out;
}

static void panel_drag(struct Panel *p, struct Ev *first) {
  struct Ev e;
  int dx = first->x - p->x, dy = first->y - p->y;
  for (;;) {
    if (!sys_event(&e, 1)) continue;
    if (e.type == EV_UP) break;
    if (e.type != EV_MOVE) continue;
    under_back();
    p->x = e.x - dx;
    p->y = e.y - dy;
    panel_open(p);
    flush();
  }
}

static int panel_run(struct Panel *p);
void (*ui_opens)(void);
int ui_run(struct Panel *p) { /* what a script has no answer for, the user is asked; what comes of that is told as always */
  const int on = AN.on;
  int r;
  AN.on = 0;
  if (ui_opens) ui_opens();
  r = panel_run(p);
  AN.on = on;
  return r;
}
static int panel_run(struct Panel *p) {
  struct Ev e;
  struct Gad *const was = active;
  int out = 0, i;
  active = 0;
  sys_pointer(PTR_ARROW);
  panel_open(p);
  for (i = p->n - 1; i >= 0; --i)
    if (p->g[i].type == GD_STR || (p->g[i].type == GD_NUM && p->n < 4)) { /* ready to type */
      edit_begin(&p->g[i]);
      gad_draw(p, &p->g[i]);
      break;
    }
  while (!out) {
    flush();
    if (!sys_event(&e, 1)) continue;
    if (e.type == EV_KEY) {
      if (active && e.key != KEY_RET && e.key != KEY_ESC && e.key != KEY_TAB && e.key != KEY_UP && e.key != KEY_DOWN) {
        edit_key(p, &e);
        continue;
      }
      if (active && e.key == KEY_TAB) { /* on to the next one */
        struct Gad *g = active;
        out = edit_end(p, 1);
        for (i = (int)(g - p->g) + 1; i < p->n && p->g[i].type != GD_STR && p->g[i].type != GD_NUM; ++i) {}
        if (i < p->n && !out) {
          edit_begin(&p->g[i]);
          gad_draw(p, &p->g[i]);
        }
        continue;
      }
      if (e.key == KEY_RET && active) {
        out = edit_end(p, 1);
        if (out) break;
      }
      if (p->key) {
        const int r = p->key(p, &e);
        if (r >= 0) {
          out = r;
          continue;
        }
      }
      if (e.key == KEY_RET || e.key == KEY_ESC) {
        const int id = e.key == KEY_RET ? OK : CANCEL;
        if (e.key == KEY_ESC) edit_end(p, 0);
        for (i = 0; i < p->n && !(p->g[i].type == GD_BUTTON && p->g[i].id == id); ++i) {}
        if (i < p->n) out = call_hit(p, &p->g[i]);
        else if (e.key == KEY_ESC) out = CANCEL;
      }
      continue;
    }
    for (i = 0; i < p->n && !out; ++i) { /* their own gadgets also hear of time passing */
      const struct Rect r = gad_rect(p, &p->g[i]);
      struct Gad *g = &p->g[i];
      if (g->type == GD_CUSTOM && g->event && e.type == EV_TICK) out = g->event(g, r, &e);
    }
    if (e.type != EV_DOWN) continue;
    out = edit_end(p, 1);
    for (i = p->n - 1; i >= 0 && !out; --i) {
      struct Gad *g = &p->g[i];
      const struct Rect r = gad_rect(p, g);
      struct Rect wide = r;
      if (g->type == GD_CHECK || g->type == GD_RADIO) wide.x1 += (str_len(g->text) + 1) * FW;
      if (!inside(&wide, e.x, e.y)) continue;
      if (g->type == GD_BUTTON) out = press_button(p, g);
      else if (g->type == GD_CHECK) {
        *g->v = !*g->v;
        gad_draw(p, g);
        out = call_hit(p, g);
      } else if (g->type == GD_RADIO) {
        int k;
        *g->v = g->lo;
        for (k = 0; k < p->n; ++k)
          if (p->g[k].type == GD_RADIO && p->g[k].v == g->v) gad_draw(p, &p->g[k]);
        out = call_hit(p, g);
      } else if (g->type == GD_SLIDE) out = slide(p, g, &e);
      else if (g->type == GD_NUM || g->type == GD_STR) {
        edit_begin(g);
        edit_at = CLAMP((e.x - r.x0 - 4 * sx) / FW, 0, edit_n);
        gad_draw(p, g);
      } else if (g->type == GD_CUSTOM && g->event) out = g->event(g, r, &e);
      else continue;
      break;
    }
    if (i < 0 && !out && e.x >= p->x && e.x < p->x + UX(p->w) && e.y >= p->y && e.y < p->y + UY(TITLE_H)) panel_drag(p, &e);
  }
  under_back();
  flush();
  active = was;
  return out;
}

/* ---- ready-made ones ---- */

struct Answers AN;
int ui_ask(const char *t, const char *ok, const char *cancel) {
  static char line[12][64];
  struct Gad g[14];
  struct Panel p = {program, 0, 0, g, 0, 0, 0, 0, 0, 0, 0};
  int n = 0, k = 0, wide = 20;
  if (AN.on) {
    if (cancel) return 1;
    for (k = 0; t[k] && k < (int)sizeof(AN.told) - 1; ++k) AN.told[k] = t[k] == '\n' ? ' ' : t[k];
    AN.told[k] = 0, AN.failed = 1;
    return 1;
  }
  while (*t && n < 12) {
    for (k = 0; *t && *t != '\n' && k < 63; ++k) line[n][k] = *t++;
    line[n][k] = 0;
    wide = MAX(wide, k);
    while (*t && *t != '\n') ++t;
    if (*t) ++t;
    {
      const struct Gad a = TEXT(2, 4 + n * 10, line[n]);
      g[n] = a;
    }
    ++n;
  }
  wide = MIN(wide, D.w / FW - 3);
  p.w = wide * 2 + 4;
  {
    const int w = MAX(str_len(ok) * 2 + 4, 12);
    const struct Gad a = BUTTON(cancel ? 2 : p.w / 2 - w / 2, 8 + n * 10, w, ok, OK);
    g[n] = a;
  }
  p.h = 8 + n * 10 + BTN_H + 4;
  ++n;
  if (cancel) {
    const int w = MAX(str_len(cancel) * 2 + 4, 12);
    const struct Gad a = BUTTON(p.w - 2 - w, g[n - 1].y, w, cancel, CANCEL);
    g[n++] = a;
  }
  p.n = n;
  return ui_run(&p) == OK;
}
void ui_tell(const char *t) { ui_ask(t, "OK", 0); }

int ui_number(const char *title, const char *label, int *v, int lo, int hi) {
  int x = *v;
  const int l = str_len(label) * 2;
  struct Gad g[3] = {NUMBER(4 + l, 6, 16, label, &x, lo, hi), OK_CANCEL(MAX(l + 24, 40), 26)};
  struct Panel p = {title, MAX(l + 24, 40), 42, g, 3, 0, 0, 0, 0, 0, 0};
  if (AN.on && AN.at < AN.nn) return *v = CLAMP(AN.n[AN.at], lo, hi), ++AN.at, 1;
  if (ui_run(&p) != OK) return 0;
  *v = x;
  return 1;
}

/* ---- files ---- */

static struct Dirent *files;
static int nfiles, top, rows, file_rows;
static char dir[PATH], file[108];
#define MAXFILES 2000

static int after(const struct Dirent *a, const struct Dirent *b) { /* drawers first, then by name */
  const char *p = a->name, *q = b->name;
  if (a->dir != b->dir) return b->dir;
  while (*p && (*p | 32) == (*q | 32)) ++p, ++q;
  return (*p | 32) > (*q | 32);
}

static void read_dir(void) {
  int i, gap;
  top = 0;
  nfiles = files ? f_list(dir, files, MAXFILES) : 0;
  if (nfiles < 0) { /* it is not there: show the volumes */
    dir[0] = 0;
    nfiles = f_list(dir, files, MAXFILES);
  }
  nfiles = MAX(nfiles, 0);
  for (i = gap = 0; i < nfiles; ++i) { /* no icons */
    const int n = str_len(files[i].name);
    if (n > 5 && str_same(files[i].name + n - 5, ".info")) continue;
    files[gap++] = files[i];
  }
  nfiles = gap;
  for (gap = nfiles / 2; gap; gap /= 2)
    for (i = gap; i < nfiles; ++i) {
      const struct Dirent t = files[i];
      int j = i;
      for (; j >= gap && after(&files[j - gap], &t); j -= gap) files[j] = files[j - gap];
      files[j] = t;
    }
}

static void list_draw(struct Gad *g, struct Rect r) {
  const int row = 9 * sy, chars = (r.x1 - r.x0) / FW - 2;
  int i;
  (void)g;
  file_rows = rows = (r.y1 - r.y0 - 2 * sy) / row;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_LIGHT]);
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
  for (i = 0; i < rows && top + i < nfiles; ++i) {
    const struct Dirent *d = &files[top + i];
    const int y = r.y0 + sy + i * row, on = str_same(d->name, file);
    char b[16];
    if (on) box(r.x0 + sx, y, r.x1 - sx * 7, y + row, pens[PEN_ACC]);
    text_fit(r.x0 + 4 * sx, y, d->name, on ? PEN_LIGHT : d->dir ? PEN_ACC : PEN_DARK, chars - (d->dir ? 0 : 7));
    if (d->dir) str_add(b, dir[0] ? "(dir)" : "");
    else str_num(b, d->size);
    text(r.x1 - 8 * sx - str_len(b) * FW, y, b, on ? PEN_LIGHT : PEN_DARK);
  }
  { /* scroll bar */
    const int x = r.x1 - 6 * sx, h = r.y1 - r.y0 - 2 * sy, n = MAX(nfiles, 1);
    const int a = MIN(top, n) * h / n, b = MIN(top + rows, n) * h / n;
    box(x, r.y0 + sy, r.x1 - sx, r.y1 - sy, pens[PEN_MID]);
    box(x + sx, r.y0 + sy + a, r.x1 - 2 * sx, r.y0 + sy + MAX(b, a + 3 * sy), pens[PEN_ACC]);
  }
}

static struct Panel *file_panel;
static void go_dir(const char *name) { /* 0: to the parent */
  char *e = dir + str_len(dir);
  if (!name) {
    if (e > dir && e[-1] == '/') --e;
    while (e > dir && e[-1] != '/' && e[-1] != ':') --e;
    if (e > dir && e[-1] == '/') --e;
    if (e > dir && !(dir[str_len(dir) - 1] == ':')) *e = 0;
    else dir[0] = 0;
  } else if (str_len(dir) + str_len(name) < PATH - 3) {
    if (e > dir && e[-1] != ':' && e[-1] != '/') e = str_add(e, "/");
    str_add(e, name);
  }
  read_dir();
  ui_redraw(file_panel);
}

static int list_event(struct Gad *g, struct Rect r, struct Ev *e) {
  static u32 last;
  static int last_row = -1;
  const int row = (e->y - r.y0 - sy) / (9 * sy) + top;
  if (e->type != EV_DOWN) return 0;
  if (e->x >= r.x1 - 6 * sx) {
    struct Ev m = *e;
    do {
      if (m.type == EV_MOVE || m.type == EV_DOWN) {
        top = CLAMP((m.y - r.y0) * nfiles / MAX(r.y1 - r.y0, 1) - rows / 2, 0, MAX(nfiles - rows, 0));
        list_draw(g, r);
        flush();
      }
      while (!sys_event(&m, 1)) {}
    } while (m.type != EV_UP);
    return 0;
  }
  if (row < 0 || row >= nfiles) return 0;
  if (files[row].dir) {
    char n[108];
    str_add(n, files[row].name);
    last_row = -1;
    go_dir(n);
    return 0;
  }
  str_add(file, files[row].name);
  if (row == last_row && sys_ticks() - last < 30) return OK;
  last = sys_ticks();
  last_row = row;
  ui_redraw(file_panel);
  return 0;
}

static int file_hit(struct Panel *p, struct Gad *g) {
  (void)p;
  if (g->id == 10) go_dir(0);
  else if (g->id == 11) {
    dir[0] = 0;
    read_dir();
    ui_redraw(p);
  } else if (g->id == 12) { /* another drawer has been typed */
    read_dir();
    ui_redraw(p);
  } else if (g->id == OK) return file[0] ? OK : 0;
  else return g->type == GD_BUTTON ? g->id : 0;
  return 0;
}

static int file_key(struct Panel *p, struct Ev *e) {
  const int was = top;
  if (e->key == KEY_UP) top -= e->qual & Q_SHIFT ? file_rows - 1 : 1;
  else if (e->key == KEY_DOWN) top += e->qual & Q_SHIFT ? file_rows - 1 : 1;
  else if (IS_WHEEL(e->key)) top += e->key == KEY_WHEEL_UP ? -3 : 3;
  else return -1;
  top = CLAMP(top, 0, MAX(nfiles - file_rows, 0));
  if (top != was) gad_draw(p, &p->g[0]);
  return 0;
}

int ui_file(const char *title, const char *button, char *path, int must_exist, const char *ending) {
  const int w = MIN(D.w / (4 * sx) - 2, 100), lh = CLAMP(D.h / sy - 100, 72, 180);
  static char last[PATH]; /* where a file without a drawer is looked for: where the one before was */
  struct Gad g[7] = {
      CUSTOM(2, 2, w - 4, lh, 0, list_draw, list_event),
      STRING(14, lh + 6, w - 16, "Drawer", dir, PATH - 110),
      STRING(14, lh + 22, w - 16, "File", file, 100),
      BUTTON(2, lh + 38, str_len(button) * 2 + 4, button, OK),
      BUTTON(w / 2 - 12, lh + 38, 14, "Parent", 10),
      BUTTON(w / 2 + 3, lh + 38, 12, "Disks", 11),
      BUTTON(w - 18, lh + 38, 16, "Cancel", CANCEL),
  };
  struct Panel p = {title, w, lh + 54, g, 7, file_hit, file_key, 0, 0, 0, 0};
  int i, cut = 0, ok;
  if (AN.on && AN.file) {
    if (str_len(AN.file) > PATH - 12) return 0;
    str_add(path, AN.file);
    if (ending) name_ending(path, ending);
    return 1;
  }
  g[1].id = 12;
  for (i = 0; path[i]; ++i)
    if (path[i] == ':' || path[i] == '/') cut = i + 1;
  for (i = 0; i < cut; ++i) dir[i] = path[i];
  if (cut > 1 && dir[cut - 1] == '/') --i;
  dir[i] = 0;
  if (!cut) {
    if (!*last) f_here(last);
    str_add(dir, last);
  }
  for (i = 0; path[cut + i] && i < 107; ++i) file[i] = path[cut + i];
  file[i] = 0;
  if (ending) name_ending(file, ending);
  files = mem_get(MAXFILES * sizeof(*files));
  file_panel = &p;
  sys_pointer(PTR_BUSY);
  read_dir();
  for (;;) {
    char *e;
    ok = ui_run(&p) == OK;
    if (!ok) break;
    /* A name with a volume, such as PC:sun or PC:Pictures/sun, says by itself where it is. */
    for (i = cut = 0; file[i]; ++i)
      if (file[i] == ':') cut = i + 1;
    if (cut) {
      int n;
      for (; i > cut && file[i - 1] != '/'; --i) {}
      for (n = 0; n < i; ++n) dir[n] = file[n];
      if (n > cut && dir[n - 1] == '/') --n;
      dir[n] = 0;
      for (n = 0; file[i + n]; ++n) file[n] = file[i + n];
      file[n] = 0;
      if (!n) { /* only a place: show what is there */
        sys_pointer(PTR_BUSY);
        read_dir();
        continue;
      }
    }
    if (ending) name_ending(file, ending);
    e = str_add(path, dir);
    if (e > path && e[-1] != ':' && e[-1] != '/') e = str_add(e, "/");
    str_add(e, file);
    if (must_exist) break;
    i = f_open(path, 0);
    if (!i) break;
    f_close(i);
    if (ui_ask("There is a file with this name.\nReplace it?", "Replace", "Cancel")) break;
  }
  if (ok) str_add(last, dir);
  mem_put(files);
  files = 0;
  return ok;
}

/* ---- menus ---- */

struct Level { const struct Item *i; int n, on, w; struct Rect r; };

static int menu_high(void) { return 10 * sy; }

static void level_draw(const struct Level *l) {
  int k;
  box(l->r.x0, l->r.y0, l->r.x1, l->r.y1, pens[PEN_LIGHT]);
  for (k = 0; k < l->n; ++k) {
    const struct Item *m = &l->i[k];
    const int y = l->r.y0 + sy + k * menu_high(), pen = k == l->on ? PEN_LIGHT : PEN_DARK;
    if (k == l->on) box(l->r.x0 + sx, y, l->r.x1 - sx, y + menu_high(), pens[PEN_ACC]);
    if (m->check && *m->check == m->val) box(l->r.x0 + 4 * sx, y + 3 * sy, l->r.x0 + 9 * sx, y + 7 * sy, pens[pen]);
    text(l->r.x0 + FW + 4 * sx, y + sy, m->name, pen);
    if (m->sub) text(l->r.x1 - FW - 2 * sx, y + sy, ">", pen);
    else if (m->key) text(l->r.x1 - str_len(m->key) * FW - 3 * sx, y + sy, m->key, pen);
  }
  box(l->r.x0, l->r.y0, l->r.x1, l->r.y0 + sy, pens[PEN_DARK]);
  box(l->r.x0, l->r.y1 - sy, l->r.x1, l->r.y1, pens[PEN_DARK]);
  box(l->r.x0, l->r.y0, l->r.x0 + sx, l->r.y1, pens[PEN_DARK]);
  box(l->r.x1 - sx, l->r.y0, l->r.x1, l->r.y1, pens[PEN_DARK]);
}

static void level_open(struct Level *l, const struct Item *i, int x, int y, int left) {
  int k, w = 0;
  l->i = i;
  l->on = -1;
  for (k = 0; i[k].name; ++k) {
    const int n = str_len(i[k].name) + (i[k].sub ? 2 : i[k].key ? str_len(i[k].key) + 1 : 0);
    w = MAX(w, n);
  }
  l->n = k;
  w = w * FW + FW + 8 * sx;
  if (x + w > D.w) x = left > 0 && left - w >= 0 ? left - w : MAX(D.w - w, 0);
  l->r.x0 = x;
  l->r.x1 = x + w;
  l->r.y1 = MIN(y + k * menu_high() + 2 * sy, D.h);
  l->r.y0 = l->r.y1 - k * menu_high() - 2 * sy;
  under_save(l->r);
  level_draw(l);
}

int ui_menu(const struct Item *const *menus, const int *at, int n, struct Ev *first) {
  struct Level l[2];
  struct Ev e = *first;
  int open = -1, deep = 0, button = first->type == EV_DOWN, sticky = 0, cmd = 0;
  const u32 began = sys_ticks();
  l[1].on = -1;
  for (;;) {
    if (e.type == EV_MOVE || e.type == EV_DOWN || e.type == EV_UP) {
      int k, hit = -1;
      if (e.y < UY(10)) {
        for (k = 0; k < n; ++k)
          if (e.x >= at[k] && e.x < at[k + 1]) hit = k;
        if (hit >= 0 && hit != open) {
          while (deep) under_back(), --deep;
          open = hit;
          level_open(&l[deep++], menus[open], at[open], UY(10), 0);
        } else if (deep == 2) under_back(), deep = 1;
      } else {
        for (k = deep - 1; k >= 0; --k) {
          int row;
          if (!inside(&l[k].r, e.x, e.y)) continue;
          row = (e.y - l[k].r.y0 - sy) / menu_high();
          if (row >= l[k].n) row = -1;
          if (row == l[k].on) break;
          if (k == 0 && deep == 2) under_back(), deep = 1;
          l[k].on = row;
          level_draw(&l[k]);
          if (k == 0 && row >= 0 && l[0].i[row].sub) {
            level_open(&l[1], l[0].i[row].sub, l[0].r.x1 - 2 * sx, l[0].r.y0 + row * menu_high(), l[0].r.x0 + 2 * sx);
            deep = 2;
          }
          break;
        }
        if (k < 0 && deep && l[deep - 1].on >= 0) {
          l[deep - 1].on = -1;
          level_draw(&l[deep - 1]);
        }
      }
      if (e.type == EV_UP || (e.type == EV_DOWN && sticky)) {
        const struct Level *t = deep ? &l[deep - 1] : 0;
        const int parent = deep && inside(&l[0].r, e.x, e.y) && l[0].on >= 0 && l[0].i[l[0].on].sub; /* its menu stays open */
        if (t && t->on >= 0 && inside(&t->r, e.x, e.y) && !t->i[t->on].sub) {
          cmd = t->i[t->on].cmd;
          break;
        }
        /* a short click leaves the menu open */
        if (e.type == EV_UP && !sticky && button && sys_ticks() - began < 25) sticky = 1;
        else if (!parent && !(e.type == EV_DOWN && e.y < UY(10)) && !(e.type == EV_UP && sticky && e.y < UY(10))) break;
        else sticky = 1;
      }
    } else if (e.type == EV_KEY && e.key == KEY_ESC) break;
    flush();
    while (!sys_event(&e, 1)) {}
  }
  while (deep) under_back(), --deep;
  flush();
  return cmd;
}
