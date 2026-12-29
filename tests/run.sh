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
mic=$(sed -n 's/^constexpr int PORT = \([0-9]*\);/\1/p' ../src/audio/microphone.hpp)
[[ $mic == $(( 47989 + 13 )) ]] && grep -qF '+ 13 )) "$mic"' ../host/cemu3ds.sh && grep -q "^ports=.* $mic/udp" ../host/hotspot.sh || { echo "FAIL  microphone port differs"; exit 1; }
grep -q "^HOTSPOT = \"$(sed -n 's/^ap=//p' ../host/hotspot.sh)\"" ../host/mic_bridge.py || { echo "FAIL  hotspot interface differs"; exit 1; }
grep -qF "(game open)" ../host/run_sunshine.sh && grep -qF "(game open)" ../libgamestream/client.c || { echo "FAIL  sign for an open game differs"; exit 1; }
question=$(sed -n 's/^constexpr char RELAY_QUESTION\[\] = "\(.*\)";/\1/p' ../src/system/stream_profile.hpp)
answer=$(sed -n 's/^constexpr char RELAY_ANSWER\[\] = "\(.*\)";/\1/p' ../src/system/stream_profile.hpp)
[[ -n $question && -n $answer ]] && grep -qxF "ANSWER = b\"$answer\"" ../phone/relay.py && grep -qF "QUESTION = b\"GET /$question \"" ../phone/relay.py || { echo "FAIL  question for the phone relay differs"; exit 1; }
echo "PASS  hotspot script, phone relay and app agree"
python3 -B test_relay.py
python3 -B test_heat.py
python3 -B test_status.py
