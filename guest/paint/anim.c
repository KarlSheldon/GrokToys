/* Frames, moves, light table. */
#include "paint.h"

struct Frame *frames;
int nframes = 1, frame;
static int room_frames;
struct Move MV;
struct Light L;

static u32 page_bytes(void) { return (u32)(P.w * P.h) * 4; }

static int have_room(int n) {
  struct Frame *f;
  int i;
  if (n <= room_frames) return 1;
  n = MAX(n + 16, room_frames * 2);
  f = mem_get((u32)n * sizeof(*f));
  if (!f) return 0;
  for (i = 0; i < nframes && frames; ++i) f[i] = frames[i];
  mem_put(frames);
  frames = f;
  room_frames = n;
  return 1;
}

void frames_reset(void) { /* one frame: the page as it is */
  int i;
  if (frames)
    for (i = 0; i < nframes; ++i) {
      store_drop(&frames[i].s);
      mem_put(frames[i].pal);
    }
  nframes = 1;
  frame = 0;
  if (!have_room(1)) return;
  frames[0].s.bytes = 0;
  frames[0].delay = 0;
  frames[0].pal = 0;
  L.on = 0;
}

void frame_keep(void) {
  struct Frame *f = &frames[frame];
  if (nframes < 2) return;
  if (!f->s.bytes && !store_new(&f->s, page_bytes())) return;
  store_put(&f->s, 0, P.base, page_bytes());
}

static void frame_fetch(int n) {
  const struct Frame *f = &frames[n];
  int i;
  if (f->s.bytes) store_take(&f->s, 0, P.base, page_bytes());
  copy_mem(P.work, P.base, page_bytes());
  if (f->pal) {
    for (i = 0; i < 256; ++i) C.rgb[i] = f->pal[i];
    colours_changed();
  }
  dirty_none(&changed);
  for (i = 0; i < P.h; ++i) dirty_add(&fresh, i, 0, P.w);
}

void frame_go(int n) {
  if (nframes < 2) return;
  n = ((n % nframes) + nframes) % nframes;
  if (n == frame) return;
  op_restore();
  frame_keep();
  frame = n;
  frame_fetch(n);
  light_changed();
}

const px *frame_peek(int n) {
  static px *b;
  static u32 size;
  if (n == frame || nframes < 2) return P.base;
  if (size < page_bytes()) {
    mem_put(b);
    b = mem_get(page_bytes());
    size = b ? page_bytes() : 0;
  }
  if (!b || !frames[n].s.bytes) return P.base;
  store_take(&frames[n].s, 0, b, page_bytes());
  return b;
}

int frames_insert(int at, int n) {
  int i, k;
  u32 *pal = frames ? frames[frame].pal : 0;
  if (n < 1) return 0;
  undo_clear();
  if (!have_room(nframes + n)) return 0;
  if (nframes == 1) { /* now there is something to keep it apart from */
    if (!store_new(&frames[0].s, page_bytes())) return 0;
    store_put(&frames[0].s, 0, P.base, page_bytes());
  } else frame_keep();
  for (k = 0; k < n; ++k) {
    struct Store s;
    if (!store_new(&s, page_bytes())) break;
    store_put(&s, 0, P.base, page_bytes());
    for (i = nframes; i > at; --i) frames[i] = frames[i - 1];
    frames[at].s = s;
    frames[at].delay = 0;
    frames[at].pal = 0;
    if (pal) {
      frames[at].pal = mem_get(1024);
      if (frames[at].pal) copy_mem(frames[at].pal, pal, 1024);
    }
    ++nframes;
    if (at <= frame) ++frame;
  }
  if (nframes == 1) store_drop(&frames[0].s);
  light_changed();
  return k;
}

void frames_remove(int from, int n) {
  int i;
  from = CLAMP(from, 0, nframes - 1);
  n = MIN(n, nframes - from);
  if (n >= nframes) n = nframes - 1, from = from ? from : 1;
  if (n < 1) return;
  undo_clear();
  op_restore();
  frame_keep();
  for (i = from; i < from + n; ++i) {
    store_drop(&frames[i].s);
    mem_put(frames[i].pal);
  }
  for (i = from; i + n < nframes; ++i) frames[i] = frames[i + n];
  nframes -= n;
  if (frame >= from + n) frame -= n;
  else if (frame >= from) {
    frame = MIN(from, nframes - 1);
    frame_fetch(frame);
  }
  if (nframes == 1) store_drop(&frames[0].s);
  light_changed();
}

