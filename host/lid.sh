#!/bin/bash
# Keeps a laptop awake while its lid is closed, once: when you open the lid again, this is over,
# and the next time it goes to sleep as usual. It is also over when everything is stopped.
# When the 3DS stays closed for an hour, this PC goes to sleep, too.
# Usage: lid.sh on | off | status     status says "on", "off", or "none" if this PC has no lid
set -uo pipefail
self=$(readlink -f "$0") here=$(dirname "$(readlink -f "$0")")
run=${XDG_RUNTIME_DIR:?}/cemu-3ds-stream
reason="The lid may be closed once while this PC streams to the 3DS"

property() { busctl get-property "org.freedesktop.$1" "/org/freedesktop/$1" "org.freedesktop.$2" "$3" 2>/dev/null; }
closed() { [[ $(property login1 login1.Manager LidClosed) == "b true" ]]; }
on() { [[ -e $run/lid ]] && ! flock -n "$run/lid" true; }
running() { [[ $("$here/cemu3ds.sh" status) != off ]]; }

wait_for_lid() {
  exec 9> "$run/lid"; flock -n 9 || exit 0
  echo $$ > "$run/lid.pid"
  local was_closed= rounds=0 slept_at=0
  awake= heat=   # not local, as they are needed at the very end
  # GNOME also goes to sleep when nobody touched the PC for a while
  if command -v gnome-session-inhibit > /dev/null; then
    gnome-session-inhibit --app-id cemu-3ds-stream --reason "$reason" --inhibit suspend --inhibit-only > /dev/null 9>&- & awake=$!
  fi
  # The heat guard needs a moment to put the fans back
  trap '[[ -z $awake$heat ]] || kill $awake $heat 2>/dev/null; [[ -z $heat ]] || wait $heat' EXIT
  trap 'exit 0' TERM INT
  while sleep 1 9>&-; do
    if (( ++rounds % 5 == 0 )) && ! running; then return; fi
    if closed; then
      # As if it went to sleep: the screen goes off, and needs the password afterwards
      if [[ -z $was_closed ]]; then
        "$here/heat_guard.py" > "$run/heat.out" 2>&1 9>&- & heat=$!
        "$here/desktop.sh" blank 9>&-
      fi
      was_closed=1
      # Not again right away, so that somebody can still use this PC then
      if (( SECONDS - slept_at >= 300 || slept_at == 0 )) && [[ -n $(find "$run/paused" -mmin +60 2>/dev/null) ]]; then
        slept_at=$(( SECONDS + 1 ))
        systemctl suspend 9>&- || true
      fi
    elif [[ -n $was_closed ]]; then
      notify-send --app-name="Cemu 3DS Stream" --icon="$here/icon.svg" "The lid works as usual again" \
        "The next time you close it, this PC goes to sleep." 9>&- || true
      return
    fi
  done
}

case ${1:-} in
  on)
    running || { echo "Start Cemu 3DS Stream first." >&2; exit 1; }
    on && exit 0
    setsid -f systemd-inhibit --what=handle-lid-switch:idle --who="Cemu 3DS Stream" --why="$reason" \
      "$self" wait > "$run/lid.out" 2>&1 < /dev/null
    for _ in {1..20}; do on && exit 0; sleep 0.1; done
    echo "The lid could not be taken over:" >&2; tail -n 2 "$run/lid.out" >&2; exit 1 ;;
  off)
    on || exit 0
    kill "$(< "$run/lid.pid")" 2>/dev/null
    for _ in {1..30}; do on || exit 0; sleep 0.1; done; exit 1 ;;
  status)
    if [[ $(property UPower UPower LidIsPresent) != "b true" ]]; then echo none; elif on; then echo on; else echo off; fi ;;
  wait) wait_for_lid ;;
  *) sed -n '2,4s/^# \{0,1\}//p' "$self"; exit 1 ;;
esac
