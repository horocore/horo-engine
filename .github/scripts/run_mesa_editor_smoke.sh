#!/usr/bin/env bash
# Xvfb provides the display. Openbox acknowledges SDL's native fullscreen requests.
set -euo pipefail

if (($# == 0)); then
  echo 'Pass the Mesa Editor smoke executable and its arguments.' >&2
  exit 2
fi

openbox &
window_manager=$!
trap 'kill "$window_manager" 2>/dev/null || true' EXIT

for _ in {1..50}; do
  if LC_ALL=C xprop -root _NET_SUPPORTING_WM_CHECK | grep -Eq 'window id # 0x[1-9a-fA-F][0-9a-fA-F]*'; then
    "$@"
    exit 0
  fi
  kill -0 "$window_manager"
  sleep 0.1
done

echo 'Openbox did not publish its X11 window manager capability.' >&2
exit 1
