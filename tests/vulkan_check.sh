#!/bin/sh
# vulkan_check: runs the fakevk core through Emuji's Vulkan frontend (ctest, CI).
# Needs a Vulkan driver; Mesa's lavapipe is enough. Usage: vulkan_check.sh <emuji> <fakevk core>
set -eu
emuji=$1; core=$2
dir=$(mktemp -d); trap 'rm -rf "$dir"' EXIT
mkdir -p "$dir/cores" "$dir/home"
case $(uname) in Darwin) ext=dylib ;; *) ext=so ;; esac
cp "$core" "$dir/cores/mgba_libretro.$ext"
head -c 1024 /dev/zero > "$dir/game.gba"
for mode in negotiation frontend; do
    [ $mode = frontend ] && export FAKEVK_NO_NEGOTIATION=1
    HOME="$dir/home" XDG_CONFIG_HOME="$dir/home/.config" XDG_DATA_HOME="$dir/home/.local/share" \
    XDG_CACHE_HOME="$dir/home/.cache" QT_QPA_PLATFORM=offscreen EMUJI_CORE_DIR="$dir/cores" \
        "$emuji" --selftest "$dir/game.gba" -n 7 -o "$dir/$mode.ppm" > "$dir/$mode.log" 2>&1 || { cat "$dir/$mode.log"; exit 1; }
    # Frame 6: red follows x, blue follows y, green = 6.
    python3 - "$dir/$mode.ppm" "$mode" <<'PY'
import sys
data = open(sys.argv[1], 'rb').read()
parts = data.split(maxsplit=4)
assert parts[0] == b'P6', 'not a PPM'
w, h, pixels = int(parts[1]), int(parts[2]), parts[4]
def px(x, y):
    i = (y * w + x) * 3
    return tuple(pixels[i:i + 3])
want = {(0, 0): (0, 6, 0), (w - 1, 0): (255, 6, 0), (0, h - 1): (0, 6, 255), (w - 1, h - 1): (255, 6, 255)}
bad = {p: px(*p) for p, c in want.items() if px(*p) != c}
if (w, h) != (320, 240) or bad:
    sys.exit(f'{sys.argv[2]}: wrong frame {w}x{h} {bad}')
print(f'ok   {sys.argv[2]}: device, image hand-over and readback')
PY
done
