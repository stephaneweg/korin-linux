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

subdir('src/korin-bar')
subdir('src/korin-wallpaper')
subdir('src/korin-overview')
subdir('src/wayfire-korin')

install_subdir('data/themes', install_dir : korin_datadir)

subdir('src/korin-setup')
subdir('src/korin-software')
subdir('src/korin-settings')
install_subdir('data/setup', install_dir : korin_datadir)

# Les icônes de Korin OS (srcs/tools/icons/rendered, format ARIC) : korin-<nom>.png dans hicolor
meson.add_install_script(find_program('python3'), meson.project_source_root() / 'tools' / 'korin-icons.py',
  meson.project_source_root() / 'srcs' / 'tools' / 'icons' / 'rendered',
  get_option('prefix') / get_option('datadir') / 'icons' / 'hicolor')
