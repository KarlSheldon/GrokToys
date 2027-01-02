/* Tests of everything that does not need an Amiga: run.sh builds and runs them. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "host.h"
#include "reel.h"

static int fails, checks;
#define CHECK(c, ...) \
  do { ++checks; if (!(c)) { ++fails; printf("FAILED %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void setup(int w, int h, int rgb, int n) {
  struct Options none;
  memset(&none, 0, sizeof(none));
  O = none;
  ncol = n;
  make_default_colours(n);
  C = default_colours;
  page_new(w, h, rgb);
  frames_reset();
  colours_changed();
  set_fg(1);
  set_bg(0);
  brush_builtin(B_SQUARE, 1);
  O.every = 8, O.total = 5, O.sprays = 2, O.air_radius = 20, O.air_flow = 50, O.sym_order = 6, O.gx = O.gy = 16;
  cur_range = 0;
  op_commit();
  undo_clear();
}
static int count(px c) {
  int i, n = 0;
  for (i = 0; i < P.w * P.h; ++i) n += P.work[i] == c;
  return n;
}
static int painted(void) { return P.w * P.h - count(bg); }
static u32 sum(void) {
  u32 h = 2166136261u;
  int i;
  for (i = 0; i < P.w * P.h; ++i) h = (h ^ P.base[i]) * 16777619u;
  return h;
}
static int differ(u32 a, u32 b) {
  return ABS((int)(a >> 16 & 255) - (int)(b >> 16 & 255)) + ABS((int)(a >> 8 & 255) - (int)(b >> 8 & 255)) + ABS((int)(a & 255) - (int)(b & 255));
}
static void noise(void) { /* a picture with flat areas, edges, and all colours */
  int x, y;
  for (y = 0; y < P.h; ++y)
    for (x = 0; x < P.w; ++x) {
      const u32 c = (u32)(x * 255 / P.w) << 16 | (u32)(y * 255 / P.h) << 8 | (u32)((x ^ y) & 255);
      P.work[y * P.w + x] = (x / 32 + y / 32) % 3 == 0 ? (P.rgb ? 0x204060u : 3u % (u32)ncol) : P.rgb ? c : rnd() % (u32)ncol;
    }
  touch_all();
  op_commit();
}

static void maths(void) {
  int i;
  for (i = 0; i < 70000; i += 7) CHECK(isqrt((u32)i) * isqrt((u32)i) <= i && (isqrt((u32)i) + 1) * (isqrt((u32)i) + 1) > i, "isqrt %d", i);
  for (i = 0; i < 3600; ++i) {
    const int a = angle_of(cos1(i), sin1(i)), d = ABS(a - i);
    CHECK(MIN(d, 3600 - d) <= 2, "angle %d is %d", i, a);
  }
  for (i = 0; i < 4096; ++i) {
    const u32 c = (u32)(i * 4093) & RGB_MASK;
    int h, s, v;
    to_hsv(c, &h, &s, &v);
    CHECK(differ(from_hsv(h, s, v), c) <= 9, "hsv %06X %06X", c, from_hsv(h, s, v));
  }
}

static void planar(void) {
  static u8 from[640], back[640], a[8][80], b[8][80];
  u8 *pa[8], *pb[8];
  int d, i, t;
  for (i = 0; i < 8; ++i) pa[i] = a[i], pb[i] = b[i];
  for (t = 0; t < 20; ++t)
    for (d = 1; d <= 8; ++d) {
      for (i = 0; i < 640; ++i) from[i] = (u8)(rnd() & ((1u << d) - 1));
      memset(a, 0, sizeof(a));
      memset(b, 0, sizeof(b));
      has64 = 0;
      c2p(from, pa, d, 20);
      c2p64(from, pb, d, 20);
      CHECK(!memcmp(a, b, sizeof(a)), "c2p with %d planes", d);
      p2c64((const u8 *const *)pb, back, 20);
      CHECK(!memcmp(from, back, 640), "p2c with %d planes", d);
    }
}

/* Every display kind shows what is on the page, in full and after small changes. */
static void displays(void) {
  static const struct { int kind, depth, colours, allowed; } k[] = {
      {K_PLANAR, 1, 2, 0}, {K_PLANAR, 3, 8, 0}, {K_PLANAR, 5, 32, 0}, {K_PLANAR, 8, 256, 0}, {K_EHB, 6, 64, 0},
      {K_CHUNKY, 8, 256, 0}, {K_PACK, 8, 256, 999}, {K_RGB24, 24, 256, 0}, {K_RGB16, 16, 256, 24}, {K_HAM10, 10, 256, 60},
      {K_HAM8, 8, 64, 60}, {K_HAM6, 6, 16, 110}};
  static u32 had[100][352];
  int i, rgb, x, y, t;
  for (i = 0; i < COUNT(k); ++i)
    for (rgb = 0; rgb < 4; ++rgb) { /* 2, 3: only what has changed is sent */
      const int keep = rgb >> 1, page = rgb & 1;
      struct Mode m = {"", 0, (u8)k[i].kind, (u8)k[i].depth, 352, 100, 352, 100, 1, 1};
      long far = 0, worst = 0, edge = 0;
      if (KIND_IS_RGB(k[i].kind) && k[i].kind != K_RGB24 && k[i].kind != K_RGB16 && !page) continue;
      sys_open(&m, 352, 100, k[i].depth);
      setup(352, 100, page, k[i].colours);
      noise();
      enc_open();
      if (keep) enc_keep();
      enc_palette(C.rgb, 256);
      sys_palette(C.rgb);
      for (y = 0; y < 100; ++y) copy_mem(scr + y * scr_w, P.base + y * P.w, 352 * 4);
      for (y = 0; y < 100; ++y) enc_span(y, 0, 352);
      for (t = 0; t < 60; ++t) { /* some changes, each shown by itself */
        const int cx = (int)(rnd() % 340), cy = (int)(rnd() % 95), w = (int)(rnd() % 12) + 1;
        for (y = cy; y < cy + 5; ++y) {
          for (x = cx; x < MIN(cx + w, 352); ++x) scr[y * scr_w + x] = P.base[y * P.w + x] = t & 1 ? to_page(0xF0E010) : UI_PX | 1, P.base[y * P.w + x] = scr[y * scr_w + x];
          enc_span(y, keep ? 0 : cx, keep ? 352 : MIN(cx + w, 352));
        }
        if (keep && t == 30) { /* other colours, and the same again */
          const u32 was = C.rgb[2];
          C.rgb[2] = 0x40A060, colours_changed(), enc_palette(C.rgb, 256), sys_palette(C.rgb);
          for (y = 0; y < 100; ++y) enc_span(y, 0, 352);
          C.rgb[2] = was, colours_changed(), enc_palette(C.rgb, 256), sys_palette(C.rgb);
          for (y = 0; y < 100; ++y) enc_span(y, 0, 352);
        }
      }
      if (keep) { /* as if all had been sent */
        int wrong = 0;
        for (y = 0; y < 100; ++y)
          for (x = 0; x < 352; ++x) had[y][x] = host_pixel(x, y);
        enc_forget();
        for (y = 0; y < 100; ++y) enc_span(y, 0, 352);
        for (y = 0; y < 100; ++y)
          for (x = 0; x < 352; ++x) wrong += had[y][x] != host_pixel(x, y);
        CHECK(!wrong, "kind %d page %d: %d pixels were not sent", k[i].kind, page, wrong);
      }
      for (y = 0; y < 100; ++y)
        for (x = 0; x < 352; ++x) {
          const px s = scr[y * scr_w + x];
          const u32 want = s & UI_PX ? C.rgb[s & 255] : rgb_of(s), have = host_pixel(x, y);
          const int d = differ(want, have);
          if (s & UI_PX) {
            edge += k[i].kind != K_RGB16 && k[i].kind != K_PACK && d;
            continue;
          }
          far += d;
          worst = MAX(worst, d);
        }
      far /= 35200;
      CHECK(!edge, "kind %d: %ld wrong pixels of the interface", k[i].kind, edge);
      if (!page || k[i].kind == K_RGB24) CHECK(k[i].allowed || !worst, "kind %d rgb %d: off by %ld", k[i].kind, rgb, worst);
      if (page && k[i].colours >= 16) CHECK(far <= (k[i].kind == K_PLANAR || k[i].kind == K_EHB || k[i].kind == K_CHUNKY ? 110 : k[i].allowed), "kind %d: %ld on average", k[i].kind, far);
      printf("  kind %d, %3d colours, %s page: average difference %ld, largest %ld\n", k[i].kind, k[i].colours, page ? "RGB" : "256", far, worst);
      enc_close();
    }
  sys_close();
}

