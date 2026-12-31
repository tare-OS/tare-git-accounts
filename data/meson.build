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

install_data('icons/hicolor/scalable/apps' / app_id + '.svg',
  install_dir : datadir / 'icons' / 'hicolor' / 'scalable' / 'apps')
install_data('icons/hicolor/symbolic/apps' / app_id + '-symbolic.svg',
  install_dir : datadir / 'icons' / 'hicolor' / 'symbolic' / 'apps')

# For an install by hand, as make dev does. A package's own triggers do this.
gnome.post_install(
  glib_compile_schemas : true,
  gtk_update_icon_cache : true,
  update_desktop_database : true,
)
