/* The commands for ARexx, and for NYX in RPL. A part of main3.c. Where a command has a menu item, that is what happens.
 * Numbers are in the units of the scene and in degrees; x is to the right, y up, z towards us. */

enum {
  Y_NEW = -200, Y_OPEN, Y_INSERT, Y_SAVE, Y_EXPORT, Y_QUIT, Y_BALL, Y_BOX, Y_TUBE, Y_CONE, Y_HYPER, Y_DISC, Y_RECT, Y_TORUS, Y_POLYGON, Y_PRISM, Y_PYRAMID, Y_CURVE, Y_LINES, Y_BONES, Y_HELIX, Y_AXIS,
  Y_MESH, Y_LAMP, Y_SPOT, Y_SUN, Y_CAMERA, Y_LAND, Y_TREE, Y_FREE, Y_SELECT, Y_GROUP, Y_ENTER, Y_LEAVE, Y_CURSOR, Y_MOVE, Y_TURN, Y_SIZE, Y_COLOUR, Y_RENAME, Y_SETOBJECT,
  Y_MATERIAL, Y_SETMAT, Y_GETMAT, Y_MATS, Y_LIBRARY, Y_LOADMATS, Y_SAVEMATS, Y_PURGE, Y_SAVETEX, Y_FRAMES, Y_GOTO, Y_KEY, Y_DELKEY, Y_AUTOKEY, Y_ANIMATE, Y_SETMETHOD, Y_SOUND,
  Y_VIEW, Y_FOUR, Y_SOLID, Y_FIT, Y_ZOOM, Y_GRID, Y_SETRENDER, Y_BACK, Y_FOG, Y_RENDER, Y_ANIM, Y_OBJECTS, Y_SELECTED, Y_INFO, Y_BOUNDS, Y_FRAME, Y_GETCAM, Y_COUNT, Y_SCENE, Y_RPL, Y_RPLFILE,
  Y_ENDS_HERE
};
_Static_assert((int)Y_ENDS_HERE <= 0, "the numbers of ours and of the menus must not meet");

