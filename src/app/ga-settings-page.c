/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-settings-page.h"

#include <glib/gi18n.h>

struct _GaSettingsPage {
	AdwBin parent_instance;

	GaStatusItem	*item;
	AdwActionRow	*icon_row;
	GtkWidget	*login_row;
	GtkWidget	*check_row;
	GtkWidget	*sign_in_row;
};

G_DEFINE_FINAL_TYPE (GaSettingsPage, ga_settings_page, ADW_TYPE_BIN)

static void
update (GaSettingsPage *self)
{
	gboolean shown = self->item != NULL && ga_status_item_get_watcher_present (self->item);

	/* The switch stays as it was set: it counts again where icons are shown. */
	gtk_widget_set_sensitive (GTK_WIDGET (self->icon_row), shown);
	adw_action_row_set_subtitle (self->icon_row,
				     shown ? _("Keeps Git Accounts running when you close its window")
					   : _("Nothing on this computer shows status icons."));
	/* Without the icon the app would start and end at once. */
	gtk_widget_set_sensitive (self->login_row,
				  shown && adw_switch_row_get_active (ADW_SWITCH_ROW (self->icon_row)));
	/* Without the icon the app is not there to warn. */
	gtk_widget_set_sensitive (self->sign_in_row, gtk_widget_get_sensitive (self->login_row));
	/* git is looked at by the start at login alone. */
	gtk_widget_set_sensitive (self->check_row,
				  gtk_widget_get_sensitive (self->login_row) &&
					  adw_switch_row_get_active (ADW_SWITCH_ROW (self->login_row)));
}

static void
ga_settings_page_dispose (GObject *object)
{
	GaSettingsPage *self = GA_SETTINGS_PAGE (object);

	g_clear_object (&self->item);
	G_OBJECT_CLASS (ga_settings_page_parent_class)->dispose (object);
}

static void
ga_settings_page_class_init (GaSettingsPageClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = ga_settings_page_dispose;
}

static void
ga_settings_page_init (GaSettingsPage *self)
{
}

GtkWidget *
ga_settings_page_new (GSettings *settings,
		      GaStatusItem *item)
{
	GaSettingsPage *self;
	GtkWidget *page = adw_preferences_page_new ();
	GtkWidget *background = adw_preferences_group_new ();
	GtkWidget *icon_row = adw_switch_row_new ();
	GtkWidget *login_row = adw_switch_row_new ();
	GtkWidget *check_row = adw_switch_row_new ();
	GtkWidget *sign_in_row = adw_switch_row_new ();
	GtkWidget *last = adw_preferences_group_new ();
	GtkWidget *reset_row = adw_action_row_new ();
	GtkWidget *reset_button = gtk_button_new_from_icon_name ("user-trash-symbolic");

	g_return_val_if_fail (G_IS_SETTINGS (settings), NULL);
	g_return_val_if_fail (item == NULL || GA_IS_STATUS_ITEM (item), NULL);

	self = g_object_new (GA_TYPE_SETTINGS_PAGE, NULL);
	self->item = item != NULL ? g_object_ref (item) : NULL;
	self->icon_row = ADW_ACTION_ROW (icon_row);
	self->login_row = login_row;
	self->check_row = check_row;
	self->sign_in_row = sign_in_row;

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (background), _("Background"));
	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (icon_row), _("_Show Icon in the Top Bar"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (icon_row), TRUE);
	/* The page says itself when the switches can be used. */
	g_settings_bind (settings, "status-icon", icon_row, "active",
			 G_SETTINGS_BIND_DEFAULT | G_SETTINGS_BIND_NO_SENSITIVITY);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (background), icon_row);

	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (login_row), _("Start at _Login"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (login_row), TRUE);
	adw_action_row_set_subtitle (ADW_ACTION_ROW (login_row), _("Starts in the background, with only the icon"));
	g_settings_bind (settings, "start-at-login", login_row, "active",
			 G_SETTINGS_BIND_DEFAULT | G_SETTINGS_BIND_NO_SENSITIVITY);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (background), login_row);

	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (check_row), _("Check _Git at Login"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (check_row), TRUE);
	adw_action_row_set_subtitle (ADW_ACTION_ROW (check_row), _("Notifies you if git needs attention"));
	g_settings_bind (settings, "check-git", check_row, "active",
			 G_SETTINGS_BIND_DEFAULT | G_SETTINGS_BIND_NO_SENSITIVITY);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (background), check_row);

	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (sign_in_row), _("Warn When a Sign-In _Expires"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (sign_in_row), TRUE);
	adw_action_row_set_subtitle (ADW_ACTION_ROW (sign_in_row), _("Checks with GitHub once an hour"));
	g_settings_bind (settings, "check-sign-in", sign_in_row, "active",
			 G_SETTINGS_BIND_DEFAULT | G_SETTINGS_BIND_NO_SENSITIVITY);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (background), sign_in_row);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (background));

	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (reset_row), _("Full Reset"));
	adw_action_row_set_subtitle (ADW_ACTION_ROW (reset_row),
				     _("Signs out every account, removes all profiles and resets git"));
	gtk_widget_add_css_class (reset_button, "flat");
	gtk_widget_set_tooltip_text (reset_button, _("Reset…"));
	gtk_accessible_update_property (GTK_ACCESSIBLE (reset_button), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Reset…"), -1);
	gtk_widget_set_valign (reset_button, GTK_ALIGN_CENTER);
	/* The window asks first, and says when it can be done. */
	gtk_actionable_set_action_name (GTK_ACTIONABLE (reset_button), "win.reset");
	adw_action_row_add_suffix (ADW_ACTION_ROW (reset_row), reset_button);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (last), reset_row);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (last));

	adw_bin_set_child (ADW_BIN (self), page);
	if (item != NULL)
		g_signal_connect_object (item, "notify::watcher-present", G_CALLBACK (update), self,
					 G_CONNECT_SWAPPED);
	g_signal_connect_object (icon_row, "notify::active", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (login_row, "notify::active", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	update (self);
	return GTK_WIDGET (self);
}
