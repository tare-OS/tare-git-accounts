/* SPDX-License-Identifier: MIT */

#include "ga-session.h"

#include <glib/gi18n.h>

#include "ga-error.h"
#include "ga-git.h"

struct _GaSession {
	GObject parent_instance;

	GaGithub	*github;
	GaProfileStore	*store;

	GaState		 state;
	char		*missing_tool;
	char		*code;
	char		*uri;
	GPtrArray	*accounts;	/* GaAccount *, all that gh has; never NULL */
	GaAccount	*account;	/* the active one of them */
	GaUser		*user;
	GaIdentity	*identity;
	gboolean	 git_uses_gh;
	char		*git_version;	/* NULL when git is missing or did not say */
	char		*gh_version;
	GError		*error;
	gboolean	 error_from_refresh;	/* a refresh that goes well takes it away */

	char		*prior_login;	/* whom gh used when what runs began */
	gboolean	 may_have_moved;	/* gh can use another account since */
	gboolean	 signing_in;	/* what runs began with a sign-in */
	char		*again_login;	/* the account a sign-in is made again for */
	char		*user_login;	/* whose details are asked for; NULL: the active one's */
	char		*editing;	/* the profile, not in use, whose identity is chosen */
	gboolean	 writing;	/* git's name and email are being written */
	gboolean	 finish_sign_out;	/* the account of the profile in use is leaving */

	char		*switching;	/* the profile a switch is going to */
	char		*pending_switch;	/* one that waits for gh and git to be read */
	GaIdentity	*before;	/* what git had when the switch began */
	char		*before_login;	/* whom gh used, when the switch moved it */

	GPtrArray	*leaving;	/* the logins a reset has still to sign out */
	GString		*stuck;		/* the ones it could not, for the person */
	char		*stuck_reason;	/* why, for the first of them */

	GCancellable	*operation;	/* what the person started */
	GCancellable	*refreshing;
	gboolean	 refresh_failed;
};

