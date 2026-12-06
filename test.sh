#!/bin/bash
# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
# test.sh — build the unit-test runner, then run it; prints when it was built,
# so a green claim can be checked (ctest runs, it does not build). Then the
# spatial runner (reader, scan and player tests; it needs an X server, so it
# runs under xvfb-run, never on the rig's screen). Then the whole GUI runner,
# also under xvfb-run; GUI_FILTER narrows it. The deck engine's own runner
# (a3-deck-tests, third_party/a3-deck/tests) runs whole, before the GUI runner.
#   ./test.sh [gtest args]   (the args go to the first runner only)
# JUCE is found via CMAKE_PREFIX_PATH (default ~/local/juce); JOBS sets build parallelism.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="${STEMDECK_BUILD:-$HERE/build}"
RUNNER="$BUILD/tests/stemdeck-tests"
SPATIAL_RUNNER="$BUILD/tests/stemdeck-spatial-tests"
GUI_RUNNER="$BUILD/tests/stemdeck-gui-tests"
DECK_RUNNER="$BUILD/tests/a3-deck-tests/a3-deck-tests"

cmake -S "$HERE" -B "$BUILD" -DSTEMDECK_TESTS=ON \
    -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/local/juce}"
cmake --build "$BUILD" --target stemdeck-tests -j"${JOBS:-4}"
echo "=== stemdeck-tests built $(date -r "$RUNNER" '+%F %T') ==="
status=0
"$RUNNER" "$@" || status=$?

cmake --build "$BUILD" --target stemdeck-spatial-tests -j"${JOBS:-4}"
echo "=== stemdeck-spatial-tests built $(date -r "$SPATIAL_RUNNER" '+%F %T') ==="
# The whole spatial binary takes about 4 minutes (measured 2026-11-26, JOBS=2 under nice), so only
# the groups that decide whether .a3mkv tracks are listed and read run here; the rest
# runs through ctest. SPATIAL_FILTER='*' runs it all.
SPATIAL_FILTER="${SPATIAL_FILTER:-ScanA3mkv*:A3mkv*}"
if command -v xvfb-run >/dev/null; then
    xvfb-run -a "$SPATIAL_RUNNER" --gtest_filter="$SPATIAL_FILTER" || status=$?
else
    echo "WARNING: xvfb-run not found, stemdeck-spatial-tests NOT RUN" >&2
fi

# The deck engine's own runner (third_party/a3-deck/tests): a3-deck without the app.
cmake --build "$BUILD" --target a3-deck-tests -j"${JOBS:-4}"
echo "=== a3-deck-tests built $(date -r "$DECK_RUNNER" '+%F %T') ==="
if command -v xvfb-run >/dev/null; then
    xvfb-run -a "$DECK_RUNNER" || status=$?
else
    echo "WARNING: xvfb-run not found, a3-deck-tests NOT RUN" >&2
fi

cmake --build "$BUILD" --target stemdeck-gui-tests -j"${JOBS:-4}"
echo "=== stemdeck-gui-tests built $(date -r "$GUI_RUNNER" '+%F %T') ==="
GUI_FILTER="${GUI_FILTER:-*}"
if command -v xvfb-run >/dev/null; then
    xvfb-run -a "$GUI_RUNNER" --gtest_filter="$GUI_FILTER" || status=$?
else
    echo "WARNING: xvfb-run not found, stemdeck-gui-tests NOT RUN" >&2
fi
exit "$status"
