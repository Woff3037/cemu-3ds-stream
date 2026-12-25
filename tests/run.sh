#!/bin/bash
# Checks the parts of the app that do not need a 3DS.
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
g++ -std=gnu++17 -Wall -Wextra -Werror test_math.cpp -o "$out/test_math"
"$out/test_math"

# The hotspot script and the app have to agree on these
for value in NETWORK:ssid PC_ADDRESS:address; do
  app=$(sed -n "s/^constexpr char ${value%:*}\[\] = \"\(.*\)\";/\1/p" ../src/system/wifi_link.hpp)
  host=$(sed -n "s/^${value#*:}=//p" ../host/hotspot.sh)
  [[ -n $app && $app == "$host" ]] || { echo "FAIL  ${value%:*} differs: '$app' and '$host'"; exit 1; }
done
echo "PASS  hotspot script and app agree"