enum {
	CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (GaSession, ga_session, G_TYPE_OBJECT)

/* What an asynchronous call is given to find the session again. The session
 * can be gone before the call ends, and the call can have been cancelled:
 * in both cases its result is dropped. */
typedef struct {
	GWeakRef	 session;
	GCancellable	*cancellable;
} Call;

static Call *
call_new (GaSession *self,
	  GCancellable *cancellable)
{
	Call *call = g_new0 (Call, 1);

	g_weak_ref_init (&call->session, self);
	call->cancellable = g_object_ref (cancellable);
	return call;
}

/* The session, with a reference, or NULL when the result is to be dropped. */
static GaSession *
call_end (gpointer user_data)
{
	Call *call = user_data;
	GaSession *self = g_weak_ref_get (&call->session);

	if (self != NULL && g_cancellable_is_cancelled (call->cancellable))
		g_clear_object (&self);
	g_weak_ref_clear (&call->session);
	g_object_unref (call->cancellable);
	g_free (call);
	return self;
}

static void
changed (GaSession *self)
{
	g_signal_emit (self, signals[CHANGED], 0);
}

/* Takes the error. */
static void
set_error (GaSession *self,
	   GError *error,
	   gboolean from_refresh)
{
	g_clear_error (&self->error);
	self->error = error;
	self->error_from_refresh = from_refresh;
}

static void
stop (GCancellable **cancellable)
{
	if (*cancellable != NULL)
		g_cancellable_cancel (*cancellable);
	g_clear_object (cancellable);
}

/* The start of something the person asked for: it takes the place of
 * whatever was running, and of the last failure. */
static GCancellable *
start_operation (GaSession *self)
{
	stop (&self->refreshing);
	stop (&self->operation);
	self->operation = g_cancellable_new ();
	g_clear_error (&self->error);
	return self->operation;
}

/* Something the person asked for failed, or was left: the state is what gh,
 * git and the file say. */
static void
settle (GaSession *self)
{
	stop (&self->operation);
	g_clear_pointer (&self->code, g_free);
	g_clear_pointer (&self->uri, g_free);
	self->state = GA_STATE_LOADING;
	changed (self);
	ga_session_refresh (self);
}

static void
fail_operation (GaSession *self,
		GError *error)
{
	set_error (self, error, FALSE);
	settle (self);
}

/* A refresh: git's identity, whether git uses gh, gh's account, the file. */

static gboolean switch_to (GaSession *self, const char *profile_id);

static void
refresh_done (GaSession *self,
	      GaState state,
	      const char *missing_tool)
{
	g_autofree char *next = NULL;
	gboolean said = FALSE;

	g_clear_object (&self->refreshing);
	g_free (self->missing_tool);
	self->missing_tool = g_strdup (missing_tool);
	/* What a tool was is not shown as what it is. Without git, gh is not
	 * looked for. */
	if (missing_tool != NULL)
		g_clear_pointer (&self->gh_version, g_free);
	if (g_strcmp0 (missing_tool, "git") == 0)
		g_clear_pointer (&self->git_version, g_free);
	self->state = state;

	/* A switch that waited for this read follows it with nothing said in
	 * between: who listens would take the state for the end of it all. */
	if (self->pending_switch != NULL) {
		next = g_steal_pointer (&self->pending_switch);
		said = switch_to (self, next);
	}
	if (!said && self->finish_sign_out && state == GA_STATE_SIGNED_IN &&
	    ga_profile_store_get_active (self->store) == NULL) {
		/* The account gh went on with has a profile: git gets its name
		 * and email. Also when the switch that waited was to the
		 * profile that has just gone. */
		g_free (next);
		next = g_strdup (ga_profile_store_find_login (self->store, self->account->login)->id);
		said = switch_to (self, next);
	}
	self->finish_sign_out = FALSE;
	if (!said)
		changed (self);
}

static gboolean
same_login (const char *one,
	    const char *other)
{
	/* GitHub takes a login in any capitals. */
	return one != NULL && other != NULL && g_ascii_strcasecmp (one, other) == 0;
}

/* Whether the profile in use is the one of the account gh uses. */
static gboolean
in_step (GaSession *self)
{
	const GaProfile *in_use = ga_profile_store_get_active (self->store);

	return in_use != NULL && self->account != NULL && same_login (in_use->github_login, self->account->login);
}

/* Makes the file agree with gh and git, after they were read. The file's
 * "active" is the profile git's name and email belong to:
 *
 *   - a profile is of an account that is signed in, so one whose account gh
 *     no longer has goes, and when it was the one in use, none is;
 *   - in step, what git has is the profile's: a name changed at a terminal
 *     is the profile's from then on. Never an empty value: git that lost its
 *     settings does not empty a profile;
 *   - out of step, the profile of the account gh uses is in use when git has
 *     exactly its name and email: a switch that was made whole, by the app
 *     before it was stopped or by hand, is taken as made;
 *   - otherwise nothing is written: gh was switched at a terminal, and git
 *     still has the name and email of another account. Taking them for the
 *     active account's would lose its own. */
static void
reconcile (GaSession *self)
{
	GPtrArray *profiles = ga_profile_store_get_profiles (self->store);
	gboolean changed = FALSE;

	for (guint i = profiles->len; i > 0; i--) {
		const GaProfile *profile = g_ptr_array_index (profiles, i - 1);

		if (ga_accounts_find (self->accounts, profile->github_login) == NULL) {
			g_autofree char *id = g_strdup (profile->id);

			ga_profile_store_remove (self->store, id);
			changed = TRUE;
		}
	}

	/* Without what git has, there is nothing to tell whose it is. */
	if (self->account != NULL && !self->refresh_failed) {
		const GaProfile *in_use = ga_profile_store_get_active (self->store);
		const GaProfile *of_active = ga_profile_store_find_login (self->store, self->account->login);
		const GaIdentity *git = self->identity;

		if (in_step (self)) {
			gboolean name = git->name != NULL && g_strcmp0 (git->name, in_use->name) != 0;
			gboolean email = git->email != NULL && g_strcmp0 (git->email, in_use->email) != 0;

			if (name || email) {
				g_autoptr(GaProfile) copy = ga_profile_copy (in_use);

				if (name) {
					g_free (copy->name);
					copy->name = g_strdup (git->name);
				}
				if (email) {
					g_free (copy->email);
					copy->email = g_strdup (git->email);
				}
				ga_profile_store_put (self->store, copy, FALSE);
				changed = TRUE;
			}
		} else if (of_active != NULL && g_strcmp0 (of_active->name, git->name) == 0 &&
			   g_strcmp0 (of_active->email, git->email) == 0) {
			ga_profile_store_set_active (self->store, of_active->id);
			changed = TRUE;
		}
	}
	/* A file that cannot be written is said when the person does something
	 * that needs it; here it is as it was. */
	if (changed)
		ga_profile_store_save (self->store, NULL);
}

/* The state that what is known of gh and the file gives. */
static GaState
state_of_accounts (GaSession *self)
{
	if (self->account == NULL)
		return GA_STATE_SIGNED_OUT;
	return ga_profile_store_find_login (self->store, self->account->login) != NULL ? GA_STATE_SIGNED_IN
										       : GA_STATE_FOUND_ACCOUNT;
}

static void
refresh_account_cb (GObject *source,
		    GAsyncResult *res,
		    gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	g_autoptr(GPtrArray) accounts = NULL;
	g_autoptr(GaAccount) account = NULL;
	GError *error = NULL;
	gboolean answered = ga_github_get_accounts_finish (GA_GITHUB (source), res, &accounts, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (answered)
		account = ga_account_copy (ga_accounts_get_active (accounts));
	if (g_error_matches (error, GA_ERROR, GA_ERROR_GH_MISSING)) {
		g_clear_error (&error);
		refresh_done (self, GA_STATE_TOOL_MISSING, "gh");
		return;
	}
	if (!answered) {
		/* gh did not answer, which is not gh saying that nobody is signed
		 * in: what was known stays, and so does the file. gh is there,
		 * though, so it is no longer said to be missing. */
		set_error (self, error, TRUE);
		if (self->state == GA_STATE_LOADING || self->state == GA_STATE_TOOL_MISSING) {
			/* Nothing was known, or it was being read again: no
			 * account is shown with "signed out". */
			g_ptr_array_set_size (self->accounts, 0);
			g_clear_pointer (&self->account, ga_account_free);
			refresh_done (self, GA_STATE_SIGNED_OUT, NULL);
		} else if (self->state == GA_STATE_SWITCHING) {
			/* The read after a switch: the switch is over. */
			refresh_done (self, state_of_accounts (self), NULL);
		} else {
			refresh_done (self, self->state, NULL);
		}
		return;
	}

	g_ptr_array_unref (self->accounts);
	self->accounts = g_steal_pointer (&accounts);
	g_clear_pointer (&self->account, ga_account_free);
	self->account = g_steal_pointer (&account);
	/* The file is read again: a person can have changed it. One that
	 * cannot be used is as no profiles, and the store says why. */
	ga_profile_store_load (self->store, NULL);
	if (!self->refresh_failed && self->error_from_refresh)
		g_clear_error (&self->error);
	reconcile (self);

	refresh_done (self, state_of_accounts (self), NULL);
}

static void
refresh_gh_version_cb (GObject *source,
		       GAsyncResult *res,
		       gpointer user_data)
{
	Call *call = user_data;
	g_autoptr(GCancellable) cancellable = g_object_ref (call->cancellable);
	g_autoptr(GaSession) self = call_end (call);
	g_autoptr(GError) error = NULL;
	char *version = ga_github_get_version_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		g_free (version);
		return;
	}
	if (g_error_matches (error, GA_ERROR, GA_ERROR_GH_MISSING)) {
		refresh_done (self, GA_STATE_TOOL_MISSING, "gh");
		return;
	}
	/* A gh that does not say its version is still gh: nothing failed. */
	g_free (self->gh_version);
	self->gh_version = version;
	ga_github_get_accounts_async (self->github, cancellable, refresh_account_cb, call_new (self, cancellable));
}

static void
refresh_uses_cb (GObject *source,
		 GAsyncResult *res,
		 gpointer user_data)
{
	Call *call = user_data;
	g_autoptr(GCancellable) cancellable = g_object_ref (call->cancellable);
	g_autoptr(GaSession) self = call_end (call);
	gboolean uses = FALSE;

	ga_git_uses_gh_finish (res, &uses, NULL);
	if (self == NULL)
		return;
	self->git_uses_gh = uses;
	ga_github_get_version_async (self->github, cancellable, refresh_gh_version_cb, call_new (self, cancellable));
}

static void
refresh_git_version_cb (GObject *source,
			GAsyncResult *res,
			gpointer user_data)
{
	Call *call = user_data;
	g_autoptr(GCancellable) cancellable = g_object_ref (call->cancellable);
	g_autoptr(GaSession) self = call_end (call);
	/* A git that does not say its version is still git: nothing failed. */
	char *version = ga_git_get_version_finish (res, NULL);

	if (self == NULL) {
		g_free (version);
		return;
	}
	g_free (self->git_version);
	self->git_version = version;
	ga_git_uses_gh_async (cancellable, refresh_uses_cb, call_new (self, cancellable));
}

static void
refresh_identity_cb (GObject *source,
		     GAsyncResult *res,
		     gpointer user_data)
{
	Call *call = user_data;
	g_autoptr(GCancellable) cancellable = g_object_ref (call->cancellable);
	g_autoptr(GaSession) self = call_end (call);
	GError *error = NULL;
	GaIdentity *identity = ga_git_get_identity_finish (res, &error);

	if (self == NULL) {
		ga_identity_free (identity);
		g_clear_error (&error);
		return;
	}
	if (g_error_matches (error, GA_ERROR, GA_ERROR_GIT_MISSING)) {
		g_clear_error (&error);
		refresh_done (self, GA_STATE_TOOL_MISSING, "git");
		return;
	}
	if (identity != NULL) {
		ga_identity_free (self->identity);
		self->identity = identity;
	} else {
		/* git is there and could not be read: its own words say why. */
		self->refresh_failed = TRUE;
		set_error (self, error, TRUE);
	}
	ga_git_get_version_async (cancellable, refresh_git_version_cb, call_new (self, cancellable));
}

/* Reads everything again, whatever the state. */
static void
read_again (GaSession *self)
{
	stop (&self->refreshing);
	self->refreshing = g_cancellable_new ();
	self->refresh_failed = FALSE;
	ga_git_get_identity_async (self->refreshing, refresh_identity_cb, call_new (self, self->refreshing));
}

void
ga_session_refresh (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state == GA_STATE_SIGNING_IN || self->state == GA_STATE_SETTING_UP ||
	    self->state == GA_STATE_CHOOSING_IDENTITY || self->state == GA_STATE_SWITCHING)
		return;
	/* A sign-out, or gh being put back: it reads at its end, and a read
	 * beside it would find gh half way. */
	if (self->state == GA_STATE_LOADING && self->operation != NULL)
		return;
	read_again (self);
}

