/* Pictures and animations: rendered for the output display, shown there, saved. */
#include "view.h"

struct Mode out_mode, design_mode;
int out_w, out_h, out_depth;
static int design_w, design_h, design_depth;
static int have_pic, have_anim;    /* what the page holds */
static struct Colours pic_colours; /* the palette that fits it */
static int pic_ncol;
static struct Reel reel;
static char pic_name[PATH], anim_name3[PATH];

/* ---- displays ---- */

int display_open(const struct Mode *m, int w, int h, int depth) {
  const struct Mode was = mode_now;
  const int ow = D.w, oh = D.h, od = D.depth;
  enc_close();
  if (sys_open(m, w, h, depth) && enc_open()) {
    mode_now = *m;
    return 1;
  }
  enc_close();
  sys_close();
  if (ow && sys_open(&was, ow, oh, od) && enc_open()) return 0;
  app_trouble = "There is no Chip memory for a display.";
  return 0;
}
static void colours_use(const struct Colours *c, int n) {
  C = *c;
  ncol = n;
  P.rgb = 1;
  colours_changed();
  enc_palette(C.rgb, 256);
  sys_palette(C.rgb);
}
void design_colours(void) {
  ncol = colours_of(D.kind, D.depth);
  make_default_colours(ncol);
  {
    static const u32 own[16] = {0x000000, 0xFFFFFF, 0xA8A8A8, 0x3858A8, 0x202830, 0x404850, 0xFFF060, 0xF09030, 0x707880, 0x50C0B0, 0xE04030, 0x40B040, 0x5090F0, 0xB060D0, 0xC09060, 0x706040};
    static const u32 few[5] = {0x202830, 0x404850, 0x707880, 0xFFF060, 0x50C0B0};
    int i;
    if (ncol <= 16)
      for (i = 0; i < 16; ++i) default_colours.rgb[i] = own[i];
    else
      for (i = 0; i < 5; ++i) default_colours.rgb[(D.kind == K_EHB ? 32 : ncol) - 5 + i] = few[i];
  }
  colours_use(&default_colours, ncol);
  ui_setup();
  view_colours();
}
int design_open(const struct Mode *m, int w, int h, int depth) {
  const int ok = display_open(m, w, h, depth);
  if (app_trouble) return 0;
  design_mode = mode_now, design_w = D.w, design_h = D.h, design_depth = D.depth;
  design_colours();
  return ok;
}
static int output_open(void) { /* may be the same as the one for working */
  if (out_mode.id == mode_now.id && out_mode.kind == mode_now.kind && out_w == D.w && out_h == D.h && out_depth == D.depth) return 1;
  if (display_open(&out_mode, out_w, out_h, out_depth)) return 1;
  if (!app_trouble) design_open(&design_mode, design_w, design_h, design_depth), ui_tell("There is not enough Chip memory\nfor the output display.");
  return 0;
}
static void design_back(void) {
  if (app_trouble) return;
  if (mode_now.id != design_mode.id || mode_now.kind != design_mode.kind || D.w != design_w || D.h != design_h || D.depth != design_depth) {
    if (!design_open(&design_mode, design_w, design_h, design_depth)) return;
  } else design_colours();
  draw_all();
  sys_pointer(PTR_CROSS);
}

/* ---- rendering to the page ---- */

