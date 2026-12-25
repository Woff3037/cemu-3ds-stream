#!/bin/bash
# Checks the parts of the app that do not need a 3DS.
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
g++ -std=gnu++17 -Wall -Wextra -Werror test_math.cpp -o "$out/test_math"
"$out/test_math"
