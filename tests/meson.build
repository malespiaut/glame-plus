# The import and export tests depend on the optional libraries.
files_count = 22
if vorbis[0].found()
  files_count += 8
endif
if lame.found()
  files_count += 2
endif
if lame.found() and mad.found()
  files_count += 16
endif
if srfftw.found() and sfftw.found()
  files_count += 2
endif

# Name: number of checks, and the exit status if it is not 0.
tests = {
  'swapfile': ['18'],
  'filter': ['22'],
  'gpsm': ['43'],
  'operations': [srfftw.found() and sfftw.found() ? '36' : '21'],
  'undo': ['9'],
  'config': ['2'],
  'networks': ['1'],
  'start-wait': ['5'],
  'samples': ['3'],
  'export': [(18 + (audiofile.found() ? 3 : 0) + (vorbis[0].found() ? 3 : 0)
    + (lame.found() ? 1 : 0)).to_string()],
  'files': [files_count.to_string()],
  'stale-handle': ['17'],
  'remove-node': ['8'],
  'plugin-nodes': ['11'],
  'delete-port': ['7'],
  'collapse': ['11'],
  'hints': ['13'],
  'save-network': ['5'],
  'list-filter': ['1'],
  'error': ['1'],
  'exit': ['1', '3'],
}
foreach name, results : tests
  test(name, find_program('run-test.sh'),
    args: [cglame, files(name + '.scm'), results],
    env: uninstalled_env,
    depends: uninstalled_files,
    protocol: 'tap')
endforeach

# run-test.sh must ignore standard error.
test('debug output', find_program('run-test.sh'),
  args: [find_program('debug-output.sh'), '/dev/null', '1'],
  protocol: 'tap')

# cglame with a disk that can fail.
cglame_io_errors = executable('cglame-io-errors', 'io_errors.c',
  objects: cglame.extract_all_objects(recursive: false),
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math + ['-Wl,--wrap=read', '-Wl,--wrap=write'],
  export_dynamic: true)