static int page_x, page_y; /* where the page is on the display */
static u32 last_shown;
static int full_screen;
static void page_show(int y0, int y1) {
  const int w = MIN(P.w, D.w);
  int y;
  page_x = (D.w - w) / 2, page_y = MAX((D.h - P.h) / 2, 0);
  for (y = y0; y < y1 && page_y + y < D.h; ++y) {
    px *to = scr + (page_y + y) * scr_w + page_x;
    const px *from = P.base + y * P.w;
    int x;
    for (x = 0; x < w; ++x) to[x] = from[x] & RGB_MASK;
    dirty_add(&shown, page_y + y, page_x, page_x + w);
  }
}
static int row_done(int y0, int y1) { /* of render_picture, which draws into P.work */
  int y;
  const int n = P.w * (y1 - y0);
  px *to = P.base + y0 * P.w;
  const px *from = P.work + y0 * P.w;
  for (y = 0; y < n; ++y) to[y] = from[y] & RGB_MASK;
  if (full_screen) page_show(y0, y1);
  if (sys_ticks() - last_shown > 15) {
    last_shown = sys_ticks();
    flush();
    return !stop_asked();
  }
  return 1;
}
static void clear_screen(void) {
  box(0, 0, D.w, D.h, UI_PX | (px)nearest_exact(0));
  flush();
}
static int page_size(int *w, int *h) {
  *w = R.w ? R.w : out_w, *h = R.h ? R.h : out_h;
  return 1;
}
static void page_shape(int *ax, int *ay) {
  if (R.w || (R.ax > 0 && R.ay > 0)) pixel_shape(P.w, P.h, ax, ay);
  else *ax = MAX(out_mode.ax, 1), *ay = MAX(out_mode.ay, 1);
}
static int page_ready(int frames_) { /* as large as the picture is to be */
  int w, h;
  page_size(&w, &h);
  (void)frames_;
  frames_reset();
  have_pic = have_anim = 0;
  if (P.w == w && P.h == h && P.rgb == 1 && P.base) return 1;
  page_free();
  return page_new(w, h, 1);
}
/* A coarse picture first. It shows at once what is to be seen, and its colours decide the palette. */
static const char *first_look(void) {
  const struct Render keep = R;
  int ax, ay;
  const char *e = 0;
  const int many = P.w >= 1000 ? 16 : 8;
  page_shape(&ax, &ay);
  R.step = many, R.super = R.aa = 1, R.fields = R.blur = R.glow = R.flare = R.focus = 0;
  if (R.mode > RM_SOLID) e = render_picture(0, P.work, P.w, P.h, ax, ay, row_done);
  R = keep;
  return e;
}
static void palette_fit(void) { /* to what is on the page */
  if (D.kind == K_RGB16 || D.kind == K_RGB24 || D.kind == K_HAM10) return;
  ncol = D.kind == K_EHB ? 32 : colours_of(D.kind, D.depth);
  best_palette(ncol, 0);
  if (D.kind == K_EHB) {
    int i;
    for (i = 0; i < 32; ++i) C.rgb[i + 32] = C.rgb[i] >> 1 & 0x7F7F7F;
    ncol = 64;
  }
  colours_use(&C, ncol);
  clear_screen();
}
static const char *render_here(void) {
  int ax, ay;
  page_shape(&ax, &ay);
  return render_picture(0, P.work, P.w, P.h, ax, ay, row_done);
}
static void look_at_it(void) { /* until somebody does something */
  struct Ev e;
  flush();
  sys_pointer(PTR_NONE);
  for (;;) {
    if (!sys_event(&e, 1)) continue;
    if (e.type == EV_KEY || e.type == EV_DOWN) break;
    if (e.type == EV_ACTIVE) page_show(0, P.h), flush();
  }
}
static void colours_keep(void) { pic_colours = C, pic_ncol = ncol; }

