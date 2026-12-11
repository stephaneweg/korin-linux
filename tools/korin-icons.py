#!/usr/bin/env python3
# korin-icons.py -- les icônes de Korin OS (srcs/tools/icons/rendered/<nom>.rgba, format ARIC) en PNG dans un
# thème d'icônes : <dest>/<z>x<z>/apps/korin-<nom>.png, chaque taille dessinée du fichier (16 à 64 px).
#
#   python3 tools/korin-icons.py SOURCE DEST      (meson : à l'installation, DEST = .../share/icons/hicolor)
#
# Format ARIC : 'ARIC', u16 version, u16 n ; n entrées (u16 côté, u16 0, u32 décalage) ; pixels 0xAARRGGBB
# petit-boutistes, alpha prémultiplié. Les glyphes (glyph-*, tb-*) sont blancs : ils vont dans le thème comme les
# autres (korin-glyph-gear…), GTK les teinte s'ils finissent en -symbolic, ce qui n'est pas le cas : ils servent tels
# quels sur fond sombre.
import os
import struct
import sys
import zlib


def png(z, rows):
    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', z, z, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(bytes(rows), 9)) + chunk(b'IEND', b''))


def convert(path, dest):
    d = open(path, 'rb').read()
    if d[:4] != b'ARIC':
        return 0
    name = 'korin-' + os.path.basename(path)[:-5]
    n = struct.unpack_from('<H', d, 6)[0]
    for i in range(n):
        z, _, off = struct.unpack_from('<HHI', d, 8 + 8 * i)
        rows = bytearray()
        px = memoryview(d)[off:off + 4 * z * z]
        for y in range(z):
            rows.append(0)
            for x in range(z):
                b, g, r, a = px[4 * (y * z + x):4 * (y * z + x) + 4]
                if a:
                    r, g, b = (min(255, (c * 255 + a // 2) // a) for c in (r, g, b))
                rows += bytes((r, g, b, a))
        out = os.path.join(dest, f'{z}x{z}', 'apps')
        os.makedirs(out, exist_ok=True)
        with open(os.path.join(out, name + '.png'), 'wb') as f:
            f.write(png(z, rows))
    return n


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__ or 'korin-icons.py SOURCE DEST')
    src, dest = sys.argv[1], sys.argv[2]
    if os.environ.get('DESTDIR'):    # (meson install --destdir)
        dest = os.environ['DESTDIR'] + dest
    count = 0
    for f in sorted(os.listdir(src)):
        if f.endswith('.rgba'):
            count += convert(os.path.join(src, f), dest) > 0
    print(f'korin-icons : {count} icônes dans {dest}')


if __name__ == '__main__':
    main()
