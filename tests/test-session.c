/* SPDX-License-Identifier: MIT */

#include <glib/gstdio.h>

#include "ga-error.h"
#include "ga-gh.h"
#include "ga-session.h"
#include "ga-test.h"

#define NOREPLY "583231+octo@users.noreply.github.com"
#define PROFILE_FILE \
	"[git-accounts]\nversion=1\nactive=personal\n\n" \
	"[profile personal]\nname=The Octocat\nemail=" NOREPLY "\ngithub-login=octo\ngithub-id=583231\n"

typedef struct {
	GaTestHome	*home;
	GaGh		*gh;
	GaProfileStore	*store;
	GaSession	*session;
	char		*path;
	int		 changes;
	GaState		 awaited;
	gboolean	 saw_code;
} Fixture;

static void
changed_cb (GaSession *session,
	    Fixture *f)
{
	f->changes++;
	if (ga_session_get_state (session) == GA_STATE_SIGNING_IN && ga_session_get_code (session) != NULL)
		f->saw_code = TRUE;
}

static Fixture *
fixture_new (gboolean with_git,
	     gboolean with_gh,
	     const char *file)
{
	Fixture *f = g_new0 (Fixture, 1);
	g_autofree char *folder = NULL;

	f->home = ga_test_home_new (with_git, with_gh);
	f->path = g_build_filename (f->home->home, ".config", "tare-git-accounts", "profiles.conf", NULL);
	if (file != NULL) {
		folder = g_path_get_dirname (f->path);
		g_mkdir_with_parents (folder, 0700);
		g_assert_true (g_file_set_contents (f->path, file, -1, NULL));
	}
	f->gh = ga_gh_new ();
	f->store = ga_profile_store_new (f->path);
	f->session = ga_session_new (GA_GITHUB (f->gh), f->store);
	g_signal_connect (f->session, "changed", G_CALLBACK (changed_cb), f);
	return f;
}

static void
fixture_free (Fixture *f)
{
	g_clear_object (&f->session);
	/* What was cancelled ends in the main loop. */
	while (g_main_context_iteration (NULL, FALSE))
		;
	g_object_unref (f->gh);
	g_object_unref (f->store);
	ga_test_home_free (f->home);
	g_free (f->path);
	g_free (f);
}

static gboolean
state_reached (gpointer data)
{
	Fixture *f = data;

	return ga_session_get_state (f->session) == f->awaited;
}

static void
wait_state (Fixture *f,
	    GaState state)
{
	f->awaited = state;
	if (!ga_test_wait (state_reached, f, 10000))
		g_error ("waited for state %d, and the state is %d", state, ga_session_get_state (f->session));
}

static gboolean
has_code (gpointer data)
{
	Fixture *f = data;

	return ga_session_get_state (f->session) == GA_STATE_SIGNING_IN && ga_session_get_code (f->session) != NULL;
}

static char *
calls (Fixture *f)
{
	char *text = ga_test_get_fake (f->home, "calls");

	return text != NULL ? text : g_strdup ("");
}

static char *
file (Fixture *f)
{
	char *content = NULL;

	g_file_get_contents (f->path, &content, NULL, NULL);
	return content;
}

static const GaProfile *
saved_profile (Fixture *f,
	       GaProfileStore **store)
{
	g_autoptr(GError) error = NULL;

	*store = ga_profile_store_new (f->path);
	g_assert_true (ga_profile_store_load (*store, &error));
	g_assert_no_error (error);
	return ga_profile_store_get_active (*store);
}

static void
assert_login_ended (Fixture *f)
{
	g_autofree char *pid = ga_test_get_fake (f->home, "pid");

	g_assert_nonnull (pid);
	for (int i = 0; i < 300 && ga_test_pid_alive (pid); i++) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}
	g_assert_false (ga_test_pid_alive (pid));
}

/* Signs in to the choice of the identity. */
static void
sign_in_to_choice (Fixture *f)
{
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_sign_in (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNING_IN);
	g_assert_null (ga_session_get_code (f->session));
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_true (f->saw_code);
}

