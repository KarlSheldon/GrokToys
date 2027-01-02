/* The commands for ARexx: those of DeluxePaint V, by their names there, and some of our own. A part of app.c.
 * Where a command has a menu item, that is what happens; what the script does not say is asked as if it had been chosen there. */

enum {
  X_SETPEN = -200, X_SETPENSIZE, X_FREEHAND, X_LINE, X_CURVE, X_FILL, X_AIRBRUSH, X_RECT, X_CIRCLE, X_ELLIPSE, X_POLY, X_BRUSH, X_TEXT, X_MAGNIFY, X_ZOOM, X_CLEAR,
  X_SETFILL, X_SETSPACE, X_SETAIR, X_SETGRID, X_SETSYM, X_SETFONT, X_SETFG, X_SETBG, X_CLOSEST, X_SETRGB, X_GETRGB, X_GETLAYER, X_GETLIGHT, X_SCROLL, X_RESET, X_PANEL,
  X_MOVETO, X_MBUTTONS, X_LEFT, X_RIGHT, X_FINE, X_NONE, X_LOADPIC, X_SAVEPIC, X_FLIPX, X_FLIPY, X_PAGESIZE, X_FORMAT, X_LOAD, X_SAVE, X_LOADANIM, X_SAVEANIM,
  X_STRETCH, X_MORPH, X_SAVEBRUSH, X_SETFRAMES, X_ADDFRAMES, X_COPYFRAMES, X_DELFRAMES, X_GOTO, X_RATE, X_FRAMEPAL, X_ANIMRANGE, X_BGFG, X_SWAPBGFG, X_REMAP,
  X_LIGHT, X_LAYER, X_LIGHTMERGE, X_AA, X_TINT, X_HUE, X_VALUE, X_TRANS, X_FREETEX, X_PRESTORE, X_PRESET, X_ENTER, X_EXIT, X_SETPERSP, X_CENTER, X_PDEPTH, X_POPTS,
  X_MOVEC, X_MOVEO, X_MOVEF, X_RECORD, X_CAMC, X_CAMO, X_RECCAM, X_PICKCELS, X_SETCELS, X_SETSTENCIL, X_QUIT,
  X_G_CELS, X_G_AIR, X_G_RANGE, X_G_BG, X_G_FG, X_G_COORD, X_G_FRAME, X_G_FRAMES, X_G_FILL, X_G_FONT, X_G_FPAL, X_G_RATE, X_G_GRID, X_G_PAGE, X_G_PEN, X_G_PSIZE, X_G_SCREEN,
  X_G_SPACE, X_G_SYM, X_G_TRANS, X_G_MOVEC, X_G_MOVEO, X_G_MOVEF, X_G_PIXEL, X_SOUND,
  X_ENDS_HERE
};
_Static_assert((int)X_ENDS_HERE <= (int)C_NONE, "the numbers of ours and of the menus must not meet");

