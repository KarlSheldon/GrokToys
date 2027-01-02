/* NyxPatch: what Kickstart and Workbench 3.1 lack, added while the system starts.
 *
 * It works like SetPatch and runs right after it in S:Startup-Sequence: it puts its code in
 * place and ends. For now that is the mouse wheel. The wheel arrives as the keys $7A and $7B,
 * as from a NewMouse driver. An input handler in front of Intuition looks for the scroll bar
 * of the window under the pointer and turns the key into a short drag of its knob, so drawers,
 * file requesters, MultiView and everything else with a scroll bar follow the wheel. With Shift
 * it is the horizontal one, also when only that has something to scroll. Programs without a scroll bar there get the key itself.
 *
 * For every Amiga with Kickstart 2.04 or newer, so for the 68000.
 */
typedef unsigned int u32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#define L(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define W(p, o) (*(u16 *)((u8 *)(p) + (o)))
#define SW(p, o) (*(s16 *)((u8 *)(p) + (o)))
#define B(p, o) (*((u8 *)(p) + (o)))
#define U(p) ((u32)(p))
#define SysBase (*(void **)4)
#define CALL(base, off, ...) lib_call((void *)(base), (off), (const u32[6]){__VA_ARGS__}) /* d0, d1, a0-a3 */
extern u32 lib_call(void *base, int offset, const u32 *regs);
extern void handler_entry(void);

struct Event { struct Event *next; u8 class, subclass; u16 code, qual; s16 x, y; u32 sec, micro; } __attribute__((packed, aligned(2)));
struct Pixel { u8 *screen; s16 x, y; };
enum { RAWKEY = 1, RAWMOUSE = 2, NEWPOINTERPOS = 0x13, PIXEL = 1, LBUTTON = 0x68, WHEEL_UP = 0x7A, WHEEL_DOWN = 0x7B, Q_SHIFT = 3, Q_LEFT = 0x4000, Q_BUTTONS = 0x7000 };

static u8 *intuition, *layers;

void *memcpy(void *to, const void *from, u32 n) { /* the compiler calls these two */
  u8 *t = to;
  const u8 *f = from;
  while (n--) *t++ = *f++;
  return to;
}
void *memset(void *to, int c, u32 n) {
  u8 *t = to;
  while (n--) *t++ = (u8)c;
  return to;
}

/* The notches that one list of events can hold. They are done with when the handler is called again. */
#define SETS 8
static struct Set { struct Event e[5]; struct Pixel p[3]; } sets[SETS];

struct Bar { int x, y, size, knob, at; }; /* in the window: the middle of the knob; the length it moves in, its own, and where it is */

static int is_prop(const u8 *g) { /* a proportional gadget, of Intuition's old kind or an object of propgclass or a class made from it */
  static const char want[] = "propgclass";
  const u8 *c;
  const int type = W(g, 16) & 7;
  if (type != 5) return type == 3;
  for (c = (const u8 *)L(g, -4); c; c = (const u8 *)L(c, 24)) { /* the class and what it is made from */
    const char *const id = (const char *)L(c, 28);
    int i = 0;
    while (id && want[i] && id[i] == want[i]) ++i;
    if (!want[i]) return 1;
  }
  return 0;
}

