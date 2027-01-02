/* ARexx: templates, the commands that every program has, and what scripts may leave behind. */
#include "rexx.h"
#include "ui.h"

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* ---- templates ---- */

struct Field { const char *name; int len, flags; };
enum { A_MUST = 1, A_KEY = 2, A_SWITCH = 4, A_NUMBER = 8, A_REST = 16, A_TOGGLE = 32 };
static int fields(const char *s, struct Field *f) {
  int n = 0;
  while (*s && n < MAXARGS) {
    f[n].name = s, f[n].flags = 0;
    while (*s && *s != ',' && *s != '/') ++s;
    f[n].len = (int)(s - f[n].name);
    for (; *s && *s != ','; ++s) {
      if (*s != '/') continue;
      f[n].flags |= s[1] == 'A' ? A_MUST : s[1] == 'K' ? A_KEY : s[1] == 'S' ? A_SWITCH : s[1] == 'N' ? A_NUMBER : s[1] == 'F' ? A_REST : s[1] == 'T' ? A_TOGGLE : 0;
    }
    ++n;
    if (*s) ++s;
  }
  return n;
}
static int named(const struct Field *f, const char *s, int n) { /* names may be given as A=LONGNAME */
  int i = 0, k;
  for (;;) {
    for (k = 0; i < f->len && f->name[i] != '='; ++i, ++k)
      if (k >= n || up(f->name[i]) != up(s[k])) k = 1000;
    if (k == n) return 1;
    if (i++ >= f->len) return 0;
  }
}
static int a_number(const char *s) {
  int digits = 0, dots = 0;
  if (*s == '-' || *s == '+') ++s;
  for (; *s; ++s)
    if (*s >= '0' && *s <= '9') ++digits;
    else if (*s == '.' && !dots) dots = 1;
    else if ((*s == 'e' || *s == 'E') && digits) { /* as ARexx writes very large and small ones */
      ++s;
      if (*s == '-' || *s == '+') ++s;
      if (*s < '0' || *s > '9') return 0;
      while (*s >= '0' && *s <= '9') ++s;
      return !*s;
    } else return 0;
  return digits > 0;
}
static float to_float(const char *s) {
  float v = 0, part = 1;
  int minus = *s == '-', e = 0, less = 0;
  if (*s == '-' || *s == '+') ++s;
  for (; *s >= '0' && *s <= '9'; ++s) v = v * 10 + (float)(*s - '0');
  if (*s == '.')
    for (++s; *s >= '0' && *s <= '9'; ++s) v += (float)(*s - '0') * (part *= 0.1f);
  if (*s == 'e' || *s == 'E') {
    ++s;
    if (*s == '-') less = 1, ++s;
    else if (*s == '+') ++s;
    for (; *s >= '0' && *s <= '9' && e < 40; ++s) e = e * 10 + *s - '0';
    for (; e > 0; --e) v *= less ? 0.1f : 10.0f;
  }
  return minus ? -v : v;
}
static const char *fill(struct Arg *a, const struct Field *f, const char *s) {
  a->on = 1, a->s = s;
  if (f->flags & A_NUMBER) {
    if (!a_number(s)) return "A number is missing or wrong.";
    a->f = to_float(s);
    a->n = (int)CLAMP(a->f, -2e9f, 2e9f);
  }
  return 0;
}
const char *args_read(const char *form, const char *line, char *room, struct Arg *a) {
  struct Field f[MAXARGS];
  const int n = fields(form, f);
  char *const end = room + PATH * 4 - 1;
  int i, key = -1;
  const char *e;
  static const struct Arg none;
  for (i = 0; i < MAXARGS; ++i) a[i] = none, a[i].s = "";
  for (;;) {
    const char *word;
    char *const start = room;
    int quoted = 0, rest = -1;
    while (is_space(*line) || *line == ',') ++line;
    if (!*line) break;
    if (key < 0 && *line != '"' && *line != '\'') { /* a keyword? */
      int len = 0;
      while (line[len] && !is_space(line[len]) && line[len] != '=') ++len;
      for (i = 0; i < n && !named(&f[i], line, len); ++i) {}
      if (i < n && (f[i].flags & A_SWITCH || line[len])) {
        if (f[i].flags & A_SWITCH) {
          a[i].on = a[i].n = 1;
          line += len;
          continue;
        }
        key = i;
        line += len;
        while (is_space(*line)) ++line;
        if (*line == '=') ++line;
        continue;
      }
    }
    i = key;
    if (i < 0)
      for (i = 0; i < n && (a[i].on || f[i].flags & (A_KEY | A_SWITCH)); ++i) {}
    if (i >= n) return "There are too many arguments.";
    if (f[i].flags & A_REST) rest = i;
    word = line;
    if (*line == '"' || *line == '\'') {
      const char q = *line++;
      for (; *line && (*line != q || line[1] == q) && room < end; ++line) {
        if (*line == q) ++line;
        *room++ = *line;
      }
      if (*line) ++line;
      quoted = 1;
      if (rest >= 0) {
        while (is_space(*line)) ++line;
        if (*line) quoted = 0, room = start, line = word; /* the quotation marks belong to the text */
      }
    }
    if (!quoted) {
      for (; *line && (rest >= 0 || !is_space(*line)) && room < end; ++line) *room++ = *line;
      while (rest >= 0 && room > start && is_space(room[-1])) --room;
    }
    if (room >= end) return "The line is too long.";
    *room++ = 0;
    if ((e = fill(&a[i], &f[i], start)) != 0) return e;
    key = -1;
  }
  if (key >= 0) return "There is nothing after a keyword.";
  for (i = 0; i < n; ++i)
    if (f[i].flags & A_MUST && !a[i].on) return "A required argument is missing.";
  return 0;
}

