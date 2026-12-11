executable('korin-software',
  'main.c',
  include_directories : common_inc,
  link_with : common,
  dependencies : [gtk],
  install : true)
install_data('korin-software.desktop', install_dir : get_option('datadir') / 'applications')
