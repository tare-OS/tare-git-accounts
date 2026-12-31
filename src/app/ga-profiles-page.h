/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-session.h"

G_BEGIN_DECLS

/* The first page of the window: the account that is signed in, and the
 * profiles. Its buttons are the window's actions: win.sign-in,
 * win.use-account, win.change-identity, win.sign-out and win.refresh. */
#define GA_TYPE_PROFILES_PAGE (ga_profiles_page_get_type ())
G_DECLARE_FINAL_TYPE (GaProfilesPage, ga_profiles_page, GA, PROFILES_PAGE, AdwBin)

GtkWidget	*ga_profiles_page_new	(GaSession	*session);

/* What is said when gh uses one account and git has the name and email of
 * another: "Commits use NAME <EMAIL>, which is not LOGIN's." To free. NULL
 * when that is not so. */
char		*ga_out_of_step_text		(GaSession	*session);

G_END_DECLS
