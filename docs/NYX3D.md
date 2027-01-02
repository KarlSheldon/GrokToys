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

A material has a highlight, a mirror, transparency with refraction, fog inside, patterns, bumps, a glow of its own, and pictures from IFF, PNG or JPEG files.

**Material > Library** has 282 materials and textures in 16 groups, with a preview. *Lay on* puts one on the selection, *To the scene* only adds it to the list, and *Only its texture* keeps the colour and shine of the object and takes the pattern and the bumps. All of them are worked out while rendering, so they have no seams, go through the whole object and stay sharp from near.

| Group | Materials |
| --- | --- |
| Basic | Matt, Satin, Plastic, Polished, Lacquer, Coloured Glass, Mirror, Chalk, Blackboard, Shadow |
| Metal | Chromium, Polished Gold, Old Gold, White Gold, Silver, Tarnished Silver, Platinum, Bright Copper, Verdigris, Brass, Brushed Brass, Bronze, Steel, Brushed Steel, Blued Steel, Gun Metal, Aluminium, Titanium, Cast Iron, Wrought Iron, Lead, Pewter, Hammered Copper, Hammered Silver, Rusty Iron, Rust, Galvanized, Chequer Plate, Corrugated Iron |
| Glass | Clear Glass, Window Glass, Lead Crystal, Bottle Green, Amber Glass, Cobalt Glass, Ruby Glass, Smoked Glass, Frosted Glass, Ribbed Glass, Hammered Glass, Milk Glass, Stained Glass, Soap Bubble, Perspex |
| Gems | Brilliant, Ruby, Sapphire, Emerald, Topaz, Amethyst, Aquamarine, Rose Quartz, Opal, Jade, Turquoise, Lapis Lazuli, Malachite, Tiger Eye, Agate, Onyx, Amber, Pearl, Mother of Pearl, Coral |
| Stone | White Marble, Black Marble, Green Marble, Rose Marble, Golden Marble, Blue Marble, Grey Granite, Pink Granite, Black Granite, Red Granite, Sandstone, Limestone, Travertine, Slate, Basalt, Lava Rock, Obsidian, Pumice, Mossy Rock, Cracked Rock, Pebbles, Terrazzo |
| Walls and tiles | Red Bricks, Yellow Bricks, White Bricks, Stone Blocks, Castle Wall, Cobblestones, Concrete, Plaster, Stucco, Asphalt, Terracotta, White Tiles, Blue Tiles, Chess Tiles, Terracotta Tiles, Hexagon Tiles, Roman Mosaic, Roof Tiles, Roof Slates |
| Wood | Oak, Pine, Mahogany, Walnut, Cherry, Ebony, Birch, Teak, Maple Burl, Driftwood, Bark, Oak Boards, Dark Boards, Ship's Deck, Weathered Boards, Parquet, Cork, Bamboo |
| Cloth | Linen, White Cotton, Denim, Canvas, Burlap, Red Velvet, Blue Velvet, Silk, Gold Satin, Wool, Knitting, Felt, Red Tartan, Green Tartan, Gingham, Deck Chair, Polka Dots, Camouflage, Carpet |
| Leather and skin | Brown Leather, Black Leather, Red Leather, Suede, Crocodile, Snake, Dragon, Fish, Goldfish, Elephant, Zebra, Tiger, Leopard, Giraffe, Cow, Ladybird, Ivory, Bone, Tortoiseshell |
| Liquids | Still Water, Rippled Water, Sea, Deep Ocean, Foaming Sea, Swamp, Oil, Petrol Film, Mercury, Red Wine, Beer, Milk, Honey, Blood, Slime, Wet Paint |
| Earth and plants | Grass, Meadow, Dry Grass, Moss, Leaf, Autumn Leaves, Soil, Mud, Dry Lake, Beach Sand, Dunes, Gravel, Snow, Ice, Glacier, Blue Sky, Storm Sky, Sunset Sky |
| Food | Chocolate, White Chocolate, Cheese, Blue Cheese, Bread Crust, Sponge Cake, Biscuit, Orange Peel, Lemon Peel, Apple, Water Melon, Strawberry, Jelly, Ice Cream, Candy Cane, Sugar |
| Paint and plastic | White Plastic, Black Plastic, Beige Computer, Rubber, Tyre, Racing Red, Metallic Blue, Metallic Green, Metallic Silver, Glitter, Flaking Paint, Porcelain, Crackle Glaze, Willow Pattern, Carbon Fibre, Paper, Cardboard, Parchment, Wax |
| Patterns | Boing Ball, Chess Board, Racing Flag, Warning Stripes, Barber Stripes, Target, White Dots, Blueprint, Honeycomb, Football, Retro Squares, Jigsaw, Marbled Paper, Rainbow Layers, Golf Ball Dents, Cells |
| Light and fire | Light Bulb, Red Neon, Blue Neon, Green Neon, Pink Neon, Laser, Fire, Blue Flame, Glowing Lava, Embers, Plasma, Force Field, Green Screen, Radioactive |
| Space | Starry Night, Nebula, Blue Planet, Red Planet, Moon, Gas Giant, Ice Giant, Sun, Asteroid, Space Ship, Heat Shield, Gold Foil |

