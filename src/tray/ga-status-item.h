/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

#include "ga-dbus-menu.h"

G_BEGIN_DECLS

/* The app's icon in the top bar: an org.kde.StatusNotifierItem, which the bar
 * learns of through org.kde.StatusNotifierWatcher. Without a watcher on the
 * bus nothing shows icons, and the item waits for one. */

#define GA_TYPE_STATUS_ITEM (ga_status_item_get_type ())
G_DECLARE_FINAL_TYPE (GaStatusItem, ga_status_item, GA, STATUS_ITEM, GObject)

/* icon_theme_path is a folder that has the icon's file in it, ICON_NAME.svg:
 * a bar that is given one looks there and nowhere else, and finds a file in
 * a theme's subfolders only when the theme's index is there too. NULL when
 * the icon is in the system's icon theme. */
GaStatusItem	*ga_status_item_new		    (GDBusConnection *connection,
						     const char	     *id,
						     const char	     *icon_name,
						     const char	     *icon_theme_path,
						     const char	     *title);

GaDbusMenu	*ga_status_item_get_menu	    (GaStatusItem *self);

/* Whether the icon is wanted: FALSE at first. */
void		 ga_status_item_set_enabled	    (GaStatusItem *self,
						     gboolean	   enabled);

/* Properties, with notify:
 *   "watcher-present"  something on the bus shows icons; watched from the
 *                      start, wanted or not
 *   "registered"       the watcher has taken the icon, and the icon is wanted */
gboolean	 ga_status_item_get_watcher_present (GaStatusItem *self);
gboolean	 ga_status_item_get_registered	    (GaStatusItem *self);

/* What the bar gave for raising a window, before its last click: once, then
 * NULL until it gives another. */
char		*ga_status_item_take_token	    (GaStatusItem *self);

/* Signal "activate": the icon was activated, which in Tare's bar is a double
 * click. */

G_END_DECLS
