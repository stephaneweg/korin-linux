#!/bin/bash
# Compile les apps de Korin OS portées (srcs/ : Arabesque, Koton et ses greffons, llm, les émulateurs et
# libkorin-emukit) pour arm64, dans le
# devroot de build-apps.sh (Debian Trixie arm64 par qemu-user : les bibliothèques de l'image), puis les range
# comme sous Korin (/opt/korin, lanceurs /usr/bin, entrées .desktop, icônes) avec install-ports.py.
# Sortie : $BUILD/ports-out (arbre à copier dans le rootfs).
. "$(dirname "$0")/common.sh"
need_root "$@"

DEVROOT="$BUILD/devroot"
PORTPKGS="g++ make python3 pkg-config libgtk-4-dev libfluidsynth-dev libssl-dev libsecret-1-dev libwayland-dev libwayland-bin libegl-dev libgles-dev libzstd-dev"
[ -x "$DEVROOT/usr/bin/meson" ] || { echo "devroot absent : lancez d'abord tools/build-apps.sh" >&2; exit 1; }
cp /etc/resolv.conf "$DEVROOT/etc/resolv.conf"
chroot "$DEVROOT" sh -c "apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq $PORTPKGS" >/dev/null

# Les sources copiées hors de NTFS ; build/ (les objets) est gardé d'une fois sur l'autre dans le devroot.
mkdir -p "$DEVROOT/src/ports"
rsync -a --delete --exclude /linux-ports/build --exclude /linux-ports/bin "$REPO/srcs/" "$DEVROOT/src/ports/"

# libkorin-gamepad et libkorin-theme (build-apps.sh) : les émulateurs lisent les manettes par la première, avec
# les réglages de Réglages › Manette (pkg-config korin-gamepad : sinon, le clavier seul) ; les apps portées prennent
# le thème du bureau par la seconde (pkg-config korin-theme : sinon, le style de GTK)
[ -d "$BUILD/apps-out/usr" ] || { echo "apps-out absent : lancez d'abord tools/build-apps.sh" >&2; exit 1; }
(cd "$BUILD/apps-out" && find usr -name 'libkorin-gamepad*' -o -name 'korin-gamepad.pc' -o -name 'libkorin-theme*' -o -name 'korin-theme.pc' -o -path '*/include/korin/*' |
    tar -cf - -T -) | tar -xf - -C "$DEVROOT"

jobs=$(nproc)
chroot "$DEVROOT" sh -c "
    set -e
    cd /src/ports/linux-ports
    plugins=\$(for p in ../src/apps/koton/plugins/*/; do n=\$(basename \$p); echo bin/koton-plugins/\$n/main bin/koton-plugins/\$n/plugin.json; done)
    make -j$jobs bin/arabesque bin/koton bin/llm \$plugins
    make -j$jobs emus
"
python3 -I "$REPO/tools/install-ports.py" "$DEVROOT/src/ports" "$BUILD/ports-out"
file "$BUILD/ports-out/korin-koton/opt/korin/linux-ports/bin/koton"
