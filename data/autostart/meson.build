# Started at each login. The app itself decides whether it has anything to
# show: see ga-application.c. In a folder of its own, since the file has the
# name of the app's desktop file.
i18n.merge_file(
  input : app_id + '.desktop.in',
  output : app_id + '.desktop',
  type : 'desktop',
  po_dir : '../../po',
  install : true,
  install_dir : get_option('sysconfdir') / 'xdg' / 'autostart',
)
