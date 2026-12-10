# Réglages communs des scripts de construction (sourcé, pas exécuté).
# Les scripts tournent dans WSL ; tout ce qui est construit va sur l'ext4 de WSL,
# car le noyau a des noms qui ne diffèrent que par la casse et un rootfs veut
# de vrais propriétaires et nœuds de périphériques.

set -eu

REPO="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${KORIN_BUILD:-$HOME/korin-build}"

# Noyau de Raspberry Pi (branche par défaut du dépôt au 10/12/2026).
KERNEL_REPO="https://github.com/raspberrypi/linux.git"
KERNEL_BRANCH="rpi-6.18.y"
KERNEL_SRC="$BUILD/linux"
KERNEL_OUT="$BUILD/kernel-out"      # Image, dtb, overlays, modules
KERNEL_LOCALVERSION="-korin"

# Firmware de démarrage (start4.elf, fixup4.dat) : un tag fixe.
FIRMWARE_TAG="1.20260915"
FIRMWARE_URL="https://raw.githubusercontent.com/raspberrypi/firmware/$FIRMWARE_TAG/boot"
FIRMWARE_DIR="$BUILD/firmware-$FIRMWARE_TAG"

# Système Debian.
SUITE="trixie"
MIRROR="http://deb.debian.org/debian"
ROOTFS="$BUILD/rootfs"

# Image.
IMAGE="$BUILD/korin-linux.img"
# Partition de démarrage : le nécessaire (noyau ~25 Mo, firmware, dtb, overlays)
# et la place d'un noyau de mise à jour.
BOOT_SIZE_MB=128

CROSS="aarch64-linux-gnu-"
JOBS="$(nproc)"

need_root() {
    if [ "$(id -u)" != 0 ]; then
        exec sudo -E KORIN_BUILD="$BUILD" "$0" "$@"
    fi
}

mkdir -p "$BUILD"
