#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# package.sh <build folder> <deps prefix> <version>: Emuji.app, whole, in
# Emuji-<version>-macos-arm64.dmg. Sealed but not signed by a known developer:
# that takes a paid Apple account.
set -euo pipefail
build=$1 deps=$2 version=$3
here=$(cd "$(dirname "$0")/../.." && pwd)
stage=$(mktemp -d); trap 'rm -rf "$stage"' EXIT
app=$stage/Emuji.app
cp -R "$build/Emuji.app" "$app"
macdeployqt "$app" -qmldir="$here/qml" -verbose=1
# (The build's own places go: nothing of this computer in there.)
otool -l "$app/Contents/MacOS/Emuji" | awk '/LC_RPATH/{r=1} r&&/ path /{print $2; r=0}' | grep -v "^@" | while read -r p; do
  install_name_tool -delete_rpath "$p" "$app/Contents/MacOS/Emuji" 2>/dev/null || true
done
rm -rf "$app/Contents/PlugIns/sqldrivers" # databases: not used, and they want programs of their own
cp "$deps/lib/libMoltenVK.dylib" "$app/Contents/Frameworks/"
mkdir -p "$app/Contents/Resources/licenses"
cp "$here/COPYING" "$app/Contents/Resources/licenses/Emuji.txt" 2>/dev/null || cp "$here/LICENSE" "$app/Contents/Resources/licenses/Emuji.txt"
cp "$deps"/licenses/*.txt "$app/Contents/Resources/licenses/"
cp "$here/data/fonts/OFL.txt" "$app/Contents/Resources/licenses/OFL-Outfit.txt"
cp "$here/third_party/fidelityfx/LICENSE.txt" "$app/Contents/Resources/licenses/MIT-FidelityFX.txt"
# Only this kind of Mac: Qt's other half goes.
find "$app" -type f \( -name '*.dylib' -o -perm -100 \) | while read -r f; do
  lipo -info "$f" 2>/dev/null | grep -q "Architectures in the fat file" && lipo "$f" -thin arm64 -output "$f" || true
done
test -f "$app/Contents/PlugIns/imageformats/libqwebp.dylib" # covers that come as WebP
test -f "$app/Contents/PlugIns/imageformats/libqsvg.dylib"
# Nothing may point outside: it would work here and nowhere else.
bad=$(find "$app" -type f \( -name '*.dylib' -o -perm -100 \) -exec otool -L {} + 2>/dev/null | awk '/^\t/ {print $1}' | grep -vE '^(@|/usr/lib/|/System/)' | sort -u || true)
[ -z "$bad" ] || { echo "Emuji.app needs: $bad" >&2; exit 1; }
# From the inside out: the seal of the app covers the others.
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -volname "Emuji $version" -srcfolder "$stage" -format ULFO -ov "Emuji-$version-macos-arm64.dmg"
ls -l "Emuji-$version-macos-arm64.dmg"
