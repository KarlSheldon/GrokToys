/* RPL. The words are those of Real 3D, as far as scripts for it show what they do; the others, for what has no
 * such word there, are our own. All addresses that a script sees are places in one block of memory, so that a script
 * cannot reach anything else. Objects are numbers, which are looked up before they are used. */
#include "rpl.h"

struct RplHost rpl_host;
struct RplItem rpl_items[RPL_ITEMS];
int rpl_nitems;
struct UiWin ui_wins[UI_WINDOWS];

/* ---- memory ---- */

#define ROOM (1 << 20)       /* for variables and texts */
#define BASE 0x00100000u     /* the address of its first byte */
#define MAXWORDS 6000
#define MAXCODE 120000
#define STACK 8192
#define RETURNS 400
#define SLOTS 2000
#define WORD_BIT 0x20000000u /* addresses of words */
#define OBJ_BIT 0x50000000u  /* objects */
#define WIN_BIT 0x60000000u  /* windows and their gadgets */
#define FILE_BIT 0x70000000u

enum { K_RAW, K_INT, K_FLT, K_STR, K_OBJ }; /* what is known of a value: K_INT only for a number in the text, which may stand for a float */
enum { W_PRIM, W_COLON, W_DATA, W_CONST, W_TAG };
struct Word { char name[32]; int next, kind, hidden, at, does, nloc; u32 v; u8 k; };
struct Ret { int ip, slot, low, word; };
struct Loop { int i, to, out; };

static u8 *mem;
static int top_, low_;       /* free from top_ up to low_ */
static struct Word *words;
static int nwords, nprims, heads[512];
static int *code, ncode;
static u32 *st;
static u8 *sk;
static int sp;
static struct Ret rets[RETURNS];
static int nret;
static u32 slots[SLOTS];
static int slot_base, slot_top;
static struct Loop loops[64];
static int nloop;

static const char *bad;      /* what has gone wrong, or 0 */
static char trouble[240], where[PATH + 20];
static int line_no, steps, changed_scene, nested, running;

static void fail(const char *s) { if (!bad) bad = s; }
static int same_name(const char *a, const char *b) {
  while (*a && *a == *b) ++a, ++b;
  return *a == *b;
}
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int alike(const char *a, const char *b) {
  while (*a && low(*a) == low(*b)) ++a, ++b;
  return low(*a) == low(*b);
}
static int hash(const char *s) {
  u32 h = 5381;
  while (*s) h = h * 33 + (u32)low((u8)*s++);
  return (int)((h ^ h >> 9) & 511);
}
static u8 *place(u32 a, int n) { /* n bytes at the address of a script, or 0 */
  const u32 at = a - BASE;
  if (!mem || n < 0 || at >= ROOM || (u32)n > ROOM - at) {
    fail("That is no address in the memory of the script.");
    return 0;
  }
  return mem + at;
}
static u32 get_cell(u32 a) {
  const u8 *p = place(a, 4);
  return p ? r32(p) : 0;
}
static void put_cell(u32 a, u32 v) {
  u8 *p = place(a, 8); /* the last four bytes always stay 0 */
  if (p) p[0] = (u8)(v >> 24), p[1] = (u8)(v >> 16), p[2] = (u8)(v >> 8), p[3] = (u8)v;
}
static u32 allot(int n) { /* at the end of what is there, cleared */
  int i, at;
  top_ = (top_ + 3) & ~3;
  at = top_;
  if (n < 0 || n > low_ - at) {
    fail("The memory of the script is full.");
    return BASE;
  }
  for (i = 0; i < n; ++i) mem[at + i] = 0;
  top_ += n;
  return BASE + (u32)at;
}
static const char *str_of(u32 a) { /* always with an end: the last byte of the memory is never written */
  const u8 *p = place(a, 1);
  return p ? (const char *)p : "";
}
const char *rpl_string(int addr) {
  const u32 at = (u32)addr - BASE;
  return mem && at < ROOM ? (const char *)mem + at : "";
}
static u32 keep_str(const char *s, int n) {
  const u32 a = allot(n + 1);
  if (!bad) copy_mem(mem + (a - BASE), s, (u32)n);
  return a;
}

/* ---- the stack ---- */

union Bits { float f; u32 u; };
static u32 bits(float f) { union Bits b; b.f = f; return b.u; }
static float floats(u32 u) { union Bits b; b.u = u; return b.f; }
static int good(float f) { return f == f && f > -1e30f && f < 1e30f; }
static void push(u32 v, int k) {
  if (sp >= STACK) {
    fail("The stack is full.");
    return;
  }
  st[sp] = v, sk[sp++] = (u8)k;
}
static u32 pop(void) {
  if (sp <= 0) {
    fail("There is not enough on the stack.");
    return 0;
  }
  return st[--sp];
}
static int whole_of(float f) { return f > 2.1e9f ? 2100000000 : f < -2.1e9f ? -2100000000 : (int)f; }
static int popi(void) {
  const u32 v = pop();
  return sk[sp] == K_FLT ? whole_of(floats(v)) : (int)v;
}
static float popf(void) {
  const u32 v = pop();
  float f;
  if (sk[sp] == K_INT) return (float)(int)v;
  f = floats(v);
  return good(f) ? f : 0;
}
static void pushi(int v) { push((u32)v, K_RAW); }
static void pushf(float v) { push(bits(good(v) ? v : 0), K_FLT); }
static struct V popv(void) {
  struct V v;
  v.z = popf(), v.y = popf(), v.x = popf();
  return v;
}
static void pushv(struct V v) { pushf(v.x), pushf(v.y), pushf(v.z); }
static const char *pops(void) { return str_of(pop()); }

/* ---- objects ---- */

struct Hand { struct Obj *o; int next, seen; };
static struct Hand *hands;
static int nhands, room_hands, hand_heads[1024], age = 1;
static int obj_hash(const struct Obj *o) { return (int)(((u64)(unsigned long)o >> 4 ^ (u64)(unsigned long)o >> 13) & 1023); }
static void push_obj(struct Obj *o) {
  int i;
  if (!o) {
    push(0, K_OBJ);
    return;
  }
  for (i = hand_heads[obj_hash(o)]; i; i = hands[i].next)
    if (hands[i].o == o) break;
  if (!i) {
    if (nhands + 1 >= room_hands) {
      const int room = room_hands ? room_hands * 2 : 1024;
      struct Hand *h = mem_get((u32)room * sizeof(*h));
      if (!h) {
        fail(no_memory);
        return;
      }
      if (hands) copy_mem(h, hands, (u32)room_hands * sizeof(*h));
      mem_put(hands);
      hands = h, room_hands = room;
    }
    i = ++nhands;
    hands[i].o = o, hands[i].next = hand_heads[obj_hash(o)], hand_heads[obj_hash(o)] = i;
  }
  hands[i].seen = age;
  push(OBJ_BIT + (u32)i, K_OBJ);
}
static struct Obj *obj_of(u32 v) { /* 0 when it is none, or not there any more */
  const u32 i = v - OBJ_BIT;
  struct Obj *o;
  if (!v) return 0;
  if (i == 0 || i > (u32)nhands) {
    fail("That is no object.");
    return 0;
  }
  if (hands[i].seen != age) {
    for (o = world; o && o != hands[i].o; o = obj_walk(o, world)) {}
    if (!o) {
      fail("The object is not there any more.");
      return 0;
    }
    hands[i].seen = age;
  }
  return hands[i].o;
}
static struct Obj *need_obj(void) {
  struct Obj *o = obj_of(pop());
  if (!o) fail("There is no such object.");
  return o;
}
static int list_start(void) { /* of the objects on the stack down to the 0 below them: where the 0 is, or -1 */
  int i = sp - 1;
  while (i >= 0 && st[i]) --i;
  return i;
}
static int stale;
static void touched(void) { /* before a change */
  if (!(changed_scene & 1)) undo_mark(), changed_scene |= 1;
  stale = 1;
}
static void placed(void) { /* places as they are now, after changes */
  if (stale) scene_eval(now3);
  stale = 0;
}
static struct Obj *child(struct Obj *l, const char *s, int n) {
  struct Obj *o;
  for (o = l->sub; o; o = o->next) {
    int i = 0;
    while (i < n && o->name[i] == s[i]) ++i;
    if (i == n && !o->name[n]) return o;
  }
  return 0;
}
static struct Obj *by_path(const char *s) { /* from the top with a / in front, else from the current level. "/level" is the top itself, as there */
  struct Obj *o = *s == '/' ? world : here;
  int first = *s == '/';
  while (*s == '/') ++s;
  while (o && *s) {
    int n = 0;
    struct Obj *k;
    while (s[n] && s[n] != '/') ++n;
    k = child(o, s, n);
    if (!k && first && n == 5 && s[0] == 'l' && s[1] == 'e' && s[2] == 'v' && s[3] == 'e' && s[4] == 'l') k = world;
    o = k, s += n, first = 0;
    while (*s == '/') ++s;
  }
  return o;
}

/* What all words that make objects take last: colour, its fourth value, name, flags, "CEND". */
struct Look { u32 rgb; const char *name; };
static int look(struct Look *l, int coloured) {
  int c[4] = {0, 0, 0, 0}, i;
  if (sp <= 0 || !same_name(rpl_string((int)pop()), "CEND")) fail("The words that make objects want \"CEND\" last.");
  popi(), l->name = pops();
  for (i = coloured ? 3 : -1; i >= 0; --i) c[i] = popi();
  l->rgb = (u32)CLAMP(c[0], 0, 255) << 16 | (u32)CLAMP(c[1], 0, 255) << 8 | (u32)CLAMP(c[2], 0, 255);
  return !bad;
}
static void finish(struct Obj *o, const struct Look *l) { /* into the current level */
  if (!o) {
    fail("That object cannot be made.");
    return;
  }
  if (*l->name) obj_rename(o, l->name);
  o->rgb = o->nrgb = l->rgb;
  touched();
  obj_add(here, o);
  push_obj(o);
}
static struct Obj *flat_one(int type, const struct V *p, int n, struct V up) { /* an outline in its own plane; up: to the top, or 0 0 0 */
  struct Obj *o;
  struct V c = v3(0, 0, 0), no = v3(0, 0, 0), x, y, z;
  float size = 0;
  int i;
  if (n < 3 || !(o = obj_new(type, 0))) return 0;
  if (!obj_points(o, n, 1)) {
    obj_free(o);
    return 0;
  }
  for (i = 0; i < n; ++i) c = vadd(c, p[i]), no = vadd(no, vcross(p[i], p[(i + 1) % n]));
  c = vmul(c, 1 / (float)n), z = unit(no);
  for (i = 0; i < n; ++i) size = MAX(size, vlen(vsub(p[i], c)));
  if (size < 1e-9f) size = 1;
  x = vsub(p[1], p[0]), x = vmad(x, z, -vdot(x, z)), x = vlen(x) > 1e-9f ? unit(x) : aside(z), y = vcross(z, x);
  for (i = 0; i < n; ++i) {
    const struct V d = vmul(vsub(p[i], c), 1 / size);
    o->p[i] = v3(vdot(d, x), vdot(d, y), 0);
  }
  if (vlen(up) < 1e-9f) up = vmul(z, size);
  o->m = maxes(c, vmul(x, size), vmul(y, size), up);
  return o;
}
static struct Obj *round_one(struct V c, struct V a, struct V b, struct V top, float ratio) { /* tube or cone */
  const int cone = fabs1(ratio - 1) > 1e-3f;
  struct Obj *o = obj_new(cone ? T_CONE : T_TUBE, 0);
  if (!o) return 0;
  if (cone) o->par[0] = clampf(ratio, 0, 1);
  o->m = maxes(c, a, b, vsub(top, c));
  return o;
}
static struct Obj *with_points(int type, const struct V *p, int n) {
  struct Obj *o = obj_new(type, 0);
  int i;
  if (!o || !obj_points(o, n, 1)) {
    obj_free(o);
    return 0;
  }
  for (i = 0; i < n; ++i) o->p[i] = p[i], o->w[i] = n > 1 ? (float)i / (float)(n - 1) : 0;
  return o;
}
static struct V *pop_points(int n) { /* to be given back with mem_put */
  struct V *p;
  int i;
  if (bad) return 0;
  if (n < 1 || n > sp / 3) {
    fail("There are not so many points on the stack.");
    return 0;
  }
  p = mem_get((u32)n * sizeof(*p));
  if (!p) {
    fail(no_memory);
    return 0;
  }
  for (i = n - 1; i >= 0; --i) p[i] = popv();
  return p;
}

/* ---- files ---- */

