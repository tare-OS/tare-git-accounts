/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-session.h"
#include "ga-status-item.h"

G_BEGIN_DECLS

/* The window. It shows what the session knows and asks the session to act:
 * it runs neither git nor gh itself. */
#define GA_TYPE_WINDOW (ga_window_get_type ())
G_DECLARE_FINAL_TYPE (GaWindow, ga_window, GA, WINDOW, AdwApplicationWindow)

/* The item is the icon in the top bar, which the settings page and the
 * question about the start at login tell of; it is NULL when there is no bus
 * to put one on. */
GaWindow	*ga_window_new	(GtkApplication	*application,
				 GaSession	*session,
				 GSettings	*settings,
				 GaStatusItem	*item);
void		 ga_window_show_profiles	(GaWindow	*self);
void		 ga_window_show_diagnostics	(GaWindow	*self);

G_END_DECLS
