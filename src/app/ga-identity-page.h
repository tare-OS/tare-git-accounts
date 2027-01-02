/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

#include "ga-session.h"

G_BEGIN_DECLS

/* The choice of the name and email that git writes in a commit: what git has
 * now, which is kept unless the person says otherwise, beside what the
 * GitHub account offers. With nobody signed in there is no offer, and the
 * person types them. */
#define GA_TYPE_IDENTITY_PAGE (ga_identity_page_get_type ())
G_DECLARE_FINAL_TYPE (GaIdentityPage, ga_identity_page, GA, IDENTITY_PAGE, AdwBin)

/* For a session that is choosing the identity. */
GtkWidget	*ga_identity_page_new	(GaSession	*session);

G_END_DECLS
