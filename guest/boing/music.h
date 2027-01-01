/* The music of AAABoing: one original tune for each backdrop, in the mood of the game
 * that the backdrop is a tribute to. None of it comes from the games.
 *
 * Mary plays it with six of her eight 16-bit voices: bass and drums in the middle, chords on
 * the left, an echo of the melody on the right, and the melody on two slightly different
 * voices, one on each side. The other two voices play the bounce. A tune is 16 bars of 16 steps. A letter or
 * digit is a note of the scale:
 *   A-G an octave lower, 1-7, a-g an octave higher; '.' goes on, '-' stops.
 */

struct Tune {
  UBYTE speed;       /* frames for each step */
  UBYTE root;        /* lowest note, in semitones above C2 */
  BYTE scale[7];
  UBYTE bass_voice, chord_voice, lead_voice, echo_voice;
  UBYTE bass_volume, chord_volume, lead_volume, echo_volume, drum_volume;
  UBYTE bass_decay, chord_decay, lead_decay; /* loss of volume each frame, in 1/256 */
  UBYTE attack, vibrato;
  const char *harmony; /* the chord of every bar, as a note of the scale */
  const char *bass;    /* 1 root, 5 fifth, 8 octave of the chord */
  const char *chords;  /* 1 3 5 8 a: notes of the chord; x: all of them, one after another */
  const char *drums;   /* k kick, s snare, h hat, t tom */
  const char *melody;
};

enum { SAWBASS, ROUNDBASS, PULSE, SQUARE, SOFT, ORGAN, SYNTH, FLUTE, STRINGS, HARP, BELL }; /* as in assets.py */
#define AEOLIAN {0, 2, 3, 5, 7, 8, 10}
#define HARMONIC {0, 2, 3, 5, 7, 8, 11}
#define MAJOR {0, 2, 4, 5, 7, 9, 11}

