/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* What a push from a repository goes to. */
typedef enum {
	GA_REMOTE_NONE,		/* no remote, or an address that is none */
	GA_REMOTE_GITHUB_HTTPS,	/* github.com, with the sign-in that gh keeps */
	GA_REMOTE_GITHUB_SSH,	/* github.com, with an SSH key */
	GA_REMOTE_OTHER		/* another host, or a folder */
} GaRemoteKind;

/* What git would do in a folder: whose name and email a commit there would
 * have, and where a push would go. */
typedef struct {
	char	     *folder;
	gboolean      is_repository;
	char	     *name;		/* NULL when git has none there */
	char	     *name_origin;	/* the file it is from; NULL when it is local */
	gboolean      name_local;	/* from the repository's own settings */
	char	     *email;
	char	     *email_origin;
	gboolean      email_local;
	char	     *remote;		/* without a name or password; NULL when none */
	GaRemoteKind  remote_kind;
	gboolean      remote_has_account;	/* the address had a name or a password */
} GaRepository;

void		 ga_repository_free		(GaRepository		*repository);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (GaRepository, ga_repository_free)

/* A remote's address as it can be shown: an address can have a name and a
 * password or token in it, https://NAME:TOKEN@github.com/..., and those are
 * cut out. NULL, with GA_REMOTE_NONE, for what is no address. has_account
 * says that an address of the web had a name or a password. */
char		*ga_repository_clean_remote	(const char		*address,
						 GaRemoteKind		*kind,
						 gboolean		*has_account);

/* Asks git, and gh nothing. A folder that is in no repository is a result,
 * and no failure; git not installed is GA_ERROR_GIT_MISSING. */
void		 ga_repository_check_async	(const char		*folder,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
GaRepository	*ga_repository_check_finish	(GAsyncResult		*result,
						 GError		       **error);

G_END_DECLS
