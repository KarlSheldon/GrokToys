/* The program: layout, tools, commands, keys. */
#include "app.h"
#include "reel.h"
#include "rexx.h"

const char program[] = "NyxPaint", version[] = "NyxPaint 1.1";
const char version_tag[] __attribute__((used, aligned(4))) = "$VER: NyxPaint 1.1 (2.1.2027)";
const char *app_trouble;

enum { T_DOT, T_FREE, T_LINE, T_CURVE, T_FILL, T_AIR, T_RECT, T_CIRC, T_ELL, T_POLY, T_BRUSH, T_TEXT, T_GRID, T_SYM, T_MAG, T_ZOOM, T_UNDO, T_CLR, NTOOLS };

enum {
  C_NONE, C_LOAD, C_SAVE, C_SAVE_HAM8, C_SAVE_HAM6, C_SAVE_PNG, C_SAVE_JPEG, C_SAVE_PDF, C_DELETE, C_FLIPH, C_FLIPV, C_SWAP, C_COPY_SPARE, C_MERGE_F, C_MERGE_B, C_DEL_PAGE, C_SIZE, C_SHOW,
  C_FORMAT, C_ABOUT, C_QUIT,
  C_BLOAD, C_BSAVE, C_BSAVE_PNG, C_BSAVE_JPEG, C_BCOPY, C_BPASTE, C_BRESTORE, C_BTO_SPARE, C_BSWAP, C_MORPH, C_STRETCH, C_HALVE, C_DOUBLE, C_DOUBLEX, C_DOUBLEY, C_BSIZE,
  C_BFLIPX, C_BFLIPY, C_OUTLINE, C_TRIM, C_ROT90, C_ROTATE, C_SHEAR, C_BENDH, C_BENDV, C_HANDLE, C_PLACE, C_SOLID, C_BTRANS, C_BG_FG, C_BG_X_FG,
  C_BREMAP, C_BPAL, C_FRAME_ONLY, C_BFREE, C_PATTERN,
  C_MODE, /* and the next ones */
  C_ALOAD = C_MODE + NMODES, C_ASAVE, C_SOUND, C_AAPPEND, C_MOVE, C_CAMERA, C_ABLOAD, C_ABSAVE, C_ABPICK, C_ABSET, C_ABUSE, C_ABFREE, C_ADD, C_ADDN, C_COPYF, C_DELF, C_DELR, C_DELALL, C_TURNF,
  C_SETF, C_ASET, C_PANEL, C_GOTO, C_AGAIN, C_PLAY, C_ONCE, C_PING, C_BACK, C_ONCE_B, C_PREV, C_NEXT, C_FIRST, C_LAST, C_PREVC, C_NEXTC, C_MARK_S, C_MARK_E, C_OWN_PAL, C_ONE_PAL, C_PAL_TO, C_DELAY,
  C_MIXER, C_RANGES, C_CYCLE, C_PRESTORE, C_PDEFAULT, C_PLOAD, C_PSAVE, C_ARRANGE, C_TRUE, C_RECOMPUTE, C_XCHG, C_RANGE_REV,
  C_STENCIL, C_REMAKE, C_LOCKFG, C_SREVERSE, C_STENCIL_ON, C_SSHOW, C_SPAINT, C_SFREE, C_SLOAD, C_SSAVE, C_LIGHT, C_LIGHT_ON, C_FIX, C_UNFIX, C_EFFECTS,
  C_AA0, C_AA1, C_AA2, C_AANEXT, C_PROCESS, C_TRANS, C_PERSP, C_PRESET, C_PFILL, C_PSET, C_TEXTURE, C_TLOAD, C_TBRUSH, C_TINVERT, C_MEDIUM,
  C_RECORD, C_REPLAY, C_MLOAD, C_MSAVE, C_REXX, C_REXX_AGAIN,
  C_COORDS, C_FASTFB, C_MULTI, C_SQUARE, C_EXCL, C_AUTOT, C_AUTOG, C_ORIGIN, C_PREFS, C_BAR_BOTH, C_BAR_ICONS, C_BAR_TEXT,
  C_UNDO, C_REDO, C_CLEAR, C_MAGNIFY, C_ZOOMIN, C_ZOOMOUT, C_GRID, C_GRID_HERE, C_SYMMETRY, C_BARS, C_BAR, C_MEMORY, C_TOOL, /* and the tools, twice */
  C_LAST_ONE = C_TOOL + NTOOLS * 2
};

static int quit;
static int tool = T_FREE, filled, last_command;
static int toolbox_on = 1, bar_on = 1, panel_on, wand_kind; /* wand_kind: the brush selector: 0 rectangle, 1 polygon, 2 freehand, 3 wand */
static int cycling, painting_stencil, recording;
static u32 cycle_start;
static int mem_shown;

/* ---- views of the page ---- */

static struct View { struct Rect r; int px, py, zoom; } view[2];
static int nviews = 1, magnified, zoom = 4, unmagnified_x;
static struct Rect bar, tbox, apanel;
static int bar_choice, bar_style; /* of the toolbox: what the user chose, and what that is on this display */
static char info[80], note[80];

static int clamp_origin(int at, int page, int shown_) { return CLAMP(at, 0, MAX(page - shown_, 0)); }

static void layout(void) {
  struct Rect r = {0, 0, D.w, D.h};
  int tw = D.w >= 640 && sx == 1 ? 50 : 30 * sx;
  bar_style = bar_choice ? bar_choice : D.w >= 600 ? BAR_BOTH : BAR_ICONS;
  tw = MAX(tw, tool_size(bar_style, 5, D.ax, D.ay).w + STRIP_BAR + 2 * sx);
  bar.x0 = bar.y0 = 0;
  bar.x1 = D.w;
  bar.y1 = bar_on ? 10 * sy : 0;
  r.y0 = bar.y1;
  tbox = r;
  tbox.x0 = toolbox_on ? D.w - tw : D.w;
  r.x1 = tbox.x0;
  apanel = r;
  apanel.y0 = panel_on ? D.h - 13 * sy : D.h;
  r.y1 = apanel.y0;
  if (magnified) {
    nviews = 2;
    view[0].r = view[1].r = r;
    view[0].r.x1 = ((r.x1 - r.x0) / 3 + 15) & ~15;
    view[1].r.x0 = view[0].r.x1 + 2 * sx;
    view[0].zoom = 1;
    view[1].zoom = zoom;
  } else {
    nviews = 1;
    view[0].r = r;
    view[0].zoom = 1;
  }
  {
    int i;
    for (i = 0; i < nviews; ++i) {
      struct View *v = &view[i];
      v->px = clamp_origin(v->px, P.w, (v->r.x1 - v->r.x0) / v->zoom);
      v->py = clamp_origin(v->py, P.h, (v->r.y1 - v->r.y0) / v->zoom);
    }
  }
}

static void all_dirty(void) { /* everything has to be sent to the display again */
  int y;
  dirty_none(&shown);
  for (y = 0; y < D.h; ++y) dirty_add(&shown, y, 0, D.w);
}

static void view_rows(const struct View *v, int y, const px *row, int lo, int hi) { /* page row y, pixels lo to hi */
  const int z = v->zoom, w = v->r.x1 - v->r.x0;
  int a = MAX(lo - v->px, 0), b = MIN(hi - v->px, (w + z - 1) / z), k, sy0 = v->r.y0 + (y - v->py) * z;
  if (y < v->py || sy0 >= v->r.y1 || a >= b) return;
  for (k = 0; k < z && sy0 + k < v->r.y1; ++k) {
    px *to = scr + (sy0 + k) * scr_w + v->r.x0 + a * z;
    const px *from = row + v->px + a;
    int n = b - a, room = w - a * z;
    if (z == 1) { /* only what is different: sending it costs much more than comparing */
      n = MIN(n, room);
      if (n > 0) {
        const int same = same_longs(to, from, n);
        to += same, from += same, n -= same, a += same;
      }
      while (n > 0 && to[n - 1] == from[n - 1]) --n;
      if (!n) return;
      copy_mem(to, from, (u32)n * 4);
      dirty_add(&shown, sy0, v->r.x0 + a, v->r.x0 + a + n);
      return;
    } else if (k) copy_mem(to, to - scr_w, (u32)MIN(n * z, room) * 4);
    else
      for (; n > 0; --n, ++from, room -= z) {
        int i;
        for (i = 0; i < z && i < room; ++i) *to++ = *from;
      }
    dirty_add(&shown, sy0 + k, v->r.x0 + a * z, MIN(v->r.x0 + b * z, v->r.x1));
  }
}

static void views_all(void) {
  int i, y;
  for (i = 0; i < nviews; ++i) {
    const struct View *v = &view[i];
    const int w = MIN((P.w - v->px) * v->zoom, v->r.x1 - v->r.x0), h = MIN((P.h - v->py) * v->zoom, v->r.y1 - v->r.y0);
    if (v->r.x0 + w < v->r.x1) box(v->r.x0 + w, v->r.y0, v->r.x1, v->r.y1, pens[PEN_DARK]);
    if (v->r.y0 + h < v->r.y1) box(v->r.x0, v->r.y0 + h, v->r.x0 + w, v->r.y1, pens[PEN_DARK]);
  }
  if (nviews == 2) box(view[0].r.x1, view[0].r.y0, view[1].r.x0, view[0].r.y1, pens[PEN_LIGHT]);
  for (y = 0; y < P.h; ++y) {
    int need = 0;
    for (i = 0; i < nviews; ++i) need |= y >= view[i].py && view[i].r.y0 + (y - view[i].py) * view[i].zoom < view[i].r.y1;
    if (!need) continue;
    {
      const px *row = light_row(y, P.work + y * P.w);
      for (i = 0; i < nviews; ++i) view_rows(&view[i], y, row, 0, P.w);
    }
  }
  dirty_none(&fresh);
}

static void refresh(void) { /* what has changed on the page */
  int y, i;
  for (y = fresh.y0; y < fresh.y1; ++y) {
    const px *row;
    if (fresh.lo[y] >= fresh.hi[y]) continue;
    row = light_row(y, P.work + y * P.w);
    for (i = 0; i < nviews; ++i) view_rows(&view[i], y, row, fresh.lo[y], fresh.hi[y]);
  }
  dirty_none(&fresh);
  flush();
}

/* ---- the toolbox ---- */

static const char *const ic_dot[] = {"...........", ".##........", ".rr..##....", ".....bb....", ".........##", ".##......gg", ".oo........", "......##...", "......pp...", 0};
static const char *const ic_free[] = {"........##.", ".......#yo#", "......#yo#.", ".....#yo#..", "....#yo#...", "...#yo#....", "..#no#.....", "..##.......", ".#.........", 0};
static const char *const ic_line[] = {"##.........", ".bb........", "..bb.......", "....bb.....", ".....bb....", ".......bb..", "........bb.", ".........##", "...........", 0};
static const char *const ic_curve[] = {"...........", "....bbb....", "..bb...bb..", ".b.......b.", ".b.......b.", "b.........b", "b.........b", "#.........#", "...........", 0};
static const char *const ic_fill[] = {"....#......", "...#.#.....", "..#www#....", ".#wwwww#...", "#ccccccc#b.", ".#ccccc#.bb", "..#ccc#..bb", "...#c#...bb", "....#.....b", 0};
static const char *const ic_air[] = {"b.b..###...", ".b.b.#s#...", "b.b.#####..", ".b..#rrr#..", "b...#rrr#..", "....#www#..", "....#rrr#..", "....#rrr#..", "....#####..", 0};
static const char *const ic_rect[] = {"###########", "#.........#", "#........c#", "#......ccc#", "#....ccccc#", "#..ccccccc#", "#ccccccccc#", "#ccccccccc#", "###########", 0};
static const char *const ic_circ[] = {"...#####...", ".##.....##.", "#........c#", "#......ccc#", "#....ccccc#", "#..ccccccc#", "#ccccccccc#", ".##ccccc##.", "...#####...", 0};
static const char *const ic_ell[] = {"...........", "...#####...", ".##....c##.", "#....cccccc", "#..cccccccc", ".##ccccc##.", "...#####...", "...........", "...........", 0};
static const char *const ic_poly[] = {"..#........", "..##.....##", ".#.c#..##c#", ".#...##ccc#", "#...ccccc#.", "#.ccccccc#.", "##cccccc#..", "..###ccc#..", ".....###...", 0};
static const char *const ic_brush[] = {"rr.rr.rr.rr", "r.........r", "...........", "r...###...r", "r...#y#...r", "....###....", "r.........r", "rr.rr.rr.rr", "...........", 0};
static const char *const ic_poly_brush[] = {"..rr.......", "....rr.....", ".r....rr...", ".r......rr.", "r........r.", "..........r", "r..........", ".rr.rr.rr.r", "...........", 0};
static const char *const ic_wand[] = {"......y.y.y", ".......o.y.", "......y.y.o", ".....##.y..", "....##.....", "...##......", "..##.......", ".##........", "##.........", 0};
static const char *const ic_free_brush[] = {"...rr.rr...", "..r.....r..", "........r..", ".r.........", ".r.....r...", ".......r...", "..r......r.", "...rr.rr.r.", "...........", 0};
static const char *const ic_text[] = {".....#.....", "....#b#....", "....#b#....", "...#b#b#...", "...#b.b#...", "..#bbbbb#..", "..#b###b#..", ".#b#...#b#.", ".##.....##.", 0};
static const char *const ic_grid[] = {"..b...b...b", "bbbbbbbbbbb", "..b...b...b", "..b...b...b", "..b...b...b", "bbbbbbbbbbb", "..b...b...b", "..b...b...b", "..b...b...b", 0};
static const char *const ic_sym[] = {".....r.....", ".p...r...o.", "..p..r..o..", "...p.r.o...", "gggggwbbbbb", "...c.y.n...", "..c..y..n..", ".c...y...n.", ".....y.....", 0};
static const char *const ic_mag[] = {"..####.....", ".#cccc#....", "#cwccc#....", "#ccccc#....", "#ccccc#....", ".#cccc##...", "..####nn#..", "......#nn#.", ".......###.", 0};
static const char *const ic_zoom[] = {"..####.....", ".#cccc#.r..", "#cccccc#r..", "#cccccrrrrr", "#cccccc#r..", ".#cccc#.r..", "..####.....", "....##.....", "....##.....", 0};
static const char *const ic_undo[] = {"...#.......", "..##.......", ".#r#######.", "#rrrrrrrrr#", ".#r####rrr#", "..##...#rr#", "...#..##rr#", ".....#rrr#.", ".....####..", 0};
static const char *const ic_clr[] = {".....#####.", "....#rrrr##", "...#rrrr#r#", "..#rrrr#r#.", ".#wwww#r#..", "#wwww#w#...", "#####w#....", ".####......", "...........", 0};
static const char *const *const tool_icons[NTOOLS] = {ic_dot, ic_free, ic_line, ic_curve, ic_fill, ic_air, ic_rect, ic_circ, ic_ell,
                                                      ic_poly, ic_brush, ic_text, ic_grid, ic_sym, ic_mag, ic_zoom, ic_undo, ic_clr};
static const struct { u8 kind, size; } builtins[10] = {{B_ROUND, 1}, {B_ROUND, 3}, {B_ROUND, 5}, {B_ROUND, 7}, {B_DOTS, 5},
                                                       {B_SQUARE, 2}, {B_SQUARE, 4}, {B_SQUARE, 6}, {B_DOTS, 2}, {B_DOTS, 9}};
static int builtin_sizes[10];
static int page_of_colours;
static int cell_w, cell_h, brush_h, ind_h, tools_y, ind_y, pal_y, pal_rows, pal_cols, pal_cell;
static struct ToolSize tsize;
static void tool_draw_at(int t, struct Rect r);
static struct ToolStrip strip = {.n = NTOOLS, .draw = tool_draw_at};

static void toolbox_layout(void) {
  const int h = (tbox.y1 - tbox.y0) / sy, pager = ncol > 16 ? 9 * sy : 0;
  struct Rect r = tbox;
  tsize = tool_size(bar_style, 5, D.ax, D.ay);
  brush_h = MAX(h / 36, 7) * sy;
  cell_h = MAX(CLAMP(h * 10 / 200, 11, 20) * sy, tsize.h);
  ind_h = MAX(h / 16, 14) * sy;
  pal_cols = 4;
  pal_cell = MAX(h / 40, 6) * sy;
  tools_y = tbox.y0 + 2 * brush_h + sy;
  r.x0 += sx, r.x1 -= sx, r.y0 = tools_y;
  /* the colours get what they need, but not more than a third */
  r.y1 = tbox.y1 - ind_h - 2 * sy - pager - MIN((ncol + pal_cols - 1) / pal_cols * pal_cell, h * sy / 3);
  cell_w = r.x1 - r.x0 - (strip_fits(NTOOLS, cell_h, r.y1 - r.y0) ? 0 : STRIP_BAR);
  if (bar_style == BAR_ICONS) { /* as large as they fit */
    int k;
    if (ICON_W * tsize.kx > cell_w - 2 * sx) tsize.kx = MAX((cell_w - 2 * sx) / ICON_W, 1);
    k = MAX(MIN((cell_w - 4 * sx) / (ICON_W * tsize.kx), (cell_h - 2 * sy) / (ICON_H * tsize.ky)), 1);
    tsize.kx *= k, tsize.ky *= k;
  }
  strip.h = cell_h;
  strip_place(&strip, r);
  ind_y = tools_y + strip.rows * cell_h + sy;
  pal_y = ind_y + ind_h + sy;
  pal_rows = MAX((tbox.y1 - pal_y - pager) / pal_cell, 1);
  if (pal_rows * pal_cols >= ncol) pal_rows = (ncol + pal_cols - 1) / pal_cols;
}

static px colour_px(px c) { /* as it can be put into the panels */
  if (P.rgb && KIND_IS_RGB(D.kind)) return c & RGB_MASK;
  return UI_PX | (P.rgb ? (px)nearest_exact(c) : c & 255);
}

static void tool_draw_at(int t, struct Rect r) {
  const int on = t == tool || (t == T_GRID && O.grid) || (t == T_SYM && O.sym) || (t == T_MAG && magnified);
  const int split = t == tool && filled && (t == T_FREE || (t >= T_RECT && t <= T_POLY));
  static const char *const names[NTOOLS] = {"Dots", "Draw", "Line", "Curve", "Fill", "Air", "Rect", "Circ", "Ellip", "Poly", "Brush", "Text", "Grid", "Symm", "Magn", "Zoom", "Undo", "Clear"};
  const char *const *ic = tool_icons[t];
  if (t == T_BRUSH && wand_kind) ic = wand_kind == 1 ? ic_poly_brush : wand_kind == 2 ? ic_free_brush : ic_wand;
  tool_button(r.x0, r.y0, &tsize, r.x1 - r.x0, r.y1 - r.y0, ic, names[t], on);
  if (split) box(r.x1 - 5 * sx, r.y1 - 4 * sy, r.x1 - 2 * sx, r.y1 - 2 * sy, pens[PEN_LIGHT]);
}

