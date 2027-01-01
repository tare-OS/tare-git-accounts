/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-window.h"

#include <glib/gi18n.h>

#include "ga-avatars.h"
#include "ga-diagnostics-page.h"
#include "ga-error.h"
#include "ga-profiles-page.h"
#include "ga-settings-page.h"
#include "ga-sign-in-dialog.h"

#define PAGE_KEY "ga-window-page"
#define SIGN_OUT_LOGIN_KEY "ga-window-sign-out-login"

struct _GaWindow {
	AdwApplicationWindow parent_instance;

	GaSession		*session;
	GSettings		*settings;
	GaStatusItem		*item;		/* NULL without a bus */

	AdwNavigationSplitView	*split;
	AdwNavigationPage	*content;
	GtkListBox		*pages_list;
	GtkListBoxRow		*diagnostics_row;
	GtkListBoxRow		*settings_row;
	GtkStack		*stack;
	AdwBanner		*banner;
	AdwDialog		*dialog;	/* over the window while the session is in a sign-in */
	gboolean		 resetting;
	gboolean		 asking_login;	/* whether to start at login */
};

G_DEFINE_FINAL_TYPE (GaWindow, ga_window, ADW_TYPE_APPLICATION_WINDOW)

/* What went wrong, for the person. gh's and git's own words are kept where
 * there are no better ones. */
static const char *
error_text (const GError *error)
{
	if (g_error_matches (error, GA_ERROR, GA_ERROR_NO_CODE))
		return _("GitHub could not be reached. Check the network and try again.");
	if (g_error_matches (error, GA_ERROR, GA_ERROR_TIMED_OUT))
		return _("The sign-in ran out of time. Try again.");
	return error->message;
}

static void
dialog_closed_cb (AdwDialog *dialog,
		  GaWindow *self)
{
	/* A dialog that the window closed itself can come here late, when
	 * the session is in something new, which is not its to leave. */
	if (self->dialog != dialog)
		return;
	/* By the person, with Escape or a button: what it showed is left. */
	g_clear_object (&self->dialog);
	ga_session_cancel (self->session);
}

/* The end of a reset. One that failed is said by the banner. */
static void
reset_done (GaWindow *self)
{
	self->resetting = FALSE;
	if (ga_session_get_state (self->session) != GA_STATE_SIGNED_OUT || ga_session_get_error (self->session) != NULL)
		return;
	ga_avatars_forget ();
	/* Where there is now only the sign-in: it shows that it was done. */
	gtk_list_box_select_row (self->pages_list, gtk_list_box_get_row_at_index (self->pages_list, 0));
}

static void
start_at_login_response_cb (GObject *source,
			    GAsyncResult *result,
			    gpointer user_data)
{
	g_autoptr(GaWindow) self = user_data;
	const char *response = adw_alert_dialog_choose_finish (ADW_ALERT_DIALOG (source), result);

	self->asking_login = FALSE;
	/* A no is written too: what is written was asked. */
	if (self->settings != NULL)
		g_settings_set_boolean (self->settings, "start-at-login", g_strcmp0 (response, "start") == 0);
}

/* Asks whether to start at login, once: when somebody is set up, the icon can
 * be seen, and neither the person nor the system's default has said it yet. */
static void
ask_start_at_login (GaWindow *self)
{
	g_autoptr(GVariant) answer = NULL;
	AdwAlertDialog *dialog;

	if (self->asking_login || self->resetting || self->dialog != NULL ||
	    ga_session_get_state (self->session) != GA_STATE_SIGNED_IN ||
	    ga_profile_store_get_profiles (ga_session_get_store (self->session))->len == 0)
		return;
	if (self->item == NULL || !ga_status_item_get_watcher_present (self->item) ||
	    !g_settings_get_boolean (self->settings, "status-icon"))
		return;
	answer = g_settings_get_user_value (self->settings, "start-at-login");
	if (answer != NULL || g_settings_get_boolean (self->settings, "start-at-login") ||
	    !g_settings_is_writable (self->settings, "start-at-login"))
		return;

	self->asking_login = TRUE;
	dialog = ADW_ALERT_DIALOG (adw_alert_dialog_new (
		_("Start at Login?"),
		_("Git Accounts can start in the background when you log in, with its icon in the top bar to switch accounts.")));
	adw_alert_dialog_add_responses (dialog, "no", _("_Not Now"), "start", _("_Start at Login"), NULL);
	adw_alert_dialog_set_response_appearance (dialog, "start", ADW_RESPONSE_SUGGESTED);
	adw_alert_dialog_set_default_response (dialog, "start");
	adw_alert_dialog_set_close_response (dialog, "no");
	adw_alert_dialog_choose (dialog, GTK_WIDGET (self), NULL, start_at_login_response_cb, g_object_ref (self));
}

