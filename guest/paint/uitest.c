/* Runs the whole program on Linux from a script of mouse and key events.
 *   x,y     move the mouse there        d u D U  press and release the left and the right button
 *   c C     click                       'text    keys       kN,Q   key N with qualifier Q
 *   pNAME   a picture of the display    tN       N ticks    =NAME  the page as a picture   !LINE  a command as from ARexx
 *   ?RC LINE  the same, and it has to end with this number   @FILE  more of all these, each in a line of its own
 */
#include "host.h"
#include "rexx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char **at, **end;
static const char *keys;
static int x, y, half, pause_;
static char path[300];

/* fuzz SEED COUNT: anything a cat can do */
static unsigned seed;
static long left_;
static unsigned r(unsigned n) { return (seed = seed * 1664525u + 1013904223u) / 65536 % n; }
static int fuzz(struct Ev *e) {
  static int down;
  static const short special[] = {KEY_WHEEL_UP, KEY_WHEEL_DOWN, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_F1, KEY_F1 + 1, KEY_F1 + 2, KEY_F1 + 3, KEY_F1 + 4, KEY_F1 + 5, KEY_F1 + 6, KEY_F1 + 7, KEY_F10, KEY_HELP, KEY_RET, KEY_RET, KEY_ESC, KEY_ESC, KEY_BS, KEY_TAB};
  static const short quals[] = {Q_CTRL, 0x10, 0x80, Q_PAD, Q_PAD | 1, 0x11};
  const unsigned k = r(100);
  memset(e, 0, sizeof(*e));
  if (left_-- <= 0) {
    printf("ok %u\n", seed);
    exit(0);
  }
  if (r(40) == 0) x = (int)r(1400) - 50, y = (int)r(1100) - 30;
  e->x = (short)x, e->y = (short)y;
  if (getenv("TRACE")) printf("%ld: %u %d,%d down %d\n", left_, k, x, y, down), fflush(stdout);
  if (k < 45) {
    x += (int)r(41) - 20, y += (int)r(41) - 20;
    x = x < -20 ? -20 : x > D.w + 20 ? D.w + 20 : x, y = y < -20 ? -20 : y > D.h + 20 ? D.h + 20 : y;
    e->type = EV_MOVE, e->x = (short)x, e->y = (short)y;
  } else if (k < 75) {
    if (down) e->type = EV_UP, e->button = (unsigned char)(down - 1), down = 0;
    else e->button = r(4) == 0, e->type = EV_DOWN, down = e->button + 1;
  } else if (k < 80) e->type = EV_TICK;
  else if (down && k < 92) e->type = EV_TICK;
  else {
    e->type = EV_KEY;
    e->key = r(3) ? 32 + (int)r(95) : special[r(COUNT(special))];
    if (r(4) == 0) e->qual = quals[r(COUNT(quals))];
    if (e->qual == Q_PAD && r(2)) e->key = '0' + (int)r(10);
  }
  return 1;
}

static int wrong_; /* commands that did not do what they should */
static int in_command; /* nothing else happens then */
static int next(struct Ev *e) {
  if (in_command) { /* until something has been waiting for long */
    memset(e, 0, sizeof(*e));
    e->type = EV_KEY, e->key = KEY_ESC;
    return ++in_command % 3000 == 0;
  }
  memset(e, 0, sizeof(*e));
  e->x = (short)x, e->y = (short)y;
  if (pause_) {
    --pause_;
    e->type = EV_TICK;
    return 1;
  }
  if (keys && *keys) {
    e->type = EV_KEY;
    e->key = *keys == '\n' ? KEY_RET : (unsigned char)*keys;
    ++keys;
    return 1;
  }
  if (half) {
    e->type = EV_UP;
    e->button = (unsigned char)(half - 1);
    half = 0;
    return 1;
  }
  for (;;) {
    const char *s;
    if (at == end) {
      printf(wrong_ ? "%d commands went wrong\n" : "ok\n", wrong_);
      exit(wrong_ != 0);
    }
    s = *at++;
    switch (*s) {
      case 'd': case 'D': e->type = EV_DOWN, e->button = *s == 'D'; return 1;
      case 'u': case 'U': e->type = EV_UP, e->button = *s == 'U'; return 1;
      case 'c': case 'C': e->type = EV_DOWN, e->button = *s == 'C', half = e->button + 1; return 1;
      case '\'': keys = s + 1; return next(e);
      case 't': pause_ = atoi(s + 1); return next(e);
      case 'k': {
        int q = 0, k = 0;
        sscanf(s + 1, "%i,%i", &k, &q);
        e->type = EV_KEY, e->key = k, e->qual = q;
        return 1;
      }
      case 'p': snprintf(path, sizeof(path), "%s.ppm", s + 1), host_picture(path); break;
      case '?':
      case '!': {
        static char said[ANSWER + 200];
        int rc, want = -1;
        if (*s == '?') {
          want = atoi(s + 1);
          while (*s && *s != ' ') ++s;
        }
        in_command = 1;
        rc = rexx_do(s + 1, said);
        in_command = 0;
        if (want < 0 || rc != want) printf("%s -> %d %s\n", s + 1, rc, said);
        if (want >= 0 && rc != want) printf("  but it should have been %d\n", want), ++wrong_;
        break;
      }
      case '=': {
        FILE *f = fopen(s + 1, "wb");
        int i;
        fprintf(f, "P6\n%d %d\n255\n", P.w, P.h);
        for (i = 0; i < P.w * P.h; ++i) {
          const u32 c = P.rgb ? P.base[i] : C.rgb[P.base[i] & 255];
          fputc((int)(c >> 16 & 255), f), fputc((int)(c >> 8 & 255), f), fputc((int)(c & 255), f);
        }
        fclose(f);
        break;
      }
      default:
        if (sscanf(s, "%d,%d", &x, &y) != 2) printf("what is %s?\n", s), exit(2);
        e->type = EV_MOVE, e->x = (short)x, e->y = (short)y;
        return 1;
    }
  }
}

int main(int argc, char **argv) {
  if (argc > 3 && !strcmp(argv[1], "fuzz")) {
    seed = (unsigned)atoi(argv[2]);
    left_ = atol(argv[3]);
    host_caged = 1;
    host_events = fuzz;
    for (;;) app_run(0); /* it may have been left */
  }
  setvbuf(stdout, 0, _IOLBF, 0);
  at = argv + 2, end = argv + argc;
  if (argc == 3 && argv[2][0] == '@') {
    static char *lines[2000], text[100000];
    FILE *f = fopen(argv[2] + 1, "r");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    char *p = text;
    int k = 0;
    if (!n) return printf("there is no %s\n", argv[2] + 1), 2;
    fclose(f);
    for (; p && *p && k < 2000; p = strchr(p, '\n'), p = p ? *p = 0, p + 1 : 0)
      if (*p != '\n' && *p != ';') lines[k++] = p;
    at = lines, end = lines + k;
  }
  host_events = next;
  app_run(argc > 1 && argv[1][0] != '-' ? argv[1] : 0);
  printf("left\n");
  return 0;
}
