#!/bin/sh
# Git Accounts: build the Debian package of the tree as it is, committed or
# not, and leave it in dist/. The source is a copy of the files that git has
# or would take, with build-aux/debian as its debian/, which is where Tare's
# build puts it too. The build runs the tests.
#
# Usage: build-aux/deb.sh
# Needs dpkg-buildpackage (dpkg-dev), dh (debhelper) and what
# build-aux/debian/control names under Build-Depends.
set -eu

cd -- "$(dirname -- "$0")/.."
version=$(sed -n "s/^  version : '\(.*\)',\$/\1/p" meson.build)
[ -n "$version" ] || {
	echo 'deb: meson.build names no version.' >&2
	exit 1
}

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
source=$work/tare-git-accounts-$version
mkdir -- "$source"
git ls-files -z --cached --others --exclude-standard | tar --null -T - -cf - | tar -xf - -C "$source"
mv -- "$source/build-aux/debian" "$source/debian"

echo "deb: building tare-git-accounts $version"
if ! (cd -- "$source" && DEB_BUILD_OPTIONS="noautodbgsym ${DEB_BUILD_OPTIONS:-}" dpkg-buildpackage -b -us -uc) >"$work/log" 2>&1; then
	tail -n 60 -- "$work/log" >&2
	echo 'deb: the build failed.' >&2
	exit 1
fi

mkdir -p dist
for package in "$work"/tare-git-accounts_*.deb; do
	mv -- "$package" dist/
	echo "deb: dist/$(basename -- "$package")"
done
