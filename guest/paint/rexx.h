/* ARexx: a port for the commands of a program, and the start of scripts. rexx.c knows no Amiga, port_... are in sys_amiga.c. */
#ifndef REXX_H
#define REXX_H
#include "paint.h"

struct Cmd { const char *name, *form; int cmd; const int *state; }; /* form: a template as for AmigaDOS: NAME/A,COUNT/N,FILE/K,ALL/S,TEXT/F. cmd, state: for the program */
struct Arg { int on, n; float f; const char *s; };
#define MAXARGS 24
#define ANSWER 4096 /* room for a result */
enum { RC_OK = 0, RC_WARN = 5, RC_ERROR = 10, RC_FATAL = 20 };

extern const struct Cmd app_cmds[]; /* ends with a name of 0 */
int app_cmd(int id, struct Arg *a, char *result); /* returns what RC becomes; the text goes to RESULT, or says what is wrong */

const char *args_read(const char *form, const char *line, char *room, struct Arg *a); /* room: PATH * 4; 0, or what is wrong */
int rexx_do(const char *line, char *result); /* one command, as from a script */
void rexx_open(const char *const *names, int n);
void rexx_close(void);
void rexx_poll(void);                        /* in the main loop: does what has come in */
const char *rexx_start(const char *script);  /* 0, or what is wrong */
void rexx_menu(char *name);                  /* asks for a script, and starts it */

/* the system */
int port_open(const char *name);             /* NAME.1, or the next number that is free; 0: no memory */
void port_close(void);
int port_get(char *line, int room);          /* a command; it waits for port_reply */
void port_reply(int rc, const char *result);
const char *port_start(const char *script);
int port_ended(int *rc, int *why);           /* a script of ours has come to its end */
const char *port_name(void);
void sys_front(int front);                   /* the screen before or behind all others */

#endif
