/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-session.h"

G_BEGIN_DECLS

/* What the session is in the middle of, over the window: the code of a
 * sign-in, the wait while git and gh are run, and the choice of the name
 * and email.
 *
 * Whoever presents it closes it when the session is in none of these any
 * more, and calls ga_session_cancel () when the person closed it. */
#define GA_TYPE_SIGN_IN_DIALOG (ga_sign_in_dialog_get_type ())
G_DECLARE_FINAL_TYPE (GaSignInDialog, ga_sign_in_dialog, GA, SIGN_IN_DIALOG, AdwDialog)

AdwDialog	*ga_sign_in_dialog_new	(GaSession	*session);

/* Whether the session is in something that the dialog shows. */
gboolean	 ga_sign_in_dialog_wanted (GaSession	*session);

G_END_DECLS