static void indicator_draw(void) {
  const int w = tbox.x1 - tbox.x0;
  box(tbox.x0 + sx, ind_y, tbox.x1 - sx, ind_y + ind_h, colour_px(bg));
  box(tbox.x0 + w / 4, ind_y + ind_h / 5, tbox.x1 - w / 4, ind_y + ind_h * 4 / 5, colour_px(fg));
  frame3d(tbox.x0 + w / 4, ind_y + ind_h / 5, tbox.x1 - w / 4, ind_y + ind_h * 4 / 5, 1);
  frame3d(tbox.x0 + sx, ind_y, tbox.x1 - sx, ind_y + ind_h, 1);
}

static int pal_first(void) { return page_of_colours * pal_rows * pal_cols; }

static void palette_draw(void) {
  const int w = tbox.x1 - tbox.x0 - 2 * sx, first = pal_first();
  int i;
  box(tbox.x0, pal_y, tbox.x1, tbox.y1, pens[PEN_MID]);
  for (i = 0; i < pal_rows * pal_cols && first + i < ncol; ++i) {
    const int x0 = tbox.x0 + sx + i % pal_cols * w / pal_cols, x1 = tbox.x0 + sx + (i % pal_cols + 1) * w / pal_cols, y = pal_y + i / pal_cols * pal_cell;
    box(x0, y, x1 - sx, y + pal_cell - sy, UI_PX | (px)(first + i));
    if (first + i == fgi) frame3d(x0, y, x1 - sx, y + pal_cell - sy, 0);
  }
  if (pal_rows * pal_cols < ncol) { /* the other pages */
    const int y = pal_y + pal_rows * pal_cell, m = (tbox.x0 + tbox.x1) / 2;
    frame3d(tbox.x0 + sx, y, m, y + 9 * sy, 0);
    frame3d(m, y, tbox.x1 - sx, y + 9 * sy, 0);
    text((tbox.x0 + m - FW) / 2, y + sy, "<", PEN_DARK);
    text((tbox.x1 + m - FW) / 2, y + sy, ">", PEN_DARK);
  }
}

static void brushes_draw(void) {
  const int w = tbox.x1 - tbox.x0 - 2 * sx;
  int i, x, y;
  for (i = 0; i < 10; ++i) {
    const int x0 = tbox.x0 + sx + i % 5 * w / 5, x1 = tbox.x0 + sx + (i % 5 + 1) * w / 5, y0 = tbox.y0 + i / 5 * brush_h;
    const int on = brush_kind == builtins[i].kind && brush_size == builtin_sizes[i];
    const int cw = x1 - x0, n = builtins[i].size;
    box(x0, y0, x1, y0 + brush_h, pens[on ? PEN_ACC : PEN_MID]);
    for (y = 0; y < n && y < brush_h / sy; ++y)
      for (x = 0; x < n && x < cw / sx; ++x) {
        int in = 1;
        const int dx = 2 * x + 1 - n, dy = 2 * y + 1 - n;
        if (builtins[i].kind == B_ROUND) in = dx * dx + dy * dy <= n * n + 1;
        if (builtins[i].kind == B_DOTS) in = (x * 7 + y * 5 + n) % 4 == 0;
        if (in) box(x0 + (cw - MIN(n, cw / sx) * sx) / 2 + x * sx, y0 + (brush_h - MIN(n, brush_h / sy) * sy) / 2 + y * sy,
                    x0 + (cw - MIN(n, cw / sx) * sx) / 2 + (x + 1) * sx, y0 + (brush_h - MIN(n, brush_h / sy) * sy) / 2 + (y + 1) * sy, pens[on ? PEN_LIGHT : PEN_DARK]);
      }
  }
}

static void toolbox_draw(void) {
  if (!toolbox_on) return;
  toolbox_layout();
  box(tbox.x0, tbox.y0, tbox.x1, tbox.y1, pens[PEN_MID]);
  box(tbox.x0, tbox.y0, tbox.x0 + sx, tbox.y1, pens[PEN_LIGHT]);
  brushes_draw();
  strip_show(&strip);
  indicator_draw();
  palette_draw();
}

/* ---- menus ---- */

#define END {0, 0, 0, 0, 0, 0}
#define I(n, k, c) {n, k, c, 0, 0, 0}
#define V(n, k, c, v, x) {n, k, c, v, x, 0}
#define S(n, s) {n, 0, 0, 0, 0, s}
static const struct Item m_flip[] = {I("Left-Right", 0, C_FLIPH), I("Top-Bottom", 0, C_FLIPV), END};
static const struct Item m_spare[] = {I("Swap", "j", C_SWAP), I("Copy There", "^j", C_COPY_SPARE), I("Merge in Front", 0, C_MERGE_F), I("Merge Behind", 0, C_MERGE_B), I("Delete This", 0, C_DEL_PAGE), END};
static const struct Item m_save[] = {I("As It Is", "A-s", C_SAVE), I("HAM8", 0, C_SAVE_HAM8), I("HAM6", 0, C_SAVE_HAM6), I("PNG", 0, C_SAVE_PNG), I("JPEG", 0, C_SAVE_JPEG), I("PDF...", 0, C_SAVE_PDF), END};
static const struct Item m_picture[] = {I("Load...", "A-l", C_LOAD), S("Save", m_save), I("Delete File..", "A-d", C_DELETE), S("Flip", m_flip), S("Spare Page", m_spare),
                                        I("Page Size...", 0, C_SIZE), I("Show Page", "S", C_SHOW), I("Screen Format...", 0, C_FORMAT), I("Undo", "u", C_UNDO), I("Redo", "U", C_REDO),
                                        I("Clear", "K", C_CLEAR), I("About...", "?", C_ABOUT), I("Quit", "A-q", C_QUIT), END};
static const struct Item m_bspare[] = {I("Copy There", "@n", C_BTO_SPARE), I("Swap", "@b", C_BSWAP), I("Morph...", "@m", C_MORPH), END};
static const struct Item m_bsize[] = {I("Stretch", "Z", C_STRETCH), I("Halve", "h", C_HALVE), I("Double", "H", C_DOUBLE), I("Double Width", "X", C_DOUBLEX), I("Double Height", "Y", C_DOUBLEY), I("Enter...", 0, C_BSIZE), END};
static const struct Item m_bchange[] = {I("Flip Sideways", "x", C_BFLIPX), I("Flip Over", "y", C_BFLIPY), I("Turn 90", "z", C_ROT90), I("Turn Freely", 0, C_ROTATE), I("Shear", 0, C_SHEAR),
                                        I("Bend Sideways", 0, C_BENDH), I("Bend Up/Down", 0, C_BENDV), I("Outline", "o", C_OUTLINE), I("Trim", "O", C_TRIM), I("Fill Holes", 0, C_SOLID), END};
static const struct Item m_bcolour[] = {I("Bg -> Fg", 0, C_BG_FG), I("Bg <-> Fg", 0, C_BG_X_FG), I("Remap", 0, C_BREMAP), I("Swap Clear/Bg", 0, C_BTRANS), I("Use Its Palette", 0, C_BPAL), END};
static const struct Item m_bsave[] = {I("IFF", 0, C_BSAVE), I("PNG", 0, C_BSAVE_PNG), I("JPEG", 0, C_BSAVE_JPEG), END};
static const struct Item m_brush[] = {I("Load...", "A-b", C_BLOAD), S("Save", m_bsave), I("Copy", "A-c", C_BCOPY), I("Paste", "A-v", C_BPASTE), I("Restore", "B", C_BRESTORE),
                                      S("Spare Brush", m_bspare), S("Size", m_bsize), S("Change", m_bchange), S("Colours", m_bcolour), I("Next Handle", "@x", C_HANDLE),
                                      I("Place Handle", "@z", C_PLACE), I("Use as Pattern", 0, C_PATTERN), V("Frame Only", "@f", C_FRAME_ONLY, &O.frame_only, 1), I("Free", 0, C_BFREE), END};
static const struct Item m_mode[] = {V("Matte", "F1", C_MODE + M_MATTE, &O.mode, M_MATTE), V("Colour", "F2", C_MODE + M_COLOUR, &O.mode, M_COLOUR), V("Replace", "F3", C_MODE + M_REPLACE, &O.mode, M_REPLACE),
                                     V("Smear", "F4", C_MODE + M_SMEAR, &O.mode, M_SMEAR), V("Shade", "F5", C_MODE + M_SHADE, &O.mode, M_SHADE), V("Blend", "F6", C_MODE + M_BLEND, &O.mode, M_BLEND),
                                     V("Cycle", "F7", C_MODE + M_CYCLE, &O.mode, M_CYCLE), V("Smooth", "F8", C_MODE + M_SMOOTH, &O.mode, M_SMOOTH), V("Mix", 0, C_MODE + M_MIX, &O.mode, M_MIX),
                                     V("Half Bright", 0, C_MODE + M_HBRITE, &O.mode, M_HBRITE), V("Rub Through", 0, C_MODE + M_RUB, &O.mode, M_RUB), END};
static const struct Item m_abrush[] = {I("Load...", 0, C_ABLOAD), I("Save...", 0, C_ABSAVE), I("Pick Up", 0, C_ABPICK), I("Settings...", 0, C_ABSET), I("Use", 0, C_ABUSE), I("Free", 0, C_ABFREE), END};
static const struct Item m_fpal[] = {I("One per Frame", 0, C_OWN_PAL), I("Copy to...", 0, C_PAL_TO), I("One for All", 0, C_ONE_PAL), END};
static const struct Item m_frames[] = {I("How Many...", 0, C_SETF), I("Add One", "@=", C_ADD), I("Add More...", 0, C_ADDN), I("Copy to...", "^f", C_COPYF), I("Delete This", "A--", C_DELF),
                                       I("Delete Some...", 0, C_DELR), I("Delete Others", 0, C_DELALL), I("Turn Round...", 0, C_TURNF), S("Palettes", m_fpal), I("Speed...", 0, C_DELAY), END};
static const struct Item m_play[] = {I("Play", "4", C_PLAY), I("Once", "5", C_ONCE), I("Ping-Pong", "6", C_PING), I("Backwards", "$", C_BACK), I("Once Back", "%", C_ONCE_B), I("Settings...", 0, C_ASET), END};
static const struct Item m_key[] = {I("Start Here", 0, C_MARK_S), I("End Here", 0, C_MARK_E), END};
static const struct Item m_anim[] = {I("Load...", 0, C_ALOAD), I("Append...", 0, C_AAPPEND), I("Save...", 0, C_ASAVE), I("Sound...", 0, C_SOUND), I("Move...", "M", C_MOVE), S("Key Positions", m_key), I("Camera...", "N", C_CAMERA),
                                     S("Anim Brush", m_abrush), S("Frames", m_frames), S("Play", m_play), I("Go To...", "3", C_GOTO), I("Go There Again", "#", C_AGAIN), V("Control Panel", "@a", C_PANEL, &panel_on, 1),
                                     V("Light Table", "l", C_LIGHT_ON, &L.on, 1), I("Light Setup...", "^l", C_LIGHT), END};
static const struct Item m_colour[] = {I("Mixer...", "p", C_MIXER), I("Ranges...", "^r", C_RANGES), V("Cycle", "Tab", C_CYCLE, &cycling, 1), I("Arrange...", "P", C_ARRANGE), I("Restore", 0, C_PRESTORE),
                                       I("Default", 0, C_PDEFAULT), I("Load...", 0, C_PLOAD), I("Save...", 0, C_PSAVE), I("Swap Fg/Bg", 0, C_XCHG),
                                       V("24-bit Page", 0, C_TRUE, &P.rgb, 1), I("Recompute", 0, C_RECOMPUTE), END};
static const struct Item m_stencil[] = {I("Make...", "~", C_STENCIL), I("Remake", 0, C_REMAKE), I("Protect Fg", 0, C_LOCKFG), I("Reverse", 0, C_SREVERSE), V("On", "`", C_STENCIL_ON, &O.stencil_on, 1),
                                        V("Paint It", "^s", C_SPAINT, &painting_stencil, 1), I("Show", 0, C_SSHOW), I("Load...", 0, C_SLOAD), I("Save...", 0, C_SSAVE), I("Free", 0, C_SFREE), END};
static const struct Item m_back[] = {I("Fix", 0, C_FIX), I("Free", 0, C_UNFIX), END};
static const struct Item m_aa[] = {V("None", 0, C_AA0, &O.aa, 0), V("Low", 0, C_AA1, &O.aa, 1), V("High", 0, C_AA2, &O.aa, 2), END};
static const struct Item m_persp[] = {V("On", "Enter", C_PERSP, &persp_on, 1), I("Reset", 0, C_PRESET), I("Fill Screen", 0, C_PFILL), I("Settings...", 0, C_PSET), END};
static const struct Item m_texture[] = {V("On", "A-t", C_TEXTURE, &O.texture_on, 1), I("Load...", 0, C_TLOAD), I("From Brush", 0, C_TBRUSH), I("Invert", "A-i", C_TINVERT), I("Medium...", 0, C_MEDIUM), END};
static const struct Item m_effect[] = {S("Stencil", m_stencil), S("Background", m_back), S("Anti-alias", m_aa), S("Perspective", m_persp), S("Texture", m_texture), V("Translucent", "@t", C_TRANS, &O.trans_on, 1),
                                       V("Process", "@p", C_PROCESS, &O.process_on, 1), I("Settings...", "^t", C_EFFECTS), END};
static const struct Item m_macro[] = {I("Record/Stop", "A-m", C_RECORD), I("Play", "A-1", C_REPLAY), I("Load...", 0, C_MLOAD), I("Save...", 0, C_MSAVE), I("ARexx Script...", "A-x", C_REXX), I("Script Again", "A-e", C_REXX_AGAIN), END};
static const struct Item m_bar[] = {V("Icons and Text", 0, C_BAR_BOTH, &bar_style, BAR_BOTH), V("Icons Only", 0, C_BAR_ICONS, &bar_style, BAR_ICONS), V("Text Only", 0, C_BAR_TEXT, &bar_style, BAR_TEXT), END};
static const struct Item m_prefs[] = {S("Toolbox", m_bar), V("Coordinates", "|", C_COORDS, &O.coords, 1), V("Fast Feedback", 0, C_FASTFB, &O.fastfb, 1), V("Multicycle", 0, C_MULTI, &O.multicycle, 1), V("Be Square", 0, C_SQUARE, &O.square, 1),
                                      V("Grid Brushes -1", 0, C_EXCL, &O.exclbrush, 1), V("Auto Clear Col.", 0, C_AUTOT, &O.autotransp, 1), V("Grid = Brush", 0, C_AUTOG, &O.autogrid, 1),
                                      V("Origin Top Left", 0, C_ORIGIN, &O.origin_ul, 1), I("Save Settings", 0, C_PREFS), END};
#undef I
#undef V
#undef S
static const struct Item *const menus[8] = {m_picture, m_brush, m_mode, m_anim, m_colour, m_effect, m_macro, m_prefs};
static const char *const long_names[8] = {"Picture", "Brush", "Mode", "Anim", "Colour", "Effect", "Macro", "Prefs"};
static const char *const short_names[8] = {"Pic", "Brush", "Mode", "Anim", "Col", "Fx", "Mac", "Prefs"};
static int menu_at[9];


static void bar_draw(void) {
  const int narrow = D.w / FW < 64;
  const char *const *names = narrow ? short_names : long_names;
  const char *s = note[0] ? note : info;
  int i, x = 4 * sx;
  if (!bar_on) return;
  box(0, 0, D.w, 10 * sy, pens[PEN_LIGHT]);
  for (i = 0; i < 8; ++i) {
    menu_at[i] = x - 4 * sx;
    if (!(narrow && s[0])) text(x, sy, names[i], PEN_DARK);
    x += str_len(names[i]) * FW + (narrow ? 5 * sx : FW * 3 / 2);
  }
  menu_at[8] = x;
  i = D.w - 8 * sx - str_len(s) * FW;
  if (s[0]) { /* over the menus, if it is long */
    i = narrow ? 4 * sx : MAX(i, 4 * sx);
    box(i - 4 * sx, 0, D.w - 6 * sx, 10 * sy, pens[PEN_LIGHT]);
    text(i, sy, s, PEN_DARK);
  }
  if (recording) box(D.w - 6 * sx, 2 * sy, D.w - sx, 8 * sy, pens[PEN_ACC]);
  box(0, 9 * sy, D.w, 10 * sy, pens[PEN_DARK]);
}
void bar_text(const char *s) { /* stays until the next one */
  str_add(note, s);
  bar_draw();
  flush();
}
static void info_text(const char *s) {
  if (str_same(s, info)) return;
  str_add(info, s);
  bar_draw();
}

/* ---- control panel for the animation ---- */

static const char *const ap_names[] = {"|<", "<", ">", ">|", "<<", ">>", "Ping", "+", "-"};
static const int ap_commands[] = {C_FIRST, C_PREV, C_NEXT, C_LAST, C_BACK, C_PLAY, C_PING, C_ADD, C_DELF}, ap_others[] = {C_GOTO, C_GOTO, C_GOTO, C_GOTO, C_ASET, C_ASET, C_ASET, C_SETF, C_DELR};
#define AP COUNT(ap_names)
static int ap_x[AP + 1];
static struct Rect ap_slide;
static void apanel_draw(void) {
  int i, x = apanel.x0;
  char b[40], *p;
  if (!panel_on) return;
  box(apanel.x0, apanel.y0, apanel.x1, apanel.y1, pens[PEN_MID]);
  for (i = 0; i < AP; ++i) {
    const int w = str_len(ap_names[i]) * FW + 6 * sx;
    ap_x[i] = x;
    frame3d(x, apanel.y0, x + w, apanel.y1, 0);
    text(x + 3 * sx, apanel.y0 + 3 * sy, ap_names[i], PEN_DARK);
    x += w;
  }
  ap_x[AP] = x;
  p = str_num(b, frame + 1);
  str_num(str_add(p, "/"), nframes);
  text_fit(x + 4 * sx, apanel.y0 + 3 * sy, b, PEN_DARK, (apanel.x1 - x) / FW - 1);
  ap_slide = apanel;
  ap_slide.x0 = x + (str_len(b) + 1) * FW + 4 * sx, ap_slide.x1 -= 2 * sx;
  if (ap_slide.x1 - ap_slide.x0 < 40 * sx) ap_slide.x1 = ap_slide.x0;
  else {
    const int room = ap_slide.x1 - ap_slide.x0 - 4 * sx, w = MAX(room / nframes, 6 * sx), at = nframes > 1 ? (int)((long long)(room - w) * frame / (nframes - 1)) : 0;
    frame3d(ap_slide.x0, ap_slide.y0 + sy, ap_slide.x1, ap_slide.y1 - sy, 1);
    box(ap_slide.x0 + 2 * sx + at, ap_slide.y0 + 3 * sy, ap_slide.x0 + 2 * sx + at + w, ap_slide.y1 - 3 * sy, pens[PEN_DARK]);
  }
}

/* ---- the display ---- */

void redraw_all(void) {
  layout();
  views_all();
  bar_draw();
  toolbox_draw();
  apanel_draw();
  flush();
}

static void colours_now(u32 *out) { /* with what is cycling */
  int i;
  for (i = 0; i < 256; ++i) out[i] = C.rgb[i];
  if (cycling && !P.rgb) cycle_colours(out, sys_ticks() - cycle_start);
}

static void show_cycle(void) {
  static u32 last[256];
  u32 now[256];
  int i, same = 1;
  colours_now(now);
  for (i = 0; i < 256; ++i) {
    if (now[i] != last[i]) same = 0;
    last[i] = now[i];
  }
  if (same) return;
  if (KIND_IS_RGB(D.kind)) { /* no palette there: the picture has to be sent again */
    enc_palette(now, 256);
    all_dirty();
    flush();
  } else {
    sys_palette(now);
    enc_palette(now, 256);
  }
}

