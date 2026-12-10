#!/bin/bash
# Compile Claude Code (srcs/src/apps/claudecode : le frontal egui de la CLI officielle, son hôte Linux eframe,
# fonction cargo « dev ») pour arm64. Rust croisé depuis WSL (rustup, cible aarch64-unknown-linux-gnu), lié par
# aarch64-linux-gnu-gcc contre le devroot (Debian Trixie arm64) : la glibc de l'image, pas celle d'Ubuntu.
# Sortie : $BUILD/claudecode-out (arbre à copier dans le rootfs).
#
# La CLI `claude` n'est pas dans l'image (c'est le programme d'Anthropic) : le lanceur l'installe à la première
# ouverture, par l'installateur officiel, dans ~/.local/bin.
. "$(dirname "$0")/common.sh"

DEVROOT="$BUILD/devroot"
CARGO=${CARGO:-$HOME/.cargo/bin/cargo}
[ -d "$DEVROOT/usr/lib/aarch64-linux-gnu" ] || { echo "devroot absent : lancez d'abord tools/build-apps.sh" >&2; exit 1; }
[ -x "$CARGO" ] || { echo "cargo absent : rustup, puis rustup target add aarch64-unknown-linux-gnu" >&2; exit 1; }

W="$BUILD/claudecode-src"
mkdir -p "$W"
mkdir -p "$W/src/apps" "$W/src/lib"
rsync -a --delete "$REPO/srcs/src/apps/claudecode/" "$W/src/apps/claudecode/"
rsync -a --delete "$REPO/srcs/src/lib/egui-korin/" "$W/src/lib/egui-korin/"

export CARGO_TARGET_DIR="$BUILD/claudecode-target"
export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc
# (--sysroot ne suffit pas : gcc croisé garde ses propres dossiers, avec la glibc d'Ubuntu ; -B et -L mettent ceux
# du devroot devant, pour les crt*.o et les bibliothèques)
L="$DEVROOT/usr/lib/aarch64-linux-gnu"
export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="-C link-arg=--sysroot=$DEVROOT -C link-arg=-B$L -C link-arg=-L$L -C link-arg=-Wl,-rpath-link,$L"
(cd "$W/src/apps/claudecode" && "$CARGO" build --release --locked --features dev --target aarch64-unknown-linux-gnu)

out="$BUILD/claudecode-out"
rm -rf "$out"
install -Dm0755 "$CARGO_TARGET_DIR/aarch64-unknown-linux-gnu/release/claudecode" "$out/usr/lib/korin/claudecode/claudecode"
aarch64-linux-gnu-strip "$out/usr/lib/korin/claudecode/claudecode"
install -Dm0755 "$REPO/data/claudecode/claudecode" "$out/usr/bin/claudecode"
install -Dm0644 "$REPO/data/claudecode/claudecode.desktop" "$out/usr/share/applications/claudecode.desktop"
# (l'icône de Korin : tools/claudecode/icon.py la dessine en 512 px)
python3 -I "$REPO/srcs/tools/claudecode/icon.py" "$W/icon.png"
for z in 48 64 128; do
    install -d "$out/usr/share/icons/hicolor/${z}x${z}/apps"
    python3 -I -c 'import sys; from PIL import Image; z = int(sys.argv[3]); Image.open(sys.argv[1]).resize((z, z), Image.LANCZOS).save(sys.argv[2])' \
        "$W/icon.png" "$out/usr/share/icons/hicolor/${z}x${z}/apps/korin-claudecode.png" "$z"
done
max=$(aarch64-linux-gnu-objdump -T "$out/usr/lib/korin/claudecode/claudecode" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
echo "claudecode : $(du -h "$out/usr/lib/korin/claudecode/claudecode" | cut -f1), glibc demandée $max"