#define OFFON "OFF/S,ON/S,TOGGLE/S"
#define FRAMES_ "ALL/S,CURRENT/S,RANGE/S,START/N,END/N"
const struct Cmd app_cmds[] = {
    /* the toolbox */
    {"SETPEN", "PENNUM/N", X_SETPEN, 0}, {"SETPENSIZE", "SIZE/N", X_SETPENSIZE, 0}, {"DOTTED", "", C_TOOL + T_DOT, 0}, {"FREEHAND", "FILL/S,OUTLINE/S", X_FREEHAND, 0},
    {"LINE", "X1/N,Y1/N,X2/N,Y2/N", X_LINE, 0}, {"CURVE", "X1/N,Y1/N,X2/N,Y2/N,X3/N,Y3/N", X_CURVE, 0}, {"FILL", "X/N,Y/N,TOBGCOLOR/S,ANIMFILL/S", X_FILL, 0},
    {"AIRBRUSH", "X/N,Y/N", X_AIRBRUSH, 0}, {"RECT", "LEFT/N,TOP/N,WIDTH/N,HEIGHT/N,FILL/S,OUTLINE/S", X_RECT, 0}, {"CIRCLE", "X/N,Y/N,RAD=RADIUS/N,FILL/S,OUTLINE/S", X_CIRCLE, 0},
    {"ELLIPSE", "X1/N,Y1/N,X2/N,Y2/N,FILL/S,OUTLINE/S", X_ELLIPSE, 0},
    {"POLY", "X1/N,Y1/N,X2/N,Y2/N,X3/N,Y3/N,X4/N,Y4/N,X5/N,Y5/N,X6/N,Y6/N,X7/N,Y7/N,X8/N,Y8/N,FILL/S,OUTLINE/S", X_POLY, 0},
    {"BRUSH", "LEFT/N,TOP/N,WIDTH/N,HEIGHT/N,CUT/S,RESTORE/S", X_BRUSH, 0}, {"TEXT", "X/N,Y/N,STRING/F", X_TEXT, 0}, {"GRID", "ON/S,OFF/S,TOGGLE/S,ALIGN/S", C_GRID, &O.grid},
    {"SYMMETRY", "ON/S,OFF/S,TOGGLE/S", C_SYMMETRY, &O.sym}, {"MAGNIFY", "X/N,Y/N,ON/S,OFF/S,TOGGLE/S,SPEC/S", X_MAGNIFY, 0}, {"ZOOM", "IN/S,OUT/S", X_ZOOM, 0},
    {"UNDO", "", C_UNDO, 0}, {"REDO", "", C_REDO, 0}, {"CLEAR", FRAMES_ ",ASK/S", X_CLEAR, 0},
    {"SETFILL", "SOLID/S,PERSPECTIVE/S,PATTERN/S,RUB/S,BRUSH/S,WRAP/S,HBRITE/S,VERT/S,HORIZ/S,HLINE/S,LINE/S,SHAPE/S,CIR/S,CONT/S,HI/S,RANGE/N,DITHER/N,RANDOM/S,PATDITHER/S,SMOOTH/S,FROMBRUSH/S", X_SETFILL, 0},
    {"SETSPACE", "NTOTAL/S,NTHDOT/S,AIRBRUSH/S,CONTINUOUS=CONTINOUS/S,VALUE/N", X_SETSPACE, 0}, {"SPACING", "NTOTAL/S,NTHDOT/S,AIRBRUSH/S,CONTINUOUS=CONTINOUS/S,VALUE/N", X_SETSPACE, 0},
    {"SETAIRBRUSH", "OLD/S,STANDARD/S,RADIUS/N,FLOW/N,SIZE/S", X_SETAIR, 0}, {"SETGRID", "X/N,Y/N,ADJUST/S", X_SETGRID, 0},
    {"SETSYMMETRY", "POINT/S,TILE/S,CYCLIC/S,MIRROR/S,ORDER/N/K,CENTERX/N/K,CENTERY/N/K,PLACE/S,WIDTH/N,HEIGHT/N", X_SETSYM, 0},
    {"SETFONT", "NAME,SIZE/N,PLAIN/S,BOLD/S,ITALIC/S,UNDERLINE/S,USEPALETTE/S", X_SETFONT, 0}, {"SETFGCOLOR", "COLNUM/N,RGB/K", X_SETFG, 0}, {"SETBGCOLOR", "COLNUM/N,RGB/K", X_SETBG, 0},
    {"CLOSESTCOLOR", "RED/N/A,GREEN/N/A,BLUE/N/A,REGISTER/S", X_CLOSEST, 0}, {"SETRGB", "INDEX/N/A,RED/N/A,GREEN/N/A,BLUE/N/A", X_SETRGB, 0}, {"GETRGB", "INDEX/N/A,RED/S,GREEN/S,BLUE/S", X_GETRGB, 0},
    {"SCROLL", "X/N/A,Y/N/A,SCREEN/S", X_SCROLL, 0}, {"RESET", "", X_RESET, 0}, {"PANEL", "ON/S,OFF/S,TOGGLE/S", X_PANEL, 0}, {"TITLE", "ON/S,OFF/S,TOGGLE/S", C_BAR, &bar_on},
    {"CURSOR", "ON/S,OFF/S,TOGGLE/S", X_NONE, 0}, {"MOVETO", "X/N/A,Y/N/A", X_MOVETO, 0}, {"MBUTTONS", "SELECTDOWN/S,SELECTUP/S,MENUDOWN/S,MENUUP/S", X_MBUTTONS, 0},
    {"LEFTMOUSE", "UP/S,DOWN/S,CLICK/S", X_LEFT, 0}, {"RIGHTMOUSE", "UP/S,DOWN/S,CLICK/S", X_RIGHT, 0}, {"LOCKGUI", "", X_FINE, 0}, {"UNLOCKGUI", "", X_FINE, 0},
    /* Picture */
    {"LOADPIC", "FILE,COUNT/N,CHGTOFMT/S,KEEPFMT/S,DITHER/S,NODITHER/S", X_LOADPIC, 0}, {"SAVEPIC", "FILE,FORCE/S,START/N,END/N,HAM8/S,HAM6/S,QUALITY/N/K", X_SAVEPIC, 0}, {"PRINT", "", X_NONE, 0},
    {"FLIPPICX", FRAMES_, X_FLIPX, 0}, {"FLIPPICY", FRAMES_, X_FLIPY, 0}, {"SWAPPICTOSPARE", "", C_SWAP, 0}, {"COPYPICTOSPARE", "", C_COPY_SPARE, 0}, {"MERGEINFRONT", "", C_MERGE_F, 0},
    {"MERGEINBACK", "", C_MERGE_B, 0}, {"DELETEPAGE", "", C_DEL_PAGE, 0}, {"SETPAGESIZE", "SCREEN/S,PAGE/S,OVERSCAN/S,CUSTOM/S,WIDTH/N,HEIGHT/N", X_PAGESIZE, 0}, {"SHOWFULLPAGE", "", C_SHOW, 0},
    {"SETSCREENFORMAT", "MODEID,SCREENW/N,SCREENH/N,PAGEW/N,PAGEH/N,COLORS/N,BACK24BIT/S,NOBACK/S,RETAIN/S,NORETAIN/S", X_FORMAT, 0}, {"ABOUT", "", C_ABOUT, 0}, {"QUIT", "FORCE/S", X_QUIT, 0},
    /* Brush */
    {"LOADBRUSH", "FILE,DITHER/S,NODITHER/S,PALETTE/S,NOPALETTE/S", X_LOAD, 0}, {"SAVEBRUSH", "FILE,FORCE/S,MASK/S,NOMASK/S", X_SAVEBRUSH, 0}, {"COPYBRUSH", "MASK/S,NOMASK/S", C_BCOPY, 0}, {"PASTEBRUSH", "", C_BPASTE, 0},
    {"RESTOREBRUSH", "", C_BRESTORE, 0}, {"COPYBRUSHTOSPARE", "", C_BTO_SPARE, 0}, {"SWAPBRUSHTOSPARE", "", C_BSWAP, 0}, {"MORPHBRUSH", "COUNT/N", X_MORPH, 0}, {"STRETCHBRUSH", "X/N,Y/N", X_STRETCH, 0},
    {"HALFBRUSH", "", C_HALVE, 0}, {"DOUBLEBRUSH", "", C_DOUBLE, 0}, {"DOUBLEBRUSHX", "", C_DOUBLEX, 0}, {"DOUBLEBRUSHY", "", C_DOUBLEY, 0}, {"FLIPBRUSHX", "", C_BFLIPX, 0}, {"FLIPBRUSHY", "", C_BFLIPY, 0},
    {"OUTLINEBRUSH", "", C_OUTLINE, 0}, {"TRIMBRUSH", "", C_TRIM, 0}, {"ROTATEBRUSH90", "", C_ROT90, 0}, {"ROTATEBRUSHANYANGLE", "", C_ROTATE, 0}, {"SHEARBRUSH", "", C_SHEAR, 0}, {"BENDBRUSHX", "", C_BENDH, 0},
    {"BENDBRUSHY", "", C_BENDV, 0}, {"ROTATEHANDLE", "", C_HANDLE, 0}, {"PLACEHANDLE", "", C_PLACE, 0}, {"SOLIDBODY", OFFON, C_SOLID, 0}, {"FRAMEONLY", OFFON, C_FRAME_ONLY, &O.frame_only}, {"FREEBRUSH", "", C_BFREE, 0},
    {"BRUSHBGTOFG", "", C_BG_FG, 0}, {"SWAPBRUSHBGFG", "", C_BG_X_FG, 0}, {"USEBRUSHPALETTE", "", C_BPAL, 0}, {"REMAPBRUSH", "", C_BREMAP, 0}, {"CHANGEBRUSHTRANS", "", C_BTRANS, 0},
    /* Mode */
    {"MATTE", "", C_MODE + M_MATTE, 0}, {"COLOR", "", C_MODE + M_COLOUR, 0}, {"REPLACE", "", C_MODE + M_REPLACE, 0}, {"SMEAR", "", C_MODE + M_SMEAR, 0}, {"SHADE", "", C_MODE + M_SHADE, 0},
    {"BLEND", "", C_MODE + M_BLEND, 0}, {"CYCLE", "", C_MODE + M_CYCLE, 0}, {"SMOOTH", "", C_MODE + M_SMOOTH, 0}, {"MIX", "", C_MODE + M_MIX, 0}, {"HBRITE", "", C_MODE + M_HBRITE, 0}, {"RUBTHRU", "", C_MODE + M_RUB, 0},
    /* Anim */
    {"LOADANIM", "FILE,CHGTOFMT/S,KEEPFMT/S,SHOW/S,NOSHOW/S,APPEND/S,NOAPPEND/S", X_LOADANIM, 0},
    {"SAVEANIM", "FILE,START/N,END/N,OP5/S,OP8WORD/S,OP8LONG/S,FORCE/S,NYXANIM/S,NYX24/S,HAM8/S,HAM6/S", X_SAVEANIM, 0}, {"ANIMSOUND", "FILE,OFF/S,VOLUME/N/K,START/N/K,LOOP/S", X_SOUND, 0}, {"SOUND", "FILE,OFF/S,VOLUME/N/K,START/N/K,LOOP/S", X_SOUND, 0}, {"ANIMMOVE", "", C_MOVE, 0}, {"LOADMOVE", "FILE/F", X_NONE, 0},
    {"SAVEMOVE", "FILE/A,FORCE/S", X_NONE, 0},
    {"SETMOVECOORDS", "DX/N/K,DY/N/K,DZ/N/K,AX/N/K,AY/N/K,AZ/N/K,DISPBRUSH/S,NODISPBRUSH/S,ANGBRUSH/S,NOANGBRUSH/S,CYCLIC/S,NOCYCLIC/S,GOBACK/S", X_MOVEC, 0},
    {"SETMOVEOPTS", "SLOWIN/N/K,SLOWOUT/N/K,COUNT/N,GOFROM/S,COMETO/S,FORWARD/S,INPLACE/S,BACKWARD/S", X_MOVEO, 0}, {"SETMOVEFADE", "START/N/K,END/N/K", X_MOVEF, 0},
    {"RECORDMOVE", "PREVIEW/S,TRAILS/S,FILL/S,DRAW/S", X_RECORD, 0}, {"CAMERAMOVE", "", C_CAMERA, 0}, {"LOADCAM", "FILE/F", X_NONE, 0}, {"SAVECAM", "FILE/A,FORCE/S", X_NONE, 0},
    {"SETCAMCOORDS", "DX/N/K,DY/N/K,DZ/N/K,DISPCAM/S,NODISPCAM/S,CYCLIC/S,NOCYCLIC/S", X_CAMC, 0}, {"SETCAMOPTS", "SLOWIN/N/K,SLOWOUT/N/K,COUNT/N,GOFROM/S,COMETO/S,WRAP/S,NOWRAP/S", X_CAMO, 0},
    {"RECORDCAM", "PREVIEW/S,NEW/S,BEFORE/S,AFTER/S", X_RECCAM, 0}, {"LOADANIMBRUSH", "FILE,DITHER/S,NODITHER/S,PALETTE/S,NOPALETTE/S", C_ABLOAD, 0}, {"SAVEANIMBRUSH", "FILE,FORCE/S", X_SAVE, 0},
    {"PICKANIMBRUSH", "LEFT/N,TOP/N,WIDTH/N,HEIGHT/N,COUNT/N,CUT/S", X_PICKCELS, 0}, {"SETANIMBRUSH", "FORWARD/S,REVERSE/S,PING/S,DURATION/N,CURRENT/N", X_SETCELS, 0}, {"USEANIMBRUSH", "", C_ABUSE, 0},
    {"FREEANIMBRUSH", "", C_ABFREE, 0}, {"SETFRAMES", "NUMBER/N", X_SETFRAMES, 0}, {"ADDFRAMES", "NUMBER/N", X_ADDFRAMES, 0}, {"COPYFRAMES", "ALL/S,RANGE/S,INSERT/S,START/N,END/N,BEFORE/N", X_COPYFRAMES, 0},
    {"DELETEFRAMES", FRAMES_, X_DELFRAMES, 0}, {"ANIMCONTROLS", OFFON, C_PANEL, &panel_on},
    {"SETFRAMERATE", "GLOBAL/S,BYFRAME/S,FPS/N,JIFFIES/N," FRAMES_, X_RATE, 0}, {"SETFRAMEPALETTE", "NUMBER/N,MAKE/S," FRAMES_, X_FRAMEPAL, 0}, {"SETPALETTEINFO", "FREE/S,NUMBER/N", C_ONE_PAL, 0},
    {"SETANIMRANGE", "ALL/S,RANGE/S,START/N,END/N", X_ANIMRANGE, 0}, {"PREVFRAME", "", C_PREV, 0}, {"NEXTFRAME", "", C_NEXT, 0}, {"GOTOFRAME", "NUMBER/N,START/S,END/S,AGAIN/S", X_GOTO, 0},
    {"PLAYLOOPFWD", "", C_PLAY, 0}, {"PLAYFORWARD", "", C_ONCE, 0}, {"PLAYPING", "", C_PING, 0}, {"STOPANIM", "", X_FINE, 0}, {"ANIMCOMPRESSED", "", X_NONE, 0}, {"ANIMEXPANDED", "", X_NONE, 0},
    /* Colour */
    {"COLORRANGE", "", C_RANGES, 0}, {"COLORCYCLE", OFFON, C_CYCLE, &cycling}, {"COLORMIXER", OFFON, C_MIXER, 0}, {"ARRANGEPALETTE", OFFON, C_ARRANGE, 0}, {"RESTOREPALETTE", "", C_PRESTORE, 0},
    {"DEFAULTPALETTE", "", C_PDEFAULT, 0}, {"LOADPALETTE", "FILE/F", C_PLOAD, 0}, {"SAVEPALETTE", "FILE,FORCE/S", X_SAVE, 0}, {"LOADCOLORSET", "FILE/F", X_NONE, 0}, {"SAVECOLORSET", "FILE,FORCE/S", X_NONE, 0},
    {"BGTOFG", FRAMES_, X_BGFG, 0}, {"SWAPBGFG", FRAMES_, X_SWAPBGFG, 0}, {"REMAP", FRAMES_, X_REMAP, 0}, {"RECOMPUTE", FRAMES_, C_RECOMPUTE, 0}, {"TRUECOLOR", OFFON, C_TRUE, &P.rgb},
    /* Effect */
    {"SHOWSTENCIL", "", C_SSHOW, 0}, {"SETSTENCIL", "FIRST/N,LAST/N", X_SETSTENCIL, 0}, {"REMAKESTENCIL", "", C_REMAKE, 0}, {"PAINTSTENCIL", OFFON, C_SPAINT, &painting_stencil}, {"REVERSESTENCIL", "", C_SREVERSE, 0},
    {"STENCIL", OFFON, C_STENCIL_ON, &O.stencil_on}, {"FREESTENCIL", "", C_SFREE, 0}, {"LOADSTENCIL", "FILE/F", C_SLOAD, 0}, {"SAVESTENCIL", "FILE,FORCE/S", X_SAVE, 0},
    {"LIGHT", OFFON ",LOCKON/S,LOCKOFF/S", X_LIGHT, 0}, {"LIGHTMERGE", "", X_LIGHTMERGE, 0}, {"DIM", OFFON, X_NONE, 0}, {"LAYER", "NUMBER/N," OFFON ",OFFSET/N/K,DIM/N/K", X_LAYER, 0},
    {"GETLAYER", "NUMBER/N/A,STATUS/S,OFFSET/S,DIM/S", X_GETLAYER, 0}, {"GETLIGHT", "STATUS/S,LOCKED/S", X_GETLIGHT, 0}, {"FIXBG", "", C_FIX, 0}, {"FREEBG", "", C_UNFIX, 0}, {"LOCKFG", "", C_LOCKFG, 0},
    {"ANTIALIAS", "OFF/S,LOW/S,HIGH/S", X_AA, 0}, {"PROCESS", OFFON, C_PROCESS, &O.process_on}, {"SETTINT", "", X_TINT, 0}, {"SETHUE", "", X_HUE, 0}, {"SETVALUE", "", X_VALUE, 0},
    {"TRANSLUCENCY", OFFON, C_TRANS, &O.trans_on}, {"SETTRANSLUCENCY", "LEVEL/N", X_TRANS, 0}, {"PRESSURE", OFFON, X_NONE, 0}, {"SETPRESSURE", "", X_NONE, 0}, {"OPENMEDIA", "FILE/F", X_NONE, 0}, {"CLOSEMEDIA", "", X_NONE, 0},
    {"SETMEDIUM", "", C_MEDIUM, 0}, {"TEXTURE", OFFON, C_TEXTURE, &O.texture_on}, {"LOADTEXTURE", "FILE/F", C_TLOAD, 0}, {"INVERTTEXTURE", "", C_TINVERT, 0}, {"FREETEXTURE", "", X_FREETEX, 0},
    {"ENTERPERSP", "", X_ENTER, 0}, {"EXITPERSP", "", X_EXIT, 0}, {"RESETPERSP", "", C_PRESET, 0}, {"PERSPFILLSCREEN", "", C_PFILL, 0}, {"CENTERPERSP", "X/N,Y/N", X_CENTER, 0}, {"SETPERSPDEPTH", "DEPTH/N", X_PDEPTH, 0},
    {"SETPERSP", "DX/N/K,DY/N/K,DZ/N/K,AX/N/K,AY/N/K,AZ/N/K,BRUSH/S,NOBRUSH/S", X_SETPERSP, 0}, {"FIXPERSP", "X/S,Y/S,Z/S", X_NONE, 0},
    {"SETPERSPOPTS", "X/N/K,Y/N/K,Z/N/K,FROMBRUSH/S,ANGLESTEP/N/K,BRUSH/S,SCREEN/S,ANGLE/S,POS/S", X_POPTS, 0},
    /* Prefs */
    {"COORDS", OFFON, C_COORDS, &O.coords}, {"FASTFB", OFFON, C_FASTFB, &O.fastfb}, {"MULTICYCLE", OFFON, C_MULTI, &O.multicycle}, {"BESQUARE", OFFON, C_SQUARE, &O.square}, {"WORKBENCH", OFFON, X_NONE, 0},
    {"EXCLBRUSH", OFFON, C_EXCL, &O.exclbrush}, {"AUTOTRANSP", OFFON, C_AUTOT, &O.autotransp}, {"AUTOGRID", OFFON, C_AUTOG, &O.autogrid}, {"ORIGINUL", OFFON, C_ORIGIN, &O.origin_ul}, {"FASTADJUST", OFFON, X_NONE, 0},
    {"MOUSETRACK", OFFON, X_NONE, 0}, {"SETICONS", "", X_NONE, 0}, {"RESETSETTINGS", "", X_NONE, 0}, {"RESTORESETTINGS", "", X_PRESTORE, 0}, {"SAVESET", "", C_PREFS, 0},
    /* questions */
    {"GETANIMBRUSH", "DIRECTION/S,DURATION/S,CURRENT/S", X_G_CELS, 0}, {"GETAIRBRUSH", "TYPE/S,RADIUS/S,FLOW/S", X_G_AIR, 0}, {"GETANIMRANGE", "RANGE/S,START/S,END/S", X_G_RANGE, 0}, {"GETBGCOLOR", "COLOR/S", X_G_BG, 0},
    {"GETFGCOLOR", "COLOR/S", X_G_FG, 0}, {"GETCAMCOORDS", "DX/S,DY/S,DZ/S,DISPLACEMENT/S,CYCLIC/S", X_G_MOVEC, 0}, {"GETCAMOPTS", "SLOWIN/S,SLOWOUT/S,COUNT/S,FROMTO/S,WRAP/S", X_G_MOVEO, 0},
    {"GETCOORD", "X/S,Y/S", X_G_COORD, 0}, {"GETCURFRAME", "FRAME/S", X_G_FRAME, 0}, {"GETFILL", "TYPE/S,RANGE/S,DITHER/S,DITHERTYPE/S", X_G_FILL, 0}, {"GETFONT", "NAME/S,SIZE/S,STYLE/S", X_G_FONT, 0},
    {"GETFRAMEPALETTE", "NUMBER/S", X_G_FPAL, 0}, {"GETFRAMERATE", "TYPE/S,FPS/S,JIFFIES/S", X_G_RATE, 0}, {"GETFRAMES", "NUMBER/S", X_G_FRAMES, 0}, {"GETGRID", "X/S,Y/S", X_G_GRID, 0},
    {"GETMOVECOORDS", "DX/S,DY/S,DZ/S,AX/S,AY/S,AZ/S,DISPLACEMENT/S,ANGLE/S,CYCLIC/S", X_G_MOVEC, 0}, {"GETMOVEOPTS", "SLOWIN/S,SLOWOUT/S,COUNT/S,FROMTO/S,DIRECTION/S", X_G_MOVEO, 0}, {"GETMOVEFADE", "START/S,END/S", X_G_MOVEF, 0},
    {"GETPAGESIZE", "WIDTH/S,HEIGHT/S", X_G_PAGE, 0}, {"GETPEN", "PENNUM/S", X_G_PEN, 0}, {"GETPENSIZE", "SIZE/S", X_G_PSIZE, 0},
    {"GETSCREENFORMAT", "MODEID/S,SCREENW/S,SCREENH/S,PAGEW/S,PAGEH/S,COLORS/S,BACK/S,RETAIN/S", X_G_SCREEN, 0}, {"GETSPACE", "TYPE/S,VALUE/S", X_G_SPACE, 0},
    {"GETSYMMETRY", "TYPE/S,MIRROR/S,ORDER/S,CENTERX/S,CENTERY/S,WIDTH/S,HEIGHT/S", X_G_SYM, 0}, {"GETTRANSLUCENCY", "LEVEL/S", X_G_TRANS, 0}, {"GETPIXEL", "X/N/A,Y/N/A,RGB/S", X_G_PIXEL, 0}, {0, 0, 0, 0}};

