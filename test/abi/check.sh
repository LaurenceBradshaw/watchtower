#!/usr/bin/env bash
# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0
#
# ABI check (D24): each patch release keeps the ABI of its minor version's .0 release.
# ./check.sh compares the shared libraries with the baseline; ./check.sh --update writes the baseline, once,
# when a minor version's .0 is released. Writes only under a temporary directory, and the baseline with --update.

set -euo pipefail
repo="$( cd "$( dirname "$0" )/../.." && pwd )"

fail()
{
    echo "abi: $*" >&2
    exit 1
}

update=0
[ "${1:-}" = --update ] && update=1

version="$( sed -n 's/^project(watchtower VERSION \([0-9.]*\).*/\1/p' "$repo/CMakeLists.txt" )"
IFS=. read -r major minor patch <<< "$version"
[ -n "$patch" ] || fail "no version in CMakeLists.txt"
if [ "$major" -lt 1 ]; then
    echo "abi: $version is before 1.0, so there is no ABI promise to check"
    exit 0
fi

command -v abidw > /dev/null && command -v abidiff > /dev/null || fail "abidw and abidiff are needed (abigail-tools)"

baseline="$repo/test/abi/$major.$minor"
[ "$update" -eq 1 ] && [ "$patch" -ne 0 ] && fail "the baseline is taken at $major.$minor.0, not $version"
[ "$update" -eq 1 ] || [ -d "$baseline" ] || fail "no baseline for $major.$minor; run --update at the $major.$minor.0 release"

work="$( mktemp -d )"
trap 'rm -rf "$work"' EXIT
prefix="$work/prefix"

cmake -S "$repo" -B "$work/build" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-/usr/bin/clang++-18}" \
    -DCMAKE_CXX_FLAGS="-fstandalone-debug -ffile-prefix-map=$repo=. -ffile-prefix-map=$work=." \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_SHARED_LIBS=ON -DWATCHTOWER_TESTS=OFF -DWATCHTOWER_INSTALL=ON \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib > "$work/build.log" 2>&1 ||
    { cat "$work/build.log"; fail "configure failed"; }
cmake --build "$work/build" --target watchtower_core watchtower_scheduler watchtower_json >> "$work/build.log" 2>&1 ||
    { cat "$work/build.log"; fail "build failed"; }
cmake --install "$work/build" >> "$work/build.log" 2>&1 || { cat "$work/build.log"; fail "install failed"; }

# full type definitions in the debug info, and no paths from this machine in the baseline; not filtered by header,
# since the debug info names the source tree and private members are part of the layout anyway
for library in watchtower_core watchtower_scheduler watchtower_json; do
    shared="$prefix/lib/lib$library.so"
    if [ "$update" -eq 1 ]; then
        mkdir -p "$baseline"
        abidw --no-corpus-path --no-show-locs --out-file "$baseline/$library.abi" "$shared"
        echo "abi: wrote $baseline/$library.abi"
        continue
    fi

    status=0
    abidiff "$baseline/$library.abi" "$shared" > "$work/$library.diff" || status=$?
    # the exit status is a bit set: 1 error, 2 usage, 4 a change, 8 a removal; a changed layout sets only 4
    if (( status & 3 )); then
        cat "$work/$library.diff"
        fail "abidiff failed on $library"
    elif grep -Eq '[1-9][0-9]* (Removed|Changed)' "$work/$library.diff"; then
        cat "$work/$library.diff"
        fail "$library breaks the $major.$minor ABI"
    elif (( status & 4 )); then
        echo "abi: $library has compatible changes since $major.$minor.0:"
        cat "$work/$library.diff"
    fi
done
[ "$update" -eq 1 ] || echo "abi: every library keeps the $major.$minor ABI"
