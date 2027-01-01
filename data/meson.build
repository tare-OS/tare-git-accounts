i18n = import('i18n')
gnome = import('gnome')

datadir = get_option('prefix') / get_option('datadir')

i18n.merge_file(
  input : app_id + '.desktop.in',
  output : app_id + '.desktop',
  type : 'desktop',
  po_dir : '../po',
  install : true,
  install_dir : datadir / 'applications',
)

# Starts the app for a click on its notification, which can be there when the
# app is not. The desktop file says that it can be started so.
configure_file(
  input : app_id + '.service.in',
  output : app_id + '.service',
  configuration : {
    'APP_ID' : app_id,
    'BINDIR' : get_option('prefix') / get_option('bindir'),
  },
  install : true,
  install_dir : datadir / 'dbus-1' / 'services',
)

subdir('autostart')

# Tare Store lists an installed app only when it has this, with a description.
i18n.merge_file(
  input : app_id + '.metainfo.xml.in',
  output : app_id + '.metainfo.xml',
  po_dir : '../po',
  install : true,
  install_dir : datadir / 'metainfo',
)

install_data(app_id + '.gschema.xml', install_dir : datadir / 'glib-2.0' / 'schemas')
# Compiled here too, for the test that starts the app from the build folder.
schemas = gnome.compile_schemas(depend_files : files(app_id + '.gschema.xml'))

install_data('icons/hicolor/scalable/apps' / app_id + '.svg',
  install_dir : datadir / 'icons' / 'hicolor' / 'scalable' / 'apps')
install_data('icons/hicolor/symbolic/apps' / app_id + '-symbolic.svg',
  install_dir : datadir / 'icons' / 'hicolor' / 'symbolic' / 'apps')
# Once more for the top bar, which is told of this folder (ICONDIR): an install
# outside the system's folders, as make dev's, has no icon theme it could read.
install_data('icons/hicolor/symbolic/apps' / app_id + '-symbolic.svg',
  install_dir : datadir / meson.project_name() / 'icons')

# For an install by hand, as make dev does. A package's own triggers do this.
gnome.post_install(
  glib_compile_schemas : true,
  gtk_update_icon_cache : true,
  update_desktop_database : true,
)
