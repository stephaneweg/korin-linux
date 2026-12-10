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
| Barre de menus | `korin-bar`, C + GTK4 + gtk4-layer-shell : bouton « Korin Linux », menus de l'app active, horloge, zone de notification |
| Vue d'ensemble | Plugin Wayfire en C++ (miniatures vivantes, bureaux virtuels) + dash et lanceur en GTK4, sur Super |
| Thème | Jetons de couleurs de Korin (Givre, Onyx Noir…) traduits en CSS GTK4 |
| Connexion | greetd ; écran de connexion GTK4 aux couleurs de Korin et Plymouth plus tard (étape 1 : connexion automatique) |

### Menus globaux

La barre montre les menus de l'application active quand elle les publie par D-Bus (`org.gtk.Menus` des
applications GTK, `com.canonical.dbusmenu`). Les autres (Chromium, Firefox…) gardent leur menu dans leur
fenêtre ; la barre affiche alors seulement leur nom. Le nom et l'identité de la fenêtre active viennent du
protocole `wlr-foreign-toplevel-management` (plugin `foreign-toplevel` de Wayfire).

## Applications

- Réglages Korin (GTK4) : réseau, Wi-Fi, Bluetooth, son, écran, thème, bureaux, GPIO.
- Applications Debian légères en GTK, au thème Korin ; outils de développement (gcc, git, python).
- Chromium avec Widevine (Netflix…). Les webapps sont des fenêtres `chromium --app` avec leur propre profil,
  leur icône et leur fichier `.desktop`, créées par un outil Korin.

## Mises à jour

Paquets `korin-*` (shell, thème, Réglages, noyau) signés, publiés dans un dépôt apt sur GitHub Pages.

## Étapes

1. **Image amorçable + session** : noyau réduit, système Debian, Wayfire, `korin-bar`, thème Korin, image SD.
2. Vue d'ensemble (plugin Wayfire, dash, lanceur).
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
