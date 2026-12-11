# Le greffon de Wayfire : la vue d'ensemble (carrousel des bureaux). Écrit pour Wayfire
# 0.9 (Debian Trixie) ; pas construit contre une autre version (son API de rendu change).
wayfire = dependency('wayfire', required : false)
if wayfire.found() and wayfire.version().version_compare('>=0.9') and wayfire.version().version_compare('<0.10')
  add_languages('cpp', native : false)
  shared_module('korin-overview', 'korin-overview.cpp',
    dependencies : [wayfire, dependency('glm'),
                    dependency('nlohmann_json')],
    cpp_args : ['-DWLR_USE_UNSTABLE', '-DWAYFIRE_PLUGIN', '-std=c++17'],
    name_prefix : 'lib',
    install : true,
    install_dir : wayfire.get_variable(pkgconfig : 'plugindir'))
endif
