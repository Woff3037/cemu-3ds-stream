#!/usr/bin/env bash
# Runs Cemu on a hidden desktop (TV above, GamePad below) and streams it with a private Sunshine instance.
# Usage: cemu3ds.sh [--no-sunshine] [game]     Without a game, it waits until one is picked on the 3DS.
#        cemu3ds.sh stop | status          status says "off", "waiting" or "playing"
#        cemu3ds.sh microphone [on | off | anywhere]     Counts at once. "on" is only over the hotspot.
#            With "anywhere", others in the network could listen, so it is back to "on" at the next start.
#        cemu3ds.sh status-line [on | off]     Battery, heat, link and time below the GamePad picture
set -euo pipefail

here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
state=${CEMU3DS_STATE:-$HOME/.config/cemu-3ds-stream}
run=${XDG_RUNTIME_DIR:?}/cemu-3ds-stream
# One graphics card for the desktop, the video and the game. It is remembered in Sunshine's settings.
gpu=${CEMU3DS_GPU:-$(sed -n 's/^adapter_name *= *//p' "$state/sunshine.conf" 2>/dev/null || true)}
gpu=${gpu:-/dev/dri/renderD128}
menu_h=${CEMU3DS_MENU_H:-26}
# Every process of a session inherits the lock, so a free lock means all of them are gone.
free() { [[ ! -e $run/lock ]] || flock -w "$1" "$run/lock" true; }
family() { local p; for p in $(pgrep -P "$1"); do echo "$p"; family "$p"; done; }
if [[ ${1:-} == status ]]; then
  if free 0; then echo off; exit; fi
  for pid in $(family "$(cat "$run/pid")"); do
    if [[ $(cat "/proc/$pid/comm" 2>/dev/null) == cemu ]]; then echo playing; exit; fi
  done
  echo waiting; exit
fi
if [[ ${1:-} == stop ]]; then
  if free 0; then echo "cemu3ds is not running"; exit 0; fi
  pid=$(cat "$run/pid" 2>/dev/null || true)
  [[ -n $pid && $(cat "/proc/$pid/comm" 2>/dev/null) == labwc ]] && kill "$pid"
  # Cemu can hang if its display disappears while it is starting, so end leftovers too.
  for sig in TERM KILL; do free 4 && break; fuser -s -k "-$sig" "$run/lock" || true; done
  free 2 || { echo "could not stop everything" >&2; exit 1; }
  rm -f "$run/pid" "$run/display"; echo "stopped"; exit 0
fi
mic=$state/microphone
if [[ ${1:-} == microphone ]]; then
  case ${2:-} in
    "") cat "$mic" 2>/dev/null || echo on ;;
    on|off|anywhere) mkdir -p "$state"; echo "$2" > "$mic.new"; mv "$mic.new" "$mic" ;;
    *) echo "Usage: cemu3ds.sh microphone [on | off | anywhere]" >&2; exit 1 ;;
  esac
  exit
fi
if [[ ${1:-} == status-line ]]; then
  case ${2:-} in
    "") cat "$state/status-line" 2>/dev/null || echo off ;;
    on|off) mkdir -p "$state"; echo "$2" > "$state/status-line.new"; mv "$state/status-line.new" "$state/status-line" ;;
    *) echo "Usage: cemu3ds.sh status-line [on | off]" >&2; exit 1 ;;
  esac
  exit
fi
sunshine=1
[[ ${1:-} == --no-sunshine ]] && { sunshine=0; shift; }
game=${1:-}
[[ -z $game || -f $game ]] || { echo "No such game: $game" >&2; exit 1; }

