/* Patterns for the colours and the relief of materials, beyond the plain ones in mat.c.
 *
 * All of them work in the space of the mapping, already multiplied by the number for the size of the
 * pattern. Some go through the whole solid, as in wood or stone; cloth, tiles and the like are flat and
 * need two numbers, which come from the mapping, or from the side that the surface shows (see flat_at). */
#include "n3d.h"

static float part_of(float v) { return v - (float)whole(v); }
static float step1(float v, float from, float to) { return clampf((v - from) / (to - from), 0, 1); }
static u32 dice(int x, int y, int z) { /* the same for the same place */
  u32 h = (u32)x * 0x9E3779B1u ^ (u32)y * 0x85EBCA77u ^ (u32)z * 0xC2B2AE3Du;
  h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
  return h;
}
static float luck(u32 h) { return (float)(h & 1023) * (1.0f / 1023); }

static u32 cells(struct V p, float *near1, float *near2) { /* distances to the two nearest of points that are spread out by chance */
  const int x = whole(p.x - 0.5f), y = whole(p.y - 0.5f), z = whole(p.z - 0.5f);
  float a = 9, b = 9;
  u32 which = 0;
  int i;
  for (i = 0; i < 8; ++i) {
    const int cx = x + (i & 1), cy = y + (i >> 1 & 1), cz = z + (i >> 2);
    const u32 h = dice(cx, cy, cz);
    const float dx = (float)cx + 0.15f + luck(h) * 0.7f - p.x, dy = (float)cy + 0.15f + luck(h >> 10) * 0.7f - p.y, dz = (float)cz + 0.15f + luck(h >> 20) * 0.7f - p.z;
    const float d = dx * dx + dy * dy + dz * dz;
    if (d < a) b = a, a = d, which = h;
    else if (d < b) b = d;
  }
  *near1 = root(a), *near2 = root(b);
  return which;
}
static float fibres(struct V p) { /* long in x */
  return noise3(v3(p.x * 0.5f, p.y * 9, p.z * 9)) * 0.6f + noise3(v3(p.x * 1.3f, p.y * 27, p.z * 27)) * 0.4f;
}
static float board(float u, float v, float length, float *grain, float *tone) { /* how far from its edge */
  const int row = whole(v);
  const float x = (u + luck(dice(row, 7, 3)) * length) / length;
  const int k = whole(x);
  const float fx = part_of(x) * length, fy = part_of(v);
  const u32 h = dice(k, row, 11);
  *tone = luck(h);
  *grain = fibres(v3(u * 1.5f + luck(h >> 10) * 20, fy * 0.9f, (float)(h >> 20 & 15)));
  return MIN(MIN(fx, length - fx), MIN(fy, 1 - fy));
}
static float block(float u, float v, float *grain, float *tone) { /* squares of four strips, lying and standing in turn */
  const int x = whole(u), y = whole(v);
  float fx = part_of(u), fy = part_of(v), f;
  u32 h;
  if ((x + y) & 1) f = fx, fx = fy, fy = f;
  f = part_of(fy * 4);
  h = dice(x, y, whole(fy * 4));
  *tone = luck(h), *grain = fibres(v3(fx * 1.5f + luck(h >> 10) * 20, f * 0.5f, 0));
  return MIN(MIN(fx, 1 - fx), MIN(f, 1 - f) * 0.25f);
}
static float hexagon(float u, float v, u32 *which) { /* from the edge: 0 .. 0.5. which: 0..2, never the same as that of a neighbour */
  const float s = 1.7320508f;
  const float ax = (float)whole(u) + 0.5f, ay = ((float)whole(v / s) + 0.5f) * s, bx = (float)whole(u + 0.5f), by = (float)whole(v / s + 0.5f) * s;
  float dx = u - ax, dy = v - ay, ex = u - bx, ey = v - by, d;
  const int second = ex * ex + ey * ey < dx * dx + dy * dy;
  if (second) dx = ex, dy = ey;
  {
    const int row = second ? 2 * whole(v / s + 0.5f) : 2 * whole(v / s) + 1, k = (second ? whole(u + 0.5f) : whole(u)) - whole((second ? v / s + 0.5f : v / s)) - row;
    *which = (u32)((k % 3 + 3) % 3);
  }
  dx = fabs1(dx), dy = fabs1(dy);
  d = dx * 0.5f + dy * (s * 0.5f);
  return 0.5f - MAX(d, dx);
}
static float scale(float u, float v, float *tone) { /* 0 at its root .. 1 at its edge */
  const int row = whole(v * 2);
  int i;
  for (i = 0; i < 2; ++i) { /* the row below lies on top */
    const int r = row + i;
    const float x = u + (r & 1 ? 0.5f : 0), dx = part_of(x) - 0.5f, dy = v * 2 - (float)(r + 1);
    const float d = root(dx * dx * 4 + dy * dy);
    if (d < 1) return *tone = luck(dice(whole(x), r, 1)), d;
  }
  return *tone = 0.5f, 1;
}
static float thread(float u, float v, int *over) { /* 1 on its back, 0 at its sides */
  const float fx = part_of(u) - 0.5f, fy = part_of(v) - 0.5f;
  *over = (whole(u) + whole(v)) & 1;
  return *over ? 1 - fy * fy * 3 - fx * fx * 0.9f : 1 - fx * fx * 3 - fy * fy * 0.9f;
}
static float wall(float u, float v) { /* from the edge of a brick */
  const int row = whole(v * 2);
  const float fx = part_of(u + (row & 1 ? 0.5f : 0)), fy = part_of(v * 2);
  return MIN(MIN(fx, 1 - fx) * 2, MIN(fy, 1 - fy)) * 0.5f;
}

