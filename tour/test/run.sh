#!/usr/bin/env bash
# Builds and runs the tour runner's tests (no game, no console runtime needed).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
    -I"$HERE/.." "$HERE/test_tour.cpp" "$HERE/../tour.cpp" -o "$OUT/test_tour"
cd "$OUT" && ./test_tour
