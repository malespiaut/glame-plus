infodir = get_option('prefix') / get_option('infodir')
makeinfo = find_program('makeinfo')
install_info = find_program('install-info', required: false)

manuals = {
  'glame': {
    'version': 'version.texi',
    'chapters': files('cglame.texi', 'gui.texi', 'plugins.texi',
      'quickstart.texi'),
  },
  'glame-dev': {
    'version': 'version-dev.texi',
    'chapters': files('conversion.texi', 'filter-tutorial.texi', 'filter.texi',
      'gldb.texi', 'glsignal.texi', 'gpsm.texi', 'plugin.texi',
      'swapfile.texi'),
  },
}

foreach name, manual : manuals
  version_texi = configure_file(input: 'version.texi.in',
    output: manual['version'],
    configuration: {'VERSION': meson.project_version()})

  custom_target(name + '.info',
    input: name + '.texi',
    output: name + '.info',
    command: [makeinfo, '--no-split', '-I', '@OUTDIR@',
      '-I', '@CURRENT_SOURCE_DIR@', '-o', '@OUTPUT@', '@INPUT@'],
    depend_files: [manual['chapters'], version_texi],
    install: true,
    install_dir: infodir)

  # Add the manual to the menu of "info". Packages do this on their own.
  if install_info.found()
    meson.add_install_script(install_info, '--info-dir=' + infodir,
      infodir / name + '.info', skip_if_destdir: true)
  endif

  # The help of the graphical program, see glame_help.c.
  if name == 'glame'
    manual_html = custom_target('html',
      input: 'glame.texi',
      output: 'html',
      command: [find_program('make-html.sh'), makeinfo, '@INPUT@', '@OUTPUT@',
        '@OUTDIR@'],
      depend_files: [manual['chapters'], version_texi, 'pix/loop1.png',
        'pix/mickey1.png', 'pix/mickey2.png'],
      install: true,
      install_dir: fs.parent(pkghelpdir))
  endif
endforeach