static const struct Tune tunes[] = {
    /* 1 neon city: a night drive */
    {7, 9, AEOLIAN, SAWBASS, PULSE, SYNTH, SOFT, 52, 16, 34, 15, 50, 12, 14, 2, 4, 2,
     "1637163716371637", "1.1.8.1.1.1.8.15", "1.3.5.8.5.3.5.8.", "k.h.s.h.k.k.s.hh",
     "5...4.3.5......." "6...5.3.1......." "7...6.5.3...5..." "4.....3.2......."
     "5...4.3.a......." "c...b.a.6......." "7.a.b...7...5..." "7.......2.3.4..."
     "a.....a.b.c.b.a." "6.....6.7.a.7.6." "5.......7...c..." "b.......7......."
     "a.....a.b.c.e.c." "f.....e.c.....a." "g...e...c...7..." "b.......b...7..."},
    /* 2 two moons: drums and a lonely flute */
    {8, 2, AEOLIAN, ROUNDBASS, ORGAN, FLUTE, SOFT, 50, 13, 46, 22, 56, 5, 6, 1, 6, 6,
     "1177316113614371", "1.....1...5.....", "1.......5...3...", "k..k..t.k.t.k.tt",
     "5.......4.5.7..." "5............-.." "4.......3.4.5..." "2............-.."
     "5.......7.a.b..." "a.......7......." "6.....5.4.....3." "1............-.."
     "c.....b.a......." "7.....a.5......." "6.....7.a...6..." "5.............3."
     "4.....5.6.....4." "3.....4.5.....3." "2...3...4...2..." "1............-.."},
    /* 3 gem land: quick and bright */
    {5, 2, MAJOR, SAWBASS, PULSE, PULSE, SQUARE, 48, 15, 30, 11, 50, 16, 6, 5, 20, 2,
     "1144251564156425", "1.8.1.8.5.8.1.8.", "x.......x...x...", "k.h.s.hhk.k.s.h.",
     "5.3.5.a...5.3..." "5.3.5.b.a......." "6.4.6.a...6.4..." "a.6.4.6.a......."
     "b.a.6.4.2...4..." "5.7.b.d.b.7.5..." "c...b...a...5..." "7.......5.6.7..."
     "a.a...6.a.c...a." "6.6...4.6.a...6." "5.5...3.5.a...5." "7.7...5.7.b...7."
     "c...b.a.c...e..." "d...c.b.a...6..." "4...6...b...a..." "7...5...7...b..."},
    /* 4 ancient swamp: strings for a hero */
    {8, 4, HARMONIC, ROUNDBASS, HARP, STRINGS, ORGAN, 54, 24, 42, 12, 46, 5, 12, 1, 4, 3,
     "1415165115414151", "1.......5...1...", "1.3.5.8.a.8.5.3.", "k.....t.s...k.t.",
     "1.....2.3...5..." "6.......5.4....." "3.....4.5...3..." "2.......G......."
     "1.....2.3...5..." "a.......7.6....." "5...4...3...2..." "1............-.."
     "a.....b.c......." "b.....a.7......." "a.....7.6......." "5............-.."
     "6.....7.a...6..." "5.....6.5...3..." "4...3...2...G..." "1............-.."},
    /* 5 coral reef: an easy stroll under water */
    {7, 5, MAJOR, ROUNDBASS, ORGAN, BELL, SOFT, 56, 14, 44, 20, 42, 12, 14, 6, 30, 2,
     "1415145144115511", "1..1..5.1..1..5.", "..x...x...x...x.", "k..h..k.s..h..h.",
     "3.5.a..5..3.5..." "4.6.a..6..4.6..." "3.5.c..a..5.3..." "2.5.7..5..2....."
     "3.5.a..5..3.5..." "6.a.d..a..6.4..." "5.7.b..7..5.2..." "1..1....1......."
     "d..c..a.6......." "d..c..a.6...a..." "c..b..a.5......." "c..b..a.5...3..."
     "b..a..7.5......." "7.b.d..b..7.5..." "a..5..3.5..a...." "1..............."},
    /* 6 sunny wood: a hop and a skip */
    {6, 0, MAJOR, ROUNDBASS, SQUARE, BELL, PULSE, 56, 13, 46, 9, 46, 18, 26, 9, 40, 0,
     "1155145164256451", "1...5...1...5...", "..x...x...x...x.", "k.h.s.h.k.h.s.hh",
     "1.3.5...6.5.3..." "5.a...5.3......." "2.4.5...7.5.4..." "2.7...5.2......."
     "1.3.5...a.5.3..." "6.a.d...c.a.6..." "5.7.b...a.7.5..." "a...5...a......."
     "c.c.b.a.6...a..." "a.a.6.4.6......." "b.b.a.6.4...6..." "7.5.7.b.d......."
     "c.c.b.a.6...c..." "d.c.a.6.a......." "b.a.7.5.7.b.5..." "a...a...a......."},
    /* 7 lost jungle: something is watching */
    {9, 1, AEOLIAN, SAWBASS, ORGAN, BELL, SOFT, 44, 11, 42, 24, 44, 14, 3, 3, 30, 3,
     "1166117766334411", "1.1.1.1.1.1.1.1.", "1.......3.......", "k.....k...h...t.",
     "1.......5......." "4.......3......." "3.......a......." "7.......6......."
     "1.......5......." "7.......5......." "b.......7......." "4.......2......."
     "c.......a......." "6.......3......." "5.......7......." "c.......b......."
     "a.......6......." "4.......6......." "5.......4.3....." "1..............."},
    /* 8 deep space: all engines on */
    {6, 4, AEOLIAN, SAWBASS, SQUARE, SYNTH, PULSE, 56, 15, 32, 12, 62, 20, 12, 7, 20, 2,
     "1166771111337766", "1.811.811.811.85", "x..x..x...x.x...", "k.h.s.h.k.hks.hh",
     "1.1.a.1.7.1.5.7." "1.1.a.1.7.5.3.5." "1.1.a.1.6.1.3.6." "1.1.a.1.6.3.1.3."
     "2.2.b.2.7.2.4.7." "2.2.b.2.7.4.2.4." "1.1.a.1.7.1.5.7." "a.7.5.4.3.4.5.7."
     "a.......c......." "b...a...7......." "c.......e......." "d...c...b...7..."
     "b.......d......." "b...7...4......." "a.......c......." "6...7...a...b..."},
    /* 9 moonlit sea: for harp, slowly */
    {9, 11, HARMONIC, ROUNDBASS, HARP, BELL, SOFT, 44, 28, 46, 20, 0, 5, 9, 3, 40, 2,
     "1641564514516451", "1.......1.......", "1.5.8.a.8.5.8.5.", "................",
     "5.....3.5.....6." "a.....6.3......." "4.....6.a.....7." "5..............."
     "7.....5.2.....4." "3.....6.a......." "6...5...4...3..." "2.......G......."
     "c.....b.a.....5." "6.....a.d.....c." "b.....7.5.....7." "a..............."
     "c.....a.6.....3." "4.....6.a.....6." "5...4...2...G..." "1..............."},
};

