/* Tests of RPL on Linux: testrpl DIRECTORY [SCRIPT...]. With a number in place of the first script: damaged programs, so many. */
#include "rpl.h"
#include "../paint/host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long checks, bad;
#define OKAY(c) (++checks, (c) ? 0 : (++bad, printf("line %d: %s\n", __LINE__, #c)))
#define NEAR(a, b) (++checks, fabs((double)(a) - (double)(b)) <= 1e-3 ? 0 : (++bad, printf("line %d: %s is %g, not %g\n", __LINE__, #a, (double)(a), (double)(b))))

static void is_(int line, const char *text, const char *want) { /* what the script leaves on the stack, or what it prints, or the error */
  char got[6000];
  const char *e = rpl_eval(text, got, 4096);
  ++checks;
  if (e) snprintf(got, sizeof(got), "! %s", e);
  else if (rpl_has_printed()) snprintf(got, sizeof(got), "%s", rpl_printed());
  if (*want == '!' ? !strstr(got, want + 1) || *got != '!' : strcmp(got, want) != 0) ++bad, printf("line %d: %s\n   gives %s\n   not   %s\n", line, text, got, want);
}
#define IS(text, want) is_(__LINE__, text, want)

static char last_line[400];
static int answers = 1, polls, windows_seen;
static int a_number(const char *t, float *v, int is_int) { (void)t; *v = is_int ? 7 : 2.5f; return answers; }
static int a_text(const char *t, char *s, int room) { (void)t, snprintf(s, (size_t)room, "typed"); return answers; }
static int a_question(const char *t, const char *b) { snprintf(last_line, sizeof(last_line), "%s|%s", t, b); return 1; }
static int a_command(const char *line, char *result) {
  snprintf(last_line, sizeof(last_line), "%s", line);
  strcpy(result, "answer");
  return 5;
}
static int poll_(void) { return ++polls < 3000; }
static void a_clock(int *t) { t[0] = 1, t[1] = 2, t[2] = 3, t[3] = 4, t[4] = 5, t[5] = 1994; }
static const char *a_window(int w) { /* the user does something with every gadget */
  struct UiWin *const u = &ui_wins[w];
  const char *e = 0;
  int i;
  ++windows_seen;
  for (i = 0; i < u->n && !e && u->used; ++i) {
    struct UiGad *g = &u->g[i];
    if (!g->type || g->type == UG_TEXT) continue;
    if (g->type == UG_CHECK) g->v = !g->v;
    if (g->type == UG_SLIDER) g->v = g->lo + 3;
    if (g->type == UG_STRING) strcpy(g->s, "cone");
    if (g->type == UG_MX) OKAY(ui_labels(g) == 3), g->v = 2, OKAY(!strcmp(ui_label(g, 2), "three") && !*ui_label(g, 3));
    e = rpl_call_gad(w, i);
  }
  if (!e && u->used) e = rpl_call_win(w, 10, 20, 2);
  return e;
}

