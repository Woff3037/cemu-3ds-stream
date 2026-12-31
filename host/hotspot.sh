#!/bin/bash
# Opens a Wi-Fi hotspot for the 3DS, while this PC stays on its own Wi-Fi.
# Usage: hotspot.sh start [FILE] | stop | status
#        hotspot.sh own-wifi both | 2.4ghz | off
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
# The hotspot is always on 2.4 GHz, as the 3DS has nothing else. "own-wifi" chooses what the
# PC's own Wi-Fi does while the hotspot runs, from the next start on. With "both", it stays
# where it is, also on 5 GHz. With "2.4ghz", it moves to 2.4 GHz, so that the card needs only
# one channel, but the internet is slower. With "off", the card only serves the 3DS, and
# neither the PC nor the 3DS has internet over Wi-Fi.
#
# NetworkManager cannot do this: it first puts every Wi-Fi interface in client
# mode, and most cards allow only one client. So this script runs the access
# point itself and tells NetworkManager to leave it alone.
set -euo pipefail
self=$(readlink -f "$0")
ap=cemu3ds0
# The app has these two built in (src/system/wifi_link.hpp). Each PC adds "-" and four
# characters to the name, so that two of them can be in the same room.
ssid=Cemu3DS
address=10.42.73.1
ports=(47984/tcp 47989/tcp 48010/tcp 47998-48000/udp 48002-48003/udp)
run=/run/cemu3ds
nm_conf=/run/NetworkManager/conf.d/cemu3ds.conf
# For "no-password on"
trusted=/usr/local/libexec/cemu-3ds-stream/hotspot.sh
rule=/etc/polkit-1/rules.d/49-cemu-3ds-stream.rules

die() { echo "$*" >&2; exit 1; }
channel_of() { iw dev "$1" info 2>/dev/null | awk '$1=="channel" {print $2}'; }

# Reads what "iw scan" says, and prints which of the channels 1, 6 and 11 has the least
# around it. $1 = a name to leave out
quietest() {
  awk -v own="$1" '
    function add(  c, d) {
      if (freq >= 2412 && freq <= 2472 && name != own && signal > -95)
        for (c = 1; c <= 11; c += 5) { d = (freq - 2407) / 5 - c; if (d > -5 && d < 5) sum[c] += signal + 95 }
      freq = 0; signal = -95; name = ""
    }
    /^BSS / { add() }
    $1 == "freq:" { freq = $2 + 0 }
    $1 == "signal:" { signal = $2 + 0 }
    $1 == "SSID:" { name = $2 }
    END { add(); best = 1; for (c = 6; c <= 11; c += 5) if (sum[c] < sum[best]) best = c; print best }'
}

