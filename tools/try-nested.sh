#!/bin/bash
# Essaie la session Korin dans une fenêtre de WSLg : Wayfire imbriqué (x86),
# la barre et le fond construits pour l'hôte. Capture d'écran avec grim si
# on passe « shot FICHIER.png » (la session s'arrête ensuite).
. "$(dirname "$0")/common.sh"

prefix="$BUILD/host-prefix"
rm -rf "$BUILD/host-build"
meson setup "$BUILD/host-build" "$REPO" --prefix="$prefix" >/dev/null
ninja -C "$BUILD/host-build" install >/dev/null

conf="$BUILD/host-wayfire.ini"
sed -e "s|^wallpaper = .*|wallpaper = $prefix/bin/korin-wallpaper|" \
    -e "s|^bar = .*|bar = $prefix/bin/korin-bar|" \
    -e "s|^portal = .*||" \
    -e "s|^xkb_layout = .*|xkb_layout = us|" \
    "$REPO/rootfs/etc/korin/wayfire.ini" > "$conf"
# Fenêtre de 1280x720 dans WSLg.
cat >> "$conf" <<EOF

[output:WL-1]
mode = 1280x720
EOF

export WLR_BACKENDS=wayland
unset DISPLAY
if [ "${1:-}" = shot ]; then
    out="$2"
    sed -i "/^bar = /a foot = foot\nshot = sh -c 'sleep 6; grim $out; pkill -x wayfire'" "$conf"
    timeout 40 wayfire -c "$conf" > "$BUILD/nested.log" 2>&1 || true
    ls -la "$out"
else
    exec wayfire -c "$conf"
fi