static void language(void) {
  IS("1 2 3", "1 2 3"), IS("1 2 +", "3"), IS("7 3 - 2 *", "8"), IS("-7 2 /", "-3"), IS("7 0 /", "!Division by 0"), IS("1 +", "!not enough on the stack");
  IS("1.5 2 F+", "3.5"), IS("1 2 F/", "0.5"), IS("0.1 0.2 F+", "0.3"), IS("5 DUP 0 =", "5 0"), IS("1 2 SWAP", "2 1"), IS("1 2 3 ROT", "2 3 1"), IS("1 2 OVER", "1 2 1");
  IS("( a remark ) 4 ( another one\n 5", "4 5"), IS("\"a text\" LEN", "6"), IS("\"a\\\"b\" LEN", "3"), IS("0x1F", "31"), IS("1e3 .5 F*", "500"), IS("-3 ABS", "3");
  IS(": Sq DUP * ; 5 Sq", "25"), IS("7 Sq", "49"), IS("dup", "!not enough"), IS("3 dup", "3 3"), IS("nonsense", "!no word nonsense"), IS(": Half 2", "!; of the last word"), IS("Half", "!no word"), IS(";", "!without :");
  IS(": F DUP 2 < IF DROP 1 ELSE DUP 1 - RECURSE * ENDIF ; 6 F", "720"), IS(": Up 0 BEGIN 1 + DUP 5 = UNTIL ; Up", "5"), IS(": W 0 BEGIN DUP 4 < WHILE 1 + REPEAT ; W", "4");
  IS(": L 0 5 0 DO I + LOOP ; L", "10"), IS("0 3 0 DO 3 0 DO I J * + LOOP LOOP", "9"), IS("10 0 DO I 3 = IF LEAVE ENDIF I LOOP", "0 1 2"), IS("0 10 0 DO I + 3 +LOOP", "18"), IS("3 3 DO 1 LOOP 9", "9");
  IS("1 IF 5 ELSE 6 ENDIF", "5"), IS("0 IF 5 ELSE 6 ENDIF", "6"), IS("1 IF", "!ENDIF"), IS(": X IF ;", "!missing before"), IS(": X UNTIL ;", "!fit together"), IS("ENDIF", "!fit together");
  IS("VARIABLE a 5 a STORE a FETCH", "5"), IS("a @ 1 + a ! a @", "6"), IS("3 a +! a @", "9"), IS("FVARIABLE f 5 f F! f F@", "5"), IS("5.25 f STORE f FFETCH", "5.25"), IS("0 @", "!no address"), IS("12345 1 !", "!no address");
  IS("20 STRING s \"abc\" s CPY \"def\" s CAT s LEN", "6"), IS("s PUTS", "abcdef"), IS("s \"xyz\" 2 NCPY s PUTS", "xy"), IS("s \"abc\" 1 NCAT s PUTS", "xya"), IS("\"a\" \"b\" COMPARE", "-1"), IS("\"b\" \"b\" COMPARE", "0");
  IS("1 2 3 \"one %d, two %d. three %ld\" s SPRINTF", ""), IS("40 STRING t 1 2 3 \"one %d, two %d. three %ld\" t SPRINTF t PUTS", "one 1, two 2. three 3"), IS("2 3 + \"high %d\\n\" PUTS", "high 5\n"), IS("\"Hi there!\" PUTS", "Hi there!");
  IS("1.5 \"%.2f|%5d|%-4s|%05d|%c|%x|%%\" PUTS", "!fewer values"), IS("1.5 42 \"ab\" -7 65 255 \"%.2f|%5d|%-4s|%05d|%c|%x|%%\" PUTS", "1.5|   42|ab  |-0007|A|FF|%");
  IS(": P PARAM VARIABLE x VARIABLE y FVARIABLE z ENDPARAM x @ y @ - z F@ ; 9 4 2 P", "5 2"), IS(": Loc VARIABLE n n ! n @ 0 = IF 0 EXIT ENDIF n @ n @ 1 - RECURSE + ; 10 Loc", "55");
  IS(": Ls 30 STRING q \"loc\" q CPY 5 \"%d\" q DUP LEN + SPRINTF q PUTS ; Ls", "loc5"), IS(": Arr <BUILDS 4 * ALLOT DOES> SWAP 4 * + ; 10 Arr v 77 3 v ! 3 v @ 2 v @", "77 0"), IS("5 CONSTANT five five five +", "10");
  IS(": PARRAY <BUILDS 4 * ALLOT DOES> ; : PSTORE 4 * + STORE ; 5 PARRAY lab 9 lab 2 PSTORE lab 8 + @", "9");
  IS("& Sq 6 SWAP EXECUTE", "36"), IS("&Sq 6 SWAP EXECUTE", "36"), IS(": C & Sq ; 3 C EXECUTE", "9"), IS(": R R ; R", "!no word R"), IS(": R RECURSE ; R", "!too deep"), IS("BEGIN AGAIN", "!Stopped"), IS("5 EXIT 6", "5");
  polls = 0;
  IS("DATETIME", "1 2 3 4 5 1994"), IS("1 0 0 0 1 0 VCROSS", "0 0 1"), IS("3 4 0 VLEN", "5"), IS("1 2 3 VDUP V+", "2 4 6"), IS("VVARIABLE p 1 2 3 p V! p V@ 2 V*", "2 4 6"), IS("0 0 0 0 1 1 3 NOISE VLEN 0 F>", "1");
  IS("\"Sq\" PUTS 1 2 .S", "Sq1 2 "), IS("65 EMIT CR", "A\n"), IS("FORGET Sq Sq", "!no word Sq"), IS("FORGET DUP", "!built in"), IS("\"never", "!is missing"), IS("1 0 0 1 0 0 1 0 0 0 0 0 CS_DEFINE", "!flat");
  IS("FVARIABLE f VARIABLE a 40 STRING t f \"Scale\" GET_FLT f F@", "1 2.5"), IS("a \"n\" GET_INT a @", "1 7"), IS("t 20 \"s\" GET_STR t PUTS", "typed"), IS("\"OK\" \"None\" GET_KEY", "1"), OKAY(!strcmp(last_line, "None|OK"));
  IS("\"BOX 1 2 3\" NYX", "answer 5"), OKAY(!strcmp(last_line, "BOX 1 2 3")), IS("SP 3", "!no word SP"), IS("UI_WINDOW", "!not enough");
  {
    const int n = 200000;
    char *big = malloc((size_t)n + 1);
    memset(big, '1', (size_t)n), big[n] = 0;
    OKAY(rpl_run(big, n, "big") == 0);
    for (int i = 1; i < n; i += 2) big[i] = ' ';
    OKAY(rpl_run(big, n, "big") && strstr(rpl_run(big, n, "big"), "stack is full"));
    free(big);
  }
}