int patt_flat(int kind, int bumps) { /* needs u and v */
  if (bumps) return kind >= HB_WEAVE;
  return (kind >= HC_PLAID && kind <= HC_DOTS) || kind == HC_BRICK;
}
void flat_at(int map, int side, struct V p, float *u, float *v) {
  switch (map) {
    case MAP_FLAT: *u = p.x * 0.5f + 0.5f, *v = p.y * 0.5f + 0.5f; break;
    case MAP_TUBE: *u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, *v = p.z; break;
    case MAP_BALL: *u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, *v = facos(p.z / MAX(vlen(p), 1e-9f)) * (-1 / PI) + 1; break;
    case MAP_DISC: *u = fatan2(p.x, p.y) * (0.5f / PI) + 0.5f, *v = root(p.x * p.x + p.y * p.y); break;
    default: *u = side == 0 ? p.z : p.x, *v = side == 1 ? p.z : p.y; /* from the side that it shows */
  }
}

/* How much of the second colour there is, and of the third, which lies over it. p, u, v: times the size of the pattern; b: the other number */
float patt_colour(int kind, struct V p, float u, float v, float b, float *third) {
  float f, g, t;
  u32 h;
  int i;
  *third = 0;
  switch (kind) {
    case HC_BRICK: return wall(u, v) < 0.03f ? 1 : 0;
    case HC_GRANITE:
      f = noise3(vmul(p, 3)) * 0.35f + noise3(vadd(vmul(p, 9), v3(3.1f, 8.7f, 1.9f))) * 0.65f;
      *third = step1(noise3(vadd(vmul(p, 7), v3(41.3f, 0, 7.7f))), 0.66f, 0.72f);
      return step1(f, 0.74f - 0.5f * b, 0.84f - 0.5f * b);
    case HC_VEINS: {
      const struct V q = vadd(p, v3(clouds(vmul(p, 1.3f), 3) * 1.5f, noise3(vadd(p, v3(9, 2, 5))) * 0.8f, 0));
      f = fabs1(noise3(q) - 0.5f) * 2, g = fabs1(noise3(vadd(vmul(q, 2.3f), v3(5.5f, 1.5f, 8.5f))) - 0.5f) * 2;
      *third = 0.7f * (1 - step1(g, 0, b * 0.5f));
      f = 1 - step1(f, 0, b);
      return f * f;
    }
    case HC_CRACKS: cells(p, &f, &g); return 1 - step1(g - f, 0, MAX(b, 1e-3f));
    case HC_CELLS:
      h = cells(p, &f, &g);
      *third = luck(h) * b;
      return clampf(f * f * 1.7f, 0, 1);
    case HC_MOSAIC:
      h = cells(p, &f, &g);
      *third = g - f < b ? 1 : 0;
      return luck(h);
    case HC_STRATA:
      f = p.y + b * 2 * (clouds(vmul(p, 0.7f), 3) - 0.5f);
      *third = step1(noise3(v3(9.5f, f * 5, 3.5f)), 0.62f, 0.72f);
      return step1(noise3(v3(0.5f, f * 2.3f, 0.5f)) * 0.8f + noise3(v3(4.5f, f * 11, 2.5f)) * 0.2f, 0.3f, 0.7f);
    case HC_RUST:
      f = step1(clouds(p, 5), 0.95f - b, 1.07f - b);
      *third = f * step1(clouds(vadd(vmul(p, 3), v3(7, 3, 1)), 3), 0.5f, 0.68f);
      return f;
    case HC_GRAIN: return clampf(0.5f + (fibres(p) - 0.5f) * 3 * b, 0, 1);
    case HC_STRIPES: return part_of(p.x) < b ? 1 : 0;
    case HC_ZEBRA:
      f = fsin((p.y + clouds(vmul(p, 0.8f), 3) * 2.2f) * PI * 2);
      return step1(f, 0.4f - b, 0.6f - b);
    case HC_LEOPARD:
      cells(p, &f, &g);
      t = 0.24f + 0.16f * noise3(vmul(p, 3));
      *third = f < t - 0.02f ? 1 : 0;
      return f < t + b * 0.5f && noise3(vmul(p, 2.3f)) > 0.3f ? 1 : 0;
    case HC_PLAID:
      for (i = 0, f = g = 0; i < 2; ++i) {
        t = part_of(i ? v : u);
        if (t > 0.1f && t < 0.42f) f += 0.5f;
        if ((t > 0.24f && t < 0.27f) || (t > 0.68f && t < 0.72f)) g += 0.5f;
      }
      t = part_of((u + v) * 24) < 0.5f ? 0.85f : 1; /* the twill */
      *third = g * b * t;
      return f * t;
    case HC_WEAVE: {
      f = thread(u, v, &i);
      *third = i ? 0 : 0.85f * f;
      return (1 - f) * b;
    }
    case HC_PLANKS:
    case HC_PARQUET:
      f = kind == HC_PLANKS ? board(u, v, 5, &g, &t) : block(u, v, &g, &t);
      *third = 1 - step1(f, 0.008f, 0.03f);
      return clampf(t * b + (g - 0.35f) * 1.2f, 0, 1);
    case HC_TILES:
      f = part_of(u), g = part_of(v);
      *third = (whole(u) + whole(v)) & 1 ? 1 : 0;
      if (MIN(MIN(f, 1 - f), MIN(g, 1 - g)) < b * 0.5f) return *third = 0, 1;
      return 0;
    case HC_HEX:
      f = hexagon(u, v, &h);
      if (f < b * 0.5f) return 1;
      *third = h == 0;
      return 0;
    case HC_SCALES:
      f = scale(u, v, &g);
      *third = g * b;
      return f * f * f;
    case HC_DOTS:
      f = part_of(u) - 0.5f, g = part_of(v) - 0.5f;
      return f * f + g * g < b * b ? 1 : 0;
    case HC_CAMO:
      *third = step1(clouds(vadd(vmul(p, 1.1f), v3(31, 7, 13)), 3), 0.55f, 0.57f);
      return step1(clouds(p, 3), 0.5f, 0.52f);
    case HC_STARS:
      h = cells(p, &f, &g);
      *third = 0.6f * step1(clouds(vmul(p, 0.12f), 4), 0.5f, 0.8f);
      if (f < b * luck(h >> 5)) return *third = 0, 1;
      return 0;
    case HC_FLAMES:
      f = clouds(v3(p.x * 2, p.y * 0.8f, p.z * 2), 4) * 2 - 1 + b - p.y * 0.35f;
      *third = step1(f, 0.3f, 0.75f);
      return step1(f, -0.2f, 0.35f);
    case HC_SAND:
      *third = step1(noise3(vadd(vmul(p, 23), v3(5, 1, 9))), 0.74f, 0.8f);
      return noise3(vmul(p, 17)) * b;
    default: return 0;
  }
}