#define FILES 8
static struct File { int used, n, room, at, can, dirty, past; u8 *d; char name[PATH]; } files[FILES]; /* can: 1 read, 2 write, 4 always at the end */
static struct File *file_of(u32 v) {
  const u32 i = v - FILE_BIT - 1;
  if (i >= FILES || !files[i].used) {
    fail("That is no open file.");
    return 0;
  }
  return &files[i];
}
static int file_shut(struct File *f) {
  int ok = 1;
  if (f->dirty) {
    const int h = f_open(f->name, 1);
    ok = h && (!f->n || f_write(h, f->d, f->n) == f->n);
    if (h) f_close(h);
  }
  mem_put(f->d);
  f->d = 0, f->used = f->dirty = 0;
  return ok;
}
static int file_room(struct File *f, int n) {
  u8 *d;
  int room = MAX(f->room, 1024);
  if (n <= f->room) return 1;
  while (room < n) room *= 2;
  d = mem_get((u32)room);
  if (!d) return 0;
  if (f->d) copy_mem(d, f->d, (u32)f->n);
  mem_put(f->d);
  f->d = d, f->room = room;
  return 1;
}
static int file_put(struct File *f, const u8 *p, int n) {
  int i;
  if (!(f->can & 2) || f->n > 64 << 20) return 0;
  if (f->can & 4) f->at = f->n;
  if (n > (64 << 20) || !file_room(f, f->at + n)) return 0;
  for (i = f->n; i < f->at; ++i) f->d[i] = 0;
  copy_mem(f->d + f->at, p, (u32)n);
  f->at += n, f->n = MAX(f->n, f->at), f->dirty = 1;
  return n;
}
static const char *our_name(const char *s, char *to) { /* the volume of Real 3D is where this program is */
  static const char *const theirs[] = {"r3d2:", "r3d3:", "r3d:", "real3d:"};
  int i, n;
  for (i = 0; i < COUNT(theirs); ++i) {
    for (n = 0; theirs[i][n] && low(s[n]) == theirs[i][n]; ++n) {}
    if (!theirs[i][n] && str_len(s) < PATH - 10) {
      str_add(str_add(to, "PROGDIR:"), s + n);
      return to;
    }
  }
  return s;
}

/* ---- what is printed ---- */

#define PRINTED 16000
static char printed[PRINTED + 1];
static int nprinted, printed_read;
static void print_n(const char *s, int n) {
  int i;
  if (printed_read) nprinted = printed_read = 0;
  if (n > PRINTED) s += n - PRINTED, n = PRINTED;
  if (nprinted + n > PRINTED) { /* the oldest goes */
    const int out = nprinted + n - PRINTED;
    for (i = out; i < nprinted; ++i) printed[i - out] = printed[i];
    nprinted -= out;
  }
  for (i = 0; i < n; ++i) printed[nprinted++] = s[i];
  printed[nprinted] = 0;
}
int rpl_has_printed(void) { return nprinted > 0 && !printed_read; }
const char *rpl_printed(void) {
  if (printed_read) nprinted = 0;
  printed[nprinted] = 0;
  printed_read = 1;
  return printed;
}

static char *value_text(char *to, u32 v, int k) {
  if (k == K_FLT) return str_float(to, floats(v), 4);
  if (k == K_STR) {
    const char *s = str_of(v);
    int n = MIN(str_len(s), 60);
    copy_mem(to, s, (u32)n), to[n] = 0;
    return to + n;
  }
  if (k == K_OBJ && v) {
    struct Obj *o = obj_of(v);
    return str_add(str_add(str_add(to, "<"), o ? o->name : "gone"), ">");
  }
  return str_num(to, (int)v);
}
static int format(const char *f, char *to, int room) { /* as in C; the values are on the stack, the last one on top. Returns the length */
  int n = 0, at, used, i;
  for (i = 0; f[i]; ++i) /* how many values */
    if (f[i] == '%') {
      if (f[i + 1] == '%') {
        ++i;
        continue;
      }
      ++n;
    }
  if (n > sp) {
    fail("There are fewer values than the text has % signs for.");
    return 0;
  }
  at = used = sp - n;
#define OUT(c) do { if (i < room - 1) to[i++] = (char)(c); } while (0)
  i = 0;
  while (*f) {
    char b[400];
    int left = 0, zero = 0, wide = 0, digits = -1, len, c, k;
    if (*f != '%') {
      OUT(*f);
      ++f;
      continue;
    }
    ++f;
    if (*f == '%') {
      OUT('%');
      ++f;
      continue;
    }
    for (;; ++f) {
      if (*f == '-') left = 1;
      else if (*f == '0') zero = 1;
      else if (*f != '+' && *f != ' ' && *f != '#') break;
    }
    for (; *f >= '0' && *f <= '9'; ++f) wide = MIN(wide * 10 + *f - '0', 200);
    if (*f == '.')
      for (++f, digits = 0; *f >= '0' && *f <= '9'; ++f) digits = MIN(digits * 10 + *f - '0', 200);
    while (*f == 'l' || *f == 'h' || *f == 'L') ++f;
    c = *f;
    if (c) ++f;
    k = sk[at];
    *b = 0;
    if (c == 's') {
      const char *s = str_of(st[at]);
      for (len = 0; s[len] && len < (digits >= 0 ? MIN(digits, 399) : 399); ++len) b[len] = s[len];
      b[len] = 0;
    } else if (c == 'c') b[0] = (char)st[at], b[1] = 0;
    else if (c == 'f' || c == 'g' || c == 'e') str_float(b, k == K_INT ? (float)(int)st[at] : floats(st[at]), digits >= 0 ? MIN(digits, 6) : 4);
    else if (c == 'x' || c == 'X') {
      int d = 1;
      while (d < 8 && st[at] >> (4 * d)) ++d;
      str_hex(b, st[at], d);
    }
    else str_num(b, k == K_FLT ? whole_of(floats(st[at])) : (int)st[at]);
    ++at;
    len = str_len(b);
    k = 0;
    if (!left) {
      if (zero && *b == '-') {
        OUT('-');
        k = 1;
      }
      for (c = len; c < wide; ++c) OUT(zero ? '0' : ' ');
    }
    for (; k < len; ++k) OUT(b[k]);
    if (left)
      for (; len < wide; ++len) OUT(' ');
  }
#undef OUT
  to[i] = 0;
  sp = used;
  return i;
}

/* ---- the words ---- */

enum {
  P_DUP, P_DROP, P_SWAP, P_OVER, P_ROT, P_PICK, P_NIP, P_TUCK, P_2DUP, P_2DROP, P_QDUP, P_DEPTH, P_CLEAR,
  P_ADD, P_SUB, P_MUL, P_DIV, P_MOD, P_ABS, P_NEG, P_MIN, P_MAX, P_AND, P_OR, P_XOR, P_INVERT, P_SHL, P_SHR, P_INC, P_DEC,
  P_EQ, P_NE, P_LT, P_GT, P_LE, P_GE, P_0EQ, P_0LT, P_0GT, P_NOT,
  P_FADD, P_FSUB, P_FMUL, P_FDIV, P_FABS, P_FNEG, P_FMIN, P_FMAX, P_FEQ, P_FLT, P_FGT, P_FLE, P_FGE, P_SQRT, P_SIN, P_COS, P_TAN, P_ATAN2, P_EXP, P_LN, P_POW, P_ITOF, P_FTOI, P_RANDOM, P_SEED,
  P_VADD, P_VSUB, P_VSCALE, P_VDOT, P_VCROSS, P_VLEN, P_VUNIT, P_VDUP, P_VDROP, P_VSWAP, P_VFETCH, P_VSTORE, P_NOISE,
  P_FETCH, P_STORE, P_CFETCH, P_CSTORE, P_FFETCH, P_FSTORE, P_PSTORE, P_ALLOT, P_HERE, P_COMMA, P_ERASE, P_MOVEMEM,
  P_COMPARE, P_LEN, P_CPY, P_CAT, P_NCPY, P_NCAT, P_SPRINTF, P_ATOI, P_ATOF, P_PUTS, P_EMIT, P_CR, P_DOT, P_FDOT, P_DOTS,
  P_EXECUTE, P_LOAD, P_ADDMENU, P_DATETIME, P_WORDS,
  P_FOPEN, P_FCLOSE, P_FEOF, P_FGETS, P_FPUTS, P_FREAD, P_FWRITE, P_FSEEK, P_FTELL, P_REMOVE, P_SCANDIR,
  P_GETFLT, P_GETINT, P_GETSTR, P_GETFILE, P_GETKEY, P_TELL,
  P_GETSEL, P_SELECT, P_LOCK, P_FIND, P_CURRENT, P_HERELEVEL, P_MAKENAME, P_NAME, P_DELETE, P_COPY, P_PARENT, P_CHILD, P_NEXT, P_TYPE, P_COG, P_BOUNDS, P_GETRGB, P_SETRGB, P_FLAGS, P_SETFLAGS,
  P_NPOINTS, P_GETPOINT, P_SETPOINT, P_MATERIAL,
  P_MMOVE, P_MROTATE, P_MSCALE, P_CSDEF, P_CSROT, P_CSSCALE, P_CSMOVE, P_CSFIT,
  P_LEVEL, P_CUBE, P_PYRAMID, P_CYLINDER, P_RECT, P_POLYGON, P_POLYHEDRON, P_SPHERE, P_ELLIPSOID, P_CONE, P_CURVE, P_LIGHT, P_CAMERA,
  P_FRAME, P_SETFRAME, P_KEY, P_DRAW, P_NYX, P_HOOK,
  P_WINDOW, P_BUTTON, P_CHECKBOX, P_STRGAD, P_TEXTGAD, P_SLIDER, P_MX, P_SETATTRS, P_GETATTRS, P_DELETEUI, P_REALIZE,
  /* these work on the text that follows, or on the word that is being built */
  P_COLON, P_SEMI, P_VARIABLE, P_FVARIABLE, P_VVARIABLE, P_STRING, P_CONSTANT, P_FCONSTANT, P_BUILDS, P_DOES, P_PARAM, P_ENDPARAM, P_ADDRESS,
  P_IF, P_ELSE, P_ENDIF, P_BEGIN, P_UNTIL, P_WHILE, P_REPEAT, P_AGAIN, P_DO, P_LOOP, P_PLUSLOOP, P_I, P_J, P_LEAVE, P_EXIT, P_RECURSE, P_FORGET
};
static const struct { const char *name; int p; } prims[] = {
    {"DUP", P_DUP}, {"DROP", P_DROP}, {"SWAP", P_SWAP}, {"OVER", P_OVER}, {"ROT", P_ROT}, {"PICK", P_PICK}, {"NIP", P_NIP}, {"TUCK", P_TUCK}, {"2DUP", P_2DUP}, {"2DROP", P_2DROP}, {"?DUP", P_QDUP},
    {"DEPTH", P_DEPTH}, {"CLEAR", P_CLEAR}, {"+", P_ADD}, {"-", P_SUB}, {"*", P_MUL}, {"/", P_DIV}, {"MOD", P_MOD}, {"ABS", P_ABS}, {"NEG", P_NEG}, {"NEGATE", P_NEG}, {"MIN", P_MIN}, {"MAX", P_MAX},
    {"AND", P_AND}, {"OR", P_OR}, {"XOR", P_XOR}, {"INVERT", P_INVERT}, {"LSHIFT", P_SHL}, {"RSHIFT", P_SHR}, {"1+", P_INC}, {"1-", P_DEC}, {"=", P_EQ}, {"<>", P_NE}, {"<", P_LT}, {">", P_GT}, {"<=", P_LE}, {">=", P_GE},
    {"0=", P_0EQ}, {"0<", P_0LT}, {"0>", P_0GT}, {"NOT", P_NOT}, {"F+", P_FADD}, {"F-", P_FSUB}, {"F*", P_FMUL}, {"F/", P_FDIV}, {"FABS", P_FABS}, {"FNEG", P_FNEG}, {"FNEGATE", P_FNEG}, {"FMIN", P_FMIN}, {"FMAX", P_FMAX},
    {"F=", P_FEQ}, {"F<", P_FLT}, {"F>", P_FGT}, {"F<=", P_FLE}, {"F>=", P_FGE}, {"SQRT", P_SQRT}, {"FSQRT", P_SQRT}, {"SIN", P_SIN}, {"FSIN", P_SIN}, {"COS", P_COS}, {"FCOS", P_COS}, {"TAN", P_TAN}, {"ATAN2", P_ATAN2},
    {"EXP", P_EXP}, {"LN", P_LN}, {"POW", P_POW}, {"ITOF", P_ITOF}, {"FTOI", P_FTOI}, {"RANDOM", P_RANDOM}, {"SEED", P_SEED}, {"V+", P_VADD}, {"V-", P_VSUB}, {"V*", P_VSCALE}, {"VDOT", P_VDOT}, {"VCROSS", P_VCROSS},
    {"VLEN", P_VLEN}, {"VUNIT", P_VUNIT}, {"VDUP", P_VDUP}, {"VDROP", P_VDROP}, {"VSWAP", P_VSWAP}, {"V@", P_VFETCH}, {"V!", P_VSTORE}, {"VFETCH", P_VFETCH}, {"VSTORE", P_VSTORE}, {"NOISE", P_NOISE},
    {"@", P_FETCH}, {"!", P_STORE}, {"FETCH", P_FETCH}, {"STORE", P_STORE}, {"C@", P_CFETCH}, {"C!", P_CSTORE}, {"CFETCH", P_CFETCH}, {"CSTORE", P_CSTORE}, {"F@", P_FFETCH}, {"F!", P_FSTORE}, {"FFETCH", P_FFETCH}, {"FSTORE", P_FSTORE},
    {"+!", P_PSTORE}, {"ALLOT", P_ALLOT}, {"HERE", P_HERE}, {",", P_COMMA}, {"ERASE", P_ERASE}, {"CMOVE", P_MOVEMEM}, {"COMPARE", P_COMPARE}, {"LEN", P_LEN}, {"CPY", P_CPY}, {"CAT", P_CAT}, {"NCPY", P_NCPY}, {"NCAT", P_NCAT},
    {"SPRINTF", P_SPRINTF}, {"ATOI", P_ATOI}, {"ATOF", P_ATOF}, {"PUTS", P_PUTS}, {"EMIT", P_EMIT}, {"CR", P_CR}, {".", P_DOT}, {"F.", P_FDOT}, {".S", P_DOTS}, {"EXECUTE", P_EXECUTE}, {"LOAD", P_LOAD}, {"ADDMENU", P_ADDMENU},
    {"DATETIME", P_DATETIME}, {"WORDS", P_WORDS}, {"FOPEN", P_FOPEN}, {"FCLOSE", P_FCLOSE}, {"FEOF", P_FEOF}, {"FGETS", P_FGETS}, {"FPUTS", P_FPUTS}, {"FREAD", P_FREAD}, {"FWRITE", P_FWRITE}, {"FSEEK", P_FSEEK}, {"FTELL", P_FTELL},
    {"REMOVE", P_REMOVE}, {"SCANDIR", P_SCANDIR}, {"GET_FLT", P_GETFLT}, {"GET_INT", P_GETINT}, {"GET_STR", P_GETSTR}, {"GET_FILE", P_GETFILE}, {"GET_KEY", P_GETKEY}, {"TELL", P_TELL},
    {"O_GETSEL", P_GETSEL}, {"O_SELECT", P_SELECT}, {"O_LOCK", P_LOCK}, {"O_FIND", P_FIND}, {"O_CURRENT", P_CURRENT}, {"O_HERE", P_HERELEVEL}, {"O_MAKENAME", P_MAKENAME}, {"O_NAME", P_NAME}, {"O_DELETE", P_DELETE}, {"O_COPY", P_COPY},
    {"O_PARENT", P_PARENT}, {"O_CHILD", P_CHILD}, {"O_NEXT", P_NEXT}, {"O_TYPE", P_TYPE}, {"O_COG", P_COG}, {"O_BOUNDS", P_BOUNDS}, {"O_GETRGB", P_GETRGB}, {"O_SETRGB", P_SETRGB}, {"O_GETFLAGS", P_FLAGS}, {"O_SETFLAGS", P_SETFLAGS},
    {"O_POINTS", P_NPOINTS}, {"O_GETPOINT", P_GETPOINT}, {"O_SETPOINT", P_SETPOINT}, {"O_MATERIAL", P_MATERIAL}, {"M_MOVE", P_MMOVE}, {"M_ROTATE", P_MROTATE}, {"M_SCALE", P_MSCALE},
    {"CS_DEFINE", P_CSDEF}, {"CS_ROTATE", P_CSROT}, {"CS_SCALE", P_CSSCALE}, {"CS_TRANSLATE", P_CSMOVE}, {"CS_TRANSFABS", P_CSFIT},
    {"C_LEVEL", P_LEVEL}, {"C_CUBE", P_CUBE}, {"C_PYRAMID", P_PYRAMID}, {"C_CYLINDER", P_CYLINDER}, {"C_RECTANGLE", P_RECT}, {"C_POLYGON", P_POLYGON}, {"C_POLYHEDRON", P_POLYHEDRON}, {"C_SPHERE", P_SPHERE}, {"C_ELLIPSOID", P_ELLIPSOID},
    {"C_CONE", P_CONE}, {"C_CURVE", P_CURVE}, {"C_LIGHT", P_LIGHT}, {"C_CAMERA", P_CAMERA}, {"A_FRAME", P_FRAME}, {"A_SETFRAME", P_SETFRAME}, {"A_KEY", P_KEY}, {"lWR_ALL", P_DRAW}, {"NYX", P_NYX}, {"PRJ_SETHOOK", P_HOOK},
    {"UI_WINDOW", P_WINDOW}, {"UI_BUTTON", P_BUTTON}, {"UI_CHECKBOX", P_CHECKBOX}, {"UI_STRING", P_STRGAD}, {"UI_TEXT", P_TEXTGAD}, {"UI_SLIDER", P_SLIDER}, {"UI_MX", P_MX}, {"UI_SETATTRS", P_SETATTRS}, {"UI_GETATTRS", P_GETATTRS},
    {"UI_DELETE", P_DELETEUI}, {"UI_REALIZE", P_REALIZE},
    {":", P_COLON}, {";", P_SEMI}, {"VARIABLE", P_VARIABLE}, {"FVARIABLE", P_FVARIABLE}, {"VVARIABLE", P_VVARIABLE}, {"STRING", P_STRING}, {"CONSTANT", P_CONSTANT}, {"FCONSTANT", P_FCONSTANT}, {"<BUILDS", P_BUILDS}, {"DOES>", P_DOES},
    {"PARAM", P_PARAM}, {"ENDPARAM", P_ENDPARAM}, {"&", P_ADDRESS}, {"IF", P_IF}, {"ELSE", P_ELSE}, {"ENDIF", P_ENDIF}, {"THEN", P_ENDIF}, {"BEGIN", P_BEGIN}, {"UNTIL", P_UNTIL}, {"WHILE", P_WHILE}, {"REPEAT", P_REPEAT}, {"AGAIN", P_AGAIN},
    {"DO", P_DO}, {"LOOP", P_LOOP}, {"+LOOP", P_PLUSLOOP}, {"I", P_I}, {"J", P_J}, {"LEAVE", P_LEAVE}, {"EXIT", P_EXIT}, {"RECURSE", P_RECURSE}, {"FORGET", P_FORGET}};