Each one can be changed afterwards: select objects and press `m` for the list of the scene. **Material** also loads and saves collections of your own (`.nmat`), and writes a texture as a picture for other programs.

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

*To numbered pictures* writes each frame as a file.

## Scenes and models

**Save** writes the scene as `.n3d`, with everything in it: objects, groups, materials with their pictures, keys and methods, lights, cameras, settings and the sound.

**Open** and **Insert or import** read these, whatever the name is; **Project > Export** writes them:

| Format | In | Out |
| --- | --- | --- |
| Wavefront OBJ with MTL | yes | yes |
| 3D Studio 3DS | yes | yes |
| glTF 2.0 (GLB) | yes | yes |
| STL, PLY | yes | yes |
| AutoCAD DXF | yes | yes |
| VRML (WRL) | yes | yes |
| LightWave LWO | yes | yes |
| Imagine IOB (TDDD) | yes | yes |
| Videoscape GEO | yes | yes |
| Real 3D objects | yes | no |

Other programs know no exact balls or cut solids, so everything goes out as triangles, as it is at the current frame. Lights, motion and the patterns of materials stay behind; colours go with it.

## Sound

**Motion > Sound** puts a sound under the animation: a MIDI file (`.mid`), which a small synthesizer in the program plays, an IFF score (SMUS), or a sampled sound (IFF 8SVX and 16SV, AIFF, WAV). It starts at a frame that you choose, once or again and again, with a volume. It is heard with *Play*, and the files for NyxPlay and IFF ANIM have it in them.

## Scripts

**Project > Scripts** starts scripts in two languages:

- **ARexx** (`X`) controls Nyx3D from outside, also together with other programs. [AREXX.md](AREXX.md) has the commands.
- **RPL** (`L`), the language of Real 3D, runs inside of Nyx3D and can have windows of its own. [NYX3D-RPL.md](NYX3D-RPL.md) has the words.

Use the shared folder `PC:` to exchange files with the PC.

## Speed

On the 68060-64 four 16-bit numbers in one register find which outlines a pixel is in, and blur for the glow. The rest of the ray tracer is floating point. The demo in 320x256 takes about 20 seconds with the JIT at 110 MIPS, less at the highest speed, and two minutes at Turbo. The coarse picture comes first. For a quick look choose *solid, quick* in `F2`.

On a 68030, 68040 or plain 68060 the same program works with ordinary instructions.

## Source

`guest/nyx3d`, with the parts for the display, files and requesters from `guest/paint`. `run.sh DIRECTORY` builds and runs the tests on Linux.