/* What the person starts that can move gh to another account: a sign-in, and
 * taking an account that is not the one gh uses. Left or failed before its
 * profile is written, it leaves gh on the account it was on. */

static GCancellable *
begin (GaSession *self)
{
	GCancellable *operation = start_operation (self);

	g_free (self->prior_login);
	self->prior_login = self->account != NULL ? g_strdup (self->account->login) : NULL;
	self->may_have_moved = FALSE;
	self->signing_in = FALSE;
	self->writing = FALSE;
	g_clear_pointer (&self->again_login, g_free);
	g_clear_pointer (&self->user_login, g_free);
	g_clear_pointer (&self->editing, g_free);
	return operation;
}

static void
leave_switched_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);

	/* What could not be put back is found by the read that follows. */
	ga_github_switch_finish (GA_GITHUB (source), res, NULL);
	if (self != NULL)
		settle (self);
}

/* Ends what was started, with gh on the account it was on. Takes the error,
 * which is what failed, or what there is to say; NULL when it was left. */
static void
leave (GaSession *self,
       GError *error)
{
	if (error != NULL)
		set_error (self, error, FALSE);
	if (!self->may_have_moved || self->prior_login == NULL) {
		settle (self);
		return;
	}
	self->may_have_moved = FALSE;
	stop (&self->operation);
	self->operation = g_cancellable_new ();
	g_clear_pointer (&self->code, g_free);
	g_clear_pointer (&self->uri, g_free);
	self->state = GA_STATE_LOADING;
	changed (self);
	ga_github_switch_async (self->github, self->prior_login, self->operation, leave_switched_cb,
				call_new (self, self->operation));
}

/* The setup: git is told to use gh, then the account and its details are
 * read, and git's identity, for the person to choose from. */

static void
setup_uses_cb (GObject *source,
	       GAsyncResult *res,
	       gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	gboolean uses = FALSE;

	ga_git_uses_gh_finish (res, &uses, NULL);
	if (self == NULL)
		return;
	self->git_uses_gh = uses;
	self->state = GA_STATE_CHOOSING_IDENTITY;
	changed (self);
}

static void
setup_identity_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	GaIdentity *identity = ga_git_get_identity_finish (res, &error);

	if (self == NULL) {
		ga_identity_free (identity);
		g_clear_error (&error);
		return;
	}
	if (identity == NULL) {
		leave (self, error);
		return;
	}
	ga_identity_free (self->identity);
	self->identity = identity;
	ga_git_uses_gh_async (self->operation, setup_uses_cb, call_new (self, self->operation));
}

static void
setup_user_cb (GObject *source,
	       GAsyncResult *res,
	       gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	GaUser *user = ga_github_get_user_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		ga_user_free (user);
		g_clear_error (&error);
		return;
	}
	if (user == NULL) {
		leave (self, error);
		return;
	}
	ga_user_free (self->user);
	self->user = user;
	ga_git_get_identity_async (self->operation, setup_identity_cb, call_new (self, self->operation));
}

