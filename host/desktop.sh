#!/bin/bash
# The icon on the PC. One click opens the hotspot, starts everything and shows a small window.
# Usage: desktop.sh           what a click on the icon does
#        desktop.sh blank     turns this PC's screen off and locks it, while the game goes on
#        desktop.sh stop      stops the game, the stream and the hotspot
#        desktop.sh install   puts the icon among your apps ("remove" takes it away)
set -uo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
state=${CEMU3DS_STATE:-$HOME/.config/cemu-3ds-stream}
run=${XDG_RUNTIME_DIR:?}/cemu-3ds-stream
icon_file=${XDG_DATA_HOME:-$HOME/.local/share}/applications/cemu-3ds-stream.desktop
title="Cemu 3DS Stream"
problem=

dialog() { zenity --title="$title" --width=420 "$@" 2>/dev/null; }
hotspot() { "$here/hotspot.sh" "$@" 8>&-; }
hotspot_on() { [[ $(hotspot status) == Network* ]]; }
on() { [[ $("$here/cemu3ds.sh" status) != off ]]; }

start_host() {
  on && return
  setsid -f "$here/cemu3ds.sh" > "$run/start.out" 2>&1 8>&-
  # The hotspot goes off when nothing runs any more, so wait until something does.
  for _ in {1..30}; do on && return; sleep 0.1; done
  dialog --error --text="It did not start."$'\n\n'"$(tail -n 3 "$run/start.out")"
  exit 1
}

start_hotspot() {
  hotspot_on && return
  problem=$(hotspot start "$run/lock" 2>&1 >/dev/null | grep -vE '^(Error executing command as another user|This incident|The hotspot did not start)') || true
}

wait_until_ready() {
  local port
  for _ in {1..75}; do
    port=$(sed -n 's/^port *= *//p' "$state/sunshine.conf" 2>/dev/null)
    ss -lntH "sport = :${port:-47989}" | grep -q . && return
    sleep 0.2
  done
  problem="The stream does not answer. Details are in $run/sunshine.out"
}

stop() {
  if [[ $("$here/cemu3ds.sh" status) == playing ]]; then
    dialog --question --icon=dialog-warning --ok-label="Stop" --cancel-label="Keep playing" --default-cancel \
      --text="A game is still running. Anything you have not saved in it is lost." || return 1
  fi
  "$here/cemu3ds.sh" stop > /dev/null
  for _ in {1..30}; do hotspot_on || break; sleep 0.3; done
  ! hotspot_on || hotspot stop > /dev/null 2>&1   # it was started without this icon
  notify-send --app-name="$title" --icon="$here/icon.svg" "Stopped" "The PC no longer waits for the 3DS." || true
}

blank() {
  sleep 1   # or the hand that is still on the mouse wakes it again
  gdbus call --session --dest org.gnome.ScreenSaver --object-path /org/gnome/ScreenSaver \
    --method org.gnome.ScreenSaver.Lock > /dev/null 2>&1 || loginctl lock-session
}

window() {
  local text buttons=() choice code
  while true; do
    if hotspot_on; then
      text="On the 3DS, open the app and choose <b>direct link</b>."
      text+=$'\n\n'"Only the first time: add the network <b>Cemu3DS</b> with the password <b>$(< "$state/hotspot-password")</b> in the internet settings of the 3DS."
      buttons=()
    else
      text="The hotspot is off, so <b>direct link</b> does not work. Over your own Wi-Fi, the 3DS can still connect."
      buttons=(--extra-button="Start the hotspot")
    fi
    [[ -z $problem ]] || text+=$'\n\n'$(sed 's/&/\&amp;/g; s/</\&lt;/g' <<< "$problem")
    problem=
    choice=$(dialog --question --icon=input-gaming --text="$text" --ok-label="Turn the screen off" \
      --cancel-label="Close" --extra-button="Stop" "${buttons[@]}"); code=$?
    case $choice in
      Stop) stop && return ;;
      Start*) start_hotspot ;;
      *) (( code )) || blank; return ;;
    esac
  done
}

mkdir -p "$run"
case ${1:-} in
  "")
    # A second click brings the window back to the front: the old one closes, a new one opens.
    exec 8> "$run/window"
    if ! flock -n 8; then
      pkill -u "$UID" -f "^zenity --title=$title" || true
      flock -w 2 8 || exit 0
    fi
    start_host
    start_hotspot
    wait_until_ready
    window ;;
  stop) stop ;;
  blank) blank ;;
  install)
    mkdir -p "${icon_file%/*}"
    cat > "$icon_file" <<EOF
[Desktop Entry]
Type=Application
Name=$title
Comment=Play Wii U games from this PC on a 3DS
Exec="$here/desktop.sh"
Icon=$here/icon.svg
Categories=Game;
Keywords=wii u;cemu;3ds;hotspot;
StartupNotify=false
Actions=blank;stop;

[Desktop Action blank]
Name=Turn the Screen Off
Exec="$here/desktop.sh" blank

[Desktop Action stop]
Name=Stop
Exec="$here/desktop.sh" stop
EOF
    echo "Look for \"$title\" among your apps." ;;
  remove) rm -f "$icon_file" ;;
  *) sed -n '2,6s/^# \{0,1\}//p' "$0"; exit 1 ;;
esac
