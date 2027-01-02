/* The system for the tests on Linux: memory, files, a display that is only memory, and events from a list. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "host.h"
#include "sound.h"

struct Disp D;
char arg_files[16][256], arg_rest[256];
int narg_files;
u32 host_pal[256], host_time;
long host_memory, host_limit = 1L << 40;

struct Head { size_t n; u32 magic, pad; };
void *mem_get(u32 n) {
  struct Head *h;
  if (host_memory + (long)n > host_limit) return 0;
  h = calloc(1, sizeof(*h) + n + 4);
  if (!h) return 0;
  h->n = n;
  h->magic = 0xCAFE;
  memcpy((char *)(h + 1) + n, "MARK", 4);
  host_memory += (long)n;
  return h + 1;
}
void mem_put(void *p) {
  struct Head *h;
  if (!p) return;
  h = (struct Head *)p - 1;
  if (h->magic != 0xCAFE || memcmp((char *)p + h->n, "MARK", 4)) {
    printf("memory damaged at a block of %zu bytes\n", h->n);
    abort();
  }
  h->magic = 0;
  host_memory -= (long)h->n;
  free(h);
}
u32 mem_free(int what) { return what == 0 ? 15000 : what == 1 ? 1700000 : 2250000; }
void copy_mem(void *to, const void *from, u32 n) { if (n) memmove(to, from, n); }

static void *stores[4096];
int store_new(struct Store *s, u32 n) {
  int i;
  s->bytes = 0;
  for (i = 1; i < 4096 && stores[i]; ++i) {}
  if (i == 4096 || !(stores[i] = mem_get(n))) return 0;
  s->lo = (u32)i;
  s->bytes = n;
  return 1;
}
void store_drop(struct Store *s) {
  if (!s->bytes) return;
  mem_put(stores[s->lo]);
  stores[s->lo] = 0;
  s->bytes = 0;
}
void store_put(const struct Store *s, u32 at, const void *from, u32 n) {
  if (at + n > s->bytes) abort();
  memcpy((char *)stores[s->lo] + at, from, n);
}
void store_take(const struct Store *s, u32 at, void *to, u32 n) {
  if (at + n > s->bytes) abort();
  memcpy(to, (char *)stores[s->lo] + at, n);
}

int sys_modes(struct Mode *m, int max) {
  static const struct Mode all[] = {
      {"PAL Low Res", 0x21000, K_PLANAR, 8, 320, 256, 352, 280, 16, 15},
      {"PAL High Res", 0x29000, K_PLANAR, 8, 640, 256, 704, 280, 8, 15},
      {"PAL High Res Laced", 0x29004, K_PLANAR, 8, 640, 512, 704, 560, 16, 15},
      {"PAL EHB", 0x21080, K_EHB, 6, 320, 256, 352, 280, 16, 15},
      {"PAL HAM6", 0x21800, K_HAM6, 6, 320, 256, 352, 280, 16, 15},
      {"PAL HAM8", 0x29804, K_HAM8, 8, 640, 512, 704, 560, 16, 15},
      {"Nyx HAM10", 1, K_HAM10, 10, 640, 512, 640, 512, 1, 1},
      {"Nyx Chunky", 1, K_CHUNKY, 8, 800, 600, 800, 600, 1, 1},
      {"Nyx 16 bit", 1, K_RGB16, 16, 1024, 768, 1024, 768, 1, 1},
      {"Nyx 24 bit", 1, K_RGB24, 24, 1280, 1024, 1280, 1024, 1, 1},
      {"Nyx PACKLUT", 1, K_PACK, 8, 640, 512, 640, 512, 1, 1}};
  int i;
  for (i = 0; i < COUNT(all) && i < max; ++i) m[i] = all[i];
  return i;
}
int sys_open(const struct Mode *m, int w, int h, int depth) {
  int i, planes;
  u32 size;
  sys_close();
  D.w = w;
  D.h = h;
  D.kind = m->kind;
  D.depth = depth;
  D.ax = m->ax;
  D.ay = m->ay;
  planes = m->kind == K_CHUNKY || m->kind == K_RGB16 || m->kind == K_PACK ? 1 : m->kind == K_RGB24 ? 3 : m->kind == K_HAM10 ? 10 : depth;
  D.stride = (u32)(m->kind == K_CHUNKY || m->kind == K_RGB24 ? w : m->kind == K_RGB16 ? w * 2 : m->kind == K_PACK ? w / 4 * 6 : (w + 63) / 64 * 8);
  size = D.stride * (u32)h;
  for (i = 0; i < planes; ++i)
    if (!(D.plane[i] = mem_get(size))) return 0;
  return 1;
}
void sys_close(void) {
  int i;
  for (i = 0; i < 10; ++i) {
    mem_put(D.plane[i]);
    D.plane[i] = 0;
  }
  D.w = D.h = 0;
}
static u8 *second[10];
int same_longs(const u32 *a, const u32 *b, int n) {
  int i = 0;
  while (i < n && a[i] == b[i]) ++i;
  return i;
}
int sys_slow(void) { static int n; return ++n & 1; }
u8 **sys_back(void) { return second[0] ? second : 0; }
int sys_double(int on) {
  int i;
  const u32 size = D.stride * (u32)(D.kind == K_PACK ? D.h / 4 : D.h);
  for (i = 0; i < 10; ++i) {
    mem_put(second[i]);
    second[i] = on && D.plane[i] ? mem_get(size) : 0;
  }
  return on;
}
void sys_flip(void) {
  int i;
  for (i = 0; i < 10; ++i) {
    u8 *p = D.plane[i];
    D.plane[i] = second[i];
    second[i] = p;
  }
}
void sys_palette(const u32 *rgb) { memcpy(host_pal, rgb, 1024); }

/* What a monitor would show: written from the documentation of the formats, not from the encoder. */
u32 host_pixel(int x, int y) {
  const int kind = D.kind;
  int k, i;
  u32 v = 0, h;
  if (kind == K_CHUNKY) return host_pal[D.plane[0][(u32)y * D.stride + (u32)x]];
  if (kind == K_RGB24)
    return (u32)D.plane[0][(u32)y * D.stride + (u32)x] << 16 | (u32)D.plane[1][(u32)y * D.stride + (u32)x] << 8 | D.plane[2][(u32)y * D.stride + (u32)x];
  if (kind == K_RGB16) {
    const u16 c = ((u16 *)(void *)(D.plane[0] + (u32)y * D.stride))[x];
    return (u32)((c >> 10 & 31) * 255 / 31) << 16 | (u32)((c >> 5 & 31) * 255 / 31) << 8 | (u32)((c & 31) * 255 / 31);
  }
  if (kind == K_PACK) {
    const u8 *c = D.plane[0] + (u32)(y / 4) * D.stride + x / 4 * 6;
    const int bit = (y & 3) * 4 + (x & 3);
    return host_pal[c[c[2 + (bit >> 3)] >> (bit & 7) & 1]];
  }
#define BIT(k, x) (D.plane[k][(u32)y * D.stride + ((u32)(x) >> 3)] >> (7 - ((x) & 7)) & 1)
  if (kind == K_PLANAR || kind == K_EHB) {
    for (k = 0; k < D.depth; ++k) v |= (u32)BIT(k, x) << k;
    if (kind == K_EHB && v >= 32) return host_pal[v & 31] >> 1 & 0x7F7F7F;
    return host_pal[v];
  }
  {
    const int bits = kind == K_HAM6 ? 4 : kind == K_HAM8 ? 6 : 8;
    static int lx = -1, ly = -1;
    static u32 last;
    i = 0;
    h = host_pal[0];
    if (ly == y && lx < x) i = lx + 1, h = last;
    for (; i <= x; ++i) {
      int op;
      v = 0;
      for (k = 0; k < bits; ++k) v |= (u32)BIT(k, i) << k;
      op = BIT(bits, i) | BIT(bits + 1, i) << 1;
      if (!op) h = host_pal[v];
      else {
        const int s = op == 1 ? 0 : op == 2 ? 16 : 8;
        const u32 old = h >> s & 255, c = bits == 4 ? v * 17 : bits == 6 ? v << 2 | (old & 3) : v;
        h = (h & ~(255u << s)) | c << s;
      }
    }
    lx = x;
    ly = y;
    last = h;
    return h;
  }
}
void host_picture(const char *name) {
  FILE *f = fopen(name, "wb");
  int x, y;
  fprintf(f, "P6\n%d %d\n255\n", D.w, D.h);
  for (y = 0; y < D.h; ++y)
    for (x = 0; x < D.w; ++x) {
      const u32 c = host_pixel(x, y);
      fputc((int)(c >> 16), f);
      fputc((int)(c >> 8 & 255), f);
      fputc((int)(c & 255), f);
    }
  fclose(f);
}

