/* Sound files, and playing. See sound.h. */
#include "sound.h"

#define ID(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))
#define FORM ID('F', 'O', 'R', 'M')
struct Sound SND = {"", 100, 1, 0, 0, 0, 0};

static const char damaged[] = "The sound file is damaged.", no_sound[] = "This is no sound file that is known:\nIFF 8SVX, 16SV, AIFF, SMUS, MIDI or WAV.";
static u32 l32(const u8 *p) { return (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0]; }
static u32 l16(const u8 *p) { return (u32)p[1] << 8 | p[0]; }

void sound_drop(struct Sound *s) {
  mem_put(s->pcm);
  s->pcm = 0, s->n = s->all = 0, *s->file = 0;
  s->volume = 100, s->start = 1, s->round = 0;
}

/* ---- samples of any format ---- */

enum { S8, U8, B16, L16, B24, L24, B32, L32, F32 };
struct Wave { const u8 *l, *r; int kind, step, n, rate; }; /* step: bytes to the next one of the same side */
static const u8 width[] = {1, 1, 2, 2, 3, 3, 4, 4, 4};

static int sample(const u8 *p, int kind) {
  switch (kind) {
    case S8: return (s8)p[0] * 256;
    case U8: return (p[0] - 128) * 256;
    case B16:
    case B24:
    case B32: return (s16)r16(p);
    case L16: return (s16)l16(p);
    case L24: return (s16)l16(p + 1);
    case L32: return (s16)l16(p + 2);
    default: { /* an IEEE number, 1.0 is the loudest */
      const u32 v = l32(p);
      const int e = (int)(v >> 23 & 255) - 127, m = (int)((v & 0x7FFFFF) | 0x800000);
      const int a = e >= 0 ? 32767 : e < -15 ? 0 : m >> (8 - e);
      return v >> 31 ? -a : a;
    }
  }
}
static const char *to_rate(const struct Wave *w, int most, s16 **pcm, int *len, int *all) {
  const u32 step = (u32)w->rate / SOUND_RATE << 16 | ((u32)w->rate % SOUND_RATE << 16) / SOUND_RATE; /* both below 65536 */
  const int whole = (int)(step >> 16);
  int n, at = 0, i;
  u32 part = 0;
  s16 *to;
  if (w->n < 1 || w->rate < 100 || w->rate > 400000) return damaged;
  { /* n = w->n / step, without 64 bits */
    const int secs = w->n / w->rate, rest = w->n % w->rate;
    if (secs > 20000) return "The sound is too long.";
    n = secs * SOUND_RATE + (int)((float)rest * (float)SOUND_RATE / (float)w->rate);
  }
  n = MAX(n, 1);
  *all = n <= most;
  n = MIN(n, most);
  *pcm = to = mem_get((u32)n * 4 + 4);
  if (!to) return no_memory;
  for (i = 0; i < n; ++i) {
    int side;
    at = MIN(at, w->n - 1);
    for (side = 0; side < 2; ++side) {
      const u8 *const p = (side ? w->r : w->l) + at * w->step;
      if (whole) { /* the mean of those that come together */
        int k, sum = 0;
        const int m = MIN(whole + ((part + (step & 0xFFFF)) >> 16 ? 1 : 0), w->n - at);
        for (k = 0; k < m; ++k) sum += sample(p + k * w->step, w->kind);
        *to++ = (s16)(sum / MAX(m, 1));
      } else {
        const int a = sample(p, w->kind), b = at + 1 < w->n ? sample(p + w->step, w->kind) : a;
        *to++ = (s16)(a + ((b - a) * (int)(part >> 2) >> 14));
      }
    }
    part += step & 0xFFFF;
    at += whole + (int)(part >> 16);
    part &= 0xFFFF;
  }
  *len = n;
  return 0;
}

/* ---- IFF and WAV ---- */