/* A scroll bar of the window for this direction, 0 when there is none or nothing to scroll. */
static int find_bar(const u8 *win, int across, int mx, int my, struct Bar *best) {
  const u8 *g;
  int found = 0, nearest = 0x7FFF;
  for (g = (const u8 *)L(win, 62); g; g = (const u8 *)L(g, 0)) {
    const int flags = W(g, 12), w = SW(win, 8), h = SW(win, 10);
    int x = SW(g, 4), y = SW(g, 6), gw = SW(g, 8), gh = SW(g, 10), far;
    const u8 *p = (const u8 *)L(g, 34);
    struct Bar b;
    u32 body, pot;
    if (!is_prop(g) || !p || flags & 0x100) continue;
    if (!(W(p, 0) & (across ? 2 : 4))) continue;
    body = W(p, across ? 6 : 8), pot = W(p, across ? 2 : 4);
    if (body >= 0xFFFF) continue;
    if (flags & 0x10) x += w - 1;
    if (flags & 8) y += h - 1;
    if (flags & 0x20) gw += w;
    if (flags & 0x40) gh += h;
    if (L(win, 24) & 0x400 && !(W(g, 16) & 0x2000)) x += B(win, 54), y += B(win, 55);
    if (gw < 4 || gh < 4) continue;
    /* the one beside the pointer: a window can have several lists */
    far = across ? (mx >= x && mx < x + gw ? 0 : 1000) + (my < y ? y - my : my - y) : (my >= y && my < y + gh ? 0 : 1000) + (mx < x ? x - mx : mx - x);
    if (far >= nearest) continue;
    nearest = far;
    if (!(W(p, 0) & 8)) { /* its border */
      const int bx = W(p, 18), by = W(p, 20);
      x += bx, gw -= 2 * bx, y += by, gh -= 2 * by;
    }
    b.size = across ? gw : gh;
    b.knob = (int)((u32)b.size * body >> 16);
    if (b.knob < 6) b.knob = 6;
    if (b.knob > b.size) b.knob = b.size;
    b.at = (int)((u32)(b.size - b.knob) * pot / 0xFFFF);
    b.x = across ? x + b.at + b.knob / 2 : x + gw / 2;
    b.y = across ? y + gh / 2 : y + b.at + b.knob / 2;
    *best = b;
    found = b.size > b.knob;
  }
  return found;
}

static struct Event *turn(const struct Event *key, struct Set *s, struct Event **last) { /* 0: nothing here follows the wheel */
  u8 *screen, *win = 0;
  struct Bar b = {0, 0, 0, 0, 0};
  const int up = key->code == WHEEL_UP;
  int across = (key->qual & Q_SHIFT) != 0, mx, my, by, i;
  if (key->qual & Q_BUTTONS) return 0; /* something is being dragged */
  for (screen = (u8 *)L(intuition, 60); screen; screen = (u8 *)L(screen, 0))
    if (SW(screen, 16) >= 0) break; /* the first one that reaches up to the pointer */
  if (!screen) return 0;
  my = SW(screen, 16), mx = SW(screen, 18);
  {
    u8 *const info = screen + 224, *layer;
    if (!CALL(SysBase, -576, 0, 0, U(info + 24))) return 0; /* AttemptSemaphore: never wait here */
    layer = (u8 *)CALL(layers, -132, (u32)mx, (u32)my, U(info)); /* WhichLayer */
    if (layer) win = (u8 *)L(layer, 40);
    CALL(SysBase, -570, 0, 0, U(info + 24)); /* ReleaseSemaphore */
  }
  if (!win || L(win, 36)) return 0; /* or a requester is in it */
  if (!find_bar(win, across, mx - SW(win, 4), my - SW(win, 6), &b)) { /* a drawer that is only too narrow: sideways */
    if (across || !find_bar(win, 1, mx - SW(win, 4), my - SW(win, 6), &b)) return 0;
    across = 1;
  }
  by = b.knob / 4; /* a quarter of what is in sight */
  if (by < 1) by = 1;
  if (up) by = by > b.at ? -b.at : -by;
  else if (by > b.size - b.knob - b.at) by = b.size - b.knob - b.at;
  if (!by) { /* at the end: the key is used up */
    s->e[0] = *key;
    s->e[0].class = 0;
    *last = &s->e[0];
    return &s->e[0];
  }
  s->p[0].x = (s16)(b.x + SW(win, 4)), s->p[0].y = (s16)(b.y + SW(win, 6));
  s->p[1] = s->p[0];
  if (across) s->p[1].x = (s16)(s->p[1].x + by);
  else s->p[1].y = (s16)(s->p[1].y + by);
  s->p[2].x = (s16)mx, s->p[2].y = (s16)my;
  for (i = 0; i < 5; ++i) {
    struct Event *const e = &s->e[i];
    *e = *key;
    e->next = i < 4 ? e + 1 : 0;
    e->qual = (u16)(key->qual & ~(Q_SHIFT | 0x8000));
    if (i == 1 || i == 2) e->qual |= Q_LEFT;
    e->subclass = 0, e->code = 0, e->x = e->y = 0;
    if (i & 1) e->class = RAWMOUSE, e->code = i == 1 ? LBUTTON : LBUTTON | 0x80, e->qual |= 0x8000; /* relative: by nothing */
    else {
      struct Pixel *const p = &s->p[i / 2];
      p->screen = screen;
      e->class = NEWPOINTERPOS, e->subclass = PIXEL;
      *(struct Pixel **)(void *)&e->x = p;
    }
  }
  *last = &s->e[4];
  return &s->e[0];
}

