# NyxPaint

NyxPaint is a paint and animation program for the emulated Amiga. It works like the classic Amiga paint programs of the early nineties, with the tools, keys and menus that people know from them, and it can use every display mode of the machine: ECS, AGA and AAA/Nyx. The code, the artwork and the texts are its own.

Start it with a double click on `NyxPaint` in the `WB31` disk window (make the window wider if the icon is out of sight), or from the Shell with `SYS:NyxPaint [picture]`. At the first start it asks for the screen format. **Prefs > Save Settings** keeps the format and the options for the next start.

## Screen formats

**Picture > Screen Format** (right Amiga-R) lists everything that the system offers. The four buttons at the top jump to the group.

| Group | Sizes | Colours |
| --- | --- | --- |
| PAL, NTSC | Low, High and Super Hi Res, each also laced | 2 to 256, EHB (64), HAM6 (4096), HAM8 (262,144) |
| Nyx | 320x256 to 1280x1024 | bitplanes with up to 256, HAM10, 8-bit chunky, 16-bit, 24-bit, PACKLUT |
| Others | every other monitor driver that is active, such as Multiscan or DblPAL | as that mode allows |

Overscan makes a PAL or NTSC screen as large as it can be. The page can be larger than the screen (**Page Size**); the cursor keys move the view.

- **24-bit page**: the page keeps full colour whatever the screen can show. It is always on for HAM, 16-bit and 24-bit screens. On a screen with a palette it shows the nearest colours with a dither. Without it the page holds colour numbers, as on a classic screen, and palette changes and colour cycling take effect at once.
- **HAM**: you paint in full colour, and the program works out the HAM picture for each line. In HAM10 that is close to 24-bit.
- **PACKLUT** stores a 4x4 cell in 6 bytes with two colours, so fine detail gets blocky. It is the smallest format, not the best-looking one.

## Tools

The toolbox is on the right, in one column. Scroll it with the mouse wheel, its arrows or its slider. **Prefs > Toolbox** chooses *Icons and Text*, *Icons Only* or *Text Only*. The wheel also scrolls the palette, file lists and a page that is larger than the screen; with Shift the page goes sideways.

The left button paints with the foreground colour, the right one with the background colour. A click with the right button on some tools opens their settings. A shape tool with the lower right half draws filled shapes.

| Key | Tool | Key | Tool |
| --- | --- | --- | --- |
| `s` | dotted freehand | `r` `R` | rectangle, filled |
| `d` `D` | freehand, filled | `c` `C` | circle, filled |
| `v` | line | `e` `E` | ellipse, filled |
| `q` | curve | `w` `W` | polygon, filled |
| `f` `F` | fill, fill settings | `t` `T` | text, font |
| `i` `I` | airbrush, settings | `b` | pick up a brush; again: polygon, freehand, magic wand |
| `g` `G` | grid on/off, grid from here | `/` | symmetry on/off |
| `m` | magnifier | `<` `>` | zoom out, in |
| `u` `U` | undo, redo | `K` | clear |
| `,` | pick a colour from the picture | `.` | smallest brush |
| `-` `=` | brush smaller, larger | `[` `]` `{` `}` | next colour: foreground, background |
| `F1`-`F8` | Matte, Colour, Replace, Smear, Shade, Blend, Cycle, Smooth | `F9` `F10` | menu line, all panels |
| `p` | colour mixer | Tab | colour cycling |
| `j` | the other page | `Help` | back to a plain small brush |

Shift keeps a line straight or a shape square. Alt with Shift and the key of a shape draws it filled with an outline. The mode **Mix**, **Half Bright** and **Rub Through** are in the Mode menu.

Also there: gradients along shapes, patterns, perspective with Return on the number pad, anti-aliasing, translucency, stencils, a fixed background, paper textures, a light table, macros that record what you do, and brush changes such as bend, shear, turn, outline and morph.

## Animation

Alt-`=` adds a frame. `1` and `2` go back and forth, `4` plays, `5` plays once, `6` plays there and back, Space stops. While it plays, the cursor keys left and right change the speed. **Anim > Move** flies a brush through the frames in three dimensions, **Camera** does the same with the picture, and **Anim Brush** is a brush with several pictures. A frame can have its own palette and duration.