#define ONOFF "OFF/S,ON/S,TOGGLE/S"
#define XYZ "X/N/A,Y/N/A,Z/N/A,"
#define TOXYZ "TOX/N/A,TOY/N/A,TOZ/N/A,"
const struct Cmd app_cmds[] = {
    /* files */
    {"NEW", "FORCE/S", Y_NEW, 0}, {"OPEN", "FILE,FORCE/S", Y_OPEN, 0}, {"INSERT", "FILE", Y_INSERT, 0}, {"IMPORT", "FILE", Y_INSERT, 0}, {"SAVE", "FILE,FORCE/S", Y_SAVE, 0}, {"EXPORT", "FILE/A,FORCE/S", Y_EXPORT, 0},
    {"QUIT", "FORCE/S", Y_QUIT, 0}, {"ABOUT", "", C_ABOUT, 0}, {"UNDO", "", C_UNDO, 0}, {"REDO", "", C_REDO, 0},
    /* what there is to build with */
    {"BALL", XYZ "RADIUS/N/A,NAME/K", Y_BALL, 0}, {"SPHERE", XYZ "RADIUS/N/A,NAME/K", Y_BALL, 0}, {"BOX", XYZ "WIDTH/N/A,HEIGHT/N/A,DEPTH/N/A,NAME/K", Y_BOX, 0}, {"CUBE", XYZ "WIDTH/N/A,HEIGHT/N/A,DEPTH/N/A,NAME/K", Y_BOX, 0},
    {"TUBE", XYZ "RADIUS/N/A,LENGTH/N/A,AXIS/K,NAME/K", Y_TUBE, 0}, {"CYLINDER", XYZ "RADIUS/N/A,LENGTH/N/A,AXIS/K,NAME/K", Y_TUBE, 0}, {"CONE", XYZ "RADIUS/N/A,LENGTH/N/A,TOP/N,AXIS/K,NAME/K", Y_CONE, 0},
    {"HYPER", XYZ "RADIUS/N/A,LENGTH/N/A,WAIST/N,AXIS/K,NAME/K", Y_HYPER, 0}, {"DISC", XYZ "RADIUS/N/A,AXIS/K,NAME/K", Y_DISC, 0}, {"RECT", XYZ "WIDTH/N/A,HEIGHT/N/A,AXIS/K,NAME/K", Y_RECT, 0},
    {"TORUS", XYZ "RADIUS/N/A,THICK/N/A,AXIS/K,NAME/K", Y_TORUS, 0}, {"MESH", XYZ "WIDTH/N/A,HEIGHT/N/A,NU/N,NV/N,AXIS/K,NAME/K", Y_MESH, 0},
    {"POLYGON", "NAME/K,POINTS/F/A", Y_POLYGON, 0}, {"PRISM", "NAME/K,DEPTH/N/K,POINTS/F/A", Y_PRISM, 0}, {"PYRAMID", "NAME/K,DEPTH/N/K,POINTS/F/A", Y_PYRAMID, 0},
    {"CURVE", "NAME/K,CLOSED/S,POINTS/F/A", Y_CURVE, 0}, {"LINES", "NAME/K,CLOSED/S,POINTS/F/A", Y_LINES, 0}, {"BONES", "NAME/K,POINTS/F/A", Y_BONES, 0},
    {"HELIX", XYZ TOXYZ "RADIUS/N/A,TURNS/N,NAME/K", Y_HELIX, 0}, {"AXIS", XYZ TOXYZ "NAME/K", Y_AXIS, 0},
    {"LAMP", XYZ "BRIGHT/N,NAME/K", Y_LAMP, 0}, {"SPOT", XYZ TOXYZ "BRIGHT/N,ANGLE/N,NAME/K", Y_SPOT, 0}, {"SUN", XYZ TOXYZ "BRIGHT/N,NAME/K", Y_SUN, 0}, {"CAMERA", XYZ TOXYZ "ZOOM/N,NAME/K", Y_CAMERA, 0},
    {"LANDSCAPE", XYZ "WIDTH/N/A,DEPTH/N/A,HEIGHT/N,SEED/N/K,POINTS/N/K,ROUGH/N/K,WATER/N/K,NAME/K", Y_LAND, 0}, {"TREE", XYZ "HEIGHT/N/A,SEED/N/K,LEVELS/N/K,TWIGS/N/K,ANGLE/N/K,NAME/K", Y_TREE, 0},
    {"LATHE", "ANGLE/N,AROUND/N,NAME/K", Y_FREE, 0}, {"SWEEP", "NAME/K", Y_FREE, 0}, {"SKIN", "NAME/K", Y_FREE, 0}, {"EXTRUDE", "NAME/K", Y_FREE, 0},
    /* changes */
    {"SELECT", "NAME,ALL/S,NONE/S,OTHERS/S,ADD/S", Y_SELECT, 0}, {"DELETE", "", C_DELETE, 0}, {"COPY", "", C_COPY, 0}, {"PASTE", "", C_PASTE, 0}, {"DUPLICATE", "", C_DUP, 0},
    {"GROUP", "NAME", Y_GROUP, 0}, {"INTERSECT", "NAME", Y_GROUP, 0}, {"SUBTRACT", "NAME", Y_GROUP, 0}, {"UNGROUP", "", C_UNGROUP, 0}, {"ENTER", "NAME", Y_ENTER, 0}, {"LEAVE", "TOP/S", Y_LEAVE, 0}, {"INTOLEVEL", "", C_INTO, 0},
    {"CURSOR", "X/N/A,Y/N/A,Z/N/A", Y_CURSOR, 0}, {"MOVE", "X/N/A,Y/N/A,Z/N/A,TO/S", Y_MOVE, 0}, {"TURN", "X/N/A,Y/N/A,Z/N/A,CURSOR/S", Y_TURN, 0}, {"SIZE", "X/N/A,Y/N,Z/N,CURSOR/S", Y_SIZE, 0},
    {"COLOUR", "RED/N,GREEN/N,BLUE/N,RGB/K,NEW/S", Y_COLOUR, 0}, {"COLOR", "RED/N,GREEN/N,BLUE/N,RGB/K,NEW/S", Y_COLOUR, 0}, {"RENAME", "NAME/F/A", Y_RENAME, 0},
    {"SETOBJECT", "HIDE/K,GHOST/K,BOUNDS/K,SMOOTH/K,SHADOW/K,MATTE/K,FADE/N/K", Y_SETOBJECT, 0}, {"FINER", "", C_FINER, 0}, {"MESHTOCURVES", "", C_CURVES, 0}, {"TOTRIANGLES", "", C_TRIS, 0}, {"THROUGH", "", C_THROUGH, 0},
    {"ROUND", "", C_ROUND, 0}, {"CLOSE", "", C_CLOSE, 0}, {"REVERSE", "", C_REVERSE, 0}, {"SPLIT", "", C_SPLIT, 0},
    /* materials */
    {"MATERIAL", "NAME,FLAT/S,TUBE/S,BALL/S,DISC/S,AXIS/K", Y_MATERIAL, 0},
    {"SETMATERIAL", "NAME/A,COLOUR=COLOR/K,COLOUR2=COLOR2/K,COLOUR3=COLOR3/K,PATTERN/K,RELIEF/K,SCOPE/K,SCALE/N/K,PICTURE/K,SPEC/N/K,SHINE/N/K,MIRROR/N/K,CLEAR/N/K,BEND/N/K,FOG/N/K,BUMP/N/K,GLOW/N/K,A/N/K,B/N/K", Y_SETMAT, 0},
    {"GETMATERIAL", "NAME", Y_GETMAT, 0}, {"MATERIALS", "", Y_MATS, 0}, {"LIBRARY", "GROUP", Y_LIBRARY, 0}, {"LOADMATERIALS", "FILE/A", Y_LOADMATS, 0}, {"SAVEMATERIALS", "FILE/A,FORCE/S", Y_SAVEMATS, 0},
    {"PURGEMATERIALS", "", Y_PURGE, 0}, {"SAVETEXTURE", "FILE/A,MATERIAL,WIDTH/N/K,HEIGHT/N/K,FORCE/S", Y_SAVETEX, 0},
    /* motion */
    {"SETFRAMES", "FRAMES/N/A,RATE/N", Y_FRAMES, 0}, {"GOTO", "FRAME/N/A", Y_GOTO, 0}, {"KEY", "FRAME/N", Y_KEY, 0}, {"DELKEY", "FRAME/N", Y_DELKEY, 0}, {"AUTOKEY", ONOFF, Y_AUTOKEY, 0},
    {"ANIMATE", "KEYS/S,PATH/S,ROTATION/S,MORPH/S,SKELETON/S,SHRINK/S,GROUND/S,TIME/S", Y_ANIMATE, 0}, {"SETMETHOD", "START/N/K,END/N/K,TIMES/N/K,TURNS/N/K,PHASE/N/K", Y_SETMETHOD, 0}, {"PLAY", "", C_PLAY, 0},
    {"SOUND", "FILE,OFF/S,VOLUME/N/K,START/N/K,LOOP/S", Y_SOUND, 0},
    /* looking */
    {"VIEW", "TOP/S,FRONT/S,RIGHT/S,FREE/S,CAMERA/S,WINDOW/N/K,TURN/N/K,TILT/N/K", Y_VIEW, 0}, {"FOUR", ONOFF, Y_FOUR, 0}, {"SOLID", ONOFF, Y_SOLID, 0}, {"FIT", "SELECTED/S", Y_FIT, 0}, {"ZOOM", "IN/S,OUT/S", Y_ZOOM, 0},
    {"GRID", "SIZE/N,OFF/S,ON/S", Y_GRID, 0}, {"CAMERATOVIEW", "", C_CAM_HERE, 0},
    /* pictures */
    {"SETRENDER", "MODE/K,WIDTH/N/K,HEIGHT/N/K,AA/N/K,STEP/N/K,BOUNCES/N/K,AMBIENT/N/K,GAMMA/N/K,GLOW/K,FLARE/K,LENS/K,BLUR/N/K", Y_SETRENDER, 0}, {"SETBACKGROUND", "PLAIN/S,FADE/S,PICTURE/K,AROUND/K,SKY/K,GROUND/K", Y_BACK, 0},
    {"SETFOG", "FROM/N,TO/N,RGB/K,OFF/S", Y_FOG, 0}, {"RENDER", "FILE,FORCE/S,FROM/N/K,TO/N/K,QUALITY/N/K,HAM8/S,HAM6/S,COLOURS=COLORS/N/K,SHOW/S", Y_RENDER, 0},
    {"RENDERANIM", "FILE/A,FORCE/S,FROM/N/K,TO/N/K,NYXANIM/S,NYX24/S,HAM8/S,HAM6/S", Y_ANIM, 0}, {"SHOWPICTURE", "", C_PIC + PIC_SHOW, 0}, {"PLAYANIM", "", C_PIC + PIC_PLAY, 0},
    /* questions */
    {"GETOBJECTS", "NAME", Y_OBJECTS, 0}, {"GETSELECTED", "", Y_SELECTED, 0}, {"GETINFO", "NAME", Y_INFO, 0}, {"GETBOUNDS", "NAME", Y_BOUNDS, 0}, {"GETFRAME", "", Y_FRAME, 0}, {"GETCAMERA", "", Y_GETCAM, 0},
    {"COUNT", "", Y_COUNT, 0}, {"GETSCENE", "", Y_SCENE, 0},
    /* the language of Real 3D */
    {"RPL", "TEXT/F/A", Y_RPL, 0}, {"RPLFILE", "FILE/A", Y_RPLFILE, 0}, {0, 0, 0, 0}};

/* ---- help ---- */

