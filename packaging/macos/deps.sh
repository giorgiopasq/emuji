#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# deps.sh <prefix>: the libraries Emuji.app carries besides Qt, built here for
# the oldest macOS it runs on (Homebrew's are for the newest). Each from one
# exact commit, or a file checked by its SHA-256.
set -euo pipefail
mkdir -p "$1"; prefix=$(cd "$1" && pwd)
here=$(cd "$(dirname "$0")/../.." && pwd)
export MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-14.0}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"

source_of() { # <name> <url> <commit>
  git init -q "$1"; git -C "$1" fetch -q --depth 1 "$2" "$3"; git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
build() { # <source> <options...>
  local src=$1; shift
  cmake -S "$src" -B "$src-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_NAME_DIR="$prefix/lib" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@" > "$src.log" || { cat "$src.log"; exit 1; }
  cmake --build "$src-build" --target install > "$src.log" || { tail -50 "$src.log"; exit 1; }
}

source_of xz https://github.com/tukaani-project/xz 4ff438ec456af147cd881dc2e168c7d555ef5b51 # 5.8.5
build xz -DBUILD_SHARED_LIBS=OFF -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF -DXZ_DOC=OFF -DXZ_NLS=OFF
source_of zstd https://github.com/facebook/zstd f8745da6ff1ad1e7bab384bd1f9d742439278e99 # 1.5.7
build zstd/build/cmake -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF
source_of libarchive https://github.com/libarchive/libarchive 27cbc7827172698143e440801fc0ba39ccb4f1f5 # 3.8.9
build libarchive -DBUILD_SHARED_LIBS=ON -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF \
  -DENABLE_OPENSSL=OFF -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF \
  -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_WERROR=OFF
echo "9f07b1583d798c3b1caa4a45941468992441688ce5c9164bed7121f12d3032a5  $here/packaging/flatpak/sources/soundtouch-2.3.2.tar.xz" | shasum -a 256 -c - >/dev/null
mkdir soundtouch && tar -xf "$here/packaging/flatpak/sources/soundtouch-2.3.2.tar.xz" -C soundtouch --strip-components 1
build soundtouch -DBUILD_SHARED_LIBS=ON -DSOUNDSTRETCH=OFF -DSOUNDTOUCH_DLL=OFF -DNEON=OFF
# Vulkan on Metal, for the PlayStation 3 and the PS Vita.
curl -fsSLo mvk.tar https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar
echo "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e  mvk.tar" | shasum -a 256 -c - >/dev/null
tar -xf mvk.tar
lipo MoltenVK/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib -thin arm64 -output "$prefix/lib/libMoltenVK.dylib"
cp -R MoltenVK/MoltenVK/include/. "$prefix/include/"
mkdir -p "$prefix/licenses" && cp MoltenVK/LICENSE "$prefix/licenses/MoltenVK.txt" && cp libarchive/COPYING "$prefix/licenses/libarchive.txt"
ls -l "$prefix/lib"
