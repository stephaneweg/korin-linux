#!/usr/bin/env python3
"""install-ports.py -- range les apps de Korin OS construites dans srcs/ comme le font les paquets rpm de
linux-ports (packaging/make-rpms.py, dont on reprend la liste des fichiers et les icônes), un arbre par paquet :

    <sortie>/korin-<app>/opt/korin/linux-ports/bin/...      programmes et greffons
    <sortie>/korin-<app>/opt/korin/src/apps/<app>/...       leurs données (trouvées en remontant : <bin>/../..)
    <sortie>/korin-<app>/usr/bin/<app>                      le lanceur
    <sortie>/korin-<app>/usr/share/applications/<app>.desktop   nommée d'après l'app-id Wayland (le nom du
                                                            programme : GTK le prend de g_get_prgname), pour korin-bar
    <sortie>/korin-<app>/usr/share/icons/hicolor/<z>x<z>/apps/korin-<app>.png
    <sortie>/korin-ports-common/...                         les fichiers de plusieurs apps (les langues de Korin) :
                                                            un paquet ne peut pas posséder le fichier d'un autre

    python3 -I tools/install-ports.py <srcs construit> <sortie>
"""
import importlib.util
import os
import shutil
import sys

APPS = ['arabesque', 'koton', 'nesemu', 'gbemu', 'snesemu', 'gbaemu', 'ndsemu', 'n3dsemu', 'gcemu', 'n64emu', 'gamelib']
COMMON = 'korin-ports-common'


def main():
    srcs, out = sys.argv[1], sys.argv[2]
    spec = importlib.util.spec_from_file_location('mkrpm', os.path.join(srcs, 'linux-ports', 'packaging', 'make-rpms.py'))
    mk = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mk)
    shutil.rmtree(out, ignore_errors=True)

    # Les fichiers de chaque app : (source, destination, mode) ; ceux de plusieurs apps vont au paquet commun.
    files = {}
    for app in APPS:
        info = mk.APPS[app]
        lst = []
        for b in info['bins']:
            lst.append((os.path.join(srcs, b), f'{mk.OPT}/{b}', 0o755))
        for f in info.get('files', []):
            lst.append((os.path.join(srcs, f), f'{mk.OPT}/{f}', 0o644))
        for t in info['trees']:
            for dp, ds, fs in os.walk(os.path.join(srcs, t)):
                ds[:] = [d for d in ds if d != '__pycache__']
                for f in fs:
                    src = os.path.join(dp, f)
                    exe = f == 'main' and '/bin/' in src
                    lst.append((src, f'{mk.OPT}/{os.path.relpath(src, srcs)}', 0o755 if exe else 0o644))
        files[app] = lst
    count = {}
    for app in APPS:
        for _, dest, _ in files[app]:
            count[dest] = count.get(dest, 0) + 1

    def put(pkg, src, dest, mode):
        d = os.path.join(out, pkg) + dest
        os.makedirs(os.path.dirname(d), exist_ok=True)
        shutil.copyfile(src, d)
        os.chmod(d, mode)

    for app in APPS:
        pkg = f'korin-{app}'
        info = mk.APPS[app]
        for src, dest, mode in files[app]:
            put(COMMON if count[dest] > 1 else pkg, src, dest, mode)
        root = os.path.join(out, pkg)
        d = root + f'/usr/bin/{app}'
        os.makedirs(os.path.dirname(d), exist_ok=True)
        with open(d, 'w') as f:
            f.write(f'#!/bin/sh\nexec {mk.OPT}/linux-ports/bin/{app} "$@"\n')
        os.chmod(d, 0o755)
        d = root + f'/usr/share/applications/{app}.desktop'
        os.makedirs(os.path.dirname(d), exist_ok=True)
        comment = info['summary'].split(' : ', 1)[1].split(' (')[0]
        with open(d, 'w', encoding='utf-8') as f:
            f.write('[Desktop Entry]\nType=Application\n'
                    f'Name={info["name"]}\nComment={comment}\nExec={info["exec"]}\nIcon=korin-{app}\n'
                    f'Terminal=false\nCategories={info["categories"]}\nStartupWMClass={app}\n')
        os.chmod(d, 0o644)
        for z in (48, 64, 128):
            tmp = os.path.join(out, f'.icon{z}.png')
            got = mk.icon_png(app, z, tmp)
            put(pkg, tmp, f'/usr/share/icons/hicolor/{got}x{got}/apps/korin-{app}.png', 0o644)
            os.remove(tmp)
    print('ports :', ', '.join(f'korin-{a}' for a in APPS), '+', COMMON, '->', out)


main()
