#!/usr/bin/env bash
# Builds testcard.rpx in the devkitPro container; nothing is installed on this PC.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
podman run --rm --network=none -v "$PWD:/src:Z" -w /src docker.io/devkitpro/devkitppc:latest bash -c '
  source /etc/profile.d/devkit-env.sh
  "$DEVKITPRO/portlibs/wiiu/bin/powerpc-eabi-cmake" -S . -B build && cmake --build build'
