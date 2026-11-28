#!/usr/bin/env bash
# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0
#
# Packaging smoke tests (section 26.9, D23): build test/package against an installed Watchtower,
# static and shared, and through FetchContent. Writes only under a temporary directory.

set -euo pipefail
repo="$( cd "$( dirname "$0" )/../.." && pwd )"
consumer="$repo/test/package"
work="$( mktemp -d )"
trap 'rm -rf "$work"' EXIT

cxx="${CXX:-/usr/bin/clang++-18}"
soversion="$( sed -n 's/^project(watchtower VERSION \([0-9]*\.[0-9]*\)\..*/\1/p' "$repo/CMakeLists.txt" )"
common=( -G Ninja -DCMAKE_CXX_COMPILER="$cxx" -DCMAKE_BUILD_TYPE=Release )

fail()
{
    echo "smoke: $*" >&2
    exit 1
}

# $1 build dir, rest: extra configure arguments
build_and_run_consumer()
{
    local dir="$1"; shift
    cmake -S "$consumer" -B "$dir" "${common[@]}" "$@" > "$dir.log" 2>&1 || { cat "$dir.log"; fail "configure failed: $*"; }
    cmake --build "$dir" >> "$dir.log" 2>&1 || { cat "$dir.log"; fail "build failed: $*"; }
    "$dir/smoke" > "$dir.out" || { cat "$dir.out"; fail "smoke program failed: $*"; }
}

# $1 static or shared
install_route()
{
    local kind="$1" shared=OFF
    [ "$kind" = shared ] && shared=ON
    local build="$work/watchtower-$kind" prefix="$work/prefix-$kind"

    echo "install, $kind"
    cmake -S "$repo" -B "$build" "${common[@]}" -DWATCHTOWER_TESTS=OFF -DBUILD_SHARED_LIBS="$shared" \
        -DCMAKE_INSTALL_PREFIX="$prefix" > "$build.log" 2>&1 || { cat "$build.log"; fail "configure watchtower ($kind)"; }
    cmake --build "$build" --target watchtower_core watchtower_scheduler watchtower_json >> "$build.log" 2>&1 || { cat "$build.log"; fail "build watchtower ($kind)"; }
    cmake --install "$build" >> "$build.log" 2>&1 || { cat "$build.log"; fail "install watchtower ($kind)"; }

    [ -f "$prefix/include/watchtower/scheduler.h" ] || fail "scheduler headers not installed ($kind)"
    [ -f "$prefix/include/watchtower/json.h" ] || fail "json headers not installed ($kind)"
    [ -f "$prefix/share/doc/watchtower/LICENSE" ] || fail "LICENSE not installed ($kind)"
    if [ "$kind" = shared ]; then
        local soname
        soname="$( find "$prefix" -name 'libwatchtower_core.so' -exec readelf -d {} \; | sed -n 's/.*SONAME.*\[\(.*\)\]/\1/p' )"
        [ "$soname" = "libwatchtower_core.so.$soversion" ] || fail "soname is '$soname', not libwatchtower_core.so.$soversion"
    fi
    # text files only: binaries may carry source paths in debug info
    ! grep -rqIF "$repo" "$prefix" || fail "installed files refer to the source tree ($kind)"

    build_and_run_consumer "$work/consumer-$kind" -DCMAKE_PREFIX_PATH="$prefix"

    # a major version is a breaking change, and a newer minor version than installed is not there yet
    local version
    for version in 0.1 1.1 2.0; do
        if cmake -S "$consumer" -B "$work/consumer-$kind-$version" "${common[@]}" -DCMAKE_PREFIX_PATH="$prefix" \
            -DWATCHTOWER_SMOKE_VERSION="$version" > "$work/consumer-$kind-$version.log" 2>&1; then
            fail "find_package(watchtower $version) accepted version 1.0 ($kind)"
        fi
    done
}

install_route static
install_route shared

echo "FetchContent"
build_and_run_consumer "$work/consumer-fetch" -DWATCHTOWER_SMOKE_ROUTE=fetch -DWATCHTOWER_SMOKE_SOURCE="$repo"
# not the top-level project, so its tests, examples and benchmarks stay out of the build
! find "$work/consumer-fetch" -name 'warehouse' -o -name 'watchtower_core_tests' -o -name 'watchtower_core_bench' | grep -q . ||
    fail "FetchContent built Watchtower's tests, examples or benchmarks"

echo "smoke: all routes passed"