static void
setup_account_cb (GObject *source,
		  GAsyncResult *res,
		  gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	g_autoptr(GPtrArray) accounts = NULL;
	g_autoptr(GaAccount) account = NULL;
	GError *error = NULL;
	gboolean answered = ga_github_get_accounts_finish (GA_GITHUB (source), res, &accounts, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (answered)
		account = ga_account_copy (ga_accounts_get_active (accounts));
	if (answered && account == NULL)
		g_set_error_literal (&error, GA_ERROR, GA_ERROR_FAILED, _("GitHub CLI has no account signed in."));
	if (account == NULL) {
		leave (self, error);
		return;
	}
	g_ptr_array_unref (self->accounts);
	self->accounts = g_steal_pointer (&accounts);
	ga_account_free (self->account);
	self->account = g_steal_pointer (&account);
	if (same_login (self->prior_login, self->account->login))
		self->may_have_moved = FALSE;

	/* A sign-in is for an account that has no profile yet. One that ends on
	 * an account that has one adds nothing. */
	if (self->signing_in && ga_profile_store_find_login (self->store, self->account->login) != NULL) {
		if (same_login (self->again_login, self->account->login)) {
			/* The sign-in that was to be made again was. */
			leave (self, NULL);
			return;
		}
		leave (self,
		       g_error_new (GA_ERROR, GA_ERROR_FAILED,
				    _("%s is already here. To add another account, choose it in the browser when GitHub asks who you are."),
				    self->account->login));
		return;
	}
	ga_github_get_user_async (self->github, self->user_login, self->operation, setup_user_cb,
				  call_new (self, self->operation));
}

static void
setup_git_cb (GObject *source,
	      GAsyncResult *res,
	      gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean done = ga_github_setup_git_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!done) {
		leave (self, error);
		return;
	}
	ga_github_get_accounts_async (self->github, self->operation, setup_account_cb, call_new (self, self->operation));
}

/* An operation is started already. */
static void
start_setup (GaSession *self,
	     gboolean with_git)
{
	self->state = GA_STATE_SETTING_UP;
	changed (self);
	if (with_git)
		ga_github_setup_git_async (self->github, self->operation, setup_git_cb, call_new (self, self->operation));
	else
		ga_github_get_user_async (self->github, self->user_login, self->operation, setup_user_cb,
					  call_new (self, self->operation));
}

/* The sign-in. */

static void
sign_in_prompt_cb (const char *code,
		   const char *uri,
		   gpointer user_data)
{
	GaSession *self = user_data;

	if (self->state != GA_STATE_SIGNING_IN)
		return;
	g_free (self->code);
	g_free (self->uri);
	self->code = g_strdup (code);
	self->uri = g_strdup (uri);
	changed (self);
}

static void
sign_in_cb (GObject *source,
	    GAsyncResult *res,
	    gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean signed_in = ga_github_sign_in_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	g_clear_pointer (&self->code, g_free);
	g_clear_pointer (&self->uri, g_free);
	if (!signed_in) {
		fail_operation (self, error);
		return;
	}
	/* gh uses the account that signed in, whichever it used before. */
	self->may_have_moved = self->prior_login != NULL;
	start_setup (self, TRUE);
}

static void
start_sign_in (GaSession *self,
	       const char *again_login)
{
	GCancellable *operation;

	if (self->state != GA_STATE_SIGNED_OUT && self->state != GA_STATE_FOUND_ACCOUNT &&
	    self->state != GA_STATE_SIGNED_IN)
		return;
	operation = begin (self);
	self->signing_in = TRUE;
	self->again_login = g_strdup (again_login);
	self->state = GA_STATE_SIGNING_IN;
	changed (self);
	/* The prompt is not called once the operation is cancelled, which it is
	 * before the session goes. */
	ga_github_sign_in_async (self->github, sign_in_prompt_cb, self, operation, sign_in_cb,
				 call_new (self, operation));
}

void
ga_session_sign_in (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));
	start_sign_in (self, NULL);
}

void
ga_session_sign_in_again (GaSession *self,
			  const char *login)
{
	g_return_if_fail (GA_IS_SESSION (self));
	g_return_if_fail (login != NULL);
	start_sign_in (self, login);
}

static void
use_switched_cb (GObject *source,
		 GAsyncResult *res,
		 gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean switched = ga_github_switch_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!switched) {
		leave (self, error);
		return;
	}
	self->may_have_moved = TRUE;
	start_setup (self, TRUE);
}

void
ga_session_use_account (GaSession *self,
			const char *login)
{
	GCancellable *operation;

	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_FOUND_ACCOUNT && self->state != GA_STATE_SIGNED_IN)
		return;
	if (login != NULL && self->account != NULL && !same_login (login, self->account->login)) {
		g_autofree char *wanted = NULL;
		const GaAccount *account = ga_accounts_find (self->accounts, login);

		if (account == NULL)
			return;
		wanted = g_strdup (account->login);
		operation = begin (self);
		self->state = GA_STATE_SETTING_UP;
		changed (self);
		ga_github_switch_async (self->github, wanted, operation, use_switched_cb, call_new (self, operation));
		return;
	}
	begin (self);
	start_setup (self, TRUE);
}

