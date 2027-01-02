#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# run.sh <emuji> <folder of the emulators> <folder of the tiny programs> [console...]
# Each console's tiny program in its emulator, as Emuji runs a game: green on
# the screen, or what went wrong. Needs make_tiny.py's work, and Emuji's data
# folder with the emulators' own files if they have any.
set -u
emuji=$1 cores=$2 games=$3; shift 3
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
[ $# -gt 0 ] || set -- gba nes snes n64 nds psx psp gc 3ds
bad=""
for c in "$@"; do
  game=$(ls "$games/tiny-$c".* | grep -v '\.bin$' | head -1)
  # (A game that never ends its frame would wait forever.)
  QT_QPA_PLATFORM=${QT_QPA_PLATFORM-offscreen} EMUJI_CORE_DIR="$cores" EMUJI_DATA_DIR="$work/data" \
    perl -e 'alarm 300; exec @ARGV or die' "$emuji" --selftest "$game" -n 600 -o "$work/$c.ppm" > "$work/$c.log" 2>&1
  rc=$?
  grep -E "^(system=|frames=|savestate=|FAIL|WARN)|CRASH|emuji.hw: .* on " "$work/$c.log" | cut -c1-200
  ok=no
  if [ $c = 3ds ]; then [ $rc -eq 0 ] && ! grep -qiE "svcBreak|Emulated program broke" "$work/$c.log" && ok=yes
  elif [ -f "$work/$c.ppm" ] && python3 "$here/make_tiny.py" --check $c "$work/$c.ppm" && [ $rc -eq 0 ]; then ok=yes; fi
  echo "$c: $ok (exit $rc)"; echo
  if [ $ok = no ]; then bad="$bad $c"; tail -15 "$work/$c.log" | cut -c1-220; fi
done
[ -z "$bad" ] || { echo "not right:$bad"; exit 1; }