static const char *const look_ = " 255 128 0 0 \"thing\" 0 \"CEND\" ";
static struct Obj *make(const char *what, const char *word) {
  char t[900];
  const char *e;
  struct Obj *o;
  scene_new();
  snprintf(t, sizeof(t), "%s %s %s DROP", what, look_, word);
  e = rpl_run(t, (int)strlen(t), "make");
  if (e) printf("%s: %s\n", word, e), ++bad;
  for (o = world->sub; o && o->next; o = o->next) {}
  if (!o) return ++bad, printf("%s: nothing\n", word), world;
  OKAY(o->rgb == 0xFF8000 && !strcmp(o->name, "thing"));
  return o;
}
static void box_is(struct Obj *o, float x0, float y0, float z0, float x1, float y1, float z1) {
  struct V a = v3(0, 0, 0), b = a;
  OKAY(obj_bounds(o, &a, &b));
  NEAR(a.x, x0), NEAR(a.y, y0), NEAR(a.z, z0), NEAR(b.x, x1), NEAR(b.y, y1), NEAR(b.z, z1);
}
static void objects(void) {
  struct Obj *o;
  box_is(make("1 0 1  2 0 1  1 0 3  0 4 0", "C_CUBE"), 1, 0, 1, 2, 4, 3);
  box_is(make("0 0 0  0 0 1  1 0 0  0.5 2 0.5", "C_PYRAMID"), 0, 0, 0, 1, 2, 1);
  box_is(make("1 0 1 0.5 0 0 0 0 0.5 0 1 0  1 0 1 0 0 0.5 0.5 0 0  1 3 1 0 0 0.5 0.5 0 0", "C_CYLINDER"), 0.5f, 0, 0.5f, 1.5f, 3, 1.5f);
  o = make("0 0 0 1 0 0 0 1 0 0 0 1  0 0 0 2 0 0 0 0 2  0 3 0 1 0 0 0 0 1", "C_CYLINDER"), OKAY(o->type == T_CONE), NEAR(o->par[0], 0.5);
  box_is(make("0 0 1  0 0 2  3 0 1  0 1 0", "C_RECTANGLE"), 0, 0, 1, 3, 0, 2);
  box_is(make("0 0 0  2 0 0  2 2 0  0 1 0  0 0 1  4", "C_POLYGON"), 0, 0, 0, 2, 2, 0);
  box_is(make("0 0 0  2 0 0  2 2 0  0 1 0  0 0 0.5  4", "C_POLYHEDRON"), 0, 0, 0, 2, 2, 0.5f);
  box_is(make("1 2 3 2", "C_SPHERE"), -1, 0, 1, 3, 4, 5);
  box_is(make("0 0 0 0 2 0 1", "C_CONE"), -1, 0, -1, 1, 2, 1);
  OKAY(make("0 0 0 1 1 1 2", "C_CURVE")->type == T_CURVE), OKAY(make("0 5 0 80", "C_LIGHT")->type == T_LIGHT), OKAY(make("0 5 0 0 0 0", "C_CAMERA")->type == T_CAMERA), OKAY(make("0 0 0 1 0 0 0 2 0 0 0 3", "C_ELLIPSOID")->type == T_BALL);
  scene_new();
  IS("2 \"floor\" 0 \"CEND\" C_LEVEL O_CURRENT DROP  0 0 0 1 9 9 9 0 \"ball\" 0 \"CEND\" C_SPHERE DROP \"/floor/ball\" O_FIND O_TYPE OBJ_ELLIPSOID = \"/level\" O_FIND O_CURRENT DROP \"ball\" O_FIND", "1 0");
  IS("\"/floor/ball\" O_FIND O_PARENT \"/floor\" O_FIND =", "1"), IS("\"/floor/ball\" O_FIND \"egg\" O_MAKENAME \"/floor/egg\" O_FIND O_NAME", "egg"), IS("\"/floor\" O_FIND 1 2 3 O_SETRGB \"/floor/egg\" O_FIND O_GETRGB", "1 2 3");
  IS("0 \"/floor/egg\" O_FIND 5 0 0 CS_TRANSLATE \"/floor/egg\" O_FIND O_COG", "5 0 0"), IS("0 \"/floor/egg\" O_FIND 0 0 1 90 CS_ROTATE \"/floor/egg\" O_FIND O_COG FABS 0.001 F< ROT FABS 0.001 F< ROT", "1 1 5");
  IS("1 0 0 0 1 0 0 0 1 0 5 0 CS_DEFINE 0 \"/floor/egg\" O_FIND 2 2 2 CS_SCALE \"/floor/egg\" O_FIND O_BOUNDS", "-2 3 -2 2 7 2"), IS("1 0 0 0 1 0 0 0 1 9 0 0 CS_DEFINE 0 \"/floor/egg\" O_FIND CS_TRANSFABS \"/floor/egg\" O_FIND O_BOUNDS", "7 -2 -2 11 2 2");
  IS("0 0 \"/floor/egg\" O_FIND O_SELECT O_GETSEL", "0 <egg>"), IS("1 1 0 0 M_MOVE \"/floor/egg\" O_FIND O_COG", "10 1 0"), IS("2 2 2 0 M_SCALE \"/floor/egg\" O_FIND O_BOUNDS", "6 -3 -4 14 5 4"), OKAY(undo3(0)), IS("\"/floor/egg\" O_FIND O_BOUNDS", "8 -1 -2 12 3 2");
  IS("\"/floor/egg\" O_FIND DUP O_COPY SWAP O_DELETE O_NAME", "egg"), IS("\"/floor/egg\" O_FIND DUP O_DELETE O_NAME", "!not there any more"), IS("1342177281 O_NAME", "!"), IS("0 O_NAME", "!no such object"), IS("O_HERE O_DELETE", "!top level stays");
  IS("0 0 0 1 9 9 9 0 \"b\" 0 C_SPHERE", "!CEND"), IS("0 0 0 9 9 9 9 0 \"b\" 0 \"CEND\" C_POLYGON", "!not so many points"), IS("\"/b\" O_FIND O_CURRENT O_HERE =", "1"), OKAY(here == world);
  scene_new(), frames3 = 50;
  IS("0 0 0 1 9 9 9 0 \"b\" 0 \"CEND\" C_SPHERE DROP 0 A_SETFRAME \"/b\" O_FIND A_KEY DUP 10 A_SETFRAME 0 SWAP 4 0 0 CS_TRANSLATE A_KEY DROP 5 A_SETFRAME A_FRAME", "5");
  o = obj_find(world, T_BALL, "b");
  OKAY(o != 0);
  if (o) scene_eval(5), OKAY(o->at.a[0][3] > 0.5f && o->at.a[0][3] < 3.5f), scene_eval(10), NEAR(o->at.a[0][3], 4);
  IS("\"b\" O_FIND O_TYPE OBJ_LEVEL =", "1"), IS("O_HERE O_CHILD \"Oak\" O_MATERIAL", ""), OKAY(nmats > 0 && obj_find(world, T_MAP, "Oak"));
}