static void steps(void) {
  u32 before[12];
  int i, n, rgb, x;
  for (rgb = 0; rgb < 2; ++rgb) {
    setup(200, 150, rgb, 256);
    n = 0;
    before[n++] = sum();
    for (i = 1; i < 12; ++i) {
      struct Shape s = {S_LINE, (int)(rnd() % 260) - 30, (int)(rnd() % 200) - 30, (int)(rnd() % 260) - 30, (int)(rnd() % 200) - 30, 0, 0, 0, 0, 0, 0, 0};
      brush_builtin(i % 3, i * 2);
      set_fg(i + 3);
      shape_draw(&s, 0, 0);
      op_restore(); /* as when a shape is being dragged */
      s.x1 += 20;
      shape_draw(&s, i % 2 ? 0 : 2, 0);
      if (i % 2 == 0) s.type = S_RECT;
      x = undo_steps();
      op_commit();
      CHECK(!memcmp(P.work, P.base, (size_t)(P.w * P.h) * 4), "work and base differ");
      if (undo_steps() > x) before[n++] = sum(); /* some lines are off the page */
    }
    for (i = n - 2; i >= 0; --i) {
      CHECK(undo(), "undo");
      CHECK(sum() == before[i], "undo to %d", i);
    }
    CHECK(!undo(), "undo past the beginning");
    for (i = 1; i < n; ++i) {
      CHECK(redo(), "redo");
      CHECK(sum() == before[i], "redo to %d", i);
    }
    CHECK(!redo(), "redo past the end");
  }
}

static void shapes(void) {
  struct Shape s = {S_RECT, 20, 20, 59, 39, 0, 0, 0, 0, 0, 0, 0};
  static s16 tri[3][2] = {{10, 10}, {110, 10}, {10, 110}};
  int a, x, y;
  setup(200, 150, 0, 32);
  shape_draw(&s, 1, 0);
  CHECK(painted() == 800, "filled rectangle %d", painted());
  op_restore();
  CHECK(!painted(), "restore leaves %d", painted());
  shape_draw(&s, 0, 0);
  CHECK(painted() == 2 * 40 + 2 * 18, "rectangle %d", painted());
  op_restore();
  for (a = 0; a < 3; ++a) { /* circles and turned ellipses */
    O.aa = 0;
    s.type = S_ELLIPSE;
    s.x0 = 100, s.y0 = 75, s.rx = 50, s.ry = a ? 20 : 50, s.rot = a * 300;
    shape_draw(&s, 1, 0);
    x = painted();
    CHECK(ABS(x - 355 * s.rx * s.ry / 113) < 220, "ellipse area %d, not %d", x, 355 * s.rx * s.ry / 113);
    for (y = 1; y < P.h - 1; ++y) /* the same seen from the other side */
      for (x = 1; x < P.w - 1; ++x) {
        const int mx = 200 - x, my = 150 - y;
        if (mx < P.w && my < P.h && P.work[y * P.w + x] != P.work[my * P.w + mx]) goto uneven;
      }
  uneven:
    CHECK(y == P.h - 1, "ellipse %d is uneven at %d,%d", a, x, y);
    op_restore();
    shape_draw(&s, 2, 0);
    op_restore();
  }
  s.type = S_POLY;
  s.pts = tri;
  s.n = 3;
  s.x2 = 1;
  shape_draw(&s, 1, 0);
  CHECK(ABS(painted() - 5151) < 110, "triangle %d", painted());
  op_restore();
  /* flood fill stays inside the lines */
  s.type = S_RECT;
  s.x0 = 20, s.y0 = 20, s.x1 = 59, s.y1 = 39;
  shape_draw(&s, 0, 0);
  op_commit();
  set_fg(5);
  mask_flood(30, 30, 0);
  mask_fill(0);
  CHECK(count(5) == 38 * 18, "flood inside %d", count(5));
  op_restore();
  mask_flood(0, 0, 0);
  mask_fill(0);
  CHECK(count(5) == 200 * 150 - 800, "flood outside %d", count(5));
  op_commit();
  /* spacing */
  for (a = 0; a < 3; ++a) {
    setup(200, 150, 0, 32);
    O.spacing = a == 0 ? SP_TOTAL : a == 1 ? SP_EVERY : SP_CONT;
    O.total = 5;
    O.every = 10;
    s.type = S_LINE;
    s.x0 = 10, s.y0 = 50, s.x1 = 110, s.y1 = 50;
    shape_draw(&s, 0, 0);
    CHECK(painted() == (a == 0 ? 5 : a == 1 ? 11 : 101), "spacing %d paints %d", a, painted());
    CHECK(P.work[50 * 200 + 10] == fg && P.work[50 * 200 + 110] == fg, "the ends of a line with spacing %d", a);
  }
  /* symmetry */
  setup(201, 201, 0, 32);
  O.sym = SYM_CYCLIC, O.sym_x = O.sym_y = 100, O.sym_order = 4;
  sym_each(130, 100, dab);
  CHECK(painted() == 4 && P.work[100 * 201 + 130] && P.work[130 * 201 + 100] && P.work[100 * 201 + 70] && P.work[70 * 201 + 100], "cyclic");
  op_restore();
  O.sym = SYM_MIRROR;
  sym_each(130, 110, dab);
  CHECK(painted() == 8, "mirror %d", painted());
  op_restore();
  O.sym = SYM_TILE, O.sym_w = O.sym_h = 50;
  sym_each(130, 110, dab);
  CHECK(painted() == 16 || painted() == 20 || painted() == 25, "tiles %d", painted());
  CHECK(P.work[10 * 201 + 30] && P.work[160 * 201 + 180], "tiles in place");
}

static void fills(void) {
  struct Shape s = {S_RECT, 20, 20, 179, 129, 0, 0, 0, 0, 0, 0, 0};
  int rgb, g, d, f, i;
  for (rgb = 0; rgb < 2; ++rgb) {
    setup(200, 150, rgb, 256);
    brush_use(brush_new(16, 16));
    for (i = 0; i < 256; ++i) custom->p[i] = to_page(0xFF0000u >> (i & 15));
    pattern = brush_copy(custom);
    for (f = 0; f < 8; ++f)
      for (g = 0; g < (f == F_RANGE ? 8 : 1); ++g)
        for (d = 0; d < (f == F_RANGE ? 3 : 1); ++d) {
          O.fill = f;
          O.grad = g;
          C.range[0].dither = d;
          C.range[0].amount = 20;
          grad_x = 90, grad_y = 80;
          V.at.x = 100, V.at.y = 75;
          V.cx = 100, V.cy = 75;
          s.type = g & 1 ? S_ELLIPSE : S_RECT;
          s.rx = 70, s.ry = 50;
          if (g & 1) s.x0 = 100, s.y0 = 75;
          else s.x0 = 20, s.y0 = 20;
          shape_draw(&s, 1, 0);
          if (f != F_RUB && f != F_HBRITE) CHECK(painted() > 9000, "fill %d gradient %d paints %d", f, g, painted());
          for (i = 0; i < 200 * 150; ++i)
            if (mask[i]) break;
          CHECK(i == 200 * 150, "fill %d leaves the mask", f);
          if (f == F_RANGE && g == G_HORIZ) CHECK(differ(rgb_of(P.work[75 * 200 + 24]), C.rgb[32]) < 90 && differ(rgb_of(P.work[75 * 200 + 175]), C.rgb[63]) < 90,
                                                  "the ends of the gradient: %06X %06X", rgb_of(P.work[75 * 200 + 24]), rgb_of(P.work[75 * 200 + 175]));
          CHECK(P.work[5] == bg && P.work[149 * 200 + 199] == bg, "fill %d goes outside", f);
          op_restore();
        }
    brush_free(pattern);
    pattern = 0;
  }
}