/* ---- answers: "RED 0 GREEN 255 BLUE 255", or with switches only those values ---- */

static struct { const struct Arg *a; int n, asked; const char *form; char *to; } ans;
static void ans_begin(const char *form, const struct Arg *a, int first, char *to) { /* first: where the switches start */
  ans.form = form, ans.a = a + first, ans.to = to, ans.n = 0, ans.asked = 0;
  for (; first > 0; --first) {
    while (*ans.form && *ans.form != ',') ++ans.form;
    ans.form += *ans.form == ',';
  }
}
static void ans_text(const char *s) { /* the next one */
  const char *f = ans.form;
  int i, any = 0;
  for (i = 0; i < 12; ++i) any |= ans.a[i].on;
  if (!any || ans.a[ans.n].on) {
    if (ans.asked++) *ans.to++ = ' ';
    if (!any) {
      while (*f && *f != '/') *ans.to++ = *f++;
      *ans.to++ = ' ';
    }
    ans.to = str_add(ans.to, s);
  }
  while (*ans.form && *ans.form != ',') ++ans.form;
  ans.form += *ans.form == ',';
  ++ans.n;
}
static void ans_num(int v) {
  char b[16];
  str_num(b, v);
  ans_text(b);
}

/* ---- the work ---- */

static int given(const struct Arg *a, int from, int n) { /* all of them */
  for (; n > 0; --n, ++from)
    if (!a[from].on) return 0;
  return 1;
}
static int there(const char *name) {
  const int f = f_open(name, 0);
  if (f) f_close(f);
  return f != 0;
}
static int may_write(const char *name, int force) { /* the user decides about a file that is there, unless the script does */
  int ok;
  if (force || !*name || !there(name)) return 1;
  AN.on = 0;
  ok = ui_ask("There is a file of this name already.", "Overwrite", "Cancel");
  AN.on = 1;
  return ok;
}
static void with_file(const struct Arg *a) { if (a->on) AN.file = a->s; }
static void with_numbers(int a, int b) { AN.n[0] = a, AN.n[1] = b, AN.nn = 2; }
static int draw_now(int how) { /* sh, as if it had been drawn with the mouse. how: 0 outline, 1 filled, 2 both */
  const int keep = undo_steps();
  right = 0;
  ink_setup(0);
  grad_x = (sh.x0 + sh.x1) / 2, grad_y = (sh.y0 + sh.y1) / 2;
  if (sh.type == S_ELLIPSE || sh.type == S_POLY) grad_x = sh.x0, grad_y = sh.y0;
  dab_begin();
  shape_draw(&sh, how, 0);
  op_commit();
  if (painting_stencil) stencil_painted(keep);
  return 0;
}
static int range_of(const struct Arg *a, int *from, int *to) { /* ALL, CURRENT, RANGE, START, END; 0: it makes no sense */
  *from = *to = frame;
  if (a[0].on) *from = 0, *to = nframes - 1;
  else if (a[2].on || a[3].on || a[4].on) {
    *from = a[3].on ? a[3].n - 1 : 0;
    *to = a[4].on ? a[4].n - 1 : nframes - 1;
  }
  return *from >= 0 && *to >= *from && *to < nframes;
}
static void swap_px(int both) {
  int y, x;
  for (y = 0; y < P.h; ++y) {
    touch(y, 0, P.w);
    for (x = 0; x < P.w; ++x) {
      px *const p = &P.work[y * P.w + x];
      if (*p == bg) *p = fg;
      else if (both && *p == fg) *p = bg;
    }
  }
  op_commit();
}
static void remap_px(void) { /* the palette has been changed: what was a colour becomes the one that is closest now */
  px to[256];
  int i;
  if (P.rgb) return;
  for (i = 0; i < 256; ++i) to[i] = (px)nearest(last_colours.rgb[i]);
  for (i = 0; i < P.h; ++i) {
    int x;
    touch(i, 0, P.w);
    for (x = 0; x < P.w; ++x) P.work[i * P.w + x] = to[P.work[i * P.w + x] & 255];
  }
  op_commit();
}
static int each_frame(const struct Arg *a, int what, char *result) {
  int from, to, i;
  const int at = frame;
  if (!range_of(a, &from, &to)) return str_add(result, "There are no such frames."), RC_ERROR;
  op_group = op_new_group();
  for (i = from; i <= to; ++i) {
    if (i != frame) frame_go(i);
    if (what == X_CLEAR) {
      const int g = op_group;
      command(C_CLEAR);
      op_group = g;
    } else if (what == X_FLIPX || what == X_FLIPY) page_flip(what == X_FLIPY), op_commit();
    else if (what == X_REMAP) remap_px();
    else swap_px(what == X_SWAPBGFG);
  }
  op_group = 0;
  if (frame != at) animate_goto(at);
  return 0;
}
static int fill_at(int x, int y, int to_bg) {
  const int keep = undo_steps();
  ink_setup(0);
  mask_flood(x, y, to_bg);
  if (mask_box.x1 <= mask_box.x0) return 0;
  grad_x = x, grad_y = y;
  mask_fill(0);
  op_commit();
  if (painting_stencil) stencil_painted(keep);
  return 1;
}
static u32 hex_of(const char *s) {
  u32 v = 0;
  if (s[0] == '0' && (s[1] | 32) == 'x') s += 2;
  while (*s == '#' || *s == '$') ++s;
  for (; *s; ++s) {
    const int c = *s | 32;
    if (*s >= '0' && *s <= '9') v = v << 4 | (u32)(*s - '0');
    else if (c >= 'a' && c <= 'f') v = v << 4 | (u32)(c - 'a' + 10);
    else break;
  }
  return v;
}
static int mouse_to(int x, int y, int type, int button) { /* in pixels of the page */
  struct Ev e;
  const struct View *v = &view[magnified];
  e.type = type, e.key = e.qual = 0, e.button = button;
  e.x = v->r.x0 + (x - v->px) * v->zoom, e.y = v->r.y0 + (y - v->py) * v->zoom;
  if (!inside(&v->r, e.x, e.y)) return 0;
  mouse(&e);
  return 1;
}
static int colour_of(const struct Arg *a, char *result, px *c, int *i) { /* COLNUM/N, RGB/K */
  *i = -1;
  if (a[1].on) *c = to_page(hex_of(a[1].s));
  else if (a[0].on && a[0].n >= 0 && a[0].n < ncol) *i = a[0].n;
  else return str_add(result, "There is no such colour."), RC_ERROR;
  return 0;
}
static int set_format(const struct Arg *a, char *result) {
  int i, k, best = -1, d = 0;
  const char *s = a[0].s;
  const u32 id = s[0] == '0' && (s[1] | 32) == 'x' ? hex_of(s) : s[0] >= '0' && s[0] <= '9' ? (u32)str_val(s) : 0;
  if (!a[0].on) {
    command(C_FORMAT);
    return 0;
  }
  while (a[5].on && 1 << d < a[5].n && d < 24) ++d;
  for (i = 0; i < nmodes; ++i) {
    int fits = id && modes[i].id == id;
    if (!fits && !id)
      for (k = 0; modes[i].name[k] && !fits; ++k) { /* a part of its name */
        int n = 0;
        while (s[n] && (s[n] | 32) == (modes[i].name[k + n] | 32)) ++n;
        fits = !s[n];
      }
    if (!fits) continue;
    if (best < 0 || (d && modes[i].depth == d && modes[best].depth != d)) best = i;
  }
  if (best < 0) return str_add(result, "There is no such screen format."), RC_ERROR;
  want_mode = modes[best];
  want_w = a[1].on ? CLAMP(a[1].n, 320, want_mode.ow) : want_mode.w, want_h = a[2].on ? CLAMP(a[2].n, 200, want_mode.oh) : want_mode.h;
  want_depth = want_mode.kind == K_PLANAR && d ? CLAMP(d, 1, want_mode.depth) : want_mode.kind == K_PLANAR ? MIN(want_mode.depth, D.depth) : want_mode.depth;
  want_rgb = a[6].on || (!a[7].on && KIND_IS_RGB(want_mode.kind));
  want_keep = !a[9].on, want_page = 1;
  change_format();
  want_keep = 1;
  if (quit || !a[3].on || !a[4].on) return 0;
  with_numbers(a[3].n, a[4].n);
  command(C_SIZE);
  return 0;
}
static int set_fill(const struct Arg *a) {
  static const u8 types[7] = {F_SOLID, F_PERSP, F_PATTERN, F_RUB, F_BRUSH, F_WRAP, F_HBRITE}, ways[8] = {G_VERT, G_HORIZ, G_HLINE, G_LINE, G_SHAPED, G_CIRC, G_CONT, G_HIGH};
  int i, n = 0;
  for (i = 0; i < 21; ++i) n |= a[i].on;
  if (!n) return req_fill(), 0;
  if (a[20].on && custom) brush_free(pattern), pattern = brush_copy(custom);
  for (i = 0; i < 7; ++i)
    if (a[i].on) O.fill = types[i];
  if (O.fill == F_RUB && !spare_make()) return 0;
  for (i = 0; i < 8; ++i)
    if (a[7 + i].on) O.fill = F_RANGE, O.grad = ways[i];
  if (a[15].on) cur_range = CLAMP(a[15].n, 1, NRANGES) - 1;
  if (a[16].on) C.range[cur_range].amount = CLAMP(a[16].n, 0, 100), C.range[cur_range].dither = 2;
  if (a[17].on) C.range[cur_range].dither = 2;
  if (a[18].on) C.range[cur_range].dither = 1;
  if (a[19].on) C.range[cur_range].dither = 0;
  ++colours_version;
  return 0;
}
static void set_move(const struct Arg *a, int camera) { /* the coordinates */
  int i;
  const struct Arg *const s = camera ? a + 3 : a + 6;
  for (i = 0; i < 3; ++i) {
    if (a[i].on) MV.d[i] = CLAMP(a[i].n, -30000, 30000);
    if (!camera && a[3 + i].on) MV.a[i] = CLAMP(a[3 + i].n, -3600, 3600) * 10;
  }
  if (s[0].on || s[1].on) MV.brush_d = s[0].on;
  if (!camera && (s[2].on || s[3].on)) MV.brush_a = s[2].on;
  if (s[camera ? 2 : 4].on || s[camera ? 3 : 5].on) MV.cyclic = s[camera ? 2 : 4].on;
  if (!camera && s[6].on && MV.have_start) V.at = MV.start;
}
static void do_move_now(int camera) {
  if (MV.count < 1) MV.count = MAX(nframes, 10);
  sys_pointer(PTR_BUSY);
  hover_off();
  if (camera ? !camera_move(&MV, move_fill) : !move_draw(&MV, move_trails, move_fill)) AN.failed = 1, str_add(AN.told, "Stopped, or there is not enough memory.");
  if (!camera && MV.count > 0 && !MV.come_to) {
    struct Persp v;
    move_space(&MV, MV.count - 1, &v);
    V = v;
  }
  note[0] = 0;
  panel_on = nframes > 1;
  redraw_all();
}
static int copy_range(int from, int to, int before, char *result) { /* counted from 0 */
  const int n = to - from + 1;
  int k;
  if (from < 0 || n < 1 || to >= nframes || before < 0 || before > nframes) return str_add(result, "There are no such frames."), RC_ERROR;
  for (k = 0; k < n; ++k) {
    frame_go(from + k < before ? from + k : from + 2 * k);
    if (!frames_insert(before + k, 1)) return frames_done(), str_add(result, no_memory), RC_ERROR;
  }
  frame_go(before);
  frames_done();
  return 0;
}
static void merge_lights(void) {
  int y, x;
  px *line = mem_get((u32)P.w * 4);
  if (!L.on || !line) {
    mem_put(line);
    return;
  }
  for (y = 0; y < P.h; ++y) {
    const px *p = light_row(y, P.base + y * P.w);
    if (p == P.base + y * P.w) continue;
    copy_mem(line, p, (u32)P.w * 4);
    touch(y, 0, P.w);
    for (x = 0; x < P.w; ++x) P.work[y * P.w + x] = line[x];
  }
  mem_put(line);
  op_commit();
  L.on = 0;
  light_changed();
  redraw_all();
}