enum { T_DONE = 0x55490000, T_DISABLED, T_CHECKED, T_STRING_, T_TEXT_, T_BORDER, T_MIN, T_MAX, T_LEVEL_, T_ACTIVE, T_LABELS };
static const struct { const char *name; u32 v; } consts[] = {
    {"UI_Done", T_DONE}, {"UI_Disabled", T_DISABLED}, {"UICB_Checked", T_CHECKED}, {"UIST_String", T_STRING_}, {"UITX_Text", T_TEXT_}, {"UITX_Border", T_BORDER}, {"UISL_Min", T_MIN}, {"UISL_Max", T_MAX}, {"UISL_Level", T_LEVEL_},
    {"UIMX_Active", T_ACTIVE}, {"UIMX_Labels", T_LABELS}, {"UIWM_Move", 1}, {"UIWM_LMBDown", 2}, {"UIWM_LMBUp", 3}, {"SEEK_SET", 0}, {"SEEK_CUR", 1}, {"SEEK_END", 2}, {"iLOCK_REMOVE", 0}, {"iLOCK_EXCL", 1}, {"iLOCK_SHARED", 2},
    {"TRUE", 1}, {"FALSE", 0}, {"NULL", 0}, {"OBJ_LEVEL", T_LEVEL}, {"OBJ_RECTANGLE", T_RECT}, {"OBJ_DISC", T_DISC}, {"OBJ_POLYGON", T_POLY}, {"OBJ_CUBE", T_BOX}, {"OBJ_POLYHEDRON", T_PRISM}, {"OBJ_PYRAMID", T_PYRAMID},
    {"OBJ_ELLIPSOID", T_BALL}, {"OBJ_CYLINDER", T_TUBE}, {"OBJ_CONE", T_CONE}, {"OBJ_HYPERBOLOID", T_HYPER}, {"OBJ_MESH", T_MESH}, {"OBJ_TRIANGLES", T_TRIS}, {"OBJ_LIGHT", T_LIGHT}, {"OBJ_CAMERA", T_CAMERA}, {"OBJ_MAPPING", T_MAP},
    {"OBJ_CURVE", T_CURVE}, {"OBJ_AXIS", T_AXIS}, {"OBJ_SKELETON", T_BONES}, {"OBJ_METHOD", T_METHOD}, {"OF_HIDE", F_HIDE}, {"OF_GHOST", F_GHOST}, {"OF_BOUNDS", F_BOUNDS}, {"OF_SMOOTH", F_SMOOTH}, {"OF_NOSHADOW", F_NOSHADOW}};

/* In the code: each step is two numbers. */
enum { O_LIT, O_CALL, O_PRIM, O_JMP, O_JZ, O_EXIT, O_LOCAL, O_NEW, O_PARAM, O_DO, O_LOOP, O_PLUSLOOP, O_LEAVE, O_DOES, O_LITINT, O_LITFLT, O_LITSTR };

static int word_new(const char *name, int kind, int at) {
  struct Word *w;
  int i, h;
  if (nwords >= MAXWORDS) {
    fail("There are too many words.");
    return 0;
  }
  w = &words[nwords];
  for (i = 0; i < 31 && name[i]; ++i) w->name[i] = name[i];
  w->name[i] = 0;
  h = hash(w->name);
  w->next = heads[h], w->kind = kind, w->at = at, w->does = -1, w->nloc = 0, w->v = 0, w->k = K_RAW, w->hidden = 0;
  heads[h] = nwords;
  return nwords++;
}
static int word_find(const char *name) { /* as it is written; words that are built in also in other letters */
  char n[32];
  int i;
  for (i = 0; i < 31 && name[i]; ++i) n[i] = name[i];
  n[i] = 0;
  for (i = heads[hash(n)]; i >= 0; i = words[i].next)
    if (!words[i].hidden && same_name(words[i].name, n)) return i;
  for (i = heads[hash(n)]; i >= 0; i = words[i].next)
    if (i < nprims && alike(words[i].name, n)) return i;
  return -1;
}
void rpl_end(void) {
  int i;
  for (i = 0; i < FILES; ++i)
    if (files[i].used) file_shut(&files[i]);
  mem_put(mem), mem_put(words), mem_put(code), mem_put(st), mem_put(sk), mem_put(hands);
  mem = 0, words = 0, code = 0, st = 0, sk = 0, hands = 0;
  nhands = room_hands = nwords = ncode = sp = rpl_nitems = 0;
  for (i = 0; i < 1024; ++i) hand_heads[i] = 0;
  for (i = 0; i < UI_WINDOWS; ++i) ui_wins[i].used = 0;
}
static int hook;
static struct M cs;
static int ready(void) {
  int i;
  if (mem) return 1;
  mem = mem_get(ROOM), words = mem_get(MAXWORDS * sizeof(*words)), code = mem_get(MAXCODE * sizeof(*code)), st = mem_get(STACK * 4), sk = mem_get(STACK);
  if (!mem || !words || !code || !st || !sk) {
    rpl_end();
    return 0;
  }
  for (i = 0; i < 512; ++i) heads[i] = -1;
  top_ = 0, low_ = ROOM - 4, nwords = ncode = sp = 0, hook = -1, cs = same;
  for (i = 0; i < COUNT(prims); ++i) word_new(prims[i].name, W_PRIM, prims[i].p);
  for (i = 0; i < COUNT(consts); ++i) words[word_new(consts[i].name, W_CONST, 0)].v = consts[i].v;
  nprims = nwords;
  return 1;
}
void rpl_reset(void) {
  if (running) return;
  rpl_end();
}

/* ---- running ---- */

static void exec(int ip);
static void interpret(const char *s, int n);
static const char *next_word(void);
static int user_word(u32 v) {
  const u32 i = v - WORD_BIT;
  if (!v || i >= (u32)nwords) {
    fail("That is no address of a word.");
    return -1;
  }
  return (int)i;
}
static void prim(int p);
static void call_word(int i) { /* to its end */
  const struct Word *w;
  if (i < 0 || bad) return;
  w = &words[i];
  if (w->kind == W_PRIM) {
    if (w->at >= P_COLON) fail("This word cannot be called from there.");
    else prim(w->at);
  } else if (w->kind == W_CONST) push(w->v, w->k);
  else if (w->kind == W_DATA && w->does < 0) push(w->v, K_RAW);
  else {
    if (++nested > 12) fail("The calls are too deep.");
    else {
      if (w->kind == W_DATA) push(w->v, K_RAW);
      exec(-1 - i);
    }
    --nested;
  }
}
static void enter(int i, int ip) { /* a word with a body */
  const struct Word *w = &words[i];
  struct Ret *r;
  int k;
  if (nret >= RETURNS || slot_top + w->nloc > SLOTS) {
    fail("The calls are too deep.");
    return;
  }
  r = &rets[nret++];
  r->ip = ip, r->slot = slot_base, r->low = low_, r->word = i;
  slot_base = slot_top, slot_top += w->nloc;
  for (k = slot_base; k < slot_top; ++k) slots[k] = 0;
}
static int leave_word(void) { /* returns where to go on */
  const struct Ret *r = &rets[--nret];
  slot_top = slot_base, slot_base = r->slot, low_ = r->low;
  return r->ip;
}
static void local_new(int slot, int n) { /* memory for a local variable, until the word ends */
  u32 *s = &slots[slot_base + slot];
  int i;
  n = (MAX(n, 0) + 3) & ~3;
  if (*s && get_cell(*s - 4) == (u32)n) { /* again, in a loop */
    for (i = 0; i < n; ++i) mem[*s - BASE + (u32)i] = 0;
    return;
  }
  if (n + 4 > low_ - top_ - 64) {
    fail("The memory of the script is full.");
    return;
  }
  low_ = (low_ - n - 4) & ~3;
  *s = BASE + (u32)low_ + 4;
  put_cell(*s - 4, (u32)n);
  for (i = 0; i < n; ++i) mem[low_ + 4 + i] = 0;
}
static void exec(int ip) { /* ip < 0: the word -1 - ip */
  const int base = nret, loop_base = nloop;
  if (ip < 0) {
    const int w = -1 - ip;
    ip = words[w].kind == W_DATA ? words[w].does : words[w].at;
    enter(w, -1);
  }
  while (!bad && ip >= 0) {
    const int op = code[ip], v = code[ip + 1];
    if ((++steps & 1023) == 0 && rpl_host.poll && !rpl_host.poll()) fail("Stopped.");
    ip += 2;
    switch (op) {
      case O_LIT: push((u32)v, K_RAW); break;
      case O_LITINT: push((u32)v, K_INT); break;
      case O_LITFLT: push((u32)v, K_FLT); break;
      case O_LITSTR: push((u32)v, K_STR); break;
      case O_PRIM: prim(v); break;
      case O_CALL: {
        const struct Word *w = &words[v];
        if (w->kind == W_CONST) push(w->v, w->k);
        else if (w->kind == W_DATA) {
          push(w->v, K_RAW);
          if (w->does >= 0) enter(v, ip), ip = w->does;
        } else enter(v, ip), ip = w->at;
        break;
      }
      case O_JMP: ip = v; break;
      case O_JZ:
        if (!pop()) ip = v;
        break;
      case O_EXIT:
        ip = nret > base ? leave_word() : -1;
        break;
      case O_LOCAL: push(slots[slot_base + v], K_RAW); break;
      case O_NEW: local_new(v, popi()); break;
      case O_PARAM: { /* v: first slot, and how many */
        int k = v & 0xFFFF;
        while (k-- > 0) {
          const u32 x = pop();
          const int isf = code[ip + 2 * k + 1];
          put_cell(slots[slot_base + (v >> 16) + k], isf && sp < STACK && sk[sp] == K_INT ? bits((float)(int)x) : x);
        }
        ip += 2 * (v & 0xFFFF);
        break;
      }
      case O_DO: {
        const int from = popi(), to = popi();
        if (nloop >= COUNT(loops)) {
          fail("There are too many loops inside of each other.");
          break;
        }
        if (from >= to) ip = v;
        else loops[nloop].i = from, loops[nloop].to = to, loops[nloop++].out = v;
        break;
      }
      case O_LOOP:
      case O_PLUSLOOP: {
        const int by = op == O_LOOP ? 1 : popi();
        struct Loop *l = &loops[nloop - 1];
        if (nloop <= loop_base) {
          fail("LOOP without DO.");
          break;
        }
        {
          const long long to = (long long)l->i + by;
          if (by < 0 ? to >= l->to : to < l->to) l->i = (int)to, ip = v;
          else --nloop;
        }
        break;
      }
      case O_LEAVE:
        if (nloop > loop_base) ip = loops[--nloop].out;
        break;
      case O_DOES: /* what follows is done by the word that <BUILDS has made */
        if (nwords > nprims) words[nwords - 1].does = v, words[nwords - 1].nloc = nret > base ? words[rets[nret - 1].word].nloc : 0;
        break;
      default: fail("The code is damaged."); break;
    }
  }
  while (nret > base) leave_word();
  nloop = MIN(nloop, loop_base);
}