static int wrong(char *result, const char *e) { return str_add(result, e), RC_ERROR; }
static int result_of(char *result, const char *e) { return e ? wrong(result, e) : 0; } /* e: of a file function */
static int there3(const char *name) {
  const int f = f_open(name, 0);
  if (f) f_close(f);
  return f != 0;
}
static int may_write3(const char *name, int force) { /* the user decides about a file that is there, unless the script does */
  int ok;
  if (force || !there3(name)) return 1;
  AN.on = 0;
  ok = ui_ask("There is a file of this name already.", "Overwrite", "Cancel");
  AN.on = 1;
  return ok;
}
static int may_lose3(int force) {
  int ok;
  if (force) return 1;
  AN.on = 0;
  ok = may_lose();
  AN.on = 1;
  return ok;
}
static u32 hex_rgb(const char *s) { /* FF8000, #FF8000, $FF8000, 0xFF8000 */
  u32 v = 0;
  if (s[0] == '0' && (s[1] | 32) == 'x') s += 2;
  while (*s == '#' || *s == '$') ++s;
  for (; *s; ++s) {
    const int c = *s | 32;
    if (*s >= '0' && *s <= '9') v = v << 4 | (u32)(*s - '0');
    else if (c >= 'a' && c <= 'f') v = v << 4 | (u32)(c - 'a' + 10);
    else break;
  }
  return v & RGB_MASK;
}
static int name_in(const char *const *names, int n, const char *s) { /* -1: not there */
  int i;
  for (i = 0; i < n; ++i)
    if (str_same(names[i], s)) return i;
  return -1;
}
static int is_on(const char *s) { return str_same(s, "ON") || str_same(s, "YES") || (*s == '1' && !s[1]); }
static int fits(const char *name, const char *form) { /* as it is, or with * or #? at its end: all that begin so */
  int n = str_len(form), i;
  if (n && form[n - 1] == '*') --n;
  else if (n > 1 && form[n - 1] == '?' && form[n - 2] == '#') n -= 2;
  else return str_same(name, form);
  for (i = 0; i < n; ++i)
    if ((name[i] | 32) != (form[i] | 32)) return 0;
  return 1;
}
static struct Obj *next_named(struct Obj *o, const char *s) { /* start with 0. /a/b: this one; a: any of this name, in the current level first */
  struct Obj *k = world;
  if (*s == '/') {
    if (o) return 0;
    while (*s == '/') ++s;
    while (k && *s) {
      char part[40];
      int n = 0;
      for (; *s && *s != '/'; ++s)
        if (n < 39) part[n++] = *s;
      part[n] = 0;
      while (*s == '/') ++s;
      for (k = k->sub; k && !fits(k->name, part); k = k->next) {}
    }
    return k;
  }
  for (k = o ? obj_walk(o, world) : world->sub; k; k = obj_walk(k, world))
    if (fits(k->name, s)) return k;
  return 0;
}
static struct Obj *named(const char *s) {
  struct Obj *o;
  if (*s != '/')
    for (o = here->sub; o; o = o->next)
      if (fits(o->name, s)) return o;
  return next_named(0, s);
}
static struct Obj *named_or_picked(const struct Arg *a) { return a->on ? named(a->s) : obj_picked(0); }
static char *path_of(char *to, const struct Obj *o) { /* /level/name; nothing longer than 2000 */
  const struct Obj *way[64];
  int n = 0;
  for (; o && o != world && n < 64; o = o->up) way[n++] = o;
  *to = 0;
  while (n > 0) to = str_add(str_add(to, "/"), way[--n]->name);
  return to;
}
static char *put_num(char *to, const char *name, float v) { return str_float(str_add(str_add(str_add(to, *name ? " " : ""), name), " "), v, 4); }
static char *put_v(char *to, const char *name, struct V v) { return str_float(str_add(str_float(str_add(put_num(to, name, v.x), " "), v.y, 4), " "), v.z, 4); }
static char *put_rgb(char *to, const char *name, u32 v) { return str_hex(str_add(str_add(str_add(to, " "), name), " "), v, 6); }

static struct V *points_of(const char *s, int *n) { /* x y z x y z ... ; to be given back */
  struct V *p;
  int k = 0, room = str_len(s) / 6 + 2;
  p = mem_get((u32)room * sizeof(*p));
  while (p && k < room * 3) {
    while (*s == ' ' || *s == ',' || *s == '\t') ++s;
    if (!(*s >= '0' && *s <= '9') && *s != '-' && *s != '.' && *s != '+') break;
    (&p[k / 3].x)[k % 3] = str_float_val(s);
    ++k;
    while (*s && *s != ' ' && *s != ',' && *s != '\t') ++s;
  }
  *n = k / 3;
  if (p && (*s || k % 3)) mem_put(p), p = 0;
  return p;
}
static void axes_for(const struct Arg *a, int normal) { /* ax_z is along it. normal: of what is not given, y; else z */
  const int c = a->on ? *a->s | 32 : normal;
  if (c == 'x') ax_x = v3(0, 0, -1), ax_y = v3(0, 1, 0), ax_z = v3(1, 0, 0);
  else if (c == 'y') ax_x = v3(1, 0, 0), ax_y = v3(0, 0, -1), ax_z = v3(0, 1, 0);
  else ax_x = v3(1, 0, 0), ax_y = v3(0, 1, 0), ax_z = v3(0, 0, 1);
}
static int placed3(struct Obj *o, const struct Arg *name, char *result) { /* a new one: into the scene */
  if (!o) return wrong(result, "That object cannot be made.");
  if (name->on && *name->s) obj_rename(o, name->s);
  undo_mark();
  put_in(o);
  refresh_all();
  str_add(result, o->name);
  return 0;
}
static struct V vec_of(const struct Arg *a) { return v3(a[0].f, a[1].f, a[2].f); }

