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
	GA_STATE_SWITCHING,		/* another profile is being put in use */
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
/* Who gh has signed in and uses, or NULL: the active account. */
const GaAccount	 *ga_session_get_account	(GaSession	*self);
/* Everyone gh has signed in, GaAccount *. Never NULL. */
GPtrArray	 *ga_session_get_accounts	(GaSession	*self);
/* The profile git's name and email belong to, or NULL when they are
 * nobody's, which can be so with profiles. */
const GaProfile	 *ga_session_get_profile_in_use	(GaSession	*self);
/* gh uses one account and git has the name and email of another: the active
 * account is not the one of the profile in use, and one of the two has a
 * profile. Something outside the app did that, and the app writes nothing
 * until the person says which they want. */
gboolean	  ga_session_is_out_of_step	(GaSession	*self);
/* What GitHub says of the account, in CHOOSING_IDENTITY. NULL there when
 * nobody is signed in, and the choice is of git's name and email alone. */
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
/* Starts a sign-in through the browser: the first account, or one more.
 * The account that signs in becomes the one gh uses, and its profile, once
 * the identity is chosen, the one in use.
 *
 * What is started and not finished leaves gh on the account it was on: a
 * sign-in that ends on an account that has a profile already, which is said,
 * and one that is left or fails before its profile is written. The account
 * stays signed in, with no profile. */
void		  ga_session_sign_in		(GaSession	*self);
/* The same for an account that is here and whose sign-in GitHub no longer
 * takes. When it ends on that account, nothing else changes: gh uses the
 * account it used, and nothing is said. */
void		  ga_session_sign_in_again	(GaSession	*self,
						 const char	*login);
/* Takes an account gh already has: makes it the one gh uses when it is not,
 * sets git up for it and goes on to the identity. NULL is the account gh
 * uses, also to set git up again for it. */
void		  ga_session_use_account	(GaSession	*self,
						 const char	*login);
/* Goes to the choice of the identity of a profile; NULL is the profile of
 * the account gh uses. For the profile in use the choice is written to git
 * and to the profile; for another, to the profile alone, and git gets it
 * when the profile is switched to. In SIGNED_OUT there is no profile, and
 * the choice is written to git alone. */
void		  ga_session_change_identity	(GaSession	*self,
						 const char	*profile_id);
/* In CHOOSING_IDENTITY, whether what git has can be kept: it is nobody's
 * yet, or it is this profile's. FALSE for one more profile, and for one that
 * is not in use: what git has is then another profile's, and stays in it. */
gboolean	  ga_session_can_keep_identity	(GaSession	*self);
/* Ends the choice: writes to git what is given, where NULL keeps what git
 * has, and the profile. */
void		  ga_session_apply_identity	(GaSession	*self,
						 const char	*name,
						 const char	*email);
/* Puts a profile in use: gh uses its account, and git has its name and
 * email. From SIGNED_IN and FOUND_ACCOUNT; in LOADING it waits for gh and git
 * to be read, which it starts when nothing does. It does nothing for the
 * profile that is in use, with gh on its account.
 *
 * What fails half way is put back: git's name and email, and gh's account.
 * The state is SWITCHING until it has ended and all was read again. */
void		  ga_session_switch		(GaSession	*self,
						 const char	*profile_id);
/* The profile after the one in use, in the file's order, and after the last the
 * first: what a switch with no profile named goes to. One whose sign-in GitHub
 * no longer takes is passed over. NULL when there is no other, outside
 * SIGNED_IN, and out of step, where the person says which they want. */
const GaProfile	 *ga_session_get_next_profile	(GaSession	*self);
/* The profile a switch is going to, in SWITCHING; NULL elsewhere. */
const char	 *ga_session_get_switching	(GaSession	*self);
/* Leaves a sign-in, a setup or the choice of the identity. */
void		  ga_session_cancel		(GaSession	*self);
/* Signs out an account that gh has, and removes its profile. Whoever asks
 * says which account they mean: what the user agreed to may be a moment old.
 * When it was the account of the profile in use, gh goes on with another of
 * its accounts, and that one's profile, if it has one, is put in use. */
void		  ga_session_sign_out		(GaSession	*self,
						 const char	*login);
/* Takes away all there is: signs out every account of github.com that gh
 * has, with a profile or not, then takes the name and email out of git and
 * deletes the profiles file, also one that cannot be used. From SIGNED_IN,
 * FOUND_ACCOUNT and SIGNED_OUT; FALSE elsewhere, when nothing was started.
 *
 * gh is read first, and when it does not answer nothing is taken away. When
 * an account cannot be signed out the others still are, and git's name and
 * email and that account's profile stay, so that it can be asked again. The
 * state is LOADING until it has ended and all was read again. */
gboolean	  ga_session_reset		(GaSession	*self);

G_END_DECLS