# The 3DS only knows 2.4 GHz. Sharing the PC's own channel is fastest. If that is a 5 GHz
# one, the card switches between the two, so take the one with the least traffic.
pick_channel() {              # $1 = the PC's Wi-Fi interface, $2 = the hotspot's name
  local ch; ch=$(channel_of "$1")
  if [[ $ch =~ ^[0-9]+$ ]] && (( ch <= 11 )); then echo "$ch"; return; fi
  for _ in 1 2 3; do          # somebody else may be scanning
    # "passive" listens for longer, and hears weak ones better. That took 8 seconds once.
    timeout 12 iw dev "$1" scan freq 2412 2437 2462 passive >/dev/null 2>&1 && break
    # Without "abort", the card goes on, and would start the hotspot in the middle of it
    (( $? != 124 )) || { iw dev "$1" scan abort >/dev/null 2>&1 || true; sleep 1; break; }
    sleep 1
  done
  { iw dev "$1" scan dump 2>/dev/null || true; } | quietest "$2"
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

# What the PC's own Wi-Fi has to do meanwhile. $run/own remembers how it was: the mode, the
# interface, its connection ("-" for none) and that one's band. A restart of the PC undoes it, too.
change_own() {                # $1 = "both", "2.4ghz" or "off", $2 = the PC's Wi-Fi interface
  local id old=
  [[ $1 != both ]] || return 0
  if [[ ! -e $run/own ]]; then
    id=$(nmcli -g GENERAL.CON-UUID device show "$2") || return 0
    [[ -z $id ]] || old=$(nmcli -g 802-11-wireless.band connection show "$id")
    [[ $1 == off || -n $id && $old != bg ]] || return 0
    echo "$1 $2 ${id:--} $old" > "$run/own"
  elif [[ $1 == 2.4ghz ]]; then return; fi
  if [[ $1 == off ]]; then
    # Only disconnected, NetworkManager would go on looking for networks, which disturbs the stream
    nmcli device set "$2" managed no && ip link set "$2" up || die "The PC's own Wi-Fi did not go off."
    for _ in {1..30}; do [[ -n $(channel_of "$2") ]] || return 0; sleep 0.1; done
    iw dev "$2" disconnect 2>/dev/null || true
    return
  fi
  if nmcli connection modify --temporary "$id" 802-11-wireless.band bg &&
     nmcli -w 20 connection up "$id" ifname "$2" >/dev/null 2>&1 &&
     [[ $(channel_of "$2") =~ ^([1-9]|1[01])$ ]]; then return; fi
  restore_own
  echo "The PC's own Wi-Fi has no 2.4 GHz that fits, so the PC stays on 5 GHz." >&2
}

restore_own() {
  local mode wifi id old now
  read -r mode wifi id old 2>/dev/null < "$run/own" || return 0
  rm -f "$run/own"
  if [[ $mode == off ]]; then
    nmcli device set "$wifi" managed yes || return 0
    [[ $id != - ]] || return 0
    for _ in {1..20}; do      # it is not ready at once, and may also connect by itself
      now=$(nmcli -g GENERAL.CON-UUID device show "$wifi") || return 0
      if [[ -n $now ]] || nmcli -w 20 connection up "$id" ifname "$wifi" >/dev/null 2>&1; then return 0; fi
      sleep 0.5
    done
    return 0
  fi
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
  restore_own
  rm -f "$run"/{ap.conf,ap.log,ap.pid,dnsmasq.pid,follow.pid,leases,forwarding}
  [[ ! -d $run ]] || rmdir "$run"
}

root_up() {                   # $1 = the PC's Wi-Fi interface, $2 = as "own-wifi", $3 = name, $4 = file to follow
  local wifi=${1:-} name=${3:-} lock=${4:-} channel before= psk= mac own=
  read -r -t 5 -n 100 psk || true   # from the standard input, so that others cannot see it
  [[ $psk =~ ^[a-z0-9]{12}$ && ${2:-} =~ ^(both|2\.4ghz|off)$ && $name =~ ^$ssid(-[A-Z0-9]{4})?$ && $wifi =~ ^[A-Za-z0-9_][A-Za-z0-9_.-]*$ &&
     -e /sys/class/net/$wifi/phy80211 ]] || die "Wrong arguments."
  # Do not move the PC back and forth when the hotspot only restarts
  if [[ $(cat "$run/own" 2>/dev/null) == "$2 $wifi "* ]]; then own=$(< "$run/own"); rm -f "$run/own"; fi
  # After the PC slept, the hotspot is gone, and there is no time to look for a channel
  [[ -n $(channel_of "$ap") ]] || before=$(sed -n 's/^  frequency=//p' "$run/ap.conf" 2>/dev/null) || true
  root_down
  trap 'code=$?; (( code == 0 )) || root_down; exit $code' EXIT
  mkdir -m 755 "$run"
  [[ -z $own ]] || echo "$own" > "$run/own"
  change_own "$2" "$wifi"
  if [[ -n $before && -z $(channel_of "$wifi") ]]; then channel=$(( (before - 2407) / 5 ))
  else channel=$(pick_channel "$wifi" "$name"); fi

  mkdir -p "${nm_conf%/*}"
  printf '[device-cemu3ds]\nmatch-device=interface-name:%s\nmanaged=0\n' "$ap" > "$nm_conf"
  nmcli general reload conf

  # The card's own address, marked as "locally administered" to be different
  mac=$(< "/sys/class/net/$wifi/address")
  mac=$(printf '%02x%s' $(( 0x${mac%%:*} ^ 2 )) ":${mac#*:}")
  iw dev "$wifi" interface add "$ap" type __ap addr "$mac"

  # ap_scan=2 starts it at once. Otherwise it scans first, and that takes long while the PC
  # is on 5 GHz or looks for its own Wi-Fi.
  ( umask 077; cat > "$run/ap.conf" <<EOF
ap_scan=2
network={
  ssid="$name"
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
  for _ in {1..6}; do         # the card may be busy
    wpa_supplicant -B -D nl80211 -i "$ap" -c "$run/ap.conf" -P "$run/ap.pid" -f "$run/ap.log" >/dev/null ||
      { tail -n 5 "$run/ap.log" >&2; die "The access point did not start."; }
    for _ in {1..50}; do [[ -n $(channel_of "$ap") ]] && break 2; sleep 0.1; done
    stop_program "$run/ap.pid" wpa_supplicant
  done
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
# PCs from before 3.4.0 have a password, but no name of their own. They keep the old one.
name_file=$state/hotspot-name
name() { if [[ -s $name_file ]]; then cat "$name_file"; else echo "$ssid"; fi; }
own_file=$state/own-wifi
old_2ghz=$state/hotspot-2.4ghz   # 3.3.0 had this file for "2.4ghz"
own_mode() {
  local mode; mode=$(cat "$own_file" 2>/dev/null) || { [[ ! -e $old_2ghz ]] || mode=2.4ghz; }
  if [[ $mode =~ ^(2\.4ghz|off)$ ]]; then echo "$mode"; else echo both; fi
}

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
  local wifi file psk
  wifi=$(own_wifi); [[ -n $wifi ]] || die "No Wi-Fi card found."
  file=$(password_file)
  if [[ ! -s $file ]]; then
    # No look-alike characters: it has to be typed on the 3DS once.
    psk=$(LC_ALL=C tr -dc 'a-hjkmnp-z2-9' < <(head -c 1000 /dev/urandom))
    mkdir -p "${file%/*}"; ( umask 077; echo "${psk:0:12}" > "$file" )
    psk=$(LC_ALL=C tr -dc 'A-HJKMNP-Z2-9' < <(head -c 1000 /dev/urandom))
    echo "$ssid-${psk:0:4}" > "$name_file"
  fi
  [[ $(< "$file") =~ ^[a-z0-9]{12}$ ]] || die "The password file $file is damaged. Delete it and try again."
  [[ $(name) =~ ^$ssid(-[A-Z0-9]{4})?$ ]] || die "The file $name_file is damaged. Delete $file and try again."
  as_root root-up "$wifi" "$(own_mode)" "$(name)" "$@" < "$file" || die "The hotspot did not start."
  status
}

stop() {
  [[ -e /sys/class/net/$ap || -e $run ]] || { echo "The hotspot is off."; return; }
  as_root root-down
  echo "The hotspot is off."
}

status() {
  [[ -n $(channel_of "$ap") && -e $run/leases ]] || { echo "The hotspot is off."; return; }
  echo "Network:  $(name)"
  echo "Password: $(cat "$(password_file)")"
  echo "Channel:  $(channel_of "$ap")"
  echo "This PC:  $address"
  echo "Devices:  $(awk '{printf "%s ", $3}' "$run/leases")"
}

choose_own() {
  case ${1:-} in
    both|2.4ghz|off) mkdir -p "$state"; echo "$1" > "$own_file"; rm -f "$old_2ghz" ;;
    "") own_mode ;;
    *) die "Usage: hotspot.sh own-wifi both | 2.4ghz | off" ;;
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
      own-wifi) choose_own "${2:-}" ;;
      no-password) no_password "${2:-}" ;;
      stop|status) "$1" ;;
      *) sed -n '2,20s/^# \{0,1\}//p' "$self"; exit 1 ;;
    esac ;;
esac
