#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# deb-names.sh <package.deb>: built on Ubuntu, the package asks for libraries by
# Ubuntu's names. Some that end in "t64" there have the old name on Debian
# (libqt6gui6t64, libqt6gui6): either will do.
set -eu
deb=$(readlink -f "$1"); dir=$(mktemp -d); trap 'rm -rf "$dir"' EXIT
dpkg-deb -R "$deb" "$dir/p"
sed -i -E '/^Depends:/ s/([a-z0-9.+-]+)t64( \([^)]*\))?/\1t64\2 | \1\2/g' "$dir/p/DEBIAN/control"
grep '^Depends:' "$dir/p/DEBIAN/control"
dpkg-deb --root-owner-group -Zxz -b "$dir/p" "$deb" > /dev/null
