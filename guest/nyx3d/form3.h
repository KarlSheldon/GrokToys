/* A model that is being read: points and triangles that grow, and how it becomes objects. */
#ifndef FORM3_H
#define FORM3_H
#include "n3d.h"

struct Grow {
  struct V *p; int np, rp;
  int *t, nt, rt;            /* three corners each */
  u32 *c; int rc;            /* and its colour */
  int *to, rto;              /* for grow_end */
  int *hash, nhash, weld;    /* weld: points at the same place are one */
};
int more(void **at, int *room, int want, u32 size);
int grow_point(struct Grow *g, struct V p);                              /* its number, or -1: no memory */
int grow_face(struct Grow *g, const int *v, int n, u32 rgb);             /* any outline; 0: no memory */
int grow_end(struct Obj *level, struct Grow *g, const char *name, const struct M *m); /* what has come so far becomes objects, one for each colour; the points stay */
void grow_free(struct Grow *g);
void name_of(char *to, const char *path);   /* without the place and the ending */
void beside(char *to, const char *path, const char *file); /* a file in the same drawer */
void out_str(struct Out *o, const char *s);

/* gives what is wrong, 0 for nothing, or not_mine */
extern const char not_mine[];
const char *form_read(const char *name, const u8 *d, int n, struct Obj *level);
const char *real_read(const char *path, const u8 *d, int n, struct Obj *level);

#endif
