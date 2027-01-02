/* NyxPlay: shows animations and pictures, without the paint program. */
#include "ui.h"
#include "reel.h"

const char program[] = "NyxPlay", version[] = "NyxPlay 1.0";
const char version_tag[] __attribute__((used, aligned(4))) = "$VER: NyxPlay 1.0 (2.1.2027)";
const char *app_trouble;
#define MAXMODES 160
static struct Mode modes[MAXMODES];
static int nmodes;

static struct Reel reel;
static struct Colours ranges; /* what cycles */
static char name[PATH];
static int quit, asked, unattended; /* asked: the name comes from our own requester. unattended: to go on by itself at the end */
static int how, back, rate, loops, seconds, cycling, meter, from_disk, silent;

/* ---- options of the Shell ---- */

static const char *word(const char *s, char *to, int room) {
  while (*s == ' ' || *s == '\t' || *s == '=') ++s;
  while (*s && *s != ' ' && *s != '\t' && *s != '=' && *s != '\n') {
    if (room > 1) *to++ = *s, --room;
    ++s;
  }
  *to = 0;
  return s;
}
static void options(const char *s) {
  char a[24];
  for (;;) {
    s = word(s, a, sizeof(a));
    if (!*a) return;
    if (str_same(a, "ONCE")) how = ONCE, unattended = 1;
    else if (str_same(a, "PINGPONG")) how = PINGPONG;
    else if (str_same(a, "BACK")) back = 1;
    else if (str_same(a, "CYCLE")) cycling = 1;
    else if (str_same(a, "SPEED")) meter = 1;
    else if (str_same(a, "DISK")) from_disk = 1;
    else if (str_same(a, "SILENT")) silent = 1;
    else {
      int *const v = str_same(a, "LOOP") ? &loops : str_same(a, "TIME") ? &seconds : str_same(a, "RATE") ? &rate : 0;
      if (!v) continue;
      s = word(s, a, sizeof(a));
      *v = MAX(str_val(a), 0);
      if (v != &rate && *v) unattended = 1;
    }
  }
}

/* ---- the display ---- */

static int display(const struct Mode *m, int w, int h, int depth) {
  static u32 now;
  if (D.w == w && D.h == h && D.kind == m->kind && D.depth == depth && now == m->id) {
    sys_palette(C.rgb);
    return 1;
  }
  enc_close();
  now = m->id;
  if (sys_open(m, w, h, depth) && enc_open()) return 1;
  enc_close();
  sys_close();
  return 0;
}

static int plain_display(void) { /* for the requester */
  int i, best = -1;
  if (D.w) return 1;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].kind == K_PLANAR && modes[i].w == 640 && modes[i].h < 300 && best < 0) best = i;
  if (best < 0) best = 0;
  ncol = 16;
  P.rgb = 0;
  make_default_colours(16);
  C = default_colours;
  if (!display(&modes[best], modes[best].w, modes[best].h, modes[best].kind == K_PLANAR ? MIN(modes[best].depth, 4) : modes[best].depth)) return 0;
  colours_changed();
  enc_palette(C.rgb, 256);
  sys_palette(C.rgb);
  ui_setup();
  box(0, 0, D.w, D.h, pens[PEN_DARK]);
  flush();
  sys_pointer(PTR_ARROW);
  return 1;
}

/* What is seen goes to the composed screen as well, so that a panel can be drawn over it. */
static void behind(int at) {
  struct Image im;
  const u32 bytes = reel.stride * (u32)reel.rows * (u32)reel.planes;
  u8 *b = mem_get(bytes), *plane[10];
  const u32 *const pal = reel_palette(&reel, at);
  const int room = D.kind == K_PACK ? D.h / 4 : D.h;
  int on = -1, x0, y0, y;
  im.p = mem_get((u32)(reel.w * reel.h) * 4);
  reel_planes(&reel, b, plane);
  P.rgb = KIND_IS_RGB(reel.kind);
  if (pal) copy_mem(C.rgb, pal, 1024);
  ncol = reel.kind == K_HAM6 ? 16 : reel.kind == K_HAM8 || reel.kind == K_EHB ? 64 : reel.kind == K_PLANAR ? 1 << reel.depth : 256;
  colours_changed();
  enc_palette(C.rgb, 256);
  fill32(scr, scr_w * D.h, P.rgb ? C.rgb[0] : 0);
  if (b && im.p && reel_to(&reel, plane, reel.stride, reel.rows, (int)(reel.stride / 4), &on, at)) {
    reel_image(&reel, b, pal ? pal : C.rgb, &im);
    y0 = MAX(room - reel.rows, 0) / 2 * (D.kind == K_PACK ? 4 : 1);
    x0 = D.w > reel.w ? (D.w - reel.w) / 64 * 32 : 0;
    for (y = 0; y < MIN(reel.h, D.h - y0); ++y) copy_mem(scr + (y0 + y) * scr_w + x0, im.p + y * reel.w, (u32)MIN(reel.w, D.w - x0) * 4);
  }
  mem_put(b);
  mem_put(im.p);
  ui_setup();
}