static void
test_signed_out (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_LOADING);
	g_assert_nonnull (ga_session_get_identity (f->session));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_account (f->session));
	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (ga_session_get_identity (f->session)->name);
	g_assert_false (ga_session_get_git_uses_gh (f->session));
	g_assert_cmpint (f->changes, >=, 1);
	/* Looking writes nothing. */
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	fixture_free (f);
}

static void
test_tool_missing (gconstpointer data)
{
	const char *which = data;
	gboolean no_git = strchr (which, 'g') != NULL;
	gboolean no_gh = strchr (which, 'h') != NULL;
	Fixture *f = fixture_new (!no_git, !no_gh, NULL);

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_TOOL_MISSING);
	g_assert_cmpstr (ga_session_get_missing_tool (f->session), ==, no_git ? "git" : "gh");
	/* The version of the one that is there is known. */
	g_assert_null (ga_session_get_gh_version (f->session));
	if (no_git)
		g_assert_null (ga_session_get_git_version (f->session));
	else
		g_assert_nonnull (ga_session_get_git_version (f->session));
	/* Nothing can be started. */
	ga_session_sign_in (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_TOOL_MISSING);
	fixture_free (f);
}

static void
test_tool_comes (void)
{
	Fixture *f = fixture_new (TRUE, FALSE, NULL);
	g_autofree char *link = g_build_filename (f->home->bin, "gh", NULL);

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_TOOL_MISSING);
	/* The person installs gh and tries again. */
	g_assert_cmpint (symlink (g_getenv ("GA_FAKE_GH"), link), ==, 0);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_missing_tool (f->session));
	fixture_free (f);
}

static void
test_tool_comes_silent (void)
{
	Fixture *f = fixture_new (TRUE, FALSE, NULL);
	g_autofree char *link = g_build_filename (f->home->bin, "gh", NULL);

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_TOOL_MISSING);
	/* gh is installed, and does not answer: it is no longer said to be
	 * missing. */
	g_assert_cmpint (symlink (g_getenv ("GA_FAKE_GH"), link), ==, 0);
	ga_test_set_fake (f->home, "mode", "status-fail");
	f->changes = 0;
	ga_session_refresh (f->session);
	while (f->changes == 0)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_missing_tool (f->session));
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (ga_session_get_gh_version (f->session));
	fixture_free (f);
}

static void
test_silent_after_cancel (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);

	ga_test_set_fake (f->home, "account", "octo");
	ga_test_git_set ("user.name", "The Octocat");
	ga_test_git_set ("user.email", NOREPLY);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_change_identity (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);

	/* The choice is left, and gh does not answer the refresh that follows:
	 * the state says signed out, so no account is shown with it. */
	ga_test_set_fake (f->home, "mode", "status-fail");
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_null (ga_session_get_account (f->session));

	/* gh answers again, and the account is back. */
	ga_test_set_fake (f->home, "mode", NULL);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	fixture_free (f);
}

static void
test_sign_in (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autoptr(GaProfileStore) saved = NULL;
	g_autofree char *name = NULL;
	g_autofree char *email = NULL;
	const GaProfile *profile;

	sign_in_to_choice (f);
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "octo");
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	g_assert_null (ga_session_get_identity (f->session)->name);
	g_assert_null (ga_session_get_identity (f->session)->email);
	g_assert_true (ga_session_get_git_uses_gh (f->session));
	/* The profile waits for the identity. */
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));

	ga_session_apply_identity (f->session, "The Octocat", NOREPLY);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	name = ga_test_git_get ("user.name");
	email = ga_test_git_get ("user.email");
	g_assert_cmpstr (name, ==, "The Octocat");
	g_assert_cmpstr (email, ==, NOREPLY);
	g_assert_cmpstr (ga_session_get_identity (f->session)->name, ==, "The Octocat");
	g_assert_cmpstr (ga_session_get_identity (f->session)->email, ==, NOREPLY);

	profile = saved_profile (f, &saved);
	g_assert_nonnull (profile);
	g_assert_cmpstr (profile->id, ==, "personal");
	g_assert_cmpstr (profile->name, ==, "The Octocat");
	g_assert_cmpstr (profile->email, ==, NOREPLY);
	g_assert_cmpstr (profile->github_login, ==, "octo");
	g_assert_cmpint (profile->github_id, ==, 583231);
	g_assert_cmpuint (ga_profile_store_get_profiles (ga_session_get_store (f->session))->len, ==, 1);
	fixture_free (f);
}