static void files_(const char *d) {
  char t[600];
#define FS(text, want) (snprintf(t, sizeof(t), text, d), is_(__LINE__, t, want))
  FS("VARIABLE h \"%s/r.txt\" \"w\" FOPEN h ! \"first\\nsecond\\n\" h @ FPUTS h @ FTELL h @ FCLOSE", "0 13 0");
  FS("100 STRING b \"%s/r.txt\" \"r\" FOPEN h ! b 90 h @ FGETS DROP b LEN b 90 h @ FGETS DROP b PUTS b 90 h @ FGETS h @ FEOF \" %%d %%d %%d\" PUTS h @ FCLOSE DROP", "second\n 6 0 1");
  FS("\"%s/r.txt\" \"a\" FOPEN h ! \"third\" h @ FPUTS DROP h @ FCLOSE DROP", ""), FS("\"%s/r.txt\" \"r+\" FOPEN h ! h @ 6 SEEK_SET FSEEK \"S\" h @ FPUTS h @ -5 SEEK_END FSEEK b 100 ERASE b 1 5 h @ FREAD h @ FCLOSE b PUTS 2DROP 2DROP DROP", "third");
  FS("\"%s/r.txt\" \"r\" FOPEN h ! b 90 h @ FGETS DROP b 90 h @ FGETS PUTS", "Second\n"), FS("\"%s/none.txt\" \"r\" FOPEN", "0"), IS("5 FCLOSE", "!no open file");
  FS("VARIABLE n : See DROP \"/r.txt\" LEN SWAP LEN < n +! 1 ; 0 n ! \"%s\" \"See\" 0 SCANDIR n @ 0 >", "1");
  FS("\"%s/w.rpl\" \"w\" FOPEN h ! \": Tripled 3 * ;\\n\" h @ FPUTS DROP h @ FCLOSE DROP", ""), FS("\"%s/w.rpl\" LOAD 5 Tripled", "15"), FS("\"%s/w.rpl\" REMOVE", "0"), FS("\"%s/w.rpl\" LOAD", "!cannot be read"), FS("\"%s/r.txt\" REMOVE", "0");
  IS("\"r3d2:rpl/ui.rpl\" LOAD 5", "5");
}

