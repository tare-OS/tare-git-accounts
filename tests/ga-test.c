/* SPDX-License-Identifier: MIT */

#include "ga-test.h"

#include <glib/gstdio.h>
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>

static char *
real_git (void)
{
	static char *path;

	/* Before the first home changes PATH. */
	if (path == NULL) {
		path = g_find_program_in_path ("git");
		g_assert_nonnull (path);
	}
	return path;
}

GaTestHome *
ga_test_home_new (gboolean with_git,
		  gboolean with_gh)
{
	GaTestHome *home = g_new0 (GaTestHome, 1);
	g_autoptr(GError) error = NULL;
	g_autofree char *config = NULL;
	g_autofree char *gh_config = NULL;
	const char *git = real_git ();

	home->dir = g_dir_make_tmp ("ga-test-XXXXXX", &error);
	g_assert_no_error (error);
	home->home = g_build_filename (home->dir, "home", NULL);
	home->bin = g_build_filename (home->dir, "bin", NULL);
	home->fake = g_build_filename (home->dir, "fake", NULL);
	config = g_build_filename (home->home, ".config", NULL);
	gh_config = g_build_filename (config, "gh", NULL);
	g_assert_cmpint (g_mkdir_with_parents (gh_config, 0700), ==, 0);
	g_assert_cmpint (g_mkdir (home->bin, 0700), ==, 0);
	g_assert_cmpint (g_mkdir (home->fake, 0700), ==, 0);

	if (with_git) {
		g_autofree char *link = g_build_filename (home->bin, "git", NULL);
		g_assert_cmpint (symlink (git, link), ==, 0);
	}
	if (with_gh) {
		g_autofree char *link = g_build_filename (home->bin, "gh", NULL);
		const char *fake_gh = g_getenv ("GA_FAKE_GH");
		g_assert_nonnull (fake_gh);
		g_assert_cmpint (symlink (fake_gh, link), ==, 0);
	}

	g_setenv ("HOME", home->home, TRUE);
	g_setenv ("XDG_CONFIG_HOME", config, TRUE);
	g_setenv ("GH_CONFIG_DIR", gh_config, TRUE);
	g_setenv ("PATH", home->bin, TRUE);
	g_setenv ("GA_FAKE_DIR", home->fake, TRUE);
	g_setenv ("GA_REAL_GIT", git, TRUE);
	g_setenv ("GIT_CONFIG_NOSYSTEM", "1", TRUE);
	g_unsetenv ("GIT_CONFIG_GLOBAL");
	g_unsetenv ("GH_TOKEN");
	g_unsetenv ("GITHUB_TOKEN");
	return home;
}

static void
remove_tree (const char *path)
{
	g_autoptr(GDir) dir = NULL;
	const char *name;

	if (!g_file_test (path, G_FILE_TEST_IS_SYMLINK) && (dir = g_dir_open (path, 0, NULL)) != NULL) {
		while ((name = g_dir_read_name (dir)) != NULL) {
			g_autofree char *child = g_build_filename (path, name, NULL);
			remove_tree (child);
		}
	}
	g_remove (path);
}

void
ga_test_home_free (GaTestHome *home)
{
	remove_tree (home->dir);
	g_free (home->dir);
	g_free (home->home);
	g_free (home->bin);
	g_free (home->fake);
	g_free (home);
}

void
ga_test_set_fake (GaTestHome *home,
		  const char *name,
		  const char *content)
{
	g_autofree char *path = g_build_filename (home->fake, name, NULL);
	g_autoptr(GError) error = NULL;

	if (content == NULL) {
		g_remove (path);
		return;
	}
	g_file_set_contents (path, content, -1, &error);
	g_assert_no_error (error);
}

char *
ga_test_get_fake (GaTestHome *home,
		  const char *name)
{
	g_autofree char *path = g_build_filename (home->fake, name, NULL);
	char *content = NULL;

	g_file_get_contents (path, &content, NULL, NULL);
	return content;
}

char *
ga_test_git_get (const char *key)
{
	const char *argv[] = { g_getenv ("GA_REAL_GIT"), "config", "--global", "--get", key, NULL };
	g_autoptr(GError) error = NULL;
	char *out = NULL;
	int status;

	g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &status, &error);
	g_assert_no_error (error);
	if (status != 0) {
		g_free (out);
		return NULL;
	}
	if (g_str_has_suffix (out, "\n"))
		out[strlen (out) - 1] = '\0';
	return out;
}

char *
ga_test_git_get_all (const char *key)
{
	const char *argv[] = { g_getenv ("GA_REAL_GIT"), "config", "--global", "--get-all", key, NULL };
	g_autoptr(GError) error = NULL;
	char *out = NULL;

	g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, &error);
	g_assert_no_error (error);
	return out;
}

void
ga_test_git_set (const char *key,
		 const char *value)
{
	const char *argv[] = { g_getenv ("GA_REAL_GIT"), "config", "--global", key, value, NULL };
	g_autoptr(GError) error = NULL;
	int status;

	g_spawn_sync (NULL, (char **) argv, NULL, 0, NULL, NULL, NULL, NULL, &status, &error);
	g_assert_no_error (error);
	g_assert_cmpint (status, ==, 0);
}

