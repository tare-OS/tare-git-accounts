/* SPDX-License-Identifier: MIT */

/* The start at login: the app itself, started with --background on a bus and
 * in a home of the test's own, with stand-ins for the top bar's watcher and
 * for the desktop's notifications. It opens no window, but GTK does not start
 * without a display: with none the test is skipped. */

#include "ga-test.h"

#include <glib/gstdio.h>

#define WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define NOTIFICATIONS_NAME "org.gtk.Notifications"
#define NOTIFICATIONS_PATH "/org/gtk/Notifications"

static const char desktop_xml[] =
	"<node><interface name='" WATCHER_NAME "'>"
	"<method name='RegisterStatusNotifierItem'><arg type='s' name='service' direction='in'/></method>"
	"</interface><interface name='" NOTIFICATIONS_NAME "'>"
	"<method name='AddNotification'><arg type='s' name='app_id' direction='in'/>"
	"<arg type='s' name='id' direction='in'/><arg type='a{sv}' name='notification' direction='in'/></method>"
	"<method name='RemoveNotification'><arg type='s' name='app_id' direction='in'/>"
	"<arg type='s' name='id' direction='in'/></method>"
	"</interface></node>";

static const char one_profile[] = "[git-accounts]\nversion=1\nactive=personal\n\n"
				  "[profile personal]\nname=Octo\nemail=octo@example.com\n"
				  "github-login=octo\ngithub-id=1\n";

#define LOGIN_ON "start-at-login=true\n"
#define GIT_IDENTITY "[user]\n\tname = Octo\n\temail = octo@example.com\n"
#define GIT_HELPER "[credential \"https://github.com\"]\n\thelper = !/usr/bin/gh auth git-credential\n"

#define GIT_IN_ORDER GIT_IDENTITY GIT_HELPER
#define ACCOUNTS(login, state) "{\"hosts\":{\"github.com\":[{\"active\":true,\"login\":\"" login "\"," state "}]}}"
#define REJECTED "\"state\":\"error\",\"error\":\"non-200 OK status code: 401 Unauthorized\""
#define NOT_REACHED "\"state\":\"error\",\"error\":\"dial tcp: lookup api.github.com: no such host\""

/* Where the display is, which the test's own bus takes out of the environment. */
static const char *const display_names[] = { "WAYLAND_DISPLAY", "DISPLAY", "XDG_RUNTIME_DIR" };
static char *display_values[G_N_ELEMENTS (display_names)];

typedef struct {
	char *path;
	GaTestHome *home;
	GaTestBus *bus;
	GDBusNodeInfo *info;
	guint objects[2];	/* the watcher, the notifications */
	guint owners[2];
	guint owned;		/* of the two names */
	guint registrations;
	guint notifications;
	char *action;		/* what a click on the last one does */
	GSubprocess *app;
	gboolean ended;
} Fixture;

/* What a start is given, whether the app is to stay, and what the notification
 * it sends is to do on a click: NULL when it is to send none. */
typedef struct {
	const char *settings;	/* lines of the app's settings that are not the default */
	const char *profiles;	/* the profiles file; NULL when there is none */
	const char *git_config;	/* ~/.gitconfig; NULL when there is none */
	gboolean no_git;
	const char *accounts;	/* what gh says of its accounts; NULL when there is no gh */
	gboolean asks_gh;
	gboolean stays;
	const char *notifies;
} Start;

static void
desktop_call (GDBusConnection *connection,
	      const char *sender,
	      const char *path,
	      const char *interface,
	      const char *method,
	      GVariant *parameters,
	      GDBusMethodInvocation *invocation,
	      gpointer data)
{
	Fixture *f = data;

	if (g_str_equal (method, "RegisterStatusNotifierItem"))
		f->registrations++;
	else if (g_str_equal (method, "AddNotification")) {
		g_autoptr(GVariant) notification = g_variant_get_child_value (parameters, 2);
		g_autoptr(GVariant) buttons =
			g_variant_lookup_value (notification, "buttons", G_VARIANT_TYPE ("aa{sv}"));

		/* It opens the window by a button, or by itself. */
		g_clear_pointer (&f->action, g_free);
		if (buttons != NULL) {
			g_autoptr(GVariant) button = NULL;

			g_assert_cmpuint (g_variant_n_children (buttons), ==, 1);
			button = g_variant_get_child_value (buttons, 0);
			g_assert_true (g_variant_lookup (button, "action", "s", &f->action));
		} else {
			g_assert_true (g_variant_lookup (notification, "default-action", "s", &f->action));
		}
		f->notifications++;
	}
	g_dbus_method_invocation_return_value (invocation, NULL);
}

