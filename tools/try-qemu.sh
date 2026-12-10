#!/bin/bash
# Démarre l'image dans QEMU -M raspi4b, console série seulement.
# QEMU n'a ni GPU ni USB/PCIe pour le Pi 4 : ceci montre que le noyau, le dtb et
# le système démarrent, pas la session graphique (voir docs/CONCEPTION.md, « Essais »).
#   try-qemu.sh [secondes]   arrête QEMU après ce délai (défaut : 240) ; journal dans $BUILD/qemu.log
#   KORIN_QEMU_APPEND="…" ajoute des options à la ligne du noyau (ex. plymouth.enable=0).
. "$(dirname "$0")/common.sh"

secs="${1:-240}"
copy="$BUILD/qemu-sd.img"
cp --sparse=always "$IMAGE" "$copy"
# La carte SD émulée doit avoir une taille en puissance de deux.
size=$(stat -c %s "$copy"); p=1; while [ $p -lt "$size" ]; do p=$((p * 2)); done
truncate -s "$p" "$copy"

timeout "$secs" qemu-system-aarch64 -M raspi4b -m 2G -nographic \
    -kernel "$KERNEL_OUT/boot/kernel8.img" \
    -dtb "$KERNEL_OUT/boot/bcm2711-rpi-4-b.dtb" \
    -append "console=ttyAMA1,115200 console=ttyAMA0,115200 root=/dev/mmcblk1p2 rootfstype=ext4 rootwait plymouth.ignore-serial-consoles ${KORIN_QEMU_APPEND:-}" \
    -sd "$copy" > "$BUILD/qemu.log" 2>&1 || true
[ -n "${KORIN_QEMU_KEEP:-}" ] && echo "carte gardée : $copy" || rm -f "$copy"
tail -40 "$BUILD/qemu.log"
