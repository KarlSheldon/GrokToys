"""GCC 13 for the 68k can turn  if ((e -= a) < 0) ...  at the end of a counted loop into  dbmi / ble : the branch then
also goes for 0, and the loop runs on through memory. This looks for a dbCC with another condition behind it."""
import re
import subprocess
import sys

lines = subprocess.run(['m68k-linux-gnu-objdump', '-d', '--no-show-raw-insn', sys.argv[1]], capture_output=True, text=True, check=True).stdout.split('\n')
bad, where = 0, ''
for i, l in enumerate(lines):
    if l.endswith('>:'):
        where = l
    m = re.search(r'\tdb([a-z]+) ', l)
    if not m or m.group(1) in ('f', 'ra') or where.find('same_longs') >= 0:
        continue
    n = re.search(r'\tb([a-z]{2})[swlb]? ', lines[i + 1])
    same = {'mi': ('mi',), 'pl': ('pl',)}.get(m.group(1), (m.group(1),))
    if not n or n.group(1) not in same:
        bad = 1
        print('%s: wrong code of the compiler, write this loop in another way:\n%s\n%s\n%s' % (sys.argv[1], where, l, lines[i + 1]))
sys.exit(bad)
