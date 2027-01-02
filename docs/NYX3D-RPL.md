# Scripts in RPL

RPL is the script language of Real 3D, a stack language like Forth. Nyx3D has its own version of it, written from the description in the manual. It runs scripts that build objects, change what is there, make keys for animations, and open windows with buttons and sliders.

**Project > Scripts** has *RPL script* (`L`), the same again (`l`) and the *console* (`y`) for single lines. `S:Nyx3D-Stairs.rpl` on the Workbench disk is an example with a window. A file with the name `Nyx3D-startup.rpl` next to Nyx3D runs at each start; words that it defines stay there, and it can add menu items.

```forth
: Row ( how many -- )
    0 DO
        I ITOF 1.5 F*  0.5  0    0.5        ( centre and radius )
        255 I 20 * - 120 40 0               ( colour )
        "ball" 0 "CEND" C_SPHERE
    LOOP
;
8 Row
lWR_ALL
```

## The basics

- Numbers with a point are floats, others are integers. `+` works on integers and `F+` on floats. A vector is three floats.
- `(` starts a comment that ends at `)` or at the end of the line.
- `: Name ... ;` makes a word. Variables that are declared in a word belong to it.
- Object addresses, windows and the addresses of words (`& Name`) are checked, so a wrong one gives a message and not a crash. A script that hangs stops with Esc.
- Names are as they are written. The built-in words can also be in other letters.
- `"text" NYX` runs a command of [ARexx](AREXX.md), so a script has all of them, such as `"RENDER PC:one.png" NYX`.
- `"ui.rpl" LOAD` and the other files with definitions that came with Real 3D are not needed: their constants are built in, and the line does no harm.

## Objects

The creating words take their numbers, then `red green blue 0`, the name, `0`, tags and `"CEND"`. They leave the address of the object.

| Word | Before the colour |
| --- | --- |
| `C_SPHERE` | centre, radius |
| `C_ELLIPSOID` | centre, three half axes as vectors |
| `C_CUBE` | a corner, its two neighbours, the third edge as a vector |
| `C_PYRAMID` | a corner, its two neighbours, the top |
| `C_RECTANGLE` | a corner, its two neighbours, the direction that it faces |
| `C_CYLINDER` | its coordinates (origin and three axes), then for both ends the centre and two radii as vectors |
| `C_CONE` | centre of the base, top, radius |
| `C_POLYGON` | the points, the direction that it faces, how many |
| `C_POLYHEDRON` | the points, the way to the other end, how many |
| `C_CURVE` | the points, how many |
| `C_LIGHT` | place, brightness in percent |
| `C_CAMERA` | place, where it looks |
| `C_LEVEL` | no colour: kind, name, `0`, tags, `"CEND"` |

`C_LEVEL O_CURRENT` goes into the new group and leaves the level of before, so that `O_CURRENT DROP` at the end goes back.

## All words

| What | Words |
| --- | --- |
| Stack | `DUP` `DROP` `SWAP` `OVER` `ROT` `PICK` `NIP` `TUCK` `2DUP` `2DROP` `?DUP` `DEPTH` `CLEAR` |
| Integers | `+` `-` `*` `/` `MOD` `ABS` `NEG` `NEGATE` `MIN` `MAX` `AND` `OR` `XOR` `INVERT` `LSHIFT` `RSHIFT` `1+` `1-` `=` `<>` `<` `>` `<=` `>=` `0=` `0<` `0>` `NOT` |
| Floats | `F+` `F-` `F*` `F/` `FABS` `FNEG` `FNEGATE` `FMIN` `FMAX` `F=` `F<` `F>` `F<=` `F>=` `SQRT` `FSQRT` `SIN` `FSIN` `COS` `FCOS` `TAN` `ATAN2` `EXP` `LN` `POW` `ITOF` `FTOI` `RANDOM` `SEED` |
| Vectors | `V+` `V-` `V*` `VDOT` `VCROSS` `VLEN` `VUNIT` `VDUP` `VDROP` `VSWAP` `V@` `V!` `VFETCH` `VSTORE` `NOISE` |
| Memory | `@` `!` `FETCH` `STORE` `C@` `C!` `CFETCH` `CSTORE` `F@` `F!` `FFETCH` `FSTORE` `+!` `ALLOT` `HERE` `,` `ERASE` `CMOVE` |
| Texts | `COMPARE` `LEN` `CPY` `CAT` `NCPY` `NCAT` `SPRINTF` `ATOI` `ATOF` `PUTS` `EMIT` `CR` `.` `F.` `.S` |
| System | `EXECUTE` `LOAD` `ADDMENU` `DATETIME` `WORDS` |
| Files | `FOPEN` `FCLOSE` `FEOF` `FGETS` `FPUTS` `FREAD` `FWRITE` `FSEEK` `FTELL` `REMOVE` `SCANDIR` |
| Questions | `GET_FLT` `GET_INT` `GET_STR` `GET_FILE` `GET_KEY` `TELL` |
| Objects | `O_GETSEL` `O_SELECT` `O_LOCK` `O_FIND` `O_CURRENT` `O_HERE` `O_MAKENAME` `O_NAME` `O_DELETE` `O_COPY` `O_PARENT` `O_CHILD` `O_NEXT` `O_TYPE` `O_COG` `O_BOUNDS` `O_GETRGB` `O_SETRGB` `O_GETFLAGS` `O_SETFLAGS` `O_POINTS` `O_GETPOINT` `O_SETPOINT` `O_MATERIAL` |
| Moving | `M_MOVE` `M_ROTATE` `M_SCALE` `CS_DEFINE` `CS_ROTATE` `CS_SCALE` `CS_TRANSLATE` `CS_TRANSFABS` |
| Creating | `C_LEVEL` `C_CUBE` `C_PYRAMID` `C_CYLINDER` `C_RECTANGLE` `C_POLYGON` `C_POLYHEDRON` `C_SPHERE` `C_ELLIPSOID` `C_CONE` `C_CURVE` `C_LIGHT` `C_CAMERA` |
| Time, drawing, menus | `A_FRAME` `A_SETFRAME` `A_KEY` `lWR_ALL` `NYX` `PRJ_SETHOOK` |
| Windows | `UI_WINDOW` `UI_BUTTON` `UI_CHECKBOX` `UI_STRING` `UI_TEXT` `UI_SLIDER` `UI_MX` `UI_SETATTRS` `UI_GETATTRS` `UI_DELETE` `UI_REALIZE` |
| Definitions | `:` `;` `VARIABLE` `FVARIABLE` `VVARIABLE` `STRING` `CONSTANT` `FCONSTANT` `<BUILDS` `DOES>` `PARAM` `ENDPARAM` `&` |
| Flow | `IF` `ELSE` `ENDIF` `THEN` `BEGIN` `UNTIL` `WHILE` `REPEAT` `AGAIN` `DO` `LOOP` `+LOOP` `I` `J` `LEAVE` `EXIT` `RECURSE` `FORGET` |

## What is different

Not every word of Real 3D is there. Words for its own windows, its renderer settings and its particle methods are missing; use `NYX` with an ARexx command for those. A missing word stops the script with its name and line. Six scripts for charts from the time of Real 3D ran without changes in the tests.
