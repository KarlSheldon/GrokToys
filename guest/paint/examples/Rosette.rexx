/* A rosette of circles and lines in NyxPaint. Start it with Macro / ARexx Script..., or from a shell: RX S:NyxPaint-Rosette.rexx */
OPTIONS RESULTS
IF ~SHOW('P', 'NYXPAINT.1') THEN DO
  SAY 'Start NyxPaint first.'
  EXIT 5
END
ADDRESS 'NYXPAINT.1'

GETPAGESIZE
PARSE VAR RESULT . width . height .
size = height / 4
around = 24
colours = 12

DO i = 1 TO colours                    /* from red to blue */
  CLOSESTCOLOR 255 - i * 18 60 + i * 8 i * 20
  pen.i = RESULT
END

c = 0.9659258                          /* cosine and sine of 360 / 24 degrees: ARexx has none of its own */
s = 0.2588190
x = 1
y = 0
DO i = 1 TO around
  n = i // colours + 1
  SETFGCOLOR pen.n
  CIRCLE TRUNC(width / 2 + x * size * width / height / 1.3) TRUNC(height / 2 + y * size) TRUNC(size * 0.9)
  LINE TRUNC(width / 2) TRUNC(height / 2) TRUNC(width / 2 + x * size * 2) TRUNC(height / 2 + y * size * 1.9)
  t = x * c - y * s
  y = x * s + y * c
  x = t
END
REQUESTOK '"That was ARexx."'
EXIT 0
