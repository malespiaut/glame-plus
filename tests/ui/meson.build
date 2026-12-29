# Name: the locale that the test runs in.
ui_tests = {
  'window': 'C.UTF-8',
  'console': 'C.UTF-8',
  'swapfile': 'C.UTF-8',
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
  'network-view': 'C.UTF-8',
  'peaks': 'C.UTF-8',
  'locale': 'fr_FR.UTF-8',
}
# To replace functions of the engine.
ui_link_args = {
  'import': ['-Wl,--wrap=import_file'],
  'peaks': ['-Wl,--wrap=sw_read,--wrap=sw_open,--wrap=sw_close'],
}
foreach name, locale : ui_tests
  program = executable('test-' + name, name + '.c', 'ui_test.c',
    c_args: ui_args,
    include_directories: [inc, include_directories('../../src/ui', '../../src/plugins')],
    dependencies: ui_deps,
    link_whole: libglameui,
    link_with: engine,
    link_args: [fast_math, ui_link_args.get(name, [])],
    export_dynamic: true)
  ui_env = uninstalled_env
  ui_env.set('LC_ALL', locale)
  ui_env.set('CGLAME', cglame.full_path())
  test('ui ' + name, find_program('../run-ui.sh'),
    args: program,
    env: ui_env,
    depends: [uninstalled_files, cglame])
endforeach
