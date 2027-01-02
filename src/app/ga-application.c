/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-application.h"

#include <glib/gi18n.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "ga-gh.h"
#include "ga-git.h"
#include "ga-session.h"
#include "ga-status-item.h"
#include "ga-window.h"

/* How long a start at login waits for something that shows icons: the
 * shell's extensions can come after the apps it starts. */
#define WATCHER_WAIT_SECONDS 30

/* The notification that asks a new user whether to set git up. */
#define QUESTION_ID "set-up"
/* The one that says what the check of git at login found. */
#define CHECK_ID "check-git"
/* The one that says which sign-ins GitHub no longer takes. */
#define SIGN_IN_ID "sign-in-expired"

/* How often GitHub is asked about the sign-ins, and how soon again when it
 * did not answer, as at a login before the network is up. */
#define SIGN_IN_CHECK_SECONDS (60 * 60)
#define SIGN_IN_RETRY_SECONDS (5 * 60)

/* How long after the window went the memory it had is given back: it is
 * freed as the window is destroyed, and in what the main loop runs next. */
#define TRIM_SECONDS 2

struct _GaApplication {
	AdwApplication parent_instance;

	GSettings	*settings;
	GaGithub	*github;
	GaSession	*session;
	GaWindow	*window;

	GaStatusItem	*item;		/* the icon in the top bar; NULL without a session bus */
	gboolean	 was_registered;	/* the icon has been in a bar since the app started */
	guint		 waiting;	/* the timer of a start at login, while it waits */
	guint		 trimming;	/* the timer of a window that went, until its memory is given back */
	GCancellable	*checking;	/* git is looked at, after a start at login */
	guint		 sign_in_timer;	/* until GitHub is asked about the sign-ins again */
	GCancellable	*asking;	/* GitHub is being asked about them */
	GHashTable	*expired;	/* the logins that were warned of: a set */
	gboolean	 holding;	/* the app keeps itself running without a window */
	char		*menu_switch;	/* the profile a click in the menu asked for */
};

G_DEFINE_FINAL_TYPE (GaApplication, ga_application, ADW_TYPE_APPLICATION)

static gboolean
trim_cb (gpointer user_data)
{
	GaApplication *self = user_data;

	self->trimming = 0;
#ifdef __GLIBC__
	malloc_trim (0);
#endif
	return G_SOURCE_REMOVE;
}

/* The app can go on for days without its window, for the icon in the top
 * bar. What the window had is free by then, but the C library keeps it for
 * the next one unless it is told to give it back to the system. */
static void
window_destroyed_cb (GaApplication *self)
{
	g_clear_handle_id (&self->trimming, g_source_remove);
	self->trimming = g_timeout_add_seconds (TRIM_SECONDS, trim_cb, self);
}

/* Shows the window, making it when there is none. The token is the one a
 * click in the top bar came with: with it the window may come to the front. */
static void
show_window (GaApplication *self,
	     const char *token)
{
	if (self->window == NULL) {
		/* The new window uses what the last one left. */
		g_clear_handle_id (&self->trimming, g_source_remove);
		self->window = ga_window_new (GTK_APPLICATION (self), self->session, self->settings, self->item);
		g_object_add_weak_pointer (G_OBJECT (self->window), (gpointer *) &self->window);
		g_signal_connect_swapped (self->window, "destroy", G_CALLBACK (window_destroyed_cb), self);
		ga_session_refresh (self->session);
		/* The window has what they are about. */
		g_application_withdraw_notification (G_APPLICATION (self), QUESTION_ID);
		g_application_withdraw_notification (G_APPLICATION (self), CHECK_ID);
		g_application_withdraw_notification (G_APPLICATION (self), SIGN_IN_ID);
	}
	if (token != NULL)
		gtk_window_set_startup_id (GTK_WINDOW (self->window), token);
	gtk_window_present (GTK_WINDOW (self->window));
}

static gboolean
has_profile (GaApplication *self)
{
	return ga_profile_store_get_profiles (ga_session_get_store (self->session))->len > 0;
}

static void
stop_sign_in_check (GaApplication *self)
{
	g_clear_handle_id (&self->sign_in_timer, g_source_remove);
	g_cancellable_cancel (self->asking);
	g_clear_object (&self->asking);
}

