/* Nyx3D: a modelling, animation and ray tracing program for the Amiga 4000 with the AAA/Nyx chipset, AGA and ECS.
 *
 *   vec.c     numbers, vectors, matrices, noise
 *   scene.c   the tree of objects, what each kind looks like, changes, undo
 *   build.c   freeforms and fractals, and everything as triangles
 *   motion.c  methods: what moves and bends the objects
 *   mat.c     materials, textures, mappings
 *   patt.c    patterns: stone, cloth, boards, tiles, ...
 *   library.c the materials that come with the program
 *   trace.c   the ray tracer
 *   render.c  whole pictures: antialiasing, effects, the quick solid view
 *   disk.c    scene files, OBJ, 3DS, DXF
 *   form3.c   models of other programs: STL, PLY, DXF, VRML, glTF, LightWave, Imagine, Videoscape
 *   real3.c   objects of Real 3D 2
 *   view.c    view windows
 *   req3.c    requesters
 *   main3.c   tools, menus, commands
 *   fast64.S  loops for the 68060-64; the same in C is in render.c and trace.c
 * Display, files, panels and animations are shared with NyxPaint: see ../paint/paint.h.
 *
 * x goes to the right, y up, z towards the viewer of the front view. Every object has a matrix
 * from its own space to the world, so a level is only a group: what is done to it is done to
 * everything in it. Methods do not change objects. They work out the place for the current
 * time (at), from the place that the user has given (m).
 */
#ifndef N3D_H
#define N3D_H
#include "../paint/app.h"
#include "../paint/files.h"
#include "../paint/reel.h"

/* ---- numbers ---- */

struct V { float x, y, z; };
struct M { float a[3][4]; }; /* the last column is where the origin goes */
#define PI 3.14159265f
#define FAR 1e30f
#define EPS 1e-6f