if [[ ${CEMU3DS_INNER:-} != 1 ]]; then
  needs=(labwc:labwc wlr-randr:wlr-randr flatpak:flatpak pactl:pulseaudio-utils pipewire:pipewire
         pipewire-pulse:pipewire-pulseaudio wireplumber:wireplumber ss:iproute fuser:psmisc)
  (( ! sunshine )) || needs+=(sunshine:Sunshine curl:curl)
  "$here/needs.sh" "${needs[@]}" >&2 || exit 1
  if ! flatpak info --user info.cemu.Cemu > /dev/null 2>&1; then
    echo "Missing on this PC: Cemu" >&2
    echo "Install it with: flatpak install --user flathub info.cemu.Cemu" >&2; exit 1
  fi
  mkdir -p "$state" "$run/labwc"; chmod 700 "$state"
  [[ ! -e $state/fan-curves ]] || "$here/heat_guard.py" restore || true   # it was stopped the hard way
  exec 9>"$run/lock"; flock -n 9 || { echo "cemu3ds is already running" >&2; exit 1; }
  if (( sunshine )) && ss -lntH 'sport = :47989' | grep -q .; then
    echo "Port 47989 is in use: another Sunshine is running. Stop it first." >&2; exit 1
  fi
  [[ $(cat "$mic" 2>/dev/null) != anywhere ]] || echo on > "$mic"
  sed -e "s/@MENU_H@/$menu_h/" -e "s/@TV_H@/$((480 + menu_h))/" "$here/labwc/rc.xml" > "$run/labwc/rc.xml"
  # An invisible mouse pointer: touch_bridge.py clicks with a mouse, which must not show up
  # in the picture. Cemu takes the theme that is set on the PC, so use that name as well.
  theme=$(gsettings get org.gnome.desktop.interface cursor-theme 2>/dev/null | tr -d "'/") || true
  for t in default Adwaita ${theme:+"$theme"}; do
    mkdir -p "$run/icons/$t/cursors"
    for c in default left_ptr pointer text; do
      printf '%b' 'Xcur\020\0\0\0\0\0\01\0\01\0\0\0' '\02\0\0375\0377\030\0\0\0\034\0\0\0' \
        '\044\0\0\0\02\0\0375\0377\030\0\0\0\01\0\0\0' '\01\0\0\0\01\0\0\0' \
        '\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0' > "$run/icons/$t/cursors/$c"
    done
  done
  args=(); (( sunshine )) || args+=(--no-sunshine)
  printf -v inner '%q ' env CEMU3DS_INNER=1 "$here/cemu3ds.sh" "${args[@]}" "${game:+$(realpath "$game")}"
  echo $$ > "$run/pid"
  # Headless backend only: no real monitors, no real mouse or keyboard, and the login
  # session's environment is left untouched.
  exec env -u DISPLAY -u WAYLAND_DISPLAY \
    WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_LIBINPUT_NO_DEVICES=1 \
    XCURSOR_PATH="$run/icons" XCURSOR_THEME=default WLR_RENDER_DRM_DEVICE="$gpu" LABWC_UPDATE_ACTIVATION_ENV=0 \
    labwc -C "$run/labwc" -S "$inner"
fi

# From here on we are inside the hidden desktop.
wlr-randr --output HEADLESS-1 --custom-mode 800x960@60 --scale 1
echo "$WAYLAND_DISPLAY" > "$run/display"
helpers=()
trap 'kill "${helpers[@]}" 2>/dev/null || true' EXIT
# Everything below uses this sound server, even if it fails to start: Sunshine must never
# reroute the PC's own sound.
export PULSE_SERVER=unix:$run/sound/native
rm -f "$run/sound.out"
"$here/sound.sh" "$run/sound" > "$run/sound.out" 2>&1 &
helpers+=($!)
for _ in {1..80}; do grep -qs '^sound: ready' "$run/sound.out" && break; sleep 0.1; done
grep -qs '^sound: ready' "$run/sound.out" || echo "No sound, see $run/sound.out" >&2
if (( sunshine )); then
  conf=$state/sunshine.conf
  [[ -f $conf ]] || sed "s|@STATE@|$state|g; s|@GPU@|$gpu|" "$here/sunshine.conf.in" > "$conf"
  sed -i "s|^adapter_name *=.*|adapter_name = $gpu|; s/^stream_audio = disabled$/stream_audio = enabled/" "$conf"  # sound came later
  "$here/games.py" list "$state" >/dev/null
  "$here/run_sunshine.sh" "$conf" "$state" > "$run/sunshine.out" 2>&1 &
  helpers+=($!)
fi
"$here/touch_bridge.py" "$WAYLAND_DISPLAY" > "$run/touch.out" 2>&1 &
helpers+=($!)
port=$(sed -n 's/^port *= *//p' "$state/sunshine.conf" 2>/dev/null) || true
"$here/pc_status.py" "$WAYLAND_DISPLAY" $(( ${port:-47989} + 14 )) > "$run/status.out" 2>&1 &
helpers+=($!)
"$here/mic_bridge.py" $(( ${port:-47989} + 13 )) "$mic" > "$run/mic.out" 2>&1 &
helpers+=($!)
cemu_conf=$HOME/.var/app/info.cemu.Cemu/config/Cemu
[[ -f $cemu_conf/settings.xml ]] || { mkdir -p "$cemu_conf"; cp "$here/cemu-settings.xml" "$cemu_conf/settings.xml"; }
# Cemu is silent until an output is chosen. 3 is Cubeb, the only sound system it has on Linux.
grep -qE '<TVDevice>[^<]' "$cemu_conf/settings.xml" || sed -i -E '/<Audio>/,/<\/Audio>/{
  s|<api>[^<]*</api>|<api>3</api>|; s|<TVVolume>[^<]*</TVVolume>|<TVVolume>100</TVVolume>|
  s#<TVDevice/>|<TVDevice></TVDevice>#<TVDevice>default</TVDevice>#}' "$cemu_conf/settings.xml"
