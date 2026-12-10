#!/bin/bash
# Compile le noyau Korin pour le Raspberry Pi 4 (arm64, croisé depuis WSL).
# Sortie : $BUILD/kernel-out/{boot/kernel8.img, boot/*.dtb, boot/overlays/, lib/modules/}
. "$(dirname "$0")/common.sh"

if [ ! -d "$KERNEL_SRC/.git" ]; then
    git clone --depth 1 --branch "$KERNEL_BRANCH" "$KERNEL_REPO" "$KERNEL_SRC"
fi

cd "$KERNEL_SRC"
# LOCALVERSION vide : sans lui, un arbre git ajoute « + » à la version (6.18.y-korin+).
export ARCH=arm64 CROSS_COMPILE="$CROSS" LOCALVERSION=

make bcm2711_defconfig
scripts/kconfig/merge_config.sh -m .config "$REPO/config/kernel/korin.fragment"
make olddefconfig

# Vérifie que chaque réglage du fragment a été retenu (un nom faux ou une
# dépendance manquante le fait disparaître sans bruit).
missing=0
while IFS= read -r line; do
    case "$line" in
        CONFIG_*=*) want="$line" ;;
        "# CONFIG_"*" is not set") want="$line" ;;
        *) continue ;;
    esac
    name="${want#\# }"; name="${name%%[= ]*}"
    got="$(grep -E "^(# )?$name[= ]" .config || true)"
    if [ "$want" != "$got" ]; then
        # =m demandé mais =y retenu : acceptable.
        if [ "${want%=m}" != "$want" ] && [ "$got" = "${want%=m}=y" ]; then continue; fi
        # « not set » demandé et l'option n'existe pas : acceptable.
        if [ -z "$got" ] && [ "${want#\# }" != "$want" ]; then continue; fi
        echo "réglage non retenu : voulu « $want », obtenu « ${got:-absent} »"
        missing=1
    fi
done < "$REPO/config/kernel/korin.fragment"
[ "$missing" = 0 ] || echo "(avertissement : voir les réglages ci-dessus)"

make -j"$JOBS" Image modules dtbs

rm -rf "$KERNEL_OUT"
mkdir -p "$KERNEL_OUT/boot/overlays"
cp arch/arm64/boot/Image "$KERNEL_OUT/boot/kernel8.img"
cp arch/arm64/boot/dts/broadcom/bcm2711-rpi-4-b.dtb "$KERNEL_OUT/boot/"
cp arch/arm64/boot/dts/broadcom/bcm2711-rpi-400.dtb "$KERNEL_OUT/boot/" 2>/dev/null || true
cp arch/arm64/boot/dts/broadcom/bcm2711-rpi-cm4.dtb "$KERNEL_OUT/boot/" 2>/dev/null || true
cp arch/arm64/boot/dts/overlays/*.dtbo "$KERNEL_OUT/boot/overlays/"
# overlay_map.dtb : le firmware du Pi 4 y lit que vc4-kms-v3d devient vc4-kms-v3d-pi4
# (sans lui, pas de KMS, donc ni Plymouth ni Wayfire) ; hat_map.dtb pour les HAT.
cp arch/arm64/boot/dts/overlays/*.dtb "$KERNEL_OUT/boot/overlays/"
cp arch/arm64/boot/dts/overlays/README "$KERNEL_OUT/boot/overlays/" 2>/dev/null || true
make INSTALL_MOD_PATH="$KERNEL_OUT" INSTALL_MOD_STRIP=1 modules_install
rm -f "$KERNEL_OUT"/lib/modules/*/build "$KERNEL_OUT"/lib/modules/*/source

cp .config "$KERNEL_OUT/config"
echo "noyau : $(make -s kernelrelease)"
ls -la "$KERNEL_OUT/boot/kernel8.img" "$KERNEL_OUT/boot/overlays/vc4-kms-v3d.dtbo"