/* Says which sign-ins of the profiles are over, once for each: again only
 * when it was put right in between, or after the next login. FALSE when
 * GitHub was not reached for one of them. */
static gboolean
warn_of_expired (GaApplication *self,
		 GPtrArray *accounts)
{
	GaProfileStore *store = ga_session_get_store (self->session);
	GHashTable *expired = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GString) logins = g_string_new (NULL);
	gboolean reached = TRUE;
	gboolean news = FALSE;

	for (guint i = 0; i < accounts->len; i++) {
		const GaAccount *account = accounts->pdata[i];
		gboolean known = g_hash_table_contains (self->expired, account->login);

		if (ga_profile_store_find_login (store, account->login) == NULL)
			continue;
		if (!account->valid && !account->rejected)
			reached = FALSE;
		/* What was so stays so until GitHub says otherwise. */
		if (account->valid || (!account->rejected && !known))
			continue;
		g_hash_table_add (expired, g_strdup (account->login));
		g_string_append_printf (logins, "%s%s", logins->len > 0 ? ", " : "", account->login);
		if (!known)
			news = TRUE;
	}
	g_hash_table_unref (self->expired);
	self->expired = expired;

	if (logins->len == 0) {
		/* One of a login before can still be there. */
		if (reached)
			g_application_withdraw_notification (G_APPLICATION (self), SIGN_IN_ID);
	} else if (news) {
		g_autoptr(GNotification) notification = g_notification_new (_("GitHub sign-in expired"));
		/* Translators: %s is the login of a GitHub account, or several with commas between them. */
		g_autofree char *body = g_strdup_printf (_("GitHub no longer takes the sign-in of %s. Sign in again to push and pull."),
							 logins->str);

		g_notification_set_body (notification, body);
		g_notification_set_default_action (notification, "app.profiles");
		g_application_send_notification (G_APPLICATION (self), SIGN_IN_ID, notification);
	}
	return reached;
}

static void plan_sign_in_check (GaApplication *self, guint seconds);

static void
sign_ins_cb (GObject *source,
	     GAsyncResult *result,
	     gpointer user_data)
{
	g_autoptr(GPtrArray) accounts = NULL;
	g_autoptr(GError) error = NULL;
	gboolean answered = ga_github_get_accounts_finish (GA_GITHUB (source), result, &accounts, &error);
	GaApplication *self;

	/* The check was stopped, and the app may have ended. */
	if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	self = user_data;
	g_clear_object (&self->asking);
	/* A gh that fails is not a sign-in that is over: the window says it. */
	answered = answered && warn_of_expired (self, accounts);
	plan_sign_in_check (self, answered ? SIGN_IN_CHECK_SECONDS : SIGN_IN_RETRY_SECONDS);
}

static gboolean
sign_in_timer_cb (gpointer user_data)
{
	GaApplication *self = user_data;

	self->sign_in_timer = 0;
	self->asking = g_cancellable_new ();
	/* Not through the session: it only reads, and the window and the menu
	 * are to go on as they are. */
	ga_github_get_accounts_async (self->github, self->asking, sign_ins_cb, self);
	return G_SOURCE_REMOVE;
}

/* Asks GitHub about the sign-ins in so many seconds, in place of what was
 * planned, while the app keeps itself running. */
static void
plan_sign_in_check (GaApplication *self,
		    guint seconds)
{
	stop_sign_in_check (self);
	if (self->holding && g_settings_get_boolean (self->settings, "check-sign-in"))
		self->sign_in_timer = g_timeout_add_seconds (seconds, sign_in_timer_cb, self);
}

static void
check_sign_in_changed_cb (GSettings *settings,
			  const char *key,
			  GaApplication *self)
{
	plan_sign_in_check (self, SIGN_IN_CHECK_SECONDS);
}

/* The app stays without a window exactly while the icon is wanted, there is
 * a profile for it to show, and the icon is in a bar, was in one, or is given
 * the time to get there. With the icon gone for a moment, as when the shell
 * restarts, the app is to be there when the bar is back. */
static void
update_hold (GaApplication *self)
{
	gboolean shown = self->item != NULL &&
			 (self->was_registered || ga_status_item_get_registered (self->item));
	gboolean wanted = g_settings_get_boolean (self->settings, "status-icon") && has_profile (self) &&
			  (shown || self->waiting != 0);

	if (wanted == self->holding)
		return;
	self->holding = wanted;
	plan_sign_in_check (self, SIGN_IN_CHECK_SECONDS);
	if (wanted)
		g_application_hold (G_APPLICATION (self));
	else
		g_application_release (G_APPLICATION (self));
}

