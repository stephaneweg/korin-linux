#!/bin/bash
# Construit le système Debian arm64 de Korin Linux dans $BUILD/rootfs.
# Demande : build-kernel.sh (modules) et build-apps.sh (programmes Korin) faits avant.
. "$(dirname "$0")/common.sh"
need_root "$@"

[ -d "$KERNEL_OUT/lib/modules" ] || { echo "noyau absent : lancer build-kernel.sh"; exit 1; }
[ -d "$BUILD/apps-out/usr" ] || { echo "programmes Korin absents : lancer build-apps.sh"; exit 1; }
ls "$BUILD"/debs/korin-*.deb >/dev/null 2>&1 || { echo "paquets des apps absents : lancer make-debs.sh"; exit 1; }

# Paquets, par famille (noms vérifiés dans Trixie le 10/12/2026).
PKGS=(
    # Base
    systemd-sysv udev dbus dbus-user-session libpam-systemd polkitd systemd-timesyncd
    sudo locales tzdata keyboard-configuration xkb-data
    console-setup ca-certificates less nano bash-completion man-db
    # Disques et premier démarrage (agrandissement de la partition)
    e2fsprogs dosfstools exfatprogs fdisk cloud-guest-utils zram-tools
    # Réseau, Wi-Fi, Bluetooth (BCM43455)
    network-manager wpasupplicant iw rfkill openssh-server wlr-randr firmware-brcm80211 bluez bluez-firmware
    # Son
    pipewire pipewire-pulse pipewire-alsa wireplumber alsa-utils
    # Graphique : Wayland, Wayfire, GTK4, Mesa (V3D)
    wayfire xwayland mesa-vulkan-drivers libgl1-mesa-dri libgtk-4-1 libgtk4-layer-shell0 libjson-glib-1.0-0
    plymouth greetd fonts-dejavu-core fonts-inter adwaita-icon-theme xdg-user-dirs xdg-desktop-portal-wlr
    # Premières applications
    gnome-console foot
    # Apps de Korin portées (srcs/) : son, réseau, coffre, export MP3 ; curl pour installer la CLI de Claude Code
    libfluidsynth3 fluid-soundfont-gm libssl3t64 libsecret-1-0 libmp3lame0 curl ca-certificates zenity xdg-utils
    # Logithèque : pkexec et l'agent qui demande le mot de passe
    pkexec mate-polkit
    # Notifications (mako ; notify-send pour les scripts)
    mako-notifier libnotify-bin
    # GPIO et bus
    gpiod i2c-tools
    # Impression (Réglages › Imprimantes) : CUPS, l'imprimante PDF, Avahi (trouver celles du réseau)
    cups cups-client printer-driver-cups-pdf avahi-daemon
)
INCLUDE="$(IFS=,; echo "${PKGS[*]}")"

# Images de l'écran de démarrage (Plymouth), dessinées ici (python3-pil de l'hôte).
python3 "$REPO/tools/make-plymouth-theme.py" "$BUILD/plymouth-korin"

# Un essai laissé monté dans l'ancien système (/dev, /proc, /run/wslg…) : rm -rf passerait
# à travers et viderait celui de l'hôte. On démonte, et on refuse s'il en reste.
# (esclave d'abord : un /dev partagé, comme celui de WSL, perdrait sinon ses propres montages)
grep -o " $ROOTFS/[^ ]*" /proc/mounts | sort -r -u | while read -r m; do
    mount --make-rslave "$m" 2>/dev/null
    umount -R "$m" 2>/dev/null
done
if grep -q " $ROOTFS/" /proc/mounts; then
    echo "des montages restent dans $ROOTFS : rien n'est effacé" >&2
    exit 1
fi
rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"

mmdebstrap \
    --architectures=arm64 \
    --variant=minbase \
    --components="main contrib non-free-firmware" \
    --keyring=/usr/share/keyrings/debian-archive-keyring.gpg \
    --include="$INCLUDE" \
    --customize-hook='bash "'"$REPO"'/tools/install-tree.sh" "'"$REPO"'/rootfs" "$1"' \
    --customize-hook='cp -a --no-preserve=ownership "'"$KERNEL_OUT"'/lib/modules" "$1/usr/lib/"' \
    --customize-hook='cp -a --no-preserve=ownership "'"$BUILD"'/apps-out/." "$1/"' \
    --customize-hook='mkdir -p "$1/tmp/debs" && cp "'"$BUILD"'"/debs/*.deb "$1/tmp/debs/" && chroot "$1" sh -c "apt-get install -y -q /tmp/debs/*.deb" && rm -rf "$1/tmp/debs"' \
    --customize-hook='chroot "$1" gtk-update-icon-cache -q -f /usr/share/icons/hicolor || true' \
    --customize-hook='mkdir -p "$1/usr/share/plymouth/themes" && cp -r "'"$BUILD"'/plymouth-korin" "$1/usr/share/plymouth/themes/korin"' \
    --customize-hook='chroot "$1" /usr/lib/korin/setup-rootfs' \
    --customize-hook='rm -f "$1/usr/lib/korin/setup-rootfs"' \
    --customize-hook='echo korin > "$1/etc/hostname"' \
    "$SUITE" "$ROOTFS" "$MIRROR"

du -sh "$ROOTFS"
