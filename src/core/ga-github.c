/* SPDX-License-Identifier: MIT */

#include "ga-github.h"

G_DEFINE_INTERFACE (GaGithub, ga_github, G_TYPE_OBJECT)

static void
ga_github_default_init (GaGithubInterface *iface)
{
}

GaAccount *
ga_account_copy (const GaAccount *account)
{
	GaAccount *copy;

	if (account == NULL)
		return NULL;
	copy = g_new0 (GaAccount, 1);
	copy->login = g_strdup (account->login);
	copy->active = account->active;
	copy->valid = account->valid;
	copy->rejected = account->rejected;
	copy->scopes = g_strdupv (account->scopes);
	copy->token_source = g_strdup (account->token_source);
	copy->in_keyring = account->in_keyring;
	return copy;
}

const GaAccount *
ga_accounts_get_active (GPtrArray *accounts)
{
	for (guint i = 0; accounts != NULL && i < accounts->len; i++) {
		const GaAccount *account = g_ptr_array_index (accounts, i);

		if (account->active)
			return account;
	}
	return accounts != NULL && accounts->len > 0 ? g_ptr_array_index (accounts, 0) : NULL;
}

const GaAccount *
ga_accounts_find (GPtrArray *accounts,
		  const char *login)
{
	for (guint i = 0; accounts != NULL && login != NULL && i < accounts->len; i++) {
		const GaAccount *account = g_ptr_array_index (accounts, i);

		/* GitHub takes a login in any capitals. */
		if (g_ascii_strcasecmp (account->login, login) == 0)
			return account;
	}
	return NULL;
}

void
ga_account_free (GaAccount *account)
{
	if (account == NULL)
		return;
	g_free (account->login);
	g_strfreev (account->scopes);
	g_free (account->token_source);
	g_free (account);
}

GaUser *
ga_user_copy (const GaUser *user)
{
	GaUser *copy;

	if (user == NULL)
		return NULL;
	copy = g_new0 (GaUser, 1);
	copy->id = user->id;
	copy->login = g_strdup (user->login);
	copy->name = g_strdup (user->name);
	copy->email = g_strdup (user->email);
	copy->primary_email = g_strdup (user->primary_email);
	return copy;
}

void
ga_user_free (GaUser *user)
{
	if (user == NULL)
		return;
	g_free (user->login);
	g_free (user->name);
	g_free (user->email);
	g_free (user->primary_email);
	g_free (user);
}

void
ga_github_sign_in_async (GaGithub *self,
			 GaGithubPromptFunc prompt,
			 gpointer prompt_data,
			 GCancellable *cancellable,
			 GAsyncReadyCallback callback,
			 gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->sign_in_async (self, prompt, prompt_data, cancellable, callback, user_data);
}

gboolean
ga_github_sign_in_finish (GaGithub *self,
			  GAsyncResult *result,
			  GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), FALSE);
	return GA_GITHUB_GET_IFACE (self)->sign_in_finish (self, result, error);
}

void
ga_github_setup_git_async (GaGithub *self,
			   GCancellable *cancellable,
			   GAsyncReadyCallback callback,
			   gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->setup_git_async (self, cancellable, callback, user_data);
}

gboolean
ga_github_setup_git_finish (GaGithub *self,
			    GAsyncResult *result,
			    GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), FALSE);
	return GA_GITHUB_GET_IFACE (self)->setup_git_finish (self, result, error);
}

void
ga_github_get_version_async (GaGithub *self,
			     GCancellable *cancellable,
			     GAsyncReadyCallback callback,
			     gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->get_version_async (self, cancellable, callback, user_data);
}

char *
ga_github_get_version_finish (GaGithub *self,
			      GAsyncResult *result,
			      GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), NULL);
	return GA_GITHUB_GET_IFACE (self)->get_version_finish (self, result, error);
}

void
ga_github_get_accounts_async (GaGithub *self,
			      GCancellable *cancellable,
			      GAsyncReadyCallback callback,
			      gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->get_accounts_async (self, cancellable, callback, user_data);
}

gboolean
ga_github_get_accounts_finish (GaGithub *self,
			       GAsyncResult *result,
			       GPtrArray **accounts,
			       GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), FALSE);
	return GA_GITHUB_GET_IFACE (self)->get_accounts_finish (self, result, accounts, error);
}

void
ga_github_switch_async (GaGithub *self,
			const char *login,
			GCancellable *cancellable,
			GAsyncReadyCallback callback,
			gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	g_return_if_fail (login != NULL);
	GA_GITHUB_GET_IFACE (self)->switch_async (self, login, cancellable, callback, user_data);
}

gboolean
ga_github_switch_finish (GaGithub *self,
			 GAsyncResult *result,
			 GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), FALSE);
	return GA_GITHUB_GET_IFACE (self)->switch_finish (self, result, error);
}

void
ga_github_get_user_async (GaGithub *self,
			  const char *login,
			  GCancellable *cancellable,
			  GAsyncReadyCallback callback,
			  gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->get_user_async (self, login, cancellable, callback, user_data);
}

GaUser *
ga_github_get_user_finish (GaGithub *self,
			   GAsyncResult *result,
			   GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), NULL);
	return GA_GITHUB_GET_IFACE (self)->get_user_finish (self, result, error);
}

void
ga_github_sign_out_async (GaGithub *self,
			  const char *login,
			  GCancellable *cancellable,
			  GAsyncReadyCallback callback,
			  gpointer user_data)
{
	g_return_if_fail (GA_IS_GITHUB (self));
	GA_GITHUB_GET_IFACE (self)->sign_out_async (self, login, cancellable, callback, user_data);
}

gboolean
ga_github_sign_out_finish (GaGithub *self,
			   GAsyncResult *result,
			   GError **error)
{
	g_return_val_if_fail (GA_IS_GITHUB (self), FALSE);
	return GA_GITHUB_GET_IFACE (self)->sign_out_finish (self, result, error);
}
