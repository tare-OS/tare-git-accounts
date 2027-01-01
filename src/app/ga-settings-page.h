/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-status-item.h"

G_BEGIN_DECLS

/* The settings, the icon in the top bar, which says why when it cannot be
 * had, the start at login, which needs the icon, and the check of git, which
 * needs the start at login; then the full reset.
 * The item is NULL when there is no bus to put an icon on. */
#define GA_TYPE_SETTINGS_PAGE (ga_settings_page_get_type ())
G_DECLARE_FINAL_TYPE (GaSettingsPage, ga_settings_page, GA, SETTINGS_PAGE, AdwBin)

GtkWidget	*ga_settings_page_new	(GSettings	*settings,
					 GaStatusItem	*item);

G_END_DECLS