static const u8 *chunk(const u8 *d, int n, u32 id, int little, u32 *len) { /* the first one with this name; cut off at the end of the file */
  int at = 12;
  while (at + 8 <= n) {
    const u32 have = (u32)(n - at - 8), m = little ? l32(d + at + 4) : r32(d + at + 4);
    if (r32(d + at) == id) return *len = MIN(m, have), d + at + 8;
    if (m >= have) break;
    at += 8 + (int)(m + (m & 1));
  }
  return 0;
}
static int fibonacci(const u8 *s, int n, u8 *to) { /* returns how many there are */
  static const s8 by[16] = {-34, -21, -13, -8, -5, -3, -2, -1, 0, 1, 2, 3, 5, 8, 13, 21};
  int i, v;
  if (n < 3) return 0;
  v = (s8)s[1];
  for (i = 2; i < n; ++i) *to++ = (u8)(v += by[s[i] >> 4]), *to++ = (u8)(v += by[s[i] & 15]);
  return (n - 2) * 2;
}
static const char *svx(const u8 *d, int n, int wide, int most, s16 **pcm, int *len, int *all) {
  u32 m, k;
  const u8 *const h = chunk(d, n, ID('V', 'H', 'D', 'R'), 0, &m), *const b = m >= 20 && h ? chunk(d, n, ID('B', 'O', 'D', 'Y'), 0, &k) : 0;
  const u8 *const c = chunk(d, n, ID('C', 'H', 'A', 'N'), 0, &m);
  const int stereo = c && m >= 4 && r32(c) == 6;
  struct Wave w;
  u8 *z = 0;
  const char *e;
  u32 one;
  if (!h || !b || !k) return damaged;
  w.rate = (int)r16(h + 12), w.l = w.r = b, w.kind = wide ? B16 : S8, w.step = width[w.kind], w.n = (int)k / w.step;
  if (!w.rate) w.rate = 8363;
  if (h[15] == 1 && !wide) {
    const int half = stereo ? (int)k / 2 : (int)k;
    if (!(z = mem_get(k * 2 + 4))) return no_memory;
    w.n = fibonacci(b, half, z);
    w.l = w.r = z;
    if (stereo) w.r = z + w.n, fibonacci(b + half, half, z + w.n);
  } else if (h[15]) return "This packing of sound is not known.";
  else if (stereo) w.n /= 2, w.r = b + w.n * w.step;
  one = r32(h) + r32(h + 4); /* of an instrument with octaves only the highest one */
  if (h[14] > 1 && one && one < (u32)w.n) w.n = (int)one;
  e = to_rate(&w, most, pcm, len, all);
  mem_put(z);
  return e;
}
static const char *aiff(const u8 *d, int n, int most, s16 **pcm, int *len, int *all) {
  u32 m, k, skip;
  const u8 *const h = chunk(d, n, ID('C', 'O', 'M', 'M'), 0, &m), *const b = m >= 18 && h ? chunk(d, n, ID('S', 'S', 'N', 'D'), 0, &k) : 0;
  const int little = m >= 22 && h && r32(h + 18) == ID('s', 'o', 'w', 't');
  struct Wave w;
  int chans, bits, e;
  if (!h || !b || k < 8) return damaged;
  if (r32(d + 8) == ID('A', 'I', 'F', 'C') && m >= 22 && r32(h + 18) != ID('N', 'O', 'N', 'E') && !little) return "This packing of sound is not known.";
  chans = (int)r16(h), bits = (int)r16(h + 6), skip = r32(b);
  e = (int)(r16(h + 8) & 0x7FFF) - 16383; /* the rate is a number of 80 bits */
  if (chans < 1 || chans > 64 || bits < 1 || bits > 32 || skip > k - 8 || e < 0 || e > 30) return damaged;
  w.rate = (int)(r32(h + 10) >> (31 - e));
  w.kind = bits <= 8 ? S8 : bits <= 16 ? B16 : bits <= 24 ? B24 : B32;
  if (little && w.kind != S8) ++w.kind;
  w.step = width[w.kind] * chans;
  w.l = b + 8 + skip, w.r = w.l + (chans > 1 ? width[w.kind] : 0);
  w.n = (int)MIN((k - 8 - skip) / (u32)w.step, r32(h + 2));
  return to_rate(&w, most, pcm, len, all);
}
static const char *wav(const u8 *d, int n, int most, s16 **pcm, int *len, int *all) {
  u32 m, k;
  const u8 *const h = chunk(d, n, ID('f', 'm', 't', ' '), 1, &m), *const b = h && m >= 16 ? chunk(d, n, ID('d', 'a', 't', 'a'), 1, &k) : 0;
  struct Wave w;
  int chans, bits, how;
  if (!h || !b) return damaged;
  how = (int)l16(h), chans = (int)l16(h + 2), bits = (int)l16(h + 14);
  if (how == 0xFFFE && m >= 26) how = (int)l16(h + 24);
  if (how != 1 && !(how == 3 && bits == 32)) return "This packing of sound is not known.";
  if (chans < 1 || chans > 64 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return damaged;
  w.rate = (int)MIN(l32(h + 4), 1000000u);
  w.kind = how == 3 ? F32 : bits == 8 ? U8 : bits == 16 ? L16 : bits == 24 ? L24 : L32;
  w.step = width[w.kind] * chans;
  w.l = b, w.r = b + (chans > 1 ? width[w.kind] : 0), w.n = (int)k / w.step;
  return to_rate(&w, most, pcm, len, all);
}

const char *sound_take(struct Sound *s, const u8 *d, int n, int rate) {
  struct Wave w;
  s16 *pcm = 0;
  int len = 0, all;
  const char *e;
  w.l = d, w.r = d + 2, w.kind = B16, w.step = 4, w.n = n, w.rate = rate;
  e = to_rate(&w, 100000000, &pcm, &len, &all);
  if (e) return e;
  sound_drop(s);
  s->pcm = pcm, s->n = len, s->all = 1;
  return 0;
}
int is_sound(const u8 *d, int n) {
  if (n < 12) return 0;
  if (r32(d) == ID('M', 'T', 'h', 'd')) return 1;
  if (r32(d) == ID('R', 'I', 'F', 'F')) return r32(d + 8) == ID('W', 'A', 'V', 'E') || r32(d + 8) == ID('R', 'M', 'I', 'D');
  return r32(d) == FORM && (r32(d + 8) == ID('8', 'S', 'V', 'X') || r32(d + 8) == ID('1', '6', 'S', 'V') || r32(d + 8) == ID('A', 'I', 'F', 'F') || r32(d + 8) == ID('A', 'I', 'F', 'C') || r32(d + 8) == ID('S', 'M', 'U', 'S'));
}
const char *sound_read(struct Sound *s, int most) {
  s16 *pcm = 0;
  int n, len = 0, all = 0;
  u8 *const d = file_read(s->file, &n);
  const char *e;
  u32 m;
  if (!d) return "The sound file cannot be read.";
  most = CLAMP(most, 1, 100000000);
  if (!is_sound(d, n)) e = no_sound;
  else if (*d == 'M') e = midi_pcm(d, n, most, &pcm, &len, &all);
  else if (*d == 'R' && d[8] == 'R') {
    const u8 *const b = chunk(d, n, ID('d', 'a', 't', 'a'), 1, &m);
    e = b ? midi_pcm(b, (int)m, most, &pcm, &len, &all) : damaged;
  } else if (*d == 'R') e = wav(d, n, most, &pcm, &len, &all);
  else if (d[8] == 'A') e = aiff(d, n, most, &pcm, &len, &all);
  else if (d[8] == 'S') e = smus_pcm(d, n, s->file, most, &pcm, &len, &all);
  else e = svx(d, n, d[8] == '1', most, &pcm, &len, &all);
  mem_put(d);
  if (e) {
    mem_put(pcm);
    return e;
  }
  mem_put(s->pcm);
  s->pcm = pcm, s->n = len, s->all = all;
  return 0;
}

s16 *sound_fit(struct Sound *s, int skip, int n, int delay) {
  s16 *to;
  int i, at, loud = CLAMP(s->volume, 0, 400) * 256 / 100;
  if (!HAS_SOUND(s) || n < 1) return 0;
  if (*s->file && (!s->pcm || (!s->all && s->n < skip + n - delay)) && sound_read(s, skip + n - delay) && !s->pcm) return 0;
  if (!s->pcm || s->n < 1 || !(to = mem_get((u32)n * 4))) return 0;
  at = skip - delay;
  i = at < 0 ? MIN(-at, n) : 0;
  at = MAX(at, 0);
  if (s->round) at %= s->n;
  for (; i < n; ++i, ++at) {
    int l, r;
    if (at >= s->n) {
      if (!s->round) break;
      at = 0;
    }
    l = s->pcm[at * 2] * loud >> 8, r = s->pcm[at * 2 + 1] * loud >> 8;
    to[i * 2] = (s16)CLAMP(l, -32768, 32767), to[i * 2 + 1] = (s16)CLAMP(r, -32768, 32767);
  }
  return to;
}

/* ---- playing ---- */

static struct { const s16 *pcm; int n, at, step, round, on, tried, over, from, fed; u32 part, began; } F;

static void feed_block(void) {
  static s16 b[AUDIO_BLOCK * 2];
  int i;
  if (F.step == 65536)
    for (i = 0; i < AUDIO_BLOCK; ++i) {
      if (F.at >= F.n) {
        if (F.round) F.at = 0;
        else F.over = 1;
      }
      if (F.over) b[i * 2] = b[i * 2 + 1] = 0;
      else b[i * 2] = F.pcm[F.at * 2], b[i * 2 + 1] = F.pcm[F.at * 2 + 1], ++F.at;
    }
  else
    for (i = 0; i < AUDIO_BLOCK; ++i) {
      const int next = F.part + (u32)(F.step & 0xFFFF) > 0xFFFF;
      if (F.at >= F.n || F.at < 0) {
        if (F.round) F.at = F.at < 0 ? F.at + F.n : F.at - F.n, F.at = CLAMP(F.at, 0, F.n - 1);
        else F.over = 1;
      }
      if (F.over) b[i * 2] = b[i * 2 + 1] = 0;
      else b[i * 2] = F.pcm[F.at * 2], b[i * 2 + 1] = F.pcm[F.at * 2 + 1];
      F.part = (F.part + (u32)(F.step & 0xFFFF)) & 0xFFFF;
      F.at += (F.step >> 16) + next;
    }
  audio_put(b);
}
void feed(void) {
  int n;
  if (!F.on) return;
  n = audio_free();
  if (n == AUDIO_BLOCKS && F.fed && F.step) F.at = feed_place() * (F.n > 0); /* nothing is left: that was too late, so go on where it should be */
  for (; n > 0; --n) feed_block(), F.fed = 1;
}
void feed_start(const s16 *pcm, int n, int at, int step, int round) {
  feed_stop();
  if (n < 1 || !pcm) return;
  if (!F.tried) F.tried = audio_open() ? 1 : 2;
  if (F.tried != 1) return;
  F.pcm = pcm, F.n = n, F.at = F.from = CLAMP(at, 0, n - 1), F.step = step, F.round = round, F.part = 0, F.over = F.fed = 0;
  F.on = 1;
  F.began = sys_ticks();
  feed();
}
void feed_stop(void) {
  if (F.on) audio_stop();
  F.on = 0;
}
void feed_end(void) {
  feed_stop();
  if (F.tried == 1) audio_close();
  F.tried = 0;
}
int feed_place(void) {
  float at;
  int k;
  if (!F.on) return -1;
  at = (float)(int)(sys_ticks() - F.began) * (float)SOUND_RATE / (float)sys_hz() * ((float)F.step / 65536.0f);
  k = F.from + (int)at;
  if (F.round) k %= F.n, k += k < 0 ? F.n : 0;
  return CLAMP(k, 0, F.n);
}
int feed_step(void) { return F.on ? F.step : 0; }
