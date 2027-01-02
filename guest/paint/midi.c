/* Scores: MIDI files and IFF SMUS, and the synthesizer that plays them. Two waves for each instrument, one bright and
 * one dull, go over into each other while the note fades. Percussion is made from swept tones and noise. */
#include "sound.h"

#define ID(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

/* ---- what happens when ---- */

struct Event { u32 at; u8 op, ch, a, b; }; /* at: first in ticks, then in samples. op: as in MIDI, or 0xFF with the tempo in the next one */
struct Score { struct Event *e; int n, room, bad; };
#define TEMPO 0xFF
#define TEMPO2 0xFE
#define NCH 20 /* 9: percussion */

static void event(struct Score *s, u32 at, int op, int ch, int a, int b) {
  struct Event *e;
  if (s->bad) return;
  if (s->n == s->room) {
    const int more = s->room ? s->room * 2 : 2048;
    struct Event *const p = mem_get((u32)more * sizeof(*p));
    if (!p) {
      s->bad = 1;
      return;
    }
    if (s->n) copy_mem(p, s->e, (u32)s->n * sizeof(*p));
    mem_put(s->e);
    s->e = p, s->room = more;
  }
  e = &s->e[s->n++];
  e->at = at, e->op = (u8)op, e->ch = (u8)ch, e->a = (u8)a, e->b = (u8)b;
}
static int in_order(struct Score *s) { /* by time; what comes at the same time stays as it was */
  struct Event *from = s->e, *to = mem_get((u32)MAX(s->n, 1) * sizeof(*to)), *t;
  int w, i;
  if (!to) return 0;
  for (w = 1; w < s->n; w *= 2) {
    for (i = 0; i < s->n; i += w * 2) {
      int a = i, b = MIN(i + w, s->n), k = i;
      const int ae = b, be = MIN(i + w * 2, s->n);
      while (a < ae || b < be) to[k++] = b >= be || (a < ae && from[a].at <= from[b].at) ? from[a++] : from[b++];
    }
    t = from, from = to, to = t;
  }
  s->e = from;
  mem_put(to);
  return 1;
}

/* ---- instruments ---- */

