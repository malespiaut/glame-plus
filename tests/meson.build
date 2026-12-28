# Name: number of checks, and the exit status if it is not 0.
tests = {
  'swapfile': ['18'],
  'filter': ['22'],
  'gpsm': ['3'],
  'config': ['1'],
  'networks': ['1'],
  'samples': ['3'],
  'files': [vorbis[0].found() ? '3' : '2'],
  'stale-handle': ['4'],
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

test('search paths', find_program('search-paths.sh'),
  args: cglame.full_path(),
  env: uninstalled_env,
  depends: uninstalled_files)

# For build directories configured with -Db_sanitize=address. The leak checker is
# off because GLAME does not free everything at exit.
add_test_setup('asan',
  env: {'ASAN_OPTIONS': 'detect_leaks=0'},
  timeout_multiplier: 4)