static void
update (GaWindow *self)
{
	GaState state = ga_session_get_state (self->session);
	GAction *reset = g_action_map_lookup_action (G_ACTION_MAP (self), "reset");
	const GError *error = ga_session_get_error (self->session);
	const char *problem = ga_profile_store_get_problem (ga_session_get_store (self->session));
	gboolean wanted = ga_sign_in_dialog_wanted (self->session);

	g_simple_action_set_enabled (G_SIMPLE_ACTION (reset), state == GA_STATE_SIGNED_IN ||
				     state == GA_STATE_FOUND_ACCOUNT || state == GA_STATE_SIGNED_OUT);
	if (self->resetting && state != GA_STATE_LOADING)
		reset_done (self);

	/* The sign-in is over the window for as long as the session is in one. */
	if (wanted && self->dialog == NULL) {
		self->dialog = g_object_ref_sink (ga_sign_in_dialog_new (self->session));
		g_signal_connect_object (self->dialog, "closed", G_CALLBACK (dialog_closed_cb), self, 0);
		adw_dialog_present (self->dialog, GTK_WIDGET (self));
	} else if (!wanted && self->dialog != NULL) {
		g_autoptr(AdwDialog) dialog = g_steal_pointer (&self->dialog);

		adw_dialog_force_close (dialog);
	}

	/* The banner: what failed last, or else why the profiles file is not
	 * used. What a dialog says itself is not said twice. */
	if (error != NULL) {
		adw_banner_set_title (self->banner, error_text (error));
		adw_banner_set_button_label (self->banner, _("_Dismiss"));
	} else if (problem != NULL) {
		adw_banner_set_title (self->banner, problem);
		adw_banner_set_button_label (self->banner, NULL);
	}
	adw_banner_set_revealed (self->banner, (error != NULL && !wanted) || (error == NULL && problem != NULL));

	ask_start_at_login (self);
}

static void
active_cb (GaWindow *self)
{
	/* A terminal can have changed what gh and git say. */
	if (gtk_window_is_active (GTK_WINDOW (self)))
		ga_session_refresh (self->session);
}

static gboolean
close_request_cb (GaWindow *self)
{
	/* The app can go on without its window, for the icon in the top bar:
	 * a sign-in that nobody can see any more does not. */
	ga_session_cancel (self->session);
	return GDK_EVENT_PROPAGATE;
}

static void
sign_out_response_cb (GObject *source,
		      GAsyncResult *result,
		      gpointer user_data)
{
	g_autoptr(GaWindow) self = user_data;
	const char *response = adw_alert_dialog_choose_finish (ADW_ALERT_DIALOG (source), result);

	/* The account the question named, not the one that is there now: the
	 * window refreshes while the question is open. */
	if (g_strcmp0 (response, "sign-out") == 0)
		ga_session_sign_out (self->session, g_object_get_data (source, SIGN_OUT_LOGIN_KEY));
}

/* Whom an action is for: a login or a profile. NULL for the account gh
 * uses, which a button says with "". */
static const char *
target_of (GVariant *parameter)
{
	const char *target = g_variant_get_string (parameter, NULL);

	return *target != '\0' ? target : NULL;
}