void show_palette(void) {
  u32 now[256];
  const int had[NPENS] = {(int)pens[0], (int)pens[1], (int)pens[2], (int)pens[3]};
  colours_changed();
  colours_now(now);
  sys_palette(now);
  enc_palette(now, 256);
  ui_colours();
  if (KIND_IS_RGB(D.kind) || P.rgb) { /* everything depends on it */
    all_dirty();
  }
  if (had[0] != (int)pens[0] || had[1] != (int)pens[1] || had[2] != (int)pens[2] || had[3] != (int)pens[3]) {
    int i, k; /* in place, because requesters may be open */
    const int n = scr_w * D.h;
    for (i = 0; i < n; ++i) {
      if (!(scr[i] & UI_PX)) continue;
      for (k = 0; k < NPENS && (int)scr[i] != had[k]; ++k) {}
      if (k < NPENS) scr[i] = pens[k];
    }
    all_dirty();
  }
}

int display_open(const struct Mode *m, int w, int h, int depth) {
  const struct Mode was = mode_now;
  const int ow = D.w, oh = D.h, od = D.depth;
  enc_close();
  if (sys_open(m, w, h, depth) && enc_open()) {
    enc_keep();
    mode_now = *m;
    return 1;
  }
  enc_close();
  sys_close();
  if (ow && sys_open(&was, ow, oh, od) && enc_open()) return enc_keep(), 0;
  quit = 1; /* nothing to show anything on */
  app_trouble = "There is no Chip memory for a display.";
  return 0;
}

static void after_open(void) { /* the page and the palette are right for the display */
  ui_setup();
  show_palette();
  redraw_all();
}

static int page_kind_rgb(int kind, int rgb) { return kind == K_HAM6 || kind == K_HAM8 || kind == K_HAM10 ? 1 : rgb; }

/* Another display, with the page kept if that is wanted. */
static void change_format(void) {
  const int old_n = ncol, n = colours_of(want_mode.kind, want_depth), was_rgb = P.rgb;
  const struct Mode was = mode_now;
  const int ow = D.w, oh = D.h, od = D.depth;
  int w = want_page ? want_w : P.w, h = want_page ? want_h : P.h, ok;
  hover_off();
  sys_pointer(PTR_BUSY);
  op_commit();
  last_colours = C;
  if (!display_open(&want_mode, want_w, want_h, want_depth)) {
    if (quit) return;
    after_open();
    ui_tell("There is not enough Chip memory\nfor this screen format.");
    return;
  }
  want_rgb = page_kind_rgb(want_mode.kind, want_rgb);
  ncol = n;
  if (!want_keep || n > old_n || n == 64) {
    /* more colours than before: the old ones stay, new ones are added */
    make_default_colours(n);
    if (!want_keep) C = default_colours;
    else if (D.kind != K_EHB) {
      int i;
      for (i = old_n; i < n; ++i) C.rgb[i] = default_colours.rgb[i];
      if (old_n < 16) C = default_colours;
    }
  }
  colours_changed();
  if (want_keep && !want_rgb && n < old_n) { /* fewer: the best for this picture */
    if (!P.rgb) page_change(P.w, P.h, 1);
    last_colours = C;
    best_palette(D.kind == K_EHB ? 32 : n, n >= 16 ? 4 : 0);
    if (n >= 16) {
      int i;
      static const u32 base[4] = {0, 0xFFFFFF, 0xA8A8A8, 0x3858A8};
      for (i = 0; i < 4; ++i) C.rgb[i] = base[i];
      colours_changed();
    }
  } else if (want_keep && was_rgb && !want_rgb) {
    last_colours = C;
    best_palette(n, 0);
  }
  fgi = 1, bgi = 0;
  page_of_colours = 0;
  if (want_keep) ok = page_change(w, h, want_rgb);
  else {
    frames_reset();
    mem_put(spare_px);
    spare_px = 0;
    ok = page_new(w, h, want_rgb);
    P.rgb = ok ? want_rgb : P.rgb;
  }
  set_fg(1);
  set_bg(0);
  if (!want_keep && ok) {
    fill32(P.work, w * h, bg);
    fill32(P.base, w * h, bg);
    brushes_convert();
  }
  if (!ok) { /* not even room for the page */
    display_open(&was, ow, oh, od);
    if (!P.work) {
      page_new(ow, oh, page_kind_rgb(was.kind, 0));
      frames_reset();
    }
    ncol = old_n;
  }
  O.sym_x = P.w / 2, O.sym_y = P.h / 2;
  V.cx = P.w / 2, V.cy = P.h / 2;
  last_colours = C;
  if (brush_kind != B_CUSTOM) brush_builtin(brush_kind, brush_size);
  after_open();
  if (!ok) ui_tell("There is not enough memory for this page.");
}

/* ---- hovering: the brush under the pointer, not painted yet ---- */

static int hover_on, mx, my, last_x = -1, last_y = -1, buttons;

void hover_off(void) {
  if (hover_on) op_restore();
  hover_on = 0;
}

static void dotted_box(int x0, int y0, int x1, int y1) {
  int i;
  ink_setup(0);
  plain = 1;
  for (i = x0; i <= x1; ++i) {
    const px c = (i + x0) & 2 ? to_page(0xFFFFFF) : to_page(0);
    if ((u32)i < (u32)P.w) {
      if ((u32)y0 < (u32)P.h) put(i, y0, c, 256), touch(y0, i, i + 1);
      if ((u32)y1 < (u32)P.h) put(i, y1, c, 256), touch(y1, i, i + 1);
    }
  }
  for (i = y0; i <= y1; ++i) {
    const px c = (i + y0) & 2 ? to_page(0xFFFFFF) : to_page(0);
    if ((u32)i < (u32)P.h) {
      if ((u32)x0 < (u32)P.w) put(x0, i, c, 256), touch(i, x0, x0 + 1);
      if ((u32)x1 < (u32)P.w) put(x1, i, c, 256), touch(i, x1, x1 + 1);
    }
  }
}