static int ask_state(const char *form, const struct Arg *a, char *r, int cmd) { /* the questions; -1: it is none */
  static const char *const fills[] = {"SOLID", "BRUSH", "WRAP", "PERSPECTIVE", "RUB", "HBRITE", "PATTERN", "RANGE"}, *const spaces[] = {"CONTINUOUS", "NTHDOT", "NTOTAL", "AIRBRUSH"};
  static const char *const grads[] = {"HORIZ", "VERT", "HLINE", "LINE", "SHAPE", "CIR", "CONT", "HI"}, *const dithers[] = {"SMOOTH", "PATDITHER", "RANDOM"};
  int i;
  ans_begin(form, a, cmd == X_GETRGB || cmd == X_GETLAYER ? 1 : 0, r);
  switch (cmd) {
    case X_GETRGB: {
      const u32 c = a[0].n >= 0 && a[0].n < ncol ? C.rgb[a[0].n] : 0;
      if (a[0].n < 0 || a[0].n >= ncol) return str_add(r, "There is no such colour."), RC_ERROR;
      ans_num((int)(c >> 16 & 255)), ans_num((int)(c >> 8 & 255)), ans_num((int)(c & 255));
      return 0;
    }
    case X_GETLAYER:
      i = a[0].n - 1;
      if (i < 0 || i > 3) return str_add(r, "Layers are 1 to 4."), RC_ERROR;
      ans_text(L.layer[i] ? "ON" : "OFF"), ans_num(L.frame[i]), ans_num(L.dim[i] * 48);
      return 0;
    case X_GETLIGHT: ans_text(L.on ? "ON" : "OFF"), ans_text(L.lock ? "LOCKON" : "LOCKOFF"); return 0;
    case X_G_CELS: ans_text(cel_dir == 1 ? "FORWARD" : cel_dir == -1 ? "REVERSE" : "PING"), ans_num(cel_duration), ans_num(ncels ? cel + 1 : 0); return 0;
    case X_G_AIR: ans_text(O.air_type ? "STANDARD" : "OLD"), ans_num(O.air_radius), ans_num(O.air_flow); return 0;
    case X_G_RANGE: ans_text(play_from > 1 || play_to ? "RANGE" : "ALL"), ans_num(play_from), ans_num(play_to ? play_to : nframes); return 0;
    case X_G_BG: str_num(r, bgi); return 0;
    case X_G_FG: str_num(r, fgi); return 0;
    case X_G_COORD: ans_num(mx), ans_num(my); return 0;
    case X_G_FRAME: str_num(r, frame + 1); return 0;
    case X_G_FRAMES: str_num(r, nframes); return 0;
    case X_G_FILL: ans_text(O.fill == F_RANGE ? grads[O.grad & 7] : fills[O.fill & 7]), ans_num(cur_range + 1), ans_num(C.range[cur_range].amount), ans_text(dithers[CLAMP(C.range[cur_range].dither, 0, 2)]); return 0;
    case X_G_FONT: ans_text(font_name), ans_num(font_size), ans_text(text_bold ? text_italic ? "BOLD ITALIC" : "BOLD" : text_italic ? "ITALIC" : text_under ? "UNDERLINE" : "PLAIN"); return 0;
    case X_G_FPAL: str_num(r, frames[frame].pal ? frame + 1 : 1); return 0;
    case X_G_RATE: ans_text(frames[frame].delay ? "BYFRAME" : "GLOBAL"), ans_num(frames[frame].delay ? MAX(60 / frames[frame].delay, 1) : play_rate), ans_num(frames[frame].delay ? frames[frame].delay : 60 / MAX(play_rate, 1)); return 0;
    case X_G_GRID: ans_num(O.gx), ans_num(O.gy); return 0;
    case X_G_PAGE: ans_num(P.w), ans_num(P.h); return 0;
    case X_G_PEN:
      for (i = 9; i > 0 && !(brush_kind == builtins[i].kind && brush_size == builtin_sizes[i]); --i) {}
      if (brush_kind == B_CUSTOM) i = -1;
      str_num(r, i);
      return 0;
    case X_G_PSIZE: str_num(r, brush_size); return 0;
    case X_G_SCREEN: {
      char id[16] = "0x";
      str_hex(id + 2, mode_now.id, 8);
      ans_text(id), ans_num(D.w), ans_num(D.h), ans_num(P.w), ans_num(P.h), ans_num(KIND_IS_RGB(D.kind) ? 16777216 : ncol), ans_text(P.rgb ? "BACK24BIT" : "NOBACK"), ans_text("RETAIN");
      return 0;
    }
    case X_G_SPACE: ans_text(spaces[O.spacing & 3]), ans_num(O.spacing == SP_EVERY ? O.every : O.spacing == SP_TOTAL ? O.total : O.spacing == SP_AIR ? O.sprays : 0); return 0;
    case X_G_SYM: ans_text(O.sym == SYM_TILE ? "TILE" : "POINT"), ans_text(O.sym == SYM_CYCLIC ? "CYCLIC" : "MIRROR"), ans_num(O.sym_order), ans_num(O.sym_x), ans_num(O.sym_y), ans_num(O.sym_w), ans_num(O.sym_h); return 0;
    case X_G_TRANS: str_num(r, O.trans); return 0;
    case X_G_MOVEC: {
      const int camera = form[15] == 'D' && form[16] == 'I'; /* after DX, DY and DZ */
      for (i = 0; i < 3; ++i) ans_num(MV.d[i]);
      for (i = 0; i < 3 && !camera; ++i) ans_num(MV.a[i] / 10);
      ans_text(camera ? (MV.brush_d ? "DISPCAM" : "NODISPCAM") : MV.brush_d ? "DISPBRUSH" : "NODISPBRUSH");
      if (!camera) ans_text(MV.brush_a ? "ANGBRUSH" : "NOANGBRUSH");
      ans_text(MV.cyclic ? "CYCLIC" : "NOCYCLIC");
      return 0;
    }
    case X_G_MOVEO:
      ans_num(MV.slow_in), ans_num(MV.slow_out), ans_num(MV.count), ans_text(MV.come_to ? "COMETO" : "GOFROM");
      for (i = 0; form[i]; ++i) {}
      ans_text(form[i - 3] == 'P' ? (move_fill ? "WRAP" : "NOWRAP") : MV.record == 2 ? "BACKWARD" : MV.record ? "INPLACE" : "FORWARD");
      return 0;
    case X_G_MOVEF: ans_num(MV.fade == 1 ? 255 : 0), ans_num(MV.fade == 2 ? 255 : 0); return 0;
    case X_G_PIXEL:
      if ((u32)a[0].n >= (u32)P.w || (u32)a[1].n >= (u32)P.h) return str_add(r, "This is not on the page."), RC_ERROR;
      {
        const px c = P.base[a[1].n * P.w + a[0].n];
        if (a[2].on || P.rgb) str_hex(r, rgb_of(c), 6);
        else str_num(r, (int)c);
      }
      return 0;
    default: return -1;
  }
}

