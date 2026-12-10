#!/bin/bash
# install-tree.sh SRC DEST : copie l'arbre SRC dans DEST (un rootfs) en root:root,
# 0644 pour les fichiers, 0755 pour les dossiers et pour les programmes
# (usr/bin, usr/sbin, usr/lib/korin, usr/libexec et les fichiers commençant par « #! »).
# Le dépôt est sur NTFS (/mnt/c) : ses droits et propriétaires n'ont pas de sens.
set -eu
src="$1"; dest="$2"
cd "$src"
find . -mindepth 1 | while IFS= read -r p; do
    p="${p#./}"
    if [ -d "$p" ]; then
        install -d -o root -g root -m 0755 "$dest/$p"
    else
        mode=0644
        case "$p" in
            usr/bin/*|usr/sbin/*|usr/lib/korin/*|usr/libexec/*) mode=0755 ;;
        esac
        if [ "$(head -c 2 "$p")" = "#!" ]; then mode=0755; fi
        install -D -o root -g root -m "$mode" "$p" "$dest/$p"
    fi
done
