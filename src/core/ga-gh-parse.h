/* SPDX-License-Identifier: MIT */

#pragma once

#include "ga-github.h"

#define GA_GH_HOST "github.com"
#define GA_GH_DEVICE_URI "https://github.com/login/device"

/* Finds the one-time code in what `gh auth login --web` has printed so far,
 * by its shape, XXXX-XXXX, and not by gh's wording, and the address to type
 * it at, which is GA_GH_DEVICE_URI when gh named none. FALSE while there is
 * no whole code yet. */
gboolean	 ga_gh_parse_login	(const char	 *text,
					 char		**code,
					 char		**uri);

/* The account of github.com in what `gh auth status --json hosts` printed:
 * the active one, or the first when none is. NULL with found FALSE and no
 * error when nobody is signed in there. */
GaAccount	*ga_gh_parse_status	(const char	 *json,
					 gboolean	 *found,
					 GError		**error);

/* Every account of github.com in it, GaAccount *, in gh's order: gh has the
 * active one first. None when nobody is signed in there; NULL with an error
 * for what is not gh's answer. */
GPtrArray	*ga_gh_parse_accounts	(const char	 *json,
					 GError		**error);
/* What `gh api user` printed, or `gh api users/LOGIN`. */
GaUser		*ga_gh_parse_user	(const char	 *json,
					 GError		**error);

/* The primary email in what `gh api user/emails` printed, or NULL when there
 * is none that GitHub has verified, or it is not that answer. */
char		*ga_gh_parse_primary_email	(const char	*json);

/* Where github.com has the picture of an account, which it gives to anyone
 * without a sign-in. NULL when the login is not made as a GitHub login is:
 * letters, digits, "-" and "_", 39 at most. */
char		*ga_gh_avatar_uri	(const char	 *login);