static int build3(int c, const struct Arg *a, char *result) {
  struct Obj *o = 0;
  struct V p[3], *q;
  const struct Arg *name = a;
  int n, i;
  float r = 0;
  p[0] = vec_of(a), p[1] = p[2] = p[0], third = 0;
  axes_for(&a[MAXARGS - 1], 'z');
  switch (c) {
    case Y_BALL: p[1].x += a[3].f, o = make(TL_BALL, p, 2), name = &a[4]; break;
    case Y_BOX: /* the middle, and how large */
      if ((o = obj_new(T_BOX, 0)) != 0) o->rgb = new_rgb, o->m = maxes(p[0], v3(a[3].f * 0.5f, 0, 0), v3(0, a[4].f * 0.5f, 0), v3(0, 0, a[5].f * 0.5f));
      name = &a[6];
      break;
    case Y_TUBE:
    case Y_CONE:
    case Y_HYPER:
      n = c == Y_TUBE ? 5 : 6, name = &a[n + 1];
      axes_for(&a[n], 'y'), third = a[4].f, r = a[3].f;
      if (fabs1(third) < 1e-5f || fabs1(r) < 1e-5f) return wrong(result, "The radius and the length cannot be 0.");
      p[1] = vmad(p[0], ax_x, r);
      o = make(c == Y_TUBE ? TL_TUBE : c == Y_CONE ? TL_CONE : TL_HYPER, p, 3);
      if (o && a[5].on && c == Y_CONE) o->par[0] = clampf(a[5].f / r, 0, 1);
      if (o && a[5].on && c == Y_HYPER) o->par[0] = clampf(a[5].f / r, 0.01f, 1);
      break;
    case Y_DISC: axes_for(&a[4], 'y'), p[1] = vmad(p[0], ax_x, a[3].f), o = make(TL_DISC, p, 2), name = &a[5]; break;
    case Y_RECT:
    case Y_MESH: {
      const struct Numbers keep = N;
      n = c == Y_RECT ? 5 : 7, axes_for(&a[n], 'z'), name = &a[n + 1];
      p[0] = vmad(vmad(p[0], ax_x, -a[3].f * 0.5f), ax_y, -a[4].f * 0.5f), p[1] = vmad(vmad(p[0], ax_x, a[3].f), ax_y, a[4].f);
      if (c == Y_MESH && a[5].on) N.nu = N.nv = CLAMP(a[5].n, 2, 128);
      if (c == Y_MESH && a[6].on) N.nv = CLAMP(a[6].n, 2, 128);
      o = make(c == Y_RECT ? TL_RECT : TL_MESH, p, 2);
      N = keep;
      break;
    }
    case Y_TORUS:
      axes_for(&a[5], 'y'), name = &a[6];
      o = build_torus(p[0], ax_z, a[3].f, a[4].f, MAX(N.nu, 12), MAX(N.around, 8));
      if (o) o->rgb = new_rgb;
      break;
    case Y_POLYGON:
    case Y_PRISM:
    case Y_PYRAMID:
    case Y_CURVE:
    case Y_LINES:
    case Y_BONES: {
      const int at = c == Y_POLYGON || c == Y_BONES ? 1 : 2, least = at == 1 && c == Y_BONES ? 2 : c == Y_CURVE || c == Y_LINES ? 2 : 3;
      q = points_of(a[at].s, &n);
      if (!q || n < least || n > 2000) {
        mem_put(q);
        return wrong(result, !q ? "POINTS are numbers: three for each point." : n < least ? "That needs more points." : "These are too many points.");
      }
      if (least == 3) { /* their plane */
        struct V no = v3(0, 0, 0);
        for (i = 0; i < n; ++i) no = vadd(no, vcross(vsub(q[i], q[0]), vsub(q[(i + 1) % n], q[0])));
        ax_z = unit(no), ax_x = vsub(q[1], q[0]), ax_x = vmad(ax_x, ax_z, -vdot(ax_x, ax_z));
        ax_x = vlen(ax_x) > 1e-9f ? unit(ax_x) : aside(ax_z), ax_y = vcross(ax_z, ax_x);
      }
      third = c == Y_PRISM || c == Y_PYRAMID ? a[1].on ? a[1].f : 1 : 0;
      o = make(c == Y_POLYGON ? TL_POLY : c == Y_PRISM ? TL_PRISM : c == Y_PYRAMID ? TL_PYRAMID : c == Y_CURVE ? TL_CURVE : c == Y_LINES ? TL_LINES : TL_BONES, q, n);
      if (o && (c == Y_CURVE || c == Y_LINES) && a[1].on) o->flags |= F_CLOSED;
      mem_put(q);
      break;
    }
    case Y_HELIX:
      p[1] = vec_of(a + 3), name = &a[8];
      o = build_helix(p[0], p[1], MAX(fabs1(a[6].f), 1e-4f), a[7].on ? clampf(a[7].f, 0.1f, 100) : N.turns, 8);
      if (o) o->rgb = new_rgb;
      break;
    case Y_AXIS: p[1] = vec_of(a + 3), o = make(TL_AXIS, p, 2), name = &a[6]; break;
    case Y_LAMP:
    case Y_SPOT:
    case Y_SUN:
    case Y_CAMERA:
      n = c == Y_LAMP ? 3 : 6, name = &a[c == Y_SPOT ? n + 2 : n + 1];
      if (n == 6) p[1] = vec_of(a + 3);
      if (n == 6 && vlen(vsub(p[1], p[0])) < 1e-6f) return wrong(result, "It has to look somewhere else than where it is.");
      o = make(c == Y_LAMP ? TL_LAMP : c == Y_SPOT ? TL_SPOT : c == Y_SUN ? TL_SUN : TL_CAMERA, p, 2);
      if (o && a[n].on) o->par[0] = clampf(a[n].f, c == Y_CAMERA ? 0.05f : 0, 10000);
      if (o && c == Y_SPOT && a[7].on) o->par[1] = clampf(a[7].f, 1, 170);
      break;
    case Y_LAND: { /* lies flat, with x y z in its middle */
      struct Land l = land;
      name = &a[10];
      if (a[5].on) l.height = a[5].f;
      if (a[6].on) l.seed = CLAMP(a[6].n, 0, 99999);
      if (a[7].on) l.size = CLAMP(a[7].n, 4, 128);
      if (a[8].on) l.rough = clampf(a[8].f, 0, 2);
      if (a[9].on) l.water = a[9].f;
      o = build_land(v3(p[0].x - a[3].f * 0.5f, p[0].y, p[0].z + a[4].f * 0.5f), v3(a[3].f, 0, 0), v3(0, 0, -a[4].f), &l);
      if (o) o->rgb = new_rgb;
      break;
    }
    case Y_TREE: {
      struct Tree t = tree;
      const struct Obj *leaf = obj_picked(0);
      name = &a[8];
      if (a[4].on) t.seed = CLAMP(a[4].n, 0, 99999);
      if (a[5].on) t.levels = CLAMP(a[5].n, 1, 7);
      if (a[6].on) t.twigs = CLAMP(a[6].n, 1, 6);
      if (a[7].on) t.angle = clampf(a[7].f, 0, 120);
      if (leaf && leaf->type == T_LEVEL && obj_inside(here, leaf)) leaf = 0;
      o = build_tree(p[0], vadd(p[0], v3(0, a[3].f, 0)), fabs1(a[3].f) * 0.05f, &t, leaf);
      break;
    }
    default: break;
  }
  return placed3(o, name, result);
}