/* ---- the player, called in every vertical blank ---- */

enum { BASS, CHORD, DRUM, ECHO, LEAD_L = 6, LEAD_R }; /* Mary's voices; 4 and 5 are for the bounce */
#define LEFT 4
#define RIGHT 8

static UBYTE *instruments, *silence; /* in Chip RAM */
static const struct Tune *tune;      /* playing, 0 for none */
static ULONG step, tick;
static LONG volume[4], lead_level, lead_rises, lead_note, lead_age, chord_root, arpeggio;

static ULONG period(LONG note, ULONG cycle) { /* colour clocks for one sample; note 0 is C2 */
  static const UWORD octave[12] = {54229, 51185, 48312, 45601, 43042, 40626, 38346, 36193, 34162, 32245, 30435, 28727};
  while (note < 0) note += 12;
  return (octave[note % 12] / cycle + (1UL << (note / 12) >> 1)) >> (note / 12);
}

static LONG pitch(LONG degree) { /* of the scale, 0 is the root */
  LONG o = 0;
  while (degree >= 7) {
    degree -= 7;
    o += 12;
  }
  while (degree < 0) {
    degree += 7;
    o -= 12;
  }
  return tune->root + tune->scale[degree] + o;
}

static LONG melody_note(char c) { /* -1 for none, -2 to stop */
  if (c == '-') return -2;
  if (c >= '1' && c <= '7') return pitch(c - '1') + 24;
  if (c >= 'a' && c <= 'g') return pitch(c - 'a') + 36;
  if (c >= 'A' && c <= 'G') return pitch(c - 'A') + 12;
  return -1;
}

static void start_voice(ULONG ch, const UBYTE *at, ULONG length, ULONG loop, ULONG clocks, ULONG level, ULONG sides) {
  AUD(ch, 0x14) = 0;
  AUD(ch, 0) = DMA(at);
  AUD(ch, 4) = length;
  AUD(ch, 8) = clocks;
  AUD(ch, 0xC) = level ? level : 1;
  AUD(ch, 0x14) = sides | 3; /* 16-bit, on */
  if (loop) return;
  AUD(ch, 0) = DMA(silence); /* Mary has taken the sample; this follows it */
  AUD(ch, 4) = 64;
}

static ULONG voice_period(ULONG voice, LONG note) { return period(note, voice <= ROUNDBASS ? 128 : 64); }

static void sound(ULONG ch, ULONG voice, LONG note, ULONG level, ULONG sides, LONG detune) {
  ULONG clocks = voice_period(voice, note) + detune;
  if (voice == HARP) start_voice(ch, instruments + A_HARP - A_WAVES, (A_BELL - A_HARP) / 2, 0, clocks, level, sides);
  else if (voice == BELL) start_voice(ch, instruments + A_BELL - A_WAVES, (A_KICK - A_BELL) / 2, 0, clocks, level, sides);
  else start_voice(ch, instruments + voice * 256, 128, 1, clocks, level, sides);
}

static void play_part(ULONG ch, ULONG voice, LONG note, LONG level, ULONG sides) {
  sound(ch, voice, note, level, sides, 0);
  volume[ch] = level << 8;
}

static void play_drum(char c) {
  static const ULONG at[5] = {A_KICK, A_SNARE, A_HAT, A_TOM, A_MUSIC_END};
  ULONG n = c == 'k' ? 0 : c == 's' ? 1 : c == 'h' ? 2 : 3;
  start_voice(DRUM, instruments + at[n] - A_WAVES, (at[n + 1] - at[n]) / 2, 0, 160, tune->drum_volume >> (n == 2), LEFT | RIGHT);
}

