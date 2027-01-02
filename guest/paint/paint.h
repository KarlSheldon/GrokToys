/* NyxPaint: a paint and animation program for the Amiga 4000 with the AAA/Nyx chipset, AGA and ECS.
 *
 *   core.c    the page, colours, undo, and how one pixel is painted
 *   shape.c   lines, shapes, fills, gradients, airbrush, symmetry
 *   brush.c   custom brushes, perspective, text
 *   anim.c    frames, moves, light table
 *   iff.c     ILBM and ANIM files
 *   pics.c    PNG, JPEG and PDF files
 *   reel.c    animations as the display needs them: playing, NyxAnim files
 *   play.c    the player, a program of its own
 *   encode.c  turns the composed screen into what each display format needs
 *   ui.c      panels, menus, requesters
 *   format.c  the requester for the screen format
 *   req.c     the other requesters
 *   app.c     tools, commands, keys
 *   sys_amiga.c, start.S   everything that talks to AmigaOS and the chips
 *   host.c    the same for Linux, for the tests
 *
 * A pixel is 32 bits. On a page with a palette it is a colour number, else 00RRGGBB. The
 * upper byte of a brush pixel is its transparency: 0 solid, 255 clear.
 */
#ifndef PAINT_H
#define PAINT_H

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef u32 px;

#define CLEAR 0xFF000000u
#define RGB_MASK 0x00FFFFFFu

/* The bytes of a pixel in memory. Multiplications and shifts are slow on the older CPUs, so
 * the encoders and the search for colours work with these bytes and with tables. */
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define PF(p) (((const u8 *)(p))[0]) /* not 0: a colour of the program itself */
#define PR(p) (((const u8 *)(p))[1])
#define PG(p) (((const u8 *)(p))[2])
#define PB(p) (((const u8 *)(p))[3])
#else
#define PF(p) (((const u8 *)(p))[3])
#define PR(p) (((const u8 *)(p))[2])
#define PG(p) (((const u8 *)(p))[1])
#define PB(p) (((const u8 *)(p))[0])
#endif
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ABS(a) ((a) < 0 ? -(a) : (a))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

#define MAXW 4096
#define MAXH 4096

struct Rect { int x0, y0, x1, y1; }; /* x1 and y1 are outside */

#define PATH 256 /* room for the name of a file */

/* ---- the system ---- */

enum Kind { K_PLANAR, K_EHB, K_HAM6, K_HAM8, K_HAM10, K_CHUNKY, K_RGB16, K_RGB24, K_PACK, NKINDS };
#define KIND_IS_RGB(k) ((k) == K_HAM6 || (k) == K_HAM8 || (k) == K_HAM10 || (k) == K_RGB16 || (k) == K_RGB24)
#define KIND_IS_NATIVE(k) ((k) >= K_HAM10)

struct Mode {
  char name[44];
  u32 id;
  u8 kind, depth; /* depth: the most planes */
  u16 w, h, ow, oh; /* normal size and overscan */
  u16 ax, ay;       /* width and height of a pixel, in the same unit */
};
struct Disp {
  int w, h, kind, depth;
  int ax, ay;
  u32 stride;
  u8 *plane[10];
};
extern struct Disp D;

enum { EV_NONE, EV_MOVE, EV_DOWN, EV_UP, EV_KEY, EV_TICK, EV_ACTIVE, EV_PORT };
enum { Q_SHIFT = 3, Q_CAPS = 4, Q_CTRL = 8, Q_ALT = 0x30, Q_LAMIGA = 0x40, Q_AMIGA = 0x80, Q_PAD = 0x100, Q_LMB = 0x4000, Q_RMB = 0x2000 };
enum { KEY_UP = 0x100, KEY_DOWN, KEY_RIGHT, KEY_LEFT, KEY_F1, KEY_F10 = KEY_F1 + 9, KEY_HELP, KEY_WHEEL_UP, KEY_WHEEL_DOWN, KEY_DEL = 127, KEY_BS = 8, KEY_RET = 13, KEY_ESC = 27, KEY_TAB = 9 };
struct Ev { int type, x, y, key, button, qual; };

enum { PTR_ARROW, PTR_CROSS, PTR_PICK, PTR_FILL, PTR_BUSY, PTR_NONE, NPOINTERS };