static void modes(void) {
  int rgb, m, aa, i, sten;
  for (rgb = 0; rgb < 2; ++rgb)
    for (m = 0; m < NMODES; ++m)
      for (aa = 0; aa < 3; ++aa)
        for (sten = 0; sten < 2; ++sten) {
          setup(200, 150, rgb, 256);
          noise();
          spare_px = mem_get(200 * 150 * 4);
          O.mode = m;
          O.aa = aa;
          O.stencil_on = sten;
          for (i = 0; i < 200 * 75; ++i) P.stencil[i] = 1;
          brush_builtin(B_ROUND, 9);
          ink_setup(0);
          dab_begin();
          stroke(20, 20, 150, 120, 1);
          stroke(150, 120, 180, 10, 0);
          spray(100, 100);
          if (sten) CHECK(!memcmp(P.work, P.base, 200 * 75 * 4), "mode %d paints through the stencil", m);
          if (m != M_SHADE) CHECK(memcmp(P.work, P.base, 200 * 150 * 4), "mode %d does nothing", m);
          op_commit();
          mem_put(spare_px);
          spare_px = 0;
        }
  setup(64, 64, 1, 256);
  O.trans_on = 1, O.trans = 50;
  put_row(0, 64, 5, 0xFFFFFF);
  ink_setup(0);
  put_row(0, 64, 5, 0xFFFFFF);
  put_row(0, 64, 5, 0xFFFFFF); /* twice in one stroke does not add up */
  CHECK(differ(P.work[5 * 64 + 9], 0x808080) < 6, "translucent %06X", P.work[5 * 64 + 9]);
  op_commit();
}

static struct Brush *scaled(const struct Brush *b, int w, int h) { return brush_scale(b, w, h); }
static void brushes(void) {
  const struct Rect r = {10, 10, 50, 40};
  struct Brush *b, *c;
  int rgb, i, x, y, aa;
  for (rgb = 0; rgb < 2; ++rgb)
    for (aa = 0; aa < 3; ++aa) {
      setup(200, 150, rgb, 256);
      O.aa = aa;
      noise();
      b = brush_pick(0, r, 0, 0);
      CHECK(b && b->w == 40 && b->h == 30, "pick");
      c = brush_copy(b);
      for (i = 0; i < 4; ++i) {
        struct Brush *t = brush_rot90(c);
        brush_free(c);
        c = t;
      }
      CHECK(!memcmp(b->p, c->p, 40 * 30 * 4) && c->hx == b->hx && c->hy == b->hy, "four quarter turns");
      brush_flip(c, 0);
      brush_flip(c, 1);
      brush_flip(c, 0);
      brush_flip(c, 1);
      CHECK(!memcmp(b->p, c->p, 40 * 30 * 4), "flips");
      brush_free(c);
      c = brush_scale(b, 80, 60);
      for (y = 0; y < 60; ++y)
        for (x = 0; x < 80; ++x) CHECK(c->p[y * 80 + x] == b->p[y / 2 * 40 + x / 2], "double");
      brush_free(c);
      c = brush_rotate(b, 0);
      CHECK(c->w == 42 && c->p[15 * 42 + 20] == b->p[14 * 40 + 19], "turned by nothing");
      brush_free(c);
      brush_free(brush_rotate(b, 333));
      brush_free(brush_shear(b, -13));
      brush_free(brush_bend(b, 9, 15, 0));
      brush_free(brush_bend(b, -9, 15, 1));
      c = brush_outline(b, fg);
      CHECK(c->w == 42 && c->p[5] == fg, "outline");
      {
        struct Brush *t = brush_trim(c);
        CHECK(t->w == 40, "trim");
        brush_free(t);
      }
      brush_free(c);
      brush_use(b);
      /* straight on, perspective gives the exact pixels */
      op_restore();
      V.cx = 100, V.cy = 75, V.at.x = 90, V.at.y = 70, V.at.z = 0;
      persp_reset(1);
      ink_setup(0);
      dab(90, 70);
      {
        px *want = mem_get(200 * 150 * 4);
        int bad = 0;
        copy_mem(want, P.work, 200 * 150 * 4);
        op_restore();
        persp_draw(&V, custom, 0, 0, 256);
        for (i = 0; i < 200 * 150; ++i) bad += want[i] != P.work[i];
        CHECK(!bad, "perspective: %d pixels differ", bad);
        mem_put(want);
      }
      op_restore();
      persp_turn(0, 450);
      persp_turn(1, 300);
      persp_draw(&V, custom, 0, 0, 256);
      op_restore();
      persp_draw(&V, custom, 1, 0, 200);
      op_restore();
      spare_brush = brush_scale(custom, 20, 50);
      CHECK(morph(7) && ncels == 7 && anim_brush, "morph");
      CHECK(!memcmp(cels[0]->p, custom->p, 4), "morph begins with the brush");
      brush_each(scaled, 13, 17);
      CHECK(cels[6]->w == 13, "all cels");
      ink_setup(0);
      for (i = 0; i < 9; ++i) dab(100, 70);
      CHECK(cel == 2, "cel %d", cel);
      op_commit();
      cels_free();
      brush_free(spare_brush);
      spare_brush = 0;
    }
  /* from a page with a palette to one without, and back */
  setup(100, 100, 0, 256);
  noise();
  brush_use(brush_pick(0, r, 1, 0));
  P.rgb = 1;
  brushes_convert();
  CHECK(custom->rgb, "converted");
  P.rgb = 0;
  brushes_convert();
  CHECK(!custom->rgb, "converted back");
}

