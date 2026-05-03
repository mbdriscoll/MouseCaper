#!/bin/bash
# Rebuild Mouse Caper, restage the disk, restart Basilisk II.
# Run from inside the `apple` distrobox.
set -e
ROOT=/home/mbd/apple
cd "$ROOT/mousecaper/build"
make -j
cp MouseCaper.dsk "$ROOT/assets/MouseCaper.dsk"
pkill -9 BasiliskII 2>/dev/null || true
sleep 1
LIBGL_ALWAYS_SOFTWARE=1 SDL_RENDER_DRIVER=software SDL_VIDEODRIVER=x11 BasiliskII >/dev/null 2>&1 &
disown
echo "rebuilt + relaunched"