static int lay_by_numbers(int kind, const struct Arg *axis, char *result) { /* mat_now around what is selected, which it just covers */
  struct Obj *o = obj_picked(0), *k;
  struct V lo, hi, c, s;
  struct M back, m;
  float r;
  if (!o) return wrong(result, "Select what it is to be laid on.");
  if (o->type != T_LEVEL || obj_picked(o)) group(OP_NONE), o = obj_picked(0);
  else undo_mark();
  scene_eval(now3);
  if (!o || !obj_bounds(o, &lo, &hi)) return wrong(result, "There is nothing that it could be laid on.");
  axes_for(axis, kind == MAP_FLAT ? 'z' : 'y');
  c = vmix(lo, hi, 0.5f), s = vmul(vsub(hi, lo), 0.5f);
  {
    const float x = MAX(fabs1(vdot(s, ax_x)), 1e-4f), y = MAX(fabs1(vdot(s, ax_y)), 1e-4f), z = MAX(fabs1(vdot(s, ax_z)), 1e-4f);
    r = kind == MAP_BALL ? MAX(MAX(x, y), z) : MAX(x, y);
    if (kind == MAP_FLAT) m = maxes(c, vmul(ax_x, x), vmul(ax_y, y), vmul(ax_z, MAX(x, y)));
    else if (kind == MAP_TUBE) m = maxes(vmad(c, ax_z, -z), vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, z * 2));
    else m = maxes(c, vmul(ax_x, r), vmul(ax_y, r), vmul(ax_z, r));
  }
  for (k = o->sub; k && k->type != T_MAP; k = k->next) {} /* in place of the one before */
  if (!k) {
    k = obj_new(T_MAP, 0);
    if (!k) return wrong(result, no_memory);
    k->up = o, k->next = o->sub, o->sub = k;
  }
  obj_rename(k, mats[mat_now].name);
  k->kind = (u8)kind, k->mat = mat_now;
  k->m = minv(&o->at, &back) ? mmul(&back, &m) : m;
  refresh_all();
  return 0;
}
static int material_of(const char *name) { /* of the scene, or from the library; -1: there is none */
  struct Mat m;
  const int i = mat_find(name);
  return i >= 0 ? i : lib_find(name, &m) ? mat_use(&m) : -1;
}
static int set_material(const struct Arg *a, char *result) {
  struct Mat m;
  static const struct Mat none;
  int i = mat_find(a[0].s), k;
  m = none;
  if (i >= 0) m = mats[i];
  else if (!lib_find(a[0].s, &m)) {
    m.tex = -1, m.freq_x = m.freq_y = 1, m.bend = 100, m.spec = 50, m.shine = 30, m.ca = m.ba = m.sa = 1, m.cb = m.bb = m.sb = 0;
    for (k = 0; a[0].s[k] && k < 23; ++k) m.name[k] = a[0].s[k];
  }
  if (a[1].on) m.base = hex_rgb(a[1].s), m.flags |= MF_BASE;
  if (a[2].on) m.rgb = hex_rgb(a[2].s);
  if (a[3].on) m.rgb3 = hex_rgb(a[3].s);
  for (k = 4; k < 7; ++k)
    if (a[k].on) {
      const int h = name_in(k == 4 ? hc_names : k == 5 ? hb_names : hs_names, k == 4 ? NHC : k == 5 ? NHB : NHS, a[k].s);
      if (h < 0) {
        char *p = str_add(result, "These can be used: ");
        int j;
        for (j = 0; j < (k == 4 ? NHC : k == 5 ? NHB : NHS); ++j) p = str_add(str_add(p, j ? ", " : ""), (k == 4 ? hc_names : k == 5 ? hb_names : hs_names)[j]);
        return RC_ERROR;
      }
      if (k == 4) m.col = h;
      else if (k == 5) m.bum = h, m.bump = m.bump ? m.bump : 40;
      else m.sco = h;
    }
  if (a[7].on) m.freq_x = m.freq_y = clampf(a[7].f, 0.01f, 1000);
  if (a[8].on) {
    const char *e = 0;
    if (str_len(a[8].s) >= PATH) return wrong(result, "The name is too long.");
    str_add(m.file, a[8].s);
    m.tex = *m.file ? tex_get(m.file, &e) : -1;
    if (*m.file && m.tex < 0) return wrong(result, e ? e : "The picture cannot be read.");
    m.flags |= MF_COLOUR;
  }
  if (a[9].on) m.spec = CLAMP(a[9].n, 0, 100);
  if (a[10].on) m.shine = CLAMP(a[10].n, 0, 100);
  if (a[11].on) m.mirror = CLAMP(a[11].n, 0, 100);
  if (a[12].on) m.clear = CLAMP(a[12].n, 0, 100);
  if (a[13].on) m.bend = CLAMP(a[13].f < 10 ? (int)(a[13].f * 100 + 0.5f) : a[13].n, 10, 400); /* 1.5 or 150 */
  if (a[14].on) m.fog = CLAMP(a[14].n, 0, 100);
  if (a[15].on) m.bump = CLAMP(a[15].n, -100, 100);
  if (a[16].on) m.glow = CLAMP(a[16].n, 0, 100);
  if (a[17].on) m.ca = a[17].f;
  if (a[18].on) m.cb = a[18].f;
  undo_mark();
  if (i >= 0) mats[i] = m;
  else if ((i = mat_add(&m)) < 0) return wrong(result, "There are too many materials.");
  mat_now = i;
  refresh_all();
  return 0;
}
static int info_of(const struct Obj *o, char *to) {
  struct V lo, hi;
  to = str_add(str_add(str_add(to, "TYPE "), type_names[o->type]), " NAME \"");
  to = str_add(str_add(to, o->name), "\"");
  if (o->type == T_LEVEL) {
    const struct Obj *k;
    int n = 0;
    for (k = o->sub; k; k = k->next) ++n;
    to = put_num(to, "OBJECTS", (float)n);
  }
  to = put_v(to, "MIDDLE", obj_bounds(o, &lo, &hi) ? vmix(lo, hi, 0.5f) : point(&o->by, obj_cog(o)));
  to = put_v(to, "PIVOT", point(&o->by, obj_cog(o)));
  to = put_rgb(to, "RGB", o->rgb);
  if (o->nu) to = put_num(to, "POINTS", (float)(o->nu * MAX(o->nv, 1)));
  if (o->type == T_LIGHT) to = put_num(to, "BRIGHT", o->par[0]);
  if (o->type == T_MAP && o->mat >= 0 && o->mat < nmats) to = str_add(str_add(str_add(to, " MATERIAL \""), mats[o->mat].name), "\"");
  to = put_num(to, "FADE", (float)(o->fade * 100 / 255));
  to = put_num(to, "HIDE", (o->flags & F_HIDE) != 0), to = put_num(to, "SMOOTH", (o->flags & F_SMOOTH) != 0);
  put_num(to, "SELECTED", o->sel != 0);
  return 0;
}
static const char *animation_ok(const struct Arg *from, const struct Arg *to, int *a, int *b) {
  *a = from->on ? from->n : 0, *b = to->on ? to->n : MAX(frames3 - 1, 0);
  return *a < 0 || *b < *a || *b > 9999 ? "There are no such frames." : 0;
}
static int want3(const struct Arg *a, int now) { return a[1].on ? 1 : a[0].on ? 0 : !now; } /* OFF, ON, TOGGLE */