static void
test_keep_identity (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autoptr(GaProfileStore) saved = NULL;
	g_autoptr(GaProfileStore) saved_again = NULL;
	g_autofree char *name = NULL;
	g_autofree char *email = NULL;
	g_autofree char *new_name = NULL;
	g_autofree char *same_email = NULL;
	const GaProfile *profile;

	ga_test_git_set ("user.name", "Old Name");
	ga_test_git_set ("user.email", "old@example.org");
	sign_in_to_choice (f);
	g_assert_cmpstr (ga_session_get_identity (f->session)->name, ==, "Old Name");
	g_assert_cmpstr (ga_session_get_identity (f->session)->email, ==, "old@example.org");

	ga_session_apply_identity (f->session, NULL, NULL);
	wait_state (f, GA_STATE_SIGNED_IN);
	name = ga_test_git_get ("user.name");
	email = ga_test_git_get ("user.email");
	g_assert_cmpstr (name, ==, "Old Name");
	g_assert_cmpstr (email, ==, "old@example.org");
	profile = saved_profile (f, &saved);
	g_assert_cmpstr (profile->name, ==, "Old Name");
	g_assert_cmpstr (profile->email, ==, "old@example.org");

	ga_session_change_identity (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "octo");
	ga_session_apply_identity (f->session, "  New  ", NULL);
	wait_state (f, GA_STATE_SIGNED_IN);
	new_name = ga_test_git_get ("user.name");
	same_email = ga_test_git_get ("user.email");
	g_assert_cmpstr (new_name, ==, "New");
	g_assert_cmpstr (same_email, ==, "old@example.org");
	profile = saved_profile (f, &saved_again);
	g_assert_cmpstr (profile->name, ==, "New");
	g_assert_cmpuint (ga_profile_store_get_profiles (saved_again)->len, ==, 1);
	fixture_free (f);
}

static void
test_bad_identity (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *name = NULL;

	sign_in_to_choice (f);
	ga_session_apply_identity (f->session, "a\nb", NULL);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);
	ga_session_apply_identity (f->session, "Fine", "not an email");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);
	name = ga_test_git_get ("user.name");
	g_assert_null (name);

	/* Git has no name here, so keeping it is not a choice. */
	ga_session_apply_identity (f->session, NULL, NOREPLY);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);

	ga_session_apply_identity (f->session, "Fine", NOREPLY);
	g_assert_null (ga_session_get_error (f->session));
	wait_state (f, GA_STATE_SIGNED_IN);
	fixture_free (f);
}

typedef struct {
	const char *mode;
	int code;
	const char *message;
} Failure;

static void
test_sign_in_fails (gconstpointer data)
{
	const Failure *failure = data;
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *log = NULL;

	/* Short only where the wait for the code is what fails. */
	if (failure->code == GA_ERROR_NO_CODE)
		ga_gh_set_timeouts (f->gh, 300, 960000);
	ga_test_set_fake (f->home, "mode", failure->mode);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, failure->code);
	if (failure->message != NULL)
		g_assert_cmpstr (ga_session_get_error (f->session)->message, ==, failure->message);
	g_assert_null (ga_session_get_code (f->session));
	log = calls (f);
	g_assert_null (strstr (log, "setup-git"));

	/* The next try starts clean. */
	ga_test_set_fake (f->home, "mode", NULL);
	ga_session_sign_in (f->session);
	g_assert_null (ga_session_get_error (f->session));
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	fixture_free (f);
}