void frame_again(void) { frame_fetch(frame); }

int frames_set(int n) {
  n = CLAMP(n, 1, 9999);
  if (n > nframes) {
    frames_insert(nframes, n - nframes);
    return nframes == n;
  }
  if (n < nframes) frames_remove(n, nframes - n);
  return 1;
}

int play_rate = 15; /* frames in a second */

/* ---- moves ---- */

/* How far along step i is, 0..65536. With slow in and out the speed grows and falls evenly. */
static int way(const struct Move *m, int i) {
  const int n = MAX(m->count, 1);
  int a = CLAMP(m->slow_in, 0, n), b = CLAMP(m->slow_out, 0, n - a), k;
  long long total = 0, done = 0;
  const int steps = m->cyclic ? n : n - 1;
  if (steps < 1) return m->come_to ? 65536 : 0;
  for (k = 0; k < steps; ++k) {
    int speed = 256;
    if (k < a) speed = (2 * k + 1) * 128 / a;
    if (k >= steps - b) speed = MIN(speed, (2 * (steps - k) - 1) * 128 / MAX(b, 1));
    speed = MAX(speed, 1);
    total += speed;
    if (k < i) done += speed;
  }
  return (int)((done * 65536 + total / 2) / total);
}

static int part(int whole, int t) { return (int)(((long long)whole * t + 32768) >> 16); }

void move_space(const struct Move *m, int i, struct Persp *v) {
  const int t = way(m, i) - (m->come_to ? 65536 : 0);
  int r[9], x = part(m->d[0], t), y = part(m->d[1], t), z = part(m->d[2], t);
  *v = V;
  if (m->brush_d) { /* along the axes of the brush */
    const int bx = x, by = y, bz = z;
    x = (int)(((long long)V.m[0] * bx + (long long)V.m[1] * by + (long long)V.m[2] * bz) >> 14);
    y = (int)(((long long)V.m[3] * bx + (long long)V.m[4] * by + (long long)V.m[5] * bz) >> 14);
    z = (int)(((long long)V.m[6] * bx + (long long)V.m[7] * by + (long long)V.m[8] * bz) >> 14);
  }
  v->at.x += x;
  v->at.y += y;
  v->at.z += z;
  persp_matrix(r, part(m->a[0], t), part(m->a[1], t), part(m->a[2], t));
  if (m->brush_a) persp_mul(v->m, V.m, r);
  else persp_mul(v->m, r, V.m);
}

static int straight(const struct Persp *v) {
  return !v->at.z && v->m[0] == 16384 && v->m[4] == 16384 && v->m[8] == 16384;
}

static void stamp(const struct Persp *v, int cover, int fill) {
  const struct Brush *b = brush_now();
  if (!b) return;
  if (straight(v) && cover == 256 && !fill) { /* exact pixels */
    hovering = 1;
    dab(v->at.x, v->at.y);
    hovering = 0;
  } else persp_draw(v, b, fill, 0, cover);
}

int move_draw(const struct Move *m, int trails, int fill) {
  const int n = MAX(m->count, 1), start = frame, was_cel = cel;
  int i, k, done = 1;
  op_group = op_new_group();
  if (m->record != 1 && nframes < n && nframes == 1) frames_set(n);
  for (i = 0; i < n; ++i) {
    if (m->record != 1) frame_go(start + (m->record == 2 ? -i : i));
    ink_setup(0);
    for (k = trails ? 0 : i; k <= i; ++k) {
      struct Persp v;
      int cover = 256;
      if (trails && m->record == 1 && k != i) continue; /* they are all on this frame anyway */
      move_space(m, k, &v);
      if (ncels && anim_brush) cel = (was_cel + k * (cel_dir < 0 ? ncels - 1 : 1)) % ncels;
      if (m->fade == 1) cover = (k + 1) * 256 / n;
      else if (m->fade == 2) cover = (n - k) * 256 / n;
      stamp(&v, cover, fill);
    }
    op_commit();
    if (progress && !progress("Move", i + 1, n)) {
      done = 0;
      break;
    }
  }
  cel = was_cel;
  op_group = 0;
  return done;
}

