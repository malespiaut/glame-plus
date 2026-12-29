# Builtin plugins: everything that does not depend on optional libraries.
builtin_sources = files(
  'basic.c',
  'basic_sample.c',
  'swapfile_io.c',
  'audio_io.c',
  'file_io.c',
  'arithmetic.c',
  'waveform.c',
  'ssp.c',
  'echo.c',
  'noisegate.c',
  'pan.c',
  'pipe.c',
  'iir.c',
  'flanger.c',
  'distortion.c',
  'fader.c',
  'normalize.c',
  'mixer.c',
  'resample.c',
  'stretch.c',
)

builtins_c = custom_target('builtins.c',
  input: builtin_sources,
  output: 'builtins.c',
  command: ['sh', files('gen-builtins.sh'), '@INPUT@'],
  capture: true)

libglamebuiltins = static_library('glamebuiltins', builtin_sources, builtins_c,
  include_directories: inc,
  dependencies: [guile, libxml, threads, audiofile, libm])


# What cglame loads when it runs from the build directory
uninstalled_files = []

# Loadable plugins, by name, with the libraries that each one needs.
plugins = {
  'debug': [],
  'tutorial': [],
  'audio_io_alsa': [alsa],
  'audio_io_esd': [esd],
  'audio_io_irix': [sgi],
  'fft_plugins': [srfftw, sfftw],
  'file_mp3_out': [lame],
  'file_oggvorbis_out': vorbis,
}
if oss_header != ''
  plugins += {'audio_io_oss': []}
endif

foreach name, deps : plugins
  found = true
  foreach dep : deps
    found = found and dep.found()
  endforeach
  if found
    uninstalled_files += shared_module(name, name + '.c',
      name_prefix: '',
      include_directories: inc,
      dependencies: [deps, guile, libxml, threads, libm],
      install: true,
      install_dir: pkglibdir)
  endif
endforeach

# Macro filters
foreach script : ['echo2.scm', 'resample.scm', 'bassboost.scm', 'read_mp3.scm',
    'write_mp3.scm']
  uninstalled_files += fs.copyfile(script,
    install: true, install_dir: pkgscriptsdir)
endforeach
