# The top-bar icon: a StatusNotifierItem and its menu, on D-Bus. No GTK, and
# nothing of git or gh: the application tells it what to show.
tray_deps = [glib_dep, gio_dep]

tray_lib = static_library('ga-tray',
  ['ga-dbus-menu.c', 'ga-status-item.c'],
  dependencies : tray_deps,
  include_directories : config_inc,
)

tray_dep = declare_dependency(
  link_with : tray_lib,
  dependencies : tray_deps,
  include_directories : [include_directories('.'), config_inc],
)