/* The menu of the icon: the profiles, of which the one in use is marked, or
 * the way to sign in; then the window and the way out. No profile is marked
 * while git has one's name and email and gh uses the account of another. */
static void
update_menu (GaApplication *self)
{
	GaProfileStore *store = ga_session_get_store (self->session);
	GPtrArray *profiles = ga_profile_store_get_profiles (store);
	const GaProfile *active = ga_session_is_out_of_step (self->session) ? NULL :
								       ga_profile_store_get_active (store);
	g_autoptr(GArray) entries = g_array_new (FALSE, TRUE, sizeof (GaMenuEntry));
	g_autoptr(GPtrArray) strings = g_ptr_array_new_with_free_func (g_free);
	GaMenuEntry entry;

	if (self->item == NULL)
		return;

	for (guint i = 0; i < profiles->len; i++) {
		const GaProfile *profile = profiles->pdata[i];
		const char *name = profile->name != NULL ? profile->name :
				   profile->github_login != NULL ? profile->github_login : profile->id;
		char *action = g_strconcat ("profile:", profile->id, NULL);
		char *label = profile->github_login != NULL && !g_str_equal (name, profile->github_login) ?
				      /* Translators: an entry of the top-bar menu: a person's name, then their GitHub login. */
				      g_strdup_printf (_("%s (%s)"), name, profile->github_login) :
				      g_strdup (name);

		g_ptr_array_add (strings, action);
		g_ptr_array_add (strings, label);
		entry = (GaMenuEntry) {
			action, label, TRUE,
			active != NULL && g_str_equal (active->id, profile->id) ? GA_MENU_MARK_ON : GA_MENU_MARK_OFF,
		};
		g_array_append_val (entries, entry);
	}
	if (profiles->len == 0) {
		entry = (GaMenuEntry) { "sign-in", _("Sign In…"), TRUE, GA_MENU_MARK_NONE };
		g_array_append_val (entries, entry);
	}
	entry = (GaMenuEntry) { NULL, NULL, TRUE, GA_MENU_MARK_NONE };
	g_array_append_val (entries, entry);
	entry = (GaMenuEntry) { "open", _("Open Git Accounts"), TRUE, GA_MENU_MARK_NONE };
	g_array_append_val (entries, entry);
	entry = (GaMenuEntry) { "quit", _("Quit"), TRUE, GA_MENU_MARK_NONE };
	g_array_append_val (entries, entry);

	ga_dbus_menu_set_entries (ga_status_item_get_menu (self->item), (const GaMenuEntry *) entries->data,
				  entries->len);
}

/* From the icon: the bar gave what lets the window come to the front. */
static void
show_window_from_bar (GaApplication *self)
{
	g_autofree char *token = ga_status_item_take_token (self->item);

	show_window (self, token);
}

/* A switch asked from the menu has nobody looking at a window: one that did
 * not end on the profile asked for shows the window, which says why. */
static void
menu_switch_ended (GaApplication *self)
{
	GaState state = ga_session_get_state (self->session);
	const GaProfile *in_use;
	gboolean switched;

	if (self->menu_switch == NULL || state == GA_STATE_LOADING || state == GA_STATE_SWITCHING)
		return;
	in_use = ga_session_get_profile_in_use (self->session);
	switched = state == GA_STATE_SIGNED_IN && in_use != NULL && g_str_equal (in_use->id, self->menu_switch) &&
		   !ga_session_is_out_of_step (self->session) && ga_session_get_error (self->session) == NULL;
	g_clear_pointer (&self->menu_switch, g_free);
	if (!switched)
		show_window_from_bar (self);
}