int host_caged; /* only files below the current directory: for runs that do anything they like */
int (*host_events)(struct Ev *e);
int sys_event(struct Ev *e, int wait) {
  static int turn;
  ++host_time;
  if (!wait && (turn = !turn)) return 0; /* so that a loop that takes all there is comes to an end */
  return host_events ? host_events(e) : 0;
}
void sys_pointer(int which) { (void)which; }
u32 sys_ticks(void) { return host_caged ? ++host_time : host_time; } /* wild runs: so that long work is interrupted */
void sys_clock(int *t) { t[0] = 30, t[1] = 20, t[2] = 10, t[3] = 2, t[4] = 1, t[5] = 2027; }
void sys_frame(void) { ++host_time; }
int sys_hz(void) { return 50; }
#include "hostfont.h"
const u8 *sys_glyph(int c) { return host_font[c & 127]; }

static int outside(const char *n) {
  if (!host_caged) return 0;
  if (*n == '/') return 1;
  for (; *n; ++n)
    if (n[0] == '.' && n[1] == '.') return 1;
  return 0;
}
static FILE *open_files[16];
int f_open(const char *name, int write) {
  int i;
  struct stat st;
  if (outside(name)) return 0;
  if (!write && (stat(name, &st) || S_ISDIR(st.st_mode))) return 0;
  for (i = 1; i < 16 && open_files[i]; ++i) {}
  if (i == 16 || !(open_files[i] = fopen(name, write ? "wb" : "rb"))) return 0;
  return i;
}
int f_read(int f, void *p, int n) { return (int)fread(p, 1, (size_t)n, open_files[f]); }
int f_write(int f, const void *p, int n) { return (int)fwrite(p, 1, (size_t)n, open_files[f]); }
int f_seek(int f, int at) { return !fseek(open_files[f], at, SEEK_SET); }
int f_size(int f) {
  const long at = ftell(open_files[f]);
  long n;
  fseek(open_files[f], 0, SEEK_END);
  n = ftell(open_files[f]);
  fseek(open_files[f], at, SEEK_SET);
  return (int)n;
}
void f_close(int f) {
  fclose(open_files[f]);
  open_files[f] = 0;
}
int f_delete(const char *name) { return !outside(name) && !remove(name); }
int f_rename(const char *from, const char *to) { return !outside(from) && !outside(to) && !rename(from, to); }
void f_here(char *path) { *path = 0; }
int f_list(const char *path, struct Dirent *e, int max) {
  DIR *d = outside(path) ? 0 : opendir(*path ? path : ".");
  struct dirent *x;
  int n = 0;
  if (!d) return -1;
  while (n < max && (x = readdir(d))) {
    char full[600];
    struct stat st;
    if (x->d_name[0] == '.') continue;
    snprintf(full, sizeof(full), "%s/%s", *path ? path : ".", x->d_name);
    if (stat(full, &st)) continue;
    snprintf(e[n].name, sizeof(e[n].name), "%.100s", x->d_name);
    e[n].dir = S_ISDIR(st.st_mode);
    e[n++].size = (int)st.st_size;
  }
  closedir(d);
  return n;
}
static u8 *clip;
static int clip_n;
void clip_write(const void *p, int n) {
  mem_put(clip);
  clip = mem_get((u32)n);
  memcpy(clip, p, (size_t)(clip_n = n));
}
void *clip_read(int *n) {
  void *p = clip_n ? mem_get((u32)clip_n) : 0;
  if (p) memcpy(p, clip, (size_t)clip_n);
  *n = clip_n;
  return p;
}

