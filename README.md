# Korin Linux

Une distribution Linux pour le **Raspberry Pi 4**, à l'allure de [Korin OS](https://github.com/stephaneweg/KorinOS) :
Debian Trixie arm64, un noyau Raspberry Pi réduit à ce qui sert, Wayfire, et un bureau Korin écrit en C et GTK4
(barre de menus globale, vue d'ensemble sur la touche Super, thèmes Givre et Onyx Noir).

Choix et étapes : [docs/CONCEPTION.md](docs/CONCEPTION.md).

## Construire

Dans WSL (Ubuntu) ou sur un Linux x86-64. Le construit va dans `~/korin-build`, jamais dans le dépôt.

```sh
sudo apt install mmdebstrap debian-archive-keyring qemu-user-binfmt gcc-aarch64-linux-gnu \
    device-tree-compiler mtools dosfstools libssl-dev libncurses-dev bc bison flex kmod cpio rsync \
    meson ninja-build pkg-config libgtk-4-dev libgtk4-layer-shell-dev libwayland-dev wayland-protocols \
    libnm-dev python3-pil fonts-dejavu-core
./build.sh            # noyau, programmes Korin, système Debian, image
```

L'image est `~/korin-build/korin-linux.img` : une partition de démarrage FAT32 de 128 Mo et la partition
système ext4, sans swap. Écrivez-la avec Raspberry Pi Imager (« Use custom ») sur une carte à part, sans
les réglages personnalisés d'Imager (ils visent Raspberry Pi OS). Au premier démarrage, la partition système
s'agrandit à toute la carte, puis l'**assistant** demande la région, le clavier, le réseau, le compte et les
logiciels à installer, et redémarre sur la session de ce compte.

`./build.sh` (sans argument) ne fait pas l'essai : `tools/try-setup.sh` montre l'assistant à blanc dans WSLg,
`tools/try-qemu.sh` démarre l'image dans QEMU (console série seulement).

## Paquets et catalogue

Les apps de Korin (Arabesque, Koton, Claude Code) sont des paquets `.deb` du dépôt apt de Korin Linux,
[korin-linux-packages](https://github.com/stephaneweg/korin-linux-packages) (GitHub Pages, un dossier par
plateforme : `pi4/`, `x86_64/`). L'image les installe et connaît ce dépôt (`/etc/apt/sources.list.d/korin.sources`) :
`apt upgrade` les met à jour. L'assistant lit le catalogue en ligne (`pi4/catalog.ini`) quand le réseau répond,
sinon la copie de l'image ; c'est le même fichier, `data/setup/packages.ini`.

```sh
tools/make-key.sh                 # une fois : la clé de signature, dans ~/.korin-linux-key (à sauvegarder)
./build.sh debs                   # les .deb (versions : packages/versions.ini, à augmenter à chaque changement)
./build.sh publish                # dans ../korin-linux-packages/pi4 : pool, index signés, catalog.ini
cd ../korin-linux-packages && git add -A && git commit -m "…" && git push
```

## Mettre au point le bureau

`./build.sh nested` ouvre la session Korin dans une fenêtre (Wayfire imbriqué, sous WSLg), avec la barre
et le fond construits pour le PC : quelques secondes par essai.

## Le dépôt

| Dossier | Contenu |
|---|---|
| `src/` | le bureau Korin : `korin-bar` (barre de menus), `korin-wallpaper` (fond), `common/` (thème) |
| `data/themes/` | feuilles CSS des thèmes (jetons de Korin) |
| `rootfs/` | fichiers posés tels quels dans le système (`/etc`, `/usr/bin/korin-session`…) |
| `config/` | configuration du noyau (`kernel/korin.fragment`) et du démarrage (`boot/config.txt`) |
| `tools/` | scripts de construction |
