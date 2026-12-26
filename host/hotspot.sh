#!/bin/bash
# Opens a Wi-Fi hotspot for the 3DS, while this PC stays on its own Wi-Fi.
# Usage: hotspot.sh start [FILE] | stop | status
#        hotspot.sh 2.4ghz on | off
#        hotspot.sh no-password on | off
#
# With a FILE, the hotspot goes off by itself once no program holds a lock on it.
# "start" and "stop" need admin rights, so they ask for your password. Apart
# from the hotspot's password, nothing they change survives a restart.
#
# "no-password on" asks one last time. It puts a copy of this script where only
# admins can change it, and allows you to run that copy without a password. So all
# your programs can switch the hotspot from then on, but do nothing else as admin.
#
# The hotspot is always on 2.4 GHz, as the 3DS has nothing else. The PC's own Wi-Fi stays
# on 5 GHz if it is there. "2.4ghz on" moves it to 2.4 GHz too, from the next start on and
# only while the hotspot runs. Then the card needs only one channel, which should be
# steadier, but the PC's internet is slower. Only use it if the 3DS loses the connection.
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
# For "no-password on"
trusted=/usr/local/libexec/cemu-3ds-stream/hotspot.sh
rule=/etc/polkit-1/rules.d/49-cemu-3ds-stream.rules

die() { echo "$*" >&2; exit 1; }
channel_of() { iw dev "$1" info 2>/dev/null | awk '$1=="channel" {print $2}'; }

# The 3DS only knows 2.4 GHz. Sharing the PC's own channel is fastest; if that
# is a 5 GHz one, use channel 1 (the card then switches between the two).
pick_channel() {
  local ch; ch=$(channel_of "$1")
  if [[ $ch =~ ^[0-9]+$ ]] && (( ch <= 11 )); then echo "$ch"; else echo 1; fi
}

# --- run as root ---------------------------------------------------------
# With "no-password on", any program of yours can call this part, with anything as
# arguments. So check them all, and never open a file as root that they name.

as_caller() { setpriv --reuid "$PKEXEC_UID" --regid "$(id -g "$PKEXEC_UID")" --clear-groups "$@"; }

