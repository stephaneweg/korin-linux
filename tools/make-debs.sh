#!/bin/bash
# Fait les paquets .deb des apps de Korin (arbres de build-ports.sh et build-claudecode.sh) :
# korin-ports-common, korin-arabesque, korin-koton, les émulateurs (korin-nesemu, -gbemu, -snesemu,
# -gbaemu, -ndsemu, -n3dsemu, -gcemu, -n64emu), korin-gamelib, korin-claudecode, et korin-desktop
# (le bureau de build-apps.sh : barre, vue d'ensemble, Réglages, thèmes, greffon de Wayfire).
# Versions : packages/versions.ini ; descriptions et dépendances hors bibliothèques :
# packages/control.ini ; dépendances des programmes : leurs bibliothèques (ldd dans le
# devroot, le même Debian que l'image), rattachées à leur paquet par dpkg -S.
# Sortie : $BUILD/debs/<paquet>_<version>_arm64.deb
. "$(dirname "$0")/common.sh"
need_root "$@"

DEVROOT="$BUILD/devroot"
OUT="$BUILD/debs"
PUBLISHED="${KORIN_PACKAGES:-$REPO/../korin-linux-packages}/pi4"
# Reproductibles : mêmes fichiers, même .deb (dates ramenées au dernier changement de
# packages/versions.ini) ; publish-repo.sh refuse un .deb différent sous la même version.
SOURCE_DATE_EPOCH=$(git -c safe.directory='*' -C "$REPO" log -1 --format=%ct -- packages/versions.ini)
export SOURCE_DATE_EPOCH
rm -rf "$OUT"
mkdir -p "$OUT"

ini() { # ini FICHIER SECTION CLÉ
    sed -n "/^\[$2\]/,/^\[/{s/^$3 *= *//p}" "$1" | head -1
}

tree_of() {
    case "$1" in
        korin-claudecode) echo "$BUILD/claudecode-out" ;;
        korin-desktop) echo "$BUILD/apps-out" ;;
        *) echo "$BUILD/ports-out/$1" ;;
    esac
}

# Les paquets Debian des bibliothèques dont dépendent les programmes d'un arbre.
lib_depends() {
    local t="$DEVROOT/tmp/deb-scan"
    rm -rf "$t"
    cp -a "$1" "$t"
    # Seulement les bibliothèques que chaque programme demande lui-même (NEEDED), pas
    # toute la chaîne que montre ldd ; leur chemin par ldd, leur paquet par dpkg -S
    # (sans les lignes « diversion by… »).
    chroot "$DEVROOT" sh -c '
        find /tmp/deb-scan -type f -perm -u+x | while read -r f; do
            head -c 4 "$f" | grep -q ELF || continue
            map=$(ldd "$f")
            readelf -d "$f" | sed -n "s/.*Shared library: \[\(.*\)\]/\1/p" | while read -r so; do
                printf "%s\n" "$map" | sed -n "s/^[[:space:]]*$so => \(\/[^ ]*\).*/\1/p"
            done
        done | sort -u | while read -r lib; do
            { dpkg -S "$lib" 2>/dev/null || dpkg -S "$(readlink -f "$lib")" 2>/dev/null; } | grep -v "^diversion"
        done | cut -d: -f1 | sort -u' | tr '\n' ' '
    rm -rf "$t"
}

for pkg in korin-ports-common korin-arabesque korin-koton korin-nesemu korin-gbemu korin-snesemu korin-gbaemu korin-ndsemu korin-n3dsemu korin-gcemu korin-n64emu korin-gamelib korin-claudecode korin-desktop; do
    src=$(tree_of "$pkg")
    [ -d "$src" ] || { echo "$pkg : $src absent (build-ports.sh, build-claudecode.sh)" >&2; exit 1; }
    ver=$(ini "$REPO/packages/versions.ini" pi4 "$pkg")
    [ -n "$ver" ] || { echo "$pkg : pas de version dans packages/versions.ini" >&2; exit 1; }
    # Une version déjà publiée ne se refait pas (une nouvelle compilation donne d'autres
    # octets) : on reprend le .deb du dépôt. Changer le paquet = augmenter sa version.
    published="$PUBLISHED/pool/main/${pkg:0:1}/$pkg/${pkg}_${ver}_arm64.deb"
    if [ -f "$published" ]; then
        cp "$published" "$OUT/"
        echo "$pkg $ver : déjà publié, repris du dépôt"
        continue
    fi
    stage="$BUILD/deb-stage/$pkg"
    rm -rf "$stage"
    mkdir -p "$stage"
    cp -a "$src/." "$stage/"
    chown -R root:root "$stage"
    if [ "$pkg" = korin-desktop ]; then
        # (les en-têtes et .pc ne servent qu'à construire les ports)
        rm -rf "$stage/usr/include" "$stage"/usr/lib/*/pkgconfig "$stage/usr/lib/pkgconfig"
        # ni ce qu'un autre paquet de Korin installe déjà (les icônes des apps portées) :
        # dpkg refuserait deux paquets pour un même fichier
        for other in "$OUT"/*.deb; do
            dpkg-deb --fsys-tarfile "$other" | tar -t | grep -v '/$'
        done | sort -u | while read -r f; do
            if [ -e "$stage/$f" ] && [ ! -d "$stage/$f" ]; then rm -f "$stage/$f"; fi
        done
    fi

    deps=$(ini "$REPO/packages/control.ini" "$pkg" depends)
    for d in $(lib_depends "$stage"); do
        deps="${deps:+$deps, }$d"
    done
    # (korin-ports-common à la même version que l'app qui la demande)
    common_ver=$(ini "$REPO/packages/versions.ini" pi4 korin-ports-common)
    deps=$(echo "$deps" | sed "s/korin-ports-common/korin-ports-common (>= $common_ver)/")
    recs=$(ini "$REPO/packages/control.ini" "$pkg" recommends)
    size=$(du -sk "$stage" | cut -f1)

    mkdir -p "$stage/DEBIAN"
    # Des bibliothèques partagées : le cache de ldconfig à refaire après l'installation.
    if find "$stage" -name '*.so*' -path '*/lib/*' ! -path '*/wayfire/*' ! -path '*/applets/*' | grep -q .; then
        echo "activate-noawait ldconfig" > "$stage/DEBIAN/triggers"
    fi
    {
        echo "Package: $pkg"
        echo "Version: $ver"
        echo "Architecture: arm64"
        echo "Maintainer: Korin Linux <korin-linux@users.noreply.github.com>"
        echo "Section: $(ini "$REPO/packages/control.ini" "$pkg" section)"
        echo "Priority: optional"
        echo "Installed-Size: $size"
        [ -n "$deps" ] && echo "Depends: $deps"
        [ -n "$recs" ] && echo "Recommends: $recs"
        echo "Homepage: https://github.com/stephaneweg/korin-linux"
        echo "Description: $(ini "$REPO/packages/control.ini" "$pkg" summary)"
        ini "$REPO/packages/control.ini" "$pkg" description | fold -s -w 78 | sed 's/^/ /; s/ *$//'
    } > "$stage/DEBIAN/control"
    dpkg-deb --root-owner-group -Zxz --build "$stage" "$OUT/${pkg}_${ver}_arm64.deb" >/dev/null
    echo "$pkg $ver : $(du -h "$OUT/${pkg}_${ver}_arm64.deb" | cut -f1) ; Depends: $deps"
done
rm -rf "$BUILD/deb-stage"
