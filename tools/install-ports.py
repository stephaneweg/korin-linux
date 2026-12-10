#!/usr/bin/env python3
"""install-ports.py -- range les apps de Korin OS construites dans srcs/ comme le font les paquets rpm de
linux-ports (packaging/make-rpms.py, dont on reprend la liste des fichiers et les icônes) :

    /opt/korin/linux-ports/bin/...                 programmes et greffons
    /opt/korin/src/apps/<app>/...                  leurs données (les binaires les trouvent en remontant : <bin>/../..)
    /usr/bin/<app>                                 le lanceur
    /usr/share/applications/<app>.desktop          nommée d'après l'app-id Wayland (le nom du programme : GTK le prend
                                                   de g_get_prgname), pour que korin-bar trouve le nom de l'app
    /usr/share/icons/hicolor/<z>x<z>/apps/korin-<app>.png

    python3 -I tools/install-ports.py <srcs construit> <sortie>
"""
import importlib.util
import os
import shutil
import sys

APPS = ['arabesque', 'koton']


def main():
    srcs, out = sys.argv[1], sys.argv[2]
    spec = importlib.util.spec_from_file_location('mkrpm', os.path.join(srcs, 'linux-ports', 'packaging', 'make-rpms.py'))
    mk = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mk)
    shutil.rmtree(out, ignore_errors=True)

    def put(src, dest, mode):
        d = out + dest
        os.makedirs(os.path.dirname(d), exist_ok=True)
        shutil.copyfile(src, d)
        os.chmod(d, mode)

    for app in APPS:
        info = mk.APPS[app]
        for b in info['bins']:
            put(os.path.join(srcs, b), f'{mk.OPT}/{b}', 0o755)
        for f in info.get('files', []):
            put(os.path.join(srcs, f), f'{mk.OPT}/{f}', 0o644)
        for t in info['trees']:
            for dp, ds, fs in os.walk(os.path.join(srcs, t)):
                ds[:] = [d for d in ds if d != '__pycache__']
                for f in fs:
                    src = os.path.join(dp, f)
                    exe = f == 'main' and '/bin/' in src
                    put(src, f'{mk.OPT}/{os.path.relpath(src, srcs)}', 0o755 if exe else 0o644)
        d = out + f'/usr/bin/{app}'
        os.makedirs(os.path.dirname(d), exist_ok=True)
        with open(d, 'w') as f:
            f.write(f'#!/bin/sh\nexec {mk.OPT}/linux-ports/bin/{app} "$@"\n')
        os.chmod(d, 0o755)
        d = out + f'/usr/share/applications/{app}.desktop'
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
            put(tmp, f'/usr/share/icons/hicolor/{got}x{got}/apps/korin-{app}.png', 0o644)
            os.remove(tmp)
    print('ports :', ', '.join(APPS), '->', out)


main()