static int compare(const char *a, const char *b) {
  while (*a && *a == *b) ++a, ++b;
  return (u8)*a < (u8)*b ? -1 : (u8)*a > (u8)*b;
}
static void text_to(u32 to, const char *s, int n, int add) { /* with its end, as in C; n: at most, or -1 */
  int at = add ? str_len(str_of(to)) : 0, len = str_len(s), i;
  u8 *p;
  if (bad) return;
  if (n >= 0) len = MIN(len, n);
  p = place(to, at + len + 1);
  if (!p) return;
  if ((u32)(to - BASE) + (u32)(at + len) >= ROOM - 4) {
    fail("The memory of the script is full.");
    return;
  }
  if ((const char *)p + at > s)
    for (i = len - 1; i >= 0; --i) p[at + i] = (u8)s[i];
  else
    for (i = 0; i < len; ++i) p[at + i] = (u8)s[i];
  p[at + len] = 0;
}
static int is_float(void) { return sp > 1 && (sk[sp - 1] == K_FLT || sk[sp - 2] == K_FLT); }

static void move_listed(const struct M *m, int fit) { /* the objects down to the 0; the matrix is in the current coordinate system */
  struct M back, k;
  int i, from = list_start();
  if (from < 0) from = -1;
  if (!fit) {
    if (!minv(&cs, &back)) {
      fail("The coordinate system is flat.");
      return;
    }
    k = mmul(m, &back), k = mmul(&cs, &k);
  }
  placed(), touched();
  for (i = from + 1; i < sp && !bad; ++i) {
    struct Obj *o = obj_of(st[i]);
    if (!o || o == world) continue;
    if (fit) { /* its own space becomes this one; it stays as large as it is */
      struct M to = cs, was = o->at;
      int c, r;
      for (c = 0; c < 3; ++c) {
        const float len = vlen(v3(was.a[0][c], was.a[1][c], was.a[2][c]));
        for (r = 0; r < 3; ++r) to.a[r][c] *= len;
      }
      if (!minv(&was, &back)) continue;
      k = mmul(&to, &back);
    }
    obj_move(o, &k);
  }
  sp = MAX(from, 0);
}
static void move_picked(const struct M *m) {
  struct Obj *o;
  placed(), touched();
  for (o = obj_picked(0); o; o = obj_picked(o)) obj_move(o, m);
}
static struct V middle_picked(void) {
  struct V lo = v3(FAR, FAR, FAR), hi = v3(-FAR, -FAR, -FAR), a, b;
  struct Obj *o;
  placed();
  for (o = obj_picked(0); o; o = obj_picked(o))
    if (obj_bounds(o, &a, &b)) lo = v3(MIN(lo.x, a.x), MIN(lo.y, a.y), MIN(lo.z, a.z)), hi = v3(MAX(hi.x, b.x), MAX(hi.y, b.y), MAX(hi.z, b.z));
  return lo.x > hi.x ? v3(0, 0, 0) : vmix(lo, hi, 0.5f);
}

/* ---- windows ---- */

static struct UiWin *win_of(u32 v) {
  const u32 w = (v - WIN_BIT) >> 8;
  if (w >= UI_WINDOWS || !ui_wins[w].used) {
    fail("That is no window.");
    return 0;
  }
  return &ui_wins[w];
}
static struct UiGad *gad_of(u32 v, struct UiWin **w) { /* 0 with a good window: the window itself */
  const int i = (int)(v & 255);
  *w = win_of(v);
  if (!*w || !i) return 0;
  if (i > (*w)->n) {
    fail("That is no gadget.");
    return 0;
  }
  return &(*w)->g[i - 1];
}
static void short_str(char *to, const char *s, int room) {
  int i;
  for (i = 0; s[i] && i < room - 1; ++i) to[i] = s[i];
  to[i] = 0;
}
int ui_labels(const struct UiGad *g) {
  int n = 0;
  while (g->labels && mem && n < 64) {
    const u32 at = (u32)g->labels + (u32)n * 4 - BASE;
    if (at + 4 > ROOM || !r32(mem + at)) break;
    ++n;
  }
  return n;
}
const char *ui_label(const struct UiGad *g, int i) {
  const u32 at = (u32)g->labels + (u32)i * 4 - BASE;
  return i >= 0 && i < ui_labels(g) ? rpl_string((int)r32(mem + at)) : "";
}
static void attrs(struct UiGad *g) { /* value, tag, value, tag, down to UI_Done */
  static struct UiGad none;
  int n = 0;
  if (!g) g = &none;
  for (; !bad && n < 40; ++n) {
    const u32 tag = pop();
    u32 v;
    int flt;
    if (tag == T_DONE || bad) return;
    v = pop();
    flt = sk[sp] == K_FLT;
    if (flt) v = (u32)whole_of(floats(v));
    switch (tag) {
      case T_DISABLED: g->off = v != 0; break;
      case T_CHECKED: g->v = v != 0; break;
      case T_STRING_:
      case T_TEXT_: short_str(g->s, str_of(v), sizeof(g->s)); break;
      case T_BORDER: g->border = v != 0; break;
      case T_MIN: g->lo = (int)v; break;
      case T_MAX: g->hi = (int)v; break;
      case T_LEVEL_:
      case T_ACTIVE: g->v = (int)v; break;
      case T_LABELS: g->labels = (int)v; break;
      default: fail("There is no such attribute, or UI_Done is missing."); return;
    }
  }
}
static void gad_new(int type) { /* UI_Done tags.. window callback left top w h label -- handle; UI_TEXT has no callback */
  static struct UiGad spare;
  struct UiGad g = {0}, *to;
  struct UiWin *w;
  const char *label = pops();
  u32 win;
  g.type = type, g.call = -1;
  g.h = popi(), g.w = popi(), g.y = popi(), g.x = popi();
  if (type != UG_TEXT) {
    const u32 c = pop();
    if (c) g.call = user_word(c);
  }
  win = pop(), w = bad ? 0 : win_of(win);
  g.hi = 100;
  attrs(&g);
  if (bad || !w) return;
  if (w->n >= UI_GADS) {
    fail("There are too many gadgets in this window.");
    return;
  }
  short_str(g.label, label, sizeof(g.label));
  to = bad ? &spare : &w->g[w->n++];
  *to = g;
  w->changed = 2;
  pushi((int)(WIN_BIT + (u32)((w - ui_wins) << 8) + (u32)w->n));
}
static const char *windows(void);
static const char *message_of(void) { /* with the place */
  char *p = trouble;
  if (!bad) return 0;
  if (*where) p = str_add(p, where);
  if (line_no) p = str_num(str_add(p, *where ? ", line " : "line "), line_no);
  if (*where || line_no) p = str_add(p, ":\n");
  str_add(p, bad);
  return trouble;
}
static const char *outside(int w, const u32 *v, const u8 *k, int n) { /* a call that does not come from the text of a script */
  const int was = sp, first = !running;
  const char *e;
  int i;
  if (!ready() || w < 0 || w >= nwords) return 0;
  if (first) bad = 0, *where = 0, line_no = 0, changed_scene = 0, stale = 1, nested = nret = nloop = slot_base = slot_top = 0, low_ = ROOM - 4;
  ++age, ++running;
  for (i = 0; i < n; ++i) push(v[i], k[i]);
  if (first) str_add(where, words[w].name);
  call_word(w);
  --running;
  sp = MIN(sp, was);
  ++age;
  e = message_of();
  if (first) bad = 0;
  if (!first) return e;
  placed();
  if (changed_scene && rpl_host.redraw) rpl_host.redraw();
  return e ? e : windows();
}
const char *rpl_call_gad(int wn, int gn) {
  const struct UiGad *g = &ui_wins[wn].g[gn];
  u32 v = (u32)g->v;
  u8 k = K_RAW;
  if (g->call < 0) return 0;
  if (g->type == UG_STRING && mem) {
    const u32 a = keep_str(g->s, str_len(g->s)); /* it stays: the script may keep its address */
    k = K_STR;
    return outside(g->call, &a, &k, 1);
  }
  return outside(g->call, &v, &k, g->type == UG_BUTTON ? 0 : 1);
}
const char *rpl_call_win(int w, int x, int y, int ev) {
  const u32 v[3] = {(u32)ev, (u32)x, (u32)y};
  static const u8 k[3] = {K_RAW, K_RAW, K_RAW};
  return ui_wins[w].call < 0 ? 0 : outside(ui_wins[w].call, v, k, 3);
}
int rpl_mouse(struct V at, int ev, const char **e) {
  static const u8 k[4] = {K_FLT, K_FLT, K_FLT, K_RAW};
  u32 v[4];
  *e = 0;
  if (!mem || hook < 0 || running) return 0;
  v[0] = bits(at.x), v[1] = bits(at.y), v[2] = bits(at.z), v[3] = (u32)ev;
  *e = outside(hook, v, k, 4);
  if (*e) hook = -1;
  return 1;
}
const char *rpl_item(int i) { return i >= 0 && i < rpl_nitems ? outside(rpl_items[i].word, 0, 0, 0) : 0; }

/* ---- what the words do ---- */

