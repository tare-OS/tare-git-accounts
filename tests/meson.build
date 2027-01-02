# Each test makes a home of its own, with a stand-in for gh, so none reads or
# writes the settings of whoever runs them, and none needs a network.
test_lib = static_library('ga-test', 'ga-test.c', dependencies : core_dep)
test_dep = declare_dependency(link_with : test_lib, include_directories : include_directories('.'))

test_env = environment()
test_env.set('GA_FAKE_GH', meson.current_source_dir() / 'fake-gh.sh')
test_env.set('G_TEST_SRCDIR', meson.current_source_dir())
test_env.set('G_DEBUG', 'fatal-warnings')

core_tests = [
  'run',
  'gh-parse',
  'identity',
  'profile',
  'git',
  'repository',
  'gh',
  'session',
]

foreach name : core_tests
  test(name,
    executable('test-' + name, 'test-' + name + '.c', dependencies : [core_dep, test_dep]),
    env : test_env,
    timeout : 60,
    protocol : 'tap',
  )
endforeach

# The top-bar icon, on a bus of the test's own.
foreach name : ['dbus-menu', 'status-item']
  test(name,
    executable('test-' + name, 'test-' + name + '.c', dependencies : [tray_dep, test_dep]),
    env : test_env,
    timeout : 60,
    protocol : 'tap',
  )
endforeach

# The app itself, as the login starts it.
login_env = test_env
login_env.set('GA_APP', app.full_path())
login_env.set('GSETTINGS_SCHEMA_DIR', meson.project_build_root() / 'data')
test('login-start',
  executable('test-login-start', 'test-login-start.c', dependencies : [test_dep, gio_dep]),
  depends : [app, schemas],
  env : login_env,
  timeout : 60,
  protocol : 'tap',
)
