#!/bin/bash
# Says which programs are missing, and how to install them. Another program's update can remove them.
# Usage: needs.sh program:package...     with Fedora's names for the packages
export PATH=$PATH:/usr/sbin:/sbin
programs=() packages=()
for need in "$@"; do
  command -v "${need%%:*}" > /dev/null && continue
  programs+=("${need%%:*}")
  [[ " ${packages[*]} " == *" ${need#*:} "* ]] || packages+=("${need#*:}")
done
(( ${#programs[@]} )) || exit 0
printf -v list '%s, ' "${programs[@]}"
echo "Missing on this PC: ${list%, }"
echo "On Fedora, install it with: sudo dnf install ${packages[*]}"
exit 1
