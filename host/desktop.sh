#!/bin/bash
# The icon on the PC. A click starts everything and opens a small window (see window.py).
# Usage: desktop.sh             what a click on the icon does
#        desktop.sh blank       turns this PC's screen off and locks it, while the game goes on
#        desktop.sh stop [now]  stops the game, the stream and the hotspot. Asks first if a game
#                               is running, but not with "now".
#        desktop.sh install     puts the icon among your apps ("remove" takes it away)
set -uo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
icon_file=${XDG_DATA_HOME:-$HOME/.local/share}/applications/cemu-3ds-stream.desktop
title="Cemu 3DS Stream"

hotspot_on() { [[ $("$here/hotspot.sh" status) == Network* ]]; }

stop() {
  "$here/cemu3ds.sh" stop > /dev/null
  for _ in {1..30}; do hotspot_on || break; sleep 0.3; done
  ! hotspot_on || "$here/hotspot.sh" stop > /dev/null 2>&1   # it was started without this icon
  notify-send --app-name="$title" --icon="$here/icon.svg" "Stopped" "The PC no longer waits for the 3DS." || true
}

blank() {
  sleep 1   # or the hand that is still on the mouse wakes it again
  gdbus call --session --dest org.gnome.ScreenSaver --object-path /org/gnome/ScreenSaver \
    --method org.gnome.ScreenSaver.Lock > /dev/null 2>&1 || loginctl lock-session
}

case ${1:-} in
  "") exec "$here/window.py" ;;
  stop)
    if [[ ${2:-} != now && $("$here/cemu3ds.sh" status) == playing ]]; then exec "$here/window.py" stop; fi
    stop ;;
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
StartupNotify=true
StartupWMClass=io.github.woff3037.Cemu3dsStream
Actions=blank;stop;

[Desktop Action blank]
Name=Turn the Screen Off
Exec="$here/desktop.sh" blank

[Desktop Action stop]
Name=Stop
Exec="$here/desktop.sh" stop
EOF
    echo "Look for \"$title\" among your apps." ;;
  remove) rm -f "$icon_file"; "$here/hotspot.sh" no-password off > /dev/null ;;
  *) sed -n '2,8s/^# \{0,1\}//p' "$0"; exit 1 ;;
esac