The first round of playing works out the frames for the display ("Preparing" in the title line). From then on they come ready from memory and are shown with two buffers, without tearing.

**Anim > Load** and **Save** (right Amiga-a) ask for the format:

- **NyxAnim, for this screen** keeps the frames as the display needs them, so nothing has to be worked out when it plays. A file for a HAM8 screen plays in HAM8, one for a 24-bit screen in 24 bits. This is the one to choose for smooth playing.
- **NyxAnim in 24 bits** keeps the full colour of a 24-bit page, whatever the screen is.
- **IFF ANIM** is for DeluxePaint and other Amiga programs. A 24-bit page can be written as HAM8 or HAM6, which they can show.
- **One picture for each frame** writes IFF, PNG or JPEG files for programs on the PC.

*Load* recognizes both formats by what is in the file.

**Anim > Sound** puts a sound under the animation: a MIDI file (`.mid`), which a small synthesizer in the program plays, an IFF score (SMUS), or a sampled sound (IFF 8SVX and 16SV, AIFF, WAV). It can start at any frame, once or again and again, with a volume. It is heard while the animation plays. NyxAnim and IFF ANIM files have it in them, and NyxPlay plays it.

## NyxPlay, the player

`NyxPlay` next to NyxPaint on the Workbench disk shows NyxAnim and IFF ANIM files, and IFF, PNG and JPEG pictures, without the paint program. A double click opens a file requester. To play several files one after the other, click them with Shift held down and double-click NyxPlay last.

From the Shell: `SYS:NyxPlay file [options]`, for example `SYS:NyxPlay PC:ball.nyxanim PINGPONG SPEED`.

| Option | Meaning |
| --- | --- |
| `ONCE`, `PINGPONG`, `BACK` | once, there and back, backwards; otherwise round and round |
| `LOOP n`, `TIME s` | stop after n rounds or s seconds |
| `RATE n` | pictures in a second, 1 to 60, instead of what the file says |
| `SPEED` | show the speed that is reached |
| `CYCLE` | cycle the colours |
| `DISK` | read from the disk while it plays, and use little memory; files that do not fit into memory do this by themselves |

| Key | While it plays |
| --- | --- |
| Space | stop and go on |
| `1` `2` | one frame back, one forward (Shift: first, last) |
| `4` `5` `6` | round, once, there and back (Shift with `4` or `5`: backwards) |
| Left, Right | slower, faster |
| `r` `s` Tab | turn round, show the speed, cycle the colours |
| `n` `l` `o` | next file, last one, open another |
| Esc, `q` | leave |
| a mouse button, `Help` | the panel with all settings |

An animation that the display cannot show is changed to the nearest mode once, before it starts: a 24-bit one plays in HAM8 on an Amiga with AGA. That takes a while on a slow processor.

At normal speed of the emulator these play at their full 25 pictures in a second: 320x256 in up to 256 colours, HAM6, HAM8, HAM10, chunky and PACKLUT, 640x480 in 16 and 24 bits. That is for pictures in which a part moves. When every pixel changes in every frame, large formats are slower; `SPEED` shows it.

## Scripts

NyxPaint has an ARexx port, `NYXPAINT.1`, with a command for nearly everything in its menus. **Macro > ARexx Script** (Alt-`x`) starts a script. [AREXX.md](AREXX.md) has the commands, and `S:NyxPaint-Rosette.rexx` is an example.

## Files

| What | Format |
| --- | --- |
| Pictures, brushes | IFF ILBM: 1 to 8 planes, EHB, HAM6, HAM8, 24-bit, 32-bit; loads PBM and 10-plane HAM as well |
| Pictures, brushes | PNG: reads every kind, also interlaced and with transparency; writes palette pictures as such, the rest in 24 bits |
| Pictures, brushes | JPEG: reads baseline and progressive files in colour, grey and CMYK, and turns photos the right way up; writes with a quality from 1 to 100 |
| Pictures, animations | PDF: writes one picture to a page, on A4, Letter or a page as large as the picture |
| Animations | NyxAnim (`.nyxanim`): the own format, for smooth playing in every mode |
| Animations, anim brushes | IFF ANIM with delta compression, as DeluxePaint III to V use it: 2 to 256 colours, EHB, HAM6, HAM8 and 24-bit |
| Animations | one IFF, PNG or JPEG picture for each frame, with the number in the name |
| Palettes, stencils, macros | IFF, and an own format for macros |

