# Warn about API that GTK 4.14 or libadwaita 1.5 deprecates or does not have.
ui_args = [
  '-DGTK_DISABLE_DEPRECATED',
  '-DGDK_VERSION_MIN_REQUIRED=GDK_VERSION_4_14',
  '-DGDK_VERSION_MAX_ALLOWED=GDK_VERSION_4_14',
  '-DADW_VERSION_MIN_REQUIRED=ADW_VERSION_1_5',
  '-DADW_VERSION_MAX_ALLOWED=ADW_VERSION_1_5',
  # Keep the checks for NaN, which -ffast-math removes.
  '-fno-finite-math-only',
]
ui_deps = [gtk, adwaita, guile, dependency('bdw-gc'), libxml]

libglameui = static_library('glameui',
  'glame_application.c',
  'glame_console.c',
  'glame_curve.c',
  'glame_export.c',
  'glame_forward.c',
  'glame_import.c',
  'glame_item.c',
  'glame_job.c',
  'glame_knob.c',
  'glame_network_node.c',
  'glame_network_pipe.c',
  'glame_network_view.c',
  'glame_param.c',
  'glame_peaks.c',
  'glame_preferences.c',
  'glame_properties.c',
  'glame_ruler.c',
  'glame_swapfile_page.c',
  'glame_tree.c',
  'glame_tree_actions.c',
  'glame_wave_view.c',
  'glame_window.c',
  import('gnome').compile_resources('glame-resources', 'glame.gresource.xml'),
  c_args: [ui_args, '-DPKGPIXMAPSDIR="@0@"'.format(pkgpixmapsdir)],
  include_directories: inc,
  dependencies: ui_deps)

executable('glame', 'main.c',
  c_args: ui_args,
  include_directories: inc,
  dependencies: ui_deps,
  link_whole: libglameui,
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true,
  install: true)
