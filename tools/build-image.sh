#!/bin/bash
# Assemble l'image de carte SD de Korin Linux, sans périphérique loop :
# une partition FAT (firmware, noyau, dtb) et une partition ext4 (le système),
# faites à part puis posées dans l'image.
# Demande : build-kernel.sh et build-rootfs.sh faits avant.
. "$(dirname "$0")/common.sh"
need_root "$@"

DISK_ID="4b6f7269"                 # « Kori » : identifiant MBR, donc PARTUUID 4b6f7269-02
START_SECTOR=8192                  # 4 Mio
work="$BUILD/image-work"
rm -rf "$work"; mkdir -p "$work/boot"

# --- Firmware de démarrage (tag fixe) -------------------------------------
mkdir -p "$FIRMWARE_DIR"
for f in start4.elf fixup4.dat LICENCE.broadcom; do
    [ -s "$FIRMWARE_DIR/$f" ] || curl -sfL -o "$FIRMWARE_DIR/$f" "$FIRMWARE_URL/$f"
done

# --- Partition de démarrage -----------------------------------------------
cp "$FIRMWARE_DIR"/* "$work/boot/"
cp -r "$KERNEL_OUT/boot/." "$work/boot/"
cp "$REPO/config/boot/config.txt" "$work/boot/"
# Les overlays d'autres fabricants (le tactile du PocketTerm de Waveshare…).
cp "$REPO"/config/boot/overlays/*.dtbo "$work/boot/overlays/"
# Démarrage silencieux : les messages vont à la console série et à tty3 (la dernière
# console= devient /dev/console) ; l'écran ne montre que Plymouth, sans framboises.
echo "console=serial0,115200 console=tty3 root=PARTUUID=$DISK_ID-02 rootfstype=ext4 rootwait fsck.repair=yes quiet splash loglevel=0 systemd.show_status=false udev.log_level=0 vt.global_cursor_default=0 logo.nologo plymouth.ignore-serial-consoles" \
    > "$work/boot/cmdline.txt"

boot_img="$work/boot.img"
rm -f "$boot_img"
mkfs.vfat -n KORINBOOT -F 32 -C "$boot_img" $((BOOT_SIZE_MB * 1024)) >/dev/null
MTOOLS_SKIP_CHECK=1 mcopy -s -i "$boot_img" "$work/boot/"* ::/

# --- Partition système ----------------------------------------------------
mkdir -p "$ROOTFS/boot/firmware"
used_mb=$(du -sm "$ROOTFS" | cut -f1)
# Juste un peu de marge : la partition s'agrandit à toute la carte au premier démarrage.
root_mb=$((used_mb * 11 / 10 + 300))
root_img="$work/root.img"
rm -f "$root_img"
mkfs.ext4 -q -L korin-root -d "$ROOTFS" "$root_img" "${root_mb}M"

# --- L'image --------------------------------------------------------------
boot_sectors=$((BOOT_SIZE_MB * 2048))
root_sectors=$((root_mb * 2048))
total_sectors=$((START_SECTOR + boot_sectors + root_sectors))
rm -f "$IMAGE"
truncate -s $((total_sectors * 512)) "$IMAGE"
sfdisk -q "$IMAGE" <<EOF
label: dos
label-id: 0x$DISK_ID
start=$START_SECTOR, size=$boot_sectors, type=c, bootable
start=$((START_SECTOR + boot_sectors)), size=$root_sectors, type=83
EOF
dd if="$boot_img" of="$IMAGE" bs=4M seek=$((START_SECTOR * 512)) oflag=seek_bytes conv=notrunc,sparse status=none
dd if="$root_img" of="$IMAGE" bs=4M seek=$(((START_SECTOR + boot_sectors) * 512)) oflag=seek_bytes conv=notrunc,sparse status=none
rm -rf "$work"

chown "$(stat -c %u "$BUILD")":"$(stat -c %g "$BUILD")" "$IMAGE"
ls -lh "$IMAGE"
sfdisk -l "$IMAGE"
