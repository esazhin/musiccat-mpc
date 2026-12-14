#!/bin/sh
# Hermetic tests (no network, no device, no server). Needs a C++17 compiler.
set -e
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/musiccat-mpc-tests"
c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Isrc \
  tests/test_main.cpp src/planner.cpp src/util.cpp src/syncer.cpp src/http.cpp -ldl -o "$out"
ASAN_OPTIONS="${ASAN_OPTIONS:-verify_asan_link_order=0}" "$out"
