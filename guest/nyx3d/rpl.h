/* RPL, the script language of Real 3D: words that take their values from a stack. rpl.c has the language and the words
 * for objects, rplui.c the windows of scripts. */
#ifndef RPL_H
#define RPL_H
#include "n3d.h"

const char *rpl_run(const char *text, int n, const char *what); /* 0, or what is wrong. what: for the message */
const char *rpl_line(const char *line);      /* one line of the console */
const char *rpl_file(const char *name);
const char *rpl_eval(const char *text, char *result, int room); /* and what is left on the stack, as text */
const char *rpl_stack(char *to, int room);   /* what is on the stack, as text */
void rpl_reset(void);                        /* forgets all words that are not built in */
void rpl_end(void);                          /* and the memory */
const char *rpl_printed(void);               /* what PUTS has written since the last time; the text stays until then */
int rpl_has_printed(void);

/* menu items of scripts */
struct RplItem { char name[40]; int word; };
#define RPL_ITEMS 12
extern struct RplItem rpl_items[RPL_ITEMS];
extern int rpl_nitems;
const char *rpl_item(int i);

/* the mouse in the windows of the scene. ev: 1 moved, 2 pressed, 3 released; returns 0 when no script wants it */
int rpl_mouse(struct V at, int ev, const char **trouble);

/* what the program around does for it; any may be 0 */
struct RplHost {
  int (*poll)(void);                                         /* now and then: 0 to stop */
  int (*number)(const char *title, float *v, int is_int);    /* 0: cancelled */
  int (*text)(const char *title, char *s, int room);
  int (*file)(const char *title, char *path);
  int (*question)(const char *text, const char *buttons);    /* buttons: A|B|C; 1 for the first; 0: none */
  int (*command)(const char *line, char *result);            /* as from ARexx; returns RC. room in result: 4300 */
  void (*redraw)(void);
  void (*clock)(int *six);                                   /* second, minute, hour, day, month, year */
  const char *(*window)(int w);                              /* shows it until it is closed */
};
extern struct RplHost rpl_host;

/* windows */
enum { UG_BUTTON = 1, UG_CHECK, UG_STRING, UG_TEXT, UG_SLIDER, UG_MX };
#define UI_WINDOWS 4
#define UI_GADS 32
struct UiGad {
  int type, call, x, y, w, h;
  int off, v, lo, hi, border;
  int labels, nlabels;    /* UG_MX: address of the array of strings */
  char label[40], s[120];
};
struct UiWin { int used, call, x, y, w, h, n, shown, changed; char title[60]; struct UiGad g[UI_GADS]; }; /* changed: 1 the script has set something, 2 gadgets have come or gone */
extern struct UiWin ui_wins[UI_WINDOWS];
const char *rpl_call_gad(int w, int g);        /* the word that belongs to it, after the user has changed it */
const char *rpl_call_win(int w, int x, int y, int ev);
const char *rpl_string(int addr);              /* never 0 */
const char *ui_label(const struct UiGad *g, int i); /* of a UG_MX */
int ui_labels(const struct UiGad *g);
#endif
