#!/bin/bash
# Construit Korin Linux de bout en bout (dans WSL ou sur un Linux x86-64) :
#   ./build.sh            noyau, programmes, apps de Korin (srcs/), Claude Code, système, image
#   ./build.sh kernel     une étape seulement (kernel, apps, ports, claudecode, rootfs, image)
#   ./build.sh nested     essaie la session dans une fenêtre (WSLg)
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
step="${1:-all}"

case "$step" in
    kernel)     bash "$here/tools/build-kernel.sh" ;;
    apps)       sudo bash "$here/tools/build-apps.sh" ;;
    ports)      sudo bash "$here/tools/build-ports.sh" ;;
    claudecode) bash "$here/tools/build-claudecode.sh" ;;
    debs)       sudo bash "$here/tools/make-debs.sh" ;;
    publish)    bash "$here/tools/publish-repo.sh" ;;
    rootfs)     sudo bash "$here/tools/build-rootfs.sh" ;;
    image)      sudo bash "$here/tools/build-image.sh" ;;
    nested)     bash "$here/tools/try-nested.sh" ;;
    all)
        bash "$here/tools/build-kernel.sh"
        sudo bash "$here/tools/build-apps.sh"
        sudo bash "$here/tools/build-ports.sh"
        bash "$here/tools/build-claudecode.sh"
        sudo bash "$here/tools/make-debs.sh"
        sudo bash "$here/tools/build-rootfs.sh"
        sudo bash "$here/tools/build-image.sh"
        ;;
    *) echo "étape inconnue : $step"; exit 1 ;;
esac
