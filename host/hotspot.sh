#!/bin/bash
# Opens a Wi-Fi hotspot for the 3DS, while this PC stays on its own Wi-Fi.
# Usage: hotspot.sh start [FILE] | stop | status
#
# With a FILE, the hotspot goes off by itself once no program holds a lock on it.
# "start" and "stop" need admin rights, so they ask for your password. Apart
# from the hotspot's password, nothing they change survives a restart.
#
# NetworkManager cannot do this: it first puts every Wi-Fi interface in client
# mode, and most cards allow only one client. So this script runs the access
# point itself and tells NetworkManager to leave it alone.
set -euo pipefail
self=$(readlink -f "$0")
ap=cemu3ds0
# The app has these two built in (src/system/wifi_link.hpp).
ssid=Cemu3DS
address=10.42.73.1
ports=(47984/tcp 47989/tcp 48010/tcp 47998-48000/udp 48002/udp)
run=/run/cemu3ds
nm_conf=/run/NetworkManager/conf.d/cemu3ds.conf

die() { echo "$*" >&2; exit 1; }
channel_of() { iw dev "$1" info 2>/dev/null | awk '$1=="channel" {print $2}'; }

# --- run as root ---------------------------------------------------------

stop_program() {              # $1 = pid file, $2 = program name
  local pid
  pid=$(cat "$1" 2>/dev/null) || return 0
  [[ $(cat "/proc/$pid/comm" 2>/dev/null) == "$2" ]] || return 0
  kill "$pid"
  for _ in {1..30}; do [[ -e /proc/$pid ]] || return 0; sleep 0.1; done
}

follow() {                    # $1 = the file to watch
  until flock -n "$1" true; do sleep 2; done
  rm -f "$run/follow.pid"     # or root_down would stop this very program
  root_down
}

root_down() {
  local wifi old
  stop_program "$run/follow.pid" "${self##*/}"
  stop_program "$run/dnsmasq.pid" dnsmasq
  stop_program "$run/ap.pid" wpa_supplicant
  [[ ! -e /sys/class/net/$ap ]] || iw dev "$ap" del
  nft delete table ip cemu3ds 2>/dev/null || true
  if read -r wifi old 2>/dev/null < "$run/forwarding"; then
    echo "$old" > "/proc/sys/net/ipv4/conf/$wifi/forwarding" || true
  fi
  if firewall-cmd -q --state 2>/dev/null; then
    firewall-cmd -q --zone=nm-shared --remove-interface="$ap" 2>/dev/null || true
    for port in "${ports[@]}"; do
      firewall-cmd -q --zone=nm-shared --remove-port="$port" 2>/dev/null || true
    done
  fi
  if [[ -e $nm_conf ]]; then rm -f "$nm_conf"; nmcli general reload conf || true; fi
  rm -f "$run"/{ap.conf,ap.log,ap.pid,dnsmasq.pid,follow.pid,leases,forwarding}
  [[ ! -d $run ]] || rmdir "$run"
}