void
ga_test_git_in (const char *folder,
		...)
{
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
	g_auto(GStrv) argv = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree char *err = NULL;
	const char *arg;
	va_list args;
	int status;

	g_strv_builder_add_many (builder, g_getenv ("GA_REAL_GIT"), "-C", folder, NULL);
	va_start (args, folder);
	while ((arg = va_arg (args, const char *)) != NULL)
		g_strv_builder_add (builder, arg);
	va_end (args);
	argv = g_strv_builder_end (builder);
	g_spawn_sync (NULL, argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, NULL, &err, &status, &error);
	g_assert_no_error (error);
	if (status != 0)
		g_error ("git %s: %s", argv[3], err);
}

static gboolean
timed_out_cb (gpointer data)
{
	*(gboolean *) data = TRUE;
	return G_SOURCE_REMOVE;
}

gboolean
ga_test_wait (gboolean (*done) (gpointer data),
	      gpointer data,
	      guint max_ms)
{
	gboolean timed_out = FALSE;
	guint id = g_timeout_add (max_ms, timed_out_cb, &timed_out);

	while (!done (data) && !timed_out)
		g_main_context_iteration (NULL, TRUE);
	if (!timed_out)
		g_source_remove (id);
	return done (data);
}

void
ga_test_async_cb (GObject *source,
		  GAsyncResult *result,
		  gpointer slot)
{
	*(GAsyncResult **) slot = g_object_ref (result);
}

static gboolean
slot_filled (gpointer slot)
{
	return *(GAsyncResult **) slot != NULL;
}

GAsyncResult *
ga_test_wait_result (GAsyncResult **slot)
{
	g_assert_true (ga_test_wait (slot_filled, slot, 10000));
	return *slot;
}

gboolean
ga_test_pid_alive (const char *pid_text)
{
	gint64 pid = g_ascii_strtoll (pid_text, NULL, 10);
	g_autofree char *path = NULL;
	g_autofree char *stat = NULL;
	const char *state;

	g_assert_cmpint (pid, >, 1);
	if (kill ((pid_t) pid, 0) != 0)
		return FALSE;
	/* A process that ended and that nobody has waited for yet still takes a
	 * signal. Where the tests run in a container, its first process adopts
	 * what the app leaves behind and never waits, so such a process stays
	 * for good: it has ended all the same. Its state is what follows the
	 * name, which ends at the last parenthesis. */
	path = g_strdup_printf ("/proc/%" G_GINT64_FORMAT "/stat", pid);
	if (!g_file_get_contents (path, &stat, NULL, NULL))
		return FALSE;
	state = strrchr (stat, ')');
	return state == NULL || strncmp (state, ") Z", 3) != 0;
}

static GDBusConnection *
bus_connect (GaTestBus *bus)
{
	g_autoptr(GError) error = NULL;
	GDBusConnection *connection =
		g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (bus->daemon),
							G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
							G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
							NULL, NULL, &error);

	g_assert_no_error (error);
	g_dbus_connection_set_exit_on_close (connection, FALSE);
	return connection;
}

GaTestBus *
ga_test_bus_new (void)
{
	GaTestBus *bus = g_new0 (GaTestBus, 1);

	bus->daemon = g_test_dbus_new (G_TEST_DBUS_NONE);
	g_test_dbus_up (bus->daemon);
	bus->app = bus_connect (bus);
	bus->bar = bus_connect (bus);
	return bus;
}

void
ga_test_bus_free (GaTestBus *bus)
{
	g_autoptr(GError) error = NULL;

	ga_test_bus_settle (bus);
	g_dbus_connection_close_sync (bus->app, NULL, &error);
	g_assert_no_error (error);
	g_dbus_connection_close_sync (bus->bar, NULL, &error);
	g_assert_no_error (error);
	g_object_unref (bus->app);
	g_object_unref (bus->bar);
	g_test_dbus_down (bus->daemon);
	g_object_unref (bus->daemon);
	g_free (bus);
}

GVariant *
ga_test_bus_call (GDBusConnection *from,
		  const char *name,
		  const char *path,
		  const char *interface,
		  const char *method,
		  GVariant *parameters,
		  GError **error)
{
	GAsyncResult *result = NULL;
	GVariant *reply;

	g_dbus_connection_call (from, name, path, interface, method, parameters, NULL,
				G_DBUS_CALL_FLAGS_NO_AUTO_START, 10000, NULL, ga_test_async_cb, &result);
	reply = g_dbus_connection_call_finish (from, ga_test_wait_result (&result), error);
	g_object_unref (result);
	return reply;
}

void
ga_test_bus_settle (GaTestBus *bus)
{
	GDBusConnection *connections[] = { bus->app, bus->bar };

	/* A message can cause another on the other connection, and that one a third. */
	for (int round = 0; round < 3; round++) {
		for (gsize i = 0; i < G_N_ELEMENTS (connections); i++) {
			g_autoptr(GError) error = NULL;
			g_autoptr(GVariant) reply =
				ga_test_bus_call (connections[i], "org.freedesktop.DBus", "/org/freedesktop/DBus",
						  "org.freedesktop.DBus", "GetId", NULL, &error);

			g_assert_no_error (error);
		}
		while (g_main_context_iteration (NULL, FALSE))
			;
	}
}