static int show_progress(const char *what, int done, int of) {
  static u32 last;
  char b[60], *p;
  struct Ev e;
  int go = 1, x, y;
  if (sys_ticks() - last < 8 || !scr) return 1;
  last = sys_ticks();
  p = str_num(str_add(str_add(b, what), " "), done);
  str_num(str_add(p, "/"), of);
  x = D.w / 2 - 12 * FW, y = D.h / 2 - FH;
  box(x, y, x + 24 * FW, y + 2 * FH, pens[PEN_MID]);
  frame3d(x, y, x + 24 * FW, y + 2 * FH, 0);
  text_fit(x + FW, y + FH / 2, b, PEN_DARK, 22);
  flush();
  while (sys_event(&e, 0))
    if (e.type == EV_KEY && (e.key == KEY_ESC || e.key == ' ')) go = 0;
  return go;
}

/* ---- loading ---- */

static int can(int kind, int depth) { /* whether there is a display for it */
  int i;
  for (i = 0; i < nmodes; ++i)
    if (modes[i].kind == kind && (kind != K_PLANAR || modes[i].depth >= depth)) return 1;
  return 0;
}

static int true_kind(void) { /* the best there is for true colour */
  static const u8 order[] = {K_RGB24, K_HAM10, K_HAM8, K_RGB16, K_HAM6};
  int i;
  for (i = 0; i < COUNT(order); ++i)
    if (can(order[i], 0)) return order[i];
  return -1;
}
static int depth_of(int kind) { return kind == K_RGB24 ? 24 : kind == K_RGB16 ? 16 : kind == K_HAM10 ? 10 : kind == K_HAM6 || kind == K_EHB ? 6 : 8; }

static void colours_for(int kind) { /* the base colours of HAM */
  ncol = kind == K_HAM6 ? 16 : kind == K_HAM8 ? 64 : 256;
  make_default_colours(ncol);
  copy_mem(C.rgb, default_colours.rgb, 1024);
  colours_changed();
}

/* For another display than the one it was made for. */
static const char *convert_reel(void) {
  struct Reel to;
  const int rgb = KIND_IS_RGB(reel.kind), kind = rgb ? true_kind() : K_PLANAR, depth = rgb ? depth_of(kind) : 8;
  const u32 bytes = reel.stride * (u32)reel.rows * (u32)reel.planes;
  struct Image im;
  u8 *b[2];
  const u32 *pal = 0;
  int on[2] = {-1, -1}, i;
  const char *e = 0;
  if (kind < 0 || !can(kind, depth)) return "This Amiga has no display for it.";
  if (!reel_start(&to, kind, depth, reel.w, reel.h)) return no_memory;
  to.rgb = reel.rgb, to.rate = reel.rate, to.ax = reel.ax, to.ay = reel.ay, to.sw = reel.sw, to.sh = reel.sh;
  b[0] = mem_get(bytes), b[1] = mem_get(bytes), im.p = mem_get((u32)(reel.w * reel.h) * 4);
  if (!b[0] || !b[1] || !im.p) e = no_memory;
  P.rgb = rgb;
  if (rgb) colours_for(kind);
  for (i = 0; i < reel.n && !e; ++i) {
    u8 *plane[10];
    const u32 *const now = reel_palette(&reel, i);
    const u32 none[1] = {0};
    reel_planes(&reel, b[i & 1], plane);
    if (!reel_to(&reel, plane, reel.stride, reel.rows, (int)(reel.stride / 4), &on[i & 1], i)) e = "The file cannot be read.";
    else {
      if (!rgb && now && now != pal) ncol = 256, copy_mem(C.rgb, now, 1024);
      im.c = C;
      reel_image(&reel, b[i & 1], now ? now : none, &im);
      pal = now;
      if (!reel_draw(&to, im.p, reel.w, reel.h) || !reel_add(&to, reel.rec[i].hold, C.rgb, 0)) e = no_memory;
    }
    if (!e && progress && !progress("Preparing", i + 1, reel.n)) e = "Stopped.";
  }
  reel_draw_end();
  mem_put(b[0]);
  mem_put(b[1]);
  mem_put(im.p);
  if (!e && !reel_close(&to, 0)) e = no_memory;
  to.pcm = reel.pcm, to.npcm = reel.npcm, reel.pcm = 0;
  reel_free(&reel);
  if (e) reel_free(&to);
  reel = to;
  return e;
}

