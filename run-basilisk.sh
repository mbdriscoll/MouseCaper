#!/usr/bin/env bash
# Launch Mouse Caper in Basilisk II via distrobox
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GAME_DISK="$SCRIPT_DIR/assets/MouseCaper.dsk"

ROM_FILE="${BASILISK_ROM:-$SCRIPT_DIR/assets/Quadra800.ROM}"
SYSTEM_DISK="${BASILISK_SYSTEM:-$SCRIPT_DIR/assets/System753.dsk}"

if [[ ! -f "$ROM_FILE" ]]; then
    echo "ERROR: ROM file not found at $ROM_FILE"
    exit 1
fi

if [[ ! -f "$SYSTEM_DISK" ]]; then
    echo "ERROR: Mac OS system disk not found at $SYSTEM_DISK"
    exit 1
fi

PREFS_FILE="$(mktemp /tmp/basilisk_prefs.XXXXXX)"
cat > "$PREFS_FILE" <<EOF
disk $SYSTEM_DISK
disk $GAME_DISK
rom $ROM_FILE
screen none
displaycolordepth 8
ramsize 16777216
modelid 14
cpu 4
fpu true
nocdrom true
nosound true
nogui true
frameskip 0
extfs $SCRIPT_DIR
udptunnel false
udpport 0
bootdrive 0
bootdriver 0
noclipconversion false
jit false
jitfpu false
jitdebug false
jitcachesize 0
jitlazyflush false
jitinline false
keyboardtype 0
keycodes false
mousewheelmode 1
mousewheellines 3
hotkey 0
scale_nearest true
scale_integer false
yearofs 0
dayofs 0
mag_rate 3
swap_opt_cmd false
ignoresegv false
sound_buffer 0
name_encoding 0
delay 0
init_grab false
idlewait false
EOF

distrobox enter basilisk-ubuntu -- env LIBGL_ALWAYS_SOFTWARE=1 SDL_RENDER_DRIVER=software SDL_VIDEODRIVER=x11 BasiliskII --config "$PREFS_FILE" >/dev/null 2>&1 &
disown
sleep 2
rm -f "$PREFS_FILE"
