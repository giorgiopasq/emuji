#!/bin/sh
# The .sbi of PlayStation discs, from a pack that is here already: one disc, a
# set in a .m3u, one of the set there already, a disc without protection.
set -e
emuji=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export XDG_DATA_HOME="$work/data" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache" QT_QPA_PLATFORM=offscreen
mkdir -p "$work/data/emuji/redump" "$work/g"
python3 - "$work" <<'P'
import sys, zipfile
w = sys.argv[1]
z = zipfile.ZipFile(w + '/data/emuji/redump/psx-sbi.zip', 'w')
for n, s in (('Saga (Italy) (Disc 1)', 1), ('Saga (Italy) (Disc 2)', 2), ('Saga (Italy) (Disc 3)', 3), ('Solo (Italy)', 9)):
    z.writestr(n + '.sbi', b'SBI\0' + bytes([3, 8, s, 1]) + bytes(10))
z.close()
for n in ('Saga (Italy) (Disc 1)', 'Saga (Italy) (Disc 2)', 'Saga (Italy) (Disc 3)', 'Solo (Italy)', 'Free (USA)'):
    open(f'{w}/g/{n}.bin', 'wb').write(bytes(2352 * 20))
    open(f'{w}/g/{n}.cue', 'w').write(f'FILE "{n}.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
open(w + '/g/Saga.m3u', 'w').write(''.join(f'Saga (Italy) (Disc {i}).cue\n' for i in (1, 2, 3)))
open(w + '/g/Saga (Italy) (Disc 2).sbi', 'wb').write(b'the user put this here')
P
"$emuji" --fetch-sbi "$work/g/Saga.m3u" >/dev/null 2>&1 || { echo "FAIL a set of discs"; exit 1; }
"$emuji" --fetch-sbi "$work/g/Solo (Italy).cue" >/dev/null 2>&1 || { echo "FAIL one disc"; exit 1; }
"$emuji" --fetch-sbi "$work/g/Free (USA).cue" >/dev/null 2>&1 && { echo "FAIL a disc without protection"; exit 1; }
python3 - "$work" <<'P'
import sys
g = sys.argv[1] + '/g/'
assert open(g + 'Saga (Italy) (Disc 1).sbi', 'rb').read()[6] == 1
assert open(g + 'Saga (Italy) (Disc 2).sbi', 'rb').read() == b'the user put this here'
assert open(g + 'Saga (Italy) (Disc 3).sbi', 'rb').read()[6] == 3
P
echo "each disc has its own, and what was there stays"
