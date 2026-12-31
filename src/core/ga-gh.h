/* SPDX-License-Identifier: MIT */

#pragma once

#include "ga-github.h"

G_BEGIN_DECLS

/* The GitHub account of this computer, as the GitHub CLI has it. gh signs
 * in, keeps the token, in the keyring, and gives it to git; this only runs
 * gh and reads what it prints, and never sees the token.
 *
 * Each call fails with GA_ERROR_GH_MISSING when gh is not installed. */
#define GA_TYPE_GH (ga_gh_get_type ())
G_DECLARE_FINAL_TYPE (GaGh, ga_gh, GA, GH, GObject)

GaGh	*ga_gh_new		(void);

/* How long a sign-in waits for gh to print the code, and then for the person
 * to type it at GitHub: 30 seconds and 16 minutes, which is a minute more
 * than GitHub keeps a code. The tests wait less. */
void	 ga_gh_set_timeouts	(GaGh	*self,
				 guint	 code_ms,
				 guint	 expiry_ms);

G_END_DECLS