# The same goes for the microphone.
grep -qE '<InputDevice>[^<]' "$cemu_conf/settings.xml" || sed -i -E '/<Audio>/,/<\/Audio>/{
  s|<InputVolume>[^<]*</InputVolume>|<InputVolume>100</InputVolume>|
  s#<InputDevice/>|<InputDevice></InputDevice>#<InputDevice>default</InputDevice>#}' "$cemu_conf/settings.xml"
pad=$cemu_conf/controllerProfiles/controller0.xml
[[ -f $pad ]] || { mkdir -p "${pad%/*}"; cp "$here/cemu-controller0.xml" "$pad"; }

# From here on, run whichever game is asked for (see games.py). It keeps running when the
# 3DS disconnects, and asking for the same game again just continues it.
game_pid= current=
running() { [[ -n $game_pid ]] && kill -0 "$game_pid" 2>/dev/null; }

close_game() {
  running || return 0
  local p all; all=$(family "$game_pid")
  for p in $all; do
    if [[ $(cat "/proc/$p/comm" 2>/dev/null) == cemu ]]; then kill "$p" || true; kill -CONT "$p" || true; fi
  done
  rm -f "$run/paused" "$run/game"
  for _ in {1..50}; do running || break; sleep 0.1; done
  if running; then kill -9 $all "$game_pid" 2>/dev/null || true; fi
  wait "$game_pid" 2>/dev/null || true
}

# Cemu takes the first card, unless one is chosen in its settings. This puts ours first.
card=$(sed 's/^0x//' "/sys/class/drm/${gpu##*/}/device/"{vendor,device} 2>/dev/null | paste -sd:) || true

start_game() {                # $1 = file to start, or nothing for Cemu's own window
  flatpak run --user --env=GDK_BACKEND=wayland ${card:+--env=MESA_VK_DEVICE_SELECT="$card"} --filesystem="$run/icons:ro" \
    --env=XDG_DATA_DIRS="$run:/app/share:/usr/share:/usr/share/runtime/share" info.cemu.Cemu ${1:+-g "$1"} > "$run/cemu.out" 2>&1 8>&- &
  game_pid=$!
  current=$1
  echo "$1" > "$run/game"
}

# The game only runs while a 3DS shows it. It stays in memory and goes on where it was.
signal_game() {               # $1 = STOP or CONT
  local p
  for p in $(family "$game_pid"); do
    if [[ $(cat "/proc/$p/comm" 2>/dev/null) == cemu ]]; then kill "-$1" "$p" || true; fi
  done
}
pause_game() { if running && [[ ! -e $run/paused ]]; then signal_game STOP; touch "$run/paused"; fi; }
continue_game() { if [[ -e $run/paused ]]; then rm -f "$run/paused"; signal_game CONT; fi; }

# Says "streaming" or "alone" when that changes. A lost 3DS counts for ten more seconds.
watch_stream() {
  local line streams=0
  tail --pid=$$ -s 0.2 -n +1 -F "$state/sunshine.log" 2>/dev/null | while read -r line; do
    case $line in
      *"Sunshine version:"*) streams=0 ;;   # it has restarted
      *"CLIENT CONNECTED"*) streams=$(( streams + 1 )) ;;
      *"CLIENT DISCONNECTED"*|*": Ping Timeout"*) (( streams == 0 )) || streams=$(( streams - 1 )) ;;
      *) continue ;;
    esac
    if (( streams )); then echo streaming; else echo alone; fi > "$run/control"
  done
}

rm -f "$run/control" "$run/paused" "$run/game" "$run/wait-hours"; mkfifo "$run/control"
exec 8<>"$run/control"
trap 'close_game; kill "${helpers[@]}" 2>/dev/null || true' EXIT
if (( sunshine )); then watch_stream & helpers+=($!); fi
trap 'exit 0' TERM INT
[[ -z $game ]] || start_game "$game"
streaming=$(( ! sunshine )) connect_until=0
while kill -0 "$LABWC_PID" 2>/dev/null; do
  if (( ! streaming && SECONDS >= connect_until )); then pause_game; fi
  read -r -t 1 wanted <&8 || continue
  case $wanted in
    close) close_game; continue ;;
    streaming) streaming=1 connect_until=0; continue_game; continue ;;
    alone) streaming=0; continue ;;
  esac
  connect_until=$(( SECONDS + 30 ))   # the 3DS chose a game, and connects next
  continue_game
  if running && [[ $wanted == "$current" ]]; then continue; fi
  close_game
  start_game "$wanted"
done
