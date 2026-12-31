# What runs git and gh and holds the state. No GTK: the window is one user of
# it, and the top-bar icon another.
core_sources = files(
  'ga-error.c',
  'ga-gh.c',
  'ga-gh-parse.c',
  'ga-git.c',
  'ga-identity.c',
  'ga-profile.c',
  'ga-repository.c',
  'ga-github.c',
  'ga-run.c',
  'ga-session.c',
)

core_deps = [glib_dep, gio_dep, gio_unix_dep, json_dep]

core_lib = static_library('ga-core', core_sources,
  dependencies : core_deps,
  include_directories : config_inc,
)

core_dep = declare_dependency(
  link_with : core_lib,
  dependencies : core_deps,
  include_directories : [include_directories('.'), config_inc],
)