static void
sign_out_cb (GSimpleAction *action,
	     GVariant *parameter,
	     gpointer user_data)
{
	GaWindow *self = user_data;
	GaProfileStore *store = ga_session_get_store (self->session);
	GPtrArray *accounts = ga_session_get_accounts (self->session);
	const GaAccount *active = ga_session_get_account (self->session);
	const char *login = target_of (parameter) != NULL ? target_of (parameter) :
			    active != NULL ? active->login : NULL;
	/* One of the list's, which says of each whether gh uses it. */
	const GaAccount *account = login != NULL ? ga_accounts_find (accounts, login) : NULL;
	const GaProfile *in_use = ga_session_get_profile_in_use (self->session);
	const GaProfile *profile;
	gboolean is_in_use;
	gboolean another = FALSE;
	g_autoptr(GString) body = g_string_new (NULL);
	AdwAlertDialog *dialog;

	if (account == NULL)
		return;
	profile = ga_profile_store_find_login (store, account->login);
	is_in_use = profile != NULL && profile == in_use;
	for (guint i = 0; i < accounts->len; i++) {
		const GaAccount *other = g_ptr_array_index (accounts, i);

		if (other != account && ga_profile_store_find_login (store, other->login) != NULL)
			another = TRUE;
	}

	/* Translators: %s is the login of a GitHub account. */
	g_string_append_printf (body, _("%s is signed out of GitHub CLI on this computer and its token is revoked."),
				account->login);
	if (is_in_use && account->active && another) {
		/* gh goes on with another account, and the app with its profile. */
		g_string_append_c (body, ' ');
		g_string_append (body, _("Signing out makes another account the active one, with its name and email."));
	} else if (is_in_use || accounts->len == 1) {
		g_string_append_c (body, ' ');
		g_string_append (body, _("Your name and email stay in git."));
	}

	dialog = ADW_ALERT_DIALOG (adw_alert_dialog_new (_("Sign Out of GitHub?"), body->str));
	g_object_set_data_full (G_OBJECT (dialog), SIGN_OUT_LOGIN_KEY, g_strdup (account->login), g_free);
	adw_alert_dialog_add_responses (dialog, "cancel", _("_Cancel"), "sign-out", _("_Sign Out"), NULL);
	adw_alert_dialog_set_response_appearance (dialog, "sign-out", ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response (dialog, "cancel");
	adw_alert_dialog_set_close_response (dialog, "cancel");
	adw_alert_dialog_choose (dialog, GTK_WIDGET (self), NULL, sign_out_response_cb, g_object_ref (self));
}

static void
reset_response_cb (GObject *source,
		   GAsyncResult *result,
		   gpointer user_data)
{
	g_autoptr(GaWindow) self = user_data;
	const char *response = adw_alert_dialog_choose_finish (ADW_ALERT_DIALOG (source), result);

	if (g_strcmp0 (response, "reset") == 0 && self->session != NULL)
		self->resetting = ga_session_reset (self->session);
}

static void
reset_cb (GSimpleAction *action,
	  GVariant *parameter,
	  gpointer user_data)
{
	GaWindow *self = user_data;
	GPtrArray *accounts = ga_session_get_accounts (self->session);
	g_autoptr(GString) body = g_string_new (NULL);
	AdwAlertDialog *dialog;

	if (accounts->len > 0) {
		g_autoptr(GString) logins = g_string_new (NULL);

		for (guint i = 0; i < accounts->len; i++) {
			const GaAccount *account = g_ptr_array_index (accounts, i);

			g_string_append_printf (logins, "%s%s", i > 0 ? ", " : "", account->login);
		}
		/* Translators: %s is the logins of one or more GitHub accounts. */
		g_string_append_printf (body, _("Every GitHub account is signed out of GitHub CLI on this computer, also in the terminal, and its token is revoked: %s."),
					logins->str);
		g_string_append (body, "\n\n");
	}
	g_string_append (body, _("All profiles are removed, and the name and email are taken out of git’s global settings, also ones you set yourself. This cannot be undone."));

	dialog = ADW_ALERT_DIALOG (adw_alert_dialog_new (_("Reset Git Accounts?"), body->str));
	adw_alert_dialog_add_responses (dialog, "cancel", _("_Cancel"), "reset", _("_Reset"), NULL);
	adw_alert_dialog_set_response_appearance (dialog, "reset", ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response (dialog, "cancel");
	adw_alert_dialog_set_close_response (dialog, "cancel");
	adw_alert_dialog_choose (dialog, GTK_WIDGET (self), NULL, reset_response_cb, g_object_ref (self));
}

static void
sign_in_cb (GSimpleAction *action,
	    GVariant *parameter,
	    gpointer user_data)
{
	ga_session_sign_in (GA_WINDOW (user_data)->session);
}

static void
sign_in_again_cb (GSimpleAction *action,
		  GVariant *parameter,
		  gpointer user_data)
{
	GaWindow *self = user_data;
	const GaAccount *account = ga_session_get_account (self->session);
	const char *login = target_of (parameter) != NULL ? target_of (parameter) :
			    account != NULL ? account->login : NULL;

	if (login != NULL)
		ga_session_sign_in_again (self->session, login);
}

static void
use_account_cb (GSimpleAction *action,
		GVariant *parameter,
		gpointer user_data)
{
	ga_session_use_account (GA_WINDOW (user_data)->session, target_of (parameter));
}

static void
change_identity_cb (GSimpleAction *action,
		    GVariant *parameter,
		    gpointer user_data)
{
	ga_session_change_identity (GA_WINDOW (user_data)->session, target_of (parameter));
}

static void
switch_cb (GSimpleAction *action,
	   GVariant *parameter,
	   gpointer user_data)
{
	if (target_of (parameter) != NULL)
		ga_session_switch (GA_WINDOW (user_data)->session, target_of (parameter));
}

static void
refresh_cb (GSimpleAction *action,
	    GVariant *parameter,
	    gpointer user_data)
{
	ga_session_refresh (GA_WINDOW (user_data)->session);
}

/* These two are for the keyboard alone. A shortcut works under a dialog too,
 * where the page behind it is not to change. */
static void
next_profile_cb (GSimpleAction *action,
		 GVariant *parameter,
		 gpointer user_data)
{
	GaWindow *self = user_data;
	const GaProfile *next = ga_session_get_next_profile (self->session);

	if (adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (self)) != NULL)
		return;
	/* Whose name and email the commits have from now on is to be seen, and
	 * with no profile to go to, the page says why. */
	ga_window_show_profiles (self);
	if (next != NULL)
		ga_session_switch (self->session, next->id);
}

static void
settings_cb (GSimpleAction *action,
	     GVariant *parameter,
	     gpointer user_data)
{
	GaWindow *self = user_data;

	if (adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (self)) != NULL)
		return;
	gtk_list_box_select_row (self->pages_list, self->settings_row);
	adw_navigation_split_view_set_show_content (self->split, TRUE);
}