static int work(int cmd, const struct Cmd *c, struct Arg *a, char *result) {
  int i, k, from, to;
  const int how = a[1].on ? 2 : a[0].on;
  i = ask_state(c->form, a, result, cmd);
  if (i >= 0) return i;
  switch (cmd) {
    case X_FINE: return 0;
    case X_NONE: return str_add(result, "NyxPaint has nothing like this."), RC_WARN;
    case X_SETPEN:
      if (a[0].n < 0 || a[0].n > 9) return str_add(result, "Brushes are 0 to 9."), RC_ERROR;
      brush_builtin(builtins[a[0].n].kind, builtin_sizes[a[0].n]);
      if (tool == T_BRUSH) set_tool(T_FREE, 0);
      toolbox_draw();
      return 0;
    case X_SETPENSIZE:
      if (a[0].on) AN.n[0] = a[0].n, AN.nn = 1;
      if (brush_kind == B_CUSTOM) brush_builtin(B_ROUND, 1);
      command(C_BSIZE);
      return 0;
    case X_FREEHAND: set_tool(T_FREE, how); return 0;
    case X_LINE:
      set_tool(T_LINE, 0);
      if (!given(a, 0, 4)) return 0;
      sh.type = S_LINE, sh.x0 = a[0].n, sh.y0 = a[1].n, sh.x1 = a[2].n, sh.y1 = a[3].n;
      return draw_now(0);
    case X_CURVE:
      set_tool(T_CURVE, 0);
      if (!given(a, 0, 6)) return 0;
      sh.type = S_CURVE, sh.x0 = a[0].n, sh.y0 = a[1].n, sh.x2 = a[2].n, sh.y2 = a[3].n, sh.x1 = a[4].n, sh.y1 = a[5].n;
      return draw_now(0);
    case X_FILL:
      set_tool(T_FILL, 0);
      if (!given(a, 0, 2)) return 0;
      if (!a[3].on) return fill_at(a[0].n, a[1].n, a[2].on), 0;
      k = frame;
      op_group = op_new_group();
      for (i = 0; i < nframes; ++i) frame_go(i), fill_at(a[0].n, a[1].n, a[2].on);
      op_group = 0;
      animate_goto(k);
      return 0;
    case X_AIRBRUSH:
      if (tool == T_AIR && !a[0].on) O.air_type = !O.air_type;
      set_tool(T_AIR, 0);
      if (!given(a, 0, 2)) return 0;
      right = 0;
      ink_setup(0);
      dab_begin();
      spray(a[0].n, a[1].n);
      op_commit();
      return 0;
    case X_RECT:
      k = a[5].on ? 2 : a[4].on;
      set_tool(T_RECT, k);
      if (!given(a, 0, 4)) return 0;
      if (a[2].n < 1 || a[3].n < 1) return str_add(result, "The size is wrong."), RC_ERROR;
      sh.type = S_RECT, sh.x0 = a[0].n, sh.y0 = a[1].n, sh.x1 = a[0].n + a[2].n - 1, sh.y1 = a[1].n + a[3].n - 1;
      return draw_now(k);
    case X_CIRCLE:
    case X_ELLIPSE:
      i = cmd == X_CIRCLE ? 3 : 4;
      k = a[i + 1].on ? 2 : a[i].on;
      set_tool(cmd == X_CIRCLE ? T_CIRC : T_ELL, k);
      if (!given(a, 0, i)) return 0;
      sh.type = S_ELLIPSE, sh.x0 = a[0].n, sh.y0 = a[1].n, sh.rot = 0;
      sh.rx = ABS(cmd == X_CIRCLE ? a[2].n : a[2].n - a[0].n);
      sh.ry = cmd == X_ELLIPSE ? ABS(a[3].n - a[1].n) : O.square ? sh.rx * D.ax / D.ay : sh.rx;
      if (sh.rx > 8000 || sh.ry > 8000) return str_add(result, "The size is wrong."), RC_ERROR;
      return draw_now(k);
    case X_POLY:
      k = a[17].on ? 2 : a[16].on;
      set_tool(T_POLY, k);
      for (i = 0; i < 8 && a[i * 2].on && a[i * 2 + 1].on; ++i) points[i][0] = (s16)CLAMP(a[i * 2].n, -9999, 9999), points[i][1] = (s16)CLAMP(a[i * 2 + 1].n, -9999, 9999);
      if (!i) return 0;
      if (i < 3) return str_add(result, "This needs three points or more."), RC_ERROR;
      sh.type = S_POLY, sh.pts = points, sh.n = i, sh.x2 = 1, sh.x0 = points[0][0], sh.y0 = points[0][1];
      return draw_now(k);
    case X_BRUSH: {
      struct Rect r;
      struct Brush *b;
      if (a[5].on) return command(C_BRESTORE), 0;
      if (!given(a, 0, 4)) return wand_kind = tool == T_BRUSH ? (wand_kind + 1) % 4 : 0, set_tool(T_BRUSH, 0), toolbox_draw(), 0;
      r.x0 = CLAMP(a[0].n, 0, P.w), r.y0 = CLAMP(a[1].n, 0, P.h), r.x1 = CLAMP(a[0].n + CLAMP(a[2].n, 0, MAXW), 0, P.w), r.y1 = CLAMP(a[1].n + CLAMP(a[3].n, 0, MAXH), 0, P.h);
      if (r.x1 <= r.x0 || r.y1 <= r.y0) return str_add(result, "There is nothing of the page in it."), RC_ERROR;
      b = brush_pick(0, r, a[4].on, 0);
      op_commit();
      if (!b) return str_add(result, no_memory), RC_ERROR;
      brush_taken(b);
      return 0;
    }
    case X_TEXT: {
      const char *s = a[2].s;
      if (!given(a, 0, 3)) return set_tool(T_TEXT, 0), 0;
      if (!font_open(font_name, font_size)) return str_add(result, font_error()), RC_ERROR;
      tool_end();
      right = 0;
      text_x = text_left = CLAMP(a[0].n, -9999, 9999), text_y = CLAMP(a[1].n, -9999, 9999), nadv = 0;
      op_group = op_new_group();
      for (; *s; ++s) ink_setup(0), text_x += text_char(text_x, text_y, *(const u8 *)s), op_commit();
      op_group = 0;
      return 0;
    }
    case X_MAGNIFY:
      if (given(a, 0, 2)) mx = CLAMP(a[0].n, 0, P.w - 1), my = CLAMP(a[1].n, 0, P.h - 1);
      k = a[2].on ? 1 : a[3].on ? 0 : a[0].on ? 1 : !magnified;
      if (k && magnified && a[0].on) command(C_MAGNIFY);
      if (k != magnified) command(C_MAGNIFY);
      return 0;
    case X_ZOOM: command(a[1].on ? C_ZOOMOUT : C_ZOOMIN); return 0;
    case X_CLEAR:
      if (a[5].on && nframes > 1) {
        from = 1, to = nframes;
        if (!req_span("Clear Frames", &from, &to)) return RC_WARN;
        a[0].on = 0, a[2].on = a[3].on = a[4].on = 1, a[3].n = from, a[4].n = to;
      }
      return each_frame(a, cmd, result);
    case X_FLIPX:
    case X_FLIPY:
    case X_BGFG:
    case X_SWAPBGFG:
    case X_REMAP: return each_frame(a, cmd, result);
    case X_SETFILL: return set_fill(a);
    case X_SETSPACE:
      if (!a[0].on && !a[1].on && !a[2].on && !a[3].on) return req_spacing(), 0;
      O.spacing = a[0].on ? SP_TOTAL : a[1].on ? SP_EVERY : a[2].on ? SP_AIR : SP_CONT;
      if (a[4].on && a[0].on) O.total = CLAMP(a[4].n, 1, 9999);
      if (a[4].on && a[1].on) O.every = CLAMP(a[4].n, 1, 999);
      if (a[4].on && a[2].on) O.sprays = CLAMP(a[4].n, 1, 20);
      return 0;
    case X_SETAIR:
      if (!a[0].on && !a[1].on && !a[2].on && !a[3].on) return req_air(), 0;
      if (a[0].on || a[1].on) O.air_type = a[1].on;
      if (a[2].on) O.air_radius = CLAMP(a[2].n, 1, 100);
      if (a[3].on) O.air_flow = CLAMP(a[3].n, 1, 100);
      return 0;
    case X_SETGRID:
      if (!a[0].on && !a[1].on) return req_grid(), toolbox_draw(), 0;
      if (a[0].on) O.gx = CLAMP(a[0].n, 1, 999);
      if (a[1].on) O.gy = CLAMP(a[1].n, 1, 999);
      return 0;
    case X_SETSYM:
      for (i = k = 0; i < 10; ++i) k |= a[i].on;
      if (!k) return req_symmetry(), toolbox_draw(), 0;
      if (a[1].on) O.sym = SYM_TILE;
      else if (a[2].on) O.sym = SYM_CYCLIC;
      else if (a[3].on || (a[0].on && (O.sym == SYM_OFF || O.sym == SYM_TILE))) O.sym = SYM_MIRROR;
      if (a[4].on) O.sym_order = CLAMP(a[4].n, 1, 40);
      if (a[5].on) O.sym_x = CLAMP(a[5].n, 0, MAXW);
      if (a[6].on) O.sym_y = CLAMP(a[6].n, 0, MAXH);
      if (a[8].on) O.sym_w = CLAMP(a[8].n, 4, MAXW);
      if (a[9].on) O.sym_h = CLAMP(a[9].n, 4, MAXH);
      toolbox_draw();
      return 0;
    case X_SETFONT: {
      char name[40];
      for (i = k = 0; i < 7; ++i) k |= a[i].on;
      if (!k) return req_font(), 0;
      if (a[2].on) text_bold = text_italic = text_under = 0;
      if (a[3].on || a[4].on || a[5].on) text_bold = a[3].on, text_italic = a[4].on, text_under = a[5].on;
      if (!a[0].on && !a[1].on) return 0;
      for (i = 0; i < 39 && (a[0].on ? a[0].s : font_name)[i]; ++i) name[i] = (a[0].on ? a[0].s : font_name)[i];
      name[i] = 0;
      if (i > 5 && str_same(name + i - 5, ".font")) name[i - 5] = 0;
      k = a[1].on ? CLAMP(a[1].n, 4, 200) : font_size;
      if (!font_open(name, k)) return str_add(result, font_error()), RC_ERROR;
      str_add(font_name, name), font_size = k;
      return 0;
    }
    case X_SETFG:
    case X_SETBG: {
      px p = 0;
      if ((k = colour_of(a, result, &p, &i)) != 0) return k;
      if (i >= 0) cmd == X_SETFG ? set_fg(i) : set_bg(i);
      else cmd == X_SETFG ? set_fg_px(p) : set_bg_px(p);
      toolbox_draw();
      return 0;
    }
    case X_CLOSEST: str_num(result, nearest_exact((u32)CLAMP(a[0].n, 0, 255) << 16 | (u32)CLAMP(a[1].n, 0, 255) << 8 | (u32)CLAMP(a[2].n, 0, 255))); return 0;
    case X_SETRGB:
      if (a[0].n < 0 || a[0].n >= ncol) return str_add(result, "There is no such colour."), RC_ERROR;
      C.rgb[a[0].n] = (u32)CLAMP(a[1].n, 0, 255) << 16 | (u32)CLAMP(a[2].n, 0, 255) << 8 | (u32)CLAMP(a[3].n, 0, 255);
      if (frames[frame].pal) copy_mem(frames[frame].pal, C.rgb, 1024);
      if (P.rgb && fgi == a[0].n) set_fg(fgi);
      if (P.rgb && bgi == a[0].n) set_bg(bgi);
      show_palette();
      redraw_all();
      return 0;
    case X_SCROLL: tool_end(), scroll(CLAMP(a[0].n, -MAXW, MAXW), CLAMP(a[1].n, -MAXH, MAXH)); return 0;
    case X_RESET: toolbox_on = bar_on = 1, redraw_all(); return 0;
    case X_PANEL:
      k = a[0].on ? 1 : a[1].on ? 0 : !toolbox_on;
      if (k == toolbox_on && k == bar_on) return 0;
      toolbox_on = bar_on = k;
      redraw_all();
      return 0;
    case X_MOVETO: return mouse_to(a[0].n, a[1].n, EV_MOVE, 0) ? 0 : (str_add(result, "This is not in sight."), RC_WARN);
    case X_MBUTTONS:
      for (i = 0; i < 4; ++i)
        if (a[i].on && !mouse_to(mx, my, i & 1 ? EV_UP : EV_DOWN, i / 2)) return RC_WARN;
      return 0;
    case X_LEFT:
    case X_RIGHT:
      if (a[1].on || a[2].on) k = mouse_to(mx, my, EV_DOWN, cmd == X_RIGHT);
      else k = 1;
      if (k && (a[0].on || a[2].on)) k = mouse_to(mx, my, EV_UP, cmd == X_RIGHT);
      return k ? 0 : RC_WARN;
    case X_LOADPIC: {
      char name[PATH];
      AN.keep = a[3].on;
      with_file(a);
      if (!a[1].on || a[1].n < 2 || !a[0].on) return command(C_LOAD), 0;
      if (str_len(a[0].s) >= PATH - 1) return str_add(result, "The name is too long."), RC_ERROR;
      str_add(name, a[0].s);
      load_picture(name);
      if (AN.failed) return 0;
      for (i = 1; i < a[1].n; ++i) { /* the next ones: pic001, pic002... */
        struct Image im;
        const char *e;
        for (k = str_len(name) - 1; k >= 0 && !(name[k] >= '0' && name[k] <= '9'); --k) {}
        for (; k >= 0 && name[k] == '9'; --k) name[k] = '0';
        if (k < 0 || name[k] < '0' || name[k] > '8') return str_add(result, "The names have no numbers."), RC_ERROR;
        ++name[k];
        if ((e = load_image(name, &im)) != 0) return frames_done(), str_add(result, e), RC_ERROR;
        if (!frames_insert(frame + 1, 1)) return mem_put(im.p), frames_done(), str_add(result, no_memory), RC_ERROR;
        frame_go(frame + 1);
        picture_here(&im);
        mem_put(im.p);
      }
      undo_clear();
      frame_go(0);
      frames_done();
      return 0;
    }
    case X_SAVEPIC:
      with_file(a);
      AN.n[0] = a[6].on ? CLAMP(a[6].n, 1, 100) : 90, AN.nn = 1;
      if (!may_write(a[0].s, a[1].on)) return RC_WARN;
      if (a[2].on && a[0].on) { /* one for each frame */
        k = name_kind(a[0].s);
        from = CLAMP(a[2].n, 1, nframes), to = a[3].on ? CLAMP(a[3].n, from, nframes) : nframes;
        frame_keep();
        pictures_save(a[0].s, k == FILE_PNG || k == FILE_JPEG ? k : FILE_IFF, from - 1, to - 1);
        return 0;
      }
      command(a[4].on ? C_SAVE_HAM8 : a[5].on ? C_SAVE_HAM6 : C_SAVE);
      return 0;
    case X_PAGESIZE:
      if (a[4].on && a[5].on) with_numbers(a[4].n, a[5].n);
      else if (a[0].on) with_numbers(D.w, D.h);
      else if (a[2].on) with_numbers(mode_now.ow, mode_now.oh);
      else if (a[1].on) with_numbers(D.w, D.w * 11 / 8 * D.ax / MAX(D.ay, 1)); /* a sheet of paper */
      command(C_SIZE);
      return 0;
    case X_FORMAT: return set_format(a, result);
    case X_QUIT:
      if (!a[0].on) {
        AN.on = 0;
        command(C_QUIT);
        AN.on = 1;
      } else quit = 1;
      return 0;
    case X_LOAD:
      with_file(a);
      command(C_BLOAD);
      if (a[3].on && !AN.failed) command(C_BPAL);
      return 0;
    case X_SAVEBRUSH:
      if (!custom) return str_add(result, "There is no brush."), RC_WARN;
      with_file(a);
      AN.n[0] = 90, AN.nn = 1;
      if (!may_write(a[0].s, a[1].on)) return RC_WARN;
      k = a[0].on ? name_kind(a[0].s) : FILE_IFF;
      command(k == FILE_PNG ? C_BSAVE_PNG : k == FILE_JPEG ? C_BSAVE_JPEG : C_BSAVE);
      return 0;
    case X_SAVE: /* the other files: FILE, FORCE */
      with_file(a);
      if (!may_write(a[0].s, a[1].on)) return RC_WARN;
      command(c->name[4] == 'P' ? C_PSAVE : c->name[4] == 'S' ? C_SSAVE : C_ABSAVE);
      return 0;
    case X_LOADANIM:
      with_file(a);
      AN.keep = a[2].on;
      command(a[5].on ? C_AAPPEND : C_ALOAD);
      return 0;
    case X_SAVEANIM: {
      static const u8 as[4] = {SA_NYX, SA_NYX24, SA_HAM8, SA_HAM6};
      if (!a[0].on) return command(C_ASAVE), 0;
      if (str_len(a[0].s) >= PATH - 12) return str_add(result, "The name is too long."), RC_ERROR;
      if (!may_write(a[0].s, a[6].on)) return RC_WARN;
      k = name_kind(a[0].s) == FILE_NYXANIM ? SA_NYX : SA_ANIM;
      for (i = 0; i < 4; ++i)
        if (a[7 + i].on) k = as[i];
      str_add(anim_name, a[0].s);
      from = a[1].on ? CLAMP(a[1].n, 1, nframes) : 1, to = a[2].on ? CLAMP(a[2].n, from, nframes) : nframes;
      anim_write(k, from, to);
      return 0;
    }
    case X_SOUND: {
      struct Sound s = SND;
      const char *e;
      if (a[1].on) return sound_drop(&SND), 0;
      if (a[0].on) {
        if (str_len(a[0].s) >= PATH) return str_add(result, "The name is too long."), RC_ERROR;
        str_add(s.file, a[0].s), s.pcm = 0, s.n = s.all = 0;
        e = sound_read(&s, MAX(frame_samples(nframes, play_rate), SOUND_RATE * 5));
        if (e) return str_add(result, e), RC_ERROR;
        mem_put(SND.pcm);
      } else if (!HAS_SOUND(&SND) || !(a[2].on || a[3].on || a[4].on)) {
        AN.on = 0, command(C_SOUND), AN.on = 1;
        return 0;
      }
      if (a[2].on) s.volume = CLAMP(a[2].n, 0, 400);
      if (a[3].on) s.start = CLAMP(a[3].n, 1, 99999);
      if (a[4].on || a[0].on) s.round = a[4].on;
      SND = s;
      return 0;
    }
    case X_STRETCH:
      if (!given(a, 0, 2)) return command(C_STRETCH), 0;
      if (brush_kind != B_CUSTOM) return str_add(result, "There is no brush."), RC_WARN;
      with_numbers(a[0].n, a[1].n);
      command(C_BSIZE);
      return 0;
    case X_MORPH:
      if (a[0].on) AN.n[0] = a[0].n, AN.nn = 1;
      command(C_MORPH);
      return 0;
    case X_SETFRAMES:
    case X_ADDFRAMES:
      if (a[0].on) AN.n[0] = a[0].n, AN.nn = 1;
      command(cmd == X_SETFRAMES ? C_SETF : C_ADDN);
      return 0;
    case X_COPYFRAMES:
      if (a[2].on) return given(a, 3, 3) ? copy_range(a[3].n - 1, a[4].n - 1, a[5].n - 1, result) : (str_add(result, "INSERT needs START, END and BEFORE."), RC_ERROR);
      if (a[0].on) with_numbers(1, nframes);
      else if (a[3].on && a[4].on) with_numbers(a[3].n, a[4].n);
      command(C_COPYF);
      return 0;
    case X_DELFRAMES:
      if (a[0].on) return command(C_DELALL), 0;
      if (a[1].on) return command(C_DELF), 0;
      if (a[3].on || a[4].on) {
        if (!range_of(a, &from, &to)) return str_add(result, "There are no such frames."), RC_ERROR;
        with_numbers(from + 1, to + 1);
      }
      command(C_DELR);
      return 0;
    case X_GOTO:
      if (a[1].on || a[2].on || a[3].on) return command(a[1].on ? C_FIRST : a[2].on ? C_LAST : C_AGAIN), 0;
      if (a[0].on) AN.n[0] = a[0].n, AN.nn = 1;
      command(C_GOTO);
      return 0;
    case X_RATE:
      if (!a[2].on && !a[3].on) return command(C_DELAY), 0;
      if (!a[1].on) { /* one speed for all */
        if (!a[2].on) return str_add(result, "GLOBAL needs FPS."), RC_ERROR;
        play_rate = CLAMP(a[2].n, 1, 60);
        for (i = 0; i < nframes; ++i) frames[i].delay = 0;
        return 0;
      }
      if (!range_of(a + 4, &from, &to)) return str_add(result, "There are no such frames."), RC_ERROR;
      k = a[3].on ? CLAMP(a[3].n, 1, 9999) : CLAMP(60 / CLAMP(a[2].n, 1, 60), 1, 9999);
      for (i = from; i <= to; ++i) frames[i].delay = k;
      return 0;
    case X_FRAMEPAL:
      if (a[0].on) return str_add(result, "Palettes have no numbers here: use MAKE."), RC_WARN;
      if (!range_of(a + 2, &from, &to)) return str_add(result, "There are no such frames."), RC_ERROR;
      palettes_all();
      for (i = from; i <= to; ++i) palette_of_frame(i, C.rgb);
      return 0;
    case X_ANIMRANGE:
      play_from = a[2].on ? CLAMP(a[2].n, 1, nframes) : 1;
      play_to = a[3].on && a[3].n < nframes ? CLAMP(a[3].n, play_from, nframes) : 0;
      if (a[0].on) play_from = 1, play_to = 0;
      return 0;
    case X_LIGHT:
      if (a[3].on || a[4].on) L.lock = a[3].on;
      if (a[0].on ? L.on : a[1].on ? !L.on : a[2].on || (!a[3].on && !a[4].on)) command(C_LIGHT_ON);
      else light_changed(), redraw_all();
      return 0;
    case X_LAYER:
      i = a[0].n - 1;
      if (i < 0 || i > 3) return str_add(result, "Layers are 1 to 4."), RC_ERROR;
      if (a[1].on || a[2].on) L.layer[i] = a[2].on;
      else if (a[3].on || (!a[4].on && !a[5].on)) L.layer[i] = !L.layer[i];
      if (a[4].on) L.frame[i] = CLAMP(a[4].n, -9999, 9999);
      if (a[5].on) L.dim[i] = CLAMP((ABS(a[5].n) + 24) / 48, 0, 3); /* from -255 to 255 there */
      light_changed();
      redraw_all();
      return 0;
    case X_LIGHTMERGE: merge_lights(); return 0;
    case X_AA: command(a[2].on ? C_AA2 : a[1].on ? C_AA1 : a[0].on ? C_AA0 : C_AANEXT); return 0;
    case X_TINT: O.process = PR_TINT; return 0;
    case X_HUE: O.process = PR_HUE; return 0;
    case X_VALUE: O.process = PR_VALUE; return 0;
    case X_TRANS:
      if (!a[0].on) return command(C_EFFECTS), 0;
      O.trans = CLAMP(a[0].n, 0, 100);
      return 0;
    case X_FREETEX: mem_put(texture), texture = 0, O.texture_on = 0; return 0;
    case X_PRESTORE: {
      struct Prefs p;
      if (!prefs_load(&p)) return str_add(result, "No settings have been saved."), RC_WARN;
      p.o.stencil_on = O.stencil_on, p.o.texture_on = 0;
      if (p.o.mode == M_RUB) p.o.mode = M_MATTE;
      O = p.o;
      redraw_all();
      return 0;
    }
    case X_ENTER: if (!persp_on) command(C_PERSP); return 0;
    case X_EXIT: if (persp_on) command(C_PERSP); return 0;
    case X_SETPERSP: {
      int turned = 0, *const at[3] = {&V.at.x, &V.at.y, &V.at.z}, *const an[3] = {&V.at.ax, &V.at.ay, &V.at.az};
      for (i = 0; i < 3; ++i) {
        if (a[i].on) *at[i] = CLAMP(a[i].n, -20000, 20000);
        if (a[3 + i].on) *an[i] = CLAMP(a[3 + i].n, -360, 360) * 10, turned = 1;
      }
      if (a[6].on || a[7].on) V.by_brush = a[6].on;
      if (turned) persp_matrix(V.m, V.at.ax, V.at.ay, V.at.az);
      return 0;
    }
    case X_CENTER: V.cx = a[0].on ? CLAMP(a[0].n, -9999, 9999) : mx, V.cy = a[1].on ? CLAMP(a[1].n, -9999, 9999) : my; return 0;
    case X_PDEPTH:
      if (!a[0].on) return command(C_PSET), 0;
      V.dist = CLAMP(a[0].n, 8, 20000);
      return 0;
    case X_POPTS:
      if (a[0].on) V.gx = CLAMP(a[0].n, 1, 9999);
      if (a[1].on) V.gy = CLAMP(a[1].n, 1, 9999);
      if (a[2].on) V.gz = CLAMP(a[2].n, 1, 9999);
      if (a[3].on && custom) V.gx = custom->w, V.gy = custom->h;
      if (a[4].on) V.step = CLAMP(a[4].n, 1, 180) * 10;
      if (a[5].on || a[6].on) V.by_brush = a[5].on;
      return 0;
    case X_MOVEC: set_move(a, 0); return 0;
    case X_CAMC: set_move(a, 1); return 0;
    case X_MOVEO:
    case X_CAMO:
      if (a[0].on) MV.slow_in = CLAMP(a[0].n, 0, 9999);
      if (a[1].on) MV.slow_out = CLAMP(a[1].n, 0, 9999);
      if (a[2].on) MV.count = CLAMP(a[2].n, 1, 9999);
      if (a[3].on || a[4].on) MV.come_to = a[4].on;
      if (cmd == X_MOVEO && (a[5].on || a[6].on || a[7].on)) MV.record = a[7].on ? 2 : a[6].on;
      if (cmd == X_CAMO && (a[5].on || a[6].on)) move_fill = a[5].on;
      return 0;
    case X_MOVEF: MV.fade = a[0].n > a[1].n ? 1 : a[0].n < a[1].n ? 2 : 0; return 0;
    case X_RECORD:
      if (!a[0].on && !a[1].on && !a[2].on && !a[3].on) return command(C_MOVE), 0;
      if (!brush_now()) return str_add(result, "There is no brush."), RC_WARN;
      if (a[0].on) return preview_move(), 0;
      move_trails = a[1].on, move_fill = a[2].on;
      do_move_now(0);
      return 0;
    case X_RECCAM:
      if (a[0].on) return str_add(result, "NyxPaint has no preview of the camera."), RC_WARN;
      if (a[3].on && nframes > 1) animate_goto(MIN(frame + 1, nframes - 1));
      do_move_now(1);
      return 0;
    case X_PICKCELS: {
      struct Rect r;
      if (!given(a, 0, 4)) return command(C_ABPICK), 0;
      r.x0 = CLAMP(a[0].n, 0, P.w), r.y0 = CLAMP(a[1].n, 0, P.h), r.x1 = CLAMP(a[0].n + CLAMP(a[2].n, 0, MAXW), 0, P.w), r.y1 = CLAMP(a[1].n + CLAMP(a[3].n, 0, MAXH), 0, P.h);
      if (r.x1 <= r.x0 || r.y1 <= r.y0) return str_add(result, "There is nothing of the page in it."), RC_ERROR;
      cels_from(r, a[4].on ? CLAMP(a[4].n, 1, nframes) : nframes, a[5].on);
      return 0;
    }
    case X_SETCELS:
      if (!a[0].on && !a[1].on && !a[2].on && !a[3].on && !a[4].on) return req_animbrush(), 0;
      if (a[0].on || a[1].on || a[2].on) cel_dir = a[0].on ? 1 : a[1].on ? -1 : 2;
      if (a[3].on) cel_duration = CLAMP(a[3].n, 1, 9999);
      if (a[4].on && ncels) cel = CLAMP(a[4].n, 1, ncels) - 1;
      return 0;
    case X_SETSTENCIL:
      if (!a[0].on) return command(C_STENCIL), 0;
      if (P.rgb) return str_add(result, "This is for pages with a palette."), RC_ERROR;
      for (i = CLAMP(a[0].n, 0, 255); i <= CLAMP(a[1].on ? a[1].n : a[0].n, 0, 255); ++i) locked[i] = 1;
      command(C_REMAKE);
      return 0;
    default: return str_add(result, "NyxPaint has nothing like this."), RC_WARN;
  }
}

int app_cmd(int id, struct Arg *a, char *result) {
  const struct Cmd *const c = &app_cmds[id];
  int rc = 0, i;
  for (i = 0; i < MAXARGS; ++i) a[i].n = CLAMP(a[i].n, -9999, 9999); /* there is nothing larger on a page */
  if (c->cmd != X_MOVETO && c->cmd != X_MBUTTONS && c->cmd != X_LEFT && c->cmd != X_RIGHT) tool_end();
  if (c->cmd <= C_NONE) {
    rc = work(c->cmd, c, a, result);
  } else if (c->state) { /* ON, OFF, TOGGLE: what it does not need does not happen */
    const int on = c->form[1] == 'N' ? 0 : 1;
    const int now = *c->state != 0, want = a[on].on ? 1 : a[!on].on ? 0 : !now;
    if (c->cmd == C_GRID && a[3].on) command(C_GRID_HERE);
    else if (want != now) command(c->cmd);
  } else {
    if (c->form[0] == 'F' && c->form[1] == 'I') with_file(a);
    command(c->cmd);
  }
  if (!quit) refresh();
  return rc;
}