static const char *dir;
static void files(void) {
  char name[300];
  struct Image im;
  const char *e;
  int rgb, n, x, i;
  u8 *d;
  for (rgb = 0; rgb < 2; ++rgb)
    for (n = 2; n <= 256; n *= 2) {
      setup(203, 97, rgb, n);
      has64 = n & 0x54 ? 1 : 0; /* both ways to turn planes into pixels */
      noise();
      C.range[2].rate = -7;
      C.range[1].fade[3] = 99;
      sprintf(name, "%s/t.iff", dir);
      e = ilbm_save(name, P.base, P.w, P.h, rgb, AS_PAGE, 0);
      CHECK(!e, "save: %s", e);
      e = ilbm_load(name, &im);
      CHECK(!e, "load: %s", e);
      if (e) continue;
      CHECK(im.w == 203 && im.h == 97 && im.rgb == rgb && !memcmp(im.p, P.base, 203 * 97 * 4), "picture with %d colours, rgb %d", n, rgb);
      CHECK(im.has_ranges && !memcmp(im.c.range, C.range, sizeof(C.range)), "ranges");
      CHECK(!memcmp(im.c.rgb, C.rgb, (size_t)n * 4), "colours");
      mem_put(im.p);
    }
  for (i = 0; i < 2; ++i) { /* HAM */
    long far = 0;
    setup(203, 97, 1, i ? 64 : 16);
    noise();
    e = ilbm_save(name, P.base, P.w, P.h, 1, i ? AS_HAM8 : AS_HAM6, 0);
    CHECK(!e, "%s", e);
    e = ilbm_load(name, &im);
    CHECK(!e && im.rgb && im.kind == (i ? K_HAM8 : K_HAM6), "HAM");
    if (e) continue;
    for (x = 0; x < 203 * 97; ++x) far += differ(im.p[x], P.base[x]);
    far /= 203 * 97;
    CHECK(far < (i ? 60 : 100), "HAM%d: %ld on average", i ? 8 : 6, far);
    mem_put(im.p);
  }
  for (rgb = 0; rgb < 2; ++rgb) { /* brushes: clear pixels stay clear */
    struct Brush *b;
    setup(203, 97, rgb, 256);
    b = brush_new(33, 21);
    for (x = 0; x < 33 * 21; ++x)
      if (x % 3) b->p[x] = rgb ? rnd() & RGB_MASK : rnd() & 255;
    e = ilbm_save(name, b->p, 33, 21, rgb, AS_BRUSH, b);
    CHECK(!e, "%s", e);
    e = ilbm_load(name, &im);
    CHECK(!e && im.masked, "brush");
    for (x = 0; x < 33 * 21 && !e; ++x) {
      px c = im.p[x];
      if (im.masked == 2 && c == (px)im.trans) c = CLEAR;
      if (c != b->p[x]) break;
    }
    CHECK(x == 33 * 21, "brush pixel %d", x);
    mem_put(im.p);
    brush_free(b);
  }
  /* animations */
  for (rgb = 0; rgb < 2; ++rgb) {
    u32 sums[9];
    setup(131, 90, rgb, rgb ? 256 : 32);
    noise();
    frames_set(9);
    for (i = 0; i < 9; ++i) {
      frame_go(i);
      brush_builtin(B_ROUND, 9);
      set_fg(i + 2);
      ink_setup(0);
      dab(10 + i * 12, 20 + i * 7);
      op_commit();
      sums[i] = sum();
    }
    for (i = 8; i >= 0; --i) {
      frame_go(i);
      CHECK(sum() == sums[i], "frame %d", i);
    }
    undo();
    frame_go(8);
    CHECK(sum() != sums[8], "undo on the last frame");
    redo();
    CHECK(sum() == sums[8], "redo on the last frame");
    sprintf(name, "%s/t.anim", dir);
    e = anim_save(name, 0, 8, AS_PAGE);
    CHECK(!e, "%s", e);
    frames_reset();
    page_new(131, 90, rgb);
    e = anim_load(name, 0);
    CHECK(!e && nframes == 9, "%s, %d frames", e ? e : "loaded", nframes);
    for (i = 0; i < 9 && nframes == 9; ++i) {
      frame_go(i);
      CHECK(sum() == sums[i], "frame %d of the file", i);
    }
    e = anim_load(name, 1);
    CHECK(!e && nframes == 18, "added: %d frames", nframes);
    frames_remove(0, 9);
    frame_go(3);
    CHECK(nframes == 9 && sum() == sums[3], "after removing nine");
    frames_reset();
  }
  /* an animated brush */
  setup(131, 90, 0, 32);
  brush_use(brush_new(10, 10));
  for (x = 20; x < 80; ++x) custom->p[x] = 4;
  spare_brush = brush_scale(custom, 20, 30);
  morph(6);
  {
    px *want = brush_copy(cels[4])->p;
    sprintf(name, "%s/t.anbr", dir);
    e = cels_save(name);
    CHECK(!e, "%s", e);
    e = cels_load(name);
    CHECK(!e && ncels == 6, "%s %d cels", e ? e : "", ncels);
    if (ncels == 6) CHECK(!memcmp(cels[4]->p, want, 20 * 30 * 4), "cel");
  }
  cels_free();
  /* damaged files: no crash, and the memory around is whole (mem_put looks) */
  for (i = 0; i < 2; ++i) {
    int size;
    sprintf(name, i ? "%s/t.anim" : "%s/t.iff", dir);
    d = file_read(name, &size);
    for (x = 0; x < 2000; ++x) {
      static const u8 magic[] = {0, 1, 127, 128, 255};
      const int at = (int)(rnd() % (u32)MIN(size, x & 1 ? 200 : size)), n2 = x % 7 ? size : at;
      const u8 was = d[at];
      FILE *f;
      d[at] = x & 2 ? magic[rnd() % 5] : (u8)rnd();
      if (!i) {
        e = ilbm_read(d, n2, &im);
        if (!e) mem_put(im.p);
      } else if (x < 200) {
        char bad[310];
        sprintf(bad, "%s/bad", dir);
        f = fopen(bad, "wb");
        fwrite(d, 1, (size_t)n2, f);
        fclose(f);
        frames_reset();
        anim_load(bad, 0);
        cels_load(bad);
      }
      d[at] = was;
    }
    mem_put(d);
  }
  frames_reset();
  cels_free();
}

#include "testpics.h"
static u32 test_crc(const u8 *s, int n) {
  u32 c = 0xFFFFFFFF;
  int k;
  while (n-- > 0)
    for (c ^= *s++, k = 0; k < 8; ++k) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
  return ~c;
}
static void png_repair(u8 *d, int n) { /* so that damage gets past the checksums */
  int at = 8;
  while (n - at >= 12) {
    const int len = (int)((u32)d[at] << 24 | (u32)d[at + 1] << 16 | (u32)d[at + 2] << 8 | d[at + 3]);
    u32 c;
    if (len < 0 || len > n - at - 12) return;
    c = test_crc(d + at + 4, len + 4);
    d[at + 8 + len] = (u8)(c >> 24), d[at + 9 + len] = (u8)(c >> 16), d[at + 10 + len] = (u8)(c >> 8), d[at + 11 + len] = (u8)c;
    at += len + 12;
  }
}

static void pictures(void) { /* PNG and JPEG */
  char name[300];
  struct Image im;
  const char *e;
  int rgb, n, x, y, i, k;
  {
    static const char *const names[][3] = {{"sun", ".png", "sun.png"}, {"sun", ".jpg", "sun.jpg"}, {"sun", ".iff", "sun"}, {"sun.JPG", ".png", "sun.png"},
                                           {"sun.png", ".iff", "sun.iff"}, {"sun.jpeg", ".jpg", "sun.jpeg"}, {"sun.ham8", ".jpg", "sun.jpg"}, {"my.sun", ".png", "my.sun.png"}};
    for (i = 0; i < COUNT(names); ++i) {
      strcpy(name, names[i][0]);
      name_ending(name, names[i][1]);
      CHECK(!strcmp(name, names[i][2]), "%s with %s became %s", names[i][0], names[i][1], name);
      CHECK(name_kind(name) == name_kind(names[i][1]), "%s is not %s", name, names[i][1]);
    }
  }
  sprintf(name, "%s/t.pic", dir);
  for (rgb = 0; rgb < 2; ++rgb)
    for (n = 2; n <= 256; n *= 2) {
      struct Brush *b;
      setup(203, 97, rgb, n);
      noise();
      e = picture_save(name, P.base, P.w, P.h, rgb, FILE_PNG, 0, 0);
      CHECK(!e, "save: %s", e);
      e = picture_load(name, &im);
      CHECK(!e && im.w == 203 && im.h == 97 && im.rgb == rgb && !im.masked, "PNG: %s", e ? e : "");
      if (e) continue;
      for (x = 0; x < 203 * 97 && picture_px(&im, im.p[x]) == rgb_of(P.base[x]); ++x) {}
      CHECK(x == 203 * 97, "PNG with %d colours, rgb %d, pixel %d", n, rgb, x);
      if (!rgb) CHECK(im.has_colours == n && 1 << im.depth == n && !memcmp(im.p, P.base, 203 * 97 * 4), "colour numbers");
      mem_put(im.p);
      b = brush_new(33, 21); /* clear pixels stay clear, in PNG half clear ones too */
      for (x = 0; x < 33 * 21; ++x)
        if (x % 3) b->p[x] = (rgb ? rnd() & RGB_MASK : rnd() & (u32)(n - 1)) | (rgb && x % 5 == 1 ? 0x40000000 : 0);
      e = picture_save(name, b->p, 33, 21, rgb, FILE_PNG, 0, 1);
      CHECK(!e && !(e = picture_load(name, &im)) && im.masked, "PNG brush: %s", e ? e : "");
      for (x = 0; x < 33 * 21 && !e; ++x)
        if (im.p[x] >> 24 != b->p[x] >> 24 || (b->p[x] != CLEAR && (im.rgb ? im.p[x] & RGB_MASK : im.c.rgb[im.p[x] & 255]) != rgb_of(b->p[x]))) break;
      CHECK(x == 33 * 21, "PNG brush pixel %d", x);
      if (!e) mem_put(im.p);
      brush_free(b);
    }
  for (i = 0; i < 6; ++i) { /* JPEG: smooth pictures come back almost the same */
    static const int quality[3] = {100, 90, 60};
    long far = 0;
    const int w = i & 1 ? 203 : 1, h = i & 1 ? 97 : 5;
    setup(w, h, 1, 256);
    for (y = 0; y < h; ++y)
      for (x = 0; x < w; ++x) P.base[y * w + x] = (u32)x << 16 | (u32)(y * 2) << 8 | (u32)(255 - x);
    e = picture_save(name, P.base, w, h, 1, FILE_JPEG, quality[i / 2], 0);
    CHECK(!e && !(e = picture_load(name, &im)) && im.w == w && im.h == h && im.rgb, "JPEG: %s", e ? e : "");
    if (e) continue;
    for (x = 0; x < w * h; ++x) far = MAX(far, differ(im.p[x], P.base[x]));
    CHECK(far < (i < 2 ? 8 : 40), "JPEG, quality %d: %ld", quality[i / 2], far);
    mem_put(im.p);
  }
  for (i = 0; i < 2; ++i) { /* from another program; and made to fit */
    const u8 *from = i ? test_png : test_jpeg;
    const int size = i ? (int)sizeof(test_png) : (int)sizeof(test_jpeg);
    static const struct Room room = {20, 20, 1, 1}, tall = {40, 10, 1, 2};
    u8 *d = mem_get((u32)size);
    int w, h;
    setup(50, 50, 1, 256);
    CHECK(picture_size(from, size, &w, &h) && w == 40 && h == 29, "size");
    e = picture_read(from, size, &im, 0);
    CHECK(!e && im.w == 40 && im.h == 29, "%s", e ? e : "");
    for (y = k = 0; y < 29 && !e; ++y)
      for (x = 0; x < 40; ++x) k = MAX(k, differ(im.p[y * 40 + x], (u32)(x * 6) << 16 | (u32)(y * 8) << 8 | (u32)((x + y) * 3)));
    CHECK(k <= (i ? 0 : 40), "picture %d: %d", i, k);
    if (!e) mem_put(im.p);
    e = picture_read(from, size, &im, &room);
    CHECK(!e && im.w == 20 && im.h == 14, "fits: %d x %d", im.w, im.h);
    CHECK(differ(im.p[7 * 20 + 10], 0x7E783C + 0x1B) < 30, "its middle: %X", im.p[7 * 20 + 10]);
    mem_put(im.p);
    e = picture_read(from, size, &im, &tall);
    CHECK(!e && im.w == 27 && im.h == 10, "fits with tall pixels: %d x %d", im.w, im.h);
    mem_put(im.p);
    for (x = 0; x < 6000; ++x) { /* damaged files */
      int n2 = x % 7 ? size : (int)(rnd() % (u32)size), q = 1 + (int)(rnd() % 3);
      memcpy(d, from, (size_t)size);
      while (q-- > 0) d[rnd() % (u32)MIN(size, x & 1 ? 200 : size)] = x & 2 ? 255 : (u8)rnd();
      if (i && x % 5) png_repair(d, n2);
      if (picture_size(d, n2, &w, &h) && (long)w * h > 4000000) continue; /* only slow */
      e = picture_read(d, n2, &im, x % 3 ? 0 : &room);
      if (!e) mem_put(im.p);
    }
    for (x = 0; x < 60; ++x) { /* little memory */
      host_limit = host_memory + x * x * 300;
      e = picture_read(from, size, &im, x & 1 ? &room : 0);
      if (!e) mem_put(im.p);
      picture_save(name, P.base, 50, 50, 1, i ? FILE_PNG : FILE_JPEG, 80, 0);
    }
    host_limit = 1L << 40;
    mem_put(d);
  }
}