/* What the pages' buttons do. The session ignores what makes no sense in
 * the state that it is in. */
static const GActionEntry actions[] = {
	{ "sign-in", sign_in_cb },
	{ "sign-in-again", sign_in_again_cb, "s" },
	{ "use-account", use_account_cb, "s" },
	{ "change-identity", change_identity_cb, "s" },
	{ "switch", switch_cb, "s" },
	{ "sign-out", sign_out_cb, "s" },
	{ "reset", reset_cb },
	{ "refresh", refresh_cb },
	{ "next-profile", next_profile_cb },
	{ "settings", settings_cb },
};

static void
row_selected_cb (GtkListBox *list,
		 GtkListBoxRow *row,
		 GaWindow *self)
{
	const char *page;

	if (row == NULL)
		return;
	page = g_object_get_data (G_OBJECT (row), PAGE_KEY);
	gtk_stack_set_visible_child_name (self->stack, page);
	adw_navigation_page_set_title (self->content,
				       gtk_stack_page_get_title (gtk_stack_get_page (self->stack,
										     gtk_stack_get_visible_child (self->stack))));
}

static void
row_activated_cb (GaWindow *self)
{
	/* In a narrow window the list and the page take turns. */
	adw_navigation_split_view_set_show_content (self->split, TRUE);
}