/* ---- commands that every program has ---- */

static const struct Cmd common[] = {
    {"NOP", "", 0, 0}, {"HELP", "COMMAND", 0, 0}, {"VERSION", "", 0, 0}, {"LASTERROR", "", 0, 0}, {"SCREENTOFRONT", "", 0, 0}, {"SCREENTOBACK", "", 0, 0}, {"REQUESTNUMBER", "TITLE,PROMPT/K,NUMBER/N/K", 0, 0}, {"REQUESTSTRING", "TITLE,PROMPT/K,STRING/K,LEN/N/K", 0, 0},
    {"REQUESTOK", "PROMPT/A,TITLE/K,CANCEL/S", 0, 0}, {"REQUESTYESNO", "PROMPT/A,TITLE/K,CANCEL/S", 0, 0}, {"REQUESTFILE", "TITLE,FILE/K,SAVE/S", 0, 0}, {"RX", "SCRIPT/A/F", 0, 0}, {0, 0, 0, 0}};
static char last_error[200];

static int find(const struct Cmd *c, const char *name, int len) {
  int i, k;
  for (i = 0; c[i].name; ++i) {
    for (k = 0; k < len && c[i].name[k] && up(name[k]) == c[i].name[k]; ++k) {}
    if (k == len && !c[i].name[k]) return i;
  }
  return -1;
}
static char *list(const struct Cmd *c, char *to, const char *end) {
  for (; c->name && to + 40 < end; ++c) to = str_add(str_add(to, c->name), c[1].name ? " " : "");
  return to;
}
static int lines_of(const char *s) {
  int n = 1;
  for (; *s; ++s) n += *s == '\n';
  return n;
}
static int question(const char *title, const char *text_, const char *const *buttons, int n) { /* n buttons: 1, 2 or 3 */
  static char line[10][64];
  struct Gad g[13];
  struct Panel p = {title, 0, 0, g, 0, 0, 0, 0, 0, 0, 0};
  const int rows = MIN(lines_of(text_), 10);
  int i, k, wide = 24, x = 2;
  for (i = 0; i < rows; ++i) {
    for (k = 0; *text_ && *text_ != '\n' && k < 63; ++k) line[i][k] = *text_++;
    line[i][k] = 0;
    wide = MAX(wide, k);
    while (*text_ && *text_ != '\n') ++text_;
    if (*text_) ++text_;
    {
      const struct Gad t = TEXT(2, 4 + i * 10, line[i]);
      g[i] = t;
    }
  }
  wide = MIN(wide, D.w / FW - 3);
  p.w = wide * 2 + 4, p.h = 12 + rows * 10 + BTN_H;
  for (i = 0; i < n; ++i) {
    const int w = MAX(str_len(buttons[i]) * 2 + 4, 12);
    const struct Gad b = BUTTON(n == 1 ? p.w / 2 - w / 2 : i == n - 1 ? p.w - 2 - w : x, 8 + rows * 10, w, buttons[i], i == n - 1 && n > 1 ? CANCEL : i ? 20 + i : OK);
    g[rows + i] = b;
    x += w + 2;
  }
  p.n = rows + n;
  return ui_run(&p);
}
static int common_cmd(int id, struct Arg *a, char *result) {
  static const char *const ok[] = {"OK", "Cancel"}, *const yes[] = {"Yes", "No", "Cancel"};
  int i;
  switch (id) {
    case 1:
      if (!a[0].on) {
        char *p = list(common, result, result + ANSWER);
        list(app_cmds, str_add(p, " "), result + ANSWER);
        return 0;
      }
      if ((i = find(common, a[0].s, str_len(a[0].s))) >= 0) str_add(result, common[i].form);
      else if ((i = find(app_cmds, a[0].s, str_len(a[0].s))) >= 0) str_add(result, app_cmds[i].form);
      else return str_add(result, "There is no such command."), RC_WARN;
      return 0;
    case 2: str_add(result, version); return 0;
    case 3: str_add(result, last_error); return 0;
    case 4:
    case 5: sys_front(id == 4); return 0;
    case 6:
      i = a[2].n;
      if (!ui_number(a[0].on ? a[0].s : program, a[1].on ? a[1].s : "Number", &i, -99999999, 99999999)) return RC_WARN;
      str_num(result, i);
      return 0;
    case 7: {
      char t[128];
      const int room = a[3].on ? CLAMP(a[3].n + 1, 2, 120) : 120, label = a[1].on ? MIN(str_len(a[1].s) * 2, 60) : 0;
      struct Gad g[] = {STRING(4 + label, 6, MIN(room * 2 + 2, 60), a[1].on ? a[1].s : 0, t, room), OK_CANCEL(MAX(label + 8 + MIN(room * 2 + 2, 60), 40), 26)};
      struct Panel p = {a[0].on ? a[0].s : program, MAX(label + 8 + MIN(room * 2 + 2, 60), 40), 42, g, COUNT(g), 0, 0, 0, 0, 0, 0};
      for (i = 0; a[2].s[i] && i < room - 1; ++i) t[i] = a[2].s[i];
      t[i] = 0;
      if (ui_run(&p) != OK) return RC_WARN;
      str_add(result, t);
      return 0;
    }
    case 8: str_num(result, question(a[1].on ? a[1].s : program, a[0].s, ok, a[2].on ? 2 : 1) == OK ? 0 : 2); return 0;
    case 9:
      i = question(a[1].on ? a[1].s : program, a[0].s, yes, a[2].on ? 3 : 2);
      str_num(result, i == OK ? 0 : i == CANCEL && a[2].on ? 2 : 1);
      return 0;
    case 10: {
      char t[PATH] = {0};
      if (str_len(a[1].s) < PATH) str_add(t, a[1].s);
      if (!ui_file(a[0].on ? a[0].s : "Choose a File", "OK", t, !a[2].on, 0)) return RC_WARN;
      str_add(result, t);
      return 0;
    }
    case 11: {
      const char *const e = rexx_start(a[0].s);
      if (e) return str_add(result, e), RC_ERROR;
      return 0;
    }
    default: return 0;
  }
}

