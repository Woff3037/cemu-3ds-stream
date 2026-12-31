#!/bin/bash
# Checks the parts of the app that do not need a 3DS.
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
g++ -std=gnu++17 -Wall -Wextra -Werror test_math.cpp -o "$out/test_math"
"$out/test_math"
lib=../third_party/moonlight-common-c
gcc -w -Dfree=clear -DHAS_SOCKLEN_T=1 -ffunction-sections -Wl,--gc-sections -I$lib/src -I$lib/enet/include -I$lib/reedsolomon \
  test_reconnect.c ../src/system/input_stream.c $lib/src/{LinkedBlockingQueue,Platform,PlatformSockets,PlatformCrypto}.c $lib/enet/*.c \
  -lcrypto -lpthread -o "$out/test_reconnect"
"$out/test_reconnect"

# The hotspot script and the app have to agree on these
for value in NETWORK:ssid PC_ADDRESS:address; do
  app=$(sed -n "s/^constexpr char ${value%:*}\[\] = \"\(.*\)\";/\1/p" ../src/system/wifi_link.hpp)
  host=$(sed -n "s/^${value#*:}=//p" ../host/hotspot.sh)
  [[ -n $app && $app == "$host" ]] || { echo "FAIL  ${value%:*} differs: '$app' and '$host'"; exit 1; }
done
mic=$(sed -n 's/^constexpr int PORT = \([0-9]*\);/\1/p' ../src/audio/microphone.hpp)
[[ $mic == $(( 47989 + 13 )) ]] && grep -qF '+ 13 )) "$mic"' ../host/cemu3ds.sh && grep -q "^ports=.* $mic-$(( mic + 1 ))/udp" ../host/hotspot.sh || { echo "FAIL  microphone port differs"; exit 1; }
status=$(sed -n 's/^constexpr int PORT = \([0-9]*\);/\1/p' ../src/system/pc_status.hpp)
signed=$(sed -n 's/^constexpr char SIGNED\[\] = "\(.*\)";/\1/p' ../src/system/pc_status_page.hpp)
[[ $status == $(( 47989 + 14 )) ]] && grep -qF '+ 14 )) >' ../host/cemu3ds.sh && [[ -n $signed ]] && grep -qxF "SIGNED = b\"$signed\"" ../host/remote.py || { echo "FAIL  PC STATUS differs"; exit 1; }
grep -q "^HOTSPOT = \"$(sed -n 's/^ap=//p' ../host/hotspot.sh)\"" ../host/mic_bridge.py || { echo "FAIL  hotspot interface differs"; exit 1; }
grep -qF "(game open)" ../host/run_sunshine.sh && grep -qF "(game open)" ../libgamestream/client.c || { echo "FAIL  sign for an open game differs"; exit 1; }
question=$(sed -n 's/^constexpr char RELAY_QUESTION\[\] = "\(.*\)";/\1/p' ../src/system/stream_profile.hpp)
answer=$(sed -n 's/^constexpr char RELAY_ANSWER\[\] = "\(.*\)";/\1/p' ../src/system/stream_profile.hpp)
[[ -n $question && -n $answer ]] && grep -qxF "ANSWER = b\"$answer\"" ../phone/relay.py && grep -qF "QUESTION = b\"GET /$question \"" ../phone/relay.py || { echo "FAIL  question for the phone relay differs"; exit 1; }
echo "PASS  hotspot script, phone relay and app agree"
bash test_hotspot.sh
python3 -B test_relay.py
python3 -B test_heat.py
python3 -B test_status.py
python3 -B test_remote.py
python3 -B test_wake.py
