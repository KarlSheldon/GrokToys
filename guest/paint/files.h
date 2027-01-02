/* What the readers and writers of files share. */
#ifndef FILES_H
#define FILES_H
#include "paint.h"

struct Out { u8 *p; u32 n, room; int bad; }; /* memory that grows */
int grow(struct Out *o, u32 more);
void w8(struct Out *o, u32 v);
void w16(struct Out *o, u32 v);
void w32(struct Out *o, u32 v);
void patch32(struct Out *o, u32 at, u32 v);
const char *out_file(struct Out *o, const char *name); /* writes it and gives the memory back */
extern const char no_memory[], file_cut[];

static inline u32 r32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static inline u32 r16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
int size_fits(int w, int h);
void planes_to_row(const u8 *const *pl, int w, int depth, px *out);
struct Incoming { int n, from, append, seen; u32 pal[256]; }; /* frames that come from a file, one by one */
const char *frame_take(struct Incoming *in, const struct Image *im, int delay);

#endif