static inline struct V v3(float x, float y, float z) { const struct V r = {x, y, z}; return r; }
static inline struct V vadd(struct V a, struct V b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline struct V vsub(struct V a, struct V b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline struct V vmul(struct V a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static inline struct V vmad(struct V a, struct V d, float t) { return v3(a.x + d.x * t, a.y + d.y * t, a.z + d.z * t); }
static inline float vdot(struct V a, struct V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline struct V vcross(struct V a, struct V b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline struct V vmix(struct V a, struct V b, float t) { return v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }
static inline float root(float v) { return v > 0 ? __builtin_sqrtf(v) : 0; }
static inline float vlen(struct V a) { return root(vdot(a, a)); }
static inline float fabs1(float v) { return __builtin_fabsf(v); }
static inline struct V point(const struct M *m, struct V p) {
  return v3(m->a[0][0] * p.x + m->a[0][1] * p.y + m->a[0][2] * p.z + m->a[0][3], m->a[1][0] * p.x + m->a[1][1] * p.y + m->a[1][2] * p.z + m->a[1][3],
            m->a[2][0] * p.x + m->a[2][1] * p.y + m->a[2][2] * p.z + m->a[2][3]);
}
static inline struct V turn(const struct M *m, struct V p) { /* a direction */
  return v3(m->a[0][0] * p.x + m->a[0][1] * p.y + m->a[0][2] * p.z, m->a[1][0] * p.x + m->a[1][1] * p.y + m->a[1][2] * p.z, m->a[2][0] * p.x + m->a[2][1] * p.y + m->a[2][2] * p.z);
}
static inline struct V turn_back(const struct M *m, struct V n) { /* with the matrix turned over: a normal, when m is the inverse */
  return v3(m->a[0][0] * n.x + m->a[1][0] * n.y + m->a[2][0] * n.z, m->a[0][1] * n.x + m->a[1][1] * n.y + m->a[2][1] * n.z, m->a[0][2] * n.x + m->a[1][2] * n.y + m->a[2][2] * n.z);
}
struct V unit(struct V a);      /* of length 1; (0, 0, 1) for nothing */
struct V aside(struct V a);     /* a unit vector at a right angle to it */
int whole(float v);             /* rounded down */
float clampf(float v, float lo, float hi);
float fsin(float a), fcos(float a), fatan2(float y, float x), facos(float v), fpow(float b, float e), fexp(float x), flog(float x);
static inline float *flat(struct M *m) { return (float *)(void *)m; } /* as twelve numbers in a row */
extern const struct M same;     /* changes nothing */
struct M mmul(const struct M *a, const struct M *b); /* b first */
int minv(const struct M *m, struct M *out);          /* 0: it is flat */
struct M mmove(struct V by), mscale(struct V about, struct V by), mturn(struct V about, struct V axis, float angle);
struct M maxes(struct V o, struct V x, struct V y, struct V z);
struct M mswing(struct V from, struct V to);         /* the shortest turn from one direction to another */
float noise3(struct V p);                            /* 0..1, smooth */
float clouds(struct V p, int octaves);               /* 0..1 */
char *str_float(char *to, float v, int digits);
float str_float_val(const char *s);
float frnd(void);                                    /* 0..1 */
extern u32 seed3;

/* ---- objects ---- */

enum Type {
  T_LEVEL, T_RECT, T_DISC, T_POLY, T_BOX, T_PRISM, T_PYRAMID, T_BALL, T_TUBE, T_CONE, T_HYPER, T_MESH, T_TRIS,
  T_LIGHT, T_CAMERA, T_MAP, T_CURVE, T_AXIS, T_OFFSET, T_FRAME, T_BONES, T_METHOD, T_KEY, NTYPES
};
extern const char *const type_names[NTYPES];
#define IS_SOLID(t) ((t) >= T_RECT && (t) <= T_TRIS)
#define HAS_POINTS(t) ((t) == T_POLY || (t) == T_PRISM || (t) == T_PYRAMID || (t) == T_MESH || (t) == T_TRIS || (t) == T_LIGHT || (t) == T_CAMERA || (t) == T_CURVE || (t) == T_AXIS || (t) == T_BONES)

enum { OP_NONE, OP_AND, OP_SUB }; /* of a level: group, only what all have in common, the first without the rest */
enum {
  F_HIDE = 1, F_GHOST = 2, F_BOUNDS = 4, F_INFINITE = 8, F_SMOOTH = 16, F_NOSHADOW = 32, /* not drawn, not in pictures, as a box, without end, rounded shading, throws none */
  F_CLOSED_U = 64, F_CLOSED_V = 128, F_SPLINE = 256, F_CLOSED = 64, F_MATTE = 512, F_FLARE = 1024,
  F_LOOP = 2048, F_INHERIT = 4096, F_FOLLOW = 8192, F_SUM = 16384, F_OPEN = 32768 /* methods: closed, time goes on to the next, turns along the path, adds up. F_OPEN: shown in the list */
};
enum { L_POINT, L_FAR, L_SPOT };
enum { MAP_ALL, MAP_FLAT, MAP_TUBE, MAP_BALL, MAP_DISC };
enum { ME_KEYS, ME_PATH, ME_TURN, ME_MORPH, ME_BONES, ME_SHRINK, ME_GROUND, ME_TIME, NMETHODS };
enum { IP_LINEAR, IP_SMOOTH, IP_STEP };
enum { MO_SHAPE = 1, MO_COLOUR = 2, MO_FADE = 4 }; /* what a morph changes */

struct Obj {
  struct Obj *up, *sub, *next;
  u8 type, op, kind, sel;
  u32 flags, rgb;
  int fade;                /* 0 solid .. 255 gone */
  char name[24];
  struct M m;              /* T_KEY: place, turn in degrees, size, skew, with x y z each */
  float par[8];            /* T_CONE: radius at the top. T_HYPER: the waist. T_PYRAMID: size of the top. T_LIGHT: brightness, angle of the cone, falloff.
                              T_CAMERA: zoom, roll, aperture. T_METHOD: start, end, phase, times, turns (or how to shrink), inner start and end, what to morph. T_KEY: the frame */
  int nu, nv;              /* points: nu * nv of a mesh, else nu */
  struct V *p;
  float *w;                /* for each point: T_CURVE when it is reached, 0..1; T_BONES, T_MESH the fidelity; T_BONES four limits and the friction as well */
  int ntri;
  int *tri;                /* three corners each */
  int mat;                 /* T_MAP: number of the material. T_METHOD: how between keys */
  u8 *mark;                /* points that are selected */
  /* worked out by scene_eval */
  struct M now, at, by;    /* own place after morphs; in the world; what the methods around it do */
  float npar[8];
  struct V *q;             /* points after everything, in the space of `now`; may be p */
  int q_own;
  u32 nrgb;
  int nfade;
};
#define BONE_W 6           /* numbers for each joint: fidelity, least and most angle in the plane, across it, friction */

extern struct Obj *world;  /* the level of everything */
extern struct Obj *here;   /* the level that is worked in */
extern int scene_changed;  /* counts up */

struct Obj *obj_new(int type, const char *name); /* not in the tree yet; 0: no memory */
int obj_points(struct Obj *o, int nu, int nv);   /* room for them; 0: no memory */
void obj_free(struct Obj *o);                    /* with all in it; must not be in the tree */
struct Obj *obj_copy(const struct Obj *o);
void obj_add(struct Obj *level, struct Obj *o);  /* as the last one */
void obj_after(struct Obj *before, struct Obj *o);
void obj_out(struct Obj *o);                     /* takes it from the tree */
struct Obj *obj_walk(struct Obj *o, const struct Obj *top); /* the next in the whole tree under top, or 0 */
int obj_inside(const struct Obj *o, const struct Obj *level); /* or the same */
struct Obj *obj_find(struct Obj *top, int type, const char *name); /* type -1: any. name 0: any */
struct Obj *obj_picked(struct Obj *o);           /* the next one that is selected and not below another; start with 0 */
int obj_count(void);
void obj_unpick(void);
void obj_move(struct Obj *o, const struct M *m); /* in the world: with what is in it, and with the key for the current frame */
struct V obj_cog(const struct Obj *o);           /* the pivot: of a level its own, else the middle */
int obj_bounds(const struct Obj *o, struct V *lo, struct V *hi); /* in the world now; 0: nothing to see */
void obj_bend(struct Obj *o, struct V (*f)(struct V p, const float *k), const float *k); /* changes every point */
void obj_rename(struct Obj *o, const char *name);
void scene_new(void);
struct V spline_at(const struct V *p, int n, float t, int closed, int spline); /* t: 0..1 */
float curve_time(const struct Obj *c, float t, int ip); /* 0..1 to 0..1, with the times of the knots */
struct V curve_at(const struct Obj *c, float t); /* in the space of the object */

/* the lines of an object, one after another: pen 0 goes there, 1 draws */
void obj_wires(const struct Obj *o, void (*line)(struct V p, int pen), int fine);

void undo_mark(void);      /* before a change */
int undo3(int redo);
void undo_forget(void);

/* ---- freeforms ---- */

struct Tris { int np, nt, room_p, room_t; struct V *p, *n; float (*uv)[2]; int *t; int bad; }; /* n: normals, or 0; uv: 0..1 on a mesh, or 0 */
void tris_free(struct Tris *t);
int tris_of(const struct Obj *o, struct Tris *t, int smooth); /* in its own space, any solid; 0: no memory */
struct Obj *build_lathe(const struct V *p, int n, struct V a, struct V b, int around, float angle, int spline);
struct Obj *build_sweep(const struct Obj *shape, const struct Obj *path); /* the shape goes along the path */
struct Obj *build_skin(struct Obj *const *curves, int n);                 /* through them */
struct Obj *build_mesh(struct V o, struct V u, struct V v, int nu, int nv);
struct Obj *build_torus(struct V c, struct V axis, float big, float small, int nu, int nv);
struct Obj *build_helix(struct V a, struct V b, float r, float turns, int per_turn);
struct Land { int size, seed; float height, rough, water; };
struct Tree { int seed, levels, twigs; float shrink, angle, thin, bend; };
extern struct Land land;
extern struct Tree tree;
struct Obj *build_land(struct V o, struct V u, struct V v, const struct Land *l);
struct Obj *build_tree(struct V a, struct V b, float r, const struct Tree *t, const struct Obj *leaf);
struct Obj *to_tris(const struct Obj *o);
int mesh_finer(struct Obj *o);          /* twice the points in both directions */
int mesh_curves(const struct Obj *o, struct Obj *level); /* its cross-sections */
int curve_through(struct Obj *o);       /* moves the control points so that the curve passes where they were */
int points_round(struct Obj *o, float r, int n); /* the marked corners */
enum { SH_FLAT, SH_BALL, SH_TUBE }; /* all in one direction, to the centre, to the line through the centre */
int shrink_onto(struct V *p, int n, const struct M *at, struct Obj *target, int kind, struct V dir, struct V centre); /* in the world; at: of the points */

/* ---- motion ---- */

extern int auto_key;        /* a change makes a key for the current frame */
extern int frames3, fps3;   /* of the animation */
extern float now3;          /* the current frame */
extern const char *const method_names[NMETHODS];
void scene_eval(float frame);
float method_time(const struct Obj *me, float frame); /* 0..1 */
struct M key_matrix(const float *k, struct V pivot);
void key_split(const struct M *m, struct V pivot, float *k); /* the other way; k has the angles of before */
struct Obj *method_new(struct Obj *level, int kind);
struct Obj *method_around(const struct Obj *o, int kind);    /* the first one that moves it */
struct Obj *key_at(const struct Obj *me, float frame);
struct Obj *key_add(struct Obj *me, float frame);
struct Obj *animate(struct Obj *o, int kind);                /* puts it into a level of its own with this method */
int reach(struct Obj *bones, int joint, struct V to);        /* inverse kinematics, in the world. With sub skeletons */
void bones_limits(struct Obj *b);                            /* the widest */
struct Obj *pose_at(struct Obj *me, float frame, int make);  /* ME_BONES: the skeleton for this frame */

/* ---- materials ---- */

enum { MF_COLOUR = 1, MF_BUMP = 2, MF_CLIP = 4, MF_ALONE = 8, MF_TILE = 16, MF_FLAT = 32, MF_ENV = 64, MF_SCOPE = 128, MF_MIRROR = 256, MF_BASE = 512, MF_BOX = 1024 };
/* the texture gives the colour, the bumps; its transparent colour is cut out; the ones before do not count; without end; unshaded; as a reflection; only where the texture is;
 * every second one turned over; a colour of its own instead of that of the object; bricks: as the sides lie, not as the points of a mesh */
enum { HC_NONE, HC_REPLACE, HC_CHECK, HC_WOOD, HC_MARBLE, HC_CLOUDS, HC_BRICK, HC_SPOTS, HC_FADE, HC_RINGS,
       HC_GRANITE, HC_VEINS, HC_CRACKS, HC_CELLS, HC_MOSAIC, HC_STRATA, HC_RUST, HC_GRAIN, HC_STRIPES, HC_ZEBRA, HC_LEOPARD,
       HC_PLAID, HC_WEAVE, HC_PLANKS, HC_PARQUET, HC_TILES, HC_HEX, HC_SCALES, HC_DOTS, /* these are flat */
       HC_CAMO, HC_STARS, HC_FLAMES, HC_SAND, NHC }; /* the numbers are in scene files: new ones only at the end */
enum { HB_NONE, HB_ROUGH, HB_WAVES, HB_DENTS, HB_BRICK,
       HB_PATTERN, HB_GRAIN, HB_LUMPS, HB_CELLS, HB_CRACKS, HB_HAMMER, HB_RIPPLES, HB_RIBS, HB_WEAVE, HB_PLANKS, HB_PARQUET, HB_TILES, HB_HEX, HB_SCALES, NHB };
enum { HS_NONE, HS_DEPTH, HS_ANGLE, HS_HOLES, HS_CIRCLE, NHS };
extern const char *const hc_names[NHC], *const hb_names[NHB], *const hs_names[NHS];
struct Mat {
  char name[24], file[PATH];
  u32 flags, rgb, cut;    /* rgb: the second colour, for the handlers. cut: the transparent colour */
  u32 base, rgb3;         /* its own first colour, with MF_BASE; the third one, for some of the patterns */
  int spec, shine;        /* how small the highlight is, and how bright: 0..100 */
  int mirror, clear, bend, fog; /* 0..100; refraction in hundredths; how soon a clear thing gets dim */
  int bump, glow, glow_b; /* -100..100; 0..100 */
  int edge;               /* percent of the texture in which it fades out at its sides */
  float freq_x, freq_y;
  int col, bum, sco;      /* handlers */
  float ca, cb, ba, bb, sa, sb;
  int tex;                /* of the library of pictures, or -1 */
  int used;
};
#define MAXMATS 128
#define MAT_TRY MAXMATS        /* one more, for the picture of a material that is not in the scene */
extern struct Mat mats[MAXMATS + 1];
extern int nmats, mat_now;
void mats_default(void);
int mat_add(const struct Mat *m); /* -1: full */
int mat_find(const char *name);
void mats_purge(void);      /* those without a mapping */
u32 look_of(const struct Obj *o); /* the colour that it has without light, as far as one colour can tell */

int patt_flat(int kind, int bumps);
void flat_at(int map, int side, struct V p, float *u, float *v);
float patt_colour(int kind, struct V p, float u, float v, float b, float *third);
float patt_height(int kind, const struct Mat *m, struct V p, float u, float v);
float patt_fine(int kind, int bumps);

int lib_groups(void), lib_count(int group); /* the library: groups of materials */
const char *lib_group(int group), *lib_name(int group, int i);
void lib_get(int group, int i, struct Mat *m);
int lib_find(const char *name, struct Mat *m); /* 0: there is none */
void mat_texture(struct Mat *m, const struct Mat *from); /* takes over the pattern, the colours and the relief, not the gloss */
int mat_use(const struct Mat *m);            /* its number in the scene, in which it may be already; -1: full */
const char *mats_save(const char *name), *mats_load(const char *name); /* all of the scene; adds those of a file */
const char *mat_picture(const struct Mat *m, u32 rgb, px *to, int w, int h); /* the texture as a picture that can be put side by side */

struct Tex { char file[PATH]; int w, h, levels; px *p[12]; int clip; u32 uses; };
int tex_get(const char *file, const char **trouble); /* -1: see trouble */
u32 tex_at(const struct Tex *t, float u, float v, float size); /* size: of a pixel, in parts of the texture */
void tex_drop(void);        /* all that no material uses */
extern struct Tex *texs[64];

struct Surf {               /* a point that a ray has hit */
  struct V p, n, d;         /* in the world; n towards the ray; d: the ray */
  float r, g, b;            /* 0..1 */
  float spec, shine, mirror, clear, bend, fog, glow, glow_b;
  float size;               /* how wide a pixel is there */
  float u, v;               /* on a mesh */
  int flat, gone;           /* unshaded; cut out */
};
void surf_map(struct Surf *s, const struct Obj *map, const struct M *inv, const struct Mat *m);

/* ---- pictures ---- */

enum { RM_WIRE, RM_SOLID, RM_LAMPLESS, RM_SHADOWLESS, RM_NORMAL };
enum { BG_PLAIN, BG_FADE, BG_PICTURE, BG_AROUND };
struct Render {
  int mode, w, h;           /* w, h: 0 as the display */
  int aa, limit;            /* samples in each direction where it is needed, and what counts as an edge */
  int super;                /* everywhere */
  int step;                 /* one ray for so many pixels: quick and coarse */
  int depth;                /* how often a ray goes on */
  int ambient;              /* percent */
  int back; u32 sky, ground; char backdrop[PATH]; char around[PATH];
  int fog, fog_from, fog_to; u32 fog_rgb;
  int glow, blur, flare, fields, focus, gamma; /* blur: percent, by distance. focus: uses the aperture of the camera. gamma: in tenths */
  int ax, ay;               /* shape of a pixel; 0: as the display */
};
extern struct Render R;
struct Eye { struct V o, x, y, z; float k, aperture, focus; int flat; }; /* z: where it looks. k: half the width of the picture at distance 1, or with flat: everywhere */
int eye_camera(struct Eye *e); /* 0: there is no camera */
void pixel_shape(int w, int h, int *ax, int *ay);

const char *trace_begin(struct Obj *top); /* with what is in it, as scene_eval has left it; returns what went wrong */
void trace_end(void);
int trace_prims(void);
struct Shot { float r, g, b, z, glow, glow_b, a; };
void trace_ray(struct V o, struct V d, float spread, struct Shot *out);
void trace_row(int y, int x0, int x1, int n); /* which objects can be seen in these rows */
void trace_eye(const struct Eye *e, int w, int h, float aspect);
void trace_pixel(float x, float y, struct Shot *out);
struct Obj *trace_pick(struct V o, struct V d, struct V *hit, struct V *normal); /* quick, without a picture */
extern long trace_rays;

/* px is 00RRGGBB, with 255 - alpha above. done(y0, y1): show these rows; returns 0 to stop */
const char *render_picture(const struct Eye *e, px *to, int w, int h, int ax, int ay, int (*done)(int y0, int y1));
void solid_picture(const struct Eye *e, px *to, int stride, int w, int h, float aspect, u32 back);
extern int render_stopped;

/* in assembler for the 68060-64, in C for the others */
int rects_hit(const u32 (*r)[2], int n, u32 hi, u32 lo, u16 *out);
void blur_row(const u32 (*from)[2], u32 (*to)[2], int n, int step, int shift, int ahead); /* the mean of 1 << shift pixels, of four channels of 16 bits at once */
#define RECT_BIAS 0x2000     /* rects_hit: 15 bits each of x0, y0 and RECT_BIAS - x1, RECT_BIAS - y1; the same of a pixel, with bit 15 set */

/* ---- files ---- */

extern char scene_name[PATH];
const char *scene_save(const char *name);
const char *scene_load(const char *name, int insert);
int scene_pack(struct Out *o);               /* for undo as well */
const char *scene_unpack(const u8 *d, int n, int insert);
const char *model_load(const char *name);    /* a model of another program, into the current level */
int is_scene(const char *name);              /* and not one of those */
const char *obj_save(const char *name), *dxf_save(const char *name);
#define NFORMS3 10
struct Form3 { const char *name, *ending; const char *(*save)(const char *name); };
extern const struct Form3 forms3[NFORMS3];
const char *model_save(const char *name);    /* in the format that the ending says */

#endif
