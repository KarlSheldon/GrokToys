/* Sound for animations. Every source becomes the same thing: 16 bits, left and right in turn, SOUND_RATE a second.
 *
 * Read are IFF 8SVX (also Fibonacci), 16SV, AIFF, SMUS scores, MIDI files of type 0 and 1, and WAV. Scores are
 * played by a synthesizer of our own (midi.c). In the program a sound is a file with a few numbers. What is heard
 * is made for the length of the animation, and goes along with it into NyxAnim and IFF ANIM files.
 */
#ifndef SOUND_H
#define SOUND_H
#include "files.h"

#define SOUND_RATE 22050
struct Sound {
  char file[PATH];         /* "" with pcm: it came with an animation */
  int volume, start, round; /* percent; the frame where it begins; begins again when it is over */
  s16 *pcm;
  int n, all;              /* pairs; all: the file has no more than this */
};
extern struct Sound SND;   /* of the animation */
#define HAS_SOUND(s) ((s)->pcm || *(s)->file)

void sound_drop(struct Sound *s);
const char *sound_read(struct Sound *s, int most); /* the file, but no more than so many pairs; 0, or what went wrong */
s16 *sound_fit(struct Sound *s, int skip, int n, int delay); /* n pairs from `skip` on, when it starts after `delay`; 0: silence, or no memory */
const char *sound_take(struct Sound *s, const u8 *d, int n, int rate); /* n pairs of 16 bits, the high byte first */
int is_sound(const u8 *d, int n);

int req_sound(struct Sound *s, int frames, int rate); /* the requester, in reqsound.c; 1: something has changed */
int frame_samples(int f, int rate); /* how long the first f frames of the program take, in samples */

/* midi.c */
const char *midi_pcm(const u8 *d, int n, int most, s16 **pcm, int *len, int *all);
const char *smus_pcm(const u8 *d, int n, const char *name, int most, s16 **pcm, int *len, int *all);

/* playing, a part at a time */
void feed_start(const s16 *pcm, int n, int at, int step, int round); /* step: 65536 is the usual speed, less than 0 backwards */
void feed(void);          /* often enough: ten times in a second */
void feed_stop(void);     /* quiet at once */
void feed_end(void);      /* gives the sound hardware back */
int feed_place(void);     /* which pair is heard now; -1: nothing is */
int feed_step(void);

/* the system: four voices of Paula, two for each side, which are together as good as 14 bits */
#define AUDIO_BLOCK 2048
#define AUDIO_BLOCKS 5
int audio_open(void);     /* 0: another program has it, or there is none */
int audio_free(void);     /* parts that are empty */
void audio_put(const s16 *pairs); /* AUDIO_BLOCK of them */
void audio_stop(void);
void audio_close(void);

#endif