/* The height, 0..1. a: of the colours, for HB_PATTERN */
float patt_height(int kind, const struct Mat *m, struct V p, float u, float v) {
  float f, g, t;
  u32 h;
  int i;
  switch (kind) {
    case HB_PATTERN: f = patt_colour(m->col, p, u, v, m->cb, &g); return 1 - MAX(f, m->col == HC_PLANKS || m->col == HC_PARQUET || m->col == HC_MOSAIC ? g * 2 : 0) * 0.5f;
    case HB_BRICK: return step1(wall(u, v), 0.01f, 0.05f) + noise3(vmul(p, 9)) * m->bb * 0.3f;
    case HB_GRAIN: return fibres(p) * 0.12f;
    case HB_LUMPS: return clouds(p, 4);
    case HB_CELLS: cells(p, &f, &g); return 1 - clampf(f * f * 1.5f, 0, 1);
    case HB_CRACKS: cells(p, &f, &g); return step1(g - f, 0, MAX(m->bb, 0.02f));
    case HB_HAMMER: cells(p, &f, &g); return clampf(f * f, 0, 1);
    case HB_RIPPLES: return 0.16f * fsin((p.x + (clouds(vmul(p, 0.6f), 2) - 0.5f) * m->bb * 4) * PI * 2);
    case HB_RIBS: return fabs1(fsin(p.x * PI)) * 0.5f;
    case HB_WEAVE: return thread(u, v, &i) * 0.5f;
    case HB_PLANKS: f = board(u, v, 5, &g, &t); return step1(f, 0, 0.05f) * 0.4f + g * 0.06f;
    case HB_PARQUET: f = block(u, v, &g, &t); return step1(f, 0, 0.03f) * 0.2f + g * 0.04f;
    case HB_TILES: f = part_of(u), g = part_of(v); return step1(MIN(MIN(f, 1 - f), MIN(g, 1 - g)), m->bb * 0.25f, m->bb * 0.75f) * 0.3f;
    case HB_HEX: return step1(hexagon(u, v, &h), m->bb * 0.25f, m->bb * 0.75f) * 0.3f;
    case HB_SCALES: f = scale(u, v, &g); return f * f * 0.4f;
    default: return 0;
  }
}
float patt_fine(int kind, int bumps) { /* how small its details are, compared with its size */
  if (bumps) return kind == HB_GRAIN ? 12 : kind == HB_PATTERN ? 6 : 3;
  return kind == HC_SAND ? 20 : kind == HC_GRAIN || kind == HC_GRANITE ? 9 : kind == HC_WEAVE ? 2 : 0;
}
