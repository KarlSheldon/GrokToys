/* Animations as the display needs them: every frame is ready, only what changes is kept.
 *
 * A NyxAnim file is "FORM" size "NYXM" with these chunks, all numbers with the high byte first:
 *   NMHD  version (1), kind, depth, width, height, planes, bytes in a row of a plane (a multiple
 *         of 4), rows of a plane, aspect x, aspect y, width and height of the display, flags
 *         (1: the page was in true colour), frames in a second, 0 (words); mode, number of
 *         frames, the most bytes of changes, 0 (longwords)
 *   INDX  for each record the place of its changes in the file, their bytes, and the time of the
 *         frame in 1/60 sec or 0 for the usual rate (longwords). If bit 0 of the bytes is set,
 *         256 longwords 00RRGGBB are right before the changes: the palette from this frame on
 *   RECS  the palettes and changes
 *   SOND  may be missing: samples in a second, number of pairs (longwords), and the sound, 16 bits left and
 *         right in turn, for the whole animation
 * Record i changes frame i - 2 into frame i, and back, because it is combined with exclusive
 * or. Records 0 and 1 start with zeros. Two more at the end lead from the last frames to the
 * first two, so that it goes round without a stop.
 * The changes of a plane: a word with the rows to skip and one with the number of spans, for
 * each span a word with the longwords to skip and one with its length, and the longwords.
 * With bit 15 of the length there is one longword for the whole span. A longword 0 ends the
 * plane.
 */
#ifndef REEL_H
#define REEL_H
#include "sound.h"

struct Record { u32 *p; struct Store s; u32 at, bytes; int hold; u32 *pal; u32 stamp; }; /* in Fast RAM (p), above 4 GB (s), or still in the file */
struct Reel {
  int w, h, kind, depth, planes, rows, rgb, ax, ay, sw, sh, n, rate;
  u32 stride, id, most;
  struct Record *rec; /* n + 2 when it is complete */
  int room, file;
  u8 *buf[3]; /* while it is made: the frames before */
  struct Out out;
  u8 *data[2];
  s16 *pcm; int npcm;  /* its sound, SOUND_RATE a second, or 0 */
  int held[2], turn;
};

int reel_start(struct Reel *r, int kind, int depth, int w, int h);
void reel_planes(const struct Reel *r, u8 *at, u8 **plane); /* where the planes are in a block */
u8 *reel_room(struct Reel *r);                              /* the block for the next frame, cleared */
int reel_add(struct Reel *r, int hold, const u32 *pal, u32 stamp); /* 0: no memory */
int reel_close(struct Reel *r, int wrapped);                /* after the last frame. wrapped: the first two are there once more */
int reel_draw(struct Reel *r, const px *p, int pw, int ph); /* a page, with the colours that are in force, into the next block */
void reel_draw_end(void);
void reel_free(struct Reel *r);
u32 reel_bytes(const struct Reel *r);
const char *reel_save(struct Reel *r, const char *name);
const char *reel_load(struct Reel *r, const char *name);    /* what does not fit into memory stays in the file */
int reel_samples(const struct Reel *r, int f);               /* when frame f begins, in samples; f = n: the length */
void reel_sound(struct Reel *r, struct Sound *s, int from); /* gives it the sound for frames from `from` on, when they come out of the program */
extern int reel_disk; /* leave all of it in the file */
extern struct Colours anim_ranges; /* of the last IFF ANIM file */
int is_reel(const u8 *d, int n);
int reel_to(struct Reel *r, u8 *const *plane, u32 stride, int rows, int longs, int *on, int to); /* on: the frame it is, -1 when clear */
const u32 *reel_palette(const struct Reel *r, int i);
const char *anim_reel(const char *name, struct Reel *r);    /* an IFF ANIM file */
const char *frames_reel(struct Reel *r, int from, int to, int kind, int depth, struct Rect part, struct Reel *old); /* frames of the program, as the display shows them */
const char *reel_frames(struct Reel *r, int append);        /* and back; the page is right already */
void reel_image(const struct Reel *r, const u8 *block, const u32 *pal, struct Image *im); /* to the pixels of im->p */
const char *reel_first(struct Reel *r, struct Image *im);   /* its first frame */
int reel_mode(const struct Reel *r, const struct Mode *m, int n); /* the display for it, or -1 */

enum { ROUND, ONCE, PINGPONG };
struct Playing {
  int how, step, rate, meter;
  int at, paused, loops; /* loops: how often, or 0 for no end */
  int cycling;           /* colours, with the ranges of: */
  const struct Colours *colours;
  int seconds;           /* or 0 for no end */
  int keys;              /* 1: keys for single frames as well, and Space only pauses */
};
int reel_play(struct Reel *r, struct Playing *p); /* returns the key that ended it, 1 for the mouse (2: the right button), 0 at the end, -1: no memory */
#endif