static void music_stop(void) {
  ULONG i;
  for (i = 0; i < 8; ++i) {
    if (i != 4 && i != 5) AUD(i, 0x14) = 0;
  }
  for (i = 0; i < 4; ++i) volume[i] = 0;
  tune = 0;
  lead_level = 0;
}

static void music_start(const struct Tune *t) {
  music_stop();
  tune = t;
  step = tick = 0;
  lead_note = -1;
  arpeggio = 0;
}

static void music_tick(void) {
  LONG n;
  if (!tune) return;
  if (tick == 0) {
    ULONG s = step & 15;
    char c = tune->bass[s];
    chord_root = tune->harmony[step >> 4] - '1';
    if (c != '.') {
      n = chord_root + (c == '5' ? 4 : c == '8' ? 7 : 0);
      play_part(BASS, tune->bass_voice, pitch(n) - (chord_root > 3 ? 12 : 0), tune->bass_volume, LEFT | RIGHT);
    }
    c = tune->chords[s];
    if (c != '.') {
      arpeggio = c == 'x';
      n = chord_root + (c == '3' ? 2 : c == '5' ? 4 : c == '8' ? 7 : c == 'a' ? 9 : 0);
      play_part(CHORD, tune->chord_voice, pitch(n) + (chord_root > 3 ? 12 : 24), tune->chord_volume, LEFT);
    }
    c = tune->drums[s];
    if (c != '.' && tune->drum_volume) play_drum(c);
    n = melody_note(tune->melody[step]);
    if (n >= 0) {
      lead_note = n;
      lead_age = 0;
      lead_level = tune->lead_voice >= HARP ? (LONG)tune->lead_volume << 8 : 0; /* these have their own attack */
      lead_rises = tune->lead_voice < HARP;
      sound(LEAD_L, tune->lead_voice, n, lead_level >> 8, LEFT, 0);
      sound(LEAD_R, tune->lead_voice, n, lead_level >> 8, RIGHT, tune->lead_voice < HARP);
    } else if (n == -2) {
      lead_rises = 0;
      lead_level /= 3;
    }
    n = melody_note(tune->melody[(step - 3) & 255]); /* the echo comes three steps later */
    if (n >= 0) play_part(ECHO, tune->echo_voice, n, tune->echo_volume, RIGHT);
  } else if (arpeggio) { /* the chord as the Amiga always played it: a note for each frame */
    static const UBYTE chord[3] = {0, 2, 4};
    n = pitch(chord_root + chord[tick % 3]) + (chord_root > 3 ? 12 : 24);
    AUD(CHORD, 8) = voice_period(tune->chord_voice, n);
  }

  /* Volumes, and the vibrato of a note that is held */
  if (volume[BASS] >= 256) AUD(BASS, 0xC) = volume[BASS] >> 8;
  if (volume[CHORD] >= 256) AUD(CHORD, 0xC) = volume[CHORD] >> 8;
  if (volume[ECHO] >= 256) AUD(ECHO, 0xC) = volume[ECHO] >> 8;
  volume[BASS] -= volume[BASS] * tune->bass_decay >> 8;
  volume[CHORD] -= volume[CHORD] * tune->chord_decay >> 8;
  volume[ECHO] -= volume[ECHO] * (tune->lead_decay + 4) >> 8;
  if (lead_note >= 0) {
    LONG full = (LONG)tune->lead_volume << 8, p = voice_period(tune->lead_voice, lead_note);
    if (lead_rises) {
      lead_level += (LONG)tune->attack << 8;
      if (lead_level >= full) {
        lead_level = full;
        lead_rises = 0;
      }
    } else {
      lead_level -= lead_level * tune->lead_decay >> 8;
    }
    if (++lead_age > 14) p += isin(lead_age * 80) * tune->vibrato * p >> 17;
    AUD(LEAD_L, 8) = p;
    AUD(LEAD_R, 8) = p + (tune->lead_voice < HARP);
    AUD(LEAD_L, 0xC) = (lead_level >> 8) + 1;
    AUD(LEAD_R, 0xC) = (lead_level >> 8) + 1;
  }
  if (++tick >= tune->speed) {
    tick = 0;
    step = (step + 1) & 255;
  }
}