void *mem_get(u32 bytes);  /* cleared; 0 if there is none */
void mem_put(void *p);
u32 mem_free(int what);    /* 0 chip, 1 fast, 2 above 4 GB; in KB */
void copy_mem(void *to, const void *from, u32 bytes);

/* Memory for what is not worked on right now: above 4 GB if there is any, else Fast RAM. */
struct Store { u32 hi, lo, bytes; };
int store_new(struct Store *s, u32 bytes);
void store_drop(struct Store *s);
void store_put(const struct Store *s, u32 at, const void *from, u32 bytes);
void store_take(const struct Store *s, u32 at, void *to, u32 bytes);

int sys_modes(struct Mode *m, int max);
int sys_open(const struct Mode *m, int w, int h, int depth);
void sys_close(void);
int sys_double(int on);  /* a second buffer for animations; returns whether there is one */
int same_longs(const u32 *a, const u32 *b, int n); /* how many are the same at the start; 0 < n < 32768 */
int sys_slow(void);      /* whether display memory is much slower than other memory */
u8 **sys_back(void);     /* its planes, or 0 */
void sys_flip(void);     /* shows it; D.plane and sys_back() trade places */
void sys_palette(const u32 *rgb); /* all 256 colours of the display */
int sys_event(struct Ev *e, int wait); /* wait: 2 in the main loop, where EV_PORT comes as well: something for rexx_poll */
void sys_pointer(int which);
void sys_clock(int *six); /* second, minute, hour, day, month, year */
u32 sys_ticks(void);
void sys_frame(void); /* wait for the next display frame */
int sys_hz(void);
const u8 *sys_glyph(int c); /* eight bytes */

int f_open(const char *name, int write);
int f_read(int f, void *p, int n);
int f_write(int f, const void *p, int n);
int f_seek(int f, int at);
int f_size(int f);
void f_close(int f);
int f_delete(const char *name);
int f_rename(const char *from, const char *to);
struct Dirent { char name[108]; u8 dir; int size; };
void f_here(char *path); /* the current directory, at most 200 characters */
int f_list(const char *path, struct Dirent *e, int max); /* "" lists the volumes; -1: no such directory */
void clip_write(const void *p, int n);
void *clip_read(int *n);

struct Glyph { const u8 *bits; u32 mod; int bit, w, adv, kern; }; /* one bit for a pixel */
struct FontInfo { char name[40]; int size; };
int font_list(struct FontInfo *f, int max);
int font_open(const char *name, int size);
int font_height(void), font_base(void), font_depth(void);
int font_glyph(int c, int plane, struct Glyph *g);
const char *font_error(void);

/* optional help from the 68060-64 */
extern int has64;
void c2p(const u8 *from, u8 *const *planes, int depth, int units); /* units of 32 pixels */
void c2p64(const u8 *from, u8 *const *planes, int depth, int units);
void p2c64(const u8 *const *planes, u8 *to, int units); /* the way back, from eight planes */

/* ---- small things ---- */

void fill32(px *p, int n, px v);
int isqrt(u32 v);
int sin1(int deg10), cos1(int deg10); /* tenths of a degree, 1.0 = 16384 */
int angle_of(int dx, int dy);         /* tenths of a degree, 0..3599 */
u32 rnd(void);
int str_len(const char *s);
char *str_add(char *to, const char *s); /* returns the end */
char *str_num(char *to, int v);
char *str_hex(char *to, u32 v, int digits);
int str_same(const char *a, const char *b); /* ignores case */
int str_val(const char *s);

/* ---- colours ---- */

#define NRANGES 8
#define BEADS 64
struct Range {
  s16 bead[BEADS]; /* colour number, or -1 */
  s16 fade[BEADS]; /* 0..255, or -1 */
  int rate, active, dither, amount; /* dither: 0 smooth, 1 pattern, 2 random */
};
struct Colours {
  u32 rgb[256];
  struct Range range[NRANGES];
};
extern struct Colours C, default_colours, last_colours;
extern int ncol;   /* colours that the page can use */
extern px fg, bg;  /* in the format of the page */
extern int fgi, bgi; /* where they are in the palette */
extern int cur_range;

