project('tare-git-accounts', 'c',
  version : '1.0.0',
  license : 'MIT',
  meson_version : '>= 1.0',
  default_options : ['c_std=gnu11', 'warning_level=2'],
)

app_id = 'dev.tareos.GitAccounts'

# GObject's callbacks have arguments that most of them do not use, and a
# D-Bus vtable is filled in part.
add_project_arguments(
  '-Wno-unused-parameter',
  '-Wno-missing-field-initializers',
  '-Werror=implicit-function-declaration',
  '-DG_LOG_DOMAIN="git-accounts"',
  language : 'c',
)

conf = configuration_data()
conf.set_quoted('APP_ID', app_id)
conf.set_quoted('VERSION', meson.project_version())
conf.set_quoted('GETTEXT_PACKAGE', meson.project_name())
conf.set_quoted('LOCALEDIR', get_option('prefix') / get_option('localedir'))
# Given to the top bar with the icon's name. The bar looks in this folder and
# no other, and without the system's hicolor theme beside it finds only a file
# that lies in the folder itself: so the app's own folder, with the one file.
conf.set_quoted('ICONDIR', get_option('prefix') / get_option('datadir') / meson.project_name() / 'icons')
configure_file(output : 'config.h', configuration : conf)
config_inc = include_directories('.')

glib_dep = dependency('glib-2.0', version : '>= 2.80')
gio_dep = dependency('gio-2.0')
gio_unix_dep = dependency('gio-unix-2.0')
json_dep = dependency('json-glib-1.0')

subdir('src')
subdir('data')
subdir('po')
subdir('tests')
