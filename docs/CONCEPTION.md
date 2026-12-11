# Korin Linux — conception

Korin Linux est une distribution Linux pour le Raspberry Pi 4 qui reprend l'allure et les usages de
Korin OS (bureau Elegant) : barre de menus globale, vue d'ensemble sur la touche Super, thèmes Korin.
Choix fixés le 10/12/2026.

## Base

| Sujet | Choix |
|---|---|
| Système | Debian Trixie arm64, construite par `mmdebstrap` dans WSL |
| Dépôts | Debian (`main contrib non-free-firmware`) ; plus tard `archive.raspberrypi.com` épinglé pour Chromium, `libwidevinecdm0` et le firmware |
| Noyau | `raspberrypi/linux` (branche `rpi-6.18.y`), compilé par nous, réduit (`config/kernel/korin.fragment`) |
| Firmware | `start4.elf`/`fixup4.dat` d'un tag fixe de `raspberrypi/firmware` (pas le paquet Debian `raspi-firmware`, qui réécrit `config.txt`) |
| Mémoire visée | Pi 4 de 2 Go, avec zram |
| Construction | Dépôt sur Windows, construction dans WSL ; tout le construit dans `~/korin-build` (ext4 de WSL) |

Pilotes gardés : Ethernet, Wi-Fi et Bluetooth (BCM43455), son (HDMI, jack, USB, HAT I2S), vidéo KMS VC4 et
GPU V3D, écran DSI, caméra CSI, GPIO, I2C, SPI, UART, périphériques USB, ext4, FAT, exFAT, NTFS.

## Bureau

| Pièce | Choix |
|---|---|
| Compositeur | Wayfire (Wayland, wlroots) ; un compositeur wlroots maison reste possible si Wayfire déçoit |
| Barre de menus | `korin-bar`, C + GTK4 + gtk4-layer-shell : bouton « Korin », menus de l'app active, horloge, zone de notification |
| Vue d'ensemble | Plugin Wayfire en C++ (miniatures vivantes, bureaux virtuels) + dash et lanceur en GTK4, sur Super |
| Thème | Jetons de couleurs de Korin (Givre, Onyx Noir…) traduits en CSS GTK4 |
| Fenêtres | Le style « plat » de Korin (barre de titre de 28 px, boutons 24 × 20, fermer rouge au survol, coins de 8 px) : `data/themes/windows.css` pour GTK3 et GTK4, le terminal (GNOME Console, GTK4) suit le même `gtk.css` ; un plugin de décoration Wayfire le donnera aux autres |
| Connexion | greetd ; au premier démarrage l'assistant, puis la session de l'utilisateur (ouverte seule s'il l'a choisi) ; écran de connexion GTK4 et Plymouth plus tard |

### Premier démarrage

L'image n'a aucun compte. `korin-firstboot` agrandit `/` à toute la carte (pas de swap : seulement zram, en
mémoire), puis greetd lance l'**assistant** `korin-setup` (C + GTK4), en root, dans une session Wayfire à lui
sans raccourcis (`/usr/lib/korin/setup-session`, `/etc/korin/setup-wayfire.ini`) :

| Étape | Quoi |
|---|---|
| Bienvenue | |
| Région | le pays propose la langue, le fuseau (de `zone1970.tab`) et le clavier ; il règle le pays du Wi-Fi |
| Clavier | disposition et variante de xkb, appliquées aussitôt (l'assistant réécrit la configuration de sa session, que Wayfire relit) |
| Réseau | état du câble, réseaux Wi-Fi par NetworkManager (libnm) ; connexion gardée pour tout le système |
| Utilisateur | nom, identifiant, mot de passe (sudo), ouverture de session automatique |
| Logiciels | les choix de `data/setup/packages.ini`, installés par apt depuis Internet |
| Terminer | résumé, puis `setup-apply` et le redémarrage |

`/usr/lib/korin/setup-apply` fait tout ce qui change la machine, à partir d'un fichier de réponses (le mot de
passe arrive sur son entrée) : langue, fuseau, `/etc/default/keyboard`, pays du Wi-Fi dans `cmdline.txt`,
compte, logiciels (un échec ne bloque pas), puis, en dernier, la configuration finale de greetd. Rejouable :
une coupure en route ramène l'assistant. `KORIN_SETUP_DRYRUN=1` le fait à blanc (`tools/try-setup.sh`).

### Menus globaux

La barre montre les menus de l'application active quand elle les publie par D-Bus (`org.gtk.Menus` des
applications GTK, `com.canonical.dbusmenu`). Les autres (Chromium, Firefox…) gardent leur menu dans leur
fenêtre ; la barre affiche alors seulement leur nom. Le nom et l'identité de la fenêtre active viennent du
protocole `wlr-foreign-toplevel-management` (plugin `foreign-toplevel` de Wayfire).