static void
test_cancel (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	ga_test_set_fake (f->home, "mode", "login-hang");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_sign_in (f->session);
	g_assert_true (ga_test_wait (has_code, f, 10000));
	g_assert_cmpstr (ga_session_get_code (f->session), ==, "A1B2-C3D4");
	g_assert_cmpstr (ga_session_get_uri (f->session), ==, "https://github.com/login/device");
	/* A refresh does not disturb a sign-in. */
	ga_session_refresh (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNING_IN);

	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (ga_session_get_code (f->session));
	assert_login_ended (f);
	fixture_free (f);
}

static void
test_dispose (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	ga_test_set_fake (f->home, "mode", "login-hang");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_sign_in (f->session);
	g_assert_true (ga_test_wait (has_code, f, 10000));

	/* The window, or the app, is closed: gh is not left to wait for GitHub. */
	g_object_add_weak_pointer (G_OBJECT (f->session), (gpointer *) &f->session);
	g_object_unref (f->session);
	g_assert_null (f->session);
	assert_login_ended (f);
	fixture_free (f);
}

static void
test_found_account (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *before = NULL;
	g_autofree char *after = NULL;

	ga_test_set_fake (f->home, "account", "octo");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	/* Nothing is written before the person says so. */
	before = calls (f);
	g_assert_null (strstr (before, "setup-git"));
	g_assert_false (ga_session_get_git_uses_gh (f->session));
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));

	ga_session_use_account (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SETTING_UP);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	after = calls (f);
	g_assert_nonnull (strstr (after, "auth setup-git --hostname github.com"));
	g_assert_null (strstr (after, "auth login"));
	g_assert_true (ga_session_get_git_uses_gh (f->session));
	fixture_free (f);
}

static void
test_setup_fails (gconstpointer mode)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_test_set_fake (f->home, "mode", mode);
	ga_session_sign_in (f->session);
	/* gh has the account now, and git is not set up for it. */
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));

	ga_test_set_fake (f->home, "mode", NULL);
	ga_session_use_account (f->session);
	g_assert_null (ga_session_get_error (f->session));
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	fixture_free (f);
}

static void
test_abandoned (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *name = NULL;

	sign_in_to_choice (f);
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	name = ga_test_git_get ("user.name");
	g_assert_null (name);
	fixture_free (f);
}

static void
test_cancel_change (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);
	g_autofree char *before = NULL;
	g_autofree char *after = NULL;

	ga_test_set_fake (f->home, "account", "octo");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	before = file (f);
	ga_session_change_identity (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	after = file (f);
	g_assert_cmpstr (after, ==, before);

	/* GitHub cannot be asked: the choice does not open, and says why. */
	ga_test_set_fake (f->home, "mode", "user-fail");
	ga_session_change_identity (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	ga_session_clear_error (f->session);
	g_assert_null (ga_session_get_error (f->session));
	fixture_free (f);
}

static void
test_sign_out (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);
	g_autoptr(GaProfileStore) saved = NULL;
	g_autofree char *name = NULL;
	g_autofree char *log = NULL;

	ga_test_set_fake (f->home, "account", "octo");
	ga_test_git_set ("user.name", "The Octocat");
	ga_test_git_set ("user.email", NOREPLY);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");

	/* A sign-out that was asked for another account does nothing: gh is not
	 * run, so the account that is here keeps its sign-in. */
	ga_session_sign_out (f->session, "someone-else");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_IN);
	log = calls (f);
	g_assert_null (strstr (log, "auth logout"));
	g_clear_pointer (&log, g_free);

	/* A sign-out that fails changes nothing. */
	ga_test_set_fake (f->home, "mode", "logout-fail");
	ga_session_sign_out (f->session, "octo");
	g_assert_cmpint (ga_session_get_state (f->session), !=, GA_STATE_SIGNED_IN);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (saved_profile (f, &saved));
	g_clear_object (&saved);

	ga_test_set_fake (f->home, "mode", NULL);
	ga_session_sign_out (f->session, "octo");
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (ga_session_get_account (f->session));
	g_assert_null (saved_profile (f, &saved));
	name = ga_test_git_get ("user.name");
	g_assert_cmpstr (name, ==, "The Octocat");
	log = calls (f);
	g_assert_nonnull (strstr (log, "auth logout --hostname github.com --user octo"));
	fixture_free (f);
}

