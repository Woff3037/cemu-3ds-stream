#!/bin/bash
# Runs a sound server of our own, with a silent output that Cemu plays to, and a microphone
# that Cemu records from. The microphone hears whatever is played to the silent output "mic".
# Usage: sound.sh folder-for-its-files     (then use PULSE_SERVER=unix:folder/native)
#
# Sunshine changes the default output while it streams. On the PC's normal
# sound server that would send everything to the 3DS and mute the PC.
set -uo pipefail
dir=$1
mkdir -p "$dir"
export PIPEWIRE_RUNTIME_DIR=$dir PULSE_RUNTIME_PATH=$dir XDG_STATE_HOME=$dir/state
unset PULSE_SERVER PIPEWIRE_REMOTE

pids=()
trap 'kill "${pids[@]}" 2>/dev/null; wait' EXIT
trap 'exit 0' TERM INT
wait_for() { for _ in {1..50}; do "$@" >/dev/null 2>&1 && return; sleep 0.1; done; echo "sound: no answer to: $*" >&2; exit 1; }

pipewire & pids+=($!)
wait_for test -S "$dir/pipewire-0"
# "policy" connects programs to outputs, but does not touch any hardware
wireplumber -p policy & pids+=($!)
pipewire-pulse & pids+=($!)
export PULSE_SERVER=unix:$dir/native
wait_for pactl info
pactl load-module module-null-sink sink_name=cemu sink_properties=device.description=Cemu >/dev/null
pactl load-module module-null-sink sink_name=mic rate=32000 channels=1 channel_map=mono \
  sink_properties=device.description=3DS >/dev/null
pactl load-module module-remap-source master=mic.monitor source_name=microphone channels=1 channel_map=mono \
  source_properties=device.description=3DS-microphone >/dev/null
wait_for pactl set-default-sink cemu
wait_for pactl set-default-source microphone
echo "sound: ready"
wait -n
echo "sound: stopped unexpectedly" >&2