static void windows_(void) {
  const char *const script =
      "\"ui.rpl\" LOAD VARIABLE win VARIABLE txt VARIABLE got 100 STRING buf\n"
      ": cbButton 1 got +! UI_Done got UIST_String txt FETCH UI_GETATTRS got @ PUTS ;\n"
      ": cbCheck \"[check %d]\" PUTS ;\n: cbSlider \"[slider %d]\" buf SPRINTF buf PUTS UI_Done buf UITX_Text txt FETCH UI_SETATTRS ;\n: cbMx \"[mx %d]\" PUTS ;\n: cbString \"[string %s]\" PUTS ;\n"
      ": cbWindow PARAM VARIABLE iEvent VARIABLE iX VARIABLE iY ENDPARAM UIWM_LMBDown iEvent FETCH = IF iX @ iY @ \"[down %ld %ld]\" PUTS ENDIF ;\n"
      ": PARRAY <BUILDS 4 * ALLOT DOES> ; : PSTORE 4 * + STORE ;\n 4 PARRAY names \"one\" names 0 PSTORE \"two\" names 1 PSTORE \"three\" names 2 PSTORE 0 names 3 PSTORE\n"
      "UI_Done & cbWindow 400 200 \"Window\" UI_WINDOW win STORE\n"
      "UI_Done 1 UICB_Checked win @ & cbCheck 100 30 50 12 \"Check\" UI_CHECKBOX DROP\nUI_Done \"sphere\" UIST_String win @ & cbString 100 45 150 12 \"String\" UI_STRING DROP\n"
      "UI_Done 2 UISL_Min 100 UISL_Max 20 UISL_Level win @ & cbSlider 100 60 50 12 \"Slider\" UI_SLIDER DROP\nUI_Done 2 UIMX_Active names UIMX_Labels win @ & cbMx 100 75 150 12 \"Mx\" UI_MX DROP\n"
      "UI_Done \"Welcome\" UITX_Text 1 UITX_Border win @ 100 105 150 12 \"Gadget:\" UI_TEXT txt STORE\nUI_Done win @ & cbButton 100 90 150 12 \"Button\" UI_BUTTON DROP win @ UI_REALIZE\n\"[end]\" PUTS";
  const char *e, *p;
  windows_seen = 0;
  e = rpl_run(script, (int)strlen(script), "window");
  if (e) printf("%s\n", e);
  p = rpl_printed();
  OKAY(!e && windows_seen == 1);
  if (strcmp(p, "[end][check 0][string cone][slider 5][mx 2][slider 5][down 10 20]")) ++bad, printf("printed: %s\n", p);
  IS(": Mine \"menu\" PUTS ; & Mine \"My/Item\" ADDMENU", ""), OKAY(rpl_nitems == 1 && !strcmp(rpl_items[0].name, "My/Item") && !rpl_item(0) && !strcmp(rpl_printed(), "menu"));
  IS(": Hk \"%f %f %f %d\" PUTS ; & Hk PRJ_SETHOOK", ""), OKAY(rpl_mouse(v3(1, 2, 3), 2, &e) && !e && !strcmp(rpl_printed(), "1 2 3 2")), IS("0 PRJ_SETHOOK", ""), OKAY(!rpl_mouse(v3(1, 2, 3), 2, &e));
}