static GtkListBoxRow *
add_page (GaWindow *self,
	  GtkListBox *list,
	  const char *name,
	  const char *title,
	  const char *icon_name,
	  GtkWidget *page)
{
	GtkWidget *row = gtk_list_box_row_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *label = gtk_label_new (title);

	gtk_label_set_xalign (GTK_LABEL (label), 0);
	gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_margin_top (box, 10);
	gtk_widget_set_margin_bottom (box, 10);
	gtk_widget_set_margin_start (box, 6);
	gtk_widget_set_margin_end (box, 6);
	gtk_box_append (GTK_BOX (box), gtk_image_new_from_icon_name (icon_name));
	gtk_box_append (GTK_BOX (box), label);
	gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
	g_object_set_data (G_OBJECT (row), PAGE_KEY, (gpointer) name);
	gtk_list_box_append (list, row);

	gtk_stack_page_set_title (gtk_stack_add_named (self->stack, page, name), title);
	return GTK_LIST_BOX_ROW (row);
}

static GtkListBox *
build_list (GaWindow *self)
{
	GtkListBox *list = GTK_LIST_BOX (gtk_list_box_new ());

	gtk_list_box_set_selection_mode (list, GTK_SELECTION_SINGLE);
	gtk_widget_add_css_class (GTK_WIDGET (list), "navigation-sidebar");
	gtk_widget_add_css_class (GTK_WIDGET (list), "ga-pages");
	g_signal_connect (list, "row-selected", G_CALLBACK (row_selected_cb), self);
	g_signal_connect_swapped (list, "row-activated", G_CALLBACK (row_activated_cb), self);
	return list;
}

static GtkWidget *
build_sidebar (GaWindow *self)
{
	GtkWidget *view = adw_toolbar_view_new ();
	GtkWidget *header = adw_header_bar_new ();
	GtkWidget *menu_button = gtk_menu_button_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	g_autoptr(GMenu) menu = g_menu_new ();

	g_menu_append (menu, _("_Keyboard Shortcuts"), "app.shortcuts");
	g_menu_append (menu, _("_About Git Accounts"), "app.about");
	g_menu_append (menu, _("_Quit"), "app.quit");
	gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (menu_button), "open-menu-symbolic");
	gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (menu_button), G_MENU_MODEL (menu));
	gtk_menu_button_set_primary (GTK_MENU_BUTTON (menu_button), TRUE);
	gtk_widget_set_tooltip_text (menu_button, _("Main Menu"));
	adw_header_bar_pack_end (ADW_HEADER_BAR (header), menu_button);

	self->pages_list = build_list (self);
	gtk_widget_set_vexpand (GTK_WIDGET (self->pages_list), TRUE);
	gtk_accessible_update_property (GTK_ACCESSIBLE (self->pages_list), GTK_ACCESSIBLE_PROPERTY_LABEL,
					_("Pages"), -1);
	gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->pages_list));

	adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), header);
	adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (view), box);
	return view;
}

static GtkWidget *
build_content (GaWindow *self)
{
	GtkWidget *view = adw_toolbar_view_new ();

	self->banner = ADW_BANNER (adw_banner_new (""));
	/* The words can be gh's or git's own: they are not markup. */
	adw_banner_set_use_markup (self->banner, FALSE);
	g_signal_connect_swapped (self->banner, "button-clicked", G_CALLBACK (ga_session_clear_error), self->session);

	self->stack = GTK_STACK (gtk_stack_new ());
	adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), adw_header_bar_new ());
	adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->banner));
	adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->stack));
	return view;
}