**Picture > Save > As It Is** writes a 24-bit page as a 24-bit file. **HAM8** and **HAM6** write what other Amiga programs can show. **PNG** and **JPEG** write what PCs and the web use. *As It Is* does that too when the name ends in `.png`, `.jpg` or `.jpeg`.

**Load** looks into the file, so the name does not matter. Brushes, textures, stencils and palettes can come from PNG and JPEG as well. A brush saved with **Brush > Save > PNG** keeps its clear parts. A brush can go to the clipboard and come back from it (right Amiga-C and -V).

When a PNG or JPEG is larger than the screen, NyxPaint asks. **Fit It** makes it as large as the screen allows, in its proportions, with every new pixel the average of what it covers. **Full Size** keeps all pixels in a larger page. A photo of 3264x2448 takes about 3 seconds with the JIT, 15 at Turbo and under a minute at Normal; Esc stops it.

PNG and JPEG files have square pixels. A page from a screen with other pixels, such as 640x256, looks wide and low on a PC. Use 640x512, 1280x1024 or a 320x256 format for pictures that go there.

**Picture > Save > PDF** asks for the paper and, when there are several frames, whether all of them should be in it. Pictures in the PDF have all their pixels and lose nothing. A name that ends in `.pdf` makes *As It Is* write a PDF on A4 too. NyxPaint cannot load PDF files.

The volume `PC:` is a folder of the PC: `shared`, next to the emulator. It is there on every Amiga model of the emulator that starts from a hard disk with Workbench 2.1 or later. Put pictures there, and choose **Disks** in the file requester, then `PC:`. A full name such as `PC:sun.png` in the *File* field works too.

## Memory and processor

The page, frames and undo are kept in Fast RAM. With a 68060-64 they go above 4 GB through `AllocMem64` of `68060.library`, as far as there is any, so an animation and the undo steps can be larger than what a 32-bit program could hold. `?` shows what is free. Only the picture on the display is in Chip RAM, plus a second one during playback.

The 68060-64 also turns pixels into bitplanes and back, 32 at a time in four 64-bit registers, and copies large blocks. On any other processor from the 68020 up the program uses table-driven code that gives the same result. It does not need an FPU.

At normal speed of the emulator a full redraw takes the times below. Painting is immediate in all formats, because only what has changed is sent to the display. With **CPU > 68060 at 66 MHz (JIT)**, the standard, it is much faster; the setting works at once, without a restart.

| Screen | Full redraw |
| --- | --- |
| 640x256, 16 colours | 1.2 s |
| 320x256 HAM6 | 0.9 s |
| 640x512 HAM8 | 4.0 s |
| 640x512 HAM10 | 4.5 s |
| 640x512 16-bit | 2.4 s |
| 640x512 PACKLUT | 4.2 s |
| 1280x1024 24-bit | 2.7 s |

## Not included

Printing (save a PDF and print it on the PC), and the pressure of graphics tablets.

## For developers

The source is in `guest/paint`; the head of `paint.h` says what is in which file. The NyxAnim format is described there in `reel.h`, and `play.c` is the player. `guest/build.sh` builds both programs and their icons into `src/host/nyx_paint.inc`, and `patch_workbench_disk_for_aaa` adds them to the Workbench disk once, with `S/AAA-NyxPaint` and `S/AAA-NyxPlay` as the record. When a new version is released, add the size and FNV-1a hash of the old one to `kEarlier` in `src/host/aaa_disk_patch.cpp`, so that disks with it get the new one.

Everything except `sys_amiga.c` and `start.S` also builds on a PC. `guest/paint/run.sh DIRECTORY` runs the tests of the engine with the address sanitizer, and `uitest.c` drives the whole program with random input.