int nearest(u32 rgb);
extern int sqr_[511], sqg_[511], sqb_[511]; /* squares of differences from -255 on, as the eye weighs them */
extern u16 inv[32768];  /* for 5 bits each of red, green and blue: the closest colour + 1, or 0 */
int inv_find(u32 at);   /* fills one in, and returns the colour */
int nearest_exact(u32 rgb);
void best_palette(int n, int first); /* the colours from first on fit the page, which must be in true colour */
void convert(px *to, const px *from, int w, int h, int from_rgb, int to_rgb, const u32 *pal); /* pal: of from */
int page_change(int w, int h, int rgb); /* with all frames */
void colours_changed(void); /* after any change of C or ncol */
extern u32 colours_version;
u32 mix(u32 a, u32 b, int t); /* t: 0..256, share of b */
void to_hsv(u32 rgb, int *h, int *s, int *v); /* 0..1535, 0..255, 0..255 */
u32 from_hsv(int h, int s, int v);
void set_fg(int i), set_bg(int i);
void set_fg_px(px c), set_bg_px(px c);
void make_default_colours(int n);

/* ---- the page ---- */

struct Dirty { int y0, y1; s16 lo[MAXH], hi[MAXH]; };
struct Page {
  int w, h, rgb;
  px *work, *base; /* base is the page without what is being painted right now */
  u8 *stencil;     /* 1: protected */
  px *back;        /* fixed background */
};
extern struct Page P;
extern struct Dirty changed, fresh; /* since the last commit, and since it was last shown */
extern u8 *mask;                    /* shape that is being filled: 0..255 for each pixel */

int page_new(int w, int h, int rgb);
void page_free(void);
void dirty_none(struct Dirty *d);
void dirty_add(struct Dirty *d, int y, int x0, int x1);
void touch(int y, int x0, int x1);
void touch_all(void);
void op_restore(void); /* take back what is not committed */
void op_commit(void);
int undo(void), redo(void);
void undo_clear(void);
extern int op_group; /* steps with the same number, not 0, are undone together */
int op_new_group(void);
u32 undo_bytes(void);
int undo_steps(void);

static inline u32 rgb_of(px c) { return P.rgb ? c & RGB_MASK : C.rgb[c & 255]; }
px to_page(u32 rgb);

/* ---- paint ---- */

enum { M_MATTE, M_COLOUR, M_REPLACE, M_SMEAR, M_SHADE, M_BLEND, M_CYCLE, M_SMOOTH, M_MIX, M_HBRITE, M_RUB, NMODES };
enum { PR_TINT, PR_HUE, PR_VALUE };
enum { F_SOLID, F_BRUSH, F_WRAP, F_PERSP, F_RUB, F_HBRITE, F_PATTERN, F_RANGE };
enum { G_HORIZ, G_VERT, G_HLINE, G_LINE, G_SHAPED, G_CIRC, G_CONT, G_HIGH };
enum { SP_CONT, SP_EVERY, SP_TOTAL, SP_AIR };
enum { SYM_OFF, SYM_CYCLIC, SYM_MIRROR, SYM_TILE };

struct Options {
  int mode;
  int process_on, process, trans_on, trans; /* trans: percent of what is below that shows */
  int stencil_on, texture_on;
  int aa;                 /* 0 none, 1 low, 2 high */
  int spacing, every, total, sprays;
  int fill, grad;
  int air_type, air_radius, air_flow;
  int grid, gx, gy, gox, goy;
  int sym, sym_order, sym_x, sym_y, sym_w, sym_h;
  int square, multicycle, fastfb, coords, origin_ul, autotransp, exclbrush, autogrid, track, frame_only;
  int animpaint;
};
extern struct Options O;

extern px *spare_px; /* the other page, for rubbing through: same size and format, or 0 */
extern u8 *texture;
extern int texture_w, texture_h;
extern int media_grain, media_wet; /* of the medium in use */

void put(int x, int y, px c, int cover); /* cover: 0..256 */
void put_row(int x0, int x1, int y, px c);
extern int plain; /* nothing but the colour matters: set by ink_setup */
void ink_setup(int right);
extern px ink;
extern int ink_right;

#define IS_WHEEL(k) ((k) == KEY_WHEEL_UP || (k) == KEY_WHEEL_DOWN)

/* ---- brushes ---- */

