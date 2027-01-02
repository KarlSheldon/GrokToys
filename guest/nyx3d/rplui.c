/* What RPL shows: the windows of scripts as panels, and a console. A window is shown when its script has ended, and stays until the user closes it. */
#include "rpl.h"
#include "rplui.h"

#define UX(v) ((v) * 4 * sx) /* as in ui.c */

int rplui_open, rplui_wanted;
static struct Shown { struct Panel p; struct Gad g[UI_GADS * 2 + 2]; u8 of[UI_GADS * 2 + 2]; int win, moved_x, moved_y; char was[UI_GADS][120]; const char *e; } *S;
enum { SHOW_AGAIN = 50, RUN_LINE, GET_FILE, FORGET, LAST_LINE, NEXT_LINE };

/* ---- windows ---- */

static int after(const char *e, int wait) { /* a word has been called: what ui_run returns, or 0. wait: with what would close the panel for a moment */
  struct UiWin *const w = &ui_wins[S->win];
  int i;
  if (e) {
    S->e = e;
    return CANCEL;
  }
  if (!w->used) return CANCEL;
  if (!wait && (w->changed > 1 || rplui_wanted)) return SHOW_AGAIN;
  if (w->changed) {
    for (i = 0; i < S->p.n; ++i)
      if (S->of[i]) {
        struct UiGad *u = &w->g[S->of[i] - 1];
        if (u->type == UG_MX) S->g[i].text = ui_label(u, u->v);
        if (u->type == UG_SLIDER) S->g[i].lo = u->lo, S->g[i].hi = u->hi = MAX(u->hi, u->lo + 1), u->v = CLAMP(u->v, u->lo, u->hi);
      }
    ui_redraw(&S->p);
    w->changed &= 2;
  }
  return 0;
}
static int hit(struct Panel *p, struct Gad *g) {
  const int i = S->of[g - p->g] - 1;
  struct UiGad *u;
  if (i < 0) return g->id == CANCEL ? CANCEL : 0;
  u = &ui_wins[S->win].g[i];
  if (u->off) return SHOW_AGAIN; /* as it was */
  if (u->type == UG_STRING) { /* leaving it is no change */
    int k = 0;
    while (u->s[k] && u->s[k] == S->was[i][k]) ++k;
    if (u->s[k] == S->was[i][k]) return 0;
    str_add(S->was[i], u->s);
  }
  if (u->type == UG_MX) {
    const int n = ui_labels(u);
    if (n) u->v = (CLAMP(u->v, 0, n - 1) + 1) % n;
    ui_wins[S->win].changed |= 1;
  }
  return after(rpl_call_gad(S->win, i), u->type == UG_SLIDER);
}
static void no_draw(struct Gad *g, struct Rect r) { (void)g, (void)r; }
static int back_event(struct Gad *g, struct Rect r, struct Ev *e) { /* the mouse beside the gadgets, and time */
  const struct UiWin *w = &ui_wins[S->win];
  const int x = (e->x - r.x0) * w->w / MAX(r.x1 - r.x0, 1), y = (e->y - r.y0) * w->h / MAX(r.y1 - r.y0, 1);
  int out;
  (void)g;
  if (e->type == EV_TICK) {
    if (w->changed > 1 || rplui_wanted) return SHOW_AGAIN;
    if (w->call < 0 || (x == S->moved_x && y == S->moved_y) || !inside(&r, e->x, e->y)) return 0;
    S->moved_x = x, S->moved_y = y;
    return after(rpl_call_win(S->win, x, y, 1), 1);
  }
  if (w->call < 0 || e->type != EV_DOWN || e->button) return 0;
  if ((out = after(rpl_call_win(S->win, x, y, 2), 1)) != 0) return out;
  for (;;) {
    struct Ev k;
    if (sys_event(&k, 1) && k.type == EV_UP) break;
  }
  return after(rpl_call_win(S->win, x, y, 3), 0);
}
static struct Gad *add(int type, int of, int x, int y, int w, int h, const char *t) {
  static const struct Gad none;
  struct Gad *g = &S->g[S->p.n];
  *g = none;
  g->type = type, g->x = x, g->y = y, g->w = w, g->h = h, g->text = t;
  S->of[S->p.n++] = (u8)of;
  return g;
}
const char *rplui_window(int win) { /* its units are pixels of a display with 640 x 256 */
  struct UiWin *w = &ui_wins[win];
  struct Shown *const was = S;
  const char *e;
  int i, r, px_ = 0, py_ = 0, placed = 0;
  struct Shown *s = mem_get(sizeof(*s));
  if (!s) return no_memory;
  S = s, s->win = win;
  for (i = 0; i < w->n; ++i) str_add(s->was[i], w->g[i].s);
  do {
    const int most = (D.w - UX(4)) / UX(1), wide = CLAMP(w->w / 4, 20, most), high = CLAMP(w->h, 20, 220);
    static const struct Panel none;
    struct Gad *g;
    s->p = none, s->p.g = s->g, s->p.title = w->title, s->p.w = wide, s->p.h = high + 16, s->p.hit = hit;
    if (placed) s->p.x = px_, s->p.y = py_, s->p.placed = 1;
    w->changed = 0;
    g = add(GD_CUSTOM, 0, 0, 0, wide, high, 0), g->draw = no_draw, g->event = back_event;
    for (i = 0; i < w->n; ++i) {
      struct UiGad *u = &w->g[i];
      const int x = CLAMP(u->x / 4, 0, wide - 2), y = CLAMP(u->y, 0, high), gw = CLAMP(u->w / 4, 2, wide - x), len = str_len(u->label) * 2;
      if (u->type && u->type != UG_BUTTON && len) add(GD_TEXT, 0, MAX(x - len - 1, 0), y + 2, 0, 8, u->label);
      switch (u->type) {
        case UG_BUTTON: g = add(GD_BUTTON, i + 1, x, y, gw, BTN_H, u->label), g->id = 100 + i; break;
        case UG_CHECK: g = add(GD_CHECK, i + 1, x, y, 4, 10, ""), g->v = &u->v; break;
        case UG_TEXT: add(GD_TEXT, 0, x, y + 2, gw, 8, u->s); break;
        case UG_STRING: g = add(GD_STR, i + 1, x, y, gw, BTN_H, 0), g->s = u->s, g->hi = (int)sizeof(u->s); break;
        case UG_SLIDER:
          if (u->hi <= u->lo) u->hi = u->lo + 1;
          u->v = CLAMP(u->v, u->lo, u->hi);
          g = add(GD_SLIDE, i + 1, x, y, CLAMP(gw, 12, MAX(wide - x - 11, 12)), BTN_H, 0), g->v = &u->v, g->lo = u->lo, g->hi = u->hi;
          break;
        case UG_MX: g = add(GD_BUTTON, i + 1, x, y, gw, BTN_H, ui_label(u, u->v)), g->id = 100 + i; break;
        default: break;
      }
    }
    add(GD_BUTTON, 0, MAX((wide - 14) / 2, 0), high + 2, 14, BTN_H, "Close")->id = CANCEL;
    ++rplui_open;
    r = ui_run(&s->p);
    --rplui_open;
    px_ = s->p.x, py_ = s->p.y, placed = 1;
    if (rplui_wanted && !rplui_open && rpl_host.redraw) rplui_wanted = 0, rpl_host.redraw();
  } while (r == SHOW_AGAIN && !s->e && w->used);
  e = s->e;
  S = was;
  mem_put(s);
  return e;
}