static void
build (GaWindow *self,
       GSettings *settings,
       GaStatusItem *item)
{
	AdwBreakpoint *narrow = adw_breakpoint_new (adw_breakpoint_condition_parse ("max-width: 620sp"));
	GValue collapsed = G_VALUE_INIT;
	GtkListBoxRow *first;

	self->split = ADW_NAVIGATION_SPLIT_VIEW (adw_navigation_split_view_new ());
	adw_navigation_split_view_set_min_sidebar_width (self->split, 200);
	adw_navigation_split_view_set_max_sidebar_width (self->split, 240);
	adw_navigation_split_view_set_sidebar (self->split,
					       adw_navigation_page_new (build_sidebar (self), _("Git Accounts")));
	self->content = adw_navigation_page_new (build_content (self), _("Profiles"));
	adw_navigation_split_view_set_content (self->split, self->content);

	first = add_page (self, self->pages_list, "profiles", _("Profiles"), "system-users-symbolic",
			  ga_profiles_page_new (self->session));
	self->diagnostics_row = add_page (self, self->pages_list, "diagnostics", _("Diagnostics"),
					  "checkbox-checked-symbolic", ga_diagnostics_page_new (self->session));
	self->settings_row = add_page (self, self->pages_list, "settings", _("Settings"),
				       "preferences-system-symbolic", ga_settings_page_new (settings, item));
	gtk_list_box_select_row (self->pages_list, first);
	/* A narrow window starts on the page, not on the list. */
	adw_navigation_split_view_set_show_content (self->split, TRUE);

	g_value_init (&collapsed, G_TYPE_BOOLEAN);
	g_value_set_boolean (&collapsed, TRUE);
	adw_breakpoint_add_setter (narrow, G_OBJECT (self->split), "collapsed", &collapsed);
	adw_application_window_add_breakpoint (ADW_APPLICATION_WINDOW (self), narrow);
	adw_application_window_set_content (ADW_APPLICATION_WINDOW (self), GTK_WIDGET (self->split));
}

static void
ga_window_dispose (GObject *object)
{
	GaWindow *self = GA_WINDOW (object);

	g_clear_object (&self->dialog);
	g_clear_object (&self->item);
	g_clear_object (&self->settings);
	g_clear_object (&self->session);
	G_OBJECT_CLASS (ga_window_parent_class)->dispose (object);
}

static void
ga_window_class_init (GaWindowClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = ga_window_dispose;
}

static void
ga_window_init (GaWindow *self)
{
}

GaWindow *
ga_window_new (GtkApplication *application,
	       GaSession *session,
	       GSettings *settings,
	       GaStatusItem *item)
{
	GaWindow *self;

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);
	g_return_val_if_fail (G_IS_SETTINGS (settings), NULL);

	self = g_object_new (GA_TYPE_WINDOW,
			     "application", application,
			     "title", _("Git Accounts"),
			     "default-width", 880,
			     "default-height", 680,
			     "width-request", 360,
			     "height-request", 294,
			     NULL);
	self->session = g_object_ref (session);
	self->settings = g_object_ref (settings);
	self->item = item != NULL ? g_object_ref (item) : NULL;
	g_action_map_add_action_entries (G_ACTION_MAP (self), actions, G_N_ELEMENTS (actions), self);
	build (self, settings, item);
	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	if (item != NULL)
		g_signal_connect_object (item, "notify::watcher-present", G_CALLBACK (update), self,
					 G_CONNECT_SWAPPED);
	g_signal_connect (self, "notify::is-active", G_CALLBACK (active_cb), NULL);
	g_signal_connect (self, "close-request", G_CALLBACK (close_request_cb), NULL);
	update (self);
	return self;
}

void
ga_window_show_profiles (GaWindow *self)
{
	g_return_if_fail (GA_IS_WINDOW (self));

	gtk_list_box_select_row (self->pages_list, gtk_list_box_get_row_at_index (self->pages_list, 0));
	adw_navigation_split_view_set_show_content (self->split, TRUE);
}

void
ga_window_show_diagnostics (GaWindow *self)
{
	g_return_if_fail (GA_IS_WINDOW (self));

	gtk_list_box_select_row (self->pages_list, self->diagnostics_row);
	adw_navigation_split_view_set_show_content (self->split, TRUE);
}