struct Brush {
  int w, h, hx, hy, rgb;
  px *p;
  u32 pal[256];
};
enum { B_ROUND, B_SQUARE, B_DOTS, B_CUSTOM };
extern int brush_kind, brush_size;
extern struct Brush *custom, *spare_brush, *pattern; /* 0: none */
extern struct Brush **cels; /* of the animated brush */
extern int ncels, cel, cel_dir, cel_duration, anim_brush; /* anim_brush: it is the one in use */

struct Brush *brush_new(int w, int h);
void brush_free(struct Brush *b);
struct Brush *brush_copy(const struct Brush *b);
void brush_builtin(int kind, int size); /* makes it the current one */
void brush_use(struct Brush *b);        /* takes it over as the custom brush */
const struct Brush *brush_now(void);
px brush_px(const struct Brush *b, int x, int y); /* in the format of the page */
struct Brush *brush_pick(const u8 *m, struct Rect r, int cut, int grid);
struct Brush *brush_scale(const struct Brush *b, int w, int h);
struct Brush *brush_rot90(const struct Brush *b);
struct Brush *brush_rotate(const struct Brush *b, int deg10);
struct Brush *brush_shear(const struct Brush *b, int dx);
struct Brush *brush_bend(const struct Brush *b, int amount, int centre, int vertical);
struct Brush *brush_outline(const struct Brush *b, px c);
struct Brush *brush_trim(const struct Brush *b);
void brush_flip(struct Brush *b, int vertical);
void brush_solid(struct Brush *b, px c);
void brush_remap(struct Brush *b);
void brush_swap(struct Brush *b, px from, px to, int both);
void brush_transparency(struct Brush *b, px c);
void brush_handle(struct Brush *b, int corner);
int brush_each(struct Brush *(*f)(const struct Brush *, int, int), int a, int b); /* all cels of an animated brush too */
int morph(int n);
void cels_free(void);
void cel_step(void);

void dab(int x, int y);
void dab_begin(void);
extern int persp_on; /* the brush is painted in perspective */
extern int dab_slot, hovering; /* hovering: the brush is only shown, not painted */
void brush_convert(struct Brush *b); /* to the format of the page */
void brushes_convert(void);

/* A brush in space: pos in pixels, angles in tenths of a degree */
struct Space { int x, y, z, ax, ay, az; };
struct Persp { struct Space at; int cx, cy, dist; int gx, gy, gz; int step, by_brush; int fix; int m[9]; };
extern struct Persp V;
void persp_reset(int all);
void persp_turn(int axis, int deg10);
void persp_matrix(int *m, int ax, int ay, int az);
void persp_mul(int *r, const int *a, const int *b);
int persp_corner(const struct Persp *v, int u, int w, int *x, int *y); /* point of the brush plane on the page */
void persp_draw(const struct Persp *v, const struct Brush *b, int fill, const u8 *m, int cover);

int text_char(int x, int y, int c); /* returns how far to go on */
extern int text_bold, text_italic, text_under;

/* ---- shapes ---- */

enum { S_LINE, S_CURVE, S_RECT, S_ELLIPSE, S_POLY, S_FREE };
#define MAXPTS 4096
struct Shape { int type, x0, y0, x1, y1, x2, y2, rx, ry, rot, n; s16 (*pts)[2]; };
void shape_draw(const struct Shape *s, int filled, int right); /* 0 outline, 1 filled, 2 both */
void shape_mask(const struct Shape *s);
extern struct Rect mask_box;
void mask_clear(void);
void mask_flood(int x, int y, int to_bg);
void mask_fill(int right); /* fills the mask with the fill type, then clears it */
extern int grad_x, grad_y; /* where the gradient starts */
int grad_needs_point(void);
void stroke(int x0, int y0, int x1, int y1, int first); /* freehand */
void spray(int x, int y);
void sym_each(int x, int y, void (*f)(int, int));
int range_steps(int r, u32 *rgb, u8 *idx, u8 *fade); /* the colours of a range one by one */
void cycle_colours(u32 *out, u32 t60);
void cycle_ranges(u32 *out, const u32 *pal, const struct Range *ranges, u32 t60);

void page_flip(int vertical);
void stencil_make(const u8 *locked, int tolerance);

/* ---- frames ---- */

