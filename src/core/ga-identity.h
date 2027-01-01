/* SPDX-License-Identifier: MIT */

#pragma once

#include "ga-github.h"

/* The name and email that git writes in a commit. A NULL field is one that
 * git does not have. */
typedef struct {
	char *name;
	char *email;
} GaIdentity;

GaIdentity	*ga_identity_new	(const char		*name,
					 const char		*email);
GaIdentity	*ga_identity_copy	(const GaIdentity	*identity);
void		 ga_identity_free	(GaIdentity		*identity);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (GaIdentity, ga_identity_free)

/* What a GitHub account offers for an identity. */
typedef struct {
	char	 *name;		/* the account's name, or its login when it has none */
	char	**emails;	/* the noreply address, then the account's own and the public one, if any */
} GaIdentityOffer;

/* The address GitHub gives every account, which hides the real one:
 * ID+LOGIN@users.noreply.github.com. */
char		*ga_identity_noreply	(gint64			 id,
					 const char		*login);
GaIdentityOffer	*ga_identity_offer	(const GaUser		*user);
void		 ga_identity_offer_free	(GaIdentityOffer	*offer);

/* A name or an email as it can be written to git: trimmed. It is refused,
 * with GA_ERROR_INVALID and a message for the person, when it is empty or
 * has a line break or another control character, and an email also when it
 * is not of the form someone@somewhere. */
char		*ga_identity_clean	(const char		*value,
					 gboolean		 is_email,
					 GError		       **error);
