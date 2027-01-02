/* A row of dominoes that falls over: Nyx3D does what ARexx tells it.
 * Start it with Project / Scripts / ARexx script..., or from a shell: RX S:Nyx3D-Domino.rexx */
OPTIONS RESULTS
IF ~SHOW('P', 'NYX3D.1') THEN DO
  SAY 'Start Nyx3D first.'
  EXIT 5
END
ADDRESS 'NYX3D.1'

count = 10
NEW                      /* asks if there are changes */
IF RC > 0 THEN EXIT 0
SETFRAMES count * 4 + 20 25

MATERIAL_ = '"Ivory"'
DO i = 1 TO count
  x = (i - 1) * 1.2
  COLOUR 255 - i * 15 90 i * 20 NEW
  'BOX' x 1 0 0.25 2 1 'NAME "domino' || i || '"'
  'CURSOR' x + 0.125 0 0   /* it turns about its lower edge */
  'SELECT "domino' || i || '"'
  'KEY' (i - 1) * 4
  'KEY' (i - 1) * 4 + 8
  turned = -56
  IF i = count THEN turned = -90
  'TURN' 0 0 turned 'CURSOR'
  KEY
END
GOTO 0
COLOUR 150 170 150 NEW
'DISC' (count * 0.6) 0 0 30 'NAME "floor"'
'LAMP' 2 9 8 90
'CAMERA' count * 1.2 + 3 6 10 count * 0.5 0.5 0 1.6
FIT
REQUESTOK '"The dominoes are there. Motion / Play shows them fall."'
EXIT 0
