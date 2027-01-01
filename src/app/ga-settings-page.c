/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-settings-page.h"

#include <glib/gi18n.h>

struct _GaSettingsPage {
	AdwBin parent_instance;

	GaStatusItem	*item;
	AdwActionRow	*icon_row;
};

G_DEFINE_FINAL_TYPE (GaSettingsPage, ga_settings_page, ADW_TYPE_BIN)

static void
update (GaSettingsPage *self)
{
	gboolean shown = self->item != NULL && ga_status_item_get_watcher_present (self->item);

	/* The switch stays as it was set: it counts again where icons are shown. */
	gtk_widget_set_sensitive (GTK_WIDGET (self->icon_row), shown);
	adw_action_row_set_subtitle (self->icon_row,
				     shown ? _("Keeps Git Accounts running in the background and starts it when you log in")
					   : _("Nothing on this computer shows status icons."));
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
	GtkWidget *bar = adw_preferences_group_new ();
	GtkWidget *more = adw_preferences_group_new ();
	GtkWidget *icon_row = adw_switch_row_new ();
	GtkWidget *about_row = adw_action_row_new ();
	GtkWidget *last = adw_preferences_group_new ();
	GtkWidget *reset_row = adw_action_row_new ();
	GtkWidget *reset_button = gtk_button_new_with_mnemonic (_("_Reset…"));

	g_return_val_if_fail (G_IS_SETTINGS (settings), NULL);
	g_return_val_if_fail (item == NULL || GA_IS_STATUS_ITEM (item), NULL);

	self = g_object_new (GA_TYPE_SETTINGS_PAGE, NULL);
	self->item = item != NULL ? g_object_ref (item) : NULL;
	self->icon_row = ADW_ACTION_ROW (icon_row);

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (bar), _("Top Bar"));
	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (icon_row), _("_Show Icon in the Top Bar"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (icon_row), TRUE);
	/* The page says itself when the switch can be used. */
	g_settings_bind (settings, "status-icon", icon_row, "active",
			 G_SETTINGS_BIND_DEFAULT | G_SETTINGS_BIND_NO_SENSITIVITY);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (bar), icon_row);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (bar));



	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (reset_row), _("Full Reset"));
	adw_action_row_set_subtitle (ADW_ACTION_ROW (reset_row),
				     _("Signs out every account, removes all profiles and resets git"));
	gtk_widget_add_css_class (reset_button, "destructive-action");
	gtk_widget_set_valign (reset_button, GTK_ALIGN_CENTER);
	/* The window asks first, and says when it can be done. */
	gtk_actionable_set_action_name (GTK_ACTIONABLE (reset_button), "win.reset");
	adw_action_row_add_suffix (ADW_ACTION_ROW (reset_row), reset_button);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (last), reset_row);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (last));

	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (about_row), _("_About Git Accounts"));
	adw_preferences_row_set_use_underline (ADW_PREFERENCES_ROW (about_row), TRUE);
	adw_action_row_add_suffix (ADW_ACTION_ROW (about_row), gtk_image_new_from_icon_name ("go-next-symbolic"));
	gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (about_row), TRUE);
	gtk_actionable_set_action_name (GTK_ACTIONABLE (about_row), "app.about");
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (more), about_row);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (more));

	adw_bin_set_child (ADW_BIN (self), page);
	if (item != NULL)
		g_signal_connect_object (item, "notify::watcher-present", G_CALLBACK (update), self,
					 G_CONNECT_SWAPPED);
	update (self);
	return GTK_WIDGET (self);
}