test('io-errors', find_program('run-test.sh'),
  args: [cglame_io_errors, files('io-errors.scm'), '7'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

if have_ladspa
  ladspa_hints = shared_module('ladspa_hints', 'ladspa_hints.c',
    name_prefix: '')
  ladspa_env = uninstalled_env
  ladspa_env.set('LADSPA_PATH', meson.current_build_dir())
  test('ladspa', find_program('run-test.sh'),
    args: [cglame, files('ladspa.scm'), '23'],
    env: ladspa_env,
    depends: [uninstalled_files, ladspa_hints],
    protocol: 'tap')
endif

test('swapfile threads', find_program('run-test.sh'),
  args: [executable('swapfile-threads', 'swapfile-threads.c',
      include_directories: inc,
      link_with: libswapfile,
      dependencies: threads),
    '/dev/null', '9'],
  protocol: 'tap',
  # It writes a lot, which slows the other tests down.
  is_parallel: false,
  timeout: 120)

test('sample formats', executable('sample_formats', 'sample_formats.c',
  include_directories: inc,
  dependencies: libm))

test('string params', executable('string-params', 'string-params.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile]))

test('copy order', executable('copy-order', 'copy-order.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile]))

if oss_header != ''
  test('oss endian', executable('oss_endian', 'oss_endian.c',
    c_args: ['-DWORDS_BIGENDIAN=1', '-DOSS_HEADER="' + oss_header + '"'],
    include_directories: inc,
    dependencies: [guile, libxml],
    link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile]))

  # Exports its symbols for the plugins, like cglame, and replaces functions of
  # the C library and of ALSA for them.
  device_rate = executable('device-rate', 'device-rate.c',
    c_args: '-DOSS_HEADER="' + oss_header + '"',
    include_directories: inc,
    dependencies: [guile, libxml],
    link_with: engine,
    link_args: fast_math,
    export_dynamic: true)
  test('device rate', find_program('run-test.sh'),
    args: [device_rate, '/dev/null', alsa.found() ? '8' : '4'],
    env: uninstalled_env,
    depends: uninstalled_files,
    protocol: 'tap')
endif

# Exports its symbols for the plugins, like cglame. Replaces sw_write().
edit_net = executable('edit-net', 'edit-net.c',
  include_directories: [inc, include_directories('../src/plugins')],
  dependencies: [guile, libxml, threads],
  link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile],
  link_args: '-Wl,--wrap=sw_write',
  export_dynamic: true)
test('edit networks', find_program('run-test.sh'),
  args: [edit_net, '/dev/null', '73'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Like edit-net.
disk_full = executable('disk-full', 'disk-full.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: '-Wl,--wrap=sw_write',
  export_dynamic: true)
test('disk full', find_program('run-test.sh'),
  args: [disk_full, '/dev/null',
    srfftw.found() and sfftw.found() ? '3' : '2'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame. Replaces the functions that
# need space on the disk, and the one that copies tracks.
disk_full_edit = executable('disk-full-edit', 'disk-full-edit.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math + '-Wl,--wrap=write,--wrap=open64,--wrap=mmap64,--wrap=sw_sendfile',
  export_dynamic: true)
test('disk full edit', find_program('run-test.sh'),
  args: [disk_full_edit, '/dev/null', '37'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap',
  # It creates many files, which takes long on a slow disk.
  timeout: 120)

# Exports its symbols for the plugins, like cglame. Replaces mkdir()
# and write().
open_swapfile = executable('open_swapfile', 'open_swapfile.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile],
  link_args: '-Wl,--wrap=mkdir,--wrap=write',
  export_dynamic: true)
test('open swapfile', find_program('run-test.sh'),
  args: [open_swapfile, '/dev/null', '83'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
gpsm_signals = executable('gpsm-signals', 'gpsm-signals.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('gpsm signals', find_program('run-test.sh'),
  args: [gpsm_signals, '/dev/null', '5'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
insert_before = executable('insert-before', 'insert-before.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('insert before', find_program('run-test.sh'),
  args: [insert_before, '/dev/null', '25'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
clipboard = executable('clipboard', 'clipboard.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('clipboard', find_program('run-test.sh'),
  args: [clipboard, '/dev/null', '14'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
tree_operations = executable('tree-operations', 'tree-operations.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('tree operations', find_program('run-test.sh'),
  args: [tree_operations, '/dev/null', '27'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Like edit-net.
network_file = executable('network-file', 'network-file.c',
  c_args: '-DTEST_DATA="@0@/data"'.format(meson.current_source_dir()),
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('network file', find_program('run-test.sh'),
  args: [network_file, '/dev/null', '18'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Like edit-net.
filter_changed = executable('filter-changed', 'filter-changed.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  export_dynamic: true)
test('filter changed', find_program('run-test.sh'),
  args: [filter_changed, '/dev/null', '13'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame. Replaces the functions that
# create threads and pipes.
launch_fail = executable('launch-fail', 'launch-fail.c',
  include_directories: inc,
  dependencies: [guile, libxml, threads],
  link_with: engine,
  link_args: fast_math
    + '-Wl,--wrap=pthread_create,--wrap=pthread_join,--wrap=pipe2',
  export_dynamic: true)
test('launch fail', find_program('run-test.sh'),
  args: [launch_fail, '/dev/null', '6'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Like edit-net.
refusal = executable('refusal', 'refusal.c',
  include_directories: [inc, include_directories('../src/plugins')],
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('refusal', find_program('run-test.sh'),
  args: [refusal, '/dev/null', '14'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
undo_rate = executable('undo-rate', 'undo-rate.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('undo rate', find_program('run-test.sh'),
  args: [undo_rate, '/dev/null', '18'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
import_thread = executable('import-thread', 'import-thread.c',
  include_directories: inc,
  dependencies: [guile, libxml, threads],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('import thread', find_program('run-test.sh'),
  args: [import_thread, '/dev/null', '5'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame.
operation_thread = executable('operation-thread', 'operation-thread.c',
  include_directories: inc,
  dependencies: [guile, libxml, threads],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true)
test('operation thread', find_program('run-test.sh'),
  args: [operation_thread, '/dev/null', '13'],
  env: uninstalled_env,
  depends: uninstalled_files,
  protocol: 'tap')

# Exports its symbols for the plugins, like cglame. Replaces the functions of
# FFTW, so it does not link with it.
if srfftw.found() and sfftw.found()
  fft_plans = executable('fft-plans', 'fft-plans.c',
    include_directories: inc,
    dependencies: [guile, libxml, threads],
    link_with: engine,
    link_args: fast_math,
    export_dynamic: true)
  test('fft plans', find_program('run-test.sh'),
    args: [fft_plans, '/dev/null', '2'],
    env: uninstalled_env,
    depends: uninstalled_files,
    protocol: 'tap')
endif

test('search paths', find_program('search-paths.sh'),
  args: cglame.full_path(),
  env: uninstalled_env,
  depends: uninstalled_files)

test('first run', find_program('first-run.sh'),
  args: cglame,
  env: uninstalled_env,
  depends: uninstalled_files)

test('config types', find_program('config-types.sh'),
  args: cglame,
  env: uninstalled_env,
  depends: uninstalled_files)

test('manual', find_program('manual.sh'),
  args: [makeinfo, meson.project_source_root(),
    meson.project_build_root() / 'doc'])

foreach language : ['da', 'de', 'fr', 'it']
  test('translation ' + language, find_program('msgfmt'),
    args: ['--check', '-o', '/dev/null', files('../po' / language + '.po')])
endforeach

# For build directories configured with -Db_sanitize=address. The leak checker is
# off because GLAME does not free everything at exit.
add_test_setup('asan',
  env: {'ASAN_OPTIONS': 'detect_leaks=0'},
  timeout_multiplier: 4)

if have_gui
  subdir('ui')
endif