/* ---- the console ---- */

#define ROWS 60
#define WIDE 76
static char rows[ROWS][WIDE + 1];
static int nrows, row_at; /* row_at: letters in the last one */
static void log_text(const char *s) {
  int i;
  for (; *s; ++s) {
    if (!nrows || *s == '\n' || row_at == WIDE) {
      if (nrows == ROWS) {
        for (i = 1; i < ROWS; ++i) copy_mem(rows[i - 1], rows[i], WIDE + 1);
        --nrows;
      }
      rows[nrows++][0] = 0, row_at = 0;
      if (*s == '\n') continue;
    }
    rows[nrows - 1][row_at++] = *s >= ' ' ? *s : ' ', rows[nrows - 1][row_at] = 0;
  }
}
static void log_line(const char *s) { /* in a line of its own */
  if (row_at) log_text("\n");
  log_text(s);
  if (row_at) log_text("\n");
}
static void log_draw(struct Gad *g, struct Rect r) {
  const int n = (r.y1 - r.y0 - 4 * sy) / FH, last = nrows - !row_at;
  int i;
  (void)g;
  box(r.x0, r.y0, r.x1, r.y1, pens[PEN_LIGHT]);
  frame3d(r.x0, r.y0, r.x1, r.y1, 1);
  for (i = 0; i < n; ++i)
    if (last - n + i >= 0) text_fit(r.x0 + 4 * sx, r.y0 + 2 * sy + i * FH, rows[last - n + i], PEN_DARK, (r.x1 - r.x0) / FW - 1);
}
static int console_hit(struct Panel *p, struct Gad *g) {
  (void)p;
  if (g->type == GD_STR) return *g->s ? RUN_LINE : 0;
  return g->id;
}
static int console_key(struct Panel *p, struct Ev *e) {
  (void)p;
  return e->key == KEY_UP ? LAST_LINE : e->key == KEY_DOWN ? NEXT_LINE : -1;
}
int rplui_result(const char *e) { /* after a script: 1 when it has printed something, which is in the console now */
  const int some = rpl_has_printed();
  if (some) log_text(rpl_printed());
  if (e) log_line(e), ui_tell(e);
  return some;
}
void rplui_console(void) {
  static char past[8][200], line[200], file[PATH];
  static int npast, x, y, placed;
  int at = npast, r;
  if (!nrows) log_line("RPL. WORDS shows all words, .S what is on the stack.");
  do {
    const int wide = MIN(WIDE * 2 + 6, (D.w - UX(4)) / UX(1)), high = MIN(104, (D.h / sy - 70) / 8 * 8);
    struct Gad g[] = {CUSTOM(2, 3, wide - 4, high, 0, log_draw, 0), STRING(2, high + 7, wide - 4, 0, line, (int)sizeof(line)), BUTTON(2, high + 23, 16, "Run", RUN_LINE), BUTTON(20, high + 23, 16, "File...", GET_FILE),
                      BUTTON(38, high + 23, 26, "Forget words", FORGET), BUTTON(wide - 18, high + 23, 16, "Close", CANCEL)};
    struct Panel p = {"RPL", wide, high + 39, g, COUNT(g), console_hit, console_key, x, y, placed, 0};
    r = ui_run(&p);
    x = p.x, y = p.y, placed = 1;
    if (r == RUN_LINE && *line) {
      const char *e;
      char said[600];
      int i;
      log_line(line);
      if (!npast || !str_same(past[npast - 1], line)) {
        if (npast == COUNT(past)) {
          for (i = 1; i < npast; ++i) copy_mem(past[i - 1], past[i], sizeof(past[0]));
          --npast;
        }
        str_add(past[npast++], line);
      }
      at = npast;
      e = rpl_line(line);
      if (rpl_has_printed()) log_text(rpl_printed());
      if (e) log_line(e);
      else if (*rpl_stack(said, sizeof(said))) log_line(said);
      *line = 0;
    } else if (r == GET_FILE) {
      if (ui_file("RPL Script", "Run", file, 1, 0)) log_line(file), rplui_result(rpl_file(file));
    } else if (r == FORGET) rpl_reset(), log_line("All is forgotten but the words that are built in.");
    else if (r == LAST_LINE && at > 0) str_add(line, past[--at]);
    else if (r == NEXT_LINE) {
      at = MIN(at + 1, npast), *line = 0;
      if (at < npast) str_add(line, past[at]);
    }
  } while (r != CANCEL);
}
