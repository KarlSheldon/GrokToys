/* What the view windows, the requesters and the main program share. */
#ifndef VIEW_H
#define VIEW_H
#include "n3d.h"

enum { VW_TOP, VW_FRONT, VW_RIGHT, VW_FREE, VW_CAMERA, NVIEWS };
enum { VM_WIRE, VM_SOLID, VM_PICTURE };
extern const char *const view_names[NVIEWS];
struct View {
  int kind, mode;
  struct V c;       /* what is in the middle */
  float k;          /* half the width, in the world */
  float turn_, tilt; /* of the free view, in degrees */
  struct Rect r;
  struct Eye e;     /* for the moment */
  float aspect;
};
extern struct View views[4];
extern int active, four; /* one window or four */
extern int grid_on, snap_on, pmode; /* pmode: points are changed, not objects */
extern float grid_size;
extern struct V cur;     /* the cursor in space: new points are as deep as it */

void view_setup(struct View *v);           /* the eye for it */
int view_xy(const struct View *v, struct V p, float *x, float *y); /* on the screen; 0: behind the eye */
struct V view_point(const struct View *v, int x, int y); /* as deep as the cursor, on the grid */
void view_ray(const struct View *v, int x, int y, struct V *o, struct V *d);
void view_draw(struct View *v);
void view_fit(struct View *v, int picked); /* all of it, or what is selected */
int view_at(int x, int y);                 /* number of the window, or -1 */
struct V view_axis(const struct View *v, int a, int ground); /* 0 to the right, 1 up, 2 towards us; ground: for building in the free view */

/* lines for the moment, over the window */
void over_begin(const struct View *v);
void over_line(struct V p, int down);
void over_wires(struct Obj *o, const struct M *m); /* as it would be after m; 0: as it is */
void over_box(int x0, int y0, int x1, int y1);
void over_end(void);                       /* and they are gone */
px wire_px(u32 rgb);
extern px back_c, pick_c, dim_c;
void view_colours(void);
int skeleton_shown(const struct Obj *o);   /* of a skeleton method: the one that is seen */

/* ---- requesters ---- */

void form(const char *title, int w, int h); /* collects gadgets; widths in half letters */
void form_text(int x, int y, const char *s);
void form_int(int x, int y, int w, const char *label, int *v, int lo, int hi);
void form_slide(int x, int y, int w, const char *label, int *v, int lo, int hi);
void form_float(int x, int y, int w, const char *label, float *v, float lo, float hi);
void form_vec(int x, int y, const char *label, struct V *v); /* three numbers in a row */
void form_str(int x, int y, int w, const char *label, char *s, int room);
void form_check(int x, int y, const char *label, int *v);
void form_flag(int x, int y, const char *label, u32 *flags, u32 bit);
void form_radio(int x, int y, const char *label, int *v, int val);
void form_cycle(int x, int y, int w, const char *label, int *v, const char *const *names, int n);
void form_rgb(int x, int y, int w, const char *label, u32 *rgb);
void form_button(int x, int y, int w, const char *s, int id);
int form_run(void);  /* with OK and Cancel below; the values are only kept with OK or another button. 0: cancel */

int pick_one(const char *title, const char *(*name)(int), int n, int *sel, const char *b1, const char *b2, const char *b3); /* 0 cancel, 1 OK, 3.. the other buttons */
int req_colour(const char *title, u32 *rgb);

int req_object(struct Obj *o);   /* what it is; 1: changed */
int req_place(struct V *move, struct V *turn_, struct V *size, int *about_cursor);
int req_materials(void), req_library(void); /* 1: lay mat_now on the selection */
void req_texture(void);          /* one as a picture, into a file */
const char *texture_save(const char *name, const struct Mat *m, u32 rgb, int w, int h);
int req_render(void), req_effects3(void), req_background(void);
int req_keys(struct Obj *me);    /* 1: changed */
int req_time(void);
int req_land(void), req_tree(void);
struct Numbers { int nu, nv, around, lathe; float turns, radius; int spline, round_; float corner; }; /* what the tools build with */
extern struct Numbers N;
int req_numbers(void);
int req_cursor(void), req_grid3(void);
void req_about3(void);
int req_frames(const char *title, int *from, int *to);
int req_anim_format(int *format);

/* ---- pictures and animations (out3.c) ---- */

extern struct Mode out_mode;
extern int out_w, out_h, out_depth;
enum { PIC_RENDER, PIC_VIEW, PIC_SHOW, PIC_SAVE_IFF, PIC_SAVE_PNG, PIC_SAVE_JPEG, PIC_SAVE_PDF, PIC_BRUSH, PIC_COPY, PIC_ANIM, PIC_PLAY, PIC_SAVE_ANIM, PIC_NUMBERED, PIC_DISPLAY };
void picture_do(int what);
void picture_free(void);
const char *render_to(const char *name, int from, int to, int as, int quality); /* for scripts: nothing is asked */
const char *render_anim_to(const char *name, int from, int to, int format);
int design_open(const struct Mode *m, int w, int h, int depth); /* the display for working */
void design_colours(void);

/* ---- main3.c ---- */

extern u32 new_rgb;      /* of objects that are made now */
void refresh_all(void);  /* works the scene out and draws everything again */
void draw_all(void);     /* draws it */
void say(const char *s); /* in the line below */
void tell(const char *e); /* e: what went wrong, or 0 */
int busy_step(const char *what, int done, int of); /* 0: the user wants to stop */
int stop_asked(void);

#endif
