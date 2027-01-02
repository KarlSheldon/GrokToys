/* The requester for the sound of an animation, for NyxPaint and Nyx3D. */
#include "ui.h"
#include "sound.h"

enum { G_PICK = 10, G_NONE, G_LISTEN };

static char *seconds(char *to, int n) { /* with a tenth */
  to = str_num(to, n / SOUND_RATE);
  *to++ = '.';
  return str_add(str_num(to, n % SOUND_RATE * 10 / SOUND_RATE), " sec");
}
static void listen(struct Sound *s, int n, int delay) { /* as it will be with the animation; till a key or button is pressed */
  s16 *const pcm = sound_fit(s, 0, n, delay);
  struct Ev e;
  if (!pcm) {
    ui_tell("The sound cannot be read, or there is\nnot enough memory.");
    return;
  }
  sys_pointer(PTR_ARROW);
  feed_start(pcm, n, 0, 65536, 0);
  if (feed_place() < 0) ui_tell("The sound hardware is in use\nby another program.");
  while (feed_place() >= 0 && feed_place() < n) {
    if (sys_event(&e, 0) && (e.type == EV_KEY || e.type == EV_DOWN)) break;
    sys_frame();
    feed();
  }
  feed_end();
  mem_put(pcm);
}

int req_sound(struct Sound *s, int frames_, int rate) { /* 1: there is something new */
  struct Sound t = *s;
  const int n = frame_samples(frames_, rate);
  char name[44], about[60], *p;
  int r, i, k;
  for (;;) {
    struct Gad g[] = {TEXT(2, 4, name), TEXT(2, 15, about), BUTTON(2, 28, 18, "Choose...", G_PICK), BUTTON(24, 28, 16, "None", G_NONE), BUTTON(44, 28, 16, "Listen", G_LISTEN),
                      NUMBER(36, 46, 12, "Loudness, percent", &t.volume, 0, 400), NUMBER(36, 60, 12, "Begins with frame", &t.start, 1, 99999), CHECKBOX(2, 75, "Again when it is over", &t.round), OK_CANCEL(74, 92)};
    struct Panel q = {"Sound", 74, 108, g, COUNT(g), 0, 0, 0, 0, 0, 0};
    for (i = str_len(t.file); i > 0 && t.file[i - 1] != '/' && t.file[i - 1] != ':'; --i) {}
    for (k = 0; k < 34 && t.file[i + k]; ++k) name[k] = t.file[i + k];
    name[k] = 0;
    if (!k) str_add(name, t.pcm ? "It came with the animation." : "There is no sound.");
    *about = 0, p = about;
    if (t.pcm) p = seconds(p, t.n), p = str_add(p, t.all ? "" : " and more"), p = str_add(p, "; ");
    seconds(str_add(p, "animation "), n);
    r = ui_run(&q);
    if (r == OK) {
      const int other = t.volume != s->volume || t.start != s->start || t.round != s->round || t.pcm != s->pcm || !str_same(t.file, s->file);
      if (s->pcm != t.pcm) mem_put(s->pcm);
      *s = t;
      return other;
    }
    if (r == G_PICK) {
      struct Sound u = t;
      const char *e;
      if (!ui_file("Sound: MIDI, IFF, AIFF or WAV", "Use", u.file, 1, 0)) continue;
      sys_pointer(PTR_BUSY);
      u.pcm = 0, u.n = u.all = 0;
      e = sound_read(&u, MAX(n, SOUND_RATE * 5));
      sys_pointer(PTR_ARROW);
      if (e) {
        ui_tell(e);
        continue;
      }
      if (t.pcm != s->pcm) mem_put(t.pcm);
      t = u;
    } else if (r == G_NONE) {
      if (t.pcm != s->pcm) mem_put(t.pcm);
      t.pcm = 0, t.n = t.all = 0, *t.file = 0;
    } else if (r == G_LISTEN) {
      s16 *const was = s->pcm;
      if (!HAS_SOUND(&t)) continue;
      if (t.pcm == was) s->pcm = 0; /* reading more gives the old one back */
      listen(&t, MIN(n, SOUND_RATE * 300), frame_samples(t.start - 1, rate));
      if (!s->pcm && was) s->pcm = t.pcm, s->n = t.n, s->all = t.all;
    } else {
      if (t.pcm != s->pcm) mem_put(t.pcm);
      return 0;
    }
  }
}
