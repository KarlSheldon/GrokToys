/* Numbers, vectors, matrices, noise. Nothing here needs more of the FPU than the 68040 has. */
#include "n3d.h"

const struct M same = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
u32 seed3 = 1;

float frnd(void) {
  seed3 = seed3 * 1103515245 + 12345;
  return (float)(seed3 >> 8 & 0xFFFFFF) * (1.0f / 16777216.0f);
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
int whole(float v) {
  int i;
  if (!(v > -2e9f && v < 2e9f)) return 0;
  i = (int)v;
  return i - ((float)i > v);
}

/* ---- functions ---- */

float fsin(float a) {
  float t = a * (1 / (2 * PI)), s;
  t -= (float)whole(t); /* turns, 0..1 */
  if (t > 0.5f) t -= 1;
  if (t > 0.25f) t = 0.5f - t;
  else if (t < -0.25f) t = -0.5f - t;
  a = t * (2 * PI);
  s = a * a;
  return a * (1 + s * (-1.0f / 6 + s * (1.0f / 120 + s * (-1.0f / 5040 + s * (1.0f / 362880 - s * (1.0f / 39916800))))));
}
float fcos(float a) { return fsin(a + PI / 2); }
static float atan01(float x) { /* -1..1 */
  const int far = fabs1(x) > 0.4142f;
  float s, r;
  const float y = !far ? x : x > 0 ? (x - 1) / (x + 1) : (x + 1) / (1 - x);
  s = y * y;
  r = y * (1 + s * (-1.0f / 3 + s * (1.0f / 5 + s * (-1.0f / 7 + s * (1.0f / 9 - s * (1.0f / 13))))));
  return !far ? r : x > 0 ? r + PI / 4 : r - PI / 4;
}
float fatan2(float y, float x) {
  if (x == 0 && y == 0) return 0;
  if (fabs1(y) > fabs1(x)) return (y > 0 ? PI / 2 : -PI / 2) - atan01(x / y);
  return atan01(y / x) + (x > 0 ? 0 : y >= 0 ? PI : -PI);
}
float facos(float v) {
  v = clampf(v, -1, 1);
  return fatan2(root(1 - v * v), v);
}
float fexp(float x) {
  union { float f; u32 i; } u;
  int k;
  float r;
  if (x < -80) return 0;
  if (x > 80) x = 80;
  k = whole(x * 1.44269504f + 0.5f);
  r = x - (float)k * 0.69314718f;
  u.i = (u32)(k + 127) << 23;
  return u.f * (1 + r * (1 + r * (0.5f + r * (1.0f / 6 + r * (1.0f / 24 + r * (1.0f / 120))))));
}
float flog(float x) {
  union { float f; u32 i; } u;
  int k;
  float s, t;
  if (x < 1e-30f) return -69;
  u.f = x;
  k = (int)(u.i >> 23) - 127;
  u.i = (u.i & 0x7FFFFF) | 127u << 23;
  if (u.f > 1.41421356f) u.f *= 0.5f, ++k;
  t = (u.f - 1) / (u.f + 1);
  s = t * t;
  return (float)k * 0.69314718f + 2 * t * (1 + s * (1.0f / 3 + s * (1.0f / 5 + s * (1.0f / 7 + s * (1.0f / 9)))));
}
float fpow(float b, float e) { return b <= 0 ? 0 : fexp(flog(b) * e); }

/* ---- vectors ---- */

struct V unit(struct V a) {
  const float l = vlen(a);
  return l > 1e-20f ? vmul(a, 1 / l) : v3(0, 0, 1);
}
struct V aside(struct V a) {
  return unit(fabs1(a.x) < fabs1(a.y) && fabs1(a.x) < fabs1(a.z) ? vcross(a, v3(1, 0, 0)) : fabs1(a.y) < fabs1(a.z) ? vcross(a, v3(0, 1, 0)) : vcross(a, v3(0, 0, 1)));
}

struct M mmul(const struct M *a, const struct M *b) {
  struct M r;
  int i, j;
  for (i = 0; i < 3; ++i)
    for (j = 0; j < 4; ++j) r.a[i][j] = a->a[i][0] * b->a[0][j] + a->a[i][1] * b->a[1][j] + a->a[i][2] * b->a[2][j] + (j == 3 ? a->a[i][3] : 0);
  return r;
}
int minv(const struct M *m, struct M *out) {
  const struct V x = v3(m->a[0][0], m->a[1][0], m->a[2][0]), y = v3(m->a[0][1], m->a[1][1], m->a[2][1]), z = v3(m->a[0][2], m->a[1][2], m->a[2][2]);
  const struct V o = v3(m->a[0][3], m->a[1][3], m->a[2][3]), yz = vcross(y, z), zx = vcross(z, x), xy = vcross(x, y);
  const float det = vdot(x, yz), size = vlen(x) * vlen(y) * vlen(z);
  float k;
  if (!(fabs1(det) > 1e-30f) || fabs1(det) < size * 1e-7f) {
    *out = same;
    return 0;
  }
  k = 1 / det;
  out->a[0][0] = yz.x * k, out->a[0][1] = yz.y * k, out->a[0][2] = yz.z * k, out->a[0][3] = -vdot(yz, o) * k;
  out->a[1][0] = zx.x * k, out->a[1][1] = zx.y * k, out->a[1][2] = zx.z * k, out->a[1][3] = -vdot(zx, o) * k;
  out->a[2][0] = xy.x * k, out->a[2][1] = xy.y * k, out->a[2][2] = xy.z * k, out->a[2][3] = -vdot(xy, o) * k;
  return 1;
}
struct M maxes(struct V o, struct V x, struct V y, struct V z) {
  const struct M r = {{{x.x, y.x, z.x, o.x}, {x.y, y.y, z.y, o.y}, {x.z, y.z, z.z, o.z}}};
  return r;
}
struct M mmove(struct V by) { return maxes(by, v3(1, 0, 0), v3(0, 1, 0), v3(0, 0, 1)); }
static struct M around(struct V about, struct M m) { /* the point stays where it is */
  const struct V p = vsub(about, turn(&m, about));
  m.a[0][3] = p.x, m.a[1][3] = p.y, m.a[2][3] = p.z;
  return m;
}
struct M mscale(struct V about, struct V by) { return around(about, maxes(v3(0, 0, 0), v3(by.x, 0, 0), v3(0, by.y, 0), v3(0, 0, by.z))); }
struct M mturn(struct V about, struct V axis, float angle) {
  const struct V u = unit(axis);
  const float s = fsin(angle), c = fcos(angle), k = 1 - c;
  return around(about, maxes(v3(0, 0, 0), v3(u.x * u.x * k + c, u.y * u.x * k + u.z * s, u.z * u.x * k - u.y * s), v3(u.x * u.y * k - u.z * s, u.y * u.y * k + c, u.z * u.y * k + u.x * s),
                            v3(u.x * u.z * k + u.y * s, u.y * u.z * k - u.x * s, u.z * u.z * k + c)));
}
struct M mswing(struct V from, struct V to) {
  const struct V a = unit(from), b = unit(to), c = vcross(a, b);
  const float l = vlen(c), d = vdot(a, b);
  if (l < 1e-6f) return d > 0 ? same : mturn(v3(0, 0, 0), aside(a), PI);
  return mturn(v3(0, 0, 0), c, fatan2(l, d));
}

/* ---- noise ---- */

static u32 hash3(int x, int y, int z) {
  u32 h = (u32)x * 0x8DA6B343u ^ (u32)y * 0xD8163841u ^ (u32)z * 0xCB1AB31Fu;
  h ^= h >> 13;
  h *= 0x5BD1E995u;
  return h ^ h >> 15;
}
float noise3(struct V p) {
  const int x = whole(p.x), y = whole(p.y), z = whole(p.z);
  float fx = p.x - (float)x, fy = p.y - (float)y, fz = p.z - (float)z, v[8];
  int i;
  fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy), fz = fz * fz * (3 - 2 * fz);
  for (i = 0; i < 8; ++i) v[i] = (float)(hash3(x + (i & 1), y + (i >> 1 & 1), z + (i >> 2)) & 0xFFFF);
  for (i = 0; i < 4; ++i) v[i] = v[i * 2] + (v[i * 2 + 1] - v[i * 2]) * fx;
  v[0] += (v[1] - v[0]) * fy, v[2] += (v[3] - v[2]) * fy;
  return (v[0] + (v[2] - v[0]) * fz) * (1.0f / 65535);
}
float clouds(struct V p, int octaves) {
  float sum = 0, k = 0.5f, all = 0;
  while (octaves-- > 0) {
    sum += noise3(p) * k;
    all += k;
    k *= 0.5f;
    p = vadd(vmul(p, 2), v3(17.3f, 5.1f, 9.7f));
  }
  return all > 0 ? sum / all : 0;
}