/* The camera moves, not the brush: every frame is drawn anew, as a plane in space. */
int camera_move(const struct Move *m, int wrap) {
  const int n = MAX(m->count, 1), start = frame, aa = O.aa;
  struct Move back = *m;
  struct Persp keep = V, v;
  struct Brush *b;
  int i, y, done = 1;
  b = brush_new(P.w, P.h);
  if (!b) return 0;
  op_group = op_new_group();
  if (nframes < n && nframes == 1) frames_set(n);
  for (i = 0; i < 3; ++i) back.d[i] = -m->d[i], back.a[i] = -m->a[i];
  for (i = 0; i < n; ++i) {
    frame_go(start + (m->record == 2 ? -i : i));
    copy_mem(b->p, P.base, page_bytes());
    for (y = 0; y < P.w * P.h; ++y) b->p[y] &= RGB_MASK;
    b->hx = V.cx;
    b->hy = V.cy;
    persp_matrix(V.m, 0, 0, 0);
    V.at.x = V.cx;
    V.at.y = V.cy;
    V.at.z = 0;
    V.gx = P.w;
    V.gy = P.h;
    move_space(&back, i, &v);
    for (y = 0; y < P.h; ++y) {
      touch(y, 0, P.w);
      fill32(P.work + y * P.w, P.w, bg);
    }
    ink_setup(0);
    plain = 0;
    persp_draw(&v, b, wrap, 0, 256);
    V = keep;
    op_commit();
    if (progress && !progress("Camera", i + 1, n)) {
      done = 0;
      break;
    }
  }
  O.aa = aa;
  op_group = 0;
  brush_free(b);
  return done;
}

void move_mark(int end) {
  struct Space *s = end ? &MV.end : &MV.start;
  *s = V.at;
  if (end) MV.have_end = 1;
  else MV.have_start = 1;
  if (!MV.have_start || !MV.have_end) return;
  MV.d[0] = MV.end.x - MV.start.x;
  MV.d[1] = MV.end.y - MV.start.y;
  MV.d[2] = MV.end.z - MV.start.z;
  MV.a[0] = MV.end.ax - MV.start.ax;
  MV.a[1] = MV.end.ay - MV.start.ay;
  MV.a[2] = MV.end.az - MV.start.az;
  MV.brush_d = MV.brush_a = 0;
}

/* ---- light table: up to four other frames shine through where this one has the background ---- */

static px *layer[4];
static u32 layer_size;

void light_changed(void) {
  int i, y;
  if (!L.on) return;
  if (layer_size != page_bytes()) {
    for (i = 0; i < 4; ++i) {
      mem_put(layer[i]);
      layer[i] = 0;
    }
    layer_size = page_bytes();
  }
  for (i = 0; i < 4; ++i) {
    const int n = L.lock ? L.frame[i] : frame + L.frame[i];
    if (!L.layer[i] || n < 0 || n >= nframes || n == frame) {
      mem_put(layer[i]);
      layer[i] = 0;
      continue;
    }
    if (!layer[i]) layer[i] = mem_get(layer_size);
    if (layer[i]) store_take(&frames[n].s, 0, layer[i], layer_size);
  }
  for (y = 0; y < P.h; ++y) dirty_add(&fresh, y, 0, P.w);
}

const px *light_row(int y, const px *row) {
  static px out[MAXW];
  const u32 off = (u32)(y * P.w), back = rgb_of(bg);
  int x, i;
  if (!L.on) return row;
  for (x = 0; x < P.w; ++x) {
    px c = row[x];
    if (c == bg) {
      for (i = 0; i < 4; ++i) {
        px v;
        if (!layer[i]) continue;
        v = layer[i][off + (u32)x];
        if (v == bg) continue;
        c = L.dim[i] ? to_page(mix(rgb_of(v), back, L.dim[i] * 64)) : v;
        break;
      }
    }
    out[x] = c;
  }
  return out;
}