static void
test_account_gone (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);
	g_autoptr(GaProfileStore) saved = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (saved_profile (f, &saved));
	g_assert_cmpuint (ga_profile_store_get_profiles (ga_session_get_store (f->session))->len, ==, 0);
	fixture_free (f);
}

static void
test_gh_fails (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);
	g_autofree char *content = NULL;

	/* gh did not answer. That is not "nobody is signed in": the profile stays. */
	ga_test_set_fake (f->home, "account", "octo");
	ga_test_set_fake (f->home, "mode", "status-fail");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	content = file (f);
	g_assert_cmpstr (content, ==, PROFILE_FILE);
	g_assert_cmpuint (ga_profile_store_get_profiles (ga_session_get_store (f->session))->len, ==, 1);

	/* gh answers again: the failure is no longer shown. */
	ga_test_set_fake (f->home, "mode", NULL);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));

	/* And when it fails later, what was known stays. */
	ga_test_set_fake (f->home, "mode", "status-fail");
	f->changes = 0;
	ga_session_refresh (f->session);
	while (f->changes == 0)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	fixture_free (f);
}

static void
test_invalid (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);

	ga_test_set_fake (f->home, "account", "octo");
	ga_test_set_fake (f->home, "status.json",
			  "{\"hosts\":{\"github.com\":[{\"active\":true,\"login\":\"octo\",\"state\":\"error\","
			  "\"scopes\":\"\",\"tokenSource\":\"keyring\"}]}}");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (ga_session_get_account (f->session)->valid);
	fixture_free (f);
}

static void
test_locked_file (void)
{
	const char *newer = "[git-accounts]\nversion=2\n\n[profile personal]\ngithub-login=octo\ngithub-id=583231\n";
	Fixture *f = fixture_new (TRUE, TRUE, newer);
	g_autofree char *name = NULL;
	g_autofree char *content = NULL;

	ga_test_set_fake (f->home, "account", "octo");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_nonnull (ga_profile_store_get_problem (ga_session_get_store (f->session)));
	ga_session_use_account (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_apply_identity (f->session, "The Octocat", NOREPLY);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_PROFILES);
	name = ga_test_git_get ("user.name");
	g_assert_cmpstr (name, ==, "The Octocat");
	content = file (f);
	g_assert_cmpstr (content, ==, newer);
	fixture_free (f);
}

static void
test_other_account (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);
	g_autoptr(GaProfileStore) saved = NULL;
	const GaProfile *profile;

	/* gh was signed in to another account at a terminal. Version 1 has one
	 * profile: taking the account makes the profile that account's. */
	ga_test_set_fake (f->home, "account", "hubot");
	ga_test_set_fake (f->home, "user.json", "{\"login\":\"hubot\",\"id\":480938,\"name\":null,\"email\":null}");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	ga_session_use_account (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_apply_identity (f->session, "Hubot", "480938+hubot@users.noreply.github.com");
	wait_state (f, GA_STATE_SIGNED_IN);
	profile = saved_profile (f, &saved);
	g_assert_cmpuint (ga_profile_store_get_profiles (saved)->len, ==, 1);
	g_assert_cmpstr (profile->id, ==, "personal");
	g_assert_cmpstr (profile->github_login, ==, "hubot");
	g_assert_cmpint (profile->github_id, ==, 480938);
	fixture_free (f);
}

