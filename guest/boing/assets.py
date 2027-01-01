#!/usr/bin/env python3
"""Make assets.bin and assets.h for the AAABoing demo.

Only needed to change the font, the sound or the tables; the results are committed.
Needs numpy, Pillow and DejaVu Sans Bold.
"""
import struct
import numpy as np
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
CHARS = " !\"'()*+,-./0123456789:&?ABCDEFGHIJKLMNOPQRSTUVWXYZ"
RATE = 22168  # half of Mary's 44336 Hz output rate

blob = bytearray()
offs = {}


def put(name, data):
    while len(blob) % 4:
        blob.append(0)
    offs[name] = len(blob)
    blob.extend(data)


def words(a):
    return np.asarray(a).astype(">i2").tobytes()


# Ball mapping: angles are 1024 steps for -90..90 degrees.
v = (np.arange(1024) - 511.5) / 512
put("ASIN", words(np.clip((np.arcsin(v) / np.pi + 0.5) * 1024, 0, 1023)))
put("RECIP", words(np.minimum(1 / np.sqrt(1 - v * v), 7.9) * 4096))
put("SQRT", words(np.sqrt(1 - (np.arange(4096) + 0.5) / 4096) * 16384))

# The bounce: a falling thud with a ringing metal door behind it.
t = np.arange(int(RATE * 0.62)) / RATE
rng = np.random.default_rng(1984)
f = 62 + 120 * np.exp(-t * 26)
ph = 2 * np.pi * np.cumsum(f) / RATE
snd = np.sin(ph) * np.exp(-t * 7) + 0.35 * np.sin(2 * ph) * np.exp(-t * 11)
for hz, amp, dec in ((233, .30, 9), (377, .24, 12), (611, .17, 15), (941, .12, 20), (1487, .07, 28)):
    snd += amp * np.sin(2 * np.pi * hz * t + hz) * np.exp(-t * dec)
noise = np.convolve(rng.standard_normal(len(t)), np.ones(5) / 5, "same")
snd += 0.9 * noise * np.exp(-t * 90)
snd *= np.minimum(1, t * 900) * np.minimum(1, (t[-1] - t) * 30)
snd = np.tanh(snd * 1.3)
put("SOUND", words(snd / np.abs(snd).max() * 17000))

# The instruments of the music, 16 bits. Every one has a tone of 64 samples a cycle, so one
# table of periods serves all of them; the two basses have 128.


def cycle(n, harmonics):  # [(harmonic, level)], without any that would fold back
    x = np.arange(n) / n
    w = sum(a * np.sin(2 * np.pi * h * x + p) for h, a, p in harmonics)
    return w / np.abs(w).max()


def pulse(width, top):
    return [(h, np.sin(np.pi * h * width) / h, np.pi / 2) for h in range(1, top)]


waves = (
    cycle(128, [(h, 1 / h * np.exp(-h / 9), 0) for h in range(1, 30)]),                    # SAWBASS
    cycle(128, [(1, 1, 0), (2, .35, .5), (3, .12, 1), (4, .05, 0)]),                       # ROUNDBASS
    cycle(64, pulse(.22, 20)),                                                             # PULSE
    cycle(64, pulse(.5, 16)),                                                              # SQUARE
    cycle(64, [(1, 1, 0), (2, .12, 1), (3, .08, 0)]),                                      # SOFT
    cycle(64, [(1, 1, 0), (2, .7, .4), (3, .35, .9), (4, .3, 2), (6, .18, 1), (8, .12, 0)]),  # ORGAN
    cycle(64, [(h, 1 / h * np.exp(-h / 14), h * .3) for h in range(1, 24)]),               # SYNTH
    cycle(64, [(1, 1, 0), (2, .28, .3), (3, .1, 1.2), (4, .03, 2)]),                       # FLUTE
    cycle(64, [(h, h ** -.85 * np.exp(-h / 11), h * h * .7) for h in range(1, 20)]),       # STRINGS
)
put("WAVES", b"".join(words(np.tile(w, 128 // len(w)) * 10000) for w in waves))

TONE = RATE / 64
t = np.arange(int(RATE * .75)) / RATE
harp, line = np.zeros(len(t)), np.convolve(rng.standard_normal(64), [.25, .5, .25], "same")  # a plucked string
line -= line.mean()
for i in range(len(t)):
    harp[i] = line[i % 64]
    line[i % 64] = .996 * (.5 * line[i % 64] + .5 * line[(i + 1) % 64])
fade = np.minimum(1, (t[-1] - t) * 12)
put("HARP", words(harp / np.abs(harp).max() * fade * 11000))
t = np.arange(int(RATE * .6)) / RATE
bell = sum(a * np.sin(2 * np.pi * TONE * h * t) * np.exp(-t * d) for h, a, d in
           ((1, 1, 4.5), (2, .15, 9), (3.98, .5, 16), (9.1, .22, 34), (6.3, .08, 20)))
put("BELL", words(bell / np.abs(bell).max() * np.minimum(1, t * 1500) * np.minimum(1, (t[-1] - t) * 12) * 11000))


def drum(name, seconds, make):
    t = np.arange(int(RATE * seconds) // 2 * 2) / RATE
    w = make(t) * np.minimum(1, (t[-1] - t) * 60)
    put(name, words(w / np.abs(w).max() * 12500))


def sweep(t, low, high, speed):
    return np.sin(2 * np.pi * np.cumsum(low + high * np.exp(-t * speed)) / RATE)


hiss = rng.standard_normal(RATE)
high = np.diff(hiss, 2, append=[0, 0])
drum("KICK", .24, lambda t: sweep(t, 46, 190, 34) * np.exp(-t * 13) + .25 * hiss[:len(t)] * np.exp(-t * 260))
drum("SNARE", .2, lambda t: .7 * sweep(t, 180, 90, 40) * np.exp(-t * 22) + .55 * hiss[:len(t)] * np.exp(-t * 19))
drum("HAT", .06, lambda t: high[:len(t)] * np.exp(-t * 75))
drum("TOM", .28, lambda t: sweep(t, 92, 90, 15) * np.exp(-t * 10) + .1 * hiss[:len(t)] * np.exp(-t * 90))
put("MUSIC_END", b"")

sizes = []
for h in (16, 32, 48, 64):
    size = h
    while ImageFont.truetype(FONT, size).getbbox("H")[3] - ImageFont.truetype(FONT, size).getbbox("H")[1] < h * 13 // 16:
        size += 1
    font = ImageFont.truetype(FONT, size)
    top = font.getbbox("H")[1] - h // 16
    table, bits = [], bytearray()
    for c in CHARS:
        w = max(2, round(font.getlength(c)))
        im = Image.new("L", (w, h))
        ImageDraw.Draw(im).text((0, -top), c, 255, font)
        table.append((w, len(bits)))
        bits += np.packbits(np.asarray(im) > 110, axis=1).tobytes()
    put(f"GLYPHS{h}", b"".join(struct.pack(">HH", w, o) for w, o in table))
    put(f"BITS{h}", bits)
    sizes.append(h)

open("assets.bin", "wb").write(blob)
with open("assets.h", "w") as out:
    out.write("/* Generated by assets.py. Do not edit. */\n")
    for k, o in offs.items():
        out.write(f"#define A_{k} {o}\n")
    out.write(f"#define SOUND_LEN {len(snd)}\n")
    out.write('#define FONT_CHARS "%s"\n' % CHARS.replace('"', '\\"'))
print(len(blob), "bytes")