struct Frame { struct Store s; int delay; u32 *pal; };
extern struct Frame *frames;
extern int nframes, frame; /* nframes is 1 without an animation */
int frames_set(int n);
int frames_insert(int at, int n); /* copies of the current frame */
void frames_remove(int from, int n);
void frame_go(int n);
void frame_keep(void); /* store the current frame */
const px *frame_peek(int n); /* read only, until the next call */
void frames_reset(void);
void frame_again(void); /* fetch the current frame once more */
extern int play_rate; /* frames in a second */

struct Move {
  int d[3], a[3], brush_d, brush_a, cyclic, slow_in, slow_out, count, come_to, record, fade;
  struct Space start, end;
  int have_start, have_end;
};
extern struct Move MV;
void move_space(const struct Move *m, int i, struct Persp *v);
int move_draw(const struct Move *m, int trails, int fill);
int camera_move(const struct Move *m, int wrap);
void move_mark(int end); /* the start or the end is where the brush is now */

struct Light { int on, layer[4], frame[4], dim[4], lock; }; /* frame: relative, or with lock a number */
extern struct Light L;
const px *light_row(int y, const px *row); /* what is shown for this row */
void light_changed(void);

/* ---- files ---- */

struct Image {
  int w, h, rgb, depth, kind, masked;
  px *p;
  struct Colours c;
  int has_colours, has_ranges, trans;
  u32 ground; /* the colour below clear pixels */
};
struct Room { int w, h, ax, ay; }; /* and the width and height of a pixel */
enum { FILE_IFF, FILE_PNG, FILE_JPEG, FILE_PDF, FILE_NYXANIM, FILE_ANIM };
const char *picture_load(const char *name, struct Image *im); /* of any kind; returns 0, or what went wrong */
const char *picture_read(const u8 *d, int n, struct Image *im, const struct Room *fit); /* fit: PNG and JPEG become as large as this; or 0 */
int picture_size(const u8 *d, int n, int *w, int *h); /* of a PNG or JPEG file; 0: it is neither */
const char *picture_save(const char *name, const px *p, int w, int h, int rgb, int kind, int quality, int brush); /* PNG or JPEG */
enum { PAPER_A4, PAPER_LETTER, PAPER_PICTURE };
const char *pdf_save(const char *name, int from, int to, int paper); /* a page for each frame */
px picture_px(const struct Image *im, px c); /* a pixel on the ground of the picture, as 00RRGGBB */
int name_kind(const char *name); /* what the end of a file name stands for */
void name_ending(char *name, const char *ending);
const char *ilbm_load(const char *name, struct Image *im); /* returns 0, or what went wrong */
const char *ilbm_read(const u8 *d, int n, struct Image *im);
const char *ilbm_save(const char *name, const px *p, int w, int h, int rgb, int as, const struct Brush *b);
u8 *ilbm_make(const px *p, int w, int h, int rgb, int as, const struct Brush *b, int *bytes);
const char *anim_load(const char *name, int append);
const char *anim_save(const char *name, int from, int to, int as);
const char *cels_load(const char *name);
const char *cels_save(const char *name);
u8 *file_read(const char *name, int *n);
enum { AS_PAGE, AS_HAM6, AS_HAM8, AS_BRUSH = 16 };
extern int (*progress)(const char *what, int done, int of); /* 0: stop */

/* ---- display ---- */

extern px *scr; /* what is to be seen; UI_PX marks a colour number of the display */
extern int scr_w;
#define UI_PX 0x01000000u
int enc_open(void);
void enc_close(void);
void enc_keep(void);   /* from now on only what is not on the display yet is sent there */
void enc_forget(void); /* but something else has drawn on it, or the colours have changed: all is */
struct Enc { px *scr; int scr_w; u32 *hold; int hold_n; px *prev; u32 *seen; u32 pal[256]; };
void enc_swap(struct Enc *e); /* for a second display that is only memory */
void enc_span(int y, int x0, int x1);
void enc_palette(const u32 *rgb, int n); /* the display's colours have changed */
extern u32 dpal[256];
u32 ham_row(const px *from, u8 *val, u8 *ctl, int n, int kind, u32 hold, const u32 *pal);

/* ---- the program ---- */

void app_run(const char *file);
extern const char program[];      /* its name */
extern char arg_files[16][256];  /* all files that it was started with; the first is the one for app_run */
extern int narg_files;
extern char arg_rest[256];       /* what comes after the file in the Shell */
extern const char *app_trouble; /* why it has come to an end, if there is a reason */
extern const char version[];

#endif
