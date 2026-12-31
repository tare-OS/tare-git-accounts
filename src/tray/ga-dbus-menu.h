/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* A menu that a top bar draws: com.canonical.dbusmenu, as far as a flat list
 * of entries needs it. The bar reads the entries and says which was chosen. */

typedef enum {
	GA_MENU_MARK_NONE,
	GA_MENU_MARK_OFF,	/* OFF and ON: one of a set, of which one is chosen */
	GA_MENU_MARK_ON,
} GaMenuMark;

typedef struct {
	const char *action;	/* given back by "activated"; NULL makes a separator */
	const char *label;	/* as it is read: a "_" in it is shown */
	gboolean    enabled;
	GaMenuMark  mark;
} GaMenuEntry;

#define GA_TYPE_DBUS_MENU (ga_dbus_menu_get_type ())
G_DECLARE_FINAL_TYPE (GaDbusMenu, ga_dbus_menu, GA, DBUS_MENU, GObject)

GaDbusMenu	*ga_dbus_menu_new		(void);

gboolean	 ga_dbus_menu_export		(GaDbusMenu	 *self,
						 GDBusConnection *connection,
						 const char	 *path,
						 GError		**error);
void		 ga_dbus_menu_unexport		(GaDbusMenu	 *self);

/* The entries are copied. The bar is told only when they differ from the
 * ones it has. */
void		 ga_dbus_menu_set_entries	(GaDbusMenu	   *self,
						 const GaMenuEntry *entries,
						 gsize		    n_entries);

/* Signal "activated" (const char *action): the entry was chosen in the bar. */

G_END_DECLS