/* ---- animations as the display needs them ---- */

static void frame_paint(int i, int kind) { /* something that moves, over noise that stays */
  int x, y;
  for (y = 0; y < P.h; ++y)
    for (x = 0; x < P.w; ++x) {
      const int dx = x - 20 - i * 7, dy = y - 30 - i % 5, in = dx * dx + dy * dy < 200;
      u32 v = (u32)(x * 7 ^ y * 13) & 255;
      if (kind && y > P.h / 2) v = (u32)(x + i) & 255;
      if (P.rgb) P.work[y * P.w + x] = in ? 0xFF8000u + (u32)i : v * 0x10203u & RGB_MASK;
      else P.work[y * P.w + x] = in ? 2u % (u32)ncol : v % (u32)ncol;
    }
  copy_mem(P.base, P.work, (u32)(P.w * P.h) * 4);
}

static u8 *shown_as(const struct Reel *r, int i, u32 bytes) { /* frame i drawn without any other */
  u8 *b = mem_get(bytes);
  struct Reel one;
  const struct Rect all = {0, 0, P.w, P.h};
  const char *e = frames_reel(&one, i, i, r->kind, r->depth, all, 0);
  u8 *plane[10];
  int on = -1;
  CHECK(!e && one.n == 1, "one frame: %s", e ? e : "");
  reel_planes(&one, b, plane);
  CHECK(reel_to(&one, plane, one.stride, one.rows, (int)one.stride / 4, &on, 0), "one frame");
  reel_free(&one);
  return b;
}

static void reel_same(struct Reel *r, const char *what) { /* any way through the frames leads to the same pictures */
  const u32 bytes = r->stride * (u32)r->rows * (u32)r->planes;
  u8 *b[2], *plane[10];
  int on[2] = {-1, -1}, i, k, f = 0;
  static const int jumps[] = {5, 0, 1, 11, 3, 10, 2, 9, 0, 7};
  b[0] = mem_get(bytes), b[1] = mem_get(bytes);
  for (i = 0; i < r->n * 5 + COUNT(jumps); ++i) {
    u8 *want;
    k = i & 1;
    f = i < r->n * 2 ? i % r->n : i < r->n * 4 ? (r->n * 4 - 1 - i) % r->n : i < r->n * 5 ? (i * 3) % r->n : jumps[i - r->n * 5] % r->n;
    reel_planes(r, b[k], plane);
    CHECK(reel_to(r, plane, r->stride, r->rows, (int)r->stride / 4, &on[k], f) && on[k] == f, "%s: to frame %d", what, f);
    want = shown_as(r, f, bytes);
    CHECK(!memcmp(want, b[k], bytes), "%s: frame %d of %d at step %d", what, f, r->n, i);
    mem_put(want);
  }
  mem_put(b[0]);
  mem_put(b[1]);
}

static int play_events(struct Ev *e) { /* presses some keys, then Escape */
  static const int keys[] = {'2', '2', '1', '@', '!', ' ', 'r', 's', KEY_LEFT, KEY_RIGHT, '$', '6', '4', KEY_TAB, KEY_TAB, ' ', 's', 's', ' ', KEY_ESC};
  static int i, t;
  memset(e, 0, sizeof(*e));
  e->type = EV_TICK;
  if (++t % 9) return 1;
  e->type = EV_KEY;
  e->key = keys[i++ % COUNT(keys)];
  return 1;
}

