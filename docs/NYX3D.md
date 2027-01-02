# Nyx3D

A 3D modeller, animator and ray tracer for the Amiga, in the style of the solid modellers of the 1990s. It needs Kickstart 3.0 and a 68020 with an FPU or better. It designs and renders in every mode of the machine.

`Nyx3D` is on the Workbench disk. `Nyx3D-Demo.n3d` next to it is an example: double-click it, then press `R` for a picture or `>` to see it move.

## Displays

There are two: the one you design in (`F8`) and the one for the finished picture (`F7`). Both can be any of these:

| Chipset | Sizes | Colours |
| --- | --- | --- |
| ECS, AGA | PAL, NTSC and the other monitors, low to super high resolution | 2 to 256, EHB, HAM6, HAM8 |
| Nyx | 320x256 to 1280x1024 | bitplanes with up to 256, HAM10, 8-bit chunky, 16-bit, 24-bit, PACKLUT |

Pictures are always worked out in full colour. The display shows them as well as it can, with its own best palette and a dither where it needs them. Files have the full colour whatever the display is.

## The screen

Four windows show the scene from above, from the front, from the right and freely. `j` makes the active one large. The tools are on the left in one column that scrolls. The objects are on the right, the time is at the bottom.

**View > Tools with** chooses *Icons and text*, *Icons only* or *Text only*. Narrow screens start with icons.

The mouse wheel scrolls the tools and the objects, goes one frame on or back over the time line, and goes nearer or farther over a window.

| Key | | Key | |
| --- | --- | --- | --- |
| `1` - `5` | top, front, right, free, camera | `b` | solid or wires |
| `+` `-` | nearer, farther | `f` `F` | show all, show the selection |
| `r` | render in the window | `R` | render the picture |
| `>` | play in the window | `A` `P` | render the animation, play it |
| `,` `.` `<` | frame back, on, first | `k` | key for this frame |
| `u` `U` | undo, redo | `c` `v` `d` Del | copy, paste, duplicate, delete |
| `g` `G` | group, ungroup | Tab, Backspace | into the group, out of it |
| `p` | points instead of objects | `x` | points stick to the grid |
| `m` `C` | materials, colour | `N` | by numbers |
| `F2` `F3` `F4` | quality and size, effects, background | Return | settings of the object; ends an outline |
| `o` `i` `s` `S` | open, insert, save, save as | Esc | leave the tool, stop rendering |

## Objects

- **Solids**: rectangle, disc, polygon, box, prism, pyramid, ball, tube, cone, hyperboloid. They are exact, not made of triangles.
- **Freeforms**: curves, meshes, torus and helix. A curve turns around an axis (*Lathe*), goes along another one (*Sweep*), gets depth (*Extrude*), or several get a skin.
- **Groups** keep parts together. *What all share* and *First minus the rest* cut solids with each other: make both, select them, choose it in **Edit > Groups and solids**.
- **Landscape** and **Tree** grow from a number: the same number gives the same one.
- **Lights** are lamps, spot lights and suns. The camera has a zoom and an aperture for depth of field.

Tools move, turn, size, stretch, skew, mirror, bend and twist. *Magnet* pulls the points near it along. *Tools change copies* (`K`) leaves the original where it is.

## Materials

A material has a highlight, a mirror, transparency with refraction, fog inside, patterns (checks, wood, marble, clouds, bricks, spots, fades, rings), bumps, and pictures from IFF, PNG or JPEG files. Nineteen come with the program, from *Gold* to *Smoke Glass*. Select objects, press `m` and choose one; **Material** has the ways to lay it on.

## Motion

**Motion > Animate the selection** puts the selection into a group with a method:

| Method | Needs |
| --- | --- |
| Keyframes | `k` at each frame that counts; *Changes make keys* does it by itself |
| Path | a curve |
| Rotation | an axis |
| Morph | other objects with the same points |
| Skeleton | a skeleton with joints; *Reach* pulls a joint to a place and the others follow |
| Shrink onto another, Stand on a surface | the other object |
| Time of its own | nothing: it makes what is inside slower, later or repeated |

Methods can be inside of each other, so a wheel turns while the car follows a path.

## Pictures

Quality goes from wires to ray tracing with shadows, mirrors and glass. The picture appears in coarse blocks and gets finer, so it can be stopped early with Esc. Edges are smoothed where they need it. Effects: fog, glow, lens flares, blur by distance, a real lens with depth of field, and two fields for interlaced displays.

**Picture > Save** writes:

| What | Formats |
| --- | --- |
| Picture | IFF (24-bit, HAM8, HAM6, palette), PNG, JPEG, PDF |
| For NyxPaint | a brush with a transparent background, as a file or in the clipboard |
| Animation | NyxAnim for NyxPaint and NyxPlay, IFF ANIM for other programs |

*To numbered pictures* writes each frame as a file. Scenes are `.n3d` files. OBJ and 3DS models can be loaded, and OBJ and DXF written.

Use the shared folder `PC:` to exchange files with the PC.

## Speed

On the 68060-64 four 16-bit numbers in one register find which outlines a pixel is in, and blur for the glow. The rest of the ray tracer is floating point. The demo in 320x256 takes about 100 seconds at Turbo speed, and the coarse picture comes after about 5. For a quick look choose *solid, quick* in `F2`.

On a 68030, 68040 or plain 68060 the same program works with ordinary instructions.

## What is not there

No scripts (RPL), no sound in animations.

## Source

`guest/nyx3d`, with the parts for the display, files and requesters from `guest/paint`. `run.sh DIRECTORY` builds and runs the tests on Linux.
