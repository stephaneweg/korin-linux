project('korin-linux', 'c',
  version : '0.1.0',
  license : 'MIT',
  default_options : ['c_std=gnu11', 'warning_level=2', 'buildtype=release'])

add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers', language : 'c')

gtk = dependency('gtk4', version : '>= 4.12')
gtk_wayland = dependency('gtk4-wayland')
layer_shell = dependency('gtk4-layer-shell-0')
wayland_client = dependency('wayland-client')
gio_unix = dependency('gio-unix-2.0')
json_glib = dependency('json-glib-1.0')
cc = meson.get_compiler('c')
m = cc.find_library('m')

korin_datadir = get_option('prefix') / get_option('datadir') / 'korin'
add_project_arguments('-DKORIN_DATADIR="' + korin_datadir + '"', language : 'c')

common_inc = include_directories('src/common')
common = static_library('korin-common', 'src/common/korin-theme.c', 'src/common/korin-catalog.c', 'src/common/korin-wfini.c',
  dependencies : [gtk])
# le son (PipeWire) et le Wi-Fi (NetworkManager), partagés par les Réglages et la barre
libnm = dependency('libnm')
korin_audio = static_library('korin-audio', 'src/common/korin-audio.c', dependencies : [gio_unix, json_glib, m])
korin_wifi = static_library('korin-wifi', 'src/common/korin-wifi.c', dependencies : [libnm])
# les manettes (Réglages › Manette ; les émulateurs portés : libkorin-gamepad.so, korin/korin-gamepad.h)
korin_gamepad = static_library('korin-gamepad-static', 'src/common/korin-gamepad.c', dependencies : [gio_unix],
  include_directories : common_inc)
korin_gamepad_so = shared_library('korin-gamepad', 'src/common/korin-gamepad.c', dependencies : [gio_unix],
  include_directories : common_inc, version : '1.1.0', install : true)
# le thème (les apps de Korin OS portées : leurs fenêtres comme celles du bureau ; libkorin-theme.so, korin/korin-theme.h)
korin_theme_so = shared_library('korin-theme', 'src/common/korin-theme.c', dependencies : [gtk],
  include_directories : common_inc, version : '1.0.0', install : true)
import('pkgconfig').generate(korin_theme_so, name : 'korin-theme', subdirs : 'korin', requires : ['gtk4'],
  description : 'Le thème de Korin Linux (feuilles CSS, accent), pour les apps de Korin OS portées')
install_headers('src/common/korin-gamepad.h', 'src/common/korin-padkeys.h', 'src/common/korin-theme.h', subdir : 'korin')
import('pkgconfig').generate(korin_gamepad_so, name : 'korin-gamepad', subdirs : 'korin', requires : ['gio-2.0'],
  description : 'Les manettes de Korin Linux, comme les voient les apps de Korin OS (PAD_*)')

subdir('src/korin-bar')
subdir('src/korin-wallpaper')
subdir('src/korin-overview')
subdir('src/wayfire-korin')

install_subdir('data/themes', install_dir : korin_datadir)

subdir('src/korin-setup')
subdir('src/korin-software')
subdir('src/korin-settings')
subdir('src/korin-padkeys')
subdir('src/korin-shutdown')
install_subdir('data/setup', install_dir : korin_datadir)

# Les icônes de Korin OS (srcs/tools/icons/rendered, format ARIC) : korin-<nom>.png dans hicolor
meson.add_install_script(find_program('python3'), meson.project_source_root() / 'tools' / 'korin-icons.py',
  meson.project_source_root() / 'srcs' / 'tools' / 'icons' / 'rendered',
  get_option('prefix') / get_option('datadir') / 'icons' / 'hicolor')