enum { W_PIANO, W_BELL, W_ORGAN, W_PLUCK, W_BASS, W_SAW, W_REED, W_FLUTE, W_SQUARE, W_NASAL, NWAVES };
static const u8 parts[NWAVES][2][12] = { /* how much there is of each harmonic: bright, dull */
    {{100, 60, 38, 30, 16, 12, 9, 6, 4, 3, 2, 2}, {100, 22, 8, 3, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{100, 0, 0, 55, 0, 0, 0, 0, 0, 30, 0, 0}, {100, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{100, 75, 50, 55, 0, 35, 0, 30, 0, 0, 0, 0}, {100, 75, 50, 55, 0, 35, 0, 30, 0, 0, 0, 0}},
    {{100, 70, 55, 40, 32, 25, 18, 14, 10, 8, 6, 4}, {100, 35, 14, 7, 3, 0, 0, 0, 0, 0, 0, 0}},
    {{100, 80, 45, 30, 16, 10, 6, 3, 0, 0, 0, 0}, {100, 40, 12, 4, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{100, 50, 33, 25, 20, 17, 14, 12, 11, 10, 9, 8}, {100, 45, 25, 14, 8, 4, 2, 0, 0, 0, 0, 0}},
    {{100, 8, 60, 8, 38, 8, 20, 6, 12, 4, 7, 2}, {100, 4, 40, 3, 18, 2, 6, 0, 0, 0, 0, 0}},
    {{100, 22, 10, 4, 2, 0, 0, 0, 0, 0, 0, 0}, {100, 10, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{100, 0, 33, 0, 20, 0, 14, 0, 11, 0, 9, 0}, {100, 0, 28, 0, 12, 0, 5, 0, 0, 0, 0, 0}},
    {{70, 90, 100, 80, 60, 45, 30, 22, 16, 11, 8, 5}, {100, 70, 50, 30, 18, 10, 5, 0, 0, 0, 0, 0}}};
struct Patch { u8 wave; u16 attack, decay; u8 keep; u16 fade; u8 bright; u16 dull; u8 shake, wide, loud; };
/* milliseconds to the top and to a third; what stays, percent; milliseconds to silence; how bright at first, and how long; vibrato; detuned copy; percent */
static const struct Patch family[16] = {
    {W_PIANO, 2, 1400, 0, 180, 100, 500, 0, 0, 100}, {W_BELL, 1, 900, 0, 400, 100, 300, 0, 0, 90}, {W_ORGAN, 8, 1000, 100, 60, 100, 1000, 0, 0, 62}, {W_PLUCK, 2, 900, 0, 140, 100, 350, 0, 0, 95},
    {W_BASS, 3, 1100, 15, 90, 100, 300, 0, 0, 115}, {W_SAW, 90, 1000, 90, 200, 70, 9000, 6, 0, 62}, {W_SAW, 120, 1000, 92, 280, 60, 9000, 3, 7, 52}, {W_NASAL, 40, 700, 85, 110, 90, 1500, 3, 0, 66},
    {W_REED, 35, 800, 88, 90, 90, 4000, 5, 0, 66}, {W_FLUTE, 45, 900, 90, 110, 100, 4000, 7, 0, 84}, {W_SQUARE, 5, 900, 85, 90, 100, 2500, 4, 0, 55}, {W_SAW, 300, 1500, 92, 600, 30, 9000, 2, 9, 50},
    {W_BELL, 120, 2000, 60, 800, 60, 1500, 4, 8, 60}, {W_PLUCK, 2, 700, 0, 140, 100, 250, 2, 0, 90}, {W_BELL, 1, 350, 0, 200, 100, 150, 0, 0, 95}, {W_FLUTE, 200, 1500, 70, 500, 50, 2000, 12, 9, 50}};
static const struct { u8 first, last; struct Patch p; } special[] = { /* those that are not like their family */
    {6, 7, {W_NASAL, 1, 700, 0, 90, 100, 500, 0, 0, 80}}, {4, 5, {W_BELL, 2, 1300, 0, 180, 45, 400, 2, 5, 95}}, {14, 14, {W_BELL, 1, 2500, 0, 1200, 80, 1200, 0, 3, 95}}, {19, 19, {W_ORGAN, 60, 1000, 100, 250, 100, 1000, 0, 4, 58}}, {29, 31, {W_SAW, 4, 3500, 70, 120, 100, 9000, 3, 5, 60}},
    {38, 39, {W_SAW, 2, 500, 35, 70, 100, 200, 0, 4, 85}}, {45, 45, {W_PLUCK, 2, 220, 0, 90, 80, 120, 0, 0, 95}}, {46, 46, {W_PLUCK, 2, 1100, 0, 350, 60, 400, 0, 0, 95}}, {47, 47, {W_BASS, 2, 600, 0, 400, 40, 200, 0, 0, 120}},
    {52, 54, {W_FLUTE, 110, 1000, 92, 280, 100, 9000, 6, 8, 66}}, {55, 55, {W_SAW, 2, 250, 0, 200, 100, 200, 0, 9, 85}}, {71, 71, {W_REED, 35, 900, 90, 90, 60, 6000, 2, 0, 74}}, {81, 81, {W_SAW, 5, 900, 85, 90, 100, 4000, 4, 4, 55}}};

#define WAVE_BITS 10
#define WAVE (1 << WAVE_BITS)
#define SHADES 16
static s16 *waves[NWAVES]; /* made when needed: SHADES * WAVE, from dull to bright, so that nothing must be mixed for each sample */

static int make_wave(int w) {
  int k, i, h;
  static int sum[2][WAVE];
  s16 *to;
  if (waves[w]) return 1;
  to = waves[w] = mem_get(SHADES * WAVE * 2);
  if (!to) return 0;
  for (k = 0; k < 2; ++k) {
    int top = 1;
    for (i = 0; i < WAVE; ++i) sum[k][i] = (int)sin1(i * 3600 / WAVE);
    for (i = 0; i < WAVE; ++i) to[i] = (s16)(sum[k][i] >> 2); /* for now: the sine */
    for (i = 0; i < WAVE; ++i) {
      int v = 0;
      for (h = 0; h < 12 && parts[w][k][h] + (h < 11 ? parts[w][k][h + 1] : 0) + (h < 10 ? parts[w][k][h + 2] : 0); ++h) v += to[(i * (h + 1)) & (WAVE - 1)] * parts[w][k][h] >> 5;
      sum[k][i] = v;
      if (v > top) top = v;
      if (v < -top) top = -v;
    }
    top = top / 2048 + 1;
    for (i = 0; i < WAVE; ++i) sum[k][i] = sum[k][i] * 8 / top; /* about half of what there is room for */
  }
  for (k = 0; k < SHADES; ++k)
    for (i = 0; i < WAVE; ++i) *to++ = (s16)(sum[1][i] + (sum[0][i] - sum[1][i]) * k / (SHADES - 1));
  return 1;
}

/* ---- percussion ---- */

struct Drum { u16 from, to, sweep, tone; u8 body, noise, high; u16 hiss; }; /* Hz at first and later, ms between; ms of the tone; percent of both; 1: only the high part of the noise; ms of the noise */
enum { D_KICK, D_SNARE, D_STICK, D_CLAP, D_TOM, D_HAT, D_OPEN, D_CRASH, D_RIDE, D_COW, D_TAMB, D_CONGA, D_SHAKE, D_WOOD, D_TRI, NDRUMS };
static const struct Drum drums[NDRUMS] = {{170, 48, 40, 220, 100, 8, 0, 8}, {230, 170, 30, 110, 55, 70, 0, 150}, {1700, 1500, 10, 25, 60, 30, 1, 12}, {0, 0, 1, 1, 0, 100, 1, 130}, {190, 110, 90, 260, 100, 10, 0, 20},
                                          {0, 0, 1, 1, 0, 70, 2, 35}, {0, 0, 1, 1, 0, 70, 2, 260}, {0, 0, 1, 1, 0, 90, 1, 900}, {5200, 5200, 1, 300, 14, 45, 2, 420}, {800, 800, 1, 160, 80, 5, 1, 10},
                                          {6200, 6200, 1, 120, 18, 60, 2, 130}, {330, 250, 30, 150, 95, 10, 0, 10}, {0, 0, 1, 1, 0, 45, 2, 60}, {1100, 1000, 8, 55, 100, 8, 1, 8}, {4200, 4200, 1, 700, 45, 5, 2, 20}};
static s16 *drum_pcm[NDRUMS];
static int drum_len[NDRUMS];

static int drum_make(int w) {
  const struct Drum *const d = &drums[w];
  const int n = (MAX(d->tone, d->hiss) * 5) * (SOUND_RATE / 100) / 10;
  int i, k, j, low = 0, env = 65536, hz = d->from * 256;
  u32 at = 0, r = 12345;
  const int f1 = 65536000 / (MAX(d->tone, 1) * (SOUND_RATE / 16)), f2 = 65536000 / (MAX(d->hiss, 1) * (SOUND_RATE / 16)); /* how much it fades in 16 samples */
  const int sweep = 65536 / MAX(d->sweep * (SOUND_RATE / 16) / 1000, 1), filter = d->high == 2 ? 1 : 2;
  s16 *const to = drum_pcm[w] ? drum_pcm[w] : mem_get((u32)n * 2 + 32);
  s16 *wave, *p;
  if (drum_pcm[w]) return 1;
  wave = to ? mem_get(1024 * 2) : 0;
  if (!wave) return mem_put(to), 0;
  for (i = 0; i < 1024 && d->body; ++i) wave[i] = (s16)MIN(sin1(i * 3600 >> 10), 32767);
  for (i = n, p = to; d->body && i > 0 && env > 200; i -= 16, p += 16) { /* the tone */
    const int loud = (env >> 4) * d->body / 100 + 1;
    const u32 step = (u32)(hz >> 4) * 12173u; /* 2^32 / 22050 / 16 */
    for (k = 0; k < 16; ++k) p[k] = (s16)(wave[at >> 22] * loud >> 12), at += step;
    hz -= ((hz - d->to * 256) >> 4) * MIN(sweep, 65535) >> 12;
    env -= (env >> 4) * (f1 >> 2) >> 10;
  }
  for (i = n, j = 0, p = to, env = 65536; i > 0 && env > 200; i -= 16, j += 16, p += 16) { /* the noise */
    int loud = (env >> 4) * d->noise / 100;
    if (w == D_CLAP && j < SOUND_RATE / 30 && j % (SOUND_RATE / 90) > SOUND_RATE / 180) loud >>= 3; /* three hands */
    for (k = 0; k < 16; ++k) {
      int x;
      r = r * 1664525u + 1013904223u;
      x = ((int)r >> 17) - low;
      low += x >> filter;
      x = d->high ? x : low * 2;
      x = p[k] + (x * loud >> 12);
      p[k] = (s16)CLAMP(x, -32768, 32767);
    }
    env -= (env >> 4) * (f2 >> 2) >> 10;
  }
  mem_put(wave);
  for (i = n; i > 100 && ABS(to[i - 1]) < 90; --i) {} /* what nobody hears would keep a voice busy */
  drum_pcm[w] = to, drum_len[w] = i;
  return 1;
}
static int drum_of(int key, int *pitch, int *pan) { /* pitch: 65536 is as it was made */
  static const u8 kind[47] = {D_KICK, D_KICK, D_STICK, D_SNARE, D_CLAP, D_SNARE, D_TOM, D_HAT, D_TOM, D_HAT, D_TOM, D_OPEN, D_TOM, D_TOM, D_CRASH, D_TOM, D_RIDE, D_CRASH, D_RIDE, D_TAMB, D_CRASH, D_COW, D_CRASH, D_COW, D_RIDE,
                              D_CONGA, D_CONGA, D_CONGA, D_CONGA, D_CONGA, D_TOM, D_TOM, D_COW, D_COW, D_SHAKE, D_SHAKE, D_STICK, D_STICK, D_SHAKE, D_SHAKE, D_WOOD, D_WOOD, D_WOOD, D_STICK, D_CONGA, D_TRI, D_TRI};
  static const u8 up[47] = {8, 10, 10, 10, 10, 11, 5, 10, 6, 9, 7, 10, 8, 10, 10, 12, 10, 9, 13, 10, 12, 10, 8, 6, 9, 18, 14, 12, 10, 8, 15, 12, 14, 10, 10, 8, 12, 8, 10, 7, 20, 12, 9, 6, 5, 10, 10}; /* tenths */
  const int i = CLAMP(key, 35, 81) - 35;
  *pitch = up[i] * 6554;
  *pan = kind[i] == D_TOM ? 30 + (key - 41) * 7 : kind[i] == D_HAT || kind[i] == D_OPEN ? 84 : kind[i] == D_RIDE ? 40 : kind[i] == D_CRASH ? (key & 1 ? 46 : 82) : 64;
  return kind[i];
}

/* ---- the synthesizer ---- */

struct Voice {
  const s16 *wave;
  const s16 *pcm; /* percussion */
  const struct Patch *p;
  int n, ch, key, held, off, drum;
  u32 at, at2, step, step2, age;
  int level, top, gain; /* 0..65536: envelope; of the whole */
  int shine, vl, vr, pitch, rising, shake;
};
#define NVOICES 48
#define BLOCK 64
struct Channel { int prog, vol, expr, pan, bend, range, sustain, wheel, rpn; };
struct Synth { struct Voice v[NVOICES]; struct Channel c[NCH]; u32 age; };

static u32 step_of(int pitch) { /* pitch: in 1/256 of a half tone, 69 * 256 is 440 Hz; a turn is 2^32 */
  static const u16 half[13] = {32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858, 65535};
  int oct, k, f;
  u32 v;
  pitch = CLAMP(pitch, 0, 135 * 256) + 3 * 256; /* whole octaves from an A on */
  oct = pitch / 3072, pitch -= oct * 3072;
  k = pitch >> 8, f = pitch & 255;
  v = 41848u * (half[k] + (u32)((half[k + 1] - half[k]) * f >> 8)) >> 4; /* 440 Hz and up */
  return oct >= 6 ? v << (oct - 6) : v >> (6 - oct);
}
static void note_off(struct Synth *s, int ch, int key) {
  int i;
  for (i = 0; i < NVOICES; ++i) {
    struct Voice *const v = &s->v[i];
    if (v->level && v->ch == ch && v->key == key && !v->off && !v->pcm) {
      if (s->c[ch].sustain) v->held = 1;
      else v->off = 1;
    }
  }
}
static void note_on(struct Synth *s, int ch, int key, int velocity) {
  const struct Channel *const c = &s->c[ch];
  struct Voice *v = 0;
  int i, pan = c->pan, gain;
  u32 least = 0xFFFFFFFFu;
  for (i = 0; i < NVOICES; ++i) { /* a free one, or the one that is missed the least */
    const struct Voice *const o = &s->v[i];
    const u32 worth = !o->level ? 0 : (u32)(o->level >> 4) * (u32)(o->gain >> 6) / (o->off ? 4 : 1) + (o->age == s->age ? 1u << 20 : 0) + 1;
    if (worth < least) least = worth, v = &s->v[i];
  }
  if (ch != 9) note_off(s, ch, key);
  {
    static const struct Voice none;
    *v = none;
  }
  v->ch = ch, v->key = key, v->age = ++s->age;
  gain = (velocity + 16) * (velocity + 16) * 3; /* to 61347 */
  if (ch == 9) {
    int pitch;
    v->drum = drum_of(key, &pitch, &pan);
    if (!drum_make(v->drum)) return;
    if (v->drum == D_HAT || v->drum == D_OPEN)
      for (i = 0; i < NVOICES; ++i)
        if (s->v[i].pcm && s->v[i].drum == D_OPEN) s->v[i].off = 1;
    v->pcm = drum_pcm[v->drum], v->n = drum_len[v->drum], v->step = (u32)pitch;
    v->level = v->top = 65536;
    pan = CLAMP(pan + c->pan - 64, 0, 127);
  } else {
    const struct Patch *p = &family[c->prog >> 3];
    for (i = 0; i < COUNT(special); ++i)
      if (c->prog >= special[i].first && c->prog <= special[i].last) p = &special[i].p;
    v->p = p;
    if (!make_wave(p->wave)) return;
    v->wave = waves[p->wave];
    v->top = 65536, v->level = 1, v->rising = 1;
    v->shine = p->bright * 65536 / 100 * (64 + velocity) / 191;
    if (key > 76) v->shine = v->shine * MAX(112 - key, 0) / 36; /* too high for all the harmonics */
    gain = gain * p->loud / 100;
    if (key < 48) gain = gain * (100 + (48 - key)) / 100;
  }
  v->gain = gain;
  v->vl = sin1((127 - pan) * 900 / 127) >> 2, v->vr = sin1(pan * 900 / 127) >> 2; /* 0..4096 */
}
static int part_of(int ms) { return 65536 * BLOCK / SOUND_RATE * 1000 / MAX(ms, 4); } /* of the way for each block, 65536 is all */

static int synth_block(struct Synth *s, int *to, int n) { /* returns how many voices there are */
  int i, k, busy = 0;
  for (k = 0; k < n * 2; ++k) to[k] = 0;
  for (i = 0; i < NVOICES; ++i) {
    struct Voice *const v = &s->v[i];
    const struct Channel *const c = &s->c[v->ch];
    int was, now, l, r, dl, dr, loud;
    if (!v->level) continue;
    ++busy;
    was = v->level;
    /* the envelope */
    if (v->pcm) {
      if (v->off) v->level -= MIN(v->level, 9000);
    } else if (v->off) {
      v->level -= (v->level >> 8) * (MIN(part_of(v->p->fade) * 3, 65536) >> 4) >> 4;
      if (v->level < 450) v->level = 0;
    } else if (v->rising) {
      v->level += part_of(v->p->attack);
      if (v->level >= 65536) v->level = 65536, v->rising = 0;
    } else {
      const int rest = v->p->keep * 655, ms = v->p->decay * (v->key < 60 ? 100 + (60 - v->key) * 2 : MAX(100 - (v->key - 60) * 2, 20)) / 100;
      v->level -= ((v->level - rest) >> 8) * (part_of(ms) >> 2) >> 6;
      if (v->level < 450) v->level = 0;
    }
    v->shake += BLOCK;
    loud = (v->gain >> 4) * (c->vol * c->expr >> 2) >> 12; /* to 3776 */
    was = (was >> 4) * loud >> 12, now = (v->level >> 4) * loud >> 12;
    l = was * v->vl, r = was * v->vr, dl = (now * v->vl - l) / BLOCK * 16, dr = (now * v->vr - r) / BLOCK * 16; /* l, r to 2^24 */
    if (v->pcm) {
      u32 at = v->at, part = v->at2;
      const u32 step = v->step;
      for (k = 0; k < n; k += 16, l += dl, r += dr) {
        const int a = l >> 13, b = r >> 13;
        int *t = to + k * 2, *const e = to + MIN(k + 16, n) * 2;
        if (at + 64 >= (u32)v->n) {
          v->level = 0;
          break;
        }
        while (t < e) {
          const int x = v->pcm[at] >> 1;
          part += step, at += part >> 16, part &= 0xFFFF;
          *t++ += x * a, *t++ += x * b;
        }
      }
      v->at = at, v->at2 = part;
    } else {
      int pitch = v->key * 256 + (c->bend * c->range >> 5), deep = v->p->shake + c->wheel / 6;
      const s16 *wave;
      u32 at = v->at, at2 = v->at2, step, step2;
      if (deep && v->shake > SOUND_RATE / 5) pitch += sin1((int)((u32)(v->shake - SOUND_RATE / 5) / 4 * 11 % 3600)) * deep >> 13; /* five or six in a second */
      if (pitch != v->pitch) v->pitch = pitch, v->step = step_of(pitch), v->step2 = step_of(pitch + v->p->wide * 3);
      step = v->step, step2 = v->step2;
      v->shine -= (v->shine >> 8) * (part_of(v->p->dull) >> 2) >> 6;
      wave = v->wave + CLAMP((v->shine * (SHADES - 1) + 32768) >> 16, 0, SHADES - 1) * WAVE;
      for (k = 0; k < n; k += 16, l += dl, r += dr) {
        const int a = l >> 14, b = r >> 14;
        int *t = to + k * 2, *const e = to + MIN(k + 16, n) * 2;
        if (v->p->wide) /* a second one beside it */
          while (t < e) {
            const int x = wave[at >> (32 - WAVE_BITS)], y = wave[at2 >> (32 - WAVE_BITS)], both = x + y;
            at += step, at2 += step2;
            *t++ += (both + x * 2) * a >> 1, *t++ += (both + y * 2) * b >> 1;
          }
        else
          while (t < e) {
            const int x = wave[at >> (32 - WAVE_BITS)] * 2;
            at += step;
            *t++ += x * a, *t++ += x * b;
          }
      }
      v->at = at, v->at2 = at2;
    }
  }
  return busy;
}
static void control(struct Synth *s, struct Channel *c, int ch, int a, int b) {
  int i;
  switch (a) {
    case 1: c->wheel = b; break;
    case 6:
      if (c->rpn == 0) c->range = CLAMP(b, 0, 24);
      break;
    case 7: c->vol = b; break;
    case 10: c->pan = b; break;
    case 11: c->expr = b; break;
    case 64:
      c->sustain = b >= 64;
      for (i = 0; i < NVOICES && !c->sustain; ++i)
        if (s->v[i].ch == ch && s->v[i].held) s->v[i].off = 1;
      break;
    case 98:
    case 99: c->rpn = -1; break;
    case 100: c->rpn = (c->rpn & ~127) | b; break;
    case 101: c->rpn = (c->rpn < 0 ? 0 : c->rpn & 127) | b << 7; break;
    case 120:
    case 123:
      for (i = 0; i < NVOICES; ++i)
        if (s->v[i].ch == ch) s->v[i].off = 1;
      break;
    case 121: c->wheel = 0, c->expr = 127, c->sustain = 0, c->bend = 0; break;
    default: break;
  }
}
/* The events are in order, in samples. */
static const char *play(struct Score *sc, int most, s16 **pcm, int *len, int *all) {
  static int mix[BLOCK * 2];
  struct Synth *const s = mem_get(sizeof(*s));
  const int end = sc->n ? (int)MIN(sc->e[sc->n - 1].at, 400000000u) : 0;
  const int n = MIN(end + SOUND_RATE * 3, most);
  s16 *to = mem_get((u32)n * 4 + BLOCK * 4);
  int at = 0, k = 0, i, top = 1, busy = 1;
  const char *e = 0;
  if (!s || !to) {
    mem_put(s);
    mem_put(to);
    return no_memory;
  }
  for (i = 0; i < NCH; ++i) s->c[i].vol = 100, s->c[i].expr = 127, s->c[i].pan = 64, s->c[i].range = 2, s->c[i].rpn = -1;
  while (at < n && (at <= end || busy)) {
    for (; k < sc->n && (int)sc->e[k].at <= at; ++k) {
      const struct Event *const v = &sc->e[k];
      struct Channel *const c = &s->c[v->ch % NCH];
      if (v->op == 0x90 && v->b) note_on(s, v->ch, v->a, v->b);
      else if (v->op == 0x80 || v->op == 0x90) note_off(s, v->ch, v->a);
      else if (v->op == 0xB0) control(s, c, v->ch, v->a, v->b);
      else if (v->op == 0xC0) c->prog = v->a & 127;
      else if (v->op == 0xE0) c->bend = (v->a | v->b << 7) - 8192; /* 32 for each 1/256 of the half tone, with the range in half tones */
    }
    i = MIN(BLOCK, n - at);
    busy = synth_block(s, mix, i);
    {
      const int *from = mix, *const last = mix + i * 2;
      s16 *out = to + at * 2;
      while (from < last) {
        int v = *from++ >> 12;
        if (v != (s16)v) v = v < 0 ? -32768 : 32767;
        *out++ = (s16)v;
        if (v > top) top = v;
      }
    }
    at += BLOCK;
    if (progress && !(at & 0x3FFF) && !progress("Music", at / SOUND_RATE, n / SOUND_RATE)) {
      e = "Stopped.";
      break;
    }
  }
  at = MIN(at, n);
  if (top < 28000) { /* as loud as it goes, within reason */
    const int up = MIN(28000 * 64 / top, 64 * 8);
    for (i = 0; i < at * 2; ++i) {
      const int v = to[i] * up >> 6;
      to[i] = (s16)(v < -32768 ? -32768 : v); /* not measured, as it is about the same */
    }
  }
  mem_put(s);
  for (i = 0; i < NWAVES; ++i) mem_put(waves[i]), waves[i] = 0;
  for (i = 0; i < NDRUMS; ++i) mem_put(drum_pcm[i]), drum_pcm[i] = 0;
  if (!e && at < 1) e = "There is no music in this file.";
  if (e) {
    mem_put(to);
    return e;
  }
  *pcm = to, *len = at, *all = at < most || !busy;
  return 0;
}

/* ---- MIDI files ---- */

static u32 number(const u8 **p, const u8 *end) { /* of variable length */
  u32 v = 0;
  int i;
  for (i = 0; i < 4 && *p < end; ++i) {
    const u8 b = *(*p)++;
    v = v << 7 | (b & 127);
    if (!(b & 128)) break;
  }
  return v;
}
static void track(struct Score *s, const u8 *p, const u8 *end, u32 *last) {
  u32 at = 0;
  int status = 0;
  while (p < end && !s->bad) {
    int op, a, b = 0;
    at += number(&p, end);
    if (p >= end || at > 0x7FFFFFFF) break;
    if (*p & 128) status = *p++;
    if (status == 0xFF) {
      const int what = p < end ? *p++ : 0x2F;
      const u32 n = number(&p, end);
      if (what == 0x2F || n > (u32)(end - p)) break;
      if (what == 0x51 && n == 3) event(s, at, TEMPO, 0, p[0], p[1]), event(s, at, TEMPO2, 0, p[2], 0);
      p += n, status = 0;
      continue;
    }
    if (status == 0xF0 || status == 0xF7) {
      const u32 n = number(&p, end);
      if (n > (u32)(end - p)) break;
      p += n, status = 0;
      continue;
    }
    op = status & 0xF0;
    if (op < 0x80 || op == 0xF0) break; /* not as it should be: the rest is no use */
    if (p >= end) break;
    a = *p++ & 127;
    if (op != 0xC0 && op != 0xD0) {
      if (p >= end) break;
      b = *p++ & 127;
    }
    if (op != 0xA0 && op != 0xD0) event(s, at, op, status & 15, a, b);
  }
  *last = MAX(*last, at);
}
const char *midi_pcm(const u8 *d, int n, int most, s16 **pcm, int *len, int *all) {
  struct Score s = {0, 0, 0, 0};
  const u8 *p = d + 8, *const end = d + n;
  int division, i, high = 0;
  float per; /* samples for a tick */
  u32 last = 0, t0 = 0;
  float at0 = 0;
  const char *e = 0;
  if (n < 22 || r32(d) != ID('M', 'T', 'h', 'd') || r32(d + 4) < 6 || r32(d + 4) > (u32)n - 8) return "The MIDI file is damaged.";
  division = (int)r16(d + 12);
  p += r32(d + 4);
  while (end - p >= 8 && !s.bad) {
    const u32 m = MIN(r32(p + 4), (u32)(end - p - 8));
    if (r32(p) == ID('M', 'T', 'r', 'k')) track(&s, p + 8, p + 8 + m, &last);
    p += 8 + m;
  }
  if (!s.bad && !in_order(&s)) s.bad = 1;
  if (s.bad) e = no_memory;
  else if (!division) e = "The MIDI file is damaged.";
  else {
    if (division & 0x8000) per = (float)SOUND_RATE / (float)((256 - (division >> 8)) * MAX(division & 255, 1));
    else per = (float)SOUND_RATE * 0.5f / (float)division; /* 120 in a minute */
    for (i = 0; i < s.n; ++i) {
      struct Event *const v = &s.e[i];
      const float here = at0 + (float)(v->at - t0) * per;
      if (v->op == TEMPO) high = v->a << 16 | v->b << 8;
      if (v->op == TEMPO2 && !(division & 0x8000)) at0 = here, t0 = v->at, per = (float)(high | v->a) * ((float)SOUND_RATE * 1e-6f) / (float)division;
      v->at = here < 4e8f ? (u32)here : 400000000u;
    }
    e = s.n ? play(&s, most, pcm, len, all) : "There is no music in this file.";
  }
  mem_put(s.e);
  return e;
}

/* ---- IFF SMUS ---- */

static int guess(const char *name) { /* the instrument is a file somewhere; here it is known by its name */
  static const struct { const char *in; u8 prog; } known[] = {{"piano", 0}, {"clav", 7}, {"harpsi", 6}, {"organ", 16}, {"guit", 25}, {"banjo", 105}, {"bass", 33}, {"tuba", 58}, {"violin", 40}, {"cello", 42}, {"string", 48}, {"choir", 52}, {"voice", 53}, {"vox", 54}, {"trump", 56},
                                                              {"trom", 57}, {"horn", 60}, {"brass", 61}, {"sax", 65}, {"oboe", 68}, {"bassoon", 70}, {"clar", 71}, {"flute", 73}, {"pipe", 75}, {"whist", 78}, {"marim", 12}, {"xylo", 13}, {"vib", 11}, {"bell", 14}, {"glock", 9},
                                                              {"harp", 46}, {"koto", 107}, {"sitar", 104}, {"synth", 81}, {"lead", 80}, {"pad", 89}, {"drum", 128}, {"snare", 128 + 38}, {"kick", 128 + 36}, {"hat", 128 + 42}, {"cymb", 128 + 49}, {"tom", 128 + 45}, {"clap", 128 + 39}};
  int i, k, j;
  for (i = 0; i < COUNT(known); ++i)
    for (k = 0; name[k]; ++k) {
      for (j = 0; known[i].in[j] && (name[k + j] | 32) == known[i].in[j]; ++j) {}
      if (!known[i].in[j]) return known[i].prog;
    }
  return 0;
}
const char *smus_pcm(const u8 *d, int n, const char *name, int most, s16 **pcm, int *len, int *all) {
  struct Score s = {0, 0, 0, 0};
  int at = 12, tracks = 0, loud = 127, i;
  u8 prog[256];
  float per = (float)SOUND_RATE * 60 / (120 * 192); /* samples for a tick: 192 in a quarter */
  const char *e;
  (void)name;
  for (i = 0; i < 256; ++i) prog[i] = 0;
  while (at + 8 <= n && !s.bad) {
    const u32 id = r32(d + at), m = MIN(r32(d + at + 4), (u32)(n - at - 8));
    const u8 *const p = d + at + 8;
    if (id == ID('S', 'H', 'D', 'R') && m >= 4) {
      if (r16(p)) per = (float)SOUND_RATE * 60 * 128 / ((float)r16(p) * 192);
      loud = MIN(p[2], 127);
    } else if (id == ID('I', 'N', 'S', '1') && m >= 4) {
      char w[40];
      for (i = 0; i < 39 && i < (int)m - 4 && p[4 + i]; ++i) w[i] = (char)p[4 + i];
      w[i] = 0;
      prog[p[0]] = p[1] == 1 ? p[3] & 127 : (u8)guess(w); /* type 1: a MIDI instrument */
    } else if (id == ID('T', 'R', 'A', 'K') && tracks < NCH - 1) {
      const int own = tracks < 9 ? tracks : tracks + 1;
      int ch = own, drum = 0, volume = 110;
      u32 now = 0, k;
      ++tracks;
      event(&s, 0, 0xB0, own, 7, loud);
      event(&s, 0, 0xC0, own, prog[tracks - 1] & 127, 0);
      for (k = 0; k + 1 < m; k += 2) {
        const int what = p[k], v = p[k + 1];
        if (what <= 128) { /* a note, or a rest */
          static const u8 tuplet[4][2] = {{1, 1}, {2, 3}, {4, 5}, {6, 7}};
          int t = (768 >> (v & 7)) * (v & 8 ? 3 : 2) / 2;
          t = t * tuplet[v >> 4 & 3][0] / tuplet[v >> 4 & 3][1];
          if (what < 128) {
            const int key = drum > 128 ? drum - 128 : what;
            event(&s, now, 0x90, ch, key, volume);
            event(&s, now + (u32)(v & 0x40 ? t : MAX(t - t / 12, 1)), 0x80, ch, key, 0);
          }
          if (!(v & 0x80)) now += (u32)t; /* else the next one begins together with it */
        } else if (what == 129) {
          drum = prog[v] >= 128 ? prog[v] : 0, ch = drum ? 9 : own;
          if (!drum) event(&s, now, 0xC0, own, prog[v], 0);
        } else if (what == 132) volume = MIN(v, 127);
        else if (what == 134) event(&s, now, 0xC0, own, v & 127, 0);
        else if (what == 255) break;
      }
    }
    at += 8 + (int)(m + (m & 1));
  }
  if (!s.bad && !in_order(&s)) s.bad = 1;
  for (i = 0; i < s.n && !s.bad; ++i) s.e[i].at = (u32)MIN((float)s.e[i].at * per, 4e8f);
  e = s.bad ? no_memory : s.n > tracks * 2 ? play(&s, most, pcm, len, all) : "There is no music in this file.";
  mem_put(s.e);
  return e;
}