static void reels(void) {
  char name[300];
  static const struct { int kind, depth, rgb; const char *name; } k[] = {{K_PLANAR, 5, 0, "planar"}, {K_PLANAR, 8, 1, "dithered"}, {K_EHB, 6, 0, "EHB"}, {K_HAM6, 6, 1, "HAM6"}, {K_HAM8, 8, 1, "HAM8"}, {K_HAM10, 10, 1, "HAM10"},
                                                                       {K_CHUNKY, 8, 0, "chunky"}, {K_RGB16, 16, 1, "16 bit"}, {K_RGB24, 24, 1, "24 bit"}, {K_RGB24, 24, 0, "24 bit, palette"}, {K_PACK, 8, 0, "PACKLUT"}};
  struct Mode m[20];
  const int nm = sys_modes(m, 20);
  const struct Rect all = {0, 0, 150, 90};
  int i, j, n;
  sprintf(name, "%s/t.nyxanim", dir);
  for (i = 0; i < COUNT(k); ++i)
    for (n = 1; n < 13; n += n == 1 ? 1 : n == 2 ? 1 : 9) { /* 1, 2, 3, 12 */
      struct Reel r, l, again;
      const long before = host_memory;
      u32 sums[12], now, pal1;
      const char *e;
      setup(150, 90, k[i].rgb, k[i].kind == K_EHB ? 64 : k[i].kind == K_PLANAR ? 1 << k[i].depth : k[i].kind == K_HAM6 ? 16 : k[i].kind == K_HAM8 ? 64 : 256);
      host_limit = 1L << 40;
      for (j = 0; j < nm && !(m[j].kind == k[i].kind && m[j].depth >= k[i].depth && (k[i].depth != 5 || m[j].h == 256)); ++j) {}
      CHECK(j < nm && sys_open(&m[j], m[j].w, m[j].h, k[i].depth) && enc_open(), "display");
      colours_changed();
      enc_palette(C.rgb, 256);
      frames_set(n);
      for (j = 0; j < n; ++j) frame_go(j), frame_paint(j, i & 1);
      if (n > 3 && !k[i].rgb) {
        for (j = 0; j < n; ++j) frames[j].pal = mem_get(1024), copy_mem(frames[j].pal, C.rgb, 1024), frames[j].pal[3] = j < 5 ? 0x654321 : 0x123456;
      }
      frame_keep();
      frame_go(0);
      for (j = 0; j < n; ++j) frame_go(j), sums[j] = sum();
      frame_go(0);
      e = frames_reel(&r, 0, n - 1, k[i].kind, k[i].depth, all, 0);
      CHECK(!e && r.n == n, "%s: %s", k[i].name, e ? e : "");
      reel_same(&r, k[i].name);
      pal1 = reel_palette(&r, n - 1)[3];
      if (n == 12 && !k[i].rgb) CHECK(reel_palette(&r, 4)[3] != 0x123456 && reel_palette(&r, 5)[3] == 0x123456 && reel_palette(&r, 11)[3] == 0x123456 && !r.rec[7].pal, "%s: palettes", k[i].name);
      /* changed a little, with the frames from before */
      if (n == 12) {
        frame_go(4);
        frame_paint(9, 0);
        frame_keep();
        e = frames_reel(&again, 0, n - 1, k[i].kind, k[i].depth, all, &r);
        CHECK(!e, "%s: again", k[i].name);
        reel_same(&again, k[i].name);
        reel_free(&again);
        frames_insert(3, 2);
        frame_keep();
        e = frames_reel(&again, 0, nframes - 1, k[i].kind, k[i].depth, all, &r);
        CHECK(!e, "%s: again, more", k[i].name);
        reel_same(&again, k[i].name);
        reel_free(&again);
      }
      r.rate = 17;
      if (n > 2) r.rec[1].hold = 99;
      e = reel_save(&r, name);
      CHECK(!e, "%s: %s", k[i].name, e ? e : "");
      { /* with much and with little memory */
        int low;
        for (low = 1; low >= 0; --low) {
          const long limit = host_limit;
          if (low) host_limit = host_memory + (long)r.most + 1024 * 4 + (long)(n + 2) * 100 + 400;
          e = reel_load(&l, name);
          CHECK(!e, "%s: %s", k[i].name, e ? e : "");
          CHECK(!low || n < 3 || l.file, "%s: all in memory", k[i].name);
          host_limit = limit;
          if (e) continue;
          CHECK(l.n == n && l.rate == 17 && l.kind == r.kind && l.w == 150 && l.h == 90 && (n < 3 || l.rec[1].hold == 99) && reel_palette(&l, n - 1)[3] == pal1, "%s: head", k[i].name);
          if (n < 12) reel_same(&l, k[i].name);
          CHECK(reel_mode(&l, m, nm) >= 0 && m[reel_mode(&l, m, nm)].kind == l.kind, "%s: mode", k[i].name);
          if (!low) {
            struct Playing p;
            memset(&p, 0, sizeof(p));
            p.how = ONCE, p.step = 1, p.rate = 25;
            CHECK(reel_play(&l, &p) == 0 && p.at == n - 1, "%s: played once, at %d", k[i].name, p.at);
            p.how = ROUND, p.keys = 1, p.colours = &C;
            host_events = play_events;
            CHECK(reel_play(&l, &p) == KEY_ESC, "%s: played", k[i].name);
            host_events = 0;
          }
          if (!low && (!k[i].rgb || k[i].kind == K_RGB24)) { /* back to frames, and nothing has changed */
            const int given = P.rgb;
            struct Image im;
            e = reel_first(&l, &im);
            CHECK(!e && im.w == 150 && im.h == 90 && im.rgb == KIND_IS_RGB(k[i].kind), "%s: first", k[i].name);
            mem_put(im.p);
            frames_reset();
            page_new(150, 90, im.rgb);
            e = reel_frames(&l, 0);
            CHECK(!e && nframes == n, "%s: %d frames", k[i].name, nframes);
            for (j = 0; j < n && given == im.rgb && n < 12 && l.kind != K_PACK; ++j) {
              frame_go(j);
              now = sum();
              CHECK(now == sums[j], "%s: pixels of frame %d", k[i].name, j);
            }
            CHECK(n < 3 || frames[1].delay == 99, "delay");
            page_new(150, 90, k[i].rgb);
          }
          reel_free(&l);
        }
      }
      reel_free(&r);
      frames_reset();
      enc_close();
      sys_close();
      page_free();
      (void)before;
    }
}

static void anims(void) { /* IFF ANIM: what the player shows is what the program has */
  char name[300];
  int t;
  sprintf(name, "%s/t2.anim", dir);
  for (t = 0; t < 6; ++t) {
    static const struct { int n, rgb, as, kind; } k[] = {{32, 0, AS_PAGE, K_PLANAR}, {256, 0, AS_PAGE, K_PLANAR}, {64, 1, AS_HAM8, K_HAM8}, {16, 1, AS_HAM6, K_HAM6}, {256, 1, AS_PAGE, K_RGB24}, {4, 0, AS_PAGE, K_PLANAR}};
    struct Reel r;
    u32 sums[9];
    int i;
    const char *e;
    setup(100, 60, k[t].rgb, k[t].n);
    frames_set(9);
    for (i = 0; i < 9; ++i) frame_go(i), frame_paint(i, 1);
    if (t == 1)
      for (i = 0; i < 9; ++i) frames[i].pal = mem_get(1024), copy_mem(frames[i].pal, C.rgb, 1024), frames[i].pal[7] = (u32)i;
    play_rate = 12;
    frames[3].delay = 20;
    for (i = 0; i < 9; ++i) frame_go(i), sums[i] = sum();
    frame_go(0);
    frame_keep();
    e = anim_save(name, 0, 8, k[t].as);
    CHECK(!e, "%s", e ? e : "");
    e = anim_reel(name, &r);
    CHECK(!e, "reel: %s", e ? e : "");
    if (e) continue;
    CHECK(r.n == 9 && r.kind == k[t].kind && r.rate == 12 && r.rec[3].hold == 20 && !r.rec[2].hold, "ANIM %d: %d frames, kind %d, rate %d, %d", t, r.n, r.kind, r.rate, r.rec[3].hold);
    if (t != 2 && t != 3) {
      if (t == 4) D.kind = K_RGB24;
      for (i = 0; i < 9; ++i) CHECK(t != 1 || reel_palette(&r, i)[7] == (u32)i, "palette %d", i);
      reel_same(&r, "ANIM");
    }
    reel_free(&r);
    frames_reset();
    play_rate = 3;
    e = anim_load(name, 0);
    CHECK(!e && nframes == 9 && play_rate == 12 && frames[3].delay == 20 && !frames[2].delay, "ANIM %d: %s, %d, rate %d", t, e ? e : "", nframes, play_rate);
    for (i = 0; i < 9 && t != 2 && t != 3; ++i) {
      frame_go(i);
      CHECK(sum() == sums[i], "ANIM %d: frame %d", t, i);
    }
    e = anim_load(name, 1);
    CHECK(!e && nframes == 18 && frame == 9, "append: %d at %d", nframes, frame);
    for (i = 0; i < 9 && t != 2 && t != 3; ++i) {
      int x, same = 1;
      const px *p;
      frame_go(i);
      p = frame_peek(i + 9);
      for (x = 0; x < P.w * P.h && same; ++x) same = P.rgb ? p[x] == P.base[x] : C.rgb[p[x]] == C.rgb[P.base[x]];
      CHECK(same || t == 1, "append %d: frame %d", t, i);
    }
    frames_reset();
    e = pdf_save(name, 0, 0, t % 3);
    CHECK(!e, "PDF %s", e ? e : "");
  }
}

/* ---- sound ---- */

extern s16 *heard;
extern int nheard, audio_trouble;