static int work3(int c, const struct Cmd *cmd, struct Arg *a, char *result) {
  struct Obj *o, *n;
  const char *e = 0;
  char *p = result;
  int i, k;
  if (c >= Y_BALL && c <= Y_TREE) return build3(c, a, result);
  switch (c) {
    case Y_NEW:
      if (!may_lose3(a[0].on)) return RC_WARN;
      new_scene(), scene_eval(0), draw_all();
      return 0;
    case Y_OPEN:
      if (!may_lose3(a[1].on)) return RC_WARN;
      if (!a[0].on) {
        AN.on = 0, unsaved_at = scene_changed; /* that has been asked */
        command(C_OPEN);
        return 0;
      }
      return result_of(result, open_scene(a[0].s));
    case Y_INSERT:
      if (!a[0].on) {
        AN.on = 0;
        command(C_INSERT);
        return 0;
      }
      undo_mark();
      if ((e = scene_load(a[0].s, 1)) != 0) undo3(0);
      refresh_all();
      return result_of(result, e);
    case Y_SAVE:
      if (!a[0].on) {
        if (!*scene_name) AN.on = 0;
        save_scene(0);
        return 0;
      }
      if (!may_write3(a[0].s, a[1].on)) return RC_WARN;
      e = scene_save(a[0].s);
      if (!e) str_add(scene_name, a[0].s), unsaved_at = scene_changed;
      return result_of(result, e);
    case Y_EXPORT: return may_write3(a[0].s, a[1].on) ? result_of(result, model_save(a[0].s)) : RC_WARN;
    case Y_QUIT: quit = may_lose3(a[0].on); return quit ? 0 : RC_WARN;
    case Y_FREE: {
      const struct Numbers keep = N;
      const int lathe = cmd->name[0] == 'L', was = scene_changed;
      if (lathe && a[0].on) N.lathe = CLAMP(a[0].n, 1, 360);
      if (lathe && a[1].on) N.around = CLAMP(a[1].n, 3, 64);
      freeform(lathe ? C_LATHE : cmd->name[1] == 'W' ? C_SWEEP : cmd->name[1] == 'K' ? C_SKIN : C_EXTRUDE);
      N = keep;
      if (scene_changed == was) return str_add(result, message), RC_ERROR;
      o = obj_picked(0);
      if (o && a[lathe ? 2 : 0].on) obj_rename(o, a[lathe ? 2 : 0].s), draw_all();
      if (o) str_add(result, o->name);
      return 0;
    }
    case Y_SELECT:
      pmode = 0;
      if (a[1].on || a[2].on || a[3].on) {
        command(a[1].on ? C_ALL : a[2].on ? C_NONE : C_INVERT);
        return 0;
      }
      if (!a[0].on) return wrong(result, "NAME, ALL, NONE or OTHERS is missing.");
      if (!a[4].on) obj_unpick();
      for (k = 0, o = next_named(0, a[0].s); o; o = next_named(o, a[0].s)) o->sel = 1, ++k;
      picks_changed();
      str_num(result, k);
      return k ? 0 : RC_WARN;
    case Y_GROUP:
      if (!obj_picked(0)) return wrong(result, "Select something first.");
      group(cmd->name[0] == 'G' ? OP_NONE : cmd->name[0] == 'I' ? OP_AND : OP_SUB);
      o = obj_picked(0);
      if (o && a[0].on) obj_rename(o, a[0].s), draw_all();
      if (o) str_add(result, o->name);
      return 0;
    case Y_ENTER:
      o = named_or_picked(&a[0]);
      if (!o || (o->type != T_LEVEL && o->type != T_METHOD)) return wrong(result, "There is no such group.");
      here = o, o->flags |= F_OPEN, obj_unpick();
      draw_all();
      return 0;
    case Y_LEAVE:
      if (!here->up) return RC_WARN;
      obj_unpick(), here->sel = 1;
      here = a[0].on ? world : here->up;
      draw_all();
      return 0;
    case Y_CURSOR: cur = vec_of(a), views_draw(); return 0;
    case Y_MOVE:
    case Y_TURN:
    case Y_SIZE: {
      static const float still[12] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0};
      const int keep = pivot_mode;
      float q[12];
      struct M m;
      struct V at;
      if (!obj_picked(0)) return wrong(result, "Select something first.");
      copy_mem(q, still, sizeof(q));
      pivot_mode = c != Y_MOVE && a[3].on, scene_eval(now3), at = middle_of(), pivot_mode = keep;
      k = c == Y_MOVE ? 0 : c == Y_TURN ? 3 : 6;
      q[k] = a[0].f, q[k + 1] = c == Y_SIZE && !a[1].on ? a[0].f : a[1].f, q[k + 2] = c == Y_SIZE && !a[2].on ? a[0].f : a[2].f;
      if (c == Y_MOVE && a[3].on) q[0] -= at.x, q[1] -= at.y, q[2] -= at.z;
      if (c == Y_SIZE && (fabs1(q[6]) < 1e-6f || fabs1(q[7]) < 1e-6f || fabs1(q[8]) < 1e-6f)) return wrong(result, "A size cannot be 0.");
      m = key_matrix(q, at);
      apply(&m);
      return 0;
    }
    case Y_COLOUR: {
      const u32 rgb = a[3].on ? hex_rgb(a[3].s) : (u32)CLAMP(a[0].n, 0, 255) << 16 | (u32)CLAMP(a[1].n, 0, 255) << 8 | (u32)CLAMP(a[2].n, 0, 255);
      if (!a[3].on && !(a[0].on && a[1].on && a[2].on)) return wrong(result, "RED, GREEN and BLUE, or RGB are missing.");
      if (!a[4].on) {
        if (!obj_picked(0)) return wrong(result, "Select something first.");
        undo_mark();
        for (o = obj_picked(0); o; o = obj_picked(o))
          for (n = o; n; n = obj_walk(n, o)) n->rgb = rgb;
        refresh_all();
      }
      new_rgb = rgb;
      return 0;
    }
    case Y_RENAME:
      if (!(o = obj_picked(0)) || o == world) return wrong(result, "Select something first.");
      undo_mark(), obj_rename(o, a[0].s), draw_all();
      return 0;
    case Y_SETOBJECT: {
      static const u32 bits[6] = {F_HIDE, F_GHOST, F_BOUNDS, F_SMOOTH, F_NOSHADOW, F_MATTE};
      if (!obj_picked(0)) return wrong(result, "Select something first.");
      undo_mark();
      for (o = obj_picked(0); o; o = obj_picked(o)) {
        for (i = 0; i < 6; ++i)
          if (a[i].on) o->flags = is_on(a[i].s) != (i == 4) ? o->flags | bits[i] : o->flags & ~bits[i];
        if (a[6].on) o->fade = CLAMP(a[6].n, 0, 100) * 255 / 100;
      }
      refresh_all();
      return 0;
    }

    case Y_MATERIAL:
      if (a[0].on) {
        if ((k = material_of(a[0].s)) < 0) return wrong(result, "There is no such material.");
        mat_now = k;
      }
      k = a[1].on ? MAP_FLAT : a[2].on ? MAP_TUBE : a[3].on ? MAP_BALL : a[4].on ? MAP_DISC : MAP_ALL;
      if (k != MAP_ALL) return lay_by_numbers(k, &a[5], result);
      if (!obj_picked(0)) return wrong(result, "Select what it is to be laid on.");
      lay_on(MAP_ALL);
      return 0;
    case Y_SETMAT: return set_material(a, result);
    case Y_GETMAT: {
      struct Mat m;
      k = a[0].on ? mat_find(a[0].s) : mat_now;
      if (k >= 0) m = mats[k];
      else if (!lib_find(a[0].s, &m)) return wrong(result, "There is no such material.");
      p = str_add(str_add(str_add(p, "NAME \""), m.name), "\"");
      p = put_rgb(p, "COLOUR", m.base), p = put_rgb(p, "COLOUR2", m.rgb), p = put_rgb(p, "COLOUR3", m.rgb3);
      p = str_add(str_add(str_add(p, " PATTERN \""), hc_names[CLAMP(m.col, 0, NHC - 1)]), "\" RELIEF \"");
      p = str_add(str_add(p, hb_names[CLAMP(m.bum, 0, NHB - 1)]), "\"");
      p = put_num(p, "SCALE", m.freq_x), p = put_num(p, "SPEC", (float)m.spec), p = put_num(p, "SHINE", (float)m.shine), p = put_num(p, "MIRROR", (float)m.mirror), p = put_num(p, "CLEAR", (float)m.clear);
      p = put_num(p, "BEND", (float)m.bend / 100), p = put_num(p, "FOG", (float)m.fog), p = put_num(p, "BUMP", (float)m.bump), p = put_num(p, "GLOW", (float)m.glow);
      str_add(str_add(str_add(p, " PICTURE \""), m.file), "\"");
      return 0;
    }
    case Y_MATS:
      for (i = 0; i < nmats; ++i) p = str_add(str_add(p, i ? "\n" : ""), mats[i].name);
      return 0;
    case Y_LIBRARY:
      if (!a[0].on)
        for (i = 0; i < lib_groups(); ++i) p = str_add(str_add(p, i ? "\n" : ""), lib_group(i));
      else {
        for (k = 0; k < lib_groups() && !str_same(lib_group(k), a[0].s); ++k) {}
        if (k == lib_groups()) return wrong(result, "There is no such group.");
        for (i = 0; i < lib_count(k) && p - result < ANSWER - 40; ++i) p = str_add(str_add(p, i ? "\n" : ""), lib_name(k, i));
      }
      return 0;
    case Y_LOADMATS: e = mats_load(a[0].s), refresh_all(); return result_of(result, e);
    case Y_SAVEMATS: return may_write3(a[0].s, a[1].on) ? result_of(result, mats_save(a[0].s)) : RC_WARN;
    case Y_PURGE: undo_mark(), mats_purge(); return 0;
    case Y_SAVETEX: {
      struct Mat m;
      k = a[1].on ? mat_find(a[1].s) : mat_now;
      if (k >= 0) m = mats[k];
      else if (!lib_find(a[1].s, &m)) return wrong(result, "There is no such material.");
      if (!may_write3(a[0].s, a[4].on)) return RC_WARN;
      return result_of(result, texture_save(a[0].s, &m, new_rgb, a[2].on ? CLAMP(a[2].n, 16, 2048) : 256, a[3].on ? CLAMP(a[3].n, 16, 2048) : a[2].on ? CLAMP(a[2].n, 16, 2048) : 256));
    }

    case Y_FRAMES:
      undo_mark(), frames3 = CLAMP(a[0].n, 1, 9999);
      if (a[1].on) fps3 = CLAMP(a[1].n, 1, 60);
      time_set(now3);
      return 0;
    case Y_GOTO: time_set(a[0].f); return 0;
    case Y_KEY:
    case Y_DELKEY: {
      struct Obj *me = method_picked(), *key_;
      if (!me && c == Y_KEY && obj_picked(0)) animate_picked(ME_KEYS), me = method_picked();
      if (!me || (me->kind != ME_KEYS && me->kind != ME_BONES)) return wrong(result, "Select something with keyframes or a skeleton.");
      if (a[0].on) time_set((float)CLAMP(a[0].n, 0, frames3));
      undo_mark();
      if (c == Y_KEY) key_ = me->kind == ME_KEYS ? key_add(me, now3) : pose_at(me, now3, 1);
      else {
        key_ = me->kind == ME_KEYS ? key_at(me, now3) : pose_at(me, now3, 0);
        if (key_) obj_out(key_), obj_free(key_);
      }
      refresh_all();
      return key_ ? 0 : (str_add(result, "There is no key at this frame."), RC_WARN);
    }
    case Y_AUTOKEY:
      if (want3(a, auto_key) != auto_key) command(C_AUTO);
      return 0;
    case Y_ANIMATE: {
      const int was = scene_changed;
      static const u8 kinds[8] = {ME_KEYS, ME_PATH, ME_TURN, ME_MORPH, ME_BONES, ME_SHRINK, ME_GROUND, ME_TIME};
      for (i = 0; i < 8 && !a[i].on; ++i) {}
      animate_picked(kinds[i & 7]);
      return scene_changed == was ? str_add(result, message), RC_ERROR : 0;
    }
    case Y_SETMETHOD: {
      static const u8 which[5] = {0, 1, 3, 4, 2};
      struct Obj *me = method_picked();
      if (!me)
        for (o = obj_picked(0); o && !me; o = o->up)
          for (n = o->type == T_LEVEL ? o->sub : 0; n && !me; n = n->next)
            if (n->type == T_METHOD) me = n;
      if (!me) return wrong(result, "Select something that is animated.");
      undo_mark();
      for (i = 0; i < 5; ++i)
        if (a[i].on) me->par[which[i]] = clampf(a[i].f, -10000, 10000);
      refresh_all();
      return 0;
    }
    case Y_SOUND: {
      struct Sound s = SND;
      if (a[1].on) {
        sound_drop(&SND), ++scene_changed;
        return 0;
      }
      if (a[0].on) {
        if (str_len(a[0].s) >= PATH) return wrong(result, "The name is too long.");
        str_add(s.file, a[0].s), s.pcm = 0, s.n = s.all = 0;
        e = sound_read(&s, MAX(frame_samples(frames3, fps3), SOUND_RATE * 5));
        if (e) return wrong(result, e);
        mem_put(SND.pcm);
      } else if (!HAS_SOUND(&SND) || !(a[2].on || a[3].on || a[4].on)) {
        AN.on = 0;
        command(C_SOUND);
        return 0;
      }
      if (a[2].on) s.volume = CLAMP(a[2].n, 0, 400);
      if (a[3].on) s.start = CLAMP(a[3].n, 1, 99999);
      if (a[4].on || a[0].on) s.round = a[4].on;
      SND = s, ++scene_changed;
      return 0;
    }

    case Y_VIEW: {
      struct View *v;
      if (a[5].on) active = CLAMP(a[5].n, 1, 4) - 1;
      v = &views[active];
      for (i = 0; i < 5; ++i)
        if (a[i].on) v->kind = VW_TOP + i;
      if (a[6].on) v->turn_ = a[6].f - 360 * (float)whole(a[6].f / 360);
      if (a[7].on) v->tilt = clampf(a[7].f, -90, 90);
      if (v->mode == VM_PICTURE) v->mode = VM_WIRE;
      draw_all();
      return 0;
    }
    case Y_FOUR:
      if (want3(a, four) != four) command(C_FOUR);
      return 0;
    case Y_SOLID:
      if (want3(a, views[active].mode == VM_SOLID) != (views[active].mode == VM_SOLID)) command(C_SOLID);
      return 0;
    case Y_FIT: command(a[0].on ? C_FITSEL : C_FIT); return 0;
    case Y_ZOOM: command(a[1].on ? C_OUT2 : C_IN2); return 0;
    case Y_GRID:
      if (a[0].on) grid_size = clampf(a[0].f, 0.001f, 1000);
      if (a[1].on || a[2].on) grid_on = a[2].on;
      views_draw();
      return 0;

    case Y_SETRENDER: {
      static const char *const modes_[] = {"WIRE", "SOLID", "LAMPLESS", "SHADOWLESS", "NORMAL"};
      if (a[0].on) {
        if ((k = name_in(modes_, 5, a[0].s)) < 0) return wrong(result, "MODE is WIRE, SOLID, LAMPLESS, SHADOWLESS or NORMAL.");
        R.mode = k;
      }
      if (a[1].on || a[2].on) {
        R.w = a[1].n, R.h = a[2].n;
        if (R.w <= 0 || R.h <= 0) R.w = R.h = 0; /* as the output display */
        else R.w = CLAMP(R.w, 16, 4096), R.h = CLAMP(R.h, 16, 4096);
      }
      if (a[3].on) R.aa = CLAMP(a[3].n, 1, 4), R.super = R.super > 1 ? R.aa : 1;
      if (a[4].on) R.step = a[4].n >= 8 ? 8 : a[4].n >= 4 ? 4 : a[4].n >= 2 ? 2 : 1;
      if (a[5].on) R.depth = CLAMP(a[5].n, 0, 16);
      if (a[6].on) R.ambient = CLAMP(a[6].n, 0, 100);
      if (a[7].on) R.gamma = CLAMP((int)(a[7].f * 10 + 0.5f), 5, 30);
      if (a[8].on) R.glow = is_on(a[8].s);
      if (a[9].on) R.flare = is_on(a[9].s);
      if (a[10].on) R.focus = is_on(a[10].s);
      if (a[11].on) R.blur = CLAMP(a[11].n, 0, 100);
      ++scene_changed;
      return 0;
    }
    case Y_BACK:
      for (i = 2; i < 4; ++i)
        if (a[i].on) {
          if (str_len(a[i].s) >= PATH || !there3(a[i].s)) return wrong(result, "The picture cannot be read.");
          str_add(i == 2 ? R.backdrop : R.around, a[i].s), R.back = i == 2 ? BG_PICTURE : BG_AROUND;
        }
      if (a[0].on) R.back = BG_PLAIN;
      if (a[1].on) R.back = BG_FADE;
      if (a[4].on) R.sky = hex_rgb(a[4].s);
      if (a[5].on) R.ground = hex_rgb(a[5].s);
      ++scene_changed;
      return 0;
    case Y_FOG:
      R.fog = !a[3].on;
      if (a[0].on) R.fog_from = CLAMP(a[0].n, 0, 1000000);
      if (a[1].on) R.fog_to = CLAMP(a[1].n, 0, 1000000);
      if (a[2].on) R.fog_rgb = hex_rgb(a[2].s);
      ++scene_changed;
      return 0;
    case Y_RENDER: {
      int from = -1, to = -1;
      if (a[2].on || a[3].on) {
        if ((e = animation_ok(&a[2], &a[3], &from, &to)) != 0) return wrong(result, e);
      } else if (a[0].on && !may_write3(a[0].s, a[1].on)) return RC_WARN;
      if (!a[0].on && a[8].on) {
        command(C_PIC + PIC_RENDER);
        return 0;
      }
      e = render_to(a[0].on ? a[0].s : 0, from, to, a[5].on ? 1 : a[6].on ? 2 : a[7].on ? MAX(a[7].n, 4) : 0, a[4].on ? CLAMP(a[4].n, 1, 100) : 90);
      if (!e && a[8].on) command(C_PIC + PIC_SHOW);
      return result_of(result, e);
    }
    case Y_ANIM: {
      int from, to;
      if ((e = animation_ok(&a[2], &a[3], &from, &to)) != 0) return wrong(result, e);
      if (!may_write3(a[0].s, a[1].on)) return RC_WARN;
      k = a[4].on ? SA_NYX : a[5].on ? SA_NYX24 : a[6].on ? SA_HAM8 : a[7].on ? SA_HAM6 : name_kind(a[0].s) == FILE_NYXANIM ? SA_NYX : SA_ANIM;
      return result_of(result, render_anim_to(a[0].s, from, to, k));
    }

    case Y_OBJECTS:
      o = a[0].on ? named(a[0].s) : here;
      if (!o) return wrong(result, "There is no such object.");
      for (n = o->sub; n && p - result < ANSWER - 40; n = n->next) p = str_add(str_add(p, n == o->sub ? "" : "\n"), n->name);
      return 0;
    case Y_SELECTED:
      for (o = obj_picked(0), i = 0; o && p - result < ANSWER - 1700; o = obj_picked(o)) p = str_add(p, i++ ? "\n" : ""), p = path_of(p, o);
      return i ? 0 : RC_WARN;
    case Y_INFO:
    case Y_BOUNDS: {
      struct V lo, hi;
      if (!(o = named_or_picked(&a[0]))) return wrong(result, "There is no such object.");
      if (c == Y_INFO) return info_of(o, result);
      if (!obj_bounds(o, &lo, &hi)) return RC_WARN;
      p = put_v(p, "", lo), put_v(p, "", hi);
      for (i = 0; result[i] == ' ';) { /* nothing in front */
        for (k = 0; result[k]; ++k) result[k] = result[k + 1];
      }
      return 0;
    }
    case Y_FRAME: p = str_float(str_add(p, "FRAME "), now3, 2), p = put_num(p, "FRAMES", (float)frames3), put_num(p, "RATE", (float)fps3); return 0;
    case Y_GETCAM: {
      struct Eye eye;
      if (!obj_find(world, T_CAMERA, 0) || !eye_camera(&eye)) return wrong(result, "There is no camera.");
      p = put_v(p, "AT", eye.o), p = put_v(p, "LOOKS", eye.z), put_num(p, "ZOOM", 1 / eye.k);
      for (k = 0; result[k]; ++k) result[k] = result[k + 1];
      return 0;
    }
    case Y_COUNT: str_num(result, obj_count()); return 0;
    case Y_SCENE: str_add(result, scene_name); return 0;
    case Y_RPL:
    case Y_RPLFILE:
      AN.on = 0; /* what the script asks is asked */
      if (c == Y_RPL) { /* a copy: NYX in it uses the room of this line again */
        const int len = str_len(a[0].s);
        char *const line = mem_get((u32)len + 1);
        if (!line) return wrong(result, no_memory);
        copy_mem(line, a[0].s, (u32)len);
        e = rpl_eval(line, result, ANSWER - 200);
        mem_put(line);
        if (!e && rpl_has_printed()) { /* what it prints comes first */
          char left[400];
          for (i = 0; result[i] && i < 399; ++i) left[i] = result[i];
          left[i] = 0;
          for (i = 0, p = (char *)rpl_printed(); p[i] && i < ANSWER - 500; ++i) result[i] = p[i];
          result[i] = 0;
          if (*left) str_add(result + i, left);
        }
      } else {
        e = rpl_file(a[0].s);
        if (!e)
          for (i = 0, p = (char *)rpl_printed(); i < ANSWER - 1; ++i)
            if (!(result[i] = p[i])) break;
        result[ANSWER - 1] = 0;
      }
      return e ? (*result = 0, wrong(result, e)) : 0;
    default: return wrong(result, "This is not possible.");
  }
}

