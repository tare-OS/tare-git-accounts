/* SPDX-License-Identifier: MIT */

#pragma once

#include "ga-github.h"
#include "ga-identity.h"
#include "ga-profile.h"

G_BEGIN_DECLS

typedef enum {
	GA_STATE_LOADING,		/* not known yet */
	GA_STATE_TOOL_MISSING,		/* git or gh is not installed */
	GA_STATE_SIGNED_OUT,
	GA_STATE_SIGNING_IN,		/* there is a code once gh printed it */
	GA_STATE_FOUND_ACCOUNT,		/* gh has an account that has no profile yet */
	GA_STATE_SETTING_UP,		/* git and gh are being run */
	GA_STATE_CHOOSING_IDENTITY,	/* the person chooses the name and email */
	GA_STATE_SIGNED_IN
} GaState;

/* Everything Git Accounts knows and does, with no window: the window shows
 * it, and the top-bar icon too.
 *
 * gh says who is signed in and git what the identity is; the profiles file
 * says which identity goes with which account. A refresh reads the three and
 * settles the state:
 *
 *   gh has no account, no profile         SIGNED_OUT
 *   gh has an account, no profile of it   FOUND_ACCOUNT, and nothing is written
 *   gh has an account and its profile     SIGNED_IN
 *   gh has no account, a profile          SIGNED_OUT, and the profile is removed
 *
 * The signal "changed" comes after any of what the getters give changed. */
#define GA_TYPE_SESSION (ga_session_get_type ())
G_DECLARE_FINAL_TYPE (GaSession, ga_session, GA, SESSION, GObject)

GaSession	 *ga_session_new		(GaGithub	*github,
						 GaProfileStore	*store);

GaState		  ga_session_get_state		(GaSession	*self);
/* "git" or "gh", in TOOL_MISSING. */
const char	 *ga_session_get_missing_tool	(GaSession	*self);
/* The code to type at the address, in SIGNING_IN; NULL until gh printed it. */
const char	 *ga_session_get_code		(GaSession	*self);
const char	 *ga_session_get_uri		(GaSession	*self);
/* Who gh has signed in, or NULL. */
const GaAccount	 *ga_session_get_account	(GaSession	*self);
/* What GitHub says of the account, in CHOOSING_IDENTITY. */
const GaUser	 *ga_session_get_user		(GaSession	*self);
/* What git has now. Never NULL; its fields are, when git has none. */
const GaIdentity *ga_session_get_identity	(GaSession	*self);
gboolean	  ga_session_get_git_uses_gh	(GaSession	*self);
/* The versions of git and of gh, as "2.53.0", from the last refresh. NULL
 * when the tool is missing, was not reached, or did not say. */
const char	 *ga_session_get_git_version	(GaSession	*self);
const char	 *ga_session_get_gh_version	(GaSession	*self);
/* The last thing that failed, for the person, or NULL. */
const GError	 *ga_session_get_error		(GaSession	*self);
void		  ga_session_clear_error	(GaSession	*self);
GaProfileStore	 *ga_session_get_store		(GaSession	*self);

/* Reads gh, git and the file again. It does nothing during a sign-in, a
 * setup or the choice of the identity. */
void		  ga_session_refresh		(GaSession	*self);
/* Starts a sign-in through the browser. */
void		  ga_session_sign_in		(GaSession	*self);
/* Takes the account gh already has: sets git up for it and goes on to the
 * identity. Also sets git up again for the account that is signed in. */
void		  ga_session_use_account	(GaSession	*self);
/* Goes back to the choice of the identity, from SIGNED_IN. */
void		  ga_session_change_identity	(GaSession	*self);
/* Ends the choice: writes to git what is given, where NULL keeps what git
 * has, and the profile. */
void		  ga_session_apply_identity	(GaSession	*self,
						 const char	*name,
						 const char	*email);
/* Leaves a sign-in, a setup or the choice of the identity. */
void		  ga_session_cancel		(GaSession	*self);
/* Signs out the account that is signed in, if LOGIN is its login. Whoever asks
 * says which account they mean: what the user agreed to may be a moment old,
 * and another account can have taken its place since. */
void		  ga_session_sign_out		(GaSession	*self,
						 const char	*login);

G_END_DECLS
