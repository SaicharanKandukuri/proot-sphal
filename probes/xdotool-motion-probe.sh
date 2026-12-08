#!/bin/sh
set -eu

id=$(xdotool search --onlyvisible --name glxgears | head -n 1)
[ -n "$id" ] || { echo 'No visible glxgears window' >&2; exit 1; }

i=0
while [ "$i" -lt 40 ]; do
    x=$((20 + (i % 8) * 42))
    y=$((60 + (i % 5) * 50))
    w=$((260 + (i % 3) * 75))
    h=$((240 + (i % 4) * 50))
    xdotool windowmove "$id" "$x" "$y"
    xdotool windowsize "$id" "$w" "$h"
    sleep 0.1
    i=$((i + 1))
done
echo "Completed 40 move-and-resize cycles for window $id"