void
ga_session_change_identity (GaSession *self,
			    const char *profile_id)
{
	const GaProfile *profile;
	g_autofree char *id = NULL;
	g_autofree char *login = NULL;
	gboolean in_use;
	gboolean of_active;

	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state == GA_STATE_SIGNED_OUT) {
		/* Nobody's: git's name and email alone. Who signed in before
		 * is not whom they are of. */
		begin (self);
		g_clear_pointer (&self->user, ga_user_free);
		self->state = GA_STATE_SETTING_UP;
		changed (self);
		ga_git_get_identity_async (self->operation, setup_identity_cb, call_new (self, self->operation));
		return;
	}
	if (self->state != GA_STATE_SIGNED_IN && self->state != GA_STATE_FOUND_ACCOUNT)
		return;
	if (profile_id != NULL)
		profile = ga_profile_store_find_id (self->store, profile_id);
	else
		profile = self->account != NULL ? ga_profile_store_find_login (self->store, self->account->login) : NULL;
	if (profile == NULL)
		return;
	id = g_strdup (profile->id);
	login = g_strdup (profile->github_login);
	in_use = profile == ga_profile_store_get_active (self->store);
	of_active = self->account != NULL && same_login (login, self->account->login);

	begin (self);
	/* git has the name and email of the profile in use, and of no other:
	 * another's are in the file alone. */
	if (!in_use)
		self->editing = g_steal_pointer (&id);
	/* GitHub says the same of any account as of the one that asks. */
	if (!of_active)
		self->user_login = g_steal_pointer (&login);
	start_setup (self, FALSE);
}

gboolean
ga_session_can_keep_identity (GaSession *self)
{
	const GaProfile *in_use;

	g_return_val_if_fail (GA_IS_SESSION (self), FALSE);

	if (self->editing != NULL)
		return FALSE;
	/* With nobody signed in there is no other profile for it to be of. */
	if (self->user == NULL)
		return TRUE;
	in_use = ga_profile_store_get_active (self->store);
	return in_use == NULL || same_login (in_use->github_login, self->user->login);
}

/* The identity. */

static void
apply_read_cb (GObject *source,
	       GAsyncResult *res,
	       gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	GaIdentity *identity = ga_git_get_identity_finish (res, &error);
	const GaProfile *existing;
	GaProfile *profile;

	if (self == NULL) {
		ga_identity_free (identity);
		g_clear_error (&error);
		return;
	}
	/* git has the name and email of this account now: gh stays on it,
	 * whatever follows. */
	self->may_have_moved = FALSE;
	if (identity == NULL) {
		fail_operation (self, error);
		return;
	}
	ga_identity_free (self->identity);
	self->identity = identity;
	if (self->user == NULL) {
		/* Chosen with nobody signed in: a profile is of an account, so
		 * there is none to write. */
		settle (self);
		return;
	}

	/* The profile has what git was left with. An account has one profile,
	 * named from its login when it is new. */
	existing = ga_profile_store_find_login (self->store, self->user->login);
	profile = existing != NULL ? ga_profile_copy (existing) : g_new0 (GaProfile, 1);
	if (existing == NULL) {
		profile->id = ga_profile_store_new_id (self->store, self->user->login);
		profile->folders = g_new0 (char *, 1);
		profile->organizations = g_new0 (char *, 1);
	}
	g_free (profile->name);
	g_free (profile->email);
	g_free (profile->github_login);
	profile->name = g_strdup (self->identity->name);
	profile->email = g_strdup (self->identity->email);
	profile->github_login = g_strdup (self->user->login);
	profile->github_id = self->user->id;
	ga_profile_store_put (self->store, profile, TRUE);
	ga_profile_free (profile);

	if (!ga_profile_store_save (self->store, &error)) {
		/* git and gh are set up, and the file could not be written: the
		 * state is what a refresh finds, and the failure is said. */
		fail_operation (self, error);
		return;
	}
	stop (&self->operation);
	self->state = GA_STATE_SIGNED_IN;
	changed (self);
}

static void
apply_restored_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);

	ga_git_put_identity_finish (res, NULL);
	if (self == NULL)
		return;
	self->writing = FALSE;
	self->state = GA_STATE_CHOOSING_IDENTITY;
	changed (self);
}

static void
apply_written_cb (GObject *source,
		  GAsyncResult *res,
		  gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean written = ga_git_set_identity_finish (res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!written) {
		/* Back to the choice, with git's own words. */
		set_error (self, error, FALSE);
		if (!ga_session_can_keep_identity (self)) {
			/* The name can have been written and the email not. What
			 * git had is another profile's: it is put back, so that
			 * leaving now does not leave that profile with this name. */
			ga_git_put_identity_async (self->identity, self->operation, apply_restored_cb,
						   call_new (self, self->operation));
			return;
		}
		self->writing = FALSE;
		self->state = GA_STATE_CHOOSING_IDENTITY;
		changed (self);
		return;
	}
	ga_git_get_identity_async (self->operation, apply_read_cb, call_new (self, self->operation));
}

/* The value to write, or NULL to keep git's. FALSE when it cannot be. */
static gboolean
clean_choice (const char *value,
	      const char *current,
	      gboolean is_email,
	      char **clean,
	      GError **error)
{
	*clean = NULL;
	if (value == NULL) {
		if (current != NULL)
			return TRUE;
		/* There is nothing to keep. */
		ga_identity_clean ("", is_email, error);
		return FALSE;
	}
	*clean = ga_identity_clean (value, is_email, error);
	return *clean != NULL;
}

void
ga_session_apply_identity (GaSession *self,
			   const char *name,
			   const char *email)
{
	g_autofree char *clean_name = NULL;
	g_autofree char *clean_email = NULL;
	GError *error = NULL;
	GCancellable *operation;
	gboolean keeps;

	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_CHOOSING_IDENTITY)
		return;
	/* What git has is kept only where it is this profile's, or nobody's. */
	keeps = ga_session_can_keep_identity (self);
	if (!clean_choice (name, keeps ? self->identity->name : NULL, FALSE, &clean_name, &error) ||
	    !clean_choice (email, keeps ? self->identity->email : NULL, TRUE, &clean_email, &error)) {
		set_error (self, error, FALSE);
		changed (self);
		return;
	}
	if (self->editing != NULL) {
		/* A profile that is not in use: the file alone. */
		const GaProfile *profile = ga_profile_store_find_id (self->store, self->editing);

		g_clear_error (&self->error);
		if (profile != NULL) {
			g_autoptr(GaProfile) copy = ga_profile_copy (profile);

			g_free (copy->name);
			g_free (copy->email);
			copy->name = g_steal_pointer (&clean_name);
			copy->email = g_steal_pointer (&clean_email);
			ga_profile_store_put (self->store, copy, FALSE);
			if (!ga_profile_store_save (self->store, &error))
				set_error (self, error, FALSE);
		}
		/* The file is read again: it has what was written, or not. */
		settle (self);
		return;
	}
	operation = start_operation (self);
	self->writing = TRUE;
	self->state = GA_STATE_SETTING_UP;
	changed (self);
	ga_git_set_identity_async (clean_name, clean_email, operation, apply_written_cb, call_new (self, operation));
}