static void render_still(void) {
  const char *e = 0;
  u32 began;
  char b[100], *p;
  int secs;
  if (!page_ready(1)) {
    have_pic = have_anim = 0;
    ui_tell(no_memory);
    return;
  }
  if (!output_open()) return;
  ncol = colours_of(D.kind, D.depth);
  make_default_colours(ncol);
  colours_use(&default_colours, ncol);
  ui_setup();
  sys_pointer(PTR_NONE);
  clear_screen();
  full_screen = 1, last_shown = sys_ticks(), began = sys_ticks();
  fill32(P.base, P.w * P.h, R.sky);
  e = first_look();
  if (!e && !render_stopped) {
    if (R.mode > RM_SOLID) palette_fit(), page_show(0, P.h), flush();
    e = render_here();
    if (!e && R.mode <= RM_SOLID) palette_fit(), page_show(0, P.h);
  }
  secs = (int)((sys_ticks() - began) / 50);
  full_screen = 0;
  have_pic = !e;
  if (have_pic && !render_stopped && D.kind != K_RGB16 && D.kind != K_RGB24 && D.kind != K_HAM10 && R.mode > RM_SOLID) palette_fit(), page_show(0, P.h); /* now from all of it */
  colours_keep();
  if (!e && !render_stopped) look_at_it();
  design_back();
  if (e) ui_tell(e);
  else {
    p = str_add(b, render_stopped ? "Stopped after " : "The picture took ");
    p = str_num(p, secs / 60), p = str_add(p, " min "), p = str_num(p, secs % 60), p = str_add(p, " sec, "), p = str_num(p, (int)(trace_rays / 1000));
    str_add(p, " thousand rays");
    say(b);
  }
}

static px *view_to;
static struct View *view_in;
static int view_done(int y0, int y1) {
  const int w = view_in->r.x1 - view_in->r.x0;
  int y, x;
  for (y = y0; y < y1; ++y) {
    px *to = scr + (view_in->r.y0 + y) * scr_w + view_in->r.x0;
    const px *from = view_to + y * w;
    for (x = 0; x < w; ++x) to[x] = from[x] & RGB_MASK;
    dirty_add(&shown, view_in->r.y0 + y, view_in->r.x0, view_in->r.x1);
  }
  if (sys_ticks() - last_shown > 10) {
    last_shown = sys_ticks();
    flush();
    return !stop_asked();
  }
  return 1;
}
static void render_view(void) { /* in the window, from where it looks */
  struct View *v = &views[active];
  const int w = v->r.x1 - v->r.x0, h = v->r.y1 - v->r.y0;
  const struct Render keep = R;
  const char *e = 0;
  int pass;
  over_end();
  if (w < 8 || h < 8) return;
  view_to = mem_get((u32)(w * h) * 4);
  if (!view_to) {
    tell(no_memory);
    return;
  }
  view_setup(v);
  view_in = v;
  sys_pointer(PTR_BUSY);
  last_shown = sys_ticks();
  for (pass = 0; pass < 2 && !e; ++pass) {
    R = keep;
    if (R.mode <= RM_SOLID) R.mode = RM_NORMAL;
    R.fields = 0;
    R.step = pass ? MAX(keep.step, 1) : 8;
    if (!pass) R.super = R.aa = 1;
    e = render_picture(&v->e, view_to, w, h, D.ax, D.ay, view_done);
    if (render_stopped) break;
  }
  R = keep;
  mem_put(view_to);
  flush();
  sys_pointer(PTR_CROSS);
  if (e) tell(e);
  else v->mode = VM_PICTURE, say("The next change draws the lines again.");
}

/* ---- animations ---- */

