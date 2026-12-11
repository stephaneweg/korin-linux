#!/bin/bash
# Compile les programmes Korin (barre, fond, thèmes) pour arm64, dans un petit
# système Debian Trixie arm64 de développement ($BUILD/devroot) qui tourne par
# qemu-user : mêmes bibliothèques que l'image, sans sysroot croisé à entretenir.
# Sortie : $BUILD/apps-out (arbre /usr à copier dans le rootfs).
. "$(dirname "$0")/common.sh"
need_root "$@"

DEVROOT="$BUILD/devroot"
DEVPKGS="build-essential,meson,ninja-build,pkg-config,libgtk-4-dev,libgtk4-layer-shell-dev,libwayland-dev,libwayland-bin,wayland-protocols,libnm-dev,libjson-glib-dev,wayfire-dev,libglm-dev,nlohmann-json3-dev"

if [ ! -x "$DEVROOT/usr/bin/meson" ]; then
    rm -rf "$DEVROOT"
    mmdebstrap --architectures=arm64 --variant=apt \
        --keyring=/usr/share/keyrings/debian-archive-keyring.gpg \
        --include="$DEVPKGS" "$SUITE" "$DEVROOT" "$MIRROR"
else
    # Un devroot plus ancien : on lui ajoute ce qui manque à la liste.
    cp /etc/resolv.conf "$DEVROOT/etc/resolv.conf"
    chroot "$DEVROOT" sh -c "apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq $(echo "$DEVPKGS" | tr , ' ')" >/dev/null
fi

# Les sources, copiées (le dépôt est sur NTFS) ; la construction reste dans le chroot.
rm -rf "$DEVROOT/src/korin" "$DEVROOT/out"
mkdir -p "$DEVROOT/src/korin"
cp -r "$REPO/meson.build" "$REPO/src" "$REPO/data" "$REPO/tools" "$DEVROOT/src/korin/"
# (les icônes de Korin OS : tools/korin-icons.py les installe en PNG)
mkdir -p "$DEVROOT/src/korin/srcs/tools/icons"
cp -r "$REPO/srcs/tools/icons/rendered" "$DEVROOT/src/korin/srcs/tools/icons/"

chroot "$DEVROOT" sh -c '
    set -e
    cd /src/korin
    meson setup /tmp/build --prefix=/usr --buildtype=release >/dev/null
    ninja -C /tmp/build
    DESTDIR=/out meson install -C /tmp/build >/dev/null
    rm -rf /tmp/build
'

rm -rf "$BUILD/apps-out"
mv "$DEVROOT/out" "$BUILD/apps-out"
# Les données viennent du dépôt sur NTFS, où tout paraît exécutable : 0644 hors des bin.
find "$BUILD/apps-out" -type f ! -path '*/bin/*' -exec chmod 0644 {} +
find "$BUILD/apps-out" -type f ! -path "*/share/icons/*" | sed "s|$BUILD/apps-out||"
ls "$BUILD"/apps-out/usr/lib/korin/applets/
file "$BUILD/apps-out/usr/bin/korin-bar"
ls "$BUILD"/apps-out/usr/lib/*/wayfire/libkorin-overview.so