void
ga_session_cancel (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_SIGNING_IN && self->state != GA_STATE_SETTING_UP &&
	    self->state != GA_STATE_CHOOSING_IDENTITY)
		return;
	g_clear_error (&self->error);
	/* Left while git was being written: it can have the new name already,
	 * and gh stays on the account that name is of. The window then says
	 * that the two are not of one account, where gh put back would have
	 * the profile before take that name for its own. */
	if (self->writing)
		self->may_have_moved = FALSE;
	leave (self, NULL);
}

static void
sign_out_cb (GObject *source,
	     GAsyncResult *res,
	     gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;

	ga_github_sign_out_finish (GA_GITHUB (source), res, &error);
	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (error != NULL) {
		set_error (self, error, FALSE);
		self->finish_sign_out = FALSE;
	}
	/* The read finds the account gone, and removes its profile. */
	stop (&self->operation);
	read_again (self);
}

void
ga_session_sign_out (GaSession *self,
		     const char *login)
{
	const GaAccount *account;
	const GaProfile *in_use;
	g_autofree char *wanted = NULL;
	GCancellable *operation;

	g_return_if_fail (GA_IS_SESSION (self));
	g_return_if_fail (login != NULL);

	if (self->state != GA_STATE_SIGNED_IN && self->state != GA_STATE_FOUND_ACCOUNT)
		return;
	account = ga_accounts_find (self->accounts, login);
	if (account == NULL)
		return;
	wanted = g_strdup (account->login);
	in_use = ga_profile_store_get_active (self->store);
	operation = start_operation (self);
	/* gh goes on with another of its accounts when the one it uses leaves.
	 * When that was the account of the profile in use, the other's profile
	 * is put in use after it: the person was told so. When gh used another
	 * account already it does not move, and git keeps what it has. */
	self->finish_sign_out = account->active && in_use != NULL && same_login (in_use->github_login, wanted);
	self->state = GA_STATE_LOADING;
	changed (self);
	ga_github_sign_out_async (self->github, wanted, operation, sign_out_cb, call_new (self, operation));
}

/* The reset: every account of gh, one after the other, then git's name and
 * email, then the file. */

/* The reset is over, well or not. Takes the error. */
static void
reset_end (GaSession *self,
	   GError *error)
{
	if (error != NULL)
		set_error (self, error, FALSE);
	g_clear_pointer (&self->leaving, g_ptr_array_unref);
	if (self->stuck != NULL)
		g_string_free (g_steal_pointer (&self->stuck), TRUE);
	g_clear_pointer (&self->stuck_reason, g_free);
	/* A switch asked for meanwhile was to a profile that was leaving. */
	g_clear_pointer (&self->pending_switch, g_free);
	stop (&self->operation);
	read_again (self);
}

static void
reset_git_cb (GObject *source,
	      GAsyncResult *res,
	      gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;

	ga_git_put_identity_finish (res, &error);
	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	/* The accounts are gone, so their profiles go whatever git did. What
	 * failed first is what is said. */
	ga_profile_store_clear (self->store, error == NULL ? &error : NULL);
	reset_end (self, error);
}

static void reset_next (GaSession *self);

static void
reset_sign_out_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	g_autoptr(GError) error = NULL;
	gboolean gone = ga_github_sign_out_finish (GA_GITHUB (source), res, &error);

	if (self == NULL)
		return;
	if (!gone) {
		if (self->stuck == NULL)
			self->stuck = g_string_new (NULL);
		else
			g_string_append (self->stuck, ", ");
		g_string_append (self->stuck, g_ptr_array_index (self->leaving, 0));
		if (self->stuck_reason == NULL)
			self->stuck_reason = g_strdup (error->message);
	}
	g_ptr_array_remove_index (self->leaving, 0);
	reset_next (self);
}

static void
reset_next (GaSession *self)
{
	g_autoptr(GaIdentity) nobody = NULL;

	if (self->leaving->len > 0) {
		ga_github_sign_out_async (self->github, g_ptr_array_index (self->leaving, 0), self->operation,
					  reset_sign_out_cb, call_new (self, self->operation));
		return;
	}
	if (self->stuck != NULL) {
		/* What git has can be the account's that stays. The read that
		 * follows removes the profiles of the ones that left. */
		reset_end (self,
			   /* Translators: the first %s is one or more logins, the second what gh said. */
			   g_error_new (GA_ERROR, GA_ERROR_FAILED,
					_("The reset did not finish. Still signed in: %s. %s"),
					self->stuck->str, self->stuck_reason));
		return;
	}
	nobody = ga_identity_new (NULL, NULL);
	ga_git_put_identity_async (nobody, self->operation, reset_git_cb, call_new (self, self->operation));
}

static void
reset_accounts_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	g_autoptr(GPtrArray) accounts = NULL;
	GError *error = NULL;
	gboolean answered = ga_github_get_accounts_finish (GA_GITHUB (source), res, &accounts, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!answered) {
		reset_end (self, error);
		return;
	}
	self->leaving = g_ptr_array_new_with_free_func (g_free);
	/* The one gh uses is the last: gh then never goes on with another. */
	for (guint i = 0; i < accounts->len; i++) {
		const GaAccount *account = g_ptr_array_index (accounts, i);

		g_ptr_array_insert (self->leaving, account->active ? -1 : 0, g_strdup (account->login));
	}
	reset_next (self);
}