static void prim2(int p);
static void special(int p);
static void prim(int p) {
  u32 a, b;
  int i, j;
  float f;
  struct V v, w;
  switch (p) {
    case P_DUP: a = pop(), i = sk[sp], push(a, i), push(a, i); break;
    case P_DROP: pop(); break;
    case P_SWAP: a = pop(), i = sk[sp], b = pop(), j = sk[sp], push(a, i), push(b, j); break;
    case P_OVER:
    case P_PICK:
      i = p == P_OVER ? 1 : popi();
      if (i < 0 || i >= sp) fail("There is not enough on the stack.");
      else push(st[sp - 1 - i], sk[sp - 1 - i]);
      break;
    case P_ROT:
      if (sp < 3) fail("There is not enough on the stack.");
      else {
        const u8 k = sk[sp - 3];
        a = st[sp - 3];
        st[sp - 3] = st[sp - 2], sk[sp - 3] = sk[sp - 2], st[sp - 2] = st[sp - 1], sk[sp - 2] = sk[sp - 1], st[sp - 1] = a, sk[sp - 1] = k;
      }
      break;
    case P_NIP: a = pop(), i = sk[sp], pop(), push(a, i); break;
    case P_TUCK: a = pop(), i = sk[sp], b = pop(), j = sk[sp], push(a, i), push(b, j), push(a, i); break;
    case P_2DUP: a = pop(), i = sk[sp], b = pop(), j = sk[sp], push(b, j), push(a, i), push(b, j), push(a, i); break;
    case P_2DROP: pop(), pop(); break;
    case P_QDUP:
      if (sp > 0 && st[sp - 1]) push(st[sp - 1], sk[sp - 1]);
      else if (!sp) fail("There is not enough on the stack.");
      break;
    case P_DEPTH: pushi(sp); break;
    case P_CLEAR: sp = 0; break;
    case P_ADD: a = (u32)popi(), b = (u32)popi(), push(a + b, K_RAW); break;
    case P_SUB: a = (u32)popi(), b = (u32)popi(), push(b - a, K_RAW); break;
    case P_MUL: a = (u32)popi(), b = (u32)popi(), push(a * b, K_RAW); break;
    case P_DIV:
    case P_MOD:
      j = popi(), i = popi();
      if (!j) fail("Division by 0.");
      else if (j == -1) pushi(p == P_DIV ? (int)(0u - (u32)i) : 0);
      else pushi(p == P_DIV ? i / j : i % j);
      break;
    case P_ABS: i = popi(), pushi(i < 0 ? (int)(0u - (u32)i) : i); break;
    case P_NEG: push(0u - (u32)popi(), K_RAW); break;
    case P_MIN: i = popi(), j = popi(), pushi(MIN(i, j)); break;
    case P_MAX: i = popi(), j = popi(), pushi(MAX(i, j)); break;
    case P_AND: a = pop(), b = pop(), push(a & b, K_RAW); break;
    case P_OR: a = pop(), b = pop(), push(a | b, K_RAW); break;
    case P_XOR: a = pop(), b = pop(), push(a ^ b, K_RAW); break;
    case P_INVERT: push(~pop(), K_RAW); break;
    case P_SHL: a = pop(), b = pop(), push(a < 32 ? b << a : 0, K_RAW); break;
    case P_SHR: a = pop(), b = pop(), push(a < 32 ? b >> a : 0, K_RAW); break;
    case P_INC: push((u32)popi() + 1, K_RAW); break;
    case P_DEC: push((u32)popi() - 1, K_RAW); break;
    case P_EQ:
    case P_NE:
    case P_LT:
    case P_GT:
    case P_LE:
    case P_GE: {
      int r;
      if (is_float()) { const float y = popf(), x = popf(); r = x < y ? -1 : x > y; }
      else { const int y = popi(), x = popi(); r = x < y ? -1 : x > y; }
      pushi(p == P_EQ ? !r : p == P_NE ? r != 0 : p == P_LT ? r < 0 : p == P_GT ? r > 0 : p == P_LE ? r <= 0 : r >= 0);
      break;
    }
    case P_0EQ:
    case P_NOT: pushi(!pop()); break;
    case P_0LT: a = pop(), pushi(sk[sp] == K_FLT ? floats(a) < 0 : (int)a < 0); break;
    case P_0GT: a = pop(), pushi(sk[sp] == K_FLT ? floats(a) > 0 : (int)a > 0); break;
    case P_FADD: f = popf(), pushf(popf() + f); break;
    case P_FSUB: f = popf(), pushf(popf() - f); break;
    case P_FMUL: f = popf(), pushf(popf() * f); break;
    case P_FDIV:
      f = popf();
      if (f == 0) fail("Division by 0.");
      else pushf(popf() / f);
      break;
    case P_FABS: pushf(fabs1(popf())); break;
    case P_FNEG: pushf(-popf()); break;
    case P_FMIN: f = popf(); { const float g = popf(); pushf(MIN(f, g)); } break;
    case P_FMAX: f = popf(); { const float g = popf(); pushf(MAX(f, g)); } break;
    case P_FEQ: f = popf(), pushi(popf() == f); break;
    case P_FLT: f = popf(), pushi(popf() < f); break;
    case P_FGT: f = popf(), pushi(popf() > f); break;
    case P_FLE: f = popf(), pushi(popf() <= f); break;
    case P_FGE: f = popf(), pushi(popf() >= f); break;
    case P_SQRT: pushf(root(popf())); break;
    case P_SIN: pushf(fsin(clampf(popf(), -1e5f, 1e5f))); break;
    case P_COS: pushf(fcos(clampf(popf(), -1e5f, 1e5f))); break;
    case P_TAN: {
      const float x = clampf(popf(), -1e5f, 1e5f), q = fcos(x);
      pushf(fabs1(q) < 1e-7f ? 1e7f : fsin(x) / q);
      break;
    }
    case P_ATAN2: f = popf(), pushf(fatan2(popf(), f)); break;
    case P_EXP: pushf(fexp(clampf(popf(), -80, 69))); break;
    case P_LN:
      f = popf();
      if (f <= 0) fail("LN of 0 or less.");
      else pushf(flog(f));
      break;
    case P_POW: {
      const float e = popf(), x = popf();
      if (x < 0 && e != (float)whole(e)) fail("POW of a number below 0.");
      else if (x < 0) pushf(whole(e) & 1 ? -fpow(-x, e) : fpow(-x, e));
      else if (x == 0) pushf(e == 0 ? 1.0f : 0.0f);
      else pushf(e * flog(x) > 69 ? 1e29f : fpow(x, e));
      break;
    }
    case P_ITOF: a = pop(), pushf(sk[sp] == K_FLT ? floats(a) : (float)(int)a); break;
    case P_FTOI: pushi(whole_of(popf())); break;
    case P_RANDOM: pushf(frnd()); break;
    case P_SEED: seed3 = pop() | 1; break;
    case P_VADD: v = popv(), pushv(vadd(popv(), v)); break;
    case P_VSUB: v = popv(), pushv(vsub(popv(), v)); break;
    case P_VSCALE: f = popf(), pushv(vmul(popv(), f)); break;
    case P_VDOT: v = popv(), pushf(vdot(popv(), v)); break;
    case P_VCROSS: v = popv(), w = popv(), pushv(vcross(w, v)); break;
    case P_VLEN: pushf(vlen(popv())); break;
    case P_VUNIT: pushv(unit(popv())); break;
    case P_VDUP: v = popv(), pushv(v), pushv(v); break;
    case P_VDROP: pop(), pop(), pop(); break;
    case P_VSWAP: v = popv(), w = popv(), pushv(v), pushv(w); break;
    case P_VFETCH: a = pop(), pushf(floats(get_cell(a))), pushf(floats(get_cell(a + 4))), pushf(floats(get_cell(a + 8))); break;
    case P_VSTORE: a = pop(), v = popv(), put_cell(a, bits(v.x)), put_cell(a + 4, bits(v.y)), put_cell(a + 8, bits(v.z)); break;
    case P_NOISE: { /* vPos fMin fMax fPower iOctaves -- vResult */
      const int oct = popi(), n = CLAMP(oct, 1, 10);
      const float e = popf(), hi = popf(), lo = popf();
      v = popv();
#define ONE(d) (lo + (hi - lo) * fpow(clampf(clouds(vadd(v, v3(d, d * 1.7f, -d)), n), 1e-6f, 1), clampf(e, 0.01f, 20)))
      pushf(ONE(0.0f)), pushf(ONE(31.4f)), pushf(ONE(77.7f));
#undef ONE
      break;
    }
    case P_FETCH: push(get_cell(pop()), K_RAW); break;
    case P_STORE: a = pop(), b = pop(), put_cell(a, b); break;
    case P_CFETCH: { const u8 *q = place(pop(), 1); pushi(q ? *q : 0); break; }
    case P_CSTORE: {
      u8 *q;
      a = pop(), b = (u32)popi(), q = place(a, 1);
      if (q && a - BASE < ROOM - 4) *q = (u8)b;
      break;
    }
    case P_FFETCH: pushf(floats(get_cell(pop()))); break;
    case P_FSTORE: a = pop(), f = popf(), put_cell(a, bits(f)); break;
    case P_PSTORE: a = pop(), b = (u32)popi(), put_cell(a, get_cell(a) + b); break;
    case P_ALLOT:
      i = popi();
      if (i < 0) fail("ALLOT of less than 0.");
      else allot(i);
      break;
    case P_HERE: push(BASE + (u32)((top_ + 3) & ~3), K_RAW); break;
    case P_COMMA: b = pop(), a = allot(4); if (!bad) put_cell(a, b); break;
    case P_ERASE: {
      u8 *q;
      i = popi(), q = place(pop(), i);
      for (j = 0; q && j < i; ++j) q[j] = 0;
      break;
    }
    case P_MOVEMEM: { /* from to n */
      u8 *q, *r;
      i = popi(), a = pop(), b = pop(), q = place(a, i), r = place(b, i);
      if (!q || !r || a - BASE + (u32)i > ROOM - 4) break;
      if (a > b) for (j = i - 1; j >= 0; --j) q[j] = r[j];
      else for (j = 0; j < i; ++j) q[j] = r[j];
      break;
    }
    case P_COMPARE: { const char *t = pops(), *s = pops(); pushi(compare(s, t)); break; }
    case P_LEN: pushi(str_len(pops())); break;
    case P_CPY: { /* source destination */ a = pop(); { const char *s = pops(); text_to(a, s, -1, 0); } break; }
    case P_CAT: { a = pop(); { const char *s = pops(); text_to(a, s, -1, 1); } break; }
    case P_NCPY: /* destination source n */
    case P_NCAT: {
      const char *s;
      i = popi(), s = pops(), a = pop();
      text_to(a, s, MAX(i, 0), p == P_NCAT);
      break;
    }
    case P_SPRINTF: {
      static char t[2000];
      const char *s;
      a = pop(), s = pops();
      format(s, t, sizeof(t));
      text_to(a, t, -1, 0);
      break;
    }
    case P_ATOI: {
      const char *s = pops();
      int neg = 0;
      for (i = 0; *s == ' '; ++s) {}
      if (*s == '-') neg = 1, ++s;
      for (; *s >= '0' && *s <= '9' && i < 200000000; ++s) i = i * 10 + *s - '0';
      pushi(neg ? -i : i);
      break;
    }
    case P_ATOF: pushf(str_float_val(pops())); break;
    case P_PUTS: {
      static char t[2000];
      const char *s = pops();
      if (!bad) print_n(t, format(s, t, sizeof(t)));
      break;
    }
    case P_EMIT: { const char ch = (char)popi(); print_n(&ch, 1); break; }
    case P_CR: print_n("\n", 1); break;
    case P_DOT: { char t[100], *q; a = pop(), i = sk[sp]; if (bad) break; q = value_text(t, a, i); *q++ = ' ', print_n(t, (int)(q - t)); break; }
    case P_FDOT: { char t[40], *q = str_float(t, popf(), 4); *q++ = ' ', print_n(t, (int)(q - t)); break; }
    case P_DOTS:
      for (i = MAX(sp - 20, 0); i < sp; ++i) { char t[100], *q = value_text(t, st[i], sk[i]); *q++ = ' ', print_n(t, (int)(q - t)); }
      break;
    case P_EXECUTE: i = user_word(pop()); call_word(i); break;
    case P_WORDS:
      for (i = nwords - 1; i >= 0; --i) {
        print_n(words[i].name, str_len(words[i].name)), print_n(i == nprims ? "\nBuilt in:\n" : " ", i == nprims ? 11 : 1);
      }
      print_n("\n", 1);
      break;
    case P_I:
    case P_J:
      i = nloop - (p == P_I ? 1 : 2);
      if (i < 0) fail("I and J are for inside of a DO loop.");
      else pushi(loops[i].i);
      break;
    case P_BUILDS: special(P_BUILDS); break;
    default: prim2(p); break;
  }
}
static void nyx_command(void) { /* "line" -- answer rc */
  static char t[4400];
  const char *s = pops();
  int rc;
  if (bad) return;
  *t = 0;
  placed();
  rc = rpl_host.command ? rpl_host.command(s, t) : 20;
  ++age, stale = 1; /* anything may be gone */
  push(keep_str(t, str_len(t)), K_STR);
  pushi(rc);
}
static void load(const char *name) {
  char b[PATH];
  const char *s = our_name(name, b), *e = name;
  while (*name) {
    if (*name == '/' || *name == ':') e = name + 1;
    ++name;
  }
  if (alike(e, "ui.rpl")) return; /* what it defines is built in */
  {
    int n;
    u8 *d = file_read(s, &n);
    char keep[sizeof(where)];
    const int was = line_no;
    if (!d) {
      static char t[PATH + 40];
      short_str(t, "This file cannot be read: ", sizeof(t));
      short_str(t + str_len(t), s, PATH);
      fail(t);
      return;
    }
    if (++nested > 12) fail("The files load each other.");
    else {
      str_add(keep, where), short_str(where, e, sizeof(where)), line_no = 1;
      interpret((const char *)d, n);
      if (!bad) str_add(where, keep), line_no = was;
    }
    --nested;
    mem_put(d);
  }
}
static void scandir(void) { /* sPaths sCallBack aData */
  const u32 data = pop();
  const int k = sk[sp];
  const char *s, *p;
  struct Dirent *e;
  int w, n, i;
  u32 a = pop();
  if (bad) return;
  w = (a & 0xF0000000u) == WORD_BIT ? user_word(a) : word_find(str_of(a)); /* its name, or its address */
  p = pops();
  if (w < 0) fail("There is no such word for SCANDIR.");
  if (bad) return;
  e = mem_get(1000 * sizeof(*e));
  if (!e) {
    fail(no_memory);
    return;
  }
  for (s = p; *s && !bad;) {
    char dir[PATH], file[PATH + 110], b[PATH];
    const char *d;
    for (n = 0; s[n] && s[n] != ';'; ++n)
      if (n < PATH - 1) dir[n] = s[n], dir[n + 1] = 0;
    if (!n) *dir = 0;
    s += n, s += *s == ';';
    d = our_name(dir, b);
    n = f_list(d, e, 1000);
    for (i = 0; i < n && !bad; ++i) {
      char *q = str_add(file, d);
      if (e[i].dir) continue;
      if (*d && q[-1] != ':' && q[-1] != '/') *q++ = '/', *q = 0;
      str_add(q, e[i].name);
      push(keep_str(file, str_len(file)), K_STR), push(data, k);
      call_word(w);
      if (popi() <= 0) {
        mem_put(e);
        return;
      }
    }
  }
  mem_put(e);
}
static void prim2(int p) {
  struct Look l;
  struct Obj *o = 0, *k;
  struct V a, b, c, d, *pt;
  u32 h;
  int i, n;
  struct File *f;
  switch (p) {
    case P_LOAD: load(pops()); break;
    case P_ADDMENU: { /* aWord "Menu/Item" */
      const char *s = pops();
      n = user_word(pop());
      if (bad) break;
      for (i = 0; i < rpl_nitems && !same_name(rpl_items[i].name, s); ++i) {}
      if (i == RPL_ITEMS) {
        fail("There are too many menu items of scripts.");
        break;
      }
      short_str(rpl_items[i].name, s, sizeof(rpl_items[i].name)), rpl_items[i].word = n;
      rpl_nitems = MAX(rpl_nitems, i + 1);
      break;
    }
    case P_DATETIME: {
      int t[6] = {0, 0, 0, 1, 1, 1978};
      if (rpl_host.clock) rpl_host.clock(t);
      for (i = 0; i < 6; ++i) pushi(t[i]);
      break;
    }
    case P_FOPEN: { /* sName sMode -- file or 0 */
      const char *m = pops(), *s = pops();
      char name[PATH];
      int can = *m == 'r' ? 1 : *m == 'w' ? 2 : *m == 'a' ? 6 : 0, old;
      for (i = 1; *m && m[i]; ++i) can |= m[i] == '+' ? 3 : 0;
      s = our_name(s, name);
      if (bad) break;
      for (i = 0; i < FILES && files[i].used; ++i) {}
      if (!can || i == FILES || str_len(s) >= PATH || !*s) {
        pushi(0);
        break;
      }
      f = &files[i];
      f->d = 0, f->n = f->room = f->at = f->dirty = f->past = 0, f->can = can;
      str_add(f->name, s);
      if (*m != 'w') {
        f->d = file_read(s, &n), old = f->d != 0;
        if (old) f->n = f->room = n;
        else if (*m == 'r') {
          pushi(0);
          break;
        }
      } else f->dirty = 1;
      f->used = 1;
      push(FILE_BIT + 1 + (u32)i, K_RAW);
      break;
    }
    case P_FCLOSE:
      if ((f = file_of(pop())) != 0) pushi(file_shut(f) ? 0 : -1);
      break;
    case P_FEOF:
      if ((f = file_of(pop())) != 0) pushi(f->past);
      break;
    case P_FTELL:
      if ((f = file_of(pop())) != 0) pushi(f->at);
      break;
    case P_FSEEK: { /* file offset origin */
      const int how = popi(), by = popi();
      int to;
      if (!(f = file_of(pop()))) break;
      to = (how == 1 ? f->at : how == 2 ? f->n : 0) + CLAMP(by, -(64 << 20), 64 << 20);
      if (to < 0 || to > 64 << 20) pushi(-1);
      else f->at = to, f->past = 0, pushi(0);
      break;
    }
    case P_FGETS: { /* sBuf iMax file -- s or 0: with the end of the line, as in C */
      u8 *q;
      int most;
      f = file_of(pop()), most = popi(), h = pop();
      if (bad || !f) break;
      q = place(h, MAX(most, 1));
      if (!q || h - BASE + (u32)MAX(most, 1) > ROOM - 4) {
        fail("There is no room for the line.");
        break;
      }
      for (n = 0; n < most - 1 && f->can & 1 && f->at < f->n;) {
        q[n] = f->d[f->at++];
        if (q[n++] == '\n') break;
      }
      if (f->at >= f->n && (!n || q[n - 1] != '\n')) f->past = 1;
      q[n] = 0;
      push(n ? h : 0, K_STR);
      break;
    }
    case P_FPUTS: { /* s file */
      const char *s;
      f = file_of(pop()), s = pops();
      if (f && !bad) n = str_len(s), pushi(!n || file_put(f, (const u8 *)s, n) ? 0 : -1);
      break;
    }
    case P_FREAD:
    case P_FWRITE: { /* sBuf iSize iCount file -- iCount */
      u8 *q;
      int size, count, all;
      f = file_of(pop()), count = popi(), size = popi(), h = pop();
      if (bad || !f) break;
      if (size < 1 || count < 0 || count > ROOM / size) {
        fail("There is no room for so much.");
        break;
      }
      all = size * count;
      q = place(h, all);
      if (!q || h - BASE + (u32)all > ROOM - 4) {
        fail("There is no room for so much.");
        break;
      }
      if (p == P_FREAD) {
        n = f->can & 1 ? CLAMP(f->n - f->at, 0, all) : 0;
        if (n < all) f->past = 1;
        n = n / size * size;
        if (n) copy_mem(q, f->d + f->at, (u32)n);
        f->at += n;
      } else n = all ? file_put(f, q, all) : 0;
      pushi(n / size);
      break;
    }
    case P_REMOVE: {
      char name[PATH];
      const char *s = our_name(pops(), name);
      if (!bad) pushi(f_delete(s) ? 0 : -1);
      break;
    }
    case P_SCANDIR: scandir(); break;
    case P_GETFLT:
    case P_GETINT: { /* var "text" -- ok */
      const char *s = pops();
      float v;
      h = pop();
      v = p == P_GETFLT ? floats(get_cell(h)) : (float)(int)get_cell(h);
      if (bad) break;
      i = rpl_host.number && rpl_host.number(s, &v, p == P_GETINT);
      if (i) put_cell(h, p == P_GETFLT ? bits(v) : (u32)whole_of(v));
      pushi(i != 0);
      break;
    }
    case P_GETSTR:
    case P_GETFILE: { /* sBuf iMax "text" -- ok */
      char t[PATH];
      const char *s = pops();
      int most = popi();
      most = MIN(most, PATH);
      h = pop();
      short_str(t, str_of(h), PATH);
      if (bad || most < 2) break;
      if (p == P_GETSTR) i = rpl_host.text && rpl_host.text(s, t, most);
      else i = rpl_host.file && rpl_host.file(s, t);
      if (i) text_to(h, t, most - 1, 0);
      pushi(i != 0);
      break;
    }
    case P_GETKEY: { /* "buttons" "text" -- which */
      const char *s = pops(), *bu = pops();
      if (!bad) pushi(rpl_host.question ? rpl_host.question(s, bu) : 1);
      break;
    }
    case P_TELL: {
      const char *s = pops();
      if (!bad && rpl_host.question) rpl_host.question(s, "OK");
      break;
    }

    case P_GETSEL:
      pushi(0);
      for (o = obj_picked(0); o; o = obj_picked(o))
        if (o != world) push_obj(o);
      break;
    case P_SELECT: /* 0 aObj.. 0 aObj.. : all others are not selected any more */
      obj_unpick();
      for (n = 0; n < 2 && sp > 0 && !bad; ++n) {
        while (sp > 0 && !bad) {
          h = pop();
          if (!h) break;
          if ((o = obj_of(h)) != 0) o->sel = 1;
        }
      }
      break;
    case P_LOCK: popi(); break; /* nobody else changes the scene while a script runs */
    case P_FIND: o = by_path(pops()), push_obj(o); break;
    case P_CURRENT: /* level -- the one before; 0 is the top */
      h = pop(), o = h ? obj_of(h) : world;
      if (!o) break;
      if (o->type != T_LEVEL) {
        fail("This is no level.");
        break;
      }
      k = here, here = o, push_obj(k);
      break;
    case P_HERELEVEL: push_obj(here); break;
    case P_MAKENAME: { /* aObj sName */
      const char *s = pops();
      if (!(o = need_obj())) break;
      touched(), obj_rename(o, s);
      break;
    }
    case P_NAME:
      if ((o = need_obj()) != 0) push(keep_str(o->name, str_len(o->name)), K_STR);
      break;
    case P_DELETE:
      o = need_obj();
      if (!o || bad) break;
      if (o == world) {
        fail("The top level stays.");
        break;
      }
      touched();
      if (obj_inside(here, o)) here = o->up;
      obj_out(o), obj_free(o), ++age;
      break;
    case P_COPY:
      if (!(o = need_obj())) break;
      if (o == world || !(k = obj_copy(o))) {
        fail(o == world ? "The top level cannot be copied." : no_memory);
        break;
      }
      touched(), obj_after(o, k), k->sel = 0, push_obj(k);
      break;
    case P_PARENT:
      if ((o = need_obj()) != 0) push_obj(o->up);
      break;
    case P_CHILD:
      if ((o = need_obj()) != 0) push_obj(o->sub);
      break;
    case P_NEXT:
      if ((o = need_obj()) != 0) push_obj(o->next);
      break;
    case P_TYPE:
      if ((o = need_obj()) != 0) pushi(o->type);
      break;
    case P_COG:
      if ((o = need_obj()) != 0) placed(), pushv(point(&o->by, obj_cog(o)));
      break;
    case P_BOUNDS: /* vLow vHigh */
      if (!(o = need_obj())) break;
      placed();
      if (!obj_bounds(o, &a, &b)) a = b = v3(0, 0, 0);
      pushv(a), pushv(b);
      break;
    case P_GETRGB:
      if ((o = need_obj()) != 0) pushi((int)(o->rgb >> 16 & 255)), pushi((int)(o->rgb >> 8 & 255)), pushi((int)(o->rgb & 255));
      break;
    case P_SETRGB: { /* aObj r g b: with what is in it */
      const int bl = popi(), gr = popi(), re = popi();
      if (!(o = need_obj())) break;
      touched();
      for (k = o; k; k = obj_walk(k, o)) k->rgb = (u32)CLAMP(re, 0, 255) << 16 | (u32)CLAMP(gr, 0, 255) << 8 | (u32)CLAMP(bl, 0, 255);
      break;
    }
    case P_FLAGS:
      if ((o = need_obj()) != 0) pushi((int)o->flags);
      break;
    case P_SETFLAGS: {
      const u32 all = F_HIDE | F_GHOST | F_BOUNDS | F_SMOOTH | F_NOSHADOW;
      h = (u32)popi();
      if (!(o = need_obj())) break;
      touched(), o->flags = (o->flags & ~all) | (h & all);
      break;
    }
    case P_NPOINTS:
      if ((o = need_obj()) != 0) pushi(o->nu * MAX(o->nv, 1));
      break;
    case P_GETPOINT:
    case P_SETPOINT: { /* aObj i -- v, in the world; aObj i v */
      if (p == P_SETPOINT) a = popv();
      i = popi();
      if (!(o = need_obj())) break;
      if (i < 0 || i >= o->nu * MAX(o->nv, 1)) {
        fail("The object has no such point.");
        break;
      }
      placed();
      if (p == P_GETPOINT) pushv(point(&o->at, o->p[i]));
      else {
        struct M back;
        touched();
        if (minv(&o->at, &back)) o->p[i] = point(&back, a);
      }
      break;
    }
    case P_MATERIAL: { /* aObj sName: of the scene, or of the library; over all of it */
      const char *s = pops();
      struct Mat m;
      if (!(o = need_obj())) break;
      n = mat_find(s);
      if (n < 0 && lib_find(s, &m)) n = mat_use(&m);
      if (n < 0) {
        fail("There is no such material.");
        break;
      }
      touched();
      if (o->type != T_LEVEL) { /* it gets a level of its own */
        struct Obj *q = obj_new(T_LEVEL, o->name);
        if (!q) {
          fail(no_memory);
          break;
        }
        obj_after(o, q), obj_out(o), obj_add(q, o), q->sel = o->sel, o->sel = 0, o = q;
      }
      for (k = o->sub; k && !(k->type == T_MAP && k->kind == MAP_ALL); k = k->next) {}
      if (!k) {
        k = obj_new(T_MAP, 0);
        if (!k) break;
        placed();
        k->kind = MAP_ALL, k->m = mmove(obj_cog(o)), k->up = o, k->next = o->sub, o->sub = k;
      }
      k->mat = n, obj_rename(k, mats[n].name);
      break;
    }

    case P_MMOVE: popi(), a = popv(); { const struct M m = mmove(a); move_picked(&m); } break; /* v flags */
    case P_MROTATE: { /* vAngles flags: about the middle of the selection */
      struct M m, x, y, z;
      popi(), a = popv(), c = middle_picked();
      x = mturn(c, v3(1, 0, 0), a.x * (PI / 180)), y = mturn(c, v3(0, 1, 0), a.y * (PI / 180)), z = mturn(c, v3(0, 0, 1), a.z * (PI / 180));
      m = mmul(&y, &x), m = mmul(&z, &m);
      move_picked(&m);
      break;
    }
    case P_MSCALE: popi(), a = popv(); { const struct M m = mscale(middle_picked(), a); move_picked(&m); } break;
    case P_CSDEF: { /* vX vY vZ vOrigin */
      struct M m, back;
      d = popv(), c = popv(), b = popv(), a = popv();
      m = maxes(d, a, b, c);
      if (bad) break;
      if (minv(&m, &back)) cs = m;
      else fail("The coordinate system is flat.");
      break;
    }
    case P_CSROT: { /* 0 aObj.. vDir fAngle */
      const float w = popf();
      a = popv();
      { const struct M m = mturn(v3(0, 0, 0), vlen(a) > 0 ? unit(a) : v3(0, 1, 0), clampf(w, -1e5f, 1e5f) * (PI / 180)); if (!bad) move_listed(&m, 0); }
      break;
    }
    case P_CSSCALE: a = popv(); { const struct M m = mscale(v3(0, 0, 0), a); if (!bad) move_listed(&m, 0); } break;
    case P_CSMOVE: a = popv(); { const struct M m = mmove(a); if (!bad) move_listed(&m, 0); } break;
    case P_CSFIT: move_listed(&same, 1); break;

    case P_LEVEL: /* iType sName iFlags "CEND" */
      if (!look(&l, 0)) break;
      n = popi();
      (void)n; /* kinds of levels are of no use for a script that makes one */
      if (!bad && (o = obj_new(T_LEVEL, 0)) != 0) l.rgb = o->rgb;
      if (!bad) finish(o, &l);
      break;
    case P_CUBE: /* corner, two neighbours of it, the third edge as a vector */
      if (!look(&l, 1)) break;
      d = popv(), c = vsub(popv(), v3(0, 0, 0)), b = popv(), a = popv();
      b = vsub(b, a), c = vsub(c, a);
      if (!bad && (o = obj_new(T_BOX, 0)) != 0) o->m = maxes(vmad(vmad(vmad(a, b, 0.5f), c, 0.5f), d, 0.5f), vmul(b, 0.5f), vmul(c, 0.5f), vmul(d, 0.5f));
      if (!bad) finish(o, &l);
      break;
    case P_PYRAMID: { /* corner, its two neighbours, the top */
      struct V q[4];
      if (!look(&l, 1)) break;
      d = popv(), c = popv(), b = popv(), a = popv();
      q[0] = a, q[1] = b, q[2] = vsub(vadd(b, c), a), q[3] = c;
      if (!bad) finish(flat_one(T_PYRAMID, q, 4, vsub(d, vmul(vadd(b, c), 0.5f))), &l);
      break;
    }
    case P_CYLINDER: { /* a coordinate system of its own: origin and three axes; then for both ends the centre and two radii */
      struct V g, t1;
      if (!look(&l, 1)) break;
      t1 = popv(), popv(), g = popv(), c = popv(), b = popv(), a = popv();
      for (i = 0; i < 4; ++i) popv();
      if (!bad) finish(round_one(a, b, c, g, vlen(b) > 1e-9f ? vlen(t1) / vlen(c) : 1), &l);
      break;
    }
    case P_RECT: /* corner, its two neighbours, the direction that it faces */
      if (!look(&l, 1)) break;
      d = popv(), c = popv(), b = popv(), a = popv();
      b = vmul(vsub(b, a), 0.5f), c = vmul(vsub(c, a), 0.5f);
      if (!bad && (o = obj_new(T_RECT, 0)) != 0) o->m = maxes(vadd(a, vadd(b, c)), b, c, vmul(unit(vcross(b, c)), MAX(vlen(b), 1e-6f)));
      if (!bad) finish(o, &l);
      break;
    case P_POLYGON:    /* points, the direction that it faces, how many */
    case P_POLYHEDRON: /* points, the way to the other end, how many */
      if (!look(&l, 1)) break;
      n = popi(), d = popv(), pt = pop_points(n);
      if (pt) finish(flat_one(p == P_POLYGON ? T_POLY : T_PRISM, pt, n, p == P_POLYGON ? v3(0, 0, 0) : d), &l), mem_put(pt);
      break;
    case P_SPHERE: { /* centre, radius */
      float r;
      if (!look(&l, 1)) break;
      r = popf(), a = popv();
      if (!bad && (o = obj_new(T_BALL, 0)) != 0) o->m = maxes(a, v3(r, 0, 0), v3(0, r, 0), v3(0, 0, r));
      if (!bad) finish(o, &l);
      break;
    }
    case P_ELLIPSOID: /* centre, three half axes */
      if (!look(&l, 1)) break;
      d = popv(), c = popv(), b = popv(), a = popv();
      if (!bad && (o = obj_new(T_BALL, 0)) != 0) o->m = maxes(a, b, c, d);
      if (!bad) finish(o, &l);
      break;
    case P_CONE: { /* centre of the base, top, radius */
      float r;
      struct V u;
      if (!look(&l, 1)) break;
      r = popf(), b = popv(), a = popv();
      u = unit(vsub(b, a)), c = aside(u);
      if (!bad) finish(round_one(a, vmul(c, r), vmul(vcross(u, c), r), b, 0), &l);
      break;
    }
    case P_CURVE: /* points, how many */
      if (!look(&l, 1)) break;
      n = popi(), pt = pop_points(n);
      if (pt && n < 2) fail("A curve has two points or more.");
      if (pt && !bad) {
        if ((o = with_points(T_CURVE, pt, n)) != 0) o->flags |= F_SPLINE;
        finish(o, &l);
      }
      mem_put(pt);
      break;
    case P_LIGHT:    /* place, brightness in percent */
    case P_CAMERA: { /* place, where it looks */
      struct V q[2];
      float bright = 100;
      if (!look(&l, 1)) break;
      if (p == P_LIGHT) bright = popf(), q[0] = popv(), q[1] = vadd(q[0], v3(0, 1, 0));
      else q[1] = popv(), q[0] = popv();
      if (bad || !(o = with_points(p == P_LIGHT ? T_LIGHT : T_CAMERA, q, 2))) break;
      if (p == P_LIGHT) o->kind = L_POINT, o->par[0] = clampf(bright, 0, 10000), o->par[1] = 40;
      else o->par[0] = 2, o->par[2] = 2;
      finish(o, &l);
      break;
    }

    case P_FRAME: pushi(whole_of(now3)); break;
    case P_SETFRAME: n = popi(), now3 = (float)CLAMP(n, 0, frames3), stale = 1, changed_scene |= 2; break;
    case P_KEY: { /* aObj: it is animated with keys, and has one here now. -- aObj, or the level around it */
      struct Obj *me;
      if (!(o = need_obj())) break;
      if (o == world) {
        fail("The top level cannot be animated.");
        break;
      }
      placed(), touched();
      me = method_around(o, ME_KEYS);
      if (!me) {
        for (k = o->type == T_LEVEL ? o->sub : 0; k && !(k->type == T_METHOD && k->kind == ME_KEYS); k = k->next) {}
        me = k ? k : animate(o, ME_KEYS);
      }
      if (!me || !key_add(me, now3)) fail(no_memory);
      else push_obj(me->up);
      break;
    }
    case P_DRAW: if (rpl_host.redraw) placed(), rpl_host.redraw(); break;
    case P_NYX: nyx_command(); break;
    case P_HOOK: h = pop(), n = h ? user_word(h) : -1; if (!bad) hook = n; break;

    case P_WINDOW: { /* UI_Done tags.. callback left top w h title -- window */
      struct UiWin *w;
      const char *s;
      static const struct UiWin none;
      for (i = 0; i < UI_WINDOWS && ui_wins[i].used; ++i) {}
      if (i == UI_WINDOWS) {
        fail("There are too many windows.");
        break;
      }
      w = &ui_wins[i], *w = none;
      s = pops(), w->h = popi(), w->w = popi();
      { /* with or without a place: a word is never a small number */
        h = pop();
        if (h && (h & 0xF0000000u) != WORD_BIT) w->y = sk[sp] == K_FLT ? whole_of(floats(h)) : (int)h, w->x = popi(), h = pop();
        else if (!h && sp > 0 && st[sp - 1] != T_DONE) w->x = popi(), h = pop();
      }
      w->call = h ? user_word(h) : -1;
      attrs(0);
      if (bad) break;
      short_str(w->title, s, sizeof(w->title));
      w->used = 1;
      push(WIN_BIT + (u32)(i << 8), K_RAW);
      break;
    }
    case P_BUTTON: gad_new(UG_BUTTON); break;
    case P_CHECKBOX: gad_new(UG_CHECK); break;
    case P_STRGAD: gad_new(UG_STRING); break;
    case P_TEXTGAD: gad_new(UG_TEXT); break;
    case P_SLIDER: gad_new(UG_SLIDER); break;
    case P_MX: gad_new(UG_MX); break;
    case P_SETATTRS: {
      struct UiWin *w;
      struct UiGad *g = gad_of(pop(), &w);
      if (bad) break;
      attrs(g);
      w->changed |= 1;
      break;
    }
    case P_GETATTRS: { /* UI_Done var tag var tag .. gadget */
      struct UiWin *w;
      struct UiGad *g = gad_of(pop(), &w);
      for (n = 0; n < 40 && !bad; ++n) {
        const u32 tag = pop();
        u32 to, v = 0;
        if (tag == T_DONE || bad) break;
        to = pop();
        if (!g) continue;
        switch (tag) {
          case T_DISABLED: v = (u32)g->off; break;
          case T_STRING_:
          case T_TEXT_: v = keep_str(g->s, str_len(g->s)); break;
          case T_BORDER: v = (u32)g->border; break;
          case T_MIN: v = (u32)g->lo; break;
          case T_MAX: v = (u32)g->hi; break;
          case T_CHECKED:
          case T_LEVEL_:
          case T_ACTIVE: v = (u32)g->v; break;
          case T_LABELS: v = (u32)g->labels; break;
          default: fail("There is no such attribute, or UI_Done is missing."); break;
        }
        if (!bad) put_cell(to, v);
      }
      break;
    }
    case P_DELETEUI: {
      struct UiWin *w;
      struct UiGad *g = gad_of(pop(), &w);
      if (bad) break;
      if (!g) w->used = w->shown = 0;
      else g->type = 0; /* the numbers of the others stay */
      w->changed = 2;
      break;
    }
    case P_REALIZE: {
      struct UiWin *w;
      gad_of(pop(), &w);
      if (!bad) w->shown = 1; /* when the script has ended, or is back in the window that it came from */
      break;
    }
    default: fail("This word cannot be used here."); break;
  }
}

