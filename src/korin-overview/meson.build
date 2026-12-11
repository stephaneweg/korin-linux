executable('korin-overview',
  'main.c', '../common/korin-wfipc.c',
  include_directories : common_inc,
  link_with : common,
  # gtk4-layer-shell doit être lié avant libwayland-client (il s'intercale dans ses appels).
  dependencies : [layer_shell, gtk, gio_unix, json_glib, m],
  install : true)
