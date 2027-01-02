/* Panels, menus and requesters, drawn by the program itself: the same in every display format. */
#ifndef UI_H
#define UI_H
#include "paint.h"

enum { PEN_DARK, PEN_LIGHT, PEN_MID, PEN_ACC, NPENS };
extern px pens[NPENS];
extern int sx, sy; /* size of a pixel of the letters */
#define FW (8 * sx)

/* Buttons of a toolbar: a picture in colours of 11 x 9 dots, a word, or both. */
enum { BAR_AUTO, BAR_BOTH, BAR_ICONS, BAR_TEXT }; /* AUTO: what there is room for; only until the user chooses */
#define ICON_W 11
#define ICON_H 9
struct ToolSize { int style, kx, ky, w, h; }; /* kx, ky: size of a dot; w, h: of a button */
struct ToolSize tool_size(int style, int letters, int ax, int ay);
void tool_button(int x, int y, const struct ToolSize *t, int w, int h, const char *const *rows, const char *label, int on);
/* One column of them, which scrolls when it is longer than its place. */
struct ToolStrip { struct Rect r; int n, h, top, rows, bar; void (*draw)(int i, struct Rect r); }; /* h: of a button; bar: width of the scroll bar, 0 when all fit */
#define STRIP_BAR (9 * sx)
int strip_fits(int n, int h, int height); /* or a scroll bar is needed */
void strip_place(struct ToolStrip *s, struct Rect r);
struct Rect strip_rect(const struct ToolStrip *s, int i); /* empty when it is not in sight */
void strip_show(const struct ToolStrip *s);
int strip_to(struct ToolStrip *s, int i); /* so that i is in sight: 1 when it has moved */
void strip_wheel(struct ToolStrip *s, int key);
int strip_click(struct ToolStrip *s, const struct Ev *e); /* which one, or -1; scrolls by itself */
#define FH (8 * sy)
#define BTN_H 12 /* height of a button, in units of sy */

extern struct Dirty shown; /* changed on the screen, but not in display memory yet */
void flush(void);

void ui_setup(void);   /* after a new display */
void ui_colours(void); /* after a change of the palette */
void box(int x0, int y0, int x1, int y1, px c);
void frame3d(int x0, int y0, int x1, int y1, int in);
void text(int x, int y, const char *s, int pen);
void text_fit(int x, int y, const char *s, int pen, int chars);
void icon(int x, int y, const char *const *rows, int kx, int ky, int pen);
void under_save(struct Rect r);
void under_back(void);
int inside(const struct Rect *r, int x, int y);

enum { GD_TEXT, GD_BUTTON, GD_CHECK, GD_RADIO, GD_NUM, GD_SLIDE, GD_STR, GD_CUSTOM, GD_LINE };
struct Panel;
struct Gad {
  int type, x, y, w, h; /* x and w in half letters, y and h in pixels of the letters */
  const char *text;
  int id;
  int *v, lo, hi; /* GD_RADIO: lo is the value of this one */
  char *s;        /* GD_STR: hi is the room */
  void (*draw)(struct Gad *g, struct Rect r);
  int (*event)(struct Gad *g, struct Rect r, struct Ev *e); /* as for hit */
};
struct Panel {
  const char *title;
  int w, h;
  struct Gad *g;
  int n;
  int (*hit)(struct Panel *p, struct Gad *g); /* returns what ui_run is to return, or 0 to stay */
  int (*key)(struct Panel *p, struct Ev *e);  /* returns -1 if it does not know the key, else as hit */
  int x, y, placed;
  int top; /* at the top of the display rather than in the middle */
};
enum { OK = 1, CANCEL = 2 };
#define TEXT(x, y, t) {GD_TEXT, x, y, 0, 8, t, 0, 0, 0, 0, 0, 0, 0}
#define BUTTON(x, y, w, t, id) {GD_BUTTON, x, y, w, BTN_H, t, id, 0, 0, 0, 0, 0, 0}
#define CHECKBOX(x, y, t, v) {GD_CHECK, x, y, 4, 10, t, 0, v, 0, 0, 0, 0, 0}
#define RADIO(x, y, t, v, val) {GD_RADIO, x, y, 4, 10, t, 0, v, val, 0, 0, 0, 0}
#define NUMBER(x, y, w, t, v, lo, hi) {GD_NUM, x, y, w, BTN_H, t, 0, v, lo, hi, 0, 0, 0}
#define SLIDER(x, y, w, t, v, lo, hi) {GD_SLIDE, x, y, w, BTN_H, t, 0, v, lo, hi, 0, 0, 0}
#define STRING(x, y, w, t, s, n) {GD_STR, x, y, w, BTN_H, t, 0, 0, 0, n, s, 0, 0}
#define CUSTOM(x, y, w, h, id, draw, event) {GD_CUSTOM, x, y, w, h, 0, id, 0, 0, 0, 0, draw, event}
#define OK_CANCEL(w, y) BUTTON(2, y, 14, "OK", OK), BUTTON((w) - 18, y, 16, "Cancel", CANCEL)
int ui_run(struct Panel *p);
extern void (*ui_opens)(void); /* before anything is shown over the display */
void ui_redraw(struct Panel *p);
struct Rect gad_rect(const struct Panel *p, const struct Gad *g);
void gad_draw(struct Panel *p, struct Gad *g);

/* A script may have answers ready: then nothing is asked, and nothing stops to tell something. */
struct Answers { int on; const char *file; int n[4], nn, at; int keep; char told[200]; int failed; }; /* keep: the format of the screen */
extern struct Answers AN;
int ui_ask(const char *text, const char *ok, const char *cancel); /* lines are separated by \n; cancel may be 0 */
void ui_tell(const char *text);
int ui_number(const char *title, const char *label, int *v, int lo, int hi);
int ui_file(const char *title, const char *button, char *path, int must_exist, const char *ending); /* ending: of a file that is saved, such as ".png"; or 0 */

struct Item {
  const char *name, *key;
  int cmd;
  const int *check;
  int val; /* ticked when *check is this */
  const struct Item *sub;
};
int ui_menu(const struct Item *const *menus, const int *at, int n, struct Ev *e); /* returns the command, or 0 */

#endif