gboolean
ga_session_reset (GaSession *self)
{
	GCancellable *operation;

	g_return_val_if_fail (GA_IS_SESSION (self), FALSE);

	if (self->state != GA_STATE_SIGNED_IN && self->state != GA_STATE_FOUND_ACCOUNT &&
	    self->state != GA_STATE_SIGNED_OUT)
		return FALSE;
	operation = start_operation (self);
	self->state = GA_STATE_LOADING;
	changed (self);
	/* Everyone gh has now: a terminal can have signed in one more. */
	ga_github_get_accounts_async (self->github, operation, reset_accounts_cb, call_new (self, operation));
	return TRUE;
}

/* The switch: gh's account, then git's name and email, then the file. What
 * was changed before a step failed is put back, so that gh is not left on
 * one account with git on another by the app's own doing. */

#define SWITCH_FAILURE_KEY "ga-session-switch-failure"

/* The switch is over, well or not: everything is read again, and the state
 * stays SWITCHING until it was. Takes the error. */
static void
switch_end (GaSession *self,
	    GError *error)
{
	if (error != NULL)
		set_error (self, error, FALSE);
	g_clear_pointer (&self->switching, g_free);
	g_clear_pointer (&self->before, ga_identity_free);
	g_clear_pointer (&self->before_login, g_free);
	stop (&self->operation);
	read_again (self);
}

/* After git was put back, and after gh was. */
static void
switch_undone_cb (GObject *source,
		  GAsyncResult *res,
		  gpointer user_data)
{
	Call *call = user_data;
	GError *failure = g_object_steal_data (G_OBJECT (call->cancellable), SWITCH_FAILURE_KEY);
	gboolean was_gh = source != NULL && GA_IS_GITHUB (source);
	g_autoptr(GaSession) self = call_end (call);

	/* What could not be put back is found by the read that follows. */
	if (was_gh)
		ga_github_switch_finish (GA_GITHUB (source), res, NULL);
	else
		ga_git_put_identity_finish (res, NULL);
	if (self == NULL) {
		g_clear_error (&failure);
		return;
	}
	if (!was_gh && self->before_login != NULL) {
		g_object_set_data (G_OBJECT (self->operation), SWITCH_FAILURE_KEY, failure);
		ga_github_switch_async (self->github, self->before_login, self->operation, switch_undone_cb,
					call_new (self, self->operation));
		return;
	}
	switch_end (self, failure);
}

static void
switch_put_cb (GObject *source,
	       GAsyncResult *res,
	       gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean written = ga_git_put_identity_finish (res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!written) {
		/* One of the two can have been written: both go back to what
		 * they were, and then gh. */
		g_object_set_data (G_OBJECT (self->operation), SWITCH_FAILURE_KEY, error);
		ga_git_put_identity_async (self->before, self->operation, switch_undone_cb,
					   call_new (self, self->operation));
		return;
	}
	ga_profile_store_set_active (self->store, self->switching);
	/* A file that cannot be written is said, and nothing is put back: the
	 * next read finds the profile in use by its name and email. */
	ga_profile_store_save (self->store, &error);
	switch_end (self, error);
}

static void
switch_write (GaSession *self)
{
	const GaProfile *profile = ga_profile_store_find_id (self->store, self->switching);
	const GaProfile *in_use = ga_profile_store_get_active (self->store);
	g_autoptr(GaIdentity) identity = NULL;
	GError *error = NULL;

	if (profile == NULL) {
		switch_end (self, NULL);
		return;
	}
	identity = ga_identity_new (profile->name, profile->email);
	if (g_strcmp0 (identity->name, self->before->name) == 0 && g_strcmp0 (identity->email, self->before->email) == 0) {
		/* git has them already. */
		if (in_use != profile) {
			ga_profile_store_set_active (self->store, profile->id);
			ga_profile_store_save (self->store, &error);
		}
		switch_end (self, error);
		return;
	}
	ga_git_put_identity_async (identity, self->operation, switch_put_cb, call_new (self, self->operation));
}

static void
switch_gh_cb (GObject *source,
	      GAsyncResult *res,
	      gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	gboolean switched = ga_github_switch_finish (GA_GITHUB (source), res, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (!switched) {
		/* Nothing was changed. */
		switch_end (self, error);
		return;
	}
	switch_write (self);
}

static void
switch_read_cb (GObject *source,
		GAsyncResult *res,
		gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	GError *error = NULL;
	GaIdentity *identity = ga_git_get_identity_finish (res, &error);
	const GaProfile *profile;
	const GaAccount *account;

	if (self == NULL) {
		ga_identity_free (identity);
		g_clear_error (&error);
		return;
	}
	profile = ga_profile_store_find_id (self->store, self->switching);
	if (identity == NULL || profile == NULL) {
		ga_identity_free (identity);
		switch_end (self, error);
		return;
	}
	self->before = identity;
	if (self->account != NULL && same_login (profile->github_login, self->account->login)) {
		switch_write (self);
		return;
	}
	/* gh is given its own spelling of the login: it takes no other. */
	account = ga_accounts_find (self->accounts, profile->github_login);
	self->before_login = self->account != NULL ? g_strdup (self->account->login) : NULL;
	ga_github_switch_async (self->github, account != NULL ? account->login : profile->github_login,
				self->operation, switch_gh_cb, call_new (self, self->operation));
}

/* Starts the switch, or says why not. FALSE when there was nothing to do, and
 * nothing was said. */
static gboolean
switch_to (GaSession *self,
	   const char *profile_id)
{
	const GaProfile *profile;
	const GaAccount *account;
	GCancellable *operation;

	if (self->state != GA_STATE_SIGNED_IN && self->state != GA_STATE_FOUND_ACCOUNT)
		return FALSE;
	profile = ga_profile_store_find_id (self->store, profile_id);
	if (profile == NULL)
		return FALSE;
	if (profile == ga_profile_store_get_active (self->store) && in_step (self))
		return FALSE;
	account = ga_accounts_find (self->accounts, profile->github_login);
	if (account == NULL)
		return FALSE;
	if (account->rejected) {
		/* gh would switch, and the first push would fail. One that
		 * could not be checked is not stopped: a switch needs no network. */
		set_error (self,
			   g_error_new (GA_ERROR, GA_ERROR_FAILED,
					_("GitHub no longer takes the sign-in of %s. Sign in again to switch to it."),
					account->login),
			   FALSE);
		changed (self);
		return TRUE;
	}

	operation = start_operation (self);
	self->state = GA_STATE_SWITCHING;
	g_free (self->switching);
	self->switching = g_strdup (profile->id);
	changed (self);
	/* What git has now, to put back if the switch fails half way. */
	ga_git_get_identity_async (operation, switch_read_cb, call_new (self, operation));
	return TRUE;
}

void
ga_session_switch (GaSession *self,
		   const char *profile_id)
{
	g_return_if_fail (GA_IS_SESSION (self));
	g_return_if_fail (profile_id != NULL);

	if (self->state == GA_STATE_LOADING) {
		/* Nothing is known yet: after the read. What runs now, a
		 * sign-out or gh being put back, reads at its end, and is
		 * not ended by this. */
		g_free (self->pending_switch);
		self->pending_switch = g_strdup (profile_id);
		if (self->refreshing == NULL && self->operation == NULL)
			read_again (self);
		return;
	}
	switch_to (self, profile_id);
}

const GaProfile *
ga_session_get_next_profile (GaSession *self)
{
	GPtrArray *profiles;
	guint in_use;

	g_return_val_if_fail (GA_IS_SESSION (self), NULL);

	if (self->state != GA_STATE_SIGNED_IN || !in_step (self))
		return NULL;
	profiles = ga_profile_store_get_profiles (self->store);
	if (!g_ptr_array_find (profiles, ga_profile_store_get_active (self->store), &in_use))
		return NULL;
	for (guint i = 1; i < profiles->len; i++) {
		const GaProfile *profile = g_ptr_array_index (profiles, (in_use + i) % profiles->len);
		const GaAccount *account = ga_accounts_find (self->accounts, profile->github_login);

		if (account != NULL && !account->rejected)
			return profile;
	}
	return NULL;
}

const char *
ga_session_get_switching (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->state == GA_STATE_SWITCHING ? self->switching : NULL;
}

GaState
ga_session_get_state (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), GA_STATE_LOADING);
	return self->state;
}

