/* SPDX-License-Identifier: MIT */

/* The start at login: the app itself, started with --background on a bus and
 * in a home of the test's own, with a stand-in for the top bar's watcher. It
 * opens no window, but GTK does not start without a display: with none the
 * test is skipped. */

#include "ga-test.h"

#include <glib/gstdio.h>

#define WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"

static const char watcher_xml[] =
	"<node><interface name='" WATCHER_NAME "'>"
	"<method name='RegisterStatusNotifierItem'><arg type='s' name='service' direction='in'/></method>"
	"</interface></node>";

static const char one_profile[] = "[git-accounts]\nversion=1\nactive=personal\n\n"
				  "[profile personal]\nname=Octo\nemail=octo@example.com\n"
				  "github-login=octo\ngithub-id=1\n";

/* Where the display is, which the test's own bus takes out of the environment. */
static const char *const display_names[] = { "WAYLAND_DISPLAY", "DISPLAY", "XDG_RUNTIME_DIR" };
static char *display_values[G_N_ELEMENTS (display_names)];

typedef struct {
	char *path;
	GaTestHome *home;
	GaTestBus *bus;
	GDBusNodeInfo *watcher_info;
	guint watcher_object;
	guint watcher_owner;
	gboolean watcher_owns;
	guint registrations;
	GSubprocess *app;
	gboolean ended;
} Fixture;

/* What a start is given, and whether the app is to stay. */
typedef struct {
	const char *settings;	/* lines of the app's settings that are not the default */
	gboolean with_profile;
	gboolean stays;
} Start;

static void
watcher_call (GDBusConnection *connection,
	      const char *sender,
	      const char *path,
	      const char *interface,
	      const char *method,
	      GVariant *parameters,
	      GDBusMethodInvocation *invocation,
	      gpointer data)
{
	((Fixture *) data)->registrations++;
	g_dbus_method_invocation_return_value (invocation, NULL);
}

static const GDBusInterfaceVTable watcher_vtable = { .method_call = watcher_call };

static void
watcher_acquired (GDBusConnection *connection,
		  const char *name,
		  gpointer data)
{
	((Fixture *) data)->watcher_owns = TRUE;
}

static gboolean
watcher_is_up (gpointer data)
{
	return ((Fixture *) data)->watcher_owns;
}

static void
write_config (const char *folder,
	      const char *name,
	      const char *content)
{
	g_autofree char *dir = g_build_filename (g_getenv ("XDG_CONFIG_HOME"), folder, NULL);
	g_autofree char *path = g_build_filename (dir, name, NULL);
	g_autoptr(GError) error = NULL;

	g_assert_cmpint (g_mkdir_with_parents (dir, 0700), ==, 0);
	g_file_set_contents (path, content, -1, &error);
	g_assert_no_error (error);
}

static void
set_up (Fixture *f,
	gconstpointer data)
{
	g_autoptr(GError) error = NULL;

	/* The bus first: the home has a PATH with no dbus-daemon in it. */
	f->path = g_strdup (g_getenv ("PATH"));
	f->bus = ga_test_bus_new ();
	f->home = ga_test_home_new (FALSE, FALSE);
	f->watcher_info = g_dbus_node_info_new_for_xml (watcher_xml, &error);
	g_assert_no_error (error);
	f->watcher_object =
		g_dbus_connection_register_object (f->bus->bar, WATCHER_PATH, f->watcher_info->interfaces[0],
						   &watcher_vtable, f, NULL, &error);
	g_assert_no_error (error);
	f->watcher_owner = g_bus_own_name_on_connection (f->bus->bar, WATCHER_NAME, G_BUS_NAME_OWNER_FLAGS_NONE,
							 watcher_acquired, NULL, f, NULL);
	g_assert_true (ga_test_wait (watcher_is_up, f, 10000));
}

static void
ended_cb (GObject *source,
	  GAsyncResult *result,
	  gpointer data)
{
	g_autoptr(GError) error = NULL;

	g_subprocess_wait_finish (G_SUBPROCESS (source), result, &error);
	g_assert_no_error (error);
	((Fixture *) data)->ended = TRUE;
}

static gboolean
has_ended (gpointer data)
{
	return ((Fixture *) data)->ended;
}

static gboolean
has_registered_or_ended (gpointer data)
{
	return ((Fixture *) data)->registrations > 0 || has_ended (data);
}

static void
tear_down (Fixture *f,
	   gconstpointer data)
{
	if (f->app != NULL && !f->ended) {
		g_subprocess_force_exit (f->app);
		g_assert_true (ga_test_wait (has_ended, f, 10000));
	}
	g_clear_object (&f->app);
	g_bus_unown_name (f->watcher_owner);
	g_dbus_connection_unregister_object (f->bus->bar, f->watcher_object);
	g_dbus_node_info_unref (f->watcher_info);
	ga_test_bus_free (f->bus);
	ga_test_home_free (f->home);
	g_setenv ("PATH", f->path, TRUE);
	g_free (f->path);
}

static void
test_start (Fixture *f,
	    gconstpointer data)
{
	const Start *start = data;
	g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_NONE);
	g_autoptr(GError) error = NULL;

	if (start->settings != NULL) {
		g_autofree char *content = g_strdup_printf ("[dev/tareos/GitAccounts]\n%s", start->settings);
		write_config ("glib-2.0/settings", "keyfile", content);
	}
	if (start->with_profile)
		write_config ("tare-git-accounts", "profiles.conf", one_profile);

	/* What GTK warns of on some computer is not what is tested. */
	g_subprocess_launcher_unsetenv (launcher, "G_DEBUG");
	g_subprocess_launcher_setenv (launcher, "GSETTINGS_BACKEND", "keyfile", TRUE);
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++) {
		if (display_values[i] != NULL)
			g_subprocess_launcher_setenv (launcher, display_names[i], display_values[i], TRUE);
	}
	f->app = g_subprocess_launcher_spawn (launcher, &error, g_getenv ("GA_APP"), "--background", NULL);
	g_assert_no_error (error);
	g_subprocess_wait_async (f->app, NULL, ended_cb, f);

	if (start->stays) {
		g_assert_true (ga_test_wait (has_registered_or_ended, f, 20000));
		/* Long enough to end, for an app that nothing holds. */
		g_assert_false (ga_test_wait (has_ended, f, 1000));
		g_assert_cmpuint (f->registrations, ==, 1);
	} else {
		g_assert_true (ga_test_wait (has_ended, f, 20000));
		g_assert_true (g_subprocess_get_successful (f->app));
	}
}

int
main (int argc,
      char **argv)
{
	static const Start by_default = { NULL, TRUE, TRUE };
	static const Start login_off = { "start-at-login=false\n", TRUE, FALSE };
	static const Start icon_off = { "status-icon=false\n", TRUE, FALSE };
	static const Start nobody = { NULL, FALSE, FALSE };
	int status;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("WAYLAND_DISPLAY") == NULL && g_getenv ("DISPLAY") == NULL) {
		g_print ("1..0 # SKIP there is no display\n");
		return 0;
	}
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++)
		display_values[i] = g_strdup (g_getenv (display_names[i]));

#define ADD(path, start) g_test_add (path, Fixture, start, set_up, test_start, tear_down)
	ADD ("/login-start/default", &by_default);
	ADD ("/login-start/login-off", &login_off);
	ADD ("/login-start/icon-off", &icon_off);
	ADD ("/login-start/no-profile", &nobody);
#undef ADD
	status = g_test_run ();
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++)
		g_free (display_values[i]);
	return status;
}