static void
test_ignored_calls (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	/* What makes no sense in a state does nothing, and does not crash. */
	ga_session_apply_identity (f->session, "N", "e@x.y");
	ga_session_cancel (f->session);
	ga_session_use_account (f->session);
	ga_session_change_identity (f->session);
	ga_session_sign_out (f->session, "octo");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_LOADING);
	ga_session_refresh (f->session);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_sign_in (f->session);
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_sign_in (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	fixture_free (f);
}

static void
test_versions (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *link = g_build_filename (f->home->bin, "gh", NULL);

	g_assert_null (ga_session_get_git_version (f->session));
	g_assert_null (ga_session_get_gh_version (f->session));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_true (g_ascii_isdigit (ga_session_get_git_version (f->session)[0]));
	g_assert_cmpstr (ga_session_get_gh_version (f->session), ==, "2.99.0");

	/* A gh that does not say its version is still a gh that works, and
	 * nothing is said to have gone wrong. */
	ga_test_set_fake (f->home, "mode", "version-fail");
	ga_test_set_fake (f->home, "account", "octo");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	g_assert_null (ga_session_get_gh_version (f->session));
	g_assert_null (ga_session_get_error (f->session));
	g_assert_nonnull (ga_session_get_git_version (f->session));

	/* gh is removed: what it was is not shown as what it is. */
	ga_test_set_fake (f->home, "mode", NULL);
	f->changes = 0;
	ga_session_refresh (f->session);
	while (f->changes == 0)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_FOUND_ACCOUNT);
	g_assert_cmpstr (ga_session_get_gh_version (f->session), ==, "2.99.0");
	g_assert_cmpint (g_remove (link), ==, 0);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_TOOL_MISSING);
	g_assert_null (ga_session_get_gh_version (f->session));
	fixture_free (f);
}

int
main (int argc,
      char **argv)
{
	static const Failure no_code = { "login-no-code", GA_ERROR_NO_CODE, NULL };
	static const Failure fail = { "login-fail", GA_ERROR_FAILED, "error: access_denied" };
	static const Failure expire = { "login-expire", GA_ERROR_TIMED_OUT, NULL };

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/session/signed-out", test_signed_out);
	g_test_add_data_func ("/session/git-missing", "g", test_tool_missing);
	g_test_add_data_func ("/session/gh-missing", "h", test_tool_missing);
	g_test_add_data_func ("/session/both-missing", "gh", test_tool_missing);
	g_test_add_func ("/session/tool-comes", test_tool_comes);
	g_test_add_func ("/session/sign-in", test_sign_in);
	g_test_add_func ("/session/keep-identity", test_keep_identity);
	g_test_add_func ("/session/bad-identity", test_bad_identity);
	g_test_add_data_func ("/session/no-code", &no_code, test_sign_in_fails);
	g_test_add_data_func ("/session/fail", &fail, test_sign_in_fails);
	g_test_add_data_func ("/session/expire", &expire, test_sign_in_fails);
	g_test_add_func ("/session/cancel", test_cancel);
	g_test_add_func ("/session/dispose", test_dispose);
	g_test_add_func ("/session/found-account", test_found_account);
	g_test_add_data_func ("/session/setup-fail", "setup-fail", test_setup_fails);
	g_test_add_data_func ("/session/user-fail", "user-fail", test_setup_fails);
	g_test_add_func ("/session/abandoned", test_abandoned);
	g_test_add_func ("/session/cancel-change", test_cancel_change);
	g_test_add_func ("/session/sign-out", test_sign_out);
	g_test_add_func ("/session/tool-comes-silent", test_tool_comes_silent);
	g_test_add_func ("/session/silent-after-cancel", test_silent_after_cancel);
	g_test_add_func ("/session/account-gone", test_account_gone);
	g_test_add_func ("/session/gh-fails", test_gh_fails);
	g_test_add_func ("/session/invalid", test_invalid);
	g_test_add_func ("/session/locked-file", test_locked_file);
	g_test_add_func ("/session/other-account", test_other_account);
	g_test_add_func ("/session/ignored-calls", test_ignored_calls);
	g_test_add_func ("/session/versions", test_versions);
	return g_test_run ();
}