static int from3 = -1, to3 = -1;
static const char *palette_for(int from, int to) { /* from four frames all through it */
  const struct Render keep = R;
  const char *e = 0;
  px *part;
  int i, ax, ay, x, y;
  const int w = P.w / 2, h = P.h / 2;
  if (D.kind == K_RGB16 || D.kind == K_RGB24 || D.kind == K_HAM10) return 0;
  part = mem_get((u32)(w * h) * 4);
  if (!part) return no_memory;
  page_shape(&ax, &ay);
  R.step = 6, R.super = R.aa = 1, R.fields = R.blur = R.glow = R.flare = R.focus = 0;
  for (i = 0; i < 4 && !e && !render_stopped; ++i) {
    now3 = (float)(from + (to - from) * i / 3);
    e = render_picture(0, part, w, h, ax, ay, 0);
    for (y = 0; y < h; ++y)
      for (x = 0; x < w; ++x) P.base[((i >> 1) * h + y) * P.w + (i & 1) * w + x] = part[y * w + x] & RGB_MASK;
  }
  R = keep;
  mem_put(part);
  if (!e) palette_fit();
  return e;
}
static void render_anim(int numbered) {
  const float was = now3;
  static int kind = 1, quality = 90;
  int i, n, sel, done = 0;
  const char *e = 0;
  char name[PATH + 12];
  if (from3 < 0) from3 = 0, to3 = MAX(frames3 - 1, 0);
  to3 = MIN(to3, 9999);
  if (!req_frames(numbered ? "Pictures of the Frames" : "Render the Animation", &from3, &to3)) return;
  n = to3 - from3 + 1;
  if (numbered) {
    static const char *const kinds[] = {".iff", ".png", ".jpg"};
    form("Pictures of the Frames", 50, 48);
    form_cycle(16, 4, 24, "Files", &kind, kinds, 3);
    form_int(36, 18, 12, "JPEG quality", &quality, 1, 100);
    if (!form_run() || !ui_file("Name of the Pictures", "Render", pic_name, 0, kinds[kind])) return;
  }
  if (!page_ready(n) || (!numbered && n > 1 && !frames_set(n))) {
    frames_reset();
    ui_tell("There is not enough memory for so many\nframes. Render them to numbered pictures,\nor make them smaller.");
    return;
  }
  if (!output_open()) return;
  ncol = colours_of(D.kind, D.depth);
  make_default_colours(ncol);
  colours_use(&default_colours, ncol);
  ui_setup();
  sys_pointer(PTR_NONE);
  clear_screen();
  render_stopped = 0;
  full_screen = 1;
  e = palette_for(from3, to3);
  for (i = 0; i < n && !e && !render_stopped; ++i) {
    now3 = (float)(from3 + i);
    if (!numbered && i) frame_go(i);
    e = render_here();
    if (e || render_stopped) break;
    if (!numbered) {
      frame_keep();
      if (n > 1 && !frames[i].s.bytes) e = no_memory;
    } else {
      char *p = name + str_len(pic_name), *q;
      const char *const end = kind == 0 ? ".iff" : kind == 1 ? ".png" : ".jpg";
      str_add(name, pic_name);
      if (p - name > 4 && p[-4] == '.') p -= 4;
      if (i + 1 < 1000) *p++ = '0';
      if (i + 1 < 100) *p++ = '0';
      if (i + 1 < 10) *p++ = '0';
      q = str_num(p, i + 1);
      str_add(q, end);
      if (!kind) e = ilbm_save(name, P.base, P.w, P.h, 1, AS_PAGE, 0);
      else e = picture_save(name, P.base, P.w, P.h, 1, kind == 1 ? FILE_PNG : FILE_JPEG, quality, 0);
    }
    done += !e;
  }
  full_screen = 0;
  if (!numbered && done < n && nframes > 1) { /* what there is of it */
    sel = MAX(done, 1);
    frame_go(0);
    frames_set(sel);
  } else if (!numbered) frame_go(0);
  play_rate = fps3;
  have_pic = done > 0, have_anim = !numbered && nframes > 1;
  colours_keep();
  now3 = was;
  design_back();
  if (e) ui_tell(e);
  else if (have_anim && !render_stopped) picture_do(PIC_PLAY);
  else say(render_stopped ? "Stopped. What is done can be played and saved." : "All pictures are saved.");
}
static const char *reel_make(int kind, int depth) {
  const struct Rect all = {0, 0, P.w, P.h};
  const char *e;
  frame_keep();
  e = frames_reel(&reel, 0, nframes - 1, kind, depth, all, 0);
  if (!e) reel.rate = fps3, reel.id = mode_now.id, reel_sound(&reel, &SND, 0);
  return e;
}
static void play_anim(void) {
  struct Playing p = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  const char *e;
  struct Rect r;
  int end = 0;
  if (!output_open()) return;
  colours_use(&pic_colours, pic_ncol);
  ui_setup();
  clear_screen();
  r.x0 = MAX(P.w - D.w, 0) / 2, r.y0 = MAX(P.h - D.h, 0) / 2, r.x1 = r.x0 + MIN(D.w, P.w), r.y1 = r.y0 + MIN(D.h, P.h);
  frame_keep();
  e = frames_reel(&reel, 0, nframes - 1, D.kind, D.depth, r, 0);
  if (!e) {
    p.how = ROUND, p.step = 1, p.rate = fps3, p.colours = &C;
    reel.rate = fps3;
    reel_sound(&reel, &SND, 0);
    sys_pointer(PTR_NONE);
    clear_screen();
    end = reel_play(&reel, &p);
    fps3 = CLAMP(p.rate, 1, 60);
  }
  reel_free(&reel);
  design_back();
  if (e) tell(e);
  else if (end < 0) tell(no_memory);
}