int font_list(struct FontInfo *f, int max) {
  (void)max;
  strcpy(f[0].name, "test");
  f[0].size = 8;
  return 1;
}
int font_open(const char *name, int size) { return (void)name, (void)size, 1; }
int font_height(void) { return 8; }
int font_base(void) { return 6; }
int font_depth(void) { return 1; }
int font_glyph(int c, int plane, struct Glyph *g) {
  (void)plane;
  g->bits = host_font[c & 127];
  g->mod = 1;
  g->bit = 0;
  g->w = g->adv = 8;
  g->kern = 0;
  return 1;
}
const char *font_error(void) { return ""; }
void c2p64(const u8 *from, u8 *const *planes, int depth, int units) { /* plainly, to compare with */
  int i, k, b;
  for (i = 0; i < units * 4; ++i)
    for (k = 0; k < depth; ++k) {
      int v = 0;
      for (b = 0; b < 8; ++b) v = v << 1 | (from[i * 8 + b] >> k & 1);
      planes[k][i] = (u8)v;
    }
}
void p2c64(const u8 *const *planes, u8 *to, int units) {
  int i, k;
  for (i = 0; i < units * 32; ++i)
    for (k = to[i] = 0; k < 8; ++k) to[i] |= (u8)((planes[k][i >> 3] >> (7 - (i & 7)) & 1) << k);
}

/* ---- sound: what would be heard is kept ---- */

s16 *heard;
int nheard, room_heard, audio_trouble;
int audio_open(void) { return !audio_trouble; }
int audio_free(void) { return 1; }
void audio_put(const s16 *p) {
  if (nheard + AUDIO_BLOCK > room_heard) {
    room_heard = room_heard * 2 + AUDIO_BLOCK * 64;
    heard = realloc(heard, (size_t)room_heard * 4);
  }
  memcpy(heard + nheard * 2, p, AUDIO_BLOCK * 4);
  nheard += AUDIO_BLOCK;
}
void audio_stop(void) {}
void audio_close(void) {}

/* ---- ARexx: what scripts would send is given to rexx_do directly ---- */

#include "rexx.h"
int port_open(const char *name) { return (void)name, 0; }
void port_close(void) {}
int port_get(char *line, int room) { return (void)line, (void)room, 0; }
void port_reply(int rc, const char *result) { (void)rc, (void)result; }
const char *port_start(const char *script) { return (void)script, "There is no ARexx here."; }
int port_ended(int *rc, int *why) { return (void)rc, (void)why, 0; }
const char *port_name(void) { return ""; }
void sys_front(int front) { (void)front; }
