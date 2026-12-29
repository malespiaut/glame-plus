libglmid = static_library('glmid',
  'clipboard.c',
  'edit_net.c',
  'export.c',
  'glame_audiofile.c',
  'glconfig.c',
  'glmid.c',
  'glplugin.c',
  'glscript.c',
  'glscript_filter.c',
  'glscript_gpsm.c',
  'glscript_swapfile.c',
  'gpsm.c',
  'gpsmop.c',
  'import.c',
  'network_utils.c',
  have_ladspa ? ['ladspa.c'] : [],
  c_args: [
    '-DPKGLIBDIR="@0@"'.format(pkglibdir),
    '-DPKGSCRIPTSDIR="@0@"'.format(pkgscriptsdir),
  ],
  include_directories: inc,
  dependencies: [guile, libxml, threads, ltdl, audiofile, mad, vorbis, libm])

foreach script : ['glame.scm', 'glame_testsuite.scm']
  uninstalled_files += fs.copyfile(script,
    install: true, install_dir: pkgscriptsdir)
endforeach
