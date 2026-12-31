#!/bin/bash
# Runs Sunshine and restarts it when it gets stuck, or when there are new games.
# Also keeps the PC awake while somebody plays.
# Usage: run_sunshine.sh sunshine.conf folder-with-apps.json
#
# Sunshine answers its secure port one request at a time, and waits without a
# time limit for the client to hang up. A 3DS that disappears at that moment
# blocks it for good: nobody can start a stream any more.
set -uo pipefail
here=$(dirname "$(readlink -f "$0")")
conf=$1 state=$2
setting() { sed -n "s/^$1 *= *//p" "$conf"; }
port=$(setting port); port=$(( ${port:-47989} - 5 ))
log=$(setting log_path)

# Only a time-out (28) means stuck. A healthy Sunshine refuses us at once,
# because we are not paired.
stuck() { curl -sk -o /dev/null --max-time 3 "https://127.0.0.1:$port/"; [[ $? == 28 ]]; }
# A running stream does not use that port, so leave it alone.
streaming() { grep -E 'CLIENT (DIS)?CONNECTED|Ping Timeout' "$log" 2>/dev/null | tail -n 1 | grep -q ' CONNECTED'; }
new_games() { [[ $("$here/games.py" list "$state") == changed ]]; }
pause() { sleep "$1" & wait $!; }

# The PC does not notice that somebody plays on the 3DS, and would fall asleep. Wait a while
# after a stream, too: a PC that nobody touched for long sleeps the moment it is allowed to,
# and that must not happen when the 3DS only lost its connection. With an open game, somebody
# probably closed the 3DS for a break, and it can only come back while this PC is awake.
stay_awake=900
run=${XDG_RUNTIME_DIR:-}/cemu-3ds-stream
paused=$run/paused
hours() { cat "$run/wait-hours" 2>/dev/null || echo 1; }   # chosen on the 3DS, see remote.py
# On GNOME, wake.py then lets this PC sleep and wakes it from time to time, for eight hours. GNOME
# must not send it to sleep for good in between. That does not stop wake.py itself.
looks_for_3ds=0; [[ ${XDG_CURRENT_DESKTOP:-} != *GNOME* ]] || looks_for_3ds=$(( 8 * 3600 + 900 ))
awake= last_stream=
keep_awake() {
  local limit=$stay_awake
  if streaming; then last_stream=$SECONDS; fi
  if [[ -e $paused ]]; then limit=$(( $(hours) * 3600 + looks_for_3ds )); fi
  if [[ -z $last_stream ]] || (( SECONDS >= last_stream + limit )); then
    [[ -z $awake ]] || kill "$awake" 2>/dev/null
    awake=
  elif [[ -z $awake ]] && command -v gnome-session-inhibit > /dev/null; then
    gnome-session-inhibit --app-id cemu-3ds-stream --reason "A game is being streamed to the 3DS" \
      --inhibit suspend --inhibit-only > /dev/null & awake=$!
  elif [[ -z $awake ]]; then
    systemd-inhibit --what=idle --who=cemu-3ds-stream --why="A game is being streamed to the 3DS" sleep infinity & awake=$!
  fi
}

pid=
trap 'kill $pid $awake 2>/dev/null' EXIT
trap 'exit 0' TERM INT
while true; do
  # Sunshine forgets the open game when it restarts. So its name tells the app, which asks before
  # it closes a game (see libgamestream/client.c).
  name=$(setting sunshine_name); name=${name:-Cemu 3DS}
  if [[ $("$here/cemu3ds.sh" status) == playing ]]; then name+=" (game open)"; fi
  sunshine "$conf" "sunshine_name=$name" & pid=$!
  misses=0 rounds=0
  while pause 4; kill -0 $pid 2>/dev/null; do
    keep_awake
    if stuck; then misses=$(( misses + 1 )); else misses=0; fi
    rounds=$(( rounds + 1 )) reason=
    if (( misses >= 2 )); then reason="Sunshine is stuck"; fi
    if (( rounds % 4 == 0 )) && ! streaming && new_games; then reason="The list of games changed"; fi
    if [[ $name == *"(game open)" && $("$here/cemu3ds.sh" status) != playing ]]; then reason="The game was closed"; fi
    if [[ -n $reason ]] && ! streaming; then
      echo "$(date +%T) $reason, restarting Sunshine"
      kill $pid; for _ in {1..20}; do kill -0 $pid 2>/dev/null || break; pause 0.2; done
      kill -9 $pid 2>/dev/null
      break
    fi
  done
  wait $pid
  pause 1
done