static void file_write(const char *name, const void *p, int n) {
  FILE *const f = fopen(name, "wb");
  fwrite(p, 1, (size_t)n, f);
  fclose(f);
}
static void out_id(struct Out *o, const char *id) { w32(o, r32((const u8 *)id)); }
static void out_le(struct Out *o, u32 v, int n) { for (; n-- > 0; v >>= 8) w8(o, v & 255); }
static int tone(int i) { return i / 25 % 2 ? -12000 : 12000; } /* 441 Hz, as a square */
static u32 crossings(const s16 *p, int n) {
  int i;
  u32 k = 0;
  for (i = 1; i < n; ++i) k += (p[i * 2] >= 0) != (p[i * 2 - 2] >= 0);
  return k;
}
static void sound_file(struct Out *o, int kind) { /* a second of it, left; nothing or half of it on the right */
  const int n = 22000;
  u32 form, at;
  int i;
  o->n = 0;
  if (kind < 4) { /* 8SVX, mono and stereo; 16SV; AIFF */
    out_id(o, "FORM"), w32(o, 0), form = o->n, out_id(o, kind < 2 ? "8SVX" : kind == 2 ? "16SV" : "AIFF");
    if (kind < 3) {
      out_id(o, "VHDR"), w32(o, 20), w32(o, (u32)n), w32(o, 0), w32(o, 0), w16(o, 22050), w8(o, 1), w8(o, 0), w32(o, 65536);
      if (kind == 1) out_id(o, "CHAN"), w32(o, 4), w32(o, 6);
      out_id(o, "BODY"), w32(o, 0), at = o->n;
      for (i = 0; i < n * (kind == 1 ? 2 : 1); ++i) kind == 2 ? w16(o, (u32)tone(i)) : w8(o, (u32)(tone(i % n) >> (i < n ? 8 : 9)));
    } else {
      out_id(o, "COMM"), w32(o, 18), w16(o, 1), w32(o, (u32)n), w16(o, 16), w16(o, 0x400D), w32(o, 0xAC440000u), w32(o, 0); /* 22050 in ten bytes */
      out_id(o, "SSND"), w32(o, 0), at = o->n, w32(o, 0), w32(o, 0);
      for (i = 0; i < n; ++i) w16(o, (u32)tone(i));
    }
    patch32(o, at - 4, o->n - at), patch32(o, form - 4, o->n - form);
  } else { /* WAV: 8, 16, 24 bits */
    const int bits = (kind - 3) * 8;
    out_id(o, "RIFF"), out_le(o, (u32)(36 + n * bits / 8), 4), out_id(o, "WAVE"), out_id(o, "fmt "), out_le(o, 16, 4), out_le(o, 1, 2), out_le(o, 1, 2), out_le(o, 22050, 4);
    out_le(o, (u32)(22050 * bits / 8), 4), out_le(o, (u32)bits / 8, 2), out_le(o, (u32)bits, 2), out_id(o, "data"), out_le(o, (u32)(n * bits / 8), 4);
    for (i = 0; i < n; ++i) out_le(o, bits == 8 ? (u32)((tone(i) >> 8) + 128) : (u32)tone(i) << (bits - 16), bits / 8);
  }
}
static void midi_file(struct Out *o, int key, int prog, int smus) { /* a note for a second, then a drum */
  static const u8 notes[] = {0, 0xFF, 0x51, 3, 7, 0xA1, 0x20, 0, 0xC0, 0, 0, 0x90, 69, 100, 0x81, 0x40, 69, 0, 0, 0x99, 38, 100, 96, 0x89, 38, 0, 0, 0xFF, 0x2F, 0};
  int i;
  o->n = 0;
  if (smus) {
    out_id(o, "FORM"), w32(o, 0), out_id(o, "SMUS"), out_id(o, "SHDR"), w32(o, 4), w16(o, 120 * 128), w8(o, 127), w8(o, 1);
    out_id(o, "TRAK"), w32(o, 4), w8(o, (u32)key), w8(o, 0), w8(o, 128), w8(o, 8); /* a half note, a rest */
    patch32(o, 4, o->n - 8);
    return;
  }
  out_id(o, "MThd"), w32(o, 6), w16(o, 0), w16(o, 1), w16(o, 96), out_id(o, "MTrk"), w32(o, sizeof(notes));
  for (i = 0; i < (int)sizeof(notes); ++i) w8(o, i == 9 ? (u32)prog : notes[i] == 69 ? (u32)key : notes[i]);
}
static void near_pcm(const s16 *a, const s16 *b, int n, int most, const char *what) {
  int i, k = 0;
  for (i = 0; i < n * 2 && k <= most; ++i) k = MAX(k, ABS(a[i] - b[i]));
  CHECK(k <= most, "%s: %d away at %d", what, k, (i - 1) / 2);
}
static void sounds(void) {
  struct Out o = {0, 0, 0, 0};
  struct Sound s = {"", 100, 1, 0, 0, 0, 0};
  char name[600], ani[600];
  const char *e;
  int i, k, t;
  s16 *all, *pcm;
  snprintf(s.file, sizeof(s.file), "%s/sound", dir);
  snprintf(name, sizeof(name), "%s/a.nyxanim", dir), snprintf(ani, sizeof(ani), "%s/b.anim", dir);
  for (k = 0; k < 7; ++k) { /* each kind of file, then damaged ones */
    sound_file(&o, k);
    file_write(s.file, o.p, (int)o.n);
    e = sound_read(&s, SOUND_RATE * 10);
    CHECK(!e && s.all && ABS(s.n - 22000) < 30, "sound %d: %s, %d", k, e ? e : "", s.n);
    if (e) continue;
    CHECK(ABS((int)crossings(s.pcm, s.n) - 880) < 4, "sound %d: %u times through 0", k, crossings(s.pcm, s.n));
    CHECK(ABS(ABS(s.pcm[2000]) - 12000) < 400 && ABS(ABS(s.pcm[2001]) - (k == 1 ? 6000 : 12000)) < 400, "sound %d: %d, %d", k, s.pcm[2000], s.pcm[2001]);
    e = sound_read(&s, 5000);
    CHECK(!e && !s.all && s.n <= 5000 && s.n > 4900, "only a part: %d", s.n);
    for (i = 0; i < 150; ++i) {
      const int cut = i % 3 ? (int)o.n : (int)(rnd() % o.n);
      u8 *d = mem_get(o.n);
      memcpy(d, o.p, o.n);
      for (t = 0; t < 3; ++t) d[rnd() % (i & 1 ? 64 : o.n)] = (u8)rnd();
      file_write(s.file, d, cut);
      mem_put(d);
      sound_read(&s, 30000);
    }
  }
  for (k = 0; k < 20; ++k) { /* every family of instruments is in tune */
    const int key = k & 1 ? 57 : 69, hz = k & 1 ? 220 : 440;
    double best = 0, at = 0, f;
    midi_file(&o, key, k * 8 % 128, k > 15);
    file_write(s.file, o.p, (int)o.n);
    e = sound_read(&s, SOUND_RATE * 10);
    CHECK(!e && s.all && s.n > SOUND_RATE, "music %d: %s, %d", k, e ? e : "", s.n);
    if (e) continue;
    for (f = hz * 0.97; f < hz * 1.03; f *= 1.001) {
      double re = 0, im = 0;
      for (i = 0; i < 16384; ++i) re += s.pcm[i * 2] * __builtin_cos(i * f * 6.283185307 / SOUND_RATE), im += s.pcm[i * 2] * __builtin_sin(i * f * 6.283185307 / SOUND_RATE);
      if (re * re + im * im > best) best = re * re + im * im, at = f;
    }
    CHECK(at > hz * 0.995 && at < hz * 1.005, "music %d: %.1f Hz instead of %d", k, at, hz);
    for (i = 0; i < 100; ++i) {
      u8 *d = mem_get(o.n);
      memcpy(d, o.p, o.n);
      for (t = 0; t < 3; ++t) d[8 + rnd() % (o.n - 8)] = (u8)rnd();
      file_write(s.file, d, i % 4 ? (int)o.n : (int)(rnd() % o.n));
      mem_put(d);
      sound_read(&s, 20000);
    }
  }
  /* together with frames */
  sound_file(&o, 3);
  file_write(s.file, o.p, (int)o.n);
  SND = s, SND.pcm = 0, SND.n = 0, SND.start = 3, SND.round = 1, SND.volume = 50;
  sound_drop(&s);
  for (t = 0; t < 2; ++t) {
    struct Reel r, l;
    struct Playing p;
    const struct Rect whole = {0, 0, 64, 40};
    setup(64, 40, t, 32);
    frames_set(30);
    for (i = 0; i < 30; ++i) frame_go(i), frame_paint(i, 1);
    frames[4].delay = 30; /* half a second */
    frame_go(0), frame_keep();
    play_rate = 12;
    D.kind = t ? K_RGB24 : K_PLANAR, D.depth = t ? 24 : 5;
    k = frame_samples(30, 12);
    CHECK(ABS(k - (29 * SOUND_RATE / 12 + SOUND_RATE / 2)) < 40, "30 frames take %d", k);
    all = sound_fit(&SND, 0, k, frame_samples(2, 12));
    CHECK(all && !all[frame_samples(2, 12) * 2 - 2] && ABS(ABS(all[frame_samples(2, 12) * 2 + 2000]) - 6000) < 300 && all[k * 2 - 40], "it starts with the third frame, at half the volume, and again");
    if (!all) continue;
    e = frames_reel(&r, 0, 29, D.kind, D.depth, whole, 0);
    CHECK(!e, "reel: %s", e ? e : "");
    if (e) continue;
    r.rate = 12;
    reel_sound(&r, &SND, 0);
    CHECK(r.pcm && r.npcm == k && reel_samples(&r, 30) == k, "the reel has %d of %d", r.npcm, k);
    near_pcm(r.pcm, all, k, 0, "in the reel");
    e = reel_save(&r, name);
    CHECK(!e, "save: %s", e ? e : "");
    e = reel_load(&l, name);
    CHECK(!e && l.pcm && l.npcm == k, "load: %s, %d", e ? e : "", e ? 0 : l.npcm);
    if (!e && l.pcm) near_pcm(l.pcm, all, k, 1, "from the file");
    memset(&p, 0, sizeof(p));
    p.how = ONCE, p.step = 1, p.rate = 12;
    nheard = 0;
    if (!e) {
      CHECK(reel_play(&l, &p) == 0, "played");
      CHECK(nheard >= k - AUDIO_BLOCK * 8, "%d of %d are heard", nheard, k);
      near_pcm(heard, all, MIN(nheard, k) - AUDIO_BLOCK, 1, "what is heard");
      audio_trouble = 1;
      p.at = 0, nheard = 0;
      CHECK(reel_play(&l, &p) == 0 && !nheard, "without the sound hardware");
      audio_trouble = 0;
      reel_free(&l);
    }
    reel_free(&r);
    /* an IFF ANIM: eight bits */
    e = anim_save(ani, 0, 29, AS_PAGE);
    CHECK(!e, "ANIM: %s", e ? e : "");
    e = anim_reel(ani, &l);
    CHECK(!e && l.pcm && l.npcm == k, "ANIM as a reel: %s, %d of %d", e ? e : "", e ? 0 : l.npcm, k);
    if (!e && l.pcm) near_pcm(l.pcm, all, k, 130, "ANIM");
    if (!e) reel_free(&l);
    {
      const struct Sound keep = SND;
      SND.pcm = 0;
      e = anim_load(ani, 0);
      CHECK(!e && SND.pcm && SND.n == k && !*SND.file && SND.start == 1, "ANIM in the program: %s, %d of %d, starts at %d, file %s", e ? e : "", SND.n, k, SND.start, SND.file);
      if (SND.pcm) near_pcm(SND.pcm, all, k, 130, "ANIM in the program");
      e = anim_save(name, 10, 19, AS_PAGE); /* a part */
      CHECK(!e && !anim_reel(name, &l), "a part");
      if (l.pcm) near_pcm(l.pcm, all + frame_samples(10, 12) * 2, l.npcm, 260, "a part");
      CHECK(l.pcm && l.npcm == frame_samples(20, 12) - frame_samples(10, 12), "a part: %d", l.npcm);
      reel_free(&l);
      sound_drop(&SND);
      SND = keep;
    }
    mem_put(all);
  }
  { /* a damaged file */
    int n;
    u8 *const d = file_read(ani, &n);
    for (i = 0; i < 200 && d; ++i) {
      struct Reel l;
      u8 *const c = mem_get((u32)n);
      memcpy(c, d, (size_t)n);
      for (t = 0; t < 4; ++t) c[rnd() % (u32)(t ? n : 300)] = (u8)rnd();
      file_write(name, c, i % 3 ? n : (int)(rnd() % (u32)n));
      mem_put(c);
      anim_reel(name, &l);
      reel_free(&l);
    }
    mem_put(d);
  }
  pcm = sound_fit(&SND, 0, 10, 0);
  CHECK(pcm != 0, "once more");
  mem_put(pcm);
  sound_drop(&SND);
  CHECK(!HAS_SOUND(&SND) && !sound_fit(&SND, 0, 10, 0), "nothing any more");
  mem_put(o.p);
}

