scanner = find_program(dependency('wayland-scanner', native : true).get_variable('wayland_scanner'))
xml = files('protocols/wlr-foreign-toplevel-management-unstable-v1.xml')

toplevel_h = custom_target('toplevel-client-header',
  input : xml, output : '@BASENAME@-client-protocol.h',
  command : [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
toplevel_c = custom_target('toplevel-private-code',
  input : xml, output : '@BASENAME@-protocol.c',
  command : [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])

executable('korin-bar',
  'main.c', 'quick.c', 'toplevels.c', toplevel_h, toplevel_c,
  include_directories : common_inc,
  link_with : [common, korin_audio, korin_wifi],
  # gtk4-layer-shell doit être lié avant libwayland-client (il s'intercale dans ses appels).
  dependencies : [layer_shell, gtk, gtk_wayland, wayland_client, gio_unix, libnm, json_glib, m],
  install : true)
