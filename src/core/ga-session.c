/* SPDX-License-Identifier: MIT */

#include "ga-session.h"

#include <glib/gi18n.h>

#include "ga-error.h"
#include "ga-git.h"

/* The one profile of version 1. */
#define DEFAULT_PROFILE_ID "personal"

struct _GaSession {
	GObject parent_instance;

	GaGithub	*github;
	GaProfileStore	*store;

	GaState		 state;
	char		*missing_tool;
	char		*code;
	char		*uri;
	GaAccount	*account;
	GaUser		*user;
	GaIdentity	*identity;
	gboolean	 git_uses_gh;
	char		*git_version;	/* NULL when git is missing or did not say */
	char		*gh_version;
	GError		*error;
	gboolean	 error_from_refresh;	/* a refresh that goes well takes it away */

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

static void
refresh_done (GaSession *self,
	      GaState state,
	      const char *missing_tool)
{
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
	changed (self);
}

static void
refresh_account_cb (GObject *source,
		    GAsyncResult *res,
		    gpointer user_data)
{
	g_autoptr(GaSession) self = call_end (user_data);
	g_autoptr(GaAccount) account = NULL;
	GError *error = NULL;
	gboolean answered = ga_github_get_account_finish (GA_GITHUB (source), res, &account, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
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
			g_clear_pointer (&self->account, ga_account_free);
			refresh_done (self, GA_STATE_SIGNED_OUT, NULL);
		} else {
			refresh_done (self, self->state, NULL);
		}
		return;
	}

	g_clear_pointer (&self->account, ga_account_free);
	self->account = g_steal_pointer (&account);
	/* The file is read again: a person can have changed it. One that
	 * cannot be used is as no profiles, and the store says why. */
	ga_profile_store_load (self->store, NULL);
	if (!self->refresh_failed && self->error_from_refresh)
		g_clear_error (&self->error);

	if (self->account == NULL) {
		GPtrArray *profiles = ga_profile_store_get_profiles (self->store);

		/* Signed out at a terminal: a profile is of an account that is
		 * signed in. */
		if (profiles->len > 0) {
			while (profiles->len > 0)
				ga_profile_store_remove (self->store, ((GaProfile *) g_ptr_array_index (profiles, 0))->id);
			ga_profile_store_save (self->store, NULL);
		}
		refresh_done (self, GA_STATE_SIGNED_OUT, NULL);
	} else if (ga_profile_store_find_login (self->store, self->account->login) != NULL) {
		refresh_done (self, GA_STATE_SIGNED_IN, NULL);
	} else {
		refresh_done (self, GA_STATE_FOUND_ACCOUNT, NULL);
	}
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
	ga_github_get_account_async (self->github, cancellable, refresh_account_cb, call_new (self, cancellable));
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

void
ga_session_refresh (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state == GA_STATE_SIGNING_IN || self->state == GA_STATE_SETTING_UP ||
	    self->state == GA_STATE_CHOOSING_IDENTITY)
		return;
	stop (&self->refreshing);
	self->refreshing = g_cancellable_new ();
	self->refresh_failed = FALSE;
	ga_git_get_identity_async (self->refreshing, refresh_identity_cb, call_new (self, self->refreshing));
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
		fail_operation (self, error);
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
		fail_operation (self, error);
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
	g_autoptr(GaAccount) account = NULL;
	GError *error = NULL;
	gboolean answered = ga_github_get_account_finish (GA_GITHUB (source), res, &account, &error);

	if (self == NULL) {
		g_clear_error (&error);
		return;
	}
	if (answered && account == NULL)
		g_set_error_literal (&error, GA_ERROR, GA_ERROR_FAILED, _("GitHub CLI has no account signed in."));
	if (account == NULL) {
		fail_operation (self, error);
		return;
	}
	ga_account_free (self->account);
	self->account = g_steal_pointer (&account);
	ga_github_get_user_async (self->github, self->operation, setup_user_cb, call_new (self, self->operation));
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
		fail_operation (self, error);
		return;
	}
	ga_github_get_account_async (self->github, self->operation, setup_account_cb, call_new (self, self->operation));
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
		ga_github_get_user_async (self->github, self->operation, setup_user_cb, call_new (self, self->operation));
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
	start_setup (self, TRUE);
}

void
ga_session_sign_in (GaSession *self)
{
	GCancellable *operation;

	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_SIGNED_OUT && self->state != GA_STATE_FOUND_ACCOUNT &&
	    self->state != GA_STATE_SIGNED_IN)
		return;
	operation = start_operation (self);
	self->state = GA_STATE_SIGNING_IN;
	changed (self);
	/* The prompt is not called once the operation is cancelled, which it is
	 * before the session goes. */
	ga_github_sign_in_async (self->github, sign_in_prompt_cb, self, operation, sign_in_cb,
				 call_new (self, operation));
}

void
ga_session_use_account (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_FOUND_ACCOUNT && self->state != GA_STATE_SIGNED_IN)
		return;
	start_operation (self);
	start_setup (self, TRUE);
}

void
ga_session_change_identity (GaSession *self)
{
	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_SIGNED_IN)
		return;
	start_operation (self);
	start_setup (self, FALSE);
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
	if (identity == NULL) {
		fail_operation (self, error);
		return;
	}
	ga_identity_free (self->identity);
	self->identity = identity;

	/* The profile has what git was left with. Version 1 has one profile:
	 * the account's own if it has one, and else the one there is. */
	existing = ga_profile_store_find_login (self->store, self->user->login);
	profile = existing != NULL ? ga_profile_copy (existing) : g_new0 (GaProfile, 1);
	if (existing == NULL) {
		profile->id = g_strdup (DEFAULT_PROFILE_ID);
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

	g_return_if_fail (GA_IS_SESSION (self));

	if (self->state != GA_STATE_CHOOSING_IDENTITY)
		return;
	if (!clean_choice (name, self->identity->name, FALSE, &clean_name, &error) ||
	    !clean_choice (email, self->identity->email, TRUE, &clean_email, &error)) {
		set_error (self, error, FALSE);
		changed (self);
		return;
	}
	operation = start_operation (self);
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
	settle (self);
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
	if (error != NULL)
		set_error (self, error, FALSE);
	/* The refresh finds the account gone, and removes its profile. */
	stop (&self->operation);
	ga_session_refresh (self);
}

void
ga_session_sign_out (GaSession *self,
		     const char *login)
{
	GCancellable *operation;

	g_return_if_fail (GA_IS_SESSION (self));
	g_return_if_fail (login != NULL);

	if ((self->state != GA_STATE_SIGNED_IN && self->state != GA_STATE_FOUND_ACCOUNT) || self->account == NULL)
		return;
	if (g_strcmp0 (self->account->login, login) != 0)
		return;
	operation = start_operation (self);
	self->state = GA_STATE_LOADING;
	changed (self);
	ga_github_sign_out_async (self->github, self->account->login, operation, sign_out_cb, call_new (self, operation));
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
