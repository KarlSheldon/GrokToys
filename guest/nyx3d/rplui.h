#ifndef RPLUI_H
#define RPLUI_H
extern int rplui_open;    /* a window of a script is shown: what is below it must not be drawn now */
extern int rplui_wanted;  /* but afterwards */
const char *rplui_window(int w); /* for rpl_host.window */
int rplui_result(const char *e);
void rplui_console(void);
#endif