static const char *load_still(const char *file) { /* a picture is an animation of one frame */
  struct Image *im = mem_get(sizeof(*im));
  struct Room room;
  const char *e = 0;
  int n, w, h, i, kind;
  u8 *const d = file_read(file, &n);
  if (!im || !d) {
    mem_put(im);
    mem_put(d);
    return im ? "The file cannot be read." : no_memory;
  }
  if (picture_size(d, n, &w, &h)) { /* as large as the screen that fits best */
    int best = -1, k = true_kind();
    u32 least = 0xFFFFFFFF;
    for (i = 0; i < nmodes; ++i) {
      const struct Mode *const m = &modes[i];
      u32 v = (u32)(ABS(m->w - w) + ABS(m->h - h)) + (m->w < w || m->h < h ? 1000u : 0);
      if (m->kind == k && v < least) least = v, best = i;
    }
    if (best >= 0) room.w = modes[best].w, room.h = modes[best].h, room.ax = modes[best].ax, room.ay = modes[best].ay;
    e = picture_read(d, n, im, best >= 0 && (w > room.w || h > room.h) ? &room : 0);
  } else e = picture_read(d, n, im, 0);
  mem_put(d);
  if (!e) {
    kind = im->rgb ? im->kind : im->kind == K_EHB ? K_EHB : K_PLANAR;
    if (im->rgb && !can(kind, 0)) kind = true_kind();
    if (kind < 0 || !can(kind, im->depth)) e = "This Amiga has no display for it.";
  }
  if (!e) {
    P.rgb = im->rgb;
    if (im->rgb && !(im->kind == kind && im->has_colours)) colours_for(kind);
    else {
      C = im->c;
      ncol = kind == K_HAM6 ? 16 : kind == K_HAM8 ? 64 : 256;
      {
        const int was = D.kind;
        D.kind = kind; /* for the dark half of EHB */
        colours_changed();
        D.kind = was;
      }
    }
    ranges = im->c;
    for (i = 0; i < im->w * im->h; ++i) im->p[i] = im->p[i] >> 24 ? im->rgb ? picture_px(im, im->p[i]) : im->trans & 255 : im->p[i];
    if (!reel_start(&reel, kind, kind == K_PLANAR ? im->depth : depth_of(kind), im->w, im->h) || !reel_draw(&reel, im->p, im->w, im->h) || !reel_add(&reel, 0, C.rgb, 0) || !reel_close(&reel, 0)) {
      reel_free(&reel);
      e = no_memory;
    }
    reel_draw_end();
  }
  mem_put(im->p);
  mem_put(im);
  return e;
}

static const char *load(const char *file) {
  u8 d[12];
  const char *e;
  const int f = f_open(file, 0), got = f ? f_read(f, d, 12) : 0;
  int i;
  if (f) f_close(f);
  reel_free(&reel);
  if (got < 12) return f ? "This is no animation or picture." : "The file cannot be read.";
  for (i = 0; i < NRANGES; ++i) ranges.range[i].active = 0;
  reel_disk = from_disk;
  if (is_reel(d, 12)) e = reel_load(&reel, file);
  else if (d[0] == 'F' && d[1] == 'O' && d[8] == 'A' && d[9] == 'N' && d[10] == 'I') {
    e = anim_reel(file, &reel);
    ranges = anim_ranges;
  } else e = load_still(file);
  if (!e && silent) mem_put(reel.pcm), reel.pcm = 0;
  if (!e && !can(reel.kind, reel.depth)) e = convert_reel();
  return e;
}

/* ---- the panel ---- */

enum { G_PLAY = 10, G_OPEN, G_NEXT, G_QUIT };
static int panel(int at, int files) {
  static const char *const kinds[NKINDS] = {"bitplanes", "EHB", "HAM6", "HAM8", "HAM10", "8 bit", "16 bit", "24 bit", "PACKLUT"};
  char file[44], info[80], *p;
  int n = str_len(name), i, way = how * 2 + (back && how != PINGPONG), r;
  struct Gad g[] = {TEXT(2, 4, file), TEXT(2, 15, info),
                    RADIO(2, 30, "Round", &way, 0), RADIO(24, 30, "Once", &way, 2), RADIO(44, 30, "Ping-Pong", &way, 4),
                    RADIO(2, 42, "Backwards", &way, 1), RADIO(24, 42, "Once Back", &way, 3),
                    NUMBER(24, 56, 10, "Per second", &rate, 1, 60), CHECKBOX(44, 57, "Show speed", &meter), CHECKBOX(44, 69, "Cycle colours", &cycling),
                    BUTTON(2, 86, 16, "Play", G_PLAY), BUTTON(20, 86, 16, "Open...", G_OPEN), BUTTON(38, 86, 14, "Next", G_NEXT), BUTTON(54, 86, 14, "Quit", G_QUIT)};
  struct Panel q = {version, 70, 102, g, COUNT(g), 0, 0, 0, 0, 0, 0};
  for (i = n; i > 0 && name[i - 1] != '/' && name[i - 1] != ':'; --i) {}
  for (n = 0; n < 33 && name[i + n]; ++n) file[n] = name[i + n];
  file[n] = 0;
  p = str_num(str_add(str_num(info, reel.w), "x"), reel.h);
  p = str_add(str_add(p, " "), kinds[reel.kind]);
  if (reel.n > 1) p = str_add(str_num(str_add(str_num(str_add(p, ", "), at + 1), "/"), reel.n), reel.file ? ", disk" : "");
  if (files < 2) g[12] = g[13], q.n = COUNT(g) - 1, g[12].x = 38;
  behind(at);
  sys_pointer(PTR_ARROW);
  r = ui_run(&q);
  how = way / 2, back = way & 1;
  flush();
  sys_pointer(PTR_NONE);
  return r;
}

