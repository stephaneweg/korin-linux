#!/bin/bash
# sync-korin-srcs.sh -- recopie de Korin OS dans srcs/ les sources des apps portées.
#
#   tools/sync-korin-srcs.sh [/chemin/de/KorinOS]      (par défaut ../KorinOS à côté de ce dépôt)
#
# srcs/ garde l'arborescence du dépôt de Korin OS (src/apps/<app>, src/kits, linux-ports...) : le Makefile de
# linux-ports et la recherche des données à l'exécution (korin_paths.cpp : <bin>/../..) marchent sans changement.
# Une correction de ces fichiers se fait dans Korin OS, puis ce script la rapporte ici : ne pas éditer srcs/
# à la main (sauf srcs/README.md).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
K=${1:-$here/../KorinOS}
K=$(cd "$K" && pwd)
S=$here/srcs
[ -f "$K/linux-ports/Makefile" ] || { echo "pas un dépôt de Korin OS : $K" >&2; exit 1; }

# Les chemins à reprendre, relatifs à la racine de Korin OS.
paths=(
    # la couche commune : UIKit sur GTK 4, AudioKit sur FluidSynth, chemins de Korin
    linux-ports/Makefile linux-ports/common linux-ports/arabesque linux-ports/koton linux-ports/gamelib
    linux-ports/packaging/make-rpms.py
    # les interfaces des kits (tools/kits/abi2c.py en fait les en-têtes C)
    tools/kits/abi2c.py
    # GlKit (OpenGL ES 3 pour l'app : linux-ports/common/glkit_egl.cpp le refait sur l'EGL du système)
    tools/mesa/armgl/armgl.h
    src/kits/uikit/include src/kits/uikit/uikit.abi src/kits/uikit/uikit.inc src/kits/uikit/kit.conf
    src/kits/audiokit/audiokit.abi src/kits/audiokit/audiokit.inc
    src/kits/netkit/netkit.abi src/kits/netkit/netkit.inc
    src/kits/archivekit/archivekit.abi src/kits/archivekit/archivekit.inc
    src/inc/armpi.inc src/inc/ws_ext.inc src/inc/syscalls.inc
    src/lib/keyvault/keyvault.h
    # Arabesque, Koton (et llm, l'aide de « Composer avec l'IA »), leurs données
    src/apps/arabesque src/apps/koton src/bin/llm src/apps/fmtracker/ins skel/sd0/res/lang
    # les émulateurs (NES, Game Boy, SNES, GBA) : leur cœur C++ et main.cpp, sur EmuKit (src/kits/emukit/emukit.c,
    # compilé dans libkorin-emukit.so par linux-ports : make emus)
    src/kits/emukit src/inc/pad.inc src/apps/nesemu src/apps/gbemu src/apps/snesemu src/apps/gbaemu src/apps/ndsemu src/apps/n3dsemu src/apps/gcemu src/apps/n64emu src/kits/gpukit
    # Game Library (le lanceur des émulateurs) : son main.cpp, sur UIKit des ports
    src/apps/gamelib src/inc/gamepad.h
    # Claude Code : le frontal egui (egui-korin : dépendance par chemin, même hors de Korin)
    src/apps/claudecode src/lib/egui-korin tools/claudecode/icon.py
    # les icônes de Korin (format ARIC)
    tools/icons/rendered
)

for p in "${paths[@]}"; do
    [ -e "$K/$p" ] || { echo "manque dans Korin OS : $p" >&2; exit 1; }
    mkdir -p "$S/$(dirname "$p")"
    if [ -d "$K/$p" ]; then
        rm -rf "${S:?}/$p"
        # (sans les binaires ni les dossiers de construction)
        (cd "$K" && git ls-files -z -- "$p" | tar --null -T - -cf -) | tar -xf - -C "$S"
    else
        cp "$K/$p" "$S/$p"
    fi
done
rev=$(git -C "$K" rev-parse --short HEAD)
echo "$rev" > "$S/KORIN_REVISION"
echo "srcs/ : Korin OS $rev"