/* ---- saving ---- */

static const char *in_palette(const char *name, int as) { /* with the colours of the output display */
  px *t;
  const char *e;
  if (as == AS_HAM6 || as == AS_HAM8) {
    ncol = as == AS_HAM6 ? 16 : 64;
    best_palette(ncol, 0);
    colours_changed();
    return ilbm_save(name, P.base, P.w, P.h, 1, as, 0);
  }
  t = mem_get((u32)(P.w * P.h) * 4);
  if (!t) return no_memory;
  ncol = CLAMP(ncol, 2, 256);
  best_palette(ncol, 0);
  colours_changed();
  convert(t, P.base, P.w, P.h, 1, 0, C.rgb);
  e = ilbm_save(name, t, P.w, P.h, 0, AS_PAGE, 0);
  mem_put(t);
  return e;
}
static struct Brush *as_brush(void) { /* what is no background, in a frame as small as it can be */
  struct Brush *b = 0;
  int x, y, x0 = P.w, y0 = P.h, x1 = 0, y1 = 0;
  if (have_anim) return 0;
  for (y = 0; y < P.h; ++y)
    for (x = 0; x < P.w; ++x)
      if (P.work[y * P.w + x] >> 24 < 250) x0 = MIN(x0, x), x1 = MAX(x1, x + 1), y0 = MIN(y0, y), y1 = MAX(y1, y + 1);
  if (x0 >= x1) return 0;
  b = brush_new(x1 - x0, y1 - y0);
  if (!b) return 0;
  b->rgb = 1, b->hx = b->w / 2, b->hy = b->h / 2;
  for (y = 0; y < b->h; ++y) copy_mem(b->p + y * b->w, P.work + (y0 + y) * P.w + x0, (u32)b->w * 4);
  return b;
}
static void save_pic(int kind) {
  static int as, quality = 90, paper, colours = 8;
  static const char *const ends[] = {".iff", ".png", ".jpg", ".pdf"};
  const char *e;
  if (kind == FILE_IFF) {
    form("Save IFF", 66, 80);
    form_text(2, 4, "Format:");
    form_radio(4, 15, "24 bits", &as, 0), form_radio(30, 15, "HAM8", &as, 1), form_radio(4, 27, "HAM6", &as, 2), form_radio(30, 27, "with a palette", &as, 3);
    form_slide(20, 42, 24, "Planes", &colours, 1, 8);
    if (!form_run()) return;
  } else if (kind == FILE_JPEG && !ui_number("JPEG", "Quality", &quality, 1, 100)) return;
  else if (kind == FILE_PDF) {
    form("Save PDF", 58, 66);
    form_radio(4, 4, "A4", &paper, PAPER_A4), form_radio(4, 16, "Letter", &paper, PAPER_LETTER), form_radio(4, 28, "As large as the picture", &paper, PAPER_PICTURE);
    if (!form_run()) return;
  }
  if (!ui_file("Save Picture", "Save", pic_name, 0, ends[kind])) return;
  sys_pointer(PTR_BUSY);
  C = pic_colours, ncol = as == 3 && kind == FILE_IFF ? 1 << colours : pic_ncol;
  if (kind == FILE_IFF) e = !as ? ilbm_save(pic_name, P.base, P.w, P.h, 1, AS_PAGE, 0) : in_palette(pic_name, as == 1 ? AS_HAM8 : as == 2 ? AS_HAM6 : AS_PAGE);
  else if (kind == FILE_PDF) e = pdf_save(pic_name, 0, nframes - 1, paper);
  else e = picture_save(pic_name, P.base, P.w, P.h, 1, kind, quality, 0);
  design_colours();
  draw_all();
  tell(e);
}
static void save_brush(int clip) {
  struct Brush *b = as_brush();
  const char *e = 0;
  if (!b) {
    ui_tell("There is nothing but background.");
    return;
  }
  if (clip) {
    int n;
    u8 *d = ilbm_make(b->p, b->w, b->h, 1, AS_BRUSH, b, &n);
    if (d) clip_write(d, n);
    else e = no_memory;
    mem_put(d);
    if (!e) say("In NyxPaint it can be taken from the clipboard as a brush.");
  } else if (ui_file("Save as a Brush", "Save", pic_name, 0, ".iff")) e = ilbm_save(pic_name, b->p, b->w, b->h, 1, AS_BRUSH, b);
  brush_free(b);
  tell(e);
}
static void save_anim3(void) {
  static int format = SA_NYX;
  const char *e;
  if (!req_anim_format(&format)) return;
  if (!ui_file("Save Animation", "Save", anim_name3, 0, format <= SA_NYX24 ? ".nyxanim" : ".anim")) return;
  sys_pointer(PTR_BUSY);
  if (format == SA_NYX) {
    if (!output_open()) return;
    colours_use(&pic_colours, pic_ncol);
    e = reel_make(D.kind, D.depth);
    if (!e) e = reel_save(&reel, anim_name3);
    reel_free(&reel);
    design_back();
  } else {
    C = pic_colours, ncol = format == SA_HAM6 ? 16 : format == SA_HAM8 ? 64 : pic_ncol;
    if (format == SA_HAM6 || format == SA_HAM8) best_palette(ncol, 0);
    colours_changed();
    frame_keep();
    play_rate = fps3;
    if (format == SA_NYX24) {
      e = reel_make(K_RGB24, 24);
      if (!e) e = reel_save(&reel, anim_name3);
      reel_free(&reel);
    } else e = anim_save(anim_name3, 0, nframes - 1, format == SA_HAM8 ? AS_HAM8 : format == SA_HAM6 ? AS_HAM6 : AS_PAGE);
    design_colours();
    draw_all();
  }
  sys_pointer(PTR_CROSS);
  tell(e);
}