int app_cmd(int id, struct Arg *a, char *result) {
  const struct Cmd *const c = &app_cmds[id];
  int rc = 0, i, was;
  for (i = 0; i < MAXARGS; ++i) a[i].n = CLAMP(a[i].n, -1000000, 1000000), a[i].f = clampf(a[i].f, -1e6f, 1e6f);
  drop_points();
  if (c->cmd < 0 ? c->cmd < Y_SETRENDER || c->cmd >= Y_OBJECTS : c->cmd < C_TIME) { /* what other displays and windows need is drawn at once */
    if (!later) later = 1, later_shown = sys_ticks();
    ++commands;
  }
  if ((c->cmd < 0 && ((c->cmd >= Y_SETRENDER && c->cmd <= Y_ANIM) || c->cmd >= Y_RPL || c->cmd == Y_QUIT)) || c->cmd >= C_TIME) show_now(), sys_pointer(PTR_BUSY);
  if (c->cmd < 0) rc = work3(c->cmd, c, a, result);
  else {
    was = scene_changed;
    if (c->cmd != C_UNDO && c->cmd != C_REDO && c->cmd != C_ABOUT && c->cmd != C_PASTE && c->cmd < C_TIME && !obj_picked(0)) rc = wrong(result, "Select something first.");
    else {
      *message = 0;
      command(c->cmd);
      if (*message && scene_changed == was && c->cmd != C_COPY && c->cmd < C_PIC) str_add(result, message), rc = RC_WARN;
    }
  }
  if (!quit) hint(), sys_pointer(PTR_CROSS);
  return rc;
}
