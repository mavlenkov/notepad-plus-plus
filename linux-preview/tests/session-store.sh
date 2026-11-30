#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")/.." && pwd)
work="$preview/work/session-store-check"
mkdir -p "$work/tmp"
export TMPDIR="$work/tmp"
pkg-config --cflags --libs Qt6Core > "$work/qt.flags"
c++ -std=c++17 -fPIC -I"$preview" "$preview/tests/session-store.cpp" @"$work/qt.flags" -o "$work/session-store-test"
"$work/session-store-test" "$work"
