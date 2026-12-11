# Les Réglages : l'hôte (exporte korin_applet_* aux volets : export_dynamic) et un module par volet.
executable('korin-settings',
  'main.c',
  include_directories : common_inc,
  link_with : common,
  c_args : ['-DKORIN_APPLET_DIR="' + get_option('prefix') / 'lib' / 'korin' / 'applets' + '"'],
  dependencies : [gtk, cc.find_library('dl', required : false)],
  export_dynamic : true,
  install : true)
install_data('korin-settings.desktop', install_dir : get_option('datadir') / 'applications')

# les volets et ce dont chacun a besoin en plus de GTK
applets = {
  'theme' : [],
  'region' : [],
  'wifi' : [libnm],
  'sound' : [json_glib, m],
  'display' : [json_glib, m],
  'panel' : [gio_unix],
  'remote' : [],
  'mouse' : [m],
  'printers' : [],
  'users' : [],
  'software' : [],
  'gamepad' : [],
}
foreach a, deps : applets
  shared_module(a, 'applets' / a + '.c',
    name_prefix : '',
    include_directories : common_inc,
    link_with : [common, korin_audio, korin_wifi, korin_gamepad],
    dependencies : [gtk] + deps,
    install : true,
    install_dir : get_option('prefix') / 'lib' / 'korin' / 'applets')
endforeach