/* ---- reading the text ---- */

static const char *src, *src_end;
static char token[512];
static int token_str;   /* it was in quotes */
static int space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == 0 || (u8)c == 0xA0; }
static const char *next_word(void) { /* 0 at the end */
  int n = 0;
  for (;;) {
    while (src < src_end && space(*src)) line_no += *src++ == '\n';
    if (src >= src_end) return 0;
    if (*src != '(') break;
    while (src < src_end && *src != ')' && *src != '\n') ++src; /* a remark, to the bracket or the end of the line */
    if (src < src_end && *src == ')') ++src;
  }
  token_str = *src == '"';
  if (token_str) {
    ++src;
    while (src < src_end && *src != '"') {
      int c = *src++;
      if (c == '\n') ++line_no;
      if (c == '\\' && src < src_end) {
        c = *src++;
        if (c == 'n') c = '\n';
        else if (c == 't') c = '\t';
      }
      if (n < (int)sizeof(token) - 1) token[n++] = (char)c;
    }
    if (src >= src_end) fail("The \" at the end of a text is missing.");
    else ++src;
  } else
    while (src < src_end && !space(*src) && *src != '"') {
      if (n < (int)sizeof(token) - 1) token[n++] = *src;
      ++src;
    }
  token[n] = 0;
  return token;
}
static int number(const char *s, u32 *v) { /* K_INT, K_FLT, or -1 */
  const char *p = s;
  int digits = 0, real = 0, neg = 0;
  u32 n = 0;
  if (*p == '-' || *p == '+') neg = *p++ == '-';
  if (p[0] == '0' && (p[1] | 32) == 'x' && p[2]) {
    for (p += 2; *p; ++p) {
      const int c = low(*p), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (d < 0) return -1;
      n = n << 4 | (u32)d;
    }
    *v = neg ? 0u - n : n;
    return K_INT;
  }
  for (; *p >= '0' && *p <= '9'; ++p) {
    n = n * 10 + (u32)(*p - '0');
    if (++digits > 9) real |= 2;
  }
  if (*p == '.')
    for (real |= 1, ++p; *p >= '0' && *p <= '9'; ++p) ++digits;
  if (!digits) return -1;
  if (*p == 'e' || *p == 'E') {
    const char *q = p + 1;
    if (*q == '-' || *q == '+') ++q;
    if (*q >= '0' && *q <= '9') {
      while (*q >= '0' && *q <= '9') ++q;
      p = q, real |= 1;
    }
  }
  if (*p == 'f' && real & 1 && !p[1]) ++p;
  if (*p) return -1;
  if (real & 1) {
    const float f = str_float_val(s);
    *v = bits(good(f) ? f : 0);
    return K_FLT;
  }
  *v = neg ? 0u - n : n;
  return K_INT;
}