void picture_do(int what) {
  if (what == PIC_RENDER) render_still();
  else if (what == PIC_VIEW) render_view();
  else if (what == PIC_ANIM || what == PIC_NUMBERED) render_anim(what == PIC_NUMBERED);
  else if (what == PIC_DISPLAY) {
    const struct Mode was = mode_now;
    mode_now = out_mode;
    if (req_format("Output Display", 0)) out_mode = want_mode, out_w = want_w, out_h = want_h, out_depth = want_depth;
    mode_now = was;
  } else if (!have_pic) ui_tell("There is no picture yet:\nrender one first.");
  else if (what == PIC_PLAY || what == PIC_SAVE_ANIM) {
    if (!have_anim) ui_tell("There is no animation yet:\nrender one first.");
    else if (what == PIC_PLAY) play_anim();
    else save_anim3();
  } else if (what == PIC_SHOW) {
    if (!output_open()) return;
    colours_use(&pic_colours, pic_ncol);
    ui_setup();
    clear_screen();
    page_show(0, P.h);
    look_at_it();
    design_back();
  } else if (what == PIC_BRUSH || what == PIC_COPY) save_brush(what == PIC_COPY);
  else save_pic(what - PIC_SAVE_IFF + FILE_IFF);
}
void picture_free(void) {
  have_pic = have_anim = 0;
  reel_free(&reel);
  frames_reset();
  page_free();
}
