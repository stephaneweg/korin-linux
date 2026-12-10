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
    meson ninja-build pkg-config libgtk-4-dev libgtk4-layer-shell-dev libwayland-dev wayland-protocols
./build.sh            # noyau, programmes Korin, système Debian, image
```

L'image est `~/korin-build/korin-linux.img`. Écrivez-la avec Raspberry Pi Imager (« Use custom ») sur une
carte à part. Premier démarrage : la partition système s'agrandit à toute la carte, puis la session de
l'utilisateur `korin` (mot de passe `korin`, à changer avec `passwd`) s'ouvre toute seule.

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