int rexx_do(const char *line, char *result) {
  static char room[PATH * 4];
  static struct Arg a[MAXARGS];
  int len = 0, i, rc, ours = 1;
  const char *e;
  *result = 0;
  while (is_space(*line)) ++line;
  while (line[len] && !is_space(line[len])) ++len;
  if (!len) return 0;
  i = find(app_cmds, line, len);
  if (i < 0) i = find(common, line, len), ours = 0;
  if (i < 0) e = "There is no such command.", rc = RC_ERROR;
  else if ((e = args_read(ours ? app_cmds[i].form : common[i].form, line + len, room, a)) != 0) rc = RC_ERROR;
  else {
    static const struct Answers none;
    AN = none;
    if (ours) {
      AN.on = 1;
      rc = app_cmd(i, a, result);
      AN.on = 0;
      if (!rc && AN.failed) rc = RC_ERROR, str_add(result, AN.told);
    } else rc = common_cmd(i, a, result);
    flush();
    if (rc) e = result;
  }
  if (rc) {
    for (i = 0; e[i] && i < (int)sizeof(last_error) - 1; ++i) last_error[i] = e[i] == '\n' ? ' ' : e[i];
    last_error[i] = 0;
    if (e != result) str_add(result, last_error);
  }
  return rc;
}

/* ---- the port ---- */

static int opened;
void rexx_open(const char *const *names, int n) {
  int i;
  for (i = 0; i < n; ++i) opened |= port_open(names[i]);
}
void rexx_close(void) {
  if (opened) port_close();
  opened = 0;
}
void rexx_poll(void) {
  static char line[2048], result[ANSWER + 200];
  int rc, why, n = 0;
  while (opened && n++ < 50 && port_get(line, sizeof(line))) {
    rc = rexx_do(line, result);
    port_reply(rc, result);
  }
  while (opened && port_ended(&rc, &why))
    if (rc >= RC_ERROR) {
      char t[120], *p = str_num(str_add(t, "The script has ended with error "), rc);
      if (why) p = str_num(str_add(p, ", reason "), why);
      *p++ = '.', *p = 0;
      if (*last_error) p = str_add(p, "\nThe last command that failed said:"), *p++ = '\n', *p = 0;
      if (*last_error) {
        int i;
        for (i = 0; last_error[i] && i < 40; ++i) *p++ = last_error[i];
        *p = 0;
      }
      *last_error = 0;
      ui_tell(t);
    }
}
const char *rexx_start(const char *script) {
  if (!opened) return "There is no ARexx port.";
  return port_start(script);
}
void rexx_menu(char *name) {
  const char *e;
  const int first = !*name;
  if (first) str_add(name, "S:"); /* where scripts are */
  if (!ui_file("ARexx Script", "Run", name, 1, 0)) {
    if (first) *name = 0;
    return;
  }
  *last_error = 0;
  e = rexx_start(name);
  if (e) ui_tell(e);
}