static const GDBusInterfaceVTable desktop_vtable = { .method_call = desktop_call };

static void
name_acquired (GDBusConnection *connection,
	       const char *name,
	       gpointer data)
{
	((Fixture *) data)->owned++;
}

static gboolean
desktop_is_up (gpointer data)
{
	return ((Fixture *) data)->owned == 2;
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
	const Start *start = data;
	g_autoptr(GError) error = NULL;

	/* The bus first: the home has a PATH with no dbus-daemon in it. */
	f->path = g_strdup (g_getenv ("PATH"));
	f->bus = ga_test_bus_new ();
	f->home = ga_test_home_new (TRUE, start->accounts != NULL);
	if (start->accounts != NULL)
		ga_test_set_fake (f->home, "status.json", start->accounts);
	f->info = g_dbus_node_info_new_for_xml (desktop_xml, &error);
	g_assert_no_error (error);
	for (guint i = 0; i < 2; i++) {
		f->objects[i] = g_dbus_connection_register_object (
			f->bus->bar, i == 0 ? WATCHER_PATH : NOTIFICATIONS_PATH, f->info->interfaces[i],
			&desktop_vtable, f, NULL, &error);
		g_assert_no_error (error);
		f->owners[i] = g_bus_own_name_on_connection (f->bus->bar, f->info->interfaces[i]->name,
							     G_BUS_NAME_OWNER_FLAGS_NONE, name_acquired, NULL, f,
							     NULL);
	}
	g_assert_true (ga_test_wait (desktop_is_up, f, 10000));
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
has_notified_or_ended (gpointer data)
{
	return ((Fixture *) data)->notifications > 0 || has_ended (data);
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
	for (guint i = 0; i < 2; i++) {
		g_bus_unown_name (f->owners[i]);
		g_dbus_connection_unregister_object (f->bus->bar, f->objects[i]);
	}
	g_dbus_node_info_unref (f->info);
	ga_test_bus_free (f->bus);
	ga_test_home_free (f->home);
	g_setenv ("PATH", f->path, TRUE);
	g_free (f->path);
	g_free (f->action);
}

static void
start_app (Fixture *f)
{
	g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_NONE);
	g_autoptr(GError) error = NULL;

	/* What GTK warns of on some computer is not what is tested. */
	g_subprocess_launcher_unsetenv (launcher, "G_DEBUG");
	g_subprocess_launcher_setenv (launcher, "GSETTINGS_BACKEND", "keyfile", TRUE);
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++) {
		if (display_values[i] != NULL)
			g_subprocess_launcher_setenv (launcher, display_names[i], display_values[i], TRUE);
	}
	g_clear_object (&f->app);
	f->ended = FALSE;
	f->app = g_subprocess_launcher_spawn (launcher, &error, g_getenv ("GA_APP"), "--background", NULL);
	g_assert_no_error (error);
	g_subprocess_wait_async (f->app, NULL, ended_cb, f);
}

static void
test_start (Fixture *f,
	    gconstpointer data)
{
	const Start *start = data;

	if (start->settings != NULL) {
		g_autofree char *content = g_strdup_printf ("[dev/tareos/GitAccounts]\n%s", start->settings);
		write_config ("glib-2.0/settings", "keyfile", content);
	}
	if (start->profiles != NULL)
		write_config ("tare-git-accounts", "profiles.conf", start->profiles);
	if (start->git_config != NULL) {
		g_autofree char *path = g_build_filename (f->home->home, ".gitconfig", NULL);
		g_autoptr(GError) error = NULL;

		g_file_set_contents (path, start->git_config, -1, &error);
		g_assert_no_error (error);
	}
	if (start->no_git) {
		g_autofree char *git = g_build_filename (f->home->bin, "git", NULL);

		g_assert_cmpint (g_unlink (git), ==, 0);
	}

	start_app (f);
	if (start->stays) {
		g_assert_true (ga_test_wait (has_registered_or_ended, f, 20000));
		if (start->notifies != NULL)
			g_assert_true (ga_test_wait (has_notified_or_ended, f, 20000));
		/* Long enough to end, for an app that nothing holds, and for git
		 * to be looked at. */
		g_assert_false (ga_test_wait (has_ended, f, 1000));
		g_assert_cmpuint (f->registrations, ==, 1);
		g_assert_cmpuint (f->notifications, ==, start->notifies != NULL ? 1 : 0);
		g_assert_cmpstr (f->action, ==, start->notifies);
		if (start->accounts != NULL) {
			g_autofree char *calls = ga_test_get_fake (f->home, "calls");

			g_assert_cmpstr (calls, ==, start->asks_gh ? "auth status --json hosts\n" : NULL);
		}
		return;
	}

	/* The second login asks nobody again. */
	for (guint i = 0; i < 2; i++) {
		if (i > 0)
			start_app (f);
		g_assert_true (ga_test_wait (has_ended, f, 20000));
		g_assert_true (g_subprocess_get_successful (f->app));
		ga_test_bus_settle (f->bus);
		g_assert_cmpuint (f->notifications, ==, start->notifies != NULL ? 1 : 0);
		g_assert_cmpstr (f->action, ==, start->notifies);
	}
}