static void moves(void) {
  int i, k;
  u32 blank;
  for (i = 0; i < 2; ++i) {
    setup(200, 150, i, 256);
    blank = sum();
    brush_use(brush_new(12, 12));
    fill32(custom->p, 144, to_page(0xFF2020));
    V.cx = 100, V.cy = 75, V.at.x = 20, V.at.y = 30;
    persp_reset(1);
    memset(&MV, 0, sizeof(MV));
    MV.d[0] = 100, MV.d[1] = 50, MV.count = 11;
    move_draw(&MV, 0, 0);
    CHECK(nframes == 11, "%d frames", nframes);
    frame_go(0);
    CHECK(P.base[30 * 200 + 20] == to_page(0xFF2020) && painted() == 144, "first place %d", painted());
    frame_go(10);
    CHECK(P.base[80 * 200 + 120] == to_page(0xFF2020) && painted() == 144, "last place %d", painted());
    CHECK(undo() == 11, "one undo for the move");
    for (k = 0; k < 11; ++k) {
      frame_go(k);
      CHECK(sum() == blank, "frame %d is clean again", k);
    }
    MV.a[1] = 3600, MV.d[2] = 300, MV.cyclic = 1, MV.slow_in = 3, MV.slow_out = 3, MV.fade = 1;
    move_draw(&MV, 1, 0);
    frame_go(9);
    CHECK(painted() > 200, "trails");
    camera_move(&MV, 1);
    CHECK(nframes == 11, "camera");
    frame_go(5);
    L.on = 1, L.layer[0] = 1, L.frame[0] = -1, L.dim[0] = 2;
    light_changed();
    CHECK(light_row(50, P.base + 50 * 200) != P.base + 50 * 200, "light table");
    frames_reset();
    L.layer[0] = 0;
  }
}

static void little_memory(void) { /* everything keeps its feet when there is none */
  int i;
  long at;
  for (i = 0; i < 40; ++i) {
    host_limit = 1L << 40;
    setup(200, 150, i & 1, 256);
    noise();
    at = host_memory;
    host_limit = at + i * i * 3000;
    frames_set(9);
    brush_use(brush_new(50, 50));
    brush_free(brush_rotate(brush_now(), 300));
    ink_setup(0);
    dab_begin();
    O.mode = i % NMODES;
    stroke(3, 3, 90, 90, 1);
    op_commit();
    O.fill = i % 8;
    O.grad = i / 5;
    {
      struct Shape s = {S_RECT, 5, 5, 180, 130, 0, 0, 0, 0, 0, 0, 0};
      shape_draw(&s, 2, 0);
    }
    op_commit();
    mask_flood(150, 20, 0);
    mask_fill(0);
    op_commit();
    undo();
    redo();
    CHECK(page_new(1000, 1000, 0) == (host_limit - host_memory >= 0 && P.w == 1000), "page");
  }
  host_limit = 1L << 40;
  cels_free();
}

static u32 clock_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

int main(int argc, char **argv) { /* test DIRECTORY [NAME...] */
  static const struct { const char *name; void (*f)(void); } all[] = {
      {"maths", maths}, {"planar", planar}, {"displays", displays}, {"undo", steps}, {"shapes", shapes}, {"fills", fills},
      {"modes", modes}, {"brushes", brushes}, {"moves", moves}, {"reels", reels}, {"anims", anims}, {"sounds", sounds}, {"memory", little_memory}, {"files", files}, {"pictures", pictures}};
  int i, k;
  dir = argc > 1 ? argv[1] : ".";
  for (i = 0; i < COUNT(all); ++i) {
    const u32 t = clock_ms();
    for (k = 2; k < argc && strcmp(argv[k], all[i].name); ++k) {}
    if (argc > 2 && k == argc) continue;
    printf("%s\n", all[i].name);
    fflush(stdout);
    all[i].f();
    printf("  %u ms\n", clock_ms() - t);
  }
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
