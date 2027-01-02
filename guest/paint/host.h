#ifndef HOST_H
#define HOST_H
#include "paint.h"
extern u32 host_pal[256], host_time;
extern long host_memory, host_limit;
extern int host_caged;
extern int (*host_events)(struct Ev *e);
u32 host_pixel(int x, int y);
void host_picture(const char *name);
#endif
