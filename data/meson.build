app_id = 'io.github.malespiaut.Glame'

icon_dir = get_option('prefix') / get_option('datadir') / 'icons/hicolor'
install_data('icons' / app_id + '.svg',
  install_dir: icon_dir / 'scalable/apps')
install_data('icons' / app_id + '-symbolic.svg',
  install_dir: icon_dir / 'symbolic/apps')

# The types that reader_detect() in import.c knows, and that have a name in
# shared-mime-info.
mime_types = []
if audiofile.found()
  # Older versions of shared-mime-info call vnd.wave x-wav.
  mime_types += ['audio/vnd.wave', 'audio/x-wav', 'audio/x-aiff',
    'audio/x-aifc', 'audio/basic', 'audio/flac', 'audio/x-voc']
endif
if vorbis[0].found()
  mime_types += ['audio/ogg', 'audio/x-vorbis+ogg']
endif
if mad.found()
  mime_types += ['audio/mpeg', 'audio/mp2']
endif

desktop_file = import('i18n').merge_file(
  input: configure_file(
    input: app_id + '.desktop.in',
    output: app_id + '.desktop.in',
    configuration: {'mime_types': ';'.join(mime_types + [''])}),
  output: app_id + '.desktop',
  po_dir: '../po',
  type: 'desktop',
  install: true,
  install_dir: get_option('prefix') / get_option('datadir') / 'applications')

metainfo_file = files(app_id + '.metainfo.xml')
install_data(metainfo_file,
  install_dir: get_option('prefix') / get_option('datadir') / 'metainfo')

desktop_file_validate = find_program('desktop-file-validate', required: false)
if desktop_file_validate.found()
  test('desktop file', desktop_file_validate, args: desktop_file)
endif
appstreamcli = find_program('appstreamcli', required: false)
if appstreamcli.found()
  test('metainfo', appstreamcli,
    args: ['validate', '--no-net', '--explain', metainfo_file])
endif

# Packages do this on their own.
import('gnome').post_install(
  gtk_update_icon_cache: find_program('gtk4-update-icon-cache',
    'gtk-update-icon-cache', required: false).found(),
  update_desktop_database: find_program('update-desktop-database',
    required: false).found())
