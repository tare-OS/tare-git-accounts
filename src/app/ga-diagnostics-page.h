/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-session.h"

G_BEGIN_DECLS

/* What Git Accounts depends on, each as one line that says whether it
 * holds: the two tools, with their versions, the sign-in and where it is
 * kept, git's use of the GitHub CLI, and the name and email of the commits.
 * Its buttons are the window's actions. Under them, a folder of the
 * person's choice: whose name and email a commit there would have, and who
 * a push would be made as. */
#define GA_TYPE_DIAGNOSTICS_PAGE (ga_diagnostics_page_get_type ())
G_DECLARE_FINAL_TYPE (GaDiagnosticsPage, ga_diagnostics_page, GA, DIAGNOSTICS_PAGE, AdwBin)

GtkWidget	*ga_diagnostics_page_new	(GaSession	*session);
/* Checks a folder, as "Check a Repository…" does with the one that was
 * chosen. */
void		 ga_diagnostics_page_check	(GaDiagnosticsPage	*self,
						 const char		*folder);

G_END_DECLS