/* ---- text ---- */

char *str_float(char *to, float v, int digits) {
  int i, k = 1, n;
  float f;
  if (!(v > -1e9f && v < 1e9f)) v = 0;
  for (i = 0; i < digits; ++i) k *= 10;
  if (v < 0) *to++ = '-', v = -v;
  n = (int)v;
  f = (v - (float)n) * (float)k + 0.5f;
  i = (int)f;
  if (i >= k) ++n, i -= k;
  to = str_num(to, n);
  if (digits && i) {
    *to++ = '.';
    for (k /= 10; k && i; k /= 10) *to++ = (char)('0' + i / k), i %= k;
  }
  *to = 0;
  return to;
}
float str_float_val(const char *s) {
  float v = 0, k = 1;
  int neg = 0, dot = 0, e = 0, en = 0;
  while (*s == ' ') ++s;
  if (*s == '-' || *s == '+') neg = *s++ == '-';
  for (; (*s >= '0' && *s <= '9') || (!dot && (*s == '.' || *s == ',')); ++s) {
    if (*s == '.' || *s == ',') dot = 1;
    else if (!dot) v = v * 10 + (float)(*s - '0');
    else k *= 0.1f, v += (float)(*s - '0') * k;
  }
  if (*s == 'e' || *s == 'E') {
    ++s;
    if (*s == '-' || *s == '+') en = *s++ == '-';
    while (*s >= '0' && *s <= '9' && e < 40) e = e * 10 + *s++ - '0';
    for (; e > 0; --e) v *= en ? 0.1f : 10.0f;
  }
  return neg ? -v : v;
}