/* ---- the program ---- */

static int show(int files) { /* returns -1 for the next file, -2 for the one before, 0 for another one, 1 to leave */
  static const struct Playing none;
  struct Playing p = none;
  const int m = reel_mode(&reel, modes, nmodes);
  int r;
  if (m < 0 || !display(&modes[m], modes[m].w < reel.w ? modes[m].ow : modes[m].w, modes[m].h < reel.h ? modes[m].oh : modes[m].h, reel.kind == K_PLANAR || reel.kind == K_EHB ? reel.depth : modes[m].depth)) {
    reel_free(&reel);
    if (plain_display()) ui_tell("There is no Chip memory for this display.");
    return 0;
  }
  sys_pointer(PTR_NONE);
  if (!rate) rate = reel.rate;
  p.at = back ? reel.n - 1 : 0;
  p.paused = reel.n == 1;
  p.keys = 1;
  p.colours = &ranges;
  for (;;) {
    p.how = how, p.step = back ? -1 : 1, p.rate = rate, p.meter = meter, p.cycling = cycling, p.loops = loops, p.seconds = seconds;
    r = reel_play(&reel, &p);
    how = p.how, rate = p.rate, meter = p.meter, cycling = p.cycling, back = p.step < 0 && how != PINGPONG;
    if (r < 0) {
      behind(p.at);
      ui_tell(no_memory);
      return 0;
    }
    if (!r && unattended) return -1;
    r &= 0xFFFF;
    if (r == KEY_ESC || r == 'q' || r == 'Q' || r == 3) return r == KEY_ESC && asked ? 0 : 1;
    if (r == 'n' || r == 'N') return -1;
    if (r == 'l' || r == 'L') return -2;
    if (r == 'o' || r == 'O') {
      behind(p.at);
      return 0;
    }
    r = panel(p.at, files); /* the mouse, Help, any other key, and at the end */
    if (r == G_QUIT) return 1;
    if (r == G_OPEN) return 0;
    if (r == G_NEXT) return -1;
    if (r == CANCEL && asked) return 0;
    if (r == CANCEL) return 1;
    p.paused = reel.n == 1;
    if (how == ONCE) p.at = back ? reel.n - 1 : 0;
  }
}

void app_run(const char *file) {
  int at = 0;
  progress = show_progress;
  nmodes = sys_modes(modes, MAXMODES);
  if (!nmodes) {
    app_trouble = "There is no display mode to use.";
    return;
  }
  options(arg_rest);
  if (file && *file && str_len(file) < PATH) str_add(name, file);
  asked = !*name;
  while (!quit) {
    const char *e;
    int r;
    if (!plain_display()) {
      app_trouble = "There is no Chip memory for a display.";
      break;
    }
    if (asked) {
      sys_pointer(PTR_ARROW);
      if (!ui_file("Show an Animation or Picture", "Show", name, 1, 0)) break;
      rate = 0;
    }
    flush();
    sys_pointer(PTR_BUSY);
    e = load(name);
    if (e && reel.n) { /* a part of it is there */
      sys_pointer(PTR_ARROW);
      ui_tell(e);
      e = 0;
    }
    if (e) {
      if (!D.w || !scr) plain_display();
      sys_pointer(PTR_ARROW);
      ui_tell(e);
      if (!asked && narg_files < 2) break;
      if (!asked && ++at >= narg_files) break;
      if (!asked) str_add(name, arg_files[at]);
      continue;
    }
    r = show(narg_files);
    if (r == 1) break;
    if (!r) asked = 1;
    else if (narg_files > 1) { /* several icons have been chosen */
      at += r == -1 ? 1 : narg_files - 1;
      if (at >= narg_files && unattended) break;
      at %= narg_files;
      str_add(name, arg_files[at]);
      rate = 0;
    } else if (unattended) break;
  }
  reel_free(&reel);
  enc_close();
  sys_close();
}