root_up() {                   # $1 = the PC's Wi-Fi interface, $2 = channel, $3 = password file, $4 = file to follow
  local wifi=$1 channel=$2 lock=${4:-} psk mac
  psk=$(< "$3")
  [[ $psk =~ ^[a-z0-9]{12}$ ]] || die "The password file $3 is damaged. Delete it and try again."
  [[ $channel =~ ^([1-9]|1[01])$ && -e /sys/class/net/$wifi ]] || die "Wrong arguments."
  root_down
  trap 'code=$?; (( code == 0 )) || root_down; exit $code' EXIT
  mkdir -m 755 "$run"

  mkdir -p "${nm_conf%/*}"
  printf '[device-cemu3ds]\nmatch-device=interface-name:%s\nmanaged=0\n' "$ap" > "$nm_conf"
  nmcli general reload conf

  # The card's own address, marked as "locally administered" to be different
  mac=$(< "/sys/class/net/$wifi/address")
  mac=$(printf '%02x%s' $(( 0x${mac%%:*} ^ 2 )) ":${mac#*:}")
  iw dev "$wifi" interface add "$ap" type __ap addr "$mac"

  ( umask 077; cat > "$run/ap.conf" <<EOF
network={
  ssid="$ssid"
  mode=2
  frequency=$(( 2407 + 5 * channel ))
  key_mgmt=WPA-PSK
  proto=RSN
  pairwise=CCMP
  group=CCMP
  psk="$psk"
}
EOF
  )
  wpa_supplicant -B -D nl80211 -i "$ap" -c "$run/ap.conf" -P "$run/ap.pid" -f "$run/ap.log" >/dev/null ||
    { tail -n 5 "$run/ap.log" >&2; die "The access point did not start."; }
  for _ in {1..100}; do [[ -n $(channel_of "$ap") ]] && break; sleep 0.1; done
  [[ -n $(channel_of "$ap") ]] || { tail -n 5 "$run/ap.log" >&2; die "The Wi-Fi card refused the access point."; }
  ip addr add "$address/24" dev "$ap"

  if firewall-cmd -q --state 2>/dev/null; then
    firewall-cmd -q --zone=nm-shared --change-interface="$ap"
    for port in "${ports[@]}"; do firewall-cmd -q --zone=nm-shared --add-port="$port"; done
  fi

  # Internet for the 3DS: its connection test fails without it
  echo "$wifi $(< "/proc/sys/net/ipv4/conf/$wifi/forwarding")" > "$run/forwarding"
  echo 1 > "/proc/sys/net/ipv4/conf/$wifi/forwarding"
  echo 1 > "/proc/sys/net/ipv4/conf/$ap/forwarding"
  nft -f - <<EOF
table ip cemu3ds {
  chain nat {
    type nat hook postrouting priority srcnat;
    ip saddr $address/24 ip daddr != $address/24 masquerade
  }
}
EOF
  dnsmasq --conf-file=/dev/null --interface="$ap" --except-interface=lo --bind-interfaces \
    --dhcp-range="${address%.*}.10,${address%.*}.50,12h" --dhcp-authoritative \
    --dhcp-leasefile="$run/leases" --pid-file="$run/dnsmasq.pid"
  if [[ -f $lock ]]; then follow "$lock" < /dev/null > /dev/null 2>&1 & echo $! > "$run/follow.pid"; fi
}

# --- run as you ----------------------------------------------------------

# The Wi-Fi interface the PC itself uses
own_wifi() { nmcli -t -f DEVICE,TYPE device | awk -F: -v ap="$ap" '$2=="wifi" && $1!=ap {print $1; exit}'; }

# The 3DS only knows 2.4 GHz. Sharing the PC's own channel is fastest; if that
# is a 5 GHz one, use channel 1 (the card then switches between the two).
pick_channel() {
  local ch; ch=$(channel_of "$1")
  if [[ $ch =~ ^[0-9]+$ ]] && (( ch <= 11 )); then echo "$ch"; else echo 1; fi
}

password_file() { echo "${CEMU3DS_STATE:-$HOME/.config/cemu-3ds-stream}/hotspot-password"; }

start() {
  local wifi file psk
  wifi=$(own_wifi); [[ -n $wifi ]] || die "No Wi-Fi card found."
  file=$(password_file)
  if [[ ! -s $file ]]; then
    # No look-alike characters: it has to be typed on the 3DS once.
    psk=$(LC_ALL=C tr -dc 'a-hjkmnp-z2-9' < <(head -c 1000 /dev/urandom))
    mkdir -p "${file%/*}"; ( umask 077; echo "${psk:0:12}" > "$file" )
  fi
  pkexec "$self" root-up "$wifi" "$(pick_channel "$wifi")" "$file" "$@" || die "The hotspot did not start."
  status
}

stop() {
  [[ -e /sys/class/net/$ap || -e $run ]] || { echo "The hotspot is off."; return; }
  pkexec "$self" root-down
  echo "The hotspot is off."
}

status() {
  [[ -n $(channel_of "$ap") && -e $run/leases ]] || { echo "The hotspot is off."; return; }
  echo "Network:  $ssid"
  echo "Password: $(cat "$(password_file)")"
  echo "Channel:  $(channel_of "$ap")"
  echo "This PC:  $address"
  echo "Devices:  $(awk '{printf "%s ", $3}' "$run/leases")"
}

case ${1:-} in
  start) shift; start "$@" ;;
  stop|status) "$1" ;;
  root-up) shift; root_up "$@" ;;
  root-down) root_down ;;
  *) sed -n '2,8s/^# \{0,1\}//p' "$self"; exit 1 ;;
esac
