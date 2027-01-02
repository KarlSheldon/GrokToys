/* What the requesters and the main program share. */
#ifndef APP_H
#define APP_H
#include "ui.h"

extern struct Mode modes[], mode_now;
extern int nmodes;
#define MAXMODES 160

void redraw_all(void);
void show_palette(void); /* send the colours to the display, and redraw what depends on them */
int display_open(const struct Mode *m, int w, int h, int depth);
int colours_of(int kind, int depth);
void bar_text(const char *s);
void hover_off(void);

struct List { int n, sel, top; const char *(*name)(int); int (*pick)(void); };
#define LIST(x, y, w, h, l) {GD_CUSTOM, x, y, w, h, 0, 0, (int *)(void *)(l), 0, 0, 0, list_show, list_click}
void list_show(struct Gad *g, struct Rect r);
int list_click(struct Gad *g, struct Rect r, struct Ev *e);
int list_keys(struct List *l, struct Panel *p, struct Gad *g, struct Ev *e); /* -1: not for the list */

int req_format(const char *title, int page); /* returns 1 when the display has to be opened anew: see the want_ values */
extern struct Mode want_mode;
extern int want_w, want_h, want_depth, want_rgb, want_keep, want_page;
void req_palette(void), req_ranges(void);
int req_stencil(void);
extern u8 locked[256];
extern int tolerance;
void req_spacing(void), req_fill(void), req_air(void), req_grid(void), req_symmetry(void);
int req_move(int camera); /* 0 cancel, 1 draw, 2 preview */
extern int move_trails, move_fill;
void req_animbrush(void), req_light(void), req_persp(void), req_effects(void), req_medium(void), req_anim(void);
int req_font(void);
int req_size(const char *title, int *w, int *h, int max_w, int max_h);
void req_about(void);
extern int play_from, play_to;
int req_span(const char *title, int *from, int *to);
enum { SA_NYX, SA_NYX24, SA_ANIM, SA_HAM8, SA_HAM6, SA_IFF, SA_PNG, SA_JPEG };
int req_save_anim(int *format, int *from, int *to);
int req_rate(int *which, int *rate, int *delay, int *from, int *to);
int req_pdf(int *paper, int *all);
extern char font_name[40];
extern int font_size;

#endif
