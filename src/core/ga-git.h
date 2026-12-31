/* SPDX-License-Identifier: MIT */

#pragma once

#include "ga-identity.h"

/* git's global settings, read and written through `git config --global`
 * alone, so that GIT_CONFIG_GLOBAL and ~/.config/git/config are followed as
 * git follows them. Each call fails with GA_ERROR_GIT_MISSING when git is not
 * installed, and with GA_ERROR_FAILED and git's own words when git fails. */

/* The global user.name and user.email. A field is NULL when git has none. */
void		 ga_git_get_identity_async	(GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
GaIdentity	*ga_git_get_identity_finish	(GAsyncResult		*result,
						 GError		       **error);

/* Writes the name, the email or both. NULL leaves what git has. */
void		 ga_git_set_identity_async	(const char		*name,
						 const char		*email,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_git_set_identity_finish	(GAsyncResult		*result,
						 GError		       **error);

/* Makes the global name and email what is given, and nothing else: a field
 * that is NULL is taken out of git. */
void		 ga_git_put_identity_async	(const GaIdentity	*identity,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_git_put_identity_finish	(GAsyncResult		*result,
						 GError		       **error);
/* Whether git asks gh for the password of github.com. */
void		 ga_git_uses_gh_async		(GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_git_uses_gh_finish		(GAsyncResult		*result,
						 gboolean		*uses,
						 GError		       **error);

/* What `git --version` says, as "2.53.0". */
void		 ga_git_get_version_async	(GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
char		*ga_git_get_version_finish	(GAsyncResult		*result,
						 GError		       **error);