static void wild(const char *d, int n) { /* programs put together from words by chance: nothing may go wrong outside of the script */
  static const char *const some[] = {"DUP", "DROP", "SWAP", "OVER", "ROT", "PICK", "+", "*", "/", "MOD", "@", "!", "F@", "F!", "C!", "ALLOT", "HERE", ",", "ERASE", "CMOVE", "CPY", "CAT", "NCPY", "SPRINTF", "PUTS", "EXECUTE", "FGETS", "FPUTS",
      "FREAD", "FWRITE", "FSEEK", "FTELL", "FCLOSE", "O_GETSEL", "O_SELECT", "O_FIND", "O_CURRENT", "O_MAKENAME", "O_NAME", "O_DELETE", "O_COPY", "O_PARENT", "O_CHILD", "O_NEXT", "O_BOUNDS", "O_SETRGB", "O_GETPOINT", "O_SETPOINT", "M_MOVE", "M_SCALE", "M_ROTATE",
      "CS_DEFINE", "CS_ROTATE", "CS_SCALE", "CS_TRANSLATE", "CS_TRANSFABS", "C_LEVEL", "C_CUBE", "C_PYRAMID", "C_CYLINDER", "C_POLYGON", "C_POLYHEDRON", "C_SPHERE", "C_CONE", "C_CURVE", "C_LIGHT", "A_SETFRAME", "A_KEY", "PRJ_SETHOOK", "UI_WINDOW", "UI_BUTTON", "UI_SLIDER",
      "UI_MX", "UI_SETATTRS", "UI_GETATTRS", "UI_DELETE", "UI_REALIZE", "UI_Done", "UIST_String", "UISL_Level", "UIMX_Labels", "ADDMENU", ":", ";", "VARIABLE", "STRING", "CONSTANT", "<BUILDS", "DOES>", "PARAM", "ENDPARAM", "&", "IF", "ELSE", "ENDIF", "BEGIN", "UNTIL",
      "WHILE", "REPEAT", "DO", "LOOP", "+LOOP", "I", "J", "LEAVE", "EXIT", "RECURSE", "FORGET", "x", "y", "z", "x", "y", "0", "1", "2", "5", "-1", "100", "1000000", "0.5", "-3.5", "1e20", "\"CEND\"", "\"ball\"", "\"/level\"", "\"%s %d\"", "\"r\"", "9 9 9 0 \"b\" 0 \"CEND\"", "0 0 0", "1 2 3", "O_MATERIAL", "NOISE", "POW", "LN",
      "O_TYPE", "O_SETFLAGS", "O_POINTS", "INVERT", "LSHIFT", "ATOI", "ATOF", "COMPARE", "STORE", "FETCH", "2DUP"};
  int i, k;
  (void)d;
  for (i = 0; i < n; ++i) {
    char t[4000], *p = t;
    const int len = 5 + rand() % 120;
    const char *e;
    *p = 0;
    for (k = 0; k < len; ++k) p += sprintf(p, "%s ", some[(size_t)rand() % (sizeof(some) / sizeof(*some))]);
    if (i % 50 == 0) scene_new(), rpl_reset();
    polls = 2700;
    rpl_run(t, (int)(p - t), "wild");
    rpl_mouse(v3(0, 0, 0), 1, &e);
    for (k = 0; k < rpl_nitems; ++k) rpl_item(k);
    rpl_printed(), ++checks;
  }
}

int main(int argc, char **argv) {
  int i;
  scene_new(), mats_default();
  rpl_host.number = a_number, rpl_host.text = a_text, rpl_host.question = a_question, rpl_host.command = a_command, rpl_host.poll = poll_, rpl_host.clock = a_clock, rpl_host.window = a_window;
  if (argc > 2 && atoi(argv[2])) srand((unsigned)(argc > 3 ? atoi(argv[3]) : 1)), wild(argv[1], atoi(argv[2]));
  else {
    for (i = 2; i < argc; ++i) { /* scripts of others: what comes out */
      const char *e = rpl_file(argv[i]);
      printf("%s: %s, %d objects\n%s", argv[i], e ? e : "fine", obj_count(), rpl_printed());
    }
    if (argc == 2) language(), objects(), files_(argv[1]), windows_();
  }
  printf("%ld checks, %ld failed\n", checks, bad);
  rpl_end(), scene_new();
  return bad != 0;
}
