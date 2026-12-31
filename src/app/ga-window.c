/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-window.h"

#include <glib/gi18n.h>

#include "ga-diagnostics-page.h"
#include "ga-error.h"
#include "ga-profiles-page.h"
#include "ga-settings-page.h"
#include "ga-sign-in-dialog.h"

#define PAGE_KEY "ga-window-page"

struct _GaWindow {
	AdwApplicationWindow parent_instance;

	GaSession		*session;

	AdwNavigationSplitView	*split;
	AdwNavigationPage	*content;
	GtkListBox		*pages_list;
	GtkListBox		*settings_list;
	GtkStack		*stack;
	AdwBanner		*banner;
	AdwDialog		*dialog;	/* over the window while the session is in a sign-in */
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

static void
update (GaWindow *self)
{
	const GError *error = ga_session_get_error (self->session);
	const char *problem = ga_profile_store_get_problem (ga_session_get_store (self->session));
	gboolean wanted = ga_sign_in_dialog_wanted (self->session);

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

	if (g_strcmp0 (response, "sign-out") == 0)
		ga_session_sign_out (self->session);
}

static void
sign_out_cb (GSimpleAction *action,
	     GVariant *parameter,
	     gpointer user_data)
{
	GaWindow *self = user_data;
	const GaAccount *account = ga_session_get_account (self->session);
	AdwAlertDialog *dialog;

	if (account == NULL)
		return;
	dialog = ADW_ALERT_DIALOG (adw_alert_dialog_new (_("Sign Out of GitHub?"), NULL));
	/* Translators: %s is the login of a GitHub account. */
	adw_alert_dialog_format_body (dialog,
				      _("%s is signed out of GitHub CLI on this computer and its token is revoked. "
					"Your name and email stay in git."),
				      account->login);
	adw_alert_dialog_add_responses (dialog, "cancel", _("_Cancel"), "sign-out", _("_Sign Out"), NULL);
	adw_alert_dialog_set_response_appearance (dialog, "sign-out", ADW_RESPONSE_DESTRUCTIVE);
	adw_alert_dialog_set_default_response (dialog, "cancel");
	adw_alert_dialog_set_close_response (dialog, "cancel");
	adw_alert_dialog_choose (dialog, GTK_WIDGET (self), NULL, sign_out_response_cb, g_object_ref (self));
}

static void
sign_in_cb (GSimpleAction *action,
	    GVariant *parameter,
	    gpointer user_data)
{
	ga_session_sign_in (GA_WINDOW (user_data)->session);
}

static void
use_account_cb (GSimpleAction *action,
		GVariant *parameter,
		gpointer user_data)
{
	ga_session_use_account (GA_WINDOW (user_data)->session);
}

static void
change_identity_cb (GSimpleAction *action,
		    GVariant *parameter,
		    gpointer user_data)
{
	ga_session_change_identity (GA_WINDOW (user_data)->session);
}

static void
refresh_cb (GSimpleAction *action,
	    GVariant *parameter,
	    gpointer user_data)
{
	ga_session_refresh (GA_WINDOW (user_data)->session);
}

/* What the pages' buttons do. The session ignores what makes no sense in
 * the state that it is in. */
static const GActionEntry actions[] = {
	{ "sign-in", sign_in_cb },
	{ "use-account", use_account_cb },
	{ "change-identity", change_identity_cb },
	{ "sign-out", sign_out_cb },
	{ "refresh", refresh_cb },
};

static void
row_selected_cb (GtkListBox *list,
		 GtkListBoxRow *row,
		 GaWindow *self)
{
	GtkListBox *other = list == self->pages_list ? self->settings_list : self->pages_list;
	const char *page;

	if (row == NULL)
		return;
	/* The two lists are one choice. */
	gtk_list_box_unselect_all (other);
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

	g_menu_append (menu, _("_About Git Accounts"), "app.about");
	g_menu_append (menu, _("_Quit"), "app.quit");
	gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (menu_button), "open-menu-symbolic");
	gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (menu_button), G_MENU_MODEL (menu));
	gtk_menu_button_set_primary (GTK_MENU_BUTTON (menu_button), TRUE);
	gtk_widget_set_tooltip_text (menu_button, _("Main Menu"));
	adw_header_bar_pack_end (ADW_HEADER_BAR (header), menu_button);

	self->pages_list = build_list (self);
	self->settings_list = build_list (self);
	gtk_widget_set_vexpand (GTK_WIDGET (self->pages_list), TRUE);
	gtk_accessible_update_property (GTK_ACCESSIBLE (self->pages_list), GTK_ACCESSIBLE_PROPERTY_LABEL,
					_("Pages"), -1);
	gtk_accessible_update_property (GTK_ACCESSIBLE (self->settings_list), GTK_ACCESSIBLE_PROPERTY_LABEL,
					_("Settings"), -1);
	gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->pages_list));
	gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->settings_list));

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
	add_page (self, self->pages_list, "diagnostics", _("Diagnostics"), "checkbox-checked-symbolic",
		  ga_diagnostics_page_new (self->session));
	add_page (self, self->settings_list, "settings", _("Settings"), "preferences-system-symbolic",
		  ga_settings_page_new (settings, item));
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
			     "default-height", 620,
			     "width-request", 360,
			     "height-request", 294,
			     NULL);
	self->session = g_object_ref (session);
	g_action_map_add_action_entries (G_ACTION_MAP (self), actions, G_N_ELEMENTS (actions), self);
	build (self, settings, item);
	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	g_signal_connect (self, "notify::is-active", G_CALLBACK (active_cb), NULL);
	g_signal_connect (self, "close-request", G_CALLBACK (close_request_cb), NULL);
	update (self);
	return self;
}