u32 handler(struct Event *list) {
  struct Event **at = &list;
  int used = 0;
  while (*at) {
    struct Event *const e = *at;
    if (e->class == RAWKEY && (e->code == WHEEL_UP || e->code == WHEEL_DOWN) && used < SETS) {
      struct Event *last, *const first = turn(e, &sets[used], &last);
      if (first) {
        ++used;
        *at = first;
        last->next = e->next;
        at = &last->next;
        continue;
      }
    }
    at = &e->next;
  }
  return U(list);
}

/* ---- putting it in place ---- */

static u8 interrupt[22] __attribute__((aligned(4))), port[36] __attribute__((aligned(4))), request[48] __attribute__((aligned(4)));
static const char name[] = "NyxPatch";
static u8 mark[36] __attribute__((aligned(4))); /* a public port with our name: is it there already? */

int install(void) {
  u8 *const task = (u8 *)CALL(SysBase, -294, 0); /* FindTask */
  u8 *cli;
  if (W(SysBase, 20) < 37 || !L(task, 172)) return 20; /* from the Shell only */
  cli = (u8 *)(L(task, 172) << 2);
  CALL(SysBase, -132, 0); /* Forbid */
  if (CALL(SysBase, -390, 0, 0, 0, U(name))) { /* FindPort */
    CALL(SysBase, -138, 0);
    return 0;
  }
  B(mark, 8) = 4, B(mark, 14) = 2; /* NT_MSGPORT, PA_IGNORE */
  L(mark, 10) = U(name);
  CALL(SysBase, -354, 0, 0, 0, U(mark)); /* AddPort */
  CALL(SysBase, -138, 0);
  intuition = (u8 *)CALL(SysBase, -552, 37, 0, 0, U("intuition.library"));
  layers = (u8 *)CALL(SysBase, -552, 37, 0, 0, U("layers.library"));
  if (intuition && layers) {
    const int sig = (int)CALL(SysBase, -330, (u32)-1); /* AllocSignal */
    int ok = 0;
    B(port, 8) = 4, B(port, 15) = (u8)sig, L(port, 16) = U(task);
    L(port, 20) = U(port + 24), L(port, 24) = 0, L(port, 28) = U(port + 20);
    B(request, 8) = 5, L(request, 14) = U(port), W(request, 18) = sizeof(request);
    if (sig >= 0 && !CALL(SysBase, -444, 0, 0, U("input.device"), U(request))) { /* OpenDevice */
      B(interrupt, 8) = 2, B(interrupt, 9) = 51; /* NT_INTERRUPT; before Intuition, which has 50 */
      L(interrupt, 10) = U(name), L(interrupt, 18) = U(handler_entry);
      W(request, 28) = 9, L(request, 40) = U(interrupt); /* IND_ADDHANDLER */
      ok = !CALL(SysBase, -456, 0, 0, 0, U(request)); /* DoIO */
      CALL(SysBase, -450, 0, 0, 0, U(request)); /* CloseDevice: the handler stays */
    }
    if (sig >= 0) CALL(SysBase, -336, (u32)sig);
    if (ok) {
      L(cli, 60) = 0; /* cli_Module: the Shell does not unload us */
      return 0;
    }
  }
  CALL(SysBase, -360, 0, 0, 0, U(mark)); /* RemPort */
  return 20;
}
