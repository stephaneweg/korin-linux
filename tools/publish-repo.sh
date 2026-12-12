#!/bin/bash
# Publie les paquets ($BUILD/debs, de make-debs.sh) et le catalogue dans le dépôt
# korin-linux-packages (dossier pi4/), à côté de ce dépôt-ci : pool/, dists/ signés,
# catalog.ini. Ne fait pas le commit (git du côté Windows : identifiants) :
#
#   tools/publish-repo.sh [/chemin/de/korin-linux-packages]
#   puis, dans korin-linux-packages : git add -A ; git commit ; git push
#
# Un paquet déjà publié à la même version doit être identique : apt prendrait un fichier
# changé sous la même version pour un fichier abîmé. Augmenter sa version
# (packages/versions.ini) avant de republier. Seule la dernière version reste dans pool/.
. "$(dirname "$0")/common.sh"
PKGREPO=$(cd "${1:-$REPO/../korin-linux-packages}" && pwd)
D="$PKGREPO/pi4"
export GNUPGHOME="${KORIN_KEY_HOME:-$HOME/.korin-linux-key}"
gpg --list-secret-keys "Korin Linux" >/dev/null 2>&1 || { echo "pas de clé : tools/make-key.sh" >&2; exit 1; }
ls "$BUILD"/debs/*.deb >/dev/null || { echo "pas de paquets : tools/make-debs.sh" >&2; exit 1; }

for deb in "$BUILD"/debs/*.deb; do
    name=$(dpkg-deb -f "$deb" Package)
    dir="$D/pool/main/${name:0:1}/$name"
    target="$dir/$(basename "$deb")"
    if [ -e "$target" ]; then
        if ! cmp -s "$deb" "$target"; then
            echo "$(basename "$deb") est déjà publié avec un autre contenu : augmenter sa version (packages/versions.ini)" >&2
            exit 1
        fi
        continue
    fi
    mkdir -p "$dir"
    rm -f "$dir"/*.deb
    cp "$deb" "$target"
    echo "publié : $(basename "$deb")"
done

# Index et Release, signés.
mkdir -p "$D/dists/trixie/main/binary-arm64"
(cd "$D" && apt-ftparchive --arch arm64 packages pool > dists/trixie/main/binary-arm64/Packages)
gzip -9nkf "$D/dists/trixie/main/binary-arm64/Packages"
apt-ftparchive \
    -o APT::FTPArchive::Release::Origin="Korin Linux" \
    -o APT::FTPArchive::Release::Label="Korin Linux" \
    -o APT::FTPArchive::Release::Suite=trixie \
    -o APT::FTPArchive::Release::Codename=trixie \
    -o APT::FTPArchive::Release::Architectures=arm64 \
    -o APT::FTPArchive::Release::Components=main \
    -o APT::FTPArchive::Release::Description="Korin Linux pour Raspberry Pi 4" \
    release "$D/dists/trixie" > "$D/dists/trixie/Release.new"
mv "$D/dists/trixie/Release.new" "$D/dists/trixie/Release"
rm -f "$D/dists/trixie/InRelease" "$D/dists/trixie/Release.gpg"
gpg --batch --yes --local-user "Korin Linux" --clearsign -o "$D/dists/trixie/InRelease" "$D/dists/trixie/Release"
gpg --batch --yes --local-user "Korin Linux" --armor --detach-sign -o "$D/dists/trixie/Release.gpg" "$D/dists/trixie/Release"

# Le catalogue : la même liste que celle de l'image (data/setup/packages.ini).
cp "$REPO/data/setup/packages.ini" "$D/catalog.ini"
cp "$REPO/rootfs/usr/share/keyrings/korin-linux.asc" "$PKGREPO/korin-linux.asc"
# La clé du dépôt de Raspberry Pi (paquet raspberrypi-archive-keyring 2025.1) : celle
# des premières images, liée en SHA-1, est refusée par sqv depuis le 1/2/2026.
cp "$REPO/rootfs/usr/share/keyrings/raspberrypi-archive.asc" "$PKGREPO/raspberrypi-archive.asc"
echo "dépôt prêt dans $D ; à commiter et pousser dans $PKGREPO"