static void
menu_activated_cb (GaDbusMenu *menu,
		   const char *action,
		   GaApplication *self)
{
	if (g_str_equal (action, "quit"))
		g_application_quit (G_APPLICATION (self));
	else if (g_str_equal (action, "open") || g_str_equal (action, "sign-in"))
		show_window_from_bar (self);
	else if (g_str_has_prefix (action, "profile:")) {
		const char *id = action + strlen ("profile:");
		GaState state = ga_session_get_state (self->session);
		const GaProfile *in_use = ga_session_get_profile_in_use (self->session);

		/* The one in use already: there is nothing to do, and nothing
		 * to show. */
		if (state == GA_STATE_SIGNED_IN && in_use != NULL && g_str_equal (in_use->id, id) &&
		    !ga_session_is_out_of_step (self->session))
			return;
		/* Something else is going on, or nothing can switch: the window
		 * says what. */
		if (state != GA_STATE_LOADING && state != GA_STATE_SIGNED_IN && state != GA_STATE_FOUND_ACCOUNT) {
			show_window_from_bar (self);
			return;
		}
		g_free (self->menu_switch);
		self->menu_switch = g_strdup (id);
		ga_session_switch (self->session, id);
		/* A switch that did not start has ended. */
		menu_switch_ended (self);
	}
}

static void
stop_waiting (GaApplication *self)
{
	if (self->waiting != 0) {
		g_source_remove (self->waiting);
		self->waiting = 0;
	}
}

static void
registered_cb (GaStatusItem *item,
	       GParamSpec *pspec,
	       GaApplication *self)
{
	if (ga_status_item_get_registered (item)) {
		self->was_registered = TRUE;
		stop_waiting (self);
	}
	update_hold (self);
}

static gboolean
waited_cb (gpointer user_data)
{
	GaApplication *self = user_data;

	/* Nothing shows icons here: without one the app is not to stay. */
	self->waiting = 0;
	update_hold (self);
	return G_SOURCE_REMOVE;
}

static void
status_icon_changed_cb (GSettings *settings,
			const char *key,
			GaApplication *self)
{
	if (self->item != NULL)
		ga_status_item_set_enabled (self->item, g_settings_get_boolean (settings, key));
	update_hold (self);
}

static void
session_changed_cb (GaSession *session,
		    GaApplication *self)
{
	update_menu (self);
	update_hold (self);
	menu_switch_ended (self);
}

static void
about_cb (GSimpleAction *action,
	  GVariant *parameter,
	  gpointer user_data)
{
	GaApplication *self = user_data;
	AdwAboutDialog *about = g_object_new (ADW_TYPE_ABOUT_DIALOG,
					      "application-name", _("Git Accounts"),
					      "application-icon", APP_ID,
					      "version", VERSION,
					      "developer-name", "Tare",
					      "copyright", "© 2026 Miguel Mariz",
					      "license-type", GTK_LICENSE_MIT_X11,
					      "website", "https://github.com/tare-OS/tare-git-accounts",
					      "issue-url", "https://github.com/tare-OS/tare-git-accounts/issues",
					      NULL);

	/* The icon in the top bar is Git's logo: its licence asks that its
	 * author is named, and its owners that nobody is led to think that
	 * this is their app. */
	adw_about_dialog_add_legal_section (about, _("Top-Bar Icon"), "Git Logo by Jason Long", GTK_LICENSE_CUSTOM,
					    _("Licensed under the Creative Commons Attribution 3.0 Unported License: "
					      "https://creativecommons.org/licenses/by/3.0/\n\n"
					      "Shown in one colour. Git and the Git logo are trademarks of Software "
					      "Freedom Conservancy, held for the Git project. Git Accounts is not part "
					      "of the Git project and is not endorsed by it."));
	adw_dialog_present (ADW_DIALOG (about), GTK_WIDGET (self->window));
}

/* The list of the shortcuts, as other apps have it in their main menu. Each
 * line has the keys that set_shortcuts() gave its action. */
