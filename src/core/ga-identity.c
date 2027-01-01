/* SPDX-License-Identifier: MIT */

#include "ga-identity.h"

#include <glib/gi18n.h>

#include "ga-error.h"

GaIdentity *
ga_identity_new (const char *name,
		 const char *email)
{
	GaIdentity *identity = g_new0 (GaIdentity, 1);

	identity->name = g_strdup (name);
	identity->email = g_strdup (email);
	return identity;
}

GaIdentity *
ga_identity_copy (const GaIdentity *identity)
{
	return identity != NULL ? ga_identity_new (identity->name, identity->email) : NULL;
}

void
ga_identity_free (GaIdentity *identity)
{
	if (identity == NULL)
		return;
	g_free (identity->name);
	g_free (identity->email);
	g_free (identity);
}

char *
ga_identity_noreply (gint64 id,
		     const char *login)
{
	return g_strdup_printf ("%" G_GINT64_FORMAT "+%s@users.noreply.github.com", id, login);
}

static gboolean
same_email (const char *a,
	    const char *b)
{
	return a != NULL && b != NULL && g_ascii_strcasecmp (a, b) == 0;
}

GaIdentityOffer *
ga_identity_offer (const GaUser *user)
{
	GaIdentityOffer *offer = g_new0 (GaIdentityOffer, 1);
	g_autoptr(GStrvBuilder) emails = g_strv_builder_new ();
	g_autofree char *noreply = ga_identity_noreply (user->id, user->login);

	offer->name = g_strdup (user->name != NULL ? user->name : user->login);
	g_strv_builder_add (emails, noreply);
	if (user->primary_email != NULL && !same_email (user->primary_email, noreply))
		g_strv_builder_add (emails, user->primary_email);
	if (user->email != NULL && !same_email (user->email, noreply) && !same_email (user->email, user->primary_email))
		g_strv_builder_add (emails, user->email);
	offer->emails = g_strv_builder_end (emails);
	return offer;
}

void
ga_identity_offer_free (GaIdentityOffer *offer)
{
	if (offer == NULL)
		return;
	g_free (offer->name);
	g_strfreev (offer->emails);
	g_free (offer);
}

static gboolean
refuse (GError **error,
	const char *message)
{
	g_set_error_literal (error, GA_ERROR, GA_ERROR_INVALID, message);
	return FALSE;
}

static gboolean
check (const char *value,
       gboolean is_email,
       GError **error)
{
	const char *at;

	if (*value == '\0')
		return refuse (error, is_email ? _("The email cannot be empty.") : _("The name cannot be empty."));
	for (const char *p = value; *p != '\0'; p = g_utf8_next_char (p)) {
		gunichar c = g_utf8_get_char (p);

		if (g_unichar_iscntrl (c))
			return refuse (error, is_email ? _("The email cannot have a line break in it.")
						       : _("The name cannot have a line break in it."));
		if (is_email && (g_unichar_isspace (c) || c == '<' || c == '>'))
			return refuse (error, _("This does not look like an email address."));
	}
	if (!is_email)
		return TRUE;
	at = strchr (value, '@');
	if (at == NULL || at == value || at[1] == '\0')
		return refuse (error, _("This does not look like an email address."));
	return TRUE;
}

char *
ga_identity_clean (const char *value,
		   gboolean is_email,
		   GError **error)
{
	g_autofree char *clean = NULL;

	if (value == NULL || !g_utf8_validate (value, -1, NULL)) {
		refuse (error, is_email ? _("The email cannot be empty.") : _("The name cannot be empty."));
		return NULL;
	}
	clean = g_strstrip (g_strdup (value));
	if (!check (clean, is_email, error))
		return NULL;
	return g_steal_pointer (&clean);
}