/* what is being built */
static int building, temp;       /* a word; or only steps of a loop outside of a word, which are done at its end */
static struct { int what, at, leave; } blocks[40];
static int nblocks;
static struct { char name[32]; int isf; } locals[60];
static int nlocals, params_from;
enum { B_IF = 1, B_ELSE, B_BEGIN, B_WHILE, B_DO };
static int emit(int op, int v) { /* returns its place */
  if (ncode + 2 > MAXCODE) {
    fail("The program is too long.");
    return 0;
  }
  code[ncode] = op, code[ncode + 1] = v;
  ncode += 2;
  return ncode - 2;
}
static int open_block(int what, int at) {
  if (nblocks >= COUNT(blocks)) {
    fail("There are too many IFs and loops inside of each other.");
    return 0;
  }
  blocks[nblocks].what = what, blocks[nblocks++].at = at;
  return 1;
}
static int close_block(int what, int other) {
  if (!nblocks || (blocks[nblocks - 1].what != what && blocks[nblocks - 1].what != other)) {
    fail("IF, ELSE, ENDIF, BEGIN, UNTIL, WHILE, REPEAT, DO and LOOP do not fit together.");
    return 0;
  }
  return blocks[--nblocks].at;
}
static int temp_from;
static void start_temp(void) {
  if (building) return;
  building = temp = 1, temp_from = ncode, nlocals = 0;
}
static void stop_temp(void) { /* the loop is complete: do it */
  const int from = temp_from;
  const char *s = src, *e = src_end;
  if (!temp || nblocks || bad) return;
  emit(O_EXIT, 0);
  building = temp = 0;
  exec(from);
  
  src = s, src_end = e;
  if (nwords == nprims || !bad) { /* nothing points to it, unless words were made inside */
    int i, used = 0;
    for (i = nwords - 1; i >= nprims && !used; --i) used = words[i].does >= from || (words[i].kind == W_COLON && words[i].at >= from);
    if (!used) ncode = from;
  }
}
static int local_find(const char *s) {
  int i;
  for (i = nlocals - 1; i >= 0; --i)
    if (same_name(locals[i].name, s)) return i;
  return -1;
}
static void local_add(const char *s, int isf) {
  if (nlocals >= COUNT(locals)) {
    fail("There are too many variables in this word.");
    return;
  }
  short_str(locals[nlocals].name, s, sizeof(locals[0].name)), locals[nlocals].isf = isf;
  words[nwords - 1].nloc = ++nlocals;
}
static const char *name_next(void) {
  const char *s = next_word();
  if (!s || token_str || !*s) fail("A name is missing.");
  return s ? s : "";
}
static void special(int p) { /* words that read on, or build */
  int at, i;
  switch (p) {
    case P_COLON:
      if (building) {
        fail("A word cannot be defined inside of another one. Is a ; missing?");
        return;
      }
      name_next();
      if (bad) return;
      at = word_new(token, W_COLON, ncode);
      if (bad) return;
      words[at].hidden = 1, building = 1, temp = 0, nblocks = nlocals = 0, params_from = -1;
      return;
    case P_SEMI:
      if (!building || temp) {
        fail("; without :");
        return;
      }
      if (nblocks) {
        fail("An ENDIF, UNTIL, REPEAT or LOOP is missing before the ;");
        return;
      }
      emit(O_EXIT, 0);
      words[nwords - 1].hidden = 0, building = 0;
      return;
    case P_VARIABLE:
    case P_FVARIABLE:
    case P_VVARIABLE:
    case P_STRING:
      name_next();
      if (bad) return;
      if (building && !temp) { /* local */
        i = nlocals;
        local_add(token, p == P_FVARIABLE);
        if (p != P_STRING) emit(O_LIT, p == P_VVARIABLE ? 12 : 4);
        else emit(O_LITINT, 1), emit(O_PRIM, P_ADD); /* and its end */
        emit(O_NEW, i);
      } else {
        const int n = p == P_STRING ? popi() : p == P_VVARIABLE ? 12 : 4;
        u32 a;
        if (bad) return;
        if (n < 0) fail("STRING of less than 0.");
        a = allot(p == P_STRING ? n + 1 : n);
        if (!bad) at = word_new(token, W_DATA, 0), words[at].v = a;
      }
      return;
    case P_CONSTANT:
    case P_FCONSTANT:
      name_next();
      if (bad || (building && !temp)) {
        fail("CONSTANT is for outside of words.");
        return;
      }
      {
        const u32 v = p == P_FCONSTANT ? bits(popf()) : pop();
        const int k = p == P_FCONSTANT ? K_FLT : sp >= 0 && sp < STACK ? sk[sp] : K_RAW;
        if (bad) return;
        at = word_new(token, W_CONST, 0);
        if (!bad) words[at].v = v, words[at].k = (u8)k;
      }
      return;
    case P_BUILDS: /* when it runs, the next name in the text becomes a word with memory */
      if (building) {
        emit(O_PRIM, P_BUILDS);
        return;
      }
      name_next();
      if (bad) return;
      at = word_new(token, W_DATA, 0);
      if (!bad) words[at].v = allot(0);
      return;
    case P_DOES:
      if (!building || temp) {
        fail("DOES> is for inside of words.");
        return;
      }
      at = emit(O_DOES, 0), emit(O_EXIT, 0);
      if (!bad) code[at + 1] = ncode;
      return;
    case P_PARAM:
      if (!building || temp || params_from >= 0) {
        fail("PARAM comes once, at the start of a word.");
        return;
      }
      params_from = nlocals;
      return;
    case P_ENDPARAM:
      if (!building || temp || params_from < 0) {
        fail("ENDPARAM without PARAM.");
        return;
      }
      emit(O_PARAM, params_from << 16 | (nlocals - params_from));
      for (i = params_from; i < nlocals; ++i) emit(0, locals[i].isf);
      params_from = 9999;
      return;
    case P_ADDRESS:
      name_next();
      if (bad) return;
      at = word_find(token);
      if (at < 0) fail("There is no such word.");
      else if (building) emit(O_LIT, (int)(WORD_BIT + (u32)at));
      else push(WORD_BIT + (u32)at, K_RAW);
      return;
    case P_FORGET:
      name_next();
      if (bad || building) return;
      at = word_find(token);
      if (at < nprims) {
        fail(at < 0 ? "There is no such word." : "This word is built in.");
        return;
      }
      for (i = 0; i < 512; ++i)
        while (heads[i] >= at) heads[i] = words[heads[i]].next;
      nwords = at;
      if (hook >= at) hook = -1;
      for (i = rpl_nitems = 0; i < RPL_ITEMS; ++i) rpl_items[i].word = -1;
      for (i = 0; i < UI_WINDOWS; ++i) ui_wins[i].used = 0;
      return;
    case P_RECURSE:
      if (building && !temp) emit(O_CALL, nwords - 1);
      else fail("RECURSE is for inside of words.");
      return;
    case P_EXIT:
      if (building) {
        emit(O_EXIT, 0);
        return;
      }
      src = src_end; /* outside of words: the rest of the file is not read */
      return;
    default: break;
  }
  /* what follows jumps: outside of words it is collected until it is complete */
  start_temp();
  if (bad) return;
  switch (p) {
    case P_IF: open_block(B_IF, emit(O_JZ, 0)); break;
    case P_ELSE:
      at = close_block(B_IF, B_IF);
      if (bad) return;
      i = emit(O_JMP, 0), code[at + 1] = ncode, open_block(B_ELSE, i);
      break;
    case P_ENDIF:
      at = close_block(B_IF, B_ELSE);
      if (!bad) code[at + 1] = ncode;
      break;
    case P_BEGIN: open_block(B_BEGIN, ncode); break;
    case P_UNTIL:
      at = close_block(B_BEGIN, B_BEGIN);
      emit(O_JZ, at);
      break;
    case P_AGAIN:
      at = close_block(B_BEGIN, B_BEGIN);
      emit(O_JMP, at);
      break;
    case P_WHILE:
      if (!nblocks || blocks[nblocks - 1].what != B_BEGIN) close_block(B_BEGIN, B_BEGIN);
      else open_block(B_WHILE, emit(O_JZ, 0));
      break;
    case P_REPEAT:
      i = close_block(B_WHILE, B_WHILE);
      if (bad) return;
      at = close_block(B_BEGIN, B_BEGIN);
      emit(O_JMP, at);
      if (!bad) code[i + 1] = ncode;
      break;
    case P_DO: open_block(B_DO, emit(O_DO, 0)); break;
    case P_LOOP:
    case P_PLUSLOOP:
      at = close_block(B_DO, B_DO);
      if (bad) return;
      emit(p == P_LOOP ? O_LOOP : O_PLUSLOOP, at + 2);
      code[at + 1] = ncode;
      break;
    case P_LEAVE:
      for (i = nblocks - 1; i >= 0 && blocks[i].what != B_DO; --i) {}
      if (i < 0) fail("LEAVE without DO.");
      emit(O_LEAVE, 0);
      break;
    case P_I:
    case P_J: emit(O_PRIM, p); break;
    default: fail("This word cannot be used here."); break;
  }
  if (!nblocks) stop_temp();
}