Fait (11/12/2026) pour les apps de Korin OS portées : elles publient les menus de leur fenêtre active sous le nom
`org.korin.Menus.<app-id>` (sanitisé : lettres, chiffres, `_`), chemin `/org/korin/Menus` (`org.gtk.Menus` et
`org.gtk.Actions`, actions du groupe `k`) ; la barre guette ce nom pour l'app active et montre ses menus après son nom.
Les apps ne le font que si `org.korin.Bar` est sur le bus (sinon les menus restent dans leur fenêtre).

## Applications

- Réglages Korin (GTK4) : réseau, Wi-Fi, Bluetooth, son, écran, thème, bureaux, GPIO.
- Applications Debian légères en GTK, au thème Korin ; outils de développement (gcc, git, python).
- Chromium avec Widevine (Netflix…). Les webapps sont des fenêtres `chromium --app` avec leur propre profil,
  leur icône et leur fichier `.desktop`, créées par un outil Korin.

## Applications de Korin OS portées

Demandées le 10/12/2026. Korin OS a déjà une couche de portage Linux, `linux-ports/` de son dépôt : UIKit sur
GTK4 (`common/uikit_gtk.cpp`), AudioKit sur FluidSynth, chemins `HOME:/` vers `~/Korin`, GL par EGL. Les apps y
compilent leurs sources de `src/apps/<app>` sans changement (`-Dmain=kport_app_main` et un `linux_main.cpp`).
Elle est construite et essayée sur Fedora x86-64 seulement. Korin Linux la reprend : **les apps portées vont
dans ce dépôt, dans `srcs/`** (choix de l'utilisateur, 10/12/2026). `srcs/` garde l'arborescence de Korin OS
(`srcs/linux-ports/common`, `srcs/src/apps/<app>`, `srcs/src/kits`…) : le Makefile de `linux-ports` et la recherche
des données (`<bin>/../..`) marchent sans changement. `tools/sync-korin-srcs.sh` la remet à jour depuis Korin OS
(révision dans `srcs/KORIN_REVISION`) : on corrige dans Korin OS, pas dans `srcs/`. `tools/build-ports.sh` compile
pour arm64 dans le devroot, `tools/install-ports.py` range sous `/opt/korin` (lanceurs, `.desktop` au nom de
l'app-id, icônes de Korin) ; plus tard en paquets `.deb`. Les apps C++ restent sur cette couche GTK,
les apps Rust gardent egui (eframe natif).

| Lot | Apps | Langage, toolkit | Ce qui existe | Ce qui manque |
|---|---|---|---|---|
| A | Arabesque, Koton | C++, UIKit | **fait (10/12)** : arm64 dans l'image ; `--render` d'Arabesque identique au x86 | essai à l'écran sur le Pi, paquets `.deb` |
| A | Claude Code (l'app Korin) | Rust, egui | **fait (10/12)** : `tools/build-claudecode.sh` (Rust croisé, glibc du devroot) ; le lanceur installe la CLI officielle au premier usage | essai à l'écran sur le Pi, paquet `.deb` |
| B | Cortex | Rust, egui | hôte de bureau (feature `desktop`, eframe + rfd) | paquet |
| C | Letters, Sheet, Base, Slides, Cardfile | C++, UIKit | rien | DocumentKit, PrinterKit, ArchiveKit (et DbKit pour Base) sous Linux ; une dizaine de fonctions `ui_*` par app |
| C | Paint | C++, UIKit | rien | PrinterKit, quelques `ui_*` |
| D | Tetris, Invaders, Game Library | C++, UIKit (cadre de jeu `game*.h`) | rien | peu : Tetris et Invaders n'utilisent que ce que la couche GTK offre déjà |
| D | Parking Jam | Godot 4 | projet Godot | export Linux arm64 (Godot le fait seul) |
| E | Lecteur multimédia (celui d'Onyx : audio, vidéo, MIDI, FM) | C++, UIKit | rien | MediaKit sous Linux (FFmpeg/libvpx/dav1d de Debian), MIDI et FM de AudioKit |
| E | Émulateurs (NES, GB, GBA, SNES, N64, NDS, 3DS, GC), Game Library | C++, EmuKit | bancs d'essai x86-64 sans écran | EmuKit compilé sur la couche GTK (il repose sur UIKit, AudioKit, AppKit) ; GpuKit/GLES pour N64 et GC |

| F | Fichiers (`src/apps/files`), Gestionnaire de tâches (`src/apps/taskman`) | C, C++ ; UIKit | rien | ce qui parle au système de Korin (volumes, montages, processus) réécrit pour Linux : GIO pour les volumes, `/proc` et signaux pour les tâches ; Fichiers remplacera alors Nautilus |
| F | Windows 3.x (Win16, `src/apps/win16`) | C/C++, UIKit ; processeur 286/386 de MAME en C | marche sur Korin, sur le PC et sur le Pi | le dessin passe par UIKit, donc par la couche GTK ; ce qui touche au système de Korin (fichiers, lecteurs) à relier à Linux |
| G | Google Drive dans `~/Google Drive` | — | Korin : `gdrivefs` et `oauthd`, application Google « Korin » (application de bureau) | **rclone** (`rclone mount`, Drive v3, lecture en flux et cache VFS) avec l'identifiant d'application de Korin ; connexion OAuth dans le navigateur (boucle locale 127.0.0.1) ; un service systemd de l'utilisateur monte le dossier à l'ouverture de session ; une case dans Réglages, plus tard dans l'assistant |

Ordre : A (déjà portés), puis B, D, C, E, F, G.

L'identifiant et le secret de l'application Google de Korin ne sont pas dans le dépôt de Korin OS (marques
`@GOOGLE_CLIENT_ID@`, remplies à la construction depuis l'environnement, docs/OAUTH.md) : la construction de
Korin Linux les prendra de même dans `GOOGLE_CLIENT_ID` et `GOOGLE_CLIENT_SECRET`. L'application non vérifiée est
limitée à 100 utilisateurs (avertissement de Google à la connexion). Un kit qui manque sous Linux s'écrit une fois dans `linux-ports/common`
et sert à toutes les apps qui l'appellent.

## Version x86-64

Korin Linux aura aussi une version PC x86-64. Les scripts gardent donc l'architecture en paramètre
(noyau, devroot, paquets) ; ce qui est propre au Pi (firmware, `config.txt`, dtb, noyau Raspberry Pi) reste
isolé.

## Mises à jour

Paquets `korin-*` (shell, thème, Réglages, noyau) signés, publiés dans un dépôt apt sur GitHub Pages.

## Étapes

1. **Image amorçable + session** : noyau réduit, système Debian, Wayfire, `korin-bar`, thème Korin, assistant de
   premier démarrage, image SD.
2. Vue d'ensemble (plugin Wayfire, dash, lanceur).
   - *Phase 1, faite (11/12/2026)* : `korin-overview` (GTK4, layer-shell, IPC de Wayfire) ; l'exposé des
     fenêtres par le greffon `scale` de Wayfire, un voile, une rangée de pilules des bureaux, le dash (épinglées
     et ouvertes, menu contextuel), la grille des applications ; la barre passe au foncé pendant la vue (action
     « open » d'org.korin.Overview sur le bus) ; Ctrl+Alt+Gauche / Droite changent de bureau (`vswitch`, 260 ms).
     Les boutons de la vue agissent à l'appui ; le dash n'est refait que si son contenu change (des boutons
     refaits pendant la vue restaient sans taille sous Wayfire 0.9 et ne recevaient plus les clics).
   - *Phase 2, faite (11/12/2026)* : le greffon `korin-overview` pour Wayfire 0.9 (`src/wayfire-korin`, C++,
     construit seulement contre 0.9) fait le carrousel des bureaux de Korin OS : chaque bureau rendu dans une
     texture par un flux qui ne prend que le fond d'écran et les fenêtres (ni barre ni dash dans les
     miniatures), le bureau du milieu à 62 % de l'écran, les voisins assombris sur les côtés, le fond d'écran
     assombri derrière ; ouverture 280 ms (le bureau courant se réduit à sa place), défilement 260 ms (molette,
     flèches, clic ou glissé sur un voisin), fermeture 240 ms ; un clic sur le bureau du milieu l'active (sur
     une fenêtre : la ramène devant), Échap revient au bureau de départ. Posé dans la couche du haut derrière
     la barre ; la saisie est prise sous cette couche (la barre, le dash et la grille répondent). IPC :
     `korin-overview/toggle|open|close|apps|state` (et `snapshot`, pour les essais). korin-overview (GTK)
     s'en sert quand il est chargé, sinon scale.
   - *À faire* : l'exposé des fenêtres dans chaque bureau (transformations 2D des vues), coins arrondis et
     fond flouté des miniatures, glisser une fenêtre d'un bureau à l'autre, essai sur le Pi.
   - *Banc d'essai de Wayfire 0.9* : le chroot Trixie amd64 démarré dans QEMU/KVM (racine en 9p, carte
     virtio-vga-gl, `-display egl-headless`) : Wayfire y dessine vraiment (virgl), grim et la capture du
     greffon fonctionnent. Le mode headless sans GPU ne dessine pas (pas de tampons).
3. Menus globaux dans la barre, zone de notification.
4. Réglages Korin.
5. Chromium + Widevine, webapps.
6. Écran de connexion, Plymouth, dépôt apt, réduction poussée du noyau.

## Essais

- QEMU `-M raspi4b` n'a ni GPU ni USB/PCIe : il montre seulement le noyau et le dtb qui démarrent sur la
  console série.
- La session Wayfire s'essaie sur QEMU `-M virt` avec virtio-gpu (noyau Debian générique, donc sans tester
  notre noyau), ou sur un vrai Pi 4.
- `korin-bar` se met au point dans WSL : Wayfire imbriqué dans la fenêtre WSLg, en x86.
- L'image se grave avec Raspberry Pi Imager sur une carte dédiée, **jamais sur la carte de Korin OS**.