static void brush_ghost(int x, int y) { /* a frame instead of a large brush */
  const struct Brush *b = brush_now();
  if (!b) return;
  if (persp_on) {
    struct Persp v = V;
    int k, px_[4], py_[4];
    v.at.x = x, v.at.y = y;
    for (k = 0; k < 4; ++k)
      if (!persp_corner(&v, (k == 1 || k == 2 ? b->w : 0) - b->hx, (k >= 2 ? b->h : 0) - b->hy, &px_[k], &py_[k])) return;
    {
      const int kind = brush_kind, size = brush_size, on = persp_on, mode = O.mode, sym = O.sym, aa = O.aa, sp = O.spacing;
      struct Shape s = {S_LINE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
      persp_on = 0;
      brush_builtin(B_SQUARE, 1);
      O.mode = M_MATTE, O.sym = 0, O.aa = 0, O.spacing = SP_CONT;
      hovering = 1;
      for (k = 0; k < 4; ++k) {
        s.x0 = px_[k], s.y0 = py_[k], s.x1 = px_[(k + 1) & 3], s.y1 = py_[(k + 1) & 3];
        if (ABS(s.x0) < 9999 && ABS(s.y0) < 9999 && ABS(s.x1) < 9999 && ABS(s.y1) < 9999) shape_draw(&s, 0, 0);
      }
      hovering = 0;
      if (kind != B_CUSTOM) brush_builtin(kind, size);
      else brush_kind = kind;
      persp_on = on, O.mode = mode, O.sym = sym, O.aa = aa, O.spacing = sp;
    }
    return;
  }
  dotted_box(x - b->hx, y - b->hy, x - b->hx + b->w - 1, y - b->hy + b->h - 1);
}

static int on_page; /* the pointer is over a view */
static int phase;   /* of the tool: 0 when nothing is going on */
static int big_brush(void) {
  const struct Brush *b = brush_now();
  return O.frame_only || (b && b->w * b->h > (O.fastfb ? 2000 : persp_on ? 60000 : 400000));
}

static void hover(void) {
  hover_off();
  if (!on_page || phase || tool == T_BRUSH || tool == T_FILL || tool == T_TEXT) return;
  if (tool == T_AIR && O.air_type) return;
  hover_on = 1;
  if (big_brush()) {
    brush_ghost(mx, my);
    return;
  }
  {
    const int mode = O.mode, tr = O.trans_on, pr = O.process_on;
    hovering = 1;
    if (mode == M_SHADE || mode == M_HBRITE || mode == M_RUB || mode == M_MIX) O.mode = M_COLOUR; /* show where it is */
    O.trans_on = O.process_on = 0;
    ink_setup(0);
    dab_slot = 0;
    dab(mx, my);
    hovering = 0;
    O.mode = mode;
    O.trans_on = tr;
    O.process_on = pr;
  }
}

/* ---- tools ---- */

static struct Shape sh;
static s16 points[MAXPTS][2];
static int npoints, right, alt_group, axis_lock, lock_x, lock_y, stretching; /* stretching: 1 size, 2 turn, 3 shear, 4 bend, 5 bend, 6 handle */
static struct Brush *original;
static int text_x, text_y, text_left, text_on, advances[256], nadv;
static int picking;

static void snap(int *x, int *y) {
  if (!O.grid) return;
  *x = (int)(((u32)(*x - O.gox % O.gx + O.gx / 2 + O.gx * 64) / (u32)O.gx - 64) * (u32)O.gx) + O.gox % O.gx;
  *y = (int)(((u32)(*y - O.goy % O.gy + O.gy / 2 + O.gy * 64) / (u32)O.gy - 64) * (u32)O.gy) + O.goy % O.gy;
}

static int to_page_xy(const struct Ev *e, int *x, int *y) {
  int i;
  for (i = nviews - 1; i >= 0; --i) {
    const struct View *v = &view[i];
    if (!inside(&v->r, e->x, e->y) && !(i == 0 && phase)) continue;
    *x = v->px + (e->x - v->r.x0 + (e->x < v->r.x0 ? 1 - v->zoom : 0)) / v->zoom;
    *y = v->py + (e->y - v->r.y0 + (e->y < v->r.y0 ? 1 - v->zoom : 0)) / v->zoom;
    return inside(&v->r, e->x, e->y);
  }
  return 0;
}

static void text_cursor(void) {
  const int h = font_height(), b = font_base();
  int y;
  hover_off();
  hover_on = 1;
  for (y = text_y - b; y < text_y - b + h; ++y)
    if ((u32)y < (u32)P.h && (u32)text_x < (u32)P.w) {
      P.work[y * P.w + text_x] = to_page(y & 2 ? 0xFFFFFF : 0);
      touch(y, text_x, text_x + 1);
    }
}

static void tool_end(void) { /* whatever was going on is over, without being painted */
  if (phase || hover_on) op_restore();
  hover_on = 0;
  if (original) {
    brush_free(original);
    original = 0;
  }
  if (alt_group) op_group = alt_group = 0;
  phase = stretching = npoints = text_on = picking = 0;
}

static void set_tool(int t, int f) {
  tool_end();
  tool = t;
  filled = f;
  note[0] = 0;
  if (t == T_BRUSH) O.frame_only = 0;
  bar_draw();
  if (toolbox_on) strip_to(&strip, t), strip_show(&strip);
  sys_pointer(t == T_FILL ? PTR_FILL : PTR_CROSS);
}

static void round_off(int x, int y) { /* Shift: to the nearest of eight directions */
  const int dx = x - sh.x0, dy = y - sh.y0, ax = ABS(dx), ay = ABS(dy);
  if (ax > ay * 2) sh.x1 = x, sh.y1 = sh.y0;
  else if (ay > ax * 2) sh.x1 = sh.x0, sh.y1 = y;
  else {
    const int n = MAX(ax, ay);
    sh.x1 = sh.x0 + (dx < 0 ? -n : n);
    sh.y1 = sh.y0 + (dy < 0 ? -n : n);
  }
}

static void show_size(int w, int h) {
  char b[40], *p = str_num(b, w);
  str_num(str_add(p, " x "), h);
  if (O.coords) info_text(b);
}

static void rubber(int shift) { /* the shape as it would be now */
  const int dx = mx - sh.x0, dy = my - sh.y0;
  switch (tool) {
    case T_LINE:
      sh.x1 = mx, sh.y1 = my;
      if (shift) round_off(mx, my);
      show_size(sh.x1 - sh.x0, sh.y1 - sh.y0);
      break;
    case T_CURVE:
      if (phase == 1) sh.x1 = mx, sh.y1 = my, sh.x2 = (sh.x0 + mx) / 2, sh.y2 = (sh.y0 + my) / 2;
      else sh.x2 = mx, sh.y2 = my;
      break;
    case T_RECT:
      sh.x1 = mx, sh.y1 = my;
      if (shift) {
        int n = MAX(ABS(dx), ABS(dy)), w = n, h = n;
        if (O.square) w = n * D.ay / MAX(D.ax, D.ay), h = n * D.ax / MAX(D.ax, D.ay);
        sh.x1 = sh.x0 + (dx < 0 ? -w : w);
        sh.y1 = sh.y0 + (dy < 0 ? -h : h);
      }
      show_size(ABS(sh.x1 - sh.x0) + 1, ABS(sh.y1 - sh.y0) + 1);
      break;
    case T_CIRC:
      if (O.square) {
        const int d = isqrt((u32)(dx * D.ax) * (u32)(dx * D.ax) + (u32)(dy * D.ay) * (u32)(dy * D.ay));
        sh.rx = d / D.ax;
        sh.ry = d / D.ay;
      } else sh.rx = sh.ry = isqrt((u32)(dx * dx + dy * dy));
      show_size(sh.rx, sh.ry);
      break;
    case T_ELL:
      if (phase <= 2) {
        sh.rx = ABS(dx), sh.ry = ABS(dy);
        if (shift) sh.ry = sh.rx;
        show_size(sh.rx, sh.ry);
      } else {
        char b[20];
        sh.rot = angle_of(dx, dy);
        if (shift) sh.rot = (sh.rot + 75) / 150 * 150;
        str_num(b, sh.rot / 10);
        info_text(b);
      }
      break;
    default: break;
  }
}

static const u8 shape_of[] = {[T_LINE] = S_LINE, [T_CURVE] = S_CURVE, [T_RECT] = S_RECT, [T_CIRC] = S_ELLIPSE, [T_ELL] = S_ELLIPSE, [T_POLY] = S_POLY, [T_FREE] = S_FREE};

static int shape_fill(void) { return tool == T_LINE || tool == T_CURVE ? 0 : filled; }

static void shape_done(void) {
  phase = 0;
  dab_begin();
  shape_draw(&sh, shape_fill(), right);
  op_commit();
}

static void shape_finish(int x, int y) { /* ask for the direction of the gradient first, where it needs one */
  if (shape_fill() && grad_needs_point() && !right) {
    phase = 9;
    bar_text("Click: start of the gradient");
    grad_x = x, grad_y = y;
    return;
  }
  op_restore();
  shape_done();
}

static void paint_at(int x, int y, int first) {
  if (tool == T_AIR) spray(x, y);
  else if (tool == T_DOT) {
    sym_each(x, y, dab);
  } else stroke(last_x, last_y, x, y, first);
  last_x = x, last_y = y;
}

static void anim_step(void) { /* painting with Alt: on to the next frame */
  op_commit();
  if (nframes > 1) frame_go(frame + 1);
  apanel_draw();
  ink_setup(right);
  dab_begin();
}

static void brush_taken(struct Brush *b) {
  if (!b) {
    ui_tell("There is not enough memory for this brush.");
    return;
  }
  brush_use(b);
  O.mode = M_MATTE;
  set_tool(T_FREE, 0);
  toolbox_draw();
}

static void take_outline(void) { /* a brush with the outline of the points */
  struct Brush *b;
  const int aa = O.aa;
  sh.type = S_POLY;
  sh.pts = points;
  sh.n = npoints;
  op_restore();
  O.aa = 0;
  shape_mask(&sh);
  O.aa = aa;
  b = mask_box.x1 > mask_box.x0 ? brush_pick(mask, mask_box, right, 0) : 0;
  mask_clear();
  op_commit();
  phase = npoints = 0;
  brush_taken(b);
}

static void outline_show(int closed) { /* the points so far, as a thin line */
  const int kind = brush_kind, size = brush_size, mode = O.mode, sym = O.sym, aa = O.aa, sp = O.spacing, ab = anim_brush, pp = persp_on;
  sh.type = S_POLY;
  sh.pts = points;
  sh.n = npoints;
  sh.x2 = closed;
  brush_builtin(B_SQUARE, 1);
  O.mode = M_MATTE, O.sym = 0, O.aa = 0, O.spacing = SP_CONT, persp_on = 0;
  if (npoints) shape_draw(&sh, 0, 0);
  brush_builtin(kind == B_CUSTOM ? B_ROUND : kind, size);
  brush_kind = kind;
  anim_brush = ab;
  O.mode = mode, O.sym = sym, O.aa = aa, O.spacing = sp, persp_on = pp;
}

static void add_point(int x, int y) {
  if (npoints < MAXPTS - 1) {
    points[npoints][0] = (s16)CLAMP(x, -16000, 16000);
    points[npoints++][1] = (s16)CLAMP(y, -16000, 16000);
  }
}

/* A brush is being changed with the mouse: pull at it. */
static struct Brush *changed_brush(void) {
  const struct Brush *b = original;
  const int dx = mx - sh.x0, dy = my - sh.y0;
  switch (stretching) {
    case 1: return brush_scale(b, CLAMP(b->w + dx, 1, 2000), CLAMP(b->h + dy, 1, 2000));
    case 2: return brush_rotate(b, angle_of(dx, dy));
    case 3: return brush_shear(b, CLAMP(dx, -1000, 1000));
    case 4: return brush_bend(b, CLAMP(dx, -500, 500), b->h / 2, 0);
    case 5: return brush_bend(b, CLAMP(dy, -500, 500), b->w / 2, 1);
    default: {
      struct Brush *n = brush_copy(b);
      if (n) n->hx = b->hx + dx, n->hy = b->hy + dy;
      return n;
    }
  }
}
static int want_change(int how) {
  if (brush_kind != B_CUSTOM || (!custom && !anim_brush)) {
    bar_text("First cut a brush: b");
    return 0;
  }
  if (anim_brush) { /* all cels: by numbers, not by hand */
    int v = how == 2 ? 90 : 10;
    if (how == 1) {
      int w = cels[cel]->w, h = cels[cel]->h;
      if (req_size("Size of All Cels", &w, &h, 2000, 2000)) brush_each(brush_scale, w, h);
    } else if (ui_number("All Cels", how == 2 ? "Degrees" : "Amount", &v, -1000, 1000)) {
      int i;
      for (i = 0; i < ncels; ++i) {
        struct Brush *n = how == 2 ? brush_rotate(cels[i], v * 10) : how == 3 ? brush_shear(cels[i], v) : brush_bend(cels[i], v, (how == 5 ? cels[i]->w : cels[i]->h) / 2, how == 5);
        if (n) brush_free(cels[i]), cels[i] = n;
      }
    }
    return 0;
  }
  tool_end();
  original = brush_copy(custom);
  if (!original) return 0;
  stretching = how;
  bar_text(how == 1 ? "Drag to size the brush" : how == 2 ? "Drag to turn the brush" : how == 6 ? "Drag the brush away from its handle" : "Drag to bend the brush");
  return 1;
}

static void stencil_show(void) { /* protected areas covered with a pattern */
  int x, y;
  op_restore();
  for (y = 0; y < P.h; ++y) {
    int any = 0;
    for (x = 0; x < P.w; ++x)
      if (P.stencil[y * P.w + x]) {
        P.work[y * P.w + x] = to_page((x ^ y) & 2 ? 0xFFFFFF : 0);
        any = 1;
      }
    if (any) touch(y, 0, P.w);
  }
  hover_on = 1;
}

static int spare_make(void) {
  if (spare_px) return 1;
  spare_px = mem_get((u32)(P.w * P.h) * 4);
  if (!spare_px) return 0;
  fill32(spare_px, P.w * P.h, bg);
  return 1;
}

static void tool_down(const struct Ev *e) {
  const int shift = e->qual & Q_SHIFT, alt = e->qual & Q_ALT;
  right = e->button == 1;
  hover_off();
  if (picking) {
    if ((u32)mx < (u32)P.w && (u32)my < (u32)P.h) {
      if (right) set_bg_px(P.base[my * P.w + mx]);
      else set_fg_px(P.base[my * P.w + mx]);
      page_of_colours = pal_rows > 0 ? fgi / (pal_rows * pal_cols) : 0;
      if (toolbox_on) indicator_draw(), palette_draw();
    }
    picking = 0;
    note[0] = 0;
    bar_draw();
    sys_pointer(PTR_CROSS);
    return;
  }
  if (stretching) {
    sh.x0 = mx, sh.y0 = my;
    if (stretching == 2 || stretching == 1) sh.x0 -= original->hx, sh.y0 -= original->hy;
    if (stretching == 1) sh.x0 = mx, sh.y0 = my;
    phase = 1;
    return;
  }
  if (phase == 9) { /* where the gradient starts */
    grad_x = mx, grad_y = my;
    note[0] = 0;
    bar_draw();
    op_restore();
    if (tool == T_FILL) {
      phase = 0;
      mask_fill(0);
      op_commit();
    } else shape_done();
    return;
  }
  ink_setup(right);
  switch (tool) {
    case T_DOT:
    case T_AIR:
    case T_FREE:
      phase = 1;
      axis_lock = shift ? 3 : 0;
      lock_x = mx, lock_y = my;
      npoints = 0;
      sh.type = S_FREE;
      if (alt && nframes > 1) op_group = alt_group = op_new_group();
      if (tool == T_FREE && filled) {
        add_point(mx, my);
        break;
      }
      dab_begin();
      last_x = mx, last_y = my;
      paint_at(mx, my, 1);
      break;
    case T_LINE:
    case T_CURVE:
    case T_RECT:
    case T_CIRC:
      if (tool == T_CURVE && phase == 2) break;
      phase = 1;
      sh.type = shape_of[tool];
      sh.x0 = mx, sh.y0 = my;
      sh.rot = 0;
      rubber(shift);
      break;
    case T_ELL:
      if (phase == 2) {
        phase = 3;
        break;
      }
      phase = 1;
      sh.type = S_ELLIPSE;
      sh.x0 = mx, sh.y0 = my, sh.rx = sh.ry = 0, sh.rot = 0;
      break;
    case T_POLY:
      if (!phase) npoints = 0;
      phase = 1;
      if (npoints > 2 && ABS(mx - points[0][0]) < 4 && ABS(my - points[0][1]) < 4) { /* back at the first one */
        sh.type = S_POLY, sh.pts = points, sh.n = npoints, sh.x2 = 1;
        shape_finish(mx, my);
        if (!phase) npoints = 0;
        break;
      }
      add_point(mx, my);
      break;
    case T_FILL:
      sys_pointer(PTR_BUSY);
      mask_flood(mx, my, shift);
      sys_pointer(PTR_FILL);
      if (mask_box.x1 <= mask_box.x0) break;
      if (grad_needs_point() && !right) {
        phase = 9;
        bar_text("Click: start of the gradient");
        break;
      }
      mask_fill(right);
      op_commit();
      break;
    case T_BRUSH:
      if (wand_kind == 3) {
        struct Brush *b;
        mask_flood(mx, my, 1);
        b = mask_box.x1 > mask_box.x0 ? brush_pick(mask, mask_box, right, 0) : 0;
        mask_clear();
        op_commit();
        if (b) brush_taken(b);
        break;
      }
      if (wand_kind == 1) {
        if (phase && npoints > 2 && ABS(mx - points[0][0]) < 4 && ABS(my - points[0][1]) < 4) {
          take_outline();
          break;
        }
        if (!phase) npoints = 0;
        phase = 1;
        add_point(mx, my);
        break;
      }
      phase = 1;
      npoints = 0;
      sh.x0 = sh.x1 = mx, sh.y0 = sh.y1 = my;
      if (wand_kind == 2) add_point(mx, my);
      break;
    case T_TEXT:
      if (!font_open(font_name, font_size)) {
        ui_tell(font_error());
        break;
      }
      text_x = text_left = mx;
      text_y = my;
      text_on = 1;
      nadv = 0;
      text_cursor();
      break;
    default: break;
  }
}

static void tool_move(const struct Ev *e) {
  const int shift = e->qual & Q_SHIFT, ctrl = e->qual & Q_CTRL;
  int x = mx, y = my;
  if (!phase) {
    if (text_on) return;
    if (stretching || picking) return;
    hover();
    return;
  }
  if (stretching) {
    struct Brush *b;
    op_restore();
    b = changed_brush();
    if (b) {
      brush_use(b);
      ink_setup(0);
      dab(stretching == 1 || stretching == 6 ? sh.x0 : sh.x0 + (stretching == 2 ? original->hx : 0), stretching == 1 || stretching == 6 ? sh.y0 : sh.y0 + (stretching == 2 ? original->hy : 0));
      show_size(custom->w, custom->h);
    }
    return;
  }
  if (phase == 9) { /* a line from the middle of the shape */
    if (tool == T_FILL) {
      op_restore();
      npoints = 0;
      add_point((mask_box.x0 + mask_box.x1) / 2, (mask_box.y0 + mask_box.y1) / 2);
      add_point(mx, my);
      outline_show(0);
      npoints = 0;
    }
    return;
  }
  switch (tool) {
    case T_DOT:
    case T_AIR:
    case T_FREE:
      if (axis_lock == 3 && (ABS(x - lock_x) > 2 || ABS(y - lock_y) > 2)) axis_lock = ABS(x - lock_x) > ABS(y - lock_y) ? 1 : 2;
      if (axis_lock & 1) y = lock_y;
      if (axis_lock & 2) x = lock_x;
      if (tool == T_FREE && filled) {
        op_restore();
        if (x != points[npoints - 1][0] || y != points[npoints - 1][1]) add_point(x, y);
        outline_show(0);
        break;
      }
      if (x == last_x && y == last_y) break;
      if (alt_group) anim_step();
      paint_at(x, y, 0);
      break;
    case T_POLY:
      op_restore();
      points[npoints][0] = (s16)CLAMP(mx, -16000, 16000), points[npoints][1] = (s16)CLAMP(my, -16000, 16000);
      ++npoints;
      if (filled) outline_show(0);
      else {
        sh.type = S_POLY, sh.pts = points, sh.n = npoints, sh.x2 = 0;
        shape_draw(&sh, 0, right);
      }
      --npoints;
      break;
    case T_BRUSH:
      op_restore();
      if (wand_kind == 2) {
        if (mx != points[npoints - 1][0] || my != points[npoints - 1][1]) add_point(mx, my);
        outline_show(0);
      } else if (wand_kind == 1) {
        points[npoints][0] = (s16)mx, points[npoints][1] = (s16)my;
        ++npoints;
        outline_show(0);
        --npoints;
      } else {
        sh.x1 = mx, sh.y1 = my;
        if (shift) {
          const int n = MAX(ABS(mx - sh.x0), ABS(my - sh.y0));
          sh.x1 = sh.x0 + (mx < sh.x0 ? -n : n), sh.y1 = sh.y0 + (my < sh.y0 ? -n : n);
        }
        dotted_box(MIN(sh.x0, sh.x1), MIN(sh.y0, sh.y1), MAX(sh.x0, sh.x1), MAX(sh.y0, sh.y1));
        show_size(ABS(sh.x1 - sh.x0) + 1, ABS(sh.y1 - sh.y0) + 1);
      }
      break;
    default:
      if (ctrl) op_commit(); /* leave traces */
      else op_restore();
      rubber(shift);
      ink_setup(right);
      dab_begin();
      if (shape_fill() && O.fill == F_RANGE) { /* the gradient only when it is done */
        const int fill = O.fill;
        O.fill = F_SOLID;
        shape_draw(&sh, shape_fill(), right);
        O.fill = fill;
      } else shape_draw(&sh, shape_fill(), right);
  }
}

static void tool_up(const struct Ev *e) {
  const int shift = e->qual & Q_SHIFT;
  if (!phase || phase == 9) return;
  if (stretching) {
    op_restore();
    brush_free(original);
    original = 0;
    stretching = phase = 0;
    note[0] = 0;
    bar_draw();
    return;
  }
  switch (tool) {
    case T_DOT:
    case T_AIR:
    case T_FREE:
      if (tool == T_FREE && filled) {
        sh.type = S_FREE, sh.pts = points, sh.n = npoints, sh.x2 = 1;
        if (npoints > 2) shape_finish(mx, my);
        else op_restore(), phase = 0;
        break;
      }
      op_commit();
      phase = 0;
      if (alt_group) op_group = alt_group = 0;
      break;
    case T_LINE:
    case T_RECT:
    case T_CIRC:
      rubber(shift);
      shape_finish(mx, my);
      break;
    case T_CURVE:
      if (phase == 1) {
        phase = 2;
        break;
      }
      rubber(shift);
      op_restore();
      shape_done();
      break;
    case T_ELL:
      if (phase == 1) {
        phase = 2;
        break;
      }
      if (sh.rot || ABS(mx - sh.x0) + ABS(my - sh.y0)) shape_finish(mx, my);
      break;
    case T_BRUSH:
      if (wand_kind == 1) break;
      if (wand_kind == 2) {
        if (npoints > 2) take_outline();
        else op_restore(), phase = 0;
        break;
      }
      {
        struct Rect r;
        struct Brush *b;
        r.x0 = MIN(sh.x0, sh.x1), r.y0 = MIN(sh.y0, sh.y1), r.x1 = MAX(sh.x0, sh.x1) + 1, r.y1 = MAX(sh.y0, sh.y1) + 1;
        op_restore();
        phase = 0;
        b = brush_pick(0, r, right, O.grid);
        op_commit();
        if (b) brush_taken(b);
      }
      break;
    default: break;
  }
}

static void polygon_end(void) { /* Space */
  op_restore();
  if (tool == T_POLY && npoints > 1) {
    sh.type = S_POLY, sh.pts = points, sh.n = npoints, sh.x2 = filled != 0;
    shape_finish(mx, my);
    if (!phase) npoints = 0;
  } else if (tool == T_BRUSH && npoints > 2) take_outline();
  else phase = npoints = 0;
}

/* ---- pages and files ---- */

static char pic_name[PATH], brush_name[PATH], anim_name[PATH], pal_name[PATH], sten_name[PATH], macro_name[PATH], script_name[PATH], cels_name[PATH];

static u32 stop_poll;
static u32 picture_shown;

static int progress_show(const char *what, int done, int of) {
  char b[60], *p;
  struct Ev e;
  int go = 1;
  if (done < of && sys_ticks() - stop_poll < 8) return 1;
  stop_poll = sys_ticks();
  p = str_num(str_add(str_add(b, what), " "), done);
  str_num(str_add(p, "/"), of);
  str_add(note, b);
  bar_draw();
  if (done >= of || sys_ticks() - picture_shown >= 50) refresh(), picture_shown = sys_ticks(); /* the picture takes time too */
  else flush();
  while (sys_event(&e, 0))
    if (e.type == EV_KEY && (e.key == KEY_ESC || e.key == ' ')) go = 0;
  return go;
}

static void page_ready(void) { /* after something else has come onto the page */
  O.sym_x = P.w / 2, O.sym_y = P.h / 2;
  V.cx = P.w / 2, V.cy = P.h / 2;
  view[0].px = view[0].py = view[1].px = view[1].py = 0;
  last_colours = C;
  show_palette();
  all_dirty(); /* the same number can be another colour now */
  redraw_all();
}

/* The display for this picture that comes closest, if the one there is now does not do. */
static int better_mode(const struct Image *im) {
  int i, best = -1;
  u32 least = 0xFFFFFFFF;
  for (i = 0; i < nmodes; ++i) {
    const struct Mode *m = &modes[i];
    u32 e = (u32)(ABS(m->w - im->w) + ABS(m->h - im->h)) * 4;
    if (m->w < im->w) e += 4000;
    if (m->h < im->h) e += 4000;
    if (im->rgb) {
      if (!KIND_IS_RGB(m->kind)) continue;
      e += m->kind == K_RGB24 ? 0 : m->kind == K_HAM10 ? 1 : m->kind == K_HAM8 ? 3 : m->kind == K_RGB16 ? 4 : 2000;
      if ((im->kind == K_HAM6 || im->kind == K_HAM8) && m->kind == im->kind) e = e > 3 ? e - 3 : 0;
    } else if (im->kind == K_EHB ? m->kind != K_EHB : m->kind != K_PLANAR || m->depth < im->depth) continue;
    if (e < least) least = e, best = i;
  }
  return best;
}

static void picture_show(struct Image *im) {
  int w = im->w, h = im->h, x, y, n = im->rgb ? ncol : 1 << im->depth, rgb;
  const int fits = (D.kind == K_PLANAR || D.kind == K_CHUNKY || D.kind == K_PACK || D.kind == K_RGB24 || D.kind == K_RGB16 ? n <= colours_of(D.kind, D.depth) : im->rgb || (im->kind == K_EHB && D.kind == K_EHB)) &&
                   (!im->rgb || KIND_IS_RGB(D.kind)) && ABS(w - D.w) < D.w / 4 && ABS(h - D.h) < D.h / 4;
  if (!fits) {
    const int i = better_mode(im);
    if (i >= 0 && !(modes[i].id == mode_now.id && modes[i].kind == mode_now.kind && modes[i].w == D.w && im->depth == D.depth)) {
      char b[200], *p = str_add(b, "The picture is ");
      p = str_num(str_add(str_num(p, w), " x "), h);
      p = str_add(p, im->rgb ? "\nin true colour.\n" : "\nin ");
      if (!im->rgb) p = str_add(str_num(p, n), " colours.\n");
      p = str_add(p, "Change the screen format to\n");
      p = str_add(p, modes[i].name);
      str_add(p, "?");
      if (!(AN.on && AN.keep) && ui_ask(b, "Change", "Keep")) {
        want_mode = modes[i];
        want_w = want_mode.w, want_h = want_mode.h;
        if (want_mode.ow >= w && want_mode.w < w) want_w = want_mode.ow;
        if (want_mode.oh >= h && want_mode.h < h) want_h = want_mode.oh;
        want_depth = want_mode.kind == K_PLANAR ? im->depth : want_mode.depth;
        want_rgb = im->rgb;
        want_keep = 0;
        want_page = 1;
        change_format();
        want_keep = 1;
        if (quit) return;
      }
    }
  }
  sys_pointer(PTR_BUSY);
  rgb = page_kind_rgb(D.kind, im->rgb || (!im->rgb && n > ncol));
  tool_end();
  frames_reset();
  mem_put(spare_px);
  spare_px = 0;
  if (!page_new(w, h, rgb)) {
    ui_tell("There is not enough memory for this picture.");
    return;
  }
  if (!im->rgb && im->has_colours && n <= ncol) {
    for (x = 0; x < n; ++x) C.rgb[x] = im->c.rgb[x];
    if (im->has_ranges)
      for (x = 0; x < NRANGES; ++x) C.range[x] = im->c.range[x];
  } else if (im->rgb && (im->kind == K_HAM6 || im->kind == K_HAM8) && im->has_colours) {
    for (x = 0; x < MIN(ncol, im->has_colours); ++x) C.rgb[x] = im->c.rgb[x];
  }
  colours_changed();
  for (y = 0; y < h; ++y)
    for (x = 0; x < w; ++x) {
      const px c = im->p[y * w + x];
      P.base[y * w + x] = c >> 24 == 255 && !im->ground ? 0 : rgb ? picture_px(im, c) : im->rgb || c >> 24 ? (px)nearest(picture_px(im, c)) : c;
    }
  copy_mem(P.work, P.base, (u32)(w * h) * 4);
  if (P.rgb && !KIND_IS_RGB(D.kind)) best_palette(ncol, 0);
  set_fg(fgi >= ncol || fgi == bgi ? 1 : fgi);
  set_bg(0);
  brushes_convert();
  page_ready();
}

static void picture_here(const struct Image *im) { /* into the frame of an animation */
  int x, y;
  const int own = !P.rgb && !im->rgb && im->has_colours;
  sys_pointer(PTR_BUSY);
  if (own && frames[frame].pal) { /* it takes the palette along */
    last_colours = C;
    for (x = 0; x < MIN(ncol, im->has_colours); ++x) C.rgb[x] = im->c.rgb[x];
    copy_mem(frames[frame].pal, C.rgb, 1024);
    show_palette();
  }
  for (y = 0; y < P.h; ++y)
    for (x = 0; x < P.w; ++x) {
      const px c = x < im->w && y < im->h ? im->p[y * im->w + x] : 0;
      P.work[y * P.w + x] = x >= im->w || y >= im->h ? bg : to_page(picture_px(im, c));
    }
  touch_all();
  op_commit();
  redraw_all();
}

static void load_picture(const char *name) {
  struct Image im;
  const char *e = "The file cannot be read.";
  struct Room room, *fit = 0;
  int n, w, h;
  u8 *d;
  sys_pointer(PTR_BUSY);
  d = file_read(name, &n);
  if (d && picture_size(d, n, &w, &h) && (w > D.w || h > D.h)) { /* a photo is mostly larger than any screen */
    char b[200], *p = str_add(b, "The picture is ");
    p = str_num(str_add(str_num(p, w), " x "), h);
    str_add(p, ",\nlarger than the screen.");
    room.w = D.w, room.h = D.h, room.ax = D.ax, room.ay = D.ay;
    if (ui_ask(b, "Fit It", "Full Size")) fit = &room;
    sys_pointer(PTR_BUSY);
  }
  if (d) e = picture_read(d, n, &im, fit);
  mem_put(d);
  note[0] = 0;
  bar_draw();
  if (e) {
    ui_tell(e);
    return;
  }
  if (nframes > 1 && ui_ask("Load it into this frame,\nor start anew with it?", "This Frame", "Anew")) picture_here(&im);
  else picture_show(&im);
  mem_put(im.p);
}

static void report(const char *e) {
  if (e) ui_tell(e);
}

static int file_head(const char *name, u8 *d, int n) { /* what it starts with */
  const int f = f_open(name, 0);
  int got = 0, i;
  if (f) got = f_read(f, d, n), f_close(f);
  for (i = MAX(got, 0); i < n; ++i) d[i] = 0;
  return got == n;
}
enum { NO_ANIM, IFF_ANIM, NYX_ANIM };
static int anim_kind(const char *name) {
  u8 d[12];
  if (!file_head(name, d, 12)) return NO_ANIM;
  return is_reel(d, 12) ? NYX_ANIM : d[0] == 'F' && d[1] == 'O' && d[8] == 'A' && d[9] == 'N' && d[10] == 'I' ? IFF_ANIM : NO_ANIM;
}

static void load_anim(const char *name, int append) {
  const char *e = 0;
  const int kind = anim_kind(name);
  struct Reel r;
  sys_pointer(PTR_BUSY);
  if (kind == NYX_ANIM) e = reel_load(&r, name);
  if (!e && !append) {
    struct Image *im = mem_get(sizeof(*im));
    int ok = 0;
    e = !im ? no_memory : kind == NYX_ANIM ? reel_first(&r, im) : ilbm_load(name, im); /* the first frame tells size and format */
    if (!e) {
      picture_show(im);
      mem_put(im->p);
      ok = !quit && P.w == im->w && P.h == im->h;
    }
    mem_put(im);
    if (!ok) {
      if (kind == NYX_ANIM) reel_free(&r);
      report(e);
      return;
    }
    sys_pointer(PTR_BUSY);
  } else if (e) {
    ui_tell(e);
    return;
  }
  if (kind == NYX_ANIM) {
    const int rate = r.rate;
    e = reel_frames(&r, append);
    if (!append) { /* its sound becomes ours */
      sound_drop(&SND);
      SND.pcm = r.pcm, SND.n = r.npcm, SND.all = 1;
      r.pcm = 0;
    }
    reel_free(&r);
    if (!append) play_rate = rate;
  } else e = anim_load(name, append);
  if (!append) play_from = 1, play_to = 0;
  note[0] = 0;
  panel_on = 1;
  show_palette();
  redraw_all();
  report(e);
}

static int load_name(const char *title, char *name) { return ui_file(title, "Load", name, 1, 0); }
static int save_name(const char *title, char *name) { return ui_file(title, "Save", name, 0, 0); }
static const char *load_image(const char *name, struct Image *im) {
  const char *e;
  sys_pointer(PTR_BUSY);
  e = picture_load(name, im);
  note[0] = 0;
  bar_draw();
  return e;
}

/* PNG or JPEG, by the end of the name. Returns 0 when it is neither. */
static int save_other(const char *name, const px *p, int w, int h, int brush) {
  static int quality = 90;
  const int kind = name_kind(name);
  const char *e;
  if (kind == FILE_PDF && !brush) {
    sys_pointer(PTR_BUSY);
    report(pdf_save(name, frame, frame, PAPER_A4));
    note[0] = 0;
    bar_draw();
    return 1;
  }
  if (kind != FILE_PNG && kind != FILE_JPEG) return 0;
  if (kind == FILE_JPEG && !ui_number("JPEG", "Quality", &quality, 1, 100)) return 1;
  sys_pointer(PTR_BUSY);
  e = picture_save(name, p, w, h, P.rgb, kind, quality, brush);
  note[0] = 0;
  bar_draw();
  report(e);
  return 1;
}

/* ---- playing ---- */

static int next_event(struct Ev *e, int wait);
static void animate_goto(int n) {
  hover_off();
  frame_go(n);
  if (frames[frame].pal) show_palette();
  apanel_draw();
  if (!panel_on && nframes > 1) {
    char b[40];
    str_num(str_add(str_num(str_add(b, "Frame "), frame + 1), "/"), nframes);
    info_text(b);
  }
}

static void slide(struct Ev *e) { /* through the frames, with the mouse */
  const int room = MAX(ap_slide.x1 - ap_slide.x0 - 4 * sx, 1);
  while (e->type != EV_UP) {
    const int n = CLAMP((e->x - ap_slide.x0 - 2 * sx) * nframes / room, 0, nframes - 1);
    if (n != frame) animate_goto(n), refresh();
    if (!next_event(e, 1)) break;
    if (e->type == EV_KEY && e->key == KEY_ESC) break;
  }
}

static void pictures_save(const char *name, int kind, int from, int to) { /* name001.png and so on */
  char full[PATH + 12];
  const int at = frame, n = str_len(name);
  const char *e = 0;
  static int quality = 90;
  int i, dot = n;
  while (dot > 0 && name[dot - 1] != '.' && name[dot - 1] != '/' && name[dot - 1] != ':') --dot;
  dot = dot > 0 && name[dot - 1] == '.' ? dot - 1 : n;
  if (kind == FILE_JPEG && !ui_number("JPEG", "Quality", &quality, 1, 100)) return;
  sys_pointer(PTR_BUSY);
  for (i = from; i <= to && !e; ++i) {
    char *p;
    const int k = i - from + 1;
    str_add(full, name);
    p = full + dot;
    if (k < 100) *p++ = '0';
    if (k < 10) *p++ = '0';
    str_add(str_num(p, k), name + dot);
    frame_go(i);
    if (kind == FILE_IFF) e = ilbm_save(full, P.base, P.w, P.h, P.rgb, D.kind == K_HAM6 ? AS_HAM6 : D.kind == K_HAM8 ? AS_HAM8 : AS_PAGE, 0);
    else e = picture_save(full, P.base, P.w, P.h, P.rgb, kind, quality, 0);
  }
  note[0] = 0;
  animate_goto(at);
  redraw_all();
  report(e);
}

static void anim_write(int format, int from, int to) { /* to anim_name */
  const char *e = 0;
  frame_keep();
  sys_pointer(PTR_BUSY);
  if (format >= SA_IFF) {
    pictures_save(anim_name, format == SA_IFF ? FILE_IFF : format == SA_PNG ? FILE_PNG : FILE_JPEG, from - 1, to - 1);
    return;
  }
  if (format <= SA_NYX24) {
    struct Reel r;
    const struct Rect all = {0, 0, P.w, P.h};
    e = frames_reel(&r, from - 1, to - 1, format == SA_NYX ? D.kind : K_RGB24, format == SA_NYX ? D.depth : 24, all, 0);
    if (!e) {
      r.rate = play_rate;
      r.id = mode_now.id;
      reel_sound(&r, &SND, from - 1);
      e = reel_save(&r, anim_name);
      reel_free(&r);
    }
  } else e = anim_save(anim_name, from - 1, to - 1, format == SA_HAM8 && P.rgb ? AS_HAM8 : format == SA_HAM6 && P.rgb ? AS_HAM6 : AS_PAGE);
  note[0] = 0;
  bar_draw();
  report(e);
}

static void save_anim(void) {
  static int format;
  int from = play_from, to = play_to ? play_to : nframes;
  static const char *const ends[] = {".nyxanim", ".nyxanim", ".anim", ".anim", ".anim", ".iff", ".png", ".jpg"};
  from = CLAMP(from, 1, nframes), to = CLAMP(to, from, nframes);
  if (!req_save_anim(&format, &from, &to)) return;
  if (!ui_file(format >= SA_IFF ? "Name of the Pictures" : "Save Animation", "Save", anim_name, 0, ends[format])) return;
  anim_write(format, from, to);
}

static void palette_of_frame(int i, const u32 *pal) {
  if (!frames[i].pal) frames[i].pal = mem_get(1024);
  if (frames[i].pal) copy_mem(frames[i].pal, pal, 1024);
}
static void palettes_all(void) { /* every frame gets one, with the colours that it has now */
  int i;
  for (i = 0; i < nframes; ++i)
    if (!frames[i].pal) palette_of_frame(i, C.rgb);
}


static struct Reel reel; /* from the last time: frames that are still the same need not be drawn again */

static void play(int how, int back) { /* ROUND, ONCE or PINGPONG */
  const int from = CLAMP(play_from - 1, 0, nframes - 1), to = play_to ? CLAMP(play_to - 1, from, nframes - 1) : nframes - 1, at = frame;
  const u32 size = D.stride * (u32)(D.kind == K_PACK ? D.h / 4 : D.h);
  struct Playing p = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  struct Reel now;
  struct Store keep;
  struct Rect r;
  const char *e;
  int k, kept, end, planes = 0;
  if (to <= from) return;
  hover_off();
  refresh();
  frame_keep();
  sys_pointer(PTR_BUSY);
  r.x0 = CLAMP(view[0].px, 0, MAX(P.w - D.w, 0)), r.y0 = CLAMP(view[0].py, 0, MAX(P.h - D.h, 0));
  r.x1 = MIN(r.x0 + D.w, P.w), r.y1 = MIN(r.y0 + D.h, P.h);
  e = frames_reel(&now, from, to, D.kind, D.depth, r, &reel);
  if (e == no_memory && reel.n) {
    reel_free(&reel);
    e = frames_reel(&now, from, to, D.kind, D.depth, r, 0);
  }
  reel_free(&reel);
  note[0] = 0;
  bar_draw();
  flush();
  if (e) {
    if (e == no_memory) ui_tell(e);
    sys_pointer(PTR_CROSS);
    return;
  }
  reel = now;
  reel.rate = play_rate;
  reel_sound(&reel, &SND, from);
  while (planes < 10 && D.plane[planes]) ++planes;
  kept = store_new(&keep, size * (u32)planes); /* what the display shows now */
  for (k = 0; k < planes && kept; ++k) store_put(&keep, (u32)k * size, D.plane[k], size);
  sys_pointer(PTR_NONE);
  p.how = how, p.step = back ? -1 : 1, p.rate = play_rate;
  p.at = back ? to - from : 0;
  p.cycling = cycling, p.colours = &C;
  end = reel_play(&reel, &p);
  play_rate = p.rate;
  cycling = p.cycling;
  for (k = 0; k < planes && kept; ++k) store_take(&keep, (u32)k * size, D.plane[k], size);
  if (kept) store_drop(&keep);
  else all_dirty();
  show_palette();
  flush();
  if (reel_bytes(&reel) / 1024 > (mem_free(1) + mem_free(2)) / 4) reel_free(&reel); /* there is something better to do with the memory */
  if (end < 0) ui_tell(no_memory);
  else if (end) animate_goto(from + p.at); /* stopped: stay where it is */
  else if (at != frame) animate_goto(at);
  sys_pointer(PTR_CROSS);
}

/* ---- macros: what has been done with mouse and keys, once more ---- */

static struct Ev *tape;
static int ntape, tape_at = -1, tape_room;
static int next_event(struct Ev *e, int wait) {
  if (tape_at >= 0 && tape_at < ntape) {
    *e = tape[tape_at++];
    if (tape_at == ntape) tape_at = -1;
    return 1;
  }
  if (!sys_event(e, wait)) return 0;
  if (e->type == EV_PORT) return 1;
  if (recording && e->type != EV_TICK && e->type != EV_ACTIVE) {
    if (ntape == tape_room) {
      struct Ev *t = mem_get((u32)(tape_room + 2000) * sizeof(*t));
      if (!t) {
        recording = 0;
        return 1;
      }
      if (tape) copy_mem(t, tape, (u32)ntape * sizeof(*t));
      mem_put(tape);
      tape = t;
      tape_room += 2000;
    }
    tape[ntape++] = *e;
  }
  return 1;
}

/* ---- settings ---- */

static const char prefs_name[] = "PROGDIR:NyxPaint.prefs";
struct Prefs { u32 magic; struct Options o; u32 id; int kind, w, h, depth, rgb, rate; };
#define PREFS 0x4E595032u
static void prefs_save(void) {
  struct Prefs p;
  const int f = f_open(prefs_name, 1);
  p.magic = PREFS + sizeof(p);
  p.o = O;
  p.id = mode_now.id, p.kind = mode_now.kind, p.w = D.w, p.h = D.h, p.depth = D.depth, p.rgb = P.rgb | bar_choice << 8, p.rate = play_rate;
  if (!f || f_write(f, &p, sizeof(p)) != (int)sizeof(p)) ui_tell("The settings cannot be saved.");
  else bar_text("Saved");
  if (f) f_close(f);
}
static int prefs_load(struct Prefs *p) {
  const int f = f_open(prefs_name, 0);
  int ok;
  if (!f) return 0;
  ok = f_read(f, p, sizeof(*p)) == (int)sizeof(*p) && p->magic == PREFS + sizeof(*p);
  f_close(f);
  if (ok) bar_choice = CLAMP(p->rgb >> 8, BAR_AUTO, BAR_TEXT), p->rgb &= 1; /* settings from before this have 0 there */
  return ok;
}

/* ---- commands ---- */

static void to_true_colour(int on) {
  const struct Colours keep = C;
  if (P.rgb == on) return;
  if (!on && (D.kind == K_HAM6 || D.kind == K_HAM8 || D.kind == K_HAM10)) {
    ui_tell("HAM needs a page in true colour.");
    return;
  }
  hover_off();
  sys_pointer(PTR_BUSY);
  last_colours = C;
  if (!on) best_palette(ncol, 0);
  if (!page_change(P.w, P.h, on)) {
    C = keep;
    colours_changed();
    ui_tell("There is not enough memory.");
  }
  page_ready();
}

static void arrange(void) { /* sorts the palette; the picture looks the same */
  int i, k, by = 0, key[256];
  px at[256], to[256];
  struct Gad g[] = {RADIO(2, 4, "By brightness", &by, 0), RADIO(2, 17, "By hue", &by, 1), OK_CANCEL(44, 34)};
  struct Panel p = {"Arrange Palette", 44, 50, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  struct Colours n = C;
  const int count = D.kind == K_EHB ? 32 : ncol;
  if (ui_run(&p) != OK) return;
  for (i = 0; i < count; ++i) {
    int h, s, v;
    to_hsv(C.rgb[i], &h, &s, &v);
    key[i] = by ? (s < 24 ? v : 2000 + h * 256 + v) : (int)((C.rgb[i] >> 16) * 3 + (C.rgb[i] >> 8 & 255) * 6 + (C.rgb[i] & 255));
    at[i] = (px)i;
  }
  for (i = 1; i < count; ++i) { /* the first one stays: it is the border */
    const px t = at[i];
    for (k = i; k > 1 && key[at[k - 1]] > key[t]; --k) at[k] = at[k - 1];
    at[k] = t;
  }
  for (i = 0; i < 256; ++i) to[i] = (px)i;
  for (i = 0; i < count; ++i) n.rgb[i] = C.rgb[at[i]], to[at[i]] = (px)i;
  if (D.kind == K_EHB)
    for (i = 0; i < 32; ++i) to[32 + i] = 32 + to[i];
  for (i = 0; i < NRANGES; ++i)
    for (k = 0; k < BEADS; ++k)
      if (n.range[i].bead[k] >= 0) n.range[i].bead[k] = (s16)to[n.range[i].bead[k] & 255];
  last_colours = C;
  C = n;
  if (!P.rgb) {
    const int first = frame;
    int f;
    for (f = 0; f < nframes; ++f) {
      if (nframes > 1) frame_go(f);
      for (i = 0; i < P.w * P.h; ++i) P.base[i] = P.work[i] = to[P.base[i] & 255];
      if (nframes > 1) frame_keep();
    }
    if (nframes > 1) frame_go(first);
    if (spare_px)
      for (i = 0; i < P.w * P.h; ++i) spare_px[i] = to[spare_px[i] & 255];
    undo_clear();
    for (i = 0; i < P.h; ++i) dirty_add(&fresh, i, 0, P.w);
  }
  set_fg((int)to[fgi]);
  set_bg((int)to[bgi]);
  show_palette();
  redraw_all();
}

static void merge(int front) {
  int i;
  if (!spare_px) return;
  for (i = 0; i < P.w * P.h; ++i) {
    const px s = spare_px[i];
    if (front ? s != bg : P.base[i] == bg) P.work[i] = s;
  }
  touch_all();
  op_commit();
}

static void spare_swap(void) {
  px *t;
  if (!spare_make()) {
    ui_tell("There is not enough memory for a second page.");
    return;
  }
  t = P.base;
  P.base = spare_px;
  spare_px = t;
  copy_mem(P.work, P.base, (u32)(P.w * P.h) * 4);
  undo_clear();
  redraw_all();
}

static void texture_from(const px *p, int w, int h, int rgb, const u32 *pal) {
  int i;
  mem_put(texture);
  texture = mem_get((u32)(w * h));
  if (!texture) return;
  texture_w = w, texture_h = h;
  for (i = 0; i < w * h; ++i) {
    const u32 c = rgb ? p[i] & RGB_MASK : pal[p[i] & 255];
    texture[i] = p[i] >> 24 == 255 ? 0 : (u8)(((c >> 16) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10);
  }
  O.texture_on = 1;
}

static void paper(void) { /* a built-in texture: coarse drawing paper */
  int x, y, k;
  px *p = mem_get(128 * 128 * 4), *q = mem_get(128 * 128 * 4);
  if (p && q) {
    for (x = 0; x < 128 * 128; ++x) p[x] = rnd() & 255;
    for (k = 0; k < 2; ++k) {
      for (y = 0; y < 128; ++y)
        for (x = 0; x < 128; ++x)
          q[y * 128 + x] = (p[y * 128 + x] * 2 + p[y * 128 + ((x + 1) & 127)] + p[((y + 1) & 127) * 128 + x]) / 4;
      copy_mem(p, q, 128 * 128 * 4);
    }
    for (x = 0; x < 128 * 128; ++x) p[x] = (u32)CLAMP(((int)p[x] - 128) * 5 / 2 + 128, 0, 255) * 0x010101;
    texture_from(p, 128, 128, 1, 0);
  }
  mem_put(p);
  mem_put(q);
}

static void brush_double(int fx, int fy, int half) {
  const struct Brush *b = brush_now();
  if (brush_kind != B_CUSTOM || !b) return;
  brush_each(brush_scale, half ? MAX(b->w / 2, 1) : b->w * fx, half ? MAX(b->h / 2, 1) : b->h * fy);
}

static struct Brush *each_outline(const struct Brush *b, int a, int c) { return (void)a, (void)c, brush_outline(b, fg); }
static struct Brush *each_trim(const struct Brush *b, int a, int c) { return (void)a, (void)c, brush_trim(b); }
static struct Brush *each_rot90(const struct Brush *b, int a, int c) { return (void)a, (void)c, brush_rot90(b); }
static void brush_all(void (*f)(struct Brush *, int), int a) {
  int i;
  if (brush_kind != B_CUSTOM) return;
  if (anim_brush) for (i = 0; i < ncels; ++i) f(cels[i], a);
  else if (custom) f(custom, a);
}
static void all_solid(struct Brush *b, int a) { brush_solid(b, (px)a); }
static void all_handle(struct Brush *b, int a) { brush_handle(b, a); }
static void all_swap(struct Brush *b, int a) { brush_swap(b, bg, fg, a); }
static void all_remap(struct Brush *b, int a) { (void)a, brush_remap(b); }
static void all_trans(struct Brush *b, int a) { (void)a, brush_transparency(b, bg); }

static void cels_from(struct Rect r, int n, int cut) { /* n frames from this one on */
  struct Brush **list;
  int i;
  const int at = frame;
  list = mem_get((u32)n * sizeof(*list));
  for (i = 0; i < n && list; ++i) {
    frame_go(at + i);
    if (!(list[i] = brush_pick(0, r, cut, 0))) break;
    if (cut) op_commit();
  }
  n = list ? i : 0;
  frame_go(at);
  if (!n) {
    mem_put(list);
    ui_tell("Nothing could be picked up.");
    return;
  }
  cels_free();
  cels = list;
  ncels = n;
  cel_duration = n;
  cel_dir = 1;
  anim_brush = 1;
  brush_kind = B_CUSTOM;
  set_tool(T_FREE, 0);
}

static void pick_cels(void) { /* the same place of every frame */
  struct Ev e;
  struct Rect r;
  int n = nframes, x, y, x0 = 0, y0 = 0, down = 0;
  if (!ui_number("Pick Up Brush", "Frames", &n, 1, nframes)) return;
  bar_text("Drag over what to pick up");
  hover_off();
  for (;;) {
    refresh();
    if (!next_event(&e, 1)) continue;
    if (e.type == EV_KEY && e.key == KEY_ESC) break;
    phase = 1;
    to_page_xy(&e, &x, &y);
    phase = 0;
    if (e.type == EV_DOWN) x0 = x, y0 = y, down = 1;
    if (!down) continue;
    op_restore();
    r.x0 = MIN(x0, x), r.y0 = MIN(y0, y), r.x1 = MAX(x0, x) + 1, r.y1 = MAX(y0, y) + 1;
    if (e.type == EV_UP) break;
    dotted_box(r.x0, r.y0, r.x1 - 1, r.y1 - 1);
  }
  op_restore();
  note[0] = 0;
  if (e.type != EV_UP) return;
  cels_from(r, n, 0);
}

static void show_page(void) { /* nothing but the page, until a key or button is pressed */
  const int tb = toolbox_on, mb = bar_on, ap = panel_on, mag = magnified;
  struct Ev e;
  hover_off();
  toolbox_on = bar_on = panel_on = magnified = 0;
  redraw_all();
  sys_pointer(PTR_NONE);
  for (;;) {
    if (cycling) show_cycle();
    if (!sys_event(&e, !cycling)) {
      sys_frame();
      continue;
    }
    if (e.type == EV_KEY && e.key == KEY_TAB) cycling = !cycling, show_palette();
    else if (e.type == EV_DOWN || e.type == EV_KEY) break;
  }
  toolbox_on = tb, bar_on = mb, panel_on = ap, magnified = mag;
  redraw_all();
  sys_pointer(PTR_CROSS);
}

static void preview_move(void) { /* frames of the brush, over and over, nothing is painted */
  int i = 0;
  struct Ev e;
  const struct Brush *b = brush_now();
  if (!b) return;
  for (;;) {
    struct Persp v;
    op_restore();
    move_space(&MV, i, &v);
    {
      const struct Persp keep = V;
      const int on = persp_on;
      V = v;
      persp_on = 1;
      if (b->w * b->h > 10000) brush_ghost(v.at.x, v.at.y);
      else {
        ink_setup(0);
        persp_draw(&v, b, 0, 0, 256);
      }
      V = keep;
      persp_on = on;
    }
    refresh();
    sys_frame();
    sys_frame();
    if (sys_event(&e, 0) && (e.type == EV_KEY || e.type == EV_DOWN)) break;
    i = (i + 1) % MAX(MV.count, 1);
  }
  op_restore();
}

static void do_move(int camera) {
  for (;;) {
    const int r = req_move(camera);
    if (!r) return;
    if (!brush_now() && !camera) return;
    if (r == 2) {
      if (!camera) preview_move();
      continue;
    }
    sys_pointer(PTR_BUSY);
    hover_off();
    if (camera ? !camera_move(&MV, move_fill) : !move_draw(&MV, move_trails, move_fill)) bar_text("Stopped");
    if (!camera && MV.count > 0) { /* go on from where it has come to */
      struct Persp v;
      move_space(&MV, MV.count - 1, &v);
      if (!MV.come_to) V = v;
    }
    note[0] = 0;
    panel_on = nframes > 1;
    redraw_all();
    return;
  }
}

static int went = 1; /* with Go To */
static void frames_done(void) {
  if (nframes > 1) panel_on = 1;
  note[0] = 0;
  redraw_all();
}

static void command(int c) {
  int n, i;
  char *nm;
  const int keep_phase = c == C_COORDS || c == C_CYCLE || c == C_BARS || c == C_BAR || c == C_MEMORY;
  if (!keep_phase) tool_end();
  hover_off();
  if (c != C_REPLAY && c != C_RECORD && c != C_UNDO) last_command = c;
  if (note[0] && c != C_MEMORY) {
    note[0] = 0;
    bar_draw();
  }
  if (c >= C_MODE && c < C_MODE + NMODES) {
    n = c - C_MODE;
    if (n == M_RUB && !spare_make()) return;
    O.mode = n;
    bar_text(m_mode[n].name);
    return;
  }
  if (c >= C_TOOL && c < C_LAST_ONE) {
    set_tool((c - C_TOOL) % NTOOLS, (c - C_TOOL) / NTOOLS);
    return;
  }
  switch (c) {
    case C_LOAD: if (load_name("Load Picture", pic_name)) load_picture(pic_name); break;
    case C_SAVE:
    case C_SAVE_HAM8:
    case C_SAVE_HAM6:
      if (c != C_SAVE && !P.rgb) {
        ui_tell("HAM is for pages in true colour.");
        break;
      }
      if (ui_file("Save Picture", "Save", pic_name, 0, c == C_SAVE ? 0 : ".iff")) {
        int as = c == C_SAVE_HAM8 ? AS_HAM8 : c == C_SAVE_HAM6 ? AS_HAM6 : D.kind == K_HAM6 ? AS_HAM6 : D.kind == K_HAM8 ? AS_HAM8 : AS_PAGE;
        if (save_other(pic_name, P.base, P.w, P.h, 0)) break;
        sys_pointer(PTR_BUSY);
        report(ilbm_save(pic_name, P.base, P.w, P.h, P.rgb, as, 0));
      }
      break;
    case C_SAVE_PNG:
    case C_SAVE_JPEG:
      if (ui_file("Save Picture", "Save", pic_name, 0, c == C_SAVE_PNG ? ".png" : ".jpg")) save_other(pic_name, P.base, P.w, P.h, 0);
      break;
    case C_SAVE_PDF: {
      static int paper;
      int from = frame, to = frame, all = 0;
      if (!req_pdf(&paper, nframes > 1 ? &all : 0)) break;
      if (all) from = 0, to = nframes - 1;
      if (!ui_file("Save PDF", "Save", pic_name, 0, ".pdf")) break;
      sys_pointer(PTR_BUSY);
      frame_keep();
      report(pdf_save(pic_name, from, to, paper));
      if (all) frame_go(frame);
      note[0] = 0;
      bar_draw();
      break;
    }
    case C_DELETE: {
      static char name[PATH];
      if (ui_file("Delete File", "Delete", name, 1, 0) && ui_ask("Delete this file for good?", "Delete", "Cancel") && !f_delete(name)) ui_tell("It cannot be deleted.");
      break;
    }
    case C_FLIPH:
    case C_FLIPV:
      page_flip(c == C_FLIPV);
      op_commit();
      break;
    case C_SWAP: spare_swap(); break;
    case C_COPY_SPARE: if (spare_make()) copy_mem(spare_px, P.base, (u32)(P.w * P.h) * 4); break;
    case C_MERGE_F:
    case C_MERGE_B: merge(c == C_MERGE_F); break;
    case C_DEL_PAGE:
      if (spare_px) spare_swap();
      mem_put(spare_px);
      spare_px = 0;
      if (O.mode == M_RUB) O.mode = M_MATTE;
      break;
    case C_SIZE: {
      int w = P.w, h = P.h;
      if (!req_size("Page Size", &w, &h, MAXW, MAXH) || (w == P.w && h == P.h)) break;
      last_colours = C;
      if (!page_change(w, h, P.rgb)) {
        ui_tell("There is not enough memory for this page.");
        if (!P.work) quit = 1;
      }
      page_ready();
      break;
    }
    case C_SHOW: show_page(); break;
    case C_FORMAT: if (req_format("Screen Format", 1)) change_format(); break;
    case C_ABOUT: req_about(); break;
    case C_QUIT: if (ui_ask("Leave NyxPaint?\nWhat has not been saved is lost.", "Leave", "Stay")) quit = 1; break;

    case C_BLOAD:
      if (load_name("Load Brush", brush_name)) {
        struct Image im;
        const char *e = load_image(brush_name, &im);
        struct Brush *b = e ? 0 : brush_new(im.w, im.h);
        report(e);
        if (!b) break;
        b->rgb = im.rgb;
        for (i = 0; i < 256; ++i) b->pal[i] = im.c.rgb[i];
        for (i = 0; i < im.w * im.h; ++i) b->p[i] = im.masked == 2 && !im.rgb && im.p[i] == (px)im.trans ? CLEAR : im.p[i];
        mem_put(im.p);
        brush_taken(b);
      }
      break;
    case C_BSAVE:
      if (!custom) bar_text("There is no brush");
      else if (ui_file("Save Brush", "Save", brush_name, 0, ".iff")) report(ilbm_save(brush_name, custom->p, custom->w, custom->h, P.rgb, AS_BRUSH, custom));
      break;
    case C_BSAVE_PNG:
    case C_BSAVE_JPEG:
      if (!custom) bar_text("There is no brush");
      else if (ui_file("Save Brush", "Save", brush_name, 0, c == C_BSAVE_PNG ? ".png" : ".jpg")) save_other(brush_name, custom->p, custom->w, custom->h, 1);
      break;
    case C_BCOPY: {
      int bytes;
      u8 *d = custom ? ilbm_make(custom->p, custom->w, custom->h, P.rgb, AS_BRUSH, custom, &bytes) : 0;
      if (d) clip_write(d, bytes), bar_text("Copied");
      mem_put(d);
      break;
    }
    case C_BPASTE: {
      int bytes;
      u8 *d = clip_read(&bytes);
      struct Image im;
      if (d && !ilbm_read(d, bytes, &im)) {
        struct Brush *b = brush_new(im.w, im.h);
        if (b) {
          b->rgb = im.rgb;
          for (i = 0; i < 256; ++i) b->pal[i] = im.c.rgb[i];
          for (i = 0; i < im.w * im.h; ++i) b->p[i] = im.masked == 2 && !im.rgb && im.p[i] == (px)im.trans ? CLEAR : im.p[i];
          brush_taken(b);
        }
        mem_put(im.p);
      } else bar_text("No picture in the clipboard");
      mem_put(d);
      break;
    }
    case C_BRESTORE: if (custom) brush_kind = B_CUSTOM, anim_brush = 0, set_tool(tool == T_BRUSH ? T_FREE : tool, filled); break;
    case C_BTO_SPARE:
      if (!custom) break;
      brush_free(spare_brush);
      spare_brush = brush_copy(custom);
      break;
    case C_BSWAP: {
      struct Brush *b = spare_brush;
      if (!b) break;
      spare_brush = custom;
      custom = 0;
      brush_use(b);
      break;
    }
    case C_MORPH:
      n = MAX(ncels, 8);
      if (!custom || !spare_brush) bar_text("This needs a brush and a spare brush");
      else if (ui_number("Morph", "Cels", &n, 2, 500) && !morph(n)) ui_tell("There is not enough memory.");
      break;
    case C_STRETCH: want_change(1); break;
    case C_HALVE: brush_double(1, 1, 1); break;
    case C_DOUBLE: brush_double(2, 2, 0); break;
    case C_DOUBLEX: brush_double(2, 1, 0); break;
    case C_DOUBLEY: brush_double(1, 2, 0); break;
    case C_BSIZE:
      if (brush_kind == B_CUSTOM) {
        const struct Brush *b = brush_now();
        int w = b->w, h = b->h;
        if (req_size("Brush Size", &w, &h, 2000, 2000)) brush_each(brush_scale, w, h);
      } else {
        n = brush_size;
        if (ui_number("Brush Size", "Pixels", &n, 1, 100)) brush_builtin(brush_kind, n);
      }
      break;
    case C_BFLIPX: brush_all(brush_flip, 0); break;
    case C_BFLIPY: brush_all(brush_flip, 1); break;
    case C_OUTLINE: if (brush_kind == B_CUSTOM) brush_each(each_outline, 0, 0); break;
    case C_TRIM: if (brush_kind == B_CUSTOM) brush_each(each_trim, 0, 0); break;
    case C_ROT90: if (brush_kind == B_CUSTOM) brush_each(each_rot90, 0, 0); break;
    case C_ROTATE: want_change(2); break;
    case C_SHEAR: want_change(3); break;
    case C_BENDH: want_change(4); break;
    case C_BENDV: want_change(5); break;
    case C_PLACE: want_change(6); break;
    case C_HANDLE: {
      static int corner;
      corner = (corner + 1) % 5;
      brush_all(all_handle, corner);
      break;
    }
    case C_SOLID: brush_all(all_solid, (int)fg); break;
    case C_BTRANS: brush_all(all_trans, 0); break;
    case C_BG_FG: brush_all(all_swap, 0); break;
    case C_BG_X_FG: brush_all(all_swap, 1); break;
    case C_BREMAP: brush_all(all_remap, 0); break;
    case C_BPAL:
      if (!custom || P.rgb) break;
      last_colours = C;
      for (i = 0; i < ncol; ++i) C.rgb[i] = custom->pal[i];
      show_palette();
      redraw_all();
      break;
    case C_FRAME_ONLY: O.frame_only = !O.frame_only; break;
    case C_PATTERN:
      if (!custom) break;
      brush_free(pattern);
      pattern = brush_copy(custom);
      O.fill = F_PATTERN;
      bar_text("Fill type: pattern");
      break;
    case C_BFREE:
      brush_free(custom);
      custom = 0;
      brush_builtin(B_ROUND, 1);
      break;

    case C_ALOAD:
    case C_AAPPEND: if (load_name(c == C_ALOAD ? "Load Animation" : "Append Animation", anim_name)) load_anim(anim_name, c == C_AAPPEND); break;
    case C_ASAVE: save_anim(); break;
    case C_SOUND:
      if (nframes < 2 && !HAS_SOUND(&SND)) ui_tell("The sound goes along with an animation:\nmake or load one first.");
      else req_sound(&SND, nframes, play_rate);
      break;
    case C_MOVE: do_move(0); break;
    case C_CAMERA: do_move(1); break;
    case C_MARK_S:
    case C_MARK_E:
      V.at.x = last_x < 0 ? P.w / 2 : last_x, V.at.y = last_y < 0 ? P.h / 2 : last_y;
      move_mark(c == C_MARK_E);
      if (c == C_MARK_E && MV.have_start) V.at = MV.start, MV.come_to = 0;
      bar_text(c == C_MARK_S ? "The move starts here" : "The move ends here");
      break;
    case C_ABLOAD: if (load_name("Load Anim Brush", cels_name)) report(cels_load(cels_name)), set_tool(T_FREE, 0), note[0] = 0; break;
    case C_ABSAVE: if (save_name("Save Anim Brush", cels_name)) report(cels_save(cels_name)), note[0] = 0; break;
    case C_ABPICK: pick_cels(); break;
    case C_ABSET: req_animbrush(); break;
    case C_ABUSE: if (ncels) anim_brush = 1, brush_kind = B_CUSTOM; break;
    case C_ABFREE:
      cels_free();
      if (!custom) brush_builtin(B_ROUND, 1);
      break;
    case C_ADD:
      if (!frames_insert(frame + 1, 1)) ui_tell("There is not enough memory for another frame.");
      else frame_go(frame + 1);
      frames_done();
      break;
    case C_ADDN:
      n = 1;
      if (!ui_number("Add Frames", "Number", &n, 1, 9999)) break;
      sys_pointer(PTR_BUSY);
      if (!frames_insert(frame + 1, n)) ui_tell("There is not enough memory for so many frames.");
      else frame_go(frame + 1);
      frames_done();
      break;
    case C_COPYF: {
      int from = 1, to = nframes;
      if (nframes < 2 || !req_span("Copy This Frame to", &from, &to)) break;
      frame_keep();
      for (i = from - 1; i < to; ++i) {
        if (i != frame && frames[i].s.bytes) store_put(&frames[i].s, 0, P.base, (u32)(P.w * P.h) * 4);
        if (frames[frame].pal) palette_of_frame(i, C.rgb);
      }
      undo_clear();
      light_changed();
      redraw_all();
      break;
    }
    case C_TURNF: {
      int from = 1, to = nframes;
      if (nframes < 2 || !req_span("Turn the Order Round", &from, &to)) break;
      frame_keep();
      for (i = from - 1, n = to - 1; i < n; ++i, --n) {
        const struct Frame t = frames[i];
        frames[i] = frames[n], frames[n] = t;
      }
      frame_again();
      undo_clear();
      show_palette();
      redraw_all();
      break;
    }
    case C_DELR: {
      int from = frame + 1, to = frame + 1;
      if (nframes < 2 || !req_span("Delete Frames", &from, &to)) break;
      frames_remove(from - 1, to - from + 1);
      frames_done();
      break;
    }
    case C_DELF: frames_remove(frame, 1), frames_done(); break;
    case C_DELALL:
      if (nframes > 1 && ui_ask("Delete all other frames?", "Delete", "Cancel")) {
        frames_remove(frame + 1, nframes - frame - 1);
        if (nframes > 1) frames_remove(0, nframes - 1);
        frames_done();
      }
      break;
    case C_SETF:
      n = nframes;
      if (!ui_number("Frames", "Number", &n, 1, 9999)) break;
      sys_pointer(PTR_BUSY);
      if (!frames_set(n)) ui_tell("The memory is only enough for some of them.");
      frames_done();
      break;
    case C_OWN_PAL:
      if (nframes < 2) break;
      palettes_all();
      bar_text("Every frame has its palette now");
      break;
    case C_ONE_PAL:
      if (nframes < 2) break;
      for (i = 0; i < nframes; ++i) mem_put(frames[i].pal), frames[i].pal = 0;
      bar_text("This palette is for all frames now");
      break;
    case C_PAL_TO: {
      int from = frame + 1, to = nframes;
      if (nframes < 2 || !req_span("Copy This Palette to", &from, &to)) break;
      palettes_all();
      for (i = from - 1; i < to; ++i) palette_of_frame(i, C.rgb);
      break;
    }
    case C_DELAY: {
      int which = 0, rate = play_rate, from = 1, to = nframes;
      n = frames[frame].delay > 1 ? frames[frame].delay : 60 / MAX(play_rate, 1);
      if (!req_rate(&which, &rate, &n, &from, &to)) break;
      if (!which) { /* the same for all */
        play_rate = rate;
        for (i = 0; i < nframes; ++i) frames[i].delay = 0;
      } else if (which == 1) frames[frame].delay = n;
      else
        for (i = from - 1; i < to; ++i) frames[i].delay = n;
      break;
    }
    case C_ASET: req_anim(); break;
    case C_PANEL: panel_on = !panel_on, redraw_all(); break;
    case C_GOTO:
      n = frame + 1;
      if (ui_number("Go To", "Frame", &n, 1, nframes)) went = n, animate_goto(n - 1);
      break;
    case C_AGAIN: animate_goto(MIN(went, nframes) - 1); break;
    case C_PLAY: play(ROUND, 0); break;
    case C_ONCE: play(ONCE, 0); break;
    case C_PING: play(PINGPONG, 0); break;
    case C_BACK: play(ROUND, 1); break;
    case C_ONCE_B: play(ONCE, 1); break;
    case C_PREV: animate_goto(frame - 1); break;
    case C_NEXT: animate_goto(frame + 1); break;
    case C_FIRST: animate_goto(0); break;
    case C_LAST: animate_goto(nframes - 1); break;
    case C_PREVC:
    case C_NEXTC: if (ncels) cel = (cel + (c == C_NEXTC ? 1 : ncels - 1)) % ncels; break;

    case C_MIXER: req_palette(); show_palette(); redraw_all(); if (frames[frame].pal) copy_mem(frames[frame].pal, C.rgb, 1024); break;
    case C_RANGES: req_ranges(); break;
    case C_RANGE_REV: C.range[cur_range].rate = -C.range[cur_range].rate; break;
    case C_CYCLE:
      cycling = !cycling;
      cycle_start = sys_ticks();
      if (cycling && P.rgb) bar_text("True colour does not cycle");
      show_palette();
      if (KIND_IS_RGB(D.kind)) redraw_all();
      break;
    case C_ARRANGE: arrange(); break;
    case C_PRESTORE: {
      const struct Colours t = C;
      C = last_colours;
      last_colours = t;
      show_palette();
      redraw_all();
      break;
    }
    case C_PDEFAULT:
      last_colours = C;
      make_default_colours(ncol);
      C = default_colours;
      show_palette();
      redraw_all();
      break;
    case C_PLOAD:
      if (load_name("Load Palette", pal_name)) { /* of any picture */
        struct Image im;
        const char *e = load_image(pal_name, &im);
        report(e);
        if (e) break;
        last_colours = C;
        for (i = 0; i < MIN(ncol, im.has_colours); ++i) C.rgb[i] = im.c.rgb[i];
        if (im.has_ranges) copy_mem(C.range, im.c.range, sizeof(C.range));
        mem_put(im.p);
        show_palette();
        redraw_all();
      }
      break;
    case C_PSAVE:
      if (save_name("Save Palette", pal_name)) {
        static px tiny[16 * 16];
        for (i = 0; i < 256; ++i) tiny[i] = (px)(i % ncol);
        report(ilbm_save(pal_name, tiny, 16, 16, 0, AS_PAGE, 0));
      }
      break;
    case C_XCHG: {
      const px t = fg;
      const int k = fgi;
      fg = bg, fgi = bgi;
      bg = t, bgi = k;
      toolbox_draw();
      break;
    }
    case C_TRUE: to_true_colour(!P.rgb); break;
    case C_RECOMPUTE:
      if (!P.rgb) {
        ui_tell("This finds the best palette for a\npage in true colour.");
        break;
      }
      last_colours = C;
      sys_pointer(PTR_BUSY);
      best_palette(ncol, 0);
      show_palette();
      redraw_all();
      break;

    case C_STENCIL: if (!req_stencil()) break; /* fall through */
    case C_REMAKE:
      sys_pointer(PTR_BUSY);
      stencil_make(locked, tolerance);
      O.stencil_on = 1;
      bar_text("Stencil on");
      break;
    case C_LOCKFG:
      if (P.rgb) for (i = 0; i < P.w * P.h; ++i) P.stencil[i] |= P.base[i] == fg;
      else {
        locked[fg & 255] = 1;
        for (i = 0; i < P.w * P.h; ++i) P.stencil[i] |= P.base[i] == fg;
      }
      O.stencil_on = 1;
      break;
    case C_SREVERSE:
      for (i = 0; i < P.w * P.h; ++i) P.stencil[i] ^= 1;
      for (i = 0; i < 256; ++i) locked[i] ^= 1;
      break;
    case C_STENCIL_ON: O.stencil_on = !O.stencil_on, bar_text(O.stencil_on ? "Stencil on" : "Stencil off"); break;
    case C_SSHOW: stencil_show(); break;
    case C_SPAINT: /* paint what is protected: with the left button more, with the right one less */
      painting_stencil = !painting_stencil;
      bar_text(painting_stencil ? "Painting the stencil. ^s: end" : "Stencil done");
      if (painting_stencil) {
        O.stencil_on = 0;
      } else O.stencil_on = 1;
      break;
    case C_SFREE:
      for (i = 0; i < P.w * P.h; ++i) P.stencil[i] = 0;
      for (i = 0; i < 256; ++i) locked[i] = 0;
      O.stencil_on = 0;
      break;
    case C_SSAVE:
    case C_SLOAD:
      nm = sten_name;
      if (c == C_SSAVE ? !save_name("Save Stencil", nm) : !load_name("Load Stencil", nm)) break;
      if (c == C_SSAVE) { /* a picture in two colours */
        px *t = mem_get((u32)(P.w * P.h) * 4);
        const int k = ncol;
        if (!t) break;
        for (i = 0; i < P.w * P.h; ++i) t[i] = P.stencil[i];
        ncol = 2;
        report(ilbm_save(nm, t, P.w, P.h, 0, AS_PAGE, 0));
        ncol = k;
        mem_put(t);
      } else {
        struct Image im;
        const char *e = load_image(nm, &im);
        int x, y;
        report(e);
        if (e) break;
        for (y = 0; y < P.h; ++y)
          for (x = 0; x < P.w; ++x) P.stencil[y * P.w + x] = x < im.w && y < im.h && im.p[y * im.w + x] != 0;
        mem_put(im.p);
        O.stencil_on = 1;
      }
      break;
    case C_LIGHT: req_light(), light_changed(), redraw_all(); break;
    case C_LIGHT_ON:
      if (!L.on && !L.layer[0] && !L.layer[1] && !L.layer[2] && !L.layer[3]) L.layer[0] = 1, L.frame[0] = -1, L.dim[0] = 2;
      L.on = !L.on;
      light_changed();
      redraw_all();
      break;
    case C_FIX:
      if (!P.back) P.back = mem_get((u32)(P.w * P.h) * 4);
      if (P.back) copy_mem(P.back, P.base, (u32)(P.w * P.h) * 4), bar_text("The background is fixed");
      break;
    case C_UNFIX:
      mem_put(P.back);
      P.back = 0;
      bar_text("The background is free");
      break;
    case C_EFFECTS: req_effects(); break;
    case C_AA0:
    case C_AA1:
    case C_AA2: O.aa = c - C_AA0; break;
    case C_AANEXT: O.aa = (O.aa + 1) % 3, bar_text(O.aa == 0 ? "Anti-alias: none" : O.aa == 1 ? "Anti-alias: low" : "Anti-alias: high"); break;
    case C_PROCESS: O.process_on = !O.process_on, bar_text(!O.process_on ? "Process off" : O.process == PR_TINT ? "Process: tint" : O.process == PR_HUE ? "Process: hue" : "Process: value"); break;
    case C_TRANS: O.trans_on = !O.trans_on, bar_text(O.trans_on ? "Translucent" : "Solid"); break;
    case C_PERSP: persp_on = !persp_on, bar_text(persp_on ? "Perspective on" : "Perspective off"); break;
    case C_PRESET: persp_reset(1), V.cx = P.w / 2, V.cy = P.h / 2; break;
    case C_PSET: req_persp(); break;
    case C_PFILL:
      if (brush_kind != B_CUSTOM || !brush_now()) {
        bar_text("First cut a brush: b");
        break;
      }
      sys_pointer(PTR_BUSY);
      V.at.x = last_x < 0 ? P.w / 2 : last_x, V.at.y = last_y < 0 ? P.h / 2 : last_y;
      ink_setup(0);
      persp_draw(&V, brush_now(), 1, 0, 256);
      op_commit();
      break;
    case C_TEXTURE:
      if (!texture) paper();
      else O.texture_on = !O.texture_on;
      if (O.texture_on && !media_grain) media_grain = 130;
      bar_text(O.texture_on ? "Texture on" : "Texture off");
      break;
    case C_TLOAD: {
      static char name[PATH];
      struct Image im;
      const char *e;
      if (!load_name("Load Texture", name)) break;
      e = load_image(name, &im);
      report(e);
      if (e) break;
      texture_from(im.p, im.w, im.h, im.rgb, im.c.rgb);
      mem_put(im.p);
      break;
    }
    case C_TBRUSH: if (custom) texture_from(custom->p, custom->w, custom->h, P.rgb, C.rgb); break;
    case C_TINVERT:
      for (i = 0; texture && i < texture_w * texture_h; ++i) texture[i] = (u8)(255 - texture[i]);
      break;
    case C_MEDIUM:
      req_medium();
      if (O.texture_on && !texture) paper();
      break;

    case C_RECORD:
      recording = !recording;
      if (recording) ntape = 0;
      bar_text(recording ? "Recording" : "Recorded: A-1 plays it");
      break;
    case C_REPLAY: if (ntape && !recording) tape_at = 0; break;
    case C_MSAVE:
      if (ntape && save_name("Save Macro", macro_name)) {
        const int f = f_open(macro_name, 1);
        const u32 head[2] = {0x4E59584D, (u32)ntape};
        if (!f || f_write(f, head, 8) != 8 || f_write(f, tape, ntape * (int)sizeof(*tape)) != ntape * (int)sizeof(*tape)) ui_tell("The file cannot be written.");
        if (f) f_close(f);
      }
      break;
    case C_MLOAD:
      if (load_name("Load Macro", macro_name)) {
        int bytes;
        u8 *d = file_read(macro_name, &bytes);
        u32 head[2] = {0, 0};
        if (d && bytes >= 8) copy_mem(head, d, 8);
        if (head[0] != 0x4E59584D || head[1] > 1000000 || bytes < 8 + (int)head[1] * (int)sizeof(*tape)) ui_tell("This is not a macro.");
        else {
          mem_put(tape);
          tape = mem_get(head[1] * sizeof(*tape));
          ntape = tape_room = tape ? (int)head[1] : 0;
          if (tape) copy_mem(tape, d + 8, head[1] * sizeof(*tape));
        }
        mem_put(d);
      }
      break;

    case C_REXX: rexx_menu(script_name); break;
    case C_REXX_AGAIN:
      if (!*script_name) rexx_menu(script_name);
      else if ((nm = (char *)rexx_start(script_name)) != 0) ui_tell(nm);
      break;

    case C_COORDS: O.coords = !O.coords, info_text(""); break;
    case C_FASTFB: O.fastfb = !O.fastfb; break;
    case C_MULTI: O.multicycle = !O.multicycle; break;
    case C_SQUARE:
      O.square = !O.square;
      if (brush_kind != B_CUSTOM) brush_builtin(brush_kind, brush_size);
      break;
    case C_EXCL: O.exclbrush = !O.exclbrush; break;
    case C_AUTOT: O.autotransp = !O.autotransp; break;
    case C_AUTOG: O.autogrid = !O.autogrid; break;
    case C_ORIGIN: O.origin_ul = !O.origin_ul; break;
    case C_PREFS: prefs_save(); break;

    case C_UNDO: if (!undo()) bar_text("Nothing to undo"); apanel_draw(); break;
    case C_REDO: if (!redo()) bar_text("Nothing to redo"); apanel_draw(); break;
    case C_CLEAR:
      for (i = 0; i < P.h; ++i) {
        touch(i, 0, P.w);
        if (P.back) copy_mem(P.work + i * P.w, P.back + i * P.w, (u32)P.w * 4);
        else if (!O.stencil_on) fill32(P.work + i * P.w, P.w, bg);
        else for (n = 0; n < P.w; ++n) if (!P.stencil[i * P.w + n]) P.work[i * P.w + n] = bg;
      }
      op_commit();
      break;
    case C_MAGNIFY:
      magnified = !magnified;
      if (!magnified) view[0].px = unmagnified_x;
      else {
        unmagnified_x = view[0].px;
        layout();
        view[1].px = clamp_origin(mx - (view[1].r.x1 - view[1].r.x0) / zoom / 2, P.w, (view[1].r.x1 - view[1].r.x0) / zoom);
        view[1].py = clamp_origin(my - (view[1].r.y1 - view[1].r.y0) / zoom / 2, P.h, (view[1].r.y1 - view[1].r.y0) / zoom);
        view[0].px = clamp_origin(mx - (view[0].r.x1 - view[0].r.x0) / 2, P.w, view[0].r.x1 - view[0].r.x0);
      }
      redraw_all();
      break;
    case C_ZOOMIN:
    case C_ZOOMOUT: {
      const int w = view[1].r.x1 - view[1].r.x0, h = view[1].r.y1 - view[1].r.y0, was = zoom;
      if (!magnified) {
        if (c == C_ZOOMIN) command(C_MAGNIFY);
        break;
      }
      zoom = CLAMP(c == C_ZOOMIN ? zoom + (zoom >= 8 ? 4 : zoom >= 4 ? 2 : 1) : zoom - (zoom > 8 ? 4 : zoom > 4 ? 2 : 1), 2, 24);
      view[1].px += w / was / 2 - w / zoom / 2;
      view[1].py += h / was / 2 - h / zoom / 2;
      redraw_all();
      break;
    }
    case C_GRID: O.grid = !O.grid, toolbox_draw(); break;
    case C_GRID_HERE: O.gox = mx % O.gx, O.goy = my % O.gy, O.grid = 1, toolbox_draw(); break;
    case C_SYMMETRY: {
      static int kind = SYM_MIRROR;
      if (O.sym) kind = O.sym, O.sym = SYM_OFF;
      else O.sym = kind;
      toolbox_draw();
      break;
    }
    case C_BARS:
      n = !(toolbox_on || bar_on);
      toolbox_on = bar_on = n;
      redraw_all();
      break;
    case C_BAR: bar_on = !bar_on, redraw_all(); break;
    case C_BAR_BOTH:
    case C_BAR_ICONS:
    case C_BAR_TEXT:
      bar_choice = c == C_BAR_BOTH ? BAR_BOTH : c == C_BAR_ICONS ? BAR_ICONS : BAR_TEXT;
      toolbox_on = 1;
      redraw_all();
      break;
    case C_MEMORY: {
      char b[60], *p = str_num(str_add(b, "Chip "), (int)mem_free(0));
      p = str_num(str_add(p, "K Fast "), (int)(mem_free(1) >> 10));
      if (has64) p = str_num(str_add(p, "M High "), (int)(mem_free(2) >> 10));
      str_add(p, "M");
      bar_text(b);
      mem_shown = 1;
      break;
    }
    default: break;
  }
  sys_pointer(tool == T_FILL ? PTR_FILL : PTR_CROSS);
}

/* ---- keys ---- */

static void scroll(int dx, int dy) {
  struct View *v = &view[nviews - 1];
  const int step = MAX(16 / v->zoom, 1) * 2;
  const int x = v->px, y = v->py;
  hover_off();
  v->px = clamp_origin(v->px + dx * step, P.w, (v->r.x1 - v->r.x0) / v->zoom);
  v->py = clamp_origin(v->py + dy * step, P.h, (v->r.y1 - v->r.y0) / v->zoom);
  if (v->px != x || v->py != y) views_all();
}

static void turn(int axis, int by, int shift) {
  persp_turn(axis, shift ? by * V.step : by * 10);
  {
    char b[60], *p = str_num(str_add(b, "X "), V.at.ax / 10);
    p = str_num(str_add(p, " Y "), V.at.ay / 10);
    p = str_num(str_add(p, " Z "), V.at.az / 10);
    p = str_num(str_add(p, " at "), V.at.z);
    info_text(b);
  }
  hover();
}

static void text_key(int k) {
  hover_off();
  if (k == KEY_RET) {
    text_y += font_height();
    text_x = text_left;
    nadv = 0;
  } else if (k == KEY_BS) {
    if (nadv && undo()) text_x -= advances[--nadv];
  } else {
    int n;
    ink_setup(0);
    n = text_char(text_x, text_y, k);
    if (changed.y1 <= changed.y0) touch(CLAMP(text_y, 0, P.h - 1), 0, 1); /* so that there is a step to undo for it */
    op_commit();
    if (nadv == 256) {
      for (nadv = 0; nadv < 255; ++nadv) advances[nadv] = advances[nadv + 1];
    }
    advances[nadv++] = n;
    text_x += n;
  }
  text_cursor();
}

static void brush_step(int by) {
  if (brush_kind != B_CUSTOM) brush_builtin(brush_kind, brush_size + by);
  else {
    const struct Brush *b = brush_now();
    brush_each(brush_scale, MAX(b->w + by * 2, 1), MAX(b->h + by * 2 * b->h / MAX(b->w, 1), 1));
  }
  if (toolbox_on) brushes_draw();
}

static void colour_step(int which, int by) {
  if (which) set_bg((bgi + by + ncol) % ncol);
  else set_fg((fgi + by + ncol) % ncol);
  if (toolbox_on) {
    page_of_colours = pal_rows > 0 ? fgi / (pal_rows * pal_cols) : 0;
    indicator_draw();
    palette_draw();
  }
}

static void key(const struct Ev *e) {
  const int k = e->key, q = e->qual, shift = q & Q_SHIFT, ctrl = q & Q_CTRL, alt = q & Q_ALT, amiga = q & (Q_AMIGA | Q_LAMIGA), pad = q & Q_PAD;
  static const struct { int k, c; } plainkeys[] = {
      {'j', C_SWAP}, {'S', C_SHOW}, {'?', C_ABOUT}, {'B', C_BRESTORE}, {'Z', C_STRETCH}, {'h', C_HALVE}, {'H', C_DOUBLE}, {'X', C_DOUBLEX}, {'Y', C_DOUBLEY},
      {'x', C_BFLIPX}, {'y', C_BFLIPY}, {'o', C_OUTLINE}, {'O', C_TRIM}, {'z', C_ROT90}, {'M', C_MOVE}, {'N', C_CAMERA}, {'3', C_GOTO}, {'4', C_PLAY}, {'5', C_ONCE},
      {'6', C_PING}, {'$', C_BACK}, {'%', C_ONCE_B}, {'#', C_AGAIN}, {'1', C_PREV}, {'2', C_NEXT}, {'!', C_FIRST}, {'@', C_LAST}, {'"', C_LAST}, {'7', C_PREVC}, {'8', C_NEXTC}, {'p', C_MIXER}, {'P', C_ARRANGE},
      {KEY_TAB, C_CYCLE}, {'~', C_STENCIL}, {'`', C_STENCIL_ON}, {'l', C_LIGHT_ON}, {'|', C_COORDS}, {'u', C_UNDO}, {'U', C_REDO}, {'K', C_CLEAR}, {'m', C_MAGNIFY},
      {'>', C_ZOOMIN}, {'<', C_ZOOMOUT}, {'g', C_GRID}, {'G', C_GRID_HERE}, {'/', C_SYMMETRY}, {KEY_F1 + 8, C_BAR}, {KEY_F10, C_BARS},
      {'s', C_TOOL + T_DOT}, {'d', C_TOOL + T_FREE}, {'D', C_TOOL + T_FREE + NTOOLS}, {'v', C_TOOL + T_LINE}, {'q', C_TOOL + T_CURVE}, {'f', C_TOOL + T_FILL}, {'r', C_TOOL + T_RECT},
      {'R', C_TOOL + T_RECT + NTOOLS}, {'c', C_TOOL + T_CIRC}, {'C', C_TOOL + T_CIRC + NTOOLS}, {'e', C_TOOL + T_ELL}, {'E', C_TOOL + T_ELL + NTOOLS}, {'w', C_TOOL + T_POLY},
      {'W', C_TOOL + T_POLY + NTOOLS}, {'t', C_TOOL + T_TEXT}};
  static const struct { int k, c; } amigakeys[] = {{'l', C_LOAD}, {'s', C_SAVE}, {'d', C_DELETE}, {'q', C_QUIT}, {'b', C_BLOAD}, {'c', C_BCOPY}, {'v', C_BPASTE}, {'-', C_DELF}, {'t', C_TEXTURE},
                                                   {'i', C_TINVERT}, {'m', C_RECORD}, {'1', C_REPLAY}, {'o', C_ALOAD}, {'a', C_ASAVE}, {'r', C_FORMAT}, {'x', C_REXX}, {'e', C_REXX_AGAIN}};
  static const struct { int k, c; } altkeys[] = {{'n', C_BTO_SPARE}, {'b', C_BSWAP}, {'m', C_MORPH}, {'x', C_HANDLE}, {'z', C_PLACE}, {'f', C_FRAME_ONLY}, {'a', C_PANEL}, {'=', C_ADD}, {'t', C_TRANS},
                                                 {'p', C_PROCESS}, {'/', C_AANEXT}, {'r', C_RANGE_REV}, {'w', C_TOOL + T_POLY + NTOOLS}};
  static const struct { int k, c; } ctrlkeys[] = {{'j', C_COPY_SPARE}, {'r', C_RANGES}, {'s', C_SPAINT}, {'t', C_EFFECTS}, {'l', C_LIGHT}, {'f', C_COPYF}, {'a', C_MEMORY}, {'u', C_REDO}};
  int i;
  if (k >= KEY_F1 && k < KEY_F1 + 8) {
    command(C_MODE + k - KEY_F1);
    hover();
    return;
  }
  if (amiga) {
    for (i = 0; i < COUNT(amigakeys); ++i)
      if (amigakeys[i].k == (k | 32) || amigakeys[i].k == k) {
        command(amigakeys[i].c);
        return;
      }
    return;
  }
  if (text_on && !ctrl) {
    if (k == KEY_ESC) {
      hover_off();
      text_on = 0;
      return;
    }
    if (k == KEY_RET || k == KEY_BS || (k >= 32 && k < 256 && k != 127)) {
      text_key(k);
      return;
    }
  }
  if (alt && shift && (k | 32) >= 'a') { /* filled, with an outline */
    static const struct { int k, t; } both[] = {{'d', T_FREE}, {'r', T_RECT}, {'c', T_CIRC}, {'e', T_ELL}, {'w', T_POLY}};
    for (i = 0; i < COUNT(both); ++i)
      if (both[i].k == (k | 32)) {
        set_tool(both[i].t, 2);
        return;
      }
  }
  if (alt) {
    if (k == ']' || k == '[') {
      char b[20];
      cur_range = (cur_range + (k == ']' ? 1 : NRANGES - 1)) % NRANGES;
      ++colours_version;
      str_num(str_add(b, "Range "), cur_range + 1);
      bar_text(b);
      return;
    }
    for (i = 0; i < COUNT(altkeys); ++i)
      if (altkeys[i].k == (k | 32) || altkeys[i].k == k) {
        command(altkeys[i].c);
        return;
      }
  }
  if (ctrl) {
    const int c = k < 27 && k ? k + 96 : k | 32;
    if (k >= '1' && k <= '4') {
      L.layer[k - '1'] = !L.layer[k - '1'];
      light_changed();
      return;
    }
    for (i = 0; i < COUNT(ctrlkeys); ++i)
      if (ctrlkeys[i].k == c) {
        command(ctrlkeys[i].c);
        return;
      }
  }
  if (pad) {
    switch (k) {
      case KEY_RET: command(C_PERSP); hover(); return;
      case '7': turn(0, -1, shift); return;
      case '8': turn(0, 1, shift); return;
      case '4': turn(1, -1, shift); return;
      case '5': turn(1, 1, shift); return;
      case '1': turn(2, -1, shift); return;
      case '2': turn(2, 1, shift); return;
      case '9':
      case '6':
      case '3': {
        int *a = k == '9' ? &V.at.ax : k == '6' ? &V.at.ay : &V.at.az;
        *a = 0;
        persp_matrix(V.m, V.at.ax, V.at.ay, V.at.az);
        turn(0, 0, 0);
        return;
      }
      case '0': persp_reset(shift != 0); turn(0, 0, 0); return;
      case '.': V.cx = mx, V.cy = my; bar_text("Centre set"); return;
      case '-': command(C_PFILL); return;
      case '+': brush_step(1); hover(); return;
      default: break;
    }
  }
  if (persp_on && (k == ';' || k == '\'' || k == ':' || k == '"')) { /* along the direction it faces */
    const int d = (k == ';' ? -4 : k == '\'' ? 4 : k == ':' ? -40 : 40);
    V.at.z = CLAMP(V.at.z + d, -V.dist + 8, 30000);
    turn(0, 0, 0);
    return;
  }
  switch (k) {
    case KEY_WHEEL_UP:
    case KEY_WHEEL_DOWN: {
      const int d = k == KEY_WHEEL_UP ? -1 : 1;
      if (!toolbox_on || !inside(&tbox, e->x, e->y)) scroll(shift ? d : 0, shift ? 0 : d); /* with Shift to the sides */
      else if (e->y < pal_y) strip_wheel(&strip, k);
      else if (pal_rows * pal_cols < ncol) {
        page_of_colours = CLAMP(page_of_colours + d, 0, (ncol - 1) / (pal_rows * pal_cols));
        palette_draw();
      }
      return;
    }
    case KEY_UP: scroll(0, -1); return;
    case KEY_DOWN: scroll(0, 1); return;
    case KEY_LEFT: scroll(-1, 0); return;
    case KEY_RIGHT: scroll(1, 0); return;
    case '-': brush_step(-1); hover(); return;
    case '+':
    case '=': brush_step(1); hover(); return;
    case '[': colour_step(0, -1); hover(); return;
    case ']': colour_step(0, 1); hover(); return;
    case '{': colour_step(1, -1); return;
    case '}': colour_step(1, 1); return;
    case ',': tool_end(); picking = 1; sys_pointer(PTR_PICK); bar_text("Click a colour"); return;
    case '.': brush_builtin(B_ROUND, 1); set_tool(tool, filled); if (toolbox_on) brushes_draw(); return;
    case KEY_HELP: brush_builtin(B_ROUND, 1); set_tool(T_FREE, 0); O.mode = M_MATTE; if (toolbox_on) brushes_draw(); return;
    case 'b':
      if (tool == T_BRUSH) wand_kind = (wand_kind + 1) % 4;
      set_tool(T_BRUSH, 0);
      bar_text(wand_kind == 0 ? "Brush: rectangle" : wand_kind == 1 ? "Brush: polygon" : wand_kind == 2 ? "Brush: freehand" : "Brush: magic wand");
      return;
    case 'V': req_spacing(); return;
    case 'F': req_fill(); return;
    case 'i': tool_end(); if (tool == T_AIR) O.air_type = !O.air_type; set_tool(T_AIR, 0); bar_text(O.air_type ? "Airbrush: fine mist" : "Airbrush: spray"); return;
    case 'I': req_air(); return;
    case 'A': O.air_type = !O.air_type; bar_text(O.air_type ? "Airbrush: fine mist" : "Airbrush: spray"); return;
    case 'T': if (req_font()) set_tool(T_TEXT, 0); return;
    case 'n': {
      struct View *v = &view[nviews - 1];
      hover_off();
      v->px = clamp_origin(mx - (v->r.x1 - v->r.x0) / v->zoom / 2, P.w, (v->r.x1 - v->r.x0) / v->zoom);
      v->py = clamp_origin(my - (v->r.y1 - v->r.y0) / v->zoom / 2, P.h, (v->r.y1 - v->r.y0) / v->zoom);
      views_all();
      return;
    }
    case 'a': if (last_command) command(last_command); return;
    case KEY_DEL: {
      static int off;
      off = !off;
      sys_pointer(off ? PTR_NONE : PTR_CROSS);
      return;
    }
    case ' ':
      if (phase && (tool == T_POLY || (tool == T_BRUSH && wand_kind == 1)) && phase != 9) {
        polygon_end();
        return;
      } /* fall through */
    case KEY_ESC:
      if (phase == 9) mask_clear();
      tool_end();
      note[0] = 0;
      bar_draw();
      return;
    default: break;
  }
  for (i = 0; i < COUNT(plainkeys); ++i)
    if (plainkeys[i].k == k) {
      command(plainkeys[i].c);
      if (!quit && !phase) hover();
      return;
    }
}

/* ---- the toolbox with the mouse ---- */

static void toolbox_click(const struct Ev *e) {
  const int second = e->button == 1, alt = e->qual & Q_ALT;
  int t;
  const int w = tbox.x1 - tbox.x0 - 2 * sx;
  tool_end();
  if (e->y < tools_y) {
    const int i = CLAMP((e->x - tbox.x0 - sx) * 5 / w, 0, 4) + (e->y >= tbox.y0 + brush_h ? 5 : 0);
    if (second) {
      int n = builtin_sizes[i];
      if (ui_number("Brush Size", "Pixels", &n, 1, 100)) builtin_sizes[i] = n;
    }
    brush_builtin(builtins[i].kind, builtin_sizes[i]);
    if (tool == T_BRUSH) set_tool(T_FREE, 0);
    brushes_draw();
    return;
  }
  t = strip_click(&strip, e);
  if (t >= 0) {
    const struct Rect r = strip_rect(&strip, t);
    int low;
    low = (e->x - r.x0) * (r.y1 - r.y0) + (e->y - r.y0) * (r.x1 - r.x0) > (r.x1 - r.x0) * (r.y1 - r.y0); /* below the diagonal */
    if (second) {
      switch (t) {
        case T_FILL: req_fill(); break;
        case T_AIR: req_air(); break;
        case T_LINE:
        case T_CURVE: req_spacing(); break;
        case T_FREE:
        case T_RECT:
        case T_CIRC:
        case T_ELL:
        case T_POLY:
          if (low) req_fill();
          else if (t != T_FREE) req_spacing();
          break;
        case T_TEXT: if (req_font()) set_tool(T_TEXT, 0); break;
        case T_GRID: req_grid(); break;
        case T_SYM: req_symmetry(); break;
        case T_BRUSH: command(C_BRESTORE); break;
        case T_ZOOM: command(C_ZOOMOUT); break;
        case T_UNDO: command(C_REDO); break;
        default: break;
      }
      toolbox_draw();
      return;
    }
    switch (t) {
      case T_GRID: command(C_GRID); return;
      case T_SYM: command(C_SYMMETRY); return;
      case T_MAG: command(C_MAGNIFY); return;
      case T_ZOOM: command(C_ZOOMIN); return;
      case T_UNDO: command(C_UNDO); return;
      case T_CLR: command(C_CLEAR); return;
      case T_BRUSH:
        if (tool == T_BRUSH) wand_kind = (wand_kind + 1) % 4;
        set_tool(T_BRUSH, 0);
        return;
      case T_AIR:
        if (tool == T_AIR) O.air_type = !O.air_type;
        set_tool(T_AIR, 0);
        bar_text(O.air_type ? "Airbrush: fine mist" : "Airbrush: spray");
        return;
      default: set_tool(t, t == T_FREE || (t >= T_RECT && t <= T_POLY) ? (low ? (alt ? 2 : 1) : 0) : 0); return;
    }
  }
  if (e->y >= ind_y && e->y < ind_y + ind_h) {
    if (second) command(C_MIXER);
    else {
      picking = 1;
      sys_pointer(PTR_PICK);
      bar_text("Click a colour");
    }
    return;
  }
  if (e->y >= pal_y) {
    const int row = (e->y - pal_y) / pal_cell, i = pal_first() + row * pal_cols + CLAMP((e->x - tbox.x0 - sx) * pal_cols / w, 0, pal_cols - 1);
    if (row < pal_rows && i < ncol) {
      if (second) set_bg(i);
      else set_fg(i);
      indicator_draw();
    } else if (row >= pal_rows && pal_rows * pal_cols < ncol) {
      const int pages = (ncol + pal_rows * pal_cols - 1) / (pal_rows * pal_cols);
      page_of_colours = (page_of_colours + (e->x < (tbox.x0 + tbox.x1) / 2 ? pages - 1 : 1)) % pages;
    }
    palette_draw();
  }
}

/* ---- events ---- */

static void stencil_painted(int keep) {
  if (undo_steps() > keep) {
    int i;
    px *t = mem_get((u32)(P.w * P.h) * 4);
    if (t) {
      copy_mem(t, P.base, (u32)(P.w * P.h) * 4);
      undo();
      for (i = 0; i < P.w * P.h; ++i)
        if (t[i] != P.base[i]) P.stencil[i] = !right;
      mem_put(t);
    } else undo();
  }
}
static void mouse(struct Ev *e) {
  const int was = on_page;
  on_page = to_page_xy(e, &mx, &my);
  snap(&mx, &my);
  if (e->type == EV_DOWN) buttons |= 1 << e->button;
  if (e->type == EV_UP) buttons &= ~(1 << e->button);
  if (!phase) {
    if (e->type == EV_DOWN) {
      if (bar_on && inside(&bar, e->x, e->y)) {
        int c;
        hover_off();
        refresh();
        info[0] = note[0] = 0;
        bar_draw();
        sys_pointer(PTR_ARROW);
        c = ui_menu(menus, menu_at, 8, e);
        buttons = 0;
        sys_pointer(PTR_CROSS);
        if (c) command(c);
        return;
      }
      if (toolbox_on && inside(&tbox, e->x, e->y)) {
        hover_off();
        toolbox_click(e);
        return;
      }
      if (panel_on && inside(&apanel, e->x, e->y)) {
        int i;
        for (i = 0; i < AP; ++i)
          if (e->x >= ap_x[i] && e->x < ap_x[i + 1]) command(e->button ? ap_others[i] : ap_commands[i]);
        if (!e->button && nframes > 1 && inside(&ap_slide, e->x, e->y)) slide(e);
        return;
      }
    }
    if (on_page != was) sys_pointer(on_page ? (picking ? PTR_PICK : tool == T_FILL ? PTR_FILL : PTR_CROSS) : PTR_ARROW);
  }
  if (e->type == EV_MOVE) {
    if (O.coords && on_page && !phase) {
      char b[40];
      str_num(str_add(str_num(b, mx), ","), O.origin_ul ? my : P.h - 1 - my);
      info_text(b);
    }
    tool_move(e);
    return;
  }
  if (e->type == EV_DOWN) {
    if (!on_page && !phase) return;
    tool_down(e);
  } else {
    if (painting_stencil) { /* what would have been painted changes the stencil instead */
      const int keep = undo_steps();
      tool_up(e);
      stencil_painted(keep);
      stencil_show();
      return;
    }
    tool_up(e);
  }
  if (!phase && !text_on) hover();
}

static int plain_mode(void) { /* an ordinary screen that every Amiga can show */
  int i;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].kind == K_PLANAR && modes[i].w == 640 && modes[i].h < 300) return i;
  return 0;
}

#include "cmds.h"

static const char *const ports_of[] = {"NYXPAINT", "DPAINT"}; /* scripts for DeluxePaint find us as well */

void app_run(const char *file) {
  struct Prefs pr;
  struct Ev e;
  int i, start = 0, have;
  progress = progress_show;
  nmodes = sys_modes(modes, MAXMODES);
  if (!nmodes) {
    app_trouble = "There is no display mode to use.";
    return;
  }
  have = prefs_load(&pr);
  if (have) {
    O = pr.o;
    O.stencil_on = O.texture_on = 0;
    if (O.mode == M_RUB) O.mode = M_MATTE;
    play_rate = CLAMP(pr.rate, 1, 60);
    for (i = 0; i < nmodes; ++i)
      if (modes[i].id == pr.id && modes[i].kind == pr.kind && (modes[i].w == pr.w || modes[i].ow == pr.w)) break;
    if (i < nmodes) start = i;
    else have = 0;
  } else {
    O.aa = 0, O.every = 10, O.total = 10, O.sprays = 2, O.fill = F_SOLID, O.air_radius = 20, O.air_flow = 40, O.air_type = 1;
    O.grad = G_VERT, O.trans = 50, O.gx = O.gy = 16, O.sym_order = 6, O.sym_w = O.sym_h = 64, O.square = 1, O.coords = 1, O.origin_ul = 1;
    start = plain_mode();
  }
  for (i = 0; i < 10; ++i) builtin_sizes[i] = builtins[i].size;
  {
    const struct Mode *m = &modes[start];
    int w = have ? pr.w : m->w, h = have ? pr.h : m->h;
    int depth = have ? CLAMP(pr.depth, 1, m->depth) : m->kind == K_PLANAR ? MIN(m->depth, 4) : m->depth;
    while (!display_open(m, w, h, depth)) {
      if (m->kind != K_PLANAR) { /* the format from last time does not fit any more */
        if (!have) return;
        have = 0;
        m = &modes[plain_mode()];
        if (m->kind != K_PLANAR) return;
        w = m->w, h = m->h, depth = 5;
      } else if (depth < 3) return;
      quit = 0;
      app_trouble = 0;
      --depth;
    }
    ncol = colours_of(D.kind, D.depth);
  }
  make_default_colours(ncol);
  C = last_colours = default_colours;
  colours_changed();
  if (!page_new(D.w, D.h, page_kind_rgb(D.kind, have ? pr.rgb : 0))) {
    enc_close();
    sys_close();
    app_trouble = "There is not enough Fast memory.";
    return;
  }
  frames_reset();
  persp_reset(1);
  set_fg(1);
  set_bg(0);
  fill32(P.work, P.w * P.h, bg);
  fill32(P.base, P.w * P.h, bg);
  brush_builtin(B_ROUND, 1);
  if (!have) O.sym_x = P.w / 2, O.sym_y = P.h / 2;
  V.cx = P.w / 2, V.cy = P.h / 2;
  after_open();
  sys_pointer(PTR_CROSS);
  if (file && *file) {
    const int anim = anim_kind(file) != 0;
    if (str_len(file) < PATH) str_add(anim ? anim_name : pic_name, file);
    if (anim) load_anim(file, 0);
    else load_picture(file);
    sys_pointer(PTR_CROSS);
  } else if (!have) command(C_FORMAT);
  rexx_open(ports_of, COUNT(ports_of));
  while (!quit) {
    int got = next_event(&e, !cycling && tape_at < 0 ? 2 : 0);
    if (got) {
      switch (e.type) {
        case EV_MOVE:
        case EV_DOWN:
        case EV_UP: mouse(&e); break;
        case EV_KEY: key(&e); break;
        case EV_TICK:
          if (phase == 1 && tool == T_AIR && !alt_group) {
            ink_setup(right);
            spray(last_x, last_y);
          }
          break;
        case EV_ACTIVE: redraw_all(); break;
        default: break;
      }
    }
    if (!quit && (!got || e.type == EV_TICK || e.type == EV_PORT)) rexx_poll();
    if (quit) break;
    if (cycling) {
      show_cycle();
      if (!got) sys_frame();
    }
    refresh();
  }
  rexx_close();
  reel_free(&reel);
  sound_drop(&SND);
  tool_end();
  frames_reset();
  cels_free();
  mem_put(spare_px);
  spare_px = 0;
  page_free();
  enc_close();
  sys_close();
}
