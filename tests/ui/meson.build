# Name: the locale that the test runs in.
ui_tests = {
  'accessibility': 'C.UTF-8',
  'accel': 'C.UTF-8',
  'window': 'C.UTF-8',
  'console': 'C.UTF-8',
  'swapfile': 'C.UTF-8',
  'signals': 'C.UTF-8',
  'preferences': 'C.UTF-8',
  'param': 'C.UTF-8',
  'finalizers': 'C.UTF-8',
  'forward': 'C.UTF-8',
  'tree': 'C.UTF-8',
  'import': 'C.UTF-8',
  'tree-actions': 'C.UTF-8',
  'item': 'C.UTF-8',
  'job': 'C.UTF-8',
  'export': 'C.UTF-8',
  'network-file': 'C.UTF-8',
  'network-menu': 'C.UTF-8',
  'network-script': 'C.UTF-8',
  'network-view': 'C.UTF-8',
  'peaks': 'C.UTF-8',
  'wave-script': 'C.UTF-8',
  'wave-view': 'C.UTF-8',
  'wave-window': 'C.UTF-8',
  'apply': 'C.UTF-8',
  'play': 'C.UTF-8',
  'operation': 'C.UTF-8',
  'help': 'C.UTF-8',
  'instance': 'C.UTF-8',
  'locale': 'fr_FR.UTF-8',
}
# To replace functions of the engine.
ui_link_args = {
  'accessibility': ['-Wl,--wrap=gtk_accessible_announce'],
  'apply': [
    '-Wl,--wrap=gtk_file_launcher_launch',
    '-Wl,--wrap=gtk_file_launcher_launch_finish',
  ],
  'help': [
    '-Wl,--wrap=gtk_file_launcher_launch',
    '-Wl,--wrap=gtk_file_launcher_launch_finish',
  ],
  'import': ['-Wl,--wrap=import_file'],
  'network-file': [
    '-Wl,--wrap=gtk_file_dialog_open_finish',
    '-Wl,--wrap=gtk_file_dialog_save_finish',
  ],
  'network-menu': [
    '-Wl,--wrap=gtk_gesture_single_get_current_button',
    '-Wl,--wrap=gtk_file_launcher_launch',
    '-Wl,--wrap=gtk_file_launcher_launch_finish',
  ],
  'network-view': [
    '-Wl,--wrap=gtk_event_controller_get_current_event_state',
    '-Wl,--wrap=gtk_event_controller_scroll_get_unit',
  ],
  'peaks': ['-Wl,--wrap=sw_read,--wrap=sw_open,--wrap=sw_close'],
  'wave-view': [
    '-Wl,--wrap=glame_peaks_get,--wrap=sw_open,--wrap=sw_close',
    '-Wl,--wrap=gtk_event_controller_get_current_event_state',
    '-Wl,--wrap=gtk_event_controller_scroll_get_unit',
    '-Wl,--wrap=gtk_gesture_get_bounding_box_center',
  ],
  'wave-window': [
    '-Wl,--wrap=gtk_file_dialog_open_finish,--wrap=glame_peaks_get',
  ],
}
ui_test_sources = ['ui_test.c']
ui_test_link_args = fast_math
if get_option('b_sanitize').contains('thread')
  ui_test_sources += 'tsan_glib.c'
  ui_test_link_args += '-Wl,--wrap=g_mutex_lock,--wrap=g_mutex_unlock,--wrap=g_idle_add_full'
endif
foreach name, locale : ui_tests
  program = executable('test-' + name, name + '.c', ui_test_sources,
    c_args: ui_args,
    include_directories: [inc, include_directories('../../src/ui', '../../src/plugins')],
    dependencies: ui_deps,
    link_whole: libglameui,
    link_with: engine,
    link_args: [ui_test_link_args, ui_link_args.get(name, [])],
    export_dynamic: true)
  ui_env = uninstalled_env
  ui_env.set('LC_ALL', locale)
  ui_env.set('CGLAME', cglame.full_path())
  ui_env.set('GLAME', glame.full_path())
  ui_env.set('G_TEST_SRCDIR', meson.current_source_dir())
  test('ui ' + name, find_program('../run-ui.sh'),
    args: program,
    env: ui_env,
    depends: [uninstalled_files, cglame, glame, manual_html])
endforeach
