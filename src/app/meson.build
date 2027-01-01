# The window. It links the core and the tray, and runs no program itself. What
# it asks of the network is the picture of an account, in ga-avatars.c.
app_sources = files(
  'ga-application.c',
  'ga-avatars.c',
  'ga-diagnostics-page.c',
  'ga-identity-page.c',
  'ga-profiles-page.c',
  'ga-settings-page.c',
  'ga-sign-in-dialog.c',
  'ga-window.c',
  'main.c',
)

app = executable(meson.project_name(), app_sources,
  dependencies : [
    core_dep,
    tray_dep,
    dependency('gtk4', version : '>= 4.14'),
    dependency('libadwaita-1', version : '>= 1.6'),
    # For the pictures of the accounts.
    dependency('libsoup-3.0'),
  ],
  install : true,
)
