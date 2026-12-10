#!/bin/bash
# Construit Korin Linux de bout en bout (dans WSL ou sur un Linux x86-64) :
#   ./build.sh            noyau, programmes, système, image
#   ./build.sh kernel     une étape seulement (kernel, apps, rootfs, image)
#   ./build.sh nested     essaie la session dans une fenêtre (WSLg)
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
step="${1:-all}"

case "$step" in
    kernel) bash "$here/tools/build-kernel.sh" ;;
    apps)   sudo bash "$here/tools/build-apps.sh" ;;
    rootfs) sudo bash "$here/tools/build-rootfs.sh" ;;
    image)  sudo bash "$here/tools/build-image.sh" ;;
    nested) bash "$here/tools/try-nested.sh" ;;
    all)
        bash "$here/tools/build-kernel.sh"
        sudo bash "$here/tools/build-apps.sh"
        sudo bash "$here/tools/build-rootfs.sh"
        sudo bash "$here/tools/build-image.sh"
        ;;
    *) echo "étape inconnue : $step"; exit 1 ;;
esac