static void
shortcuts_cb (GSimpleAction *action,
	      GVariant *parameter,
	      gpointer user_data)
{
	GaApplication *self = user_data;
	AdwShortcutsSection *section;
	AdwDialog *dialog;

	/* The shortcut works under a dialog too: one is enough. */
	if (self->window == NULL ||
	    adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (self->window)) != NULL)
		return;

	dialog = adw_shortcuts_dialog_new ();
	section = adw_shortcuts_section_new (_("Profiles"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Switch to Next Profile"),
										"win.next-profile"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Check Again"), "win.refresh"));
	adw_shortcuts_dialog_add (ADW_SHORTCUTS_DIALOG (dialog), section);

	section = adw_shortcuts_section_new (_("General"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Settings"), "win.settings"));
	/* GTK's own, for the menu that is the window's primary one. */
	adw_shortcuts_section_add (section, adw_shortcuts_item_new (_("Main Menu"), "F10"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Keyboard Shortcuts"),
										"app.shortcuts"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Close Window"), "window.close"));
	adw_shortcuts_section_add (section, adw_shortcuts_item_new_from_action (_("Quit"), "app.quit"));
	adw_shortcuts_dialog_add (ADW_SHORTCUTS_DIALOG (dialog), section);

	adw_dialog_present (dialog, GTK_WIDGET (self->window));
}

static void
quit_cb (GSimpleAction *action,
	 GVariant *parameter,
	 gpointer user_data)
{
	g_application_quit (G_APPLICATION (user_data));
}

/* The button of the question at login. */
static void
set_up_cb (GSimpleAction *action,
	   GVariant *parameter,
	   gpointer user_data)
{
	show_window (GA_APPLICATION (user_data), NULL);
}

/* A click on the word of a sign-in that is over: the page has "Sign In Again". */
static void
profiles_cb (GSimpleAction *action,
	     GVariant *parameter,
	     gpointer user_data)
{
	GaApplication *self = user_data;

	show_window (self, NULL);
	ga_window_show_profiles (self->window);
}

/* A click on what the check of git found. */
static void
diagnostics_cb (GSimpleAction *action,
		GVariant *parameter,
		gpointer user_data)
{
	GaApplication *self = user_data;

	show_window (self, NULL);
	ga_window_show_diagnostics (self->window);
}

/* The little that libadwaita has no class for. The colours are the
 * system's, so light, dark and the accent are followed. The accent is in
 * three places and no more: around the picture of the account in use, on
 * the code of a sign-in, and beside the page that is open. */
static void
load_style (void)
{
	static const char css[] =
		".ga-card { padding: 16px; }"
		".ga-header-icon { min-width: 0; min-height: 0; padding: 6px; margin: -6px; }"
		".ga-header-icon image { -gtk-icon-size: 12px; }"
		".ga-code { font-family: monospace; font-size: 2.2em; font-weight: 800; letter-spacing: 0.06em;"
		" color: @accent_color; }"
		".ga-current > avatar { outline: 2px solid @accent_color; outline-offset: 2px; }"
		".ga-pages row:selected { background-image: linear-gradient(@accent_color, @accent_color);"
		" background-repeat: no-repeat; background-size: 3px 50%; background-position: left center; }"
		".ga-pages row:selected:dir(rtl) { background-position: right center; }"
		".ga-notice { background-color: alpha(@warning_color, 0.12); }"
		".ga-pill { padding: 3px 10px; border-radius: 999px; font-size: 0.85em; font-weight: 700; }"
		".ga-pill.success { color: @success_color; background-color: alpha(@success_color, 0.15); }"
		".ga-pill.warning { color: @warning_color; background-color: alpha(@warning_color, 0.15); }"
		".ga-pill.neutral { background-color: alpha(currentColor, 0.1); }";
	g_autoptr(GtkCssProvider) provider = gtk_css_provider_new ();
	GdkDisplay *display = gdk_display_get_default ();

	if (display == NULL)
		return;
	gtk_css_provider_load_from_string (provider, css);
	gtk_style_context_add_provider_for_display (display, GTK_STYLE_PROVIDER (provider),
						    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

static const GActionEntry actions[] = {
	{ "about", about_cb },
	{ "shortcuts", shortcuts_cb },
	{ "quit", quit_cb },
	{ "set-up", set_up_cb },
	{ "profiles", profiles_cb },
	{ "diagnostics", diagnostics_cb },
};

/* The keyboard's shortcuts, which shortcuts_cb() lists. Closing the window
 * leaves the icon in the top bar, when it is on; quitting takes it too. */
static void
set_shortcuts (GtkApplication *application)
{
	static const struct {
		const char	*action;
		const char	*accels[3];
	} shortcuts[] = {
		{ "app.quit", { "<Control>q" } },
		{ "app.shortcuts", { "<Control>question" } },
		{ "window.close", { "<Control>w" } },
		{ "win.settings", { "<Control>comma" } },
		{ "win.refresh", { "F5", "<Control>r" } },
		{ "win.next-profile", { "<Control><Shift>p" } },
	};

	for (guint i = 0; i < G_N_ELEMENTS (shortcuts); i++)
		gtk_application_set_accels_for_action (application, shortcuts[i].action, shortcuts[i].accels);
}

static void
ga_application_startup (GApplication *application)
{
	GaApplication *self = GA_APPLICATION (application);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GaProfileStore) store = ga_profile_store_new (NULL);
	GDBusConnection *connection;

	G_APPLICATION_CLASS (ga_application_parent_class)->startup (application);

	g_set_application_name (_("Git Accounts"));
	load_style ();
	gtk_window_set_default_icon_name (APP_ID);
	self->settings = g_settings_new (APP_ID);
	self->github = GA_GITHUB (g_object_ref (gh));
	self->session = ga_session_new (self->github, store);
	g_action_map_add_action_entries (G_ACTION_MAP (self), actions, G_N_ELEMENTS (actions), self);
	set_shortcuts (GTK_APPLICATION (self));
	g_signal_connect (self->session, "changed", G_CALLBACK (session_changed_cb), self);
	g_signal_connect (self->settings, "changed::status-icon", G_CALLBACK (status_icon_changed_cb), self);
	g_signal_connect (self->settings, "changed::check-sign-in", G_CALLBACK (check_sign_in_changed_cb), self);

	/* The icon is on the connection that has the app's name. */
	connection = g_application_get_dbus_connection (application);
	if (connection != NULL) {
		self->item = ga_status_item_new (connection, APP_ID, APP_ID "-symbolic", ICONDIR, _("Git Accounts"));
		g_signal_connect (ga_status_item_get_menu (self->item), "activated",
				  G_CALLBACK (menu_activated_cb), self);
		g_signal_connect_swapped (self->item, "activate", G_CALLBACK (show_window_from_bar), self);
		g_signal_connect (self->item, "notify::registered", G_CALLBACK (registered_cb), self);
		update_menu (self);
		ga_status_item_set_enabled (self->item, g_settings_get_boolean (self->settings, "status-icon"));
	}
}

static void
ga_application_activate (GApplication *application)
{
	show_window (GA_APPLICATION (application), NULL);
}

/* Asks a new user, once, whether to set git and GitHub up. A file that cannot
 * be used may have somebody in it: the window says what is wrong with it. A
 * click, on the button or beside it, starts the app again, by its name on the
 * bus, and opens the window. */
static void
ask_once (GaApplication *self)
{
	g_autoptr(GNotification) notification = NULL;

	if (!g_settings_get_boolean (self->settings, "setup-reminder") || has_profile (self) ||
	    ga_profile_store_get_problem (ga_session_get_store (self->session)) != NULL)
		return;

	notification = g_notification_new (_("Set up git and GitHub?"));
	g_notification_set_body (notification, _("Sign in once, and git is ready to push and puts your name on your commits."));
	g_notification_add_button (notification, _("Set Up"), "app.set-up");
	g_application_send_notification (G_APPLICATION (self), QUESTION_ID, notification);
	g_settings_set_boolean (self->settings, "setup-reminder", FALSE);
	/* The app ends right after this. */
	g_settings_sync ();
}

/* The end of the check of git. What is in order is not said. */
static void
check_ended (GaApplication *self,
	     const char *problem)
{
	g_autoptr(GNotification) notification = NULL;

	g_clear_object (&self->checking);
	if (problem == NULL) {
		/* One of a login before can still be there. */
		g_application_withdraw_notification (G_APPLICATION (self), CHECK_ID);
		return;
	}
	notification = g_notification_new (_("Git needs attention"));
	g_notification_set_body (notification, problem);
	g_notification_set_default_action (notification, "app.diagnostics");
	g_application_send_notification (G_APPLICATION (self), CHECK_ID, notification);
}

static void
check_uses_gh_cb (GObject *source,
		  GAsyncResult *result,
		  gpointer user_data)
{
	g_autoptr(GError) error = NULL;
	gboolean uses = FALSE;

	ga_git_uses_gh_finish (result, &uses, &error);
	/* Only the end of the app cancels: there is no app to tell then. */
	if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	check_ended (user_data, error != NULL ? error->message :
				uses ? NULL :
				       _("It does not use GitHub CLI for github.com, so a push may ask for a password."));
}

static void
check_identity_cb (GObject *source,
		   GAsyncResult *result,
		   gpointer user_data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) identity = ga_git_get_identity_finish (result, &error);
	GaApplication *self;

	if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	self = user_data;
	if (identity == NULL)
		check_ended (self, error->message);
	else if (identity->name == NULL || identity->email == NULL)
		check_ended (self, identity->name != NULL ? _("It has no email for your commits.") :
				   identity->email != NULL ? _("It has no name for your commits.") :
							     _("It has no name and no email for your commits."));
	else
		ga_git_uses_gh_async (self->checking, check_uses_gh_cb, self);
}

/* Looks at git's settings, and at nothing that needs gh or the network, which
 * may not be up yet. */
static void
check_git (GaApplication *self)
{
	if (self->checking != NULL || !g_settings_get_boolean (self->settings, "check-git"))
		return;
	self->checking = g_cancellable_new ();
	ga_git_get_identity_async (self->checking, check_identity_cb, self);
}

static int
ga_application_command_line (GApplication *application,
			     GApplicationCommandLine *command_line)
{
	GaApplication *self = GA_APPLICATION (application);
	GVariantDict *options = g_application_command_line_get_options_dict (command_line);

	if (!g_variant_dict_contains (options, "background")) {
		show_window (self, NULL);
		return 0;
	}

	/* The start at login. An app that is running already has nothing to do;
	 * one that is not to start then, has no icon to show, or nobody to show
	 * it for, ends here, since nothing holds it. It has run neither git nor
	 * gh. */
	if (g_application_command_line_get_is_remote (command_line))
		return 0;
	ask_once (self);
	if (self->item == NULL || !g_settings_get_boolean (self->settings, "start-at-login") ||
	    !g_settings_get_boolean (self->settings, "status-icon") || !has_profile (self))
		return 0;
	if (!ga_status_item_get_registered (self->item) && self->waiting == 0)
		self->waiting = g_timeout_add_seconds (WATCHER_WAIT_SECONDS, waited_cb, self);
	update_hold (self);
	/* The menu comes from the profiles file, and the window asks gh when
	 * it opens. At login gh is run only to look at the sign-ins. */
	check_git (self);
	plan_sign_in_check (self, 0);
	return 0;
}

static void
ga_application_shutdown (GApplication *application)
{
	GaApplication *self = GA_APPLICATION (application);

	stop_waiting (self);
	stop_sign_in_check (self);
	/* The window is destroyed after this, when there is nothing to trim for. */
	if (self->window != NULL)
		g_signal_handlers_disconnect_by_data (self->window, self);
	g_clear_handle_id (&self->trimming, g_source_remove);
	g_cancellable_cancel (self->checking);
	g_clear_object (&self->checking);
	if (self->item != NULL) {
		g_signal_handlers_disconnect_by_data (ga_status_item_get_menu (self->item), self);
		g_signal_handlers_disconnect_by_data (self->item, self);
	}
	g_clear_object (&self->item);
	g_signal_handlers_disconnect_by_data (self->session, self);
	g_signal_handlers_disconnect_by_data (self->settings, self);
	/* Ends a sign-in that is waiting for GitHub. */
	g_clear_object (&self->session);
	g_clear_object (&self->github);
	g_clear_object (&self->settings);
	g_clear_pointer (&self->expired, g_hash_table_unref);
	G_APPLICATION_CLASS (ga_application_parent_class)->shutdown (application);
}

static void
ga_application_class_init (GaApplicationClass *klass)
{
	GApplicationClass *application_class = G_APPLICATION_CLASS (klass);

	application_class->startup = ga_application_startup;
	application_class->activate = ga_application_activate;
	application_class->command_line = ga_application_command_line;
	application_class->shutdown = ga_application_shutdown;
}

static void
ga_application_init (GaApplication *self)
{
	const GOptionEntry options[] = {
		{ "background", 0, 0, G_OPTION_ARG_NONE, NULL,
		  N_("Start without a window, for the icon in the top bar"), NULL },
		{ NULL }
	};

	self->expired = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_application_add_main_option_entries (G_APPLICATION (self), options);
}

GaApplication *
ga_application_new (void)
{
	return g_object_new (GA_TYPE_APPLICATION,
			     "application-id", APP_ID,
			     "flags", G_APPLICATION_HANDLES_COMMAND_LINE,
			     NULL);
}