const char *
ga_session_get_missing_tool (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->missing_tool;
}

const char *
ga_session_get_code (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->code;
}

const char *
ga_session_get_uri (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->uri;
}

const GaAccount *
ga_session_get_account (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->account;
}

const GaUser *
ga_session_get_user (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->user;
}

const GaIdentity *
ga_session_get_identity (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->identity;
}

const char *
ga_session_get_git_version (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->git_version;
}

const char *
ga_session_get_gh_version (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->gh_version;
}

gboolean
ga_session_get_git_uses_gh (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), FALSE);
	return self->git_uses_gh;
}

const GError *
ga_session_get_error (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->error;
}

void
ga_session_clear_error (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->error == NULL)
		return;
	g_clear_error (&self->error);
	changed (self);
}

GPtrArray *
ga_session_get_accounts (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->accounts;
}

const GaProfile *
ga_session_get_profile_in_use (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return ga_profile_store_get_active (self->store);
}

gboolean
ga_session_is_out_of_step (GaSession *self)
{
	const GaProfile *in_use;

	g_return_val_if_fail (GA_IS_SESSION (self), FALSE);

	if (self->account == NULL)
		return FALSE;
	in_use = ga_profile_store_get_active (self->store);
	if (in_use == NULL && ga_profile_store_find_login (self->store, self->account->login) == NULL)
		return FALSE;
	return !in_step (self);
}

GaProfileStore *
ga_session_get_store (GaSession *self)
{
	g_return_val_if_fail (GA_IS_SESSION (self), NULL);
	return self->store;
}

static void
ga_session_dispose (GObject *object)
{
	GaSession *self = GA_SESSION (object);

	/* gh is not left to wait for a sign-in that nobody watches. */
	stop (&self->operation);
	stop (&self->refreshing);
	G_OBJECT_CLASS (ga_session_parent_class)->dispose (object);
}

static void
ga_session_finalize (GObject *object)
{
	GaSession *self = GA_SESSION (object);

	g_clear_object (&self->github);
	g_clear_object (&self->store);
	g_free (self->missing_tool);
	g_free (self->git_version);
	g_free (self->gh_version);
	g_free (self->code);
	g_free (self->uri);
	g_free (self->prior_login);
	g_free (self->again_login);
	g_free (self->user_login);
	g_free (self->editing);
	g_free (self->switching);
	g_free (self->pending_switch);
	g_free (self->before_login);
	g_clear_pointer (&self->leaving, g_ptr_array_unref);
	if (self->stuck != NULL)
		g_string_free (self->stuck, TRUE);
	g_free (self->stuck_reason);
	ga_identity_free (self->before);
	g_ptr_array_unref (self->accounts);
	ga_account_free (self->account);
	ga_user_free (self->user);
	ga_identity_free (self->identity);
	g_clear_error (&self->error);
	G_OBJECT_CLASS (ga_session_parent_class)->finalize (object);
}

static void
ga_session_class_init (GaSessionClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = ga_session_dispose;
	object_class->finalize = ga_session_finalize;

	signals[CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
					 G_TYPE_NONE, 0);
}

static void
ga_session_init (GaSession *self)
{
	self->state = GA_STATE_LOADING;
	self->identity = ga_identity_new (NULL, NULL);
	self->accounts = g_ptr_array_new_with_free_func ((GDestroyNotify) ga_account_free);
}

GaSession *
ga_session_new (GaGithub *github,
		GaProfileStore *store)
{
	GaSession *self;

	g_return_val_if_fail (GA_IS_GITHUB (github), NULL);
	g_return_val_if_fail (GA_IS_PROFILE_STORE (store), NULL);

	self = g_object_new (GA_TYPE_SESSION, NULL);
	self->github = g_object_ref (github);
	self->store = g_object_ref (store);
	/* A file that cannot be used is as no profiles; the store says why. */
	ga_profile_store_load (store, NULL);
	return self;
}
