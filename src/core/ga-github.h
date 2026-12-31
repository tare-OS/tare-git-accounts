/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* The account that is signed in on this computer. */
typedef struct {
	char	 *login;
	gboolean  valid;	/* GitHub still takes its token */
	char	**scopes;	/* what the token may do, such as "repo" */
	char	 *token_source;	/* where the token is kept, in gh's own word */
	gboolean  in_keyring;
} GaAccount;

/* What GitHub says of an account. */
typedef struct {
	gint64	 id;
	char	*login;
	char	*name;		/* NULL when the account has none */
	char	*email;		/* the public one; NULL when there is none */
} GaUser;

GaAccount	*ga_account_copy	(const GaAccount	*account);
void		 ga_account_free	(GaAccount		*account);
GaUser		*ga_user_copy		(const GaUser		*user);
void		 ga_user_free		(GaUser			*user);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (GaAccount, ga_account_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (GaUser, ga_user_free)

/* Called once during a sign-in, when there is a code for the person to type
 * at the address. */
typedef void (*GaGithubPromptFunc)	(const char	*code,
					 const char	*uri,
					 gpointer	 user_data);

/* Where the account comes from. gh is the one implementation: GaGh. A source
 * that takes its token from GNOME Online Accounts would be another, and what
 * uses this interface would not change. */
#define GA_TYPE_GITHUB (ga_github_get_type ())
G_DECLARE_INTERFACE (GaGithub, ga_github, GA, GITHUB, GObject)

struct _GaGithubInterface {
	GTypeInterface parent_iface;

	void		(*sign_in_async)	(GaGithub		*self,
						 GaGithubPromptFunc	 prompt,
						 gpointer		 prompt_data,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	gboolean	(*sign_in_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);
	void		(*setup_git_async)	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	gboolean	(*setup_git_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);
	void		(*get_account_async)	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	gboolean	(*get_account_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GaAccount	       **account,
						 GError		       **error);
	void		(*get_version_async)	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	char *		(*get_version_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);
	void		(*get_user_async)	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	GaUser *	(*get_user_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);
	void		(*sign_out_async)	(GaGithub		*self,
						 const char		*login,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
	gboolean	(*sign_out_finish)	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);
};

/* Signs in through the browser. Cancelling ends it. */
void		 ga_github_sign_in_async	(GaGithub		*self,
						 GaGithubPromptFunc	 prompt,
						 gpointer		 prompt_data,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_github_sign_in_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);

/* Makes git ask this source for the password of github.com. */
void		 ga_github_setup_git_async	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_github_setup_git_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);

/* The account that is signed in. TRUE with a NULL account means that the
 * source answered and nobody is signed in; FALSE that it did not answer. */
void		 ga_github_get_account_async	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_github_get_account_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GaAccount	       **account,
						 GError		       **error);

/* The version of what answers, as "2.108.0": of gh, for the source that is gh. */
void		 ga_github_get_version_async	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
char		*ga_github_get_version_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);

/* The details of the signed-in account, from GitHub: it needs a network. */
void		 ga_github_get_user_async	(GaGithub		*self,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
GaUser		*ga_github_get_user_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);

void		 ga_github_sign_out_async	(GaGithub		*self,
						 const char		*login,
						 GCancellable		*cancellable,
						 GAsyncReadyCallback	 callback,
						 gpointer		 user_data);
gboolean	 ga_github_sign_out_finish	(GaGithub		*self,
						 GAsyncResult		*result,
						 GError		       **error);

G_END_DECLS
