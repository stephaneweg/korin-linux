#!/bin/bash
# Crée (une fois) la clé qui signe les dépôts apt de Korin Linux, hors des dépôts :
# $KORIN_KEY_HOME (par défaut ~/.korin-linux-key), sans phrase secrète. La clé publique
# va dans korin-linux.asc (racine de korin-linux-packages) et dans l'image
# (rootfs/usr/share/keyrings/korin-linux.asc).
#
# La clé privée ne quitte pas ce dossier : la perdre oblige à changer la clé de chaque
# appareil installé ; à sauvegarder à part.
. "$(dirname "$0")/common.sh"
export GNUPGHOME="${KORIN_KEY_HOME:-$HOME/.korin-linux-key}"
mkdir -p "$GNUPGHOME"
chmod 700 "$GNUPGHOME"
if ! gpg --list-secret-keys "Korin Linux" >/dev/null 2>&1; then
    gpg --batch --pinentry-mode loopback --passphrase '' \
        --quick-generate-key "Korin Linux <korin-linux@users.noreply.github.com>" ed25519 sign never
fi
gpg --armor --export "Korin Linux" > "$REPO/rootfs/usr/share/keyrings/korin-linux.asc"
gpg --list-keys --keyid-format long "Korin Linux"
