#!/bin/bash
# Essaie l'assistant de premier démarrage À BLANC dans une fenêtre de WSLg
# (Wayfire imbriqué, x86) : rien n'est changé sur la machine.
#   try-setup.sh                 l'assistant, à manipuler
#   try-setup.sh shot N F.png    capture de l'étape N dans F.png
. "$(dirname "$0")/common.sh"

prefix="$BUILD/host-prefix"
rm -rf "$BUILD/host-build"
meson setup "$BUILD/host-build" "$REPO" --prefix="$prefix" >/dev/null
ninja -C "$BUILD/host-build" install >/dev/null

conf="$BUILD/host-setup-wayfire.ini"
sed -e "s|^wallpaper = .*|wallpaper = $prefix/bin/korin-wallpaper|" \
    -e "s|^setup = .*|setup = $prefix/bin/korin-setup|" \
    -e "s|^xkb_layout = .*|xkb_layout = us|" \
    "$REPO/rootfs/etc/korin/setup-wayfire.ini" > "$conf"
# (KORIN_SETUP_MODE=640x480 : l'écran du PocketTerm35)
printf '\n[output:WL-1]\nmode = %s\n' "${KORIN_SETUP_MODE:-1280x720}" >> "$conf"

export WLR_BACKENDS=wayland KORIN_SETUP_DRYRUN=1
export KORIN_SETUP_APPLY="$REPO/rootfs/usr/lib/korin/setup-apply"
export KORIN_SETUP_WAYFIRE_INI="$conf"
unset DISPLAY
if [ "${1:-}" = shot ]; then
    export KORIN_SETUP_PAGE="$2"
    sed -i "/^setup = /a shot = sh -c 'sleep 5; grim $3; pkill -x wayfire'" "$conf"
    timeout 40 wayfire -c "$conf" > "$BUILD/setup-nested.log" 2>&1 || true
    ls -la "$3"
else
    exec wayfire -c "$conf"
fi