root_remember() {
  local user; user=$(id -un "$PKEXEC_UID")
  [[ $self != "$trusted" && $user =~ ^[A-Za-z0-9._@-]+$ ]] || die "Wrong arguments."
  [[ -d ${rule%/*} ]] || die "This PC has no ${rule%/*}, so it has to keep asking."
  install -D -m 755 "$self" "$trusted"
  cat > "$rule" <<EOF
// Made by "hotspot.sh no-password on" of Cemu 3DS Stream, and removed by "off".
// $user may switch the hotspot for the 3DS without a password.
polkit.addRule(function(action, subject) {
    if (action.id == "org.freedesktop.policykit.exec" &&
        action.lookup("program") == "$trusted" &&
        subject.user == "$user" && subject.local && subject.active) {
        return polkit.Result.YES;
    }
});
EOF
  restorecon "${trusted%/*}" "$trusted" "$rule" 2>/dev/null || true
}

root_forget() {
  rm -f "$rule" "$trusted"
  rmdir "${trusted%/*}"
}

stop_program() {              # $1 = pid file, $2 = program name
  local pid
  pid=$(cat "$1" 2>/dev/null) || return 0
  [[ $(cat "/proc/$pid/comm" 2>/dev/null) == "$2" ]] || return 0
  kill "$pid"
  for _ in {1..30}; do [[ -e /proc/$pid ]] || return 0; sleep 0.1; done
}

follow() {                    # $1 = the file to watch
  # 9 means that somebody still holds the lock
  while as_caller flock -n -E 9 "$1" true; (( $? == 9 )); do sleep 2; done
  rm -f "$run/follow.pid"     # or root_down would stop this very program
  root_down
}

# Moves the PC to the 2.4 GHz side of its own Wi-Fi. A restart of the PC undoes this, too.
to_2ghz() {                   # $1 = the PC's Wi-Fi interface
  local id old
  id=$(nmcli -g GENERAL.CON-UUID device show "$1") && [[ -n $id ]] || return 0
  old=$(nmcli -g 802-11-wireless.band connection show "$id")
  [[ $old != bg ]] || return 0
  echo "$1 $id $old" > "$run/band"
  if nmcli connection modify --temporary "$id" 802-11-wireless.band bg &&
     nmcli -w 20 connection up "$id" ifname "$1" >/dev/null 2>&1 &&
     [[ $(channel_of "$1") =~ ^([1-9]|1[01])$ ]]; then return; fi
  from_2ghz
  echo "The PC's own Wi-Fi has no 2.4 GHz that fits, so the PC stays on 5 GHz." >&2
}

from_2ghz() {
  local wifi id old now
  read -r wifi id old 2>/dev/null < "$run/band" || return 0
  rm -f "$run/band"
  nmcli connection modify --temporary "$id" 802-11-wireless.band "$old" || return 0
  now=$(nmcli -g GENERAL.CON-UUID device show "$wifi") || return 0
  # Leave it alone if it is on another network by now
  [[ -n $now && $now != "$id" ]] || nmcli -w 20 connection up "$id" ifname "$wifi" >/dev/null 2>&1 || true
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
  from_2ghz
  rm -f "$run"/{ap.conf,ap.log,ap.pid,dnsmasq.pid,follow.pid,leases,forwarding}
  [[ ! -d $run ]] || rmdir "$run"
}

root_up() {                   # $1 = the PC's Wi-Fi interface, $2 = "any" or "2.4ghz", $3 = file to follow
  local wifi=${1:-} lock=${3:-} channel psk= mac band=
  read -r -t 5 -n 100 psk || true   # from the standard input, so that others cannot see it
  [[ $psk =~ ^[a-z0-9]{12}$ && ${2:-} =~ ^(any|2\.4ghz)$ && $wifi =~ ^[A-Za-z0-9_][A-Za-z0-9_.-]*$ &&
     -e /sys/class/net/$wifi/phy80211 ]] || die "Wrong arguments."
  # Do not move the PC back and forth when the hotspot only restarts
  if [[ $2 == 2.4ghz && -e $run/band ]]; then band=$(< "$run/band"); rm -f "$run/band"; fi
  root_down
  trap 'code=$?; (( code == 0 )) || root_down; exit $code' EXIT
  mkdir -m 755 "$run"
  [[ -z $band ]] || echo "$band" > "$run/band"
  [[ $2 != 2.4ghz ]] || to_2ghz "$wifi"
  channel=$(pick_channel "$wifi")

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
  if [[ -n $lock ]]; then follow "$lock" < /dev/null > /dev/null 2>&1 & echo $! > "$run/follow.pid"; fi
}

# --- run as you ----------------------------------------------------------

# The Wi-Fi interface the PC itself uses
own_wifi() { nmcli -t -f DEVICE,TYPE device | awk -F: -v ap="$ap" '$2=="wifi" && $1!=ap {print $1; exit}'; }

state=${CEMU3DS_STATE:-${HOME:-}/.config/cemu-3ds-stream}
password_file() { echo "$state/hotspot-password"; }
only_2ghz=$state/hotspot-2.4ghz   # this file is there if "2.4ghz" is on

as_root() {
  if [[ -e $trusted ]]; then
    # After an update of this script, its copy needs the password once more
    cmp -s "$self" "$trusted" || pkexec "$self" root-remember < /dev/null || return
    pkexec "$trusted" "$@"
  else
    pkexec "$self" "$@"
  fi
}

start() {
  local wifi file psk band=any
  wifi=$(own_wifi); [[ -n $wifi ]] || die "No Wi-Fi card found."
  file=$(password_file)
  if [[ ! -s $file ]]; then
    # No look-alike characters: it has to be typed on the 3DS once.
    psk=$(LC_ALL=C tr -dc 'a-hjkmnp-z2-9' < <(head -c 1000 /dev/urandom))
    mkdir -p "${file%/*}"; ( umask 077; echo "${psk:0:12}" > "$file" )
  fi
  [[ $(< "$file") =~ ^[a-z0-9]{12}$ ]] || die "The password file $file is damaged. Delete it and try again."
  [[ ! -e $only_2ghz ]] || band=2.4ghz
  as_root root-up "$wifi" "$band" "$@" < "$file" || die "The hotspot did not start."
  status
}

stop() {
  [[ -e /sys/class/net/$ap || -e $run ]] || { echo "The hotspot is off."; return; }
  as_root root-down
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

choose_2ghz() {
  case ${1:-} in
    on) mkdir -p "$state"; touch "$only_2ghz"
      echo "From the next start on, this PC leaves 5 GHz while the hotspot runs, so its internet is slower then." ;;
    off) rm -f "$only_2ghz" ;;
    "") if [[ -e $only_2ghz ]]; then echo on; else echo off; fi ;;
    *) die "Usage: hotspot.sh 2.4ghz on | off" ;;
  esac
}

no_password() {
  case ${1:-} in
    on) cmp -s "$self" "$trusted" || pkexec "$self" root-remember || die "Nothing was changed."
      echo "The hotspot does not ask for your password any more." ;;
    off) [[ ! -e $trusted ]] || pkexec "$trusted" root-forget || die "Nothing was changed."
      echo "The hotspot asks for your password." ;;
    "") if [[ -e $trusted ]]; then echo on; else echo off; fi ;;
    *) die "Usage: hotspot.sh no-password on | off" ;;
  esac
}

case ${1:-} in
  root-*)
    umask 022; export LC_ALL=C PATH=/usr/sbin:/usr/bin:/sbin:/bin
    case $1 in
      root-up) shift; root_up "$@" ;;
      root-down) root_down ;;
      root-remember) root_remember ;;
      root-forget) root_forget ;;
      *) die "Wrong arguments." ;;
    esac ;;
  *) [[ $self != "$trusted" ]] || die "Use the script that this copy was made from."
    case ${1:-} in
      start) shift; start "$@" ;;
      2.4ghz) choose_2ghz "${2:-}" ;;
      no-password) no_password "${2:-}" ;;
      stop|status) "$1" ;;
      *) sed -n '2,19s/^# \{0,1\}//p' "$self"; exit 1 ;;
    esac ;;
esac