int
main (int argc,
      char **argv)
{
	static const Start starts[] = {
		/* Nobody has said yes yet. */
		{ .profiles = one_profile },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IDENTITY GIT_HELPER, .stays = TRUE },
		{ .settings = LOGIN_ON "status-icon=false\n", .profiles = one_profile },
		{ .notifies = "app.set-up" },
		{ .settings = LOGIN_ON, .notifies = "app.set-up" },
		{ .settings = "status-icon=false\nstart-at-login=false\n", .notifies = "app.set-up" },
		{ .settings = "setup-reminder=false\n" },
		/* Of a newer Git Accounts: somebody may well be set up. */
		{ .profiles = "[git-accounts]\nversion=2\n" },
		{ .settings = LOGIN_ON, .profiles = one_profile, .no_git = TRUE, .stays = TRUE, .notifies = "app.diagnostics" },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_HELPER, .stays = TRUE, .notifies = "app.diagnostics" },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IDENTITY, .stays = TRUE, .notifies = "app.diagnostics" },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = "[user\n", .stays = TRUE, .notifies = "app.diagnostics" },
		{ .settings = LOGIN_ON "check-git=false\n", .profiles = one_profile, .no_git = TRUE, .stays = TRUE },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IN_ORDER, .accounts = ACCOUNTS ("octo", REJECTED), .asks_gh = TRUE, .stays = TRUE, .notifies = "app.profiles" },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IN_ORDER, .accounts = ACCOUNTS ("octo", "\"state\":\"success\""), .asks_gh = TRUE, .stays = TRUE },
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IN_ORDER, .accounts = ACCOUNTS ("octo", NOT_REACHED), .asks_gh = TRUE, .stays = TRUE },
		/* An account of gh that is not set up here. */
		{ .settings = LOGIN_ON, .profiles = one_profile, .git_config = GIT_IN_ORDER, .accounts = ACCOUNTS ("hubot", REJECTED), .asks_gh = TRUE, .stays = TRUE },
		{ .settings = LOGIN_ON "check-sign-in=false\n", .profiles = one_profile, .git_config = GIT_IN_ORDER, .accounts = ACCOUNTS ("octo", REJECTED), .stays = TRUE },
	};
	static const char *const names[] = {
		"default",
		"login-on",
		"icon-off",
		"no-profile",
		"no-profile/login-on",
		"no-profile/others-off",
		"no-profile/question-off",
		"unusable-file",
		"check/no-git",
		"check/no-identity",
		"check/no-helper",
		"check/broken-config",
		"check/off",
		"sign-in/rejected",
		"sign-in/valid",
		"sign-in/not-reached",
		"sign-in/no-profile",
		"sign-in/off",
	};
	int status;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("WAYLAND_DISPLAY") == NULL && g_getenv ("DISPLAY") == NULL) {
		g_print ("1..0 # SKIP there is no display\n");
		return 0;
	}
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++)
		display_values[i] = g_strdup (g_getenv (display_names[i]));

	G_STATIC_ASSERT (G_N_ELEMENTS (starts) == G_N_ELEMENTS (names));
	for (guint i = 0; i < G_N_ELEMENTS (starts); i++) {
		g_autofree char *path = g_strconcat ("/login-start/", names[i], NULL);

		g_test_add (path, Fixture, &starts[i], set_up, test_start, tear_down);
	}
	status = g_test_run ();
	for (guint i = 0; i < G_N_ELEMENTS (display_names); i++)
		g_free (display_values[i]);
	return status;
}
