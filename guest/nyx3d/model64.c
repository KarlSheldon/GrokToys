/* For the tests on other machines: what the loops in fast64.S do, with 64 bits at once. */
#include "n3d.h"

int rects_hit64(const u32 (*r)[2], int n, u32 hi, u32 lo, u16 *out);
void blur_row64(const u32 (*f)[2], u32 (*to)[2], int n, int step, int shift, int ahead);

int rects_hit64(const u32 (*r)[2], int n, u32 hi, u32 lo, u16 *out) { /* as the 68060-64 does it */
  const u64 p = (u64)hi << 32 | lo, m = 0x8000800080008000ull;
  int i, k = 0;
  for (i = 0; i < n; ++i)
    if (((p - ((u64)r[i][0] << 32 | r[i][1])) & m) == m) out[k++] = (u16)i;
  return k;
}
void blur_row64(const u32 (*f)[2], u32 (*to)[2], int n, int step, int shift, int ahead) {
  int i, k, c;
  for (i = 0; i < n; ++i)
    for (c = 0; c < 4; ++c) {
      u32 s = (u32)(1 << shift) / 2, *o = &to[i * step][c / 2];
      for (k = i - ((1 << shift) - ahead) + 0; k < i + ahead; ++k) s += f[CLAMP(k, 0, n - 1) * step][c / 2] >> (c & 1 ? 0 : 16) & 0xFFFF;
      *o = (*o & (c & 1 ? 0xFFFF0000 : 0xFFFF)) | (s >> shift) << (c & 1 ? 0 : 16);
    }
}