static void interpret(const char *s, int n) {
  const char *const was = src, *const was_end = src_end;
  const int b = building, t = temp;
  building = temp = 0, nblocks = 0;
  if (b) fail("LOAD inside of a loop outside of words.");
  src = s, src_end = s + n;
  while (!bad && next_word()) {
    u32 v;
    int w, k;
    if (token_str) {
      const u32 a = keep_str(token, str_len(token));
      if (building) emit(O_LITSTR, (int)a);
      else push(a, K_STR);
      continue;
    }
    if (bad) break;
    if (building && !temp && (w = local_find(token)) >= 0) {
      emit(O_LOCAL, w);
      continue;
    }
    w = word_find(token);
    if (w >= 0) {
      const struct Word *d = &words[w];
      if (d->kind == W_PRIM && d->at >= P_COLON) special(d->at);
      else if (!building) call_word(w);
      else if (d->kind == W_PRIM) emit(O_PRIM, d->at);
      else emit(O_CALL, w);
      continue;
    }
    k = number(token, &v);
    if (k >= 0) {
      if (building) emit(k == K_INT ? O_LITINT : O_LITFLT, (int)v);
      else push(v, k);
      continue;
    }
    if (token[0] == '&' && token[1] && (w = word_find(token + 1)) >= 0) {
      if (building) emit(O_LIT, (int)(WORD_BIT + (u32)w));
      else push(WORD_BIT + (u32)w, K_RAW);
      continue;
    }
    {
      static char m[120];
      char *q = str_add(m, "There is no word ");
      short_str(q, token, 60);
      fail(m);
    }
  }
  if (!bad && building) fail(temp ? "An ENDIF, UNTIL, REPEAT or LOOP is missing." : "The ; of the last word is missing.");
  if (bad && building && !temp && nwords > nprims && words[nwords - 1].hidden) { /* not a half one */
    const int h = hash(words[nwords - 1].name);
    heads[h] = words[nwords - 1].next, ncode = words[nwords - 1].at, --nwords;
  }
  building = b, temp = t;
  src = was, src_end = was_end;
}

static const char *windows(void) { /* those that a script has shown, one after another */
  const char *e = 0;
  int i, k;
  for (k = 0; k < 20 && !e; ++k) {
    for (i = UI_WINDOWS - 1; i >= 0 && !(ui_wins[i].used && ui_wins[i].shown); --i) {}
    if (i < 0) break;
    ui_wins[i].shown = 0;
    if (!rpl_host.window) break;
    e = rpl_host.window(i);
    ui_wins[i].used = 0;
  }
  return e;
}
static const char *begin(const char *what) {
  if (running) return "A script is running already.";
  if (!ready()) return no_memory;
  bad = 0, line_no = 1, changed_scene = 0, nested = 0, nret = nloop = slot_base = slot_top = 0, low_ = ROOM - 4;
  short_str(where, what ? what : "", sizeof(where));
  ++age, running = stale = 1;
  return 0;
}
static const char *finish_run(int keep_stack) {
  const char *e = message_of();
  int i;
  for (i = 0; i < FILES; ++i)
    if (files[i].used && !keep_stack && !file_shut(&files[i])) {}
  if (bad) sp = 0;
  building = temp = nblocks = 0, running = 0, bad = 0;
  ++age;
  if (!obj_inside(here, world)) here = world;
  placed();
  if (changed_scene && rpl_host.redraw) rpl_host.redraw();
  return e;
}
static const char *run(const char *text, int n, const char *what, int keep) {
  static char kept[sizeof(trouble)];
  const char *e = begin(what);
  if (e) return e;
  interpret(text, n);
  e = finish_run(keep);
  if (!e) e = windows();
  if (e) short_str(kept, e, sizeof(kept)), e = kept;
  return e;
}
const char *rpl_run(const char *text, int n, const char *what) {
  const char *e;
  sp = 0;
  e = run(text, n, what, 0);
  sp = 0;
  return e;
}
const char *rpl_line(const char *line) { return run(line, str_len(line), 0, 1); } /* the stack stays for the next line */
const char *rpl_file(const char *name) {
  char b[PATH];
  const char *s = our_name(name, b), *e, *p;
  int n;
  u8 *d;
  if (running) return "A script is running already.";
  d = file_read(s, &n);
  if (!d) return "The script cannot be read.";
  for (p = e = name; *p; ++p)
    if (*p == '/' || *p == ':') e = p + 1;
  e = rpl_run((const char *)d, n, e);
  mem_put(d);
  return e;
}
const char *rpl_stack(char *to, int room) {
  char *p = to;
  int i;
  *to = 0;
  for (i = 0; i < sp && p - to < room - 100; ++i) {
    if (i) *p++ = ' ';
    p = value_text(p, st[i], sk[i]);
  }
  bad = 0;
  return to;
}
const char *rpl_eval(const char *text, char *result, int room) {
  const char *e;
  *result = 0;
  if (running) return "A script is running already.";
  sp = 0;
  if ((e = run(text, str_len(text), 0, 1)) != 0) return e;
  rpl_stack(result, room);
  sp = 0;
  return 0;
}
