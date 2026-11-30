#!/usr/bin/env bash
set -euo pipefail
preview=$(cd -- "$(dirname -- "$0")" && pwd)
work="$preview/work"
"$preview/run.sh" --build-only
export TMPDIR="$work/tmp"
PREVIEW_BUILD_DIR="$work" rustc --edition=2024 --test "$preview/main.rs" -o "$work/core-tests"
"$work/core-tests"
python3 "$preview/tests/startup.py"
"$preview/tests/documents.sh"
"$preview/tests/documents.sh" find-in-tabs
for suite in edit-commands bookmarks toolbar test-languages view-options search-results; do
    bash "$preview/tests/$suite.sh"
done
