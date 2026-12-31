#!/bin/bash
# Checks how host/hotspot.sh chooses its channel and its name. Changes nothing on this PC.
set -euo pipefail
script=$(readlink -f "$(dirname "$0")/../host/hotspot.sh")
eval "$(sed -n '/^quietest()/,/^}/p' "$script")"
state=$(mktemp -d); trap 'rm -rf "$state"' EXIT

check() { if [[ $2 == "$3" ]]; then echo "PASS  hotspot: $1"; else echo "FAIL  hotspot: $1: '$2' and not '$3'"; exit 1; fi; }
seen() { while (( $# )); do printf 'BSS 02:00:00:00:00:00(on wlan0)\n\tfreq: %s\n\tsignal: %s dBm\n\tSSID: %s\n' "$1" "$2" "$3"; shift 3; done; }

check "channel 1 if nothing is known" "$(quietest Cemu3DS < /dev/null)" 1
check "takes the empty channel" "$(seen 2412.0 -60.00 a 2437.0 -80.00 b | quietest Cemu3DS)" 11
check "counts the neighbours between the channels" "$(seen 2422 -50 a 2462 -70 b | quietest Cemu3DS)" 11
check "takes the one with the weakest neighbours" "$(seen 2412 -50 a 2437 -85 b 2462 -60 c | quietest Cemu3DS)" 6
check "ignores 5 and 6 GHz, and its own old signal" "$(seen 5180 -40 a 5955 -40 b 2412 -20 Cemu3DS | quietest Cemu3DS)" 1

# The names, with a fake pkexec that prints what it should run, and a fake Wi-Fi card
mkdir "$state/bin"
printf '#!/bin/bash\n[[ $2 != root-up ]] || echo "$5" >&2\n' > "$state/bin/pkexec"
printf '#!/bin/bash\necho wlan0:wifi\n' > "$state/bin/nmcli"
chmod +x "$state"/bin/*
sed "s|^trusted=.*|trusted=$state/none|" "$script" > "$state/hotspot.sh"; chmod +x "$state/hotspot.sh"
name() { PATH=$state/bin:$PATH CEMU3DS_STATE=$1 "$state/hotspot.sh" start 2>&1 >/dev/null | tail -n 1; }
one=$(name "$state/one"); two=$(name "$state/two")
[[ $one =~ ^Cemu3DS-[A-Z0-9]{4}$ && $one != "$two" ]] && same=yes || same="$one $two"
check "each new PC gets its own name" "$same" yes
check "and keeps it" "$(name "$state/one")" "$one"
mkdir "$state/old"; echo abcdefghjkmn > "$state/old/hotspot-password"
check "a PC from before keeps the old name" "$(name "$state/old")" Cemu3DS
echo 'x; reboot' > "$state/one/hotspot-name"
[[ $(name "$state/one") == *damaged* ]] && same=yes || same=no
check "refuses a damaged name" "$same" yes

# The Wi-Fi mode: what is saved, and what happens to the PC's own Wi-Fi
mode() { CEMU3DS_STATE=$state/mode "$script" own-wifi "$@" 2>&1; }
check "the PC keeps its own Wi-Fi at first" "$(mode)" both
mkdir -p "$state/mode"; touch "$state/mode/hotspot-2.4ghz"
check "knows the 2.4 GHz switch of 3.3.0" "$(mode)" 2.4ghz
mode off; check "remembers the mode" "$(mode)" off
mode both; check "and forgets the old switch" "$(mode)" both
[[ $(mode 'x; reboot') == Usage* && $(mode) == both ]] && same=yes || same=no
check "refuses an unknown mode" "$same" yes

eval "$(sed -n '/^change_own()/,/^}/p; /^restore_own()/,/^}/p' "$script")"
run=$state/run; mkdir "$run"; log=$state/log
die() { echo "die: $*" >> "$log"; }
sleep() { :; }
ip() { echo "ip $*" >> "$log"; }
iw() { echo "iw $*" >> "$log"; }
nmcli() {                     # $uuid = the connection in use, $band = its setting
  case "$*" in
    "-g GENERAL.CON-UUID device show wlan0") echo "$uuid" ;;
    "-g 802-11-wireless.band connection show "*) echo "$band" ;;
    *) echo "nmcli $*" >> "$log"
       case "$*" in *"managed no") channel= uuid= ;; *"connection up"*) channel=6 uuid=home ;; esac ;;
  esac
}
channel_of() { echo "$channel"; }
did() { tr '\n' ';' < "$log"; : > "$log"; }
: > "$log"

uuid=home band= channel=36
change_own both wlan0; check "both: leaves it alone" "$(did)$(ls "$run")" ""
change_own off wlan0
check "off: takes it from NetworkManager" "$(did)" "nmcli device set wlan0 managed no;ip link set wlan0 up;"
check "off: remembers the network" "$(< "$run/own")" "off wlan0 home "
change_own off wlan0; did > /dev/null
check "off: still knows it after a restart of the hotspot" "$(< "$run/own")" "off wlan0 home "
restore_own
check "off: connects it again" "$(did)$(ls "$run")" "nmcli device set wlan0 managed yes;nmcli -w 20 connection up home ifname wlan0;"
uuid= channel=
change_own off wlan0; did > /dev/null; restore_own
check "off: without a network before, only gives it back" "$(did)$(ls "$run")" "nmcli device set wlan0 managed yes;"
uuid=home band=a channel=36
change_own 2.4ghz wlan0
check "2.4 GHz: moves it" "$(did)" "nmcli connection modify --temporary home 802-11-wireless.band bg;nmcli -w 20 connection up home ifname wlan0;"
restore_own
check "2.4 GHz: moves it back" "$(did)$(ls "$run")" "nmcli connection modify --temporary home 802-11-wireless.band a;nmcli -w 20 connection up home ifname wlan0;"

# Looking for a channel
eval "$(sed -n '/^pick_channel()/,/^}/p' "$script")"
timeout() { shift; "$@"; }
iw() {
  echo "$*" >> "$log"
  case "$*" in *passive) return "$scan" ;; *dump) seen 2412.0 -50.00 a 2437.0 -60.00 b ;; esac
}
channel=6; check "takes the PC's own channel" "$(pick_channel wlan0 Cemu3DS)$(did)" 6
channel=36 scan=0; check "on 5 GHz, takes the quietest" "$(pick_channel wlan0 Cemu3DS)" 11
check "with one search" "$(did)" "dev wlan0 scan freq 2412 2437 2462 passive;dev wlan0 scan dump;"
scan=124; check "stops a search that takes too long" "$(pick_channel wlan0 Cemu3DS; did)" "11
dev wlan0 scan freq 2412 2437 2462 passive;dev wlan0 scan abort;dev wlan0 scan dump;"
scan=240; check "tries again if the card is busy" "$(pick_channel wlan0 Cemu3DS)$(did | grep -o passive | wc -l)" 113
