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

#define HUBOT_NOREPLY "480938+hubot@users.noreply.github.com"
/* Two accounts, each with its profile; the Octocat's is the one in use. */
#define TWO_PROFILES \
	"[git-accounts]\nversion=1\nactive=personal\n\n" \
	"[profile personal]\nname=The Octocat\nemail=" NOREPLY "\ngithub-login=octo\ngithub-id=583231\n\n" \
	"[profile hubot]\nname=Hubot\nemail=" HUBOT_NOREPLY "\ngithub-login=hubot\ngithub-id=480938\n"

typedef struct {
	GaTestHome	*home;
	GaGh		*gh;
	GaProfileStore	*store;
	GaSession	*session;
	char		*path;
	int		 changes;
	GaState		 awaited;
	const char	*awaited_id;
	gboolean	 saw_code;
	gboolean	 saw_choice;
	gboolean	 saw_rest;	/* a change that showed the session with nothing going on */
} Fixture;

static const char *
in_use_id (GaSession *session)
{
	const GaProfile *in_use = ga_session_get_profile_in_use (session);

	return in_use != NULL ? in_use->id : NULL;
}

static void
changed_cb (GaSession *session,
	    Fixture *f)
{
	f->changes++;
	if (ga_session_get_state (session) == GA_STATE_SIGNING_IN && ga_session_get_code (session) != NULL)
		f->saw_code = TRUE;
	if (ga_session_get_state (session) == GA_STATE_CHOOSING_IDENTITY)
		f->saw_choice = TRUE;
	if (ga_session_get_state (session) == GA_STATE_SIGNED_IN && f->awaited_id != NULL &&
	    g_strcmp0 (in_use_id (session), f->awaited_id) != 0)
		f->saw_rest = TRUE;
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

/* A home with the two accounts of TWO_PROFILES signed in: which one gh uses,
 * and whose name and email git has. */
static Fixture *
fixture_two (const char *active,
	     const char *in_git)
{
	Fixture *f = fixture_new (TRUE, TRUE, TWO_PROFILES);
	gboolean octo_active = g_str_equal (active, "octo");

	ga_test_set_fake (f->home, "account", active);
	ga_test_set_fake (f->home, "others", octo_active ? "hubot\n" : "octo\n");
	ga_test_set_fake (f->home, "user-hubot.json",
			  "{\"login\":\"hubot\",\"id\":480938,\"name\":\"Hubot\",\"email\":null}\n");
	if (g_str_equal (in_git, "octo")) {
		ga_test_git_set ("user.name", "The Octocat");
		ga_test_git_set ("user.email", NOREPLY);
	} else {
		ga_test_git_set ("user.name", "Hubot");
		ga_test_git_set ("user.email", HUBOT_NOREPLY);
	}
	ga_test_git_set ("credential.https://github.com.helper", "!gh auth git-credential");
	return f;
}

/* A profile as the file has it now. */
static GaProfile *
saved_by_id (Fixture *f,
	     const char *id)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;

	g_assert_true (ga_profile_store_load (store, &error));
	g_assert_no_error (error);
	return ga_profile_copy (ga_profile_store_find_id (store, id));
}

static void
assert_git (const char *name,
	    const char *email)
{
	g_autofree char *git_name = ga_test_git_get ("user.name");
	g_autofree char *git_email = ga_test_git_get ("user.email");

	g_assert_cmpstr (git_name, ==, name);
	g_assert_cmpstr (git_email, ==, email);
}

static gboolean
in_use_reached (gpointer data)
{
	Fixture *f = data;
	const GaProfile *in_use = ga_session_get_profile_in_use (f->session);

	return ga_session_get_state (f->session) == GA_STATE_SIGNED_IN && in_use != NULL &&
	       g_str_equal (in_use->id, f->awaited_id);
}

/* Waits until a profile is in use, with nothing running. */
static void
wait_in_use (Fixture *f,
	     const char *id)
{
	f->awaited_id = id;
	if (!ga_test_wait (in_use_reached, f, 10000))
		g_error ("waited for the profile %s to be in use, and the state is %d", id,
			 ga_session_get_state (f->session));
}

/* How many times the stand-in gh was run with these arguments. */
static guint
count_calls (Fixture *f,
	     const char *line)
{
	g_autofree char *text = calls (f);
	g_auto(GStrv) lines = g_strsplit (text, "\n", -1);
	guint n = 0;

	for (gsize i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], line))
			n++;
	}
	return n;
}

/* Puts a git in the way that fails to write an email while the stand-in's
 * file "git-fails-email" is there. */
static void
make_git_fail_email (Fixture *f)
{
	g_autofree char *path = g_build_filename (f->home->bin, "git", NULL);
	const char *script =
		"#!/bin/sh\n"
		"if [ -e \"$GA_FAKE_DIR/git-fails-email\" ]; then\n"
		"\tcase \" $* \" in\n"
		"\t*' --get '*) ;;\n"
		"\t*' user.email '*)\n"
		"\t\techo 'error: could not lock config file' >&2\n"
		"\t\texit 255\n"
		"\t\t;;\n"
		"\tesac\n"
		"fi\n"
		"exec \"$GA_REAL_GIT\" \"$@\"\n";

	g_assert_cmpint (g_unlink (path), ==, 0);
	g_assert_true (g_file_set_contents (path, script, -1, NULL));
	g_assert_cmpint (g_chmod (path, 0700), ==, 0);
	ga_test_set_fake (f->home, "git-fails-email", "");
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
	ga_session_change_identity (f->session, NULL);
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
	/* Named from the login. */
	g_assert_cmpstr (profile->id, ==, "octo");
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

	ga_session_change_identity (f->session, NULL);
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

	ga_session_use_account (f->session, NULL);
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
	ga_session_use_account (f->session, NULL);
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
	ga_session_change_identity (f->session, NULL);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	after = file (f);
	g_assert_cmpstr (after, ==, before);

	/* GitHub cannot be asked: the choice does not open, and says why. */
	ga_test_set_fake (f->home, "mode", "user-fail");
	ga_session_change_identity (f->session, NULL);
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
	ga_session_use_account (f->session, NULL);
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

	/* gh was signed out and signed in to another account at a terminal:
	 * the profile of the account that left goes, and the other gets its
	 * own. */
	ga_test_set_fake (f->home, "account", "hubot");
	ga_test_set_fake (f->home, "user.json", "{\"login\":\"hubot\",\"id\":480938,\"name\":null,\"email\":null}");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_FOUND_ACCOUNT);
	ga_session_use_account (f->session, NULL);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_apply_identity (f->session, "Hubot", "480938+hubot@users.noreply.github.com");
	wait_state (f, GA_STATE_SIGNED_IN);
	profile = saved_profile (f, &saved);
	g_assert_cmpuint (ga_profile_store_get_profiles (saved)->len, ==, 1);
	g_assert_cmpstr (profile->id, ==, "hubot");
	g_assert_cmpstr (profile->github_login, ==, "hubot");
	g_assert_cmpint (profile->github_id, ==, 480938);
	fixture_free (f);
}

/* What a read settles with several accounts. */

static void
test_several (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *content = NULL;
	GPtrArray *accounts;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	accounts = ga_session_get_accounts (f->session);
	g_assert_cmpuint (accounts->len, ==, 2);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	g_assert_nonnull (ga_accounts_find (accounts, "hubot"));
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpuint (ga_profile_store_get_profiles (ga_session_get_store (f->session))->len, ==, 2);
	/* Nothing was to be written. */
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_adopt (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) personal = NULL;
	g_autoptr(GaProfile) hubot = NULL;

	/* A name changed at a terminal is the name of the profile in use from
	 * then on, and of no other. */
	ga_test_git_set ("user.name", "Mona Lisa Octocat");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (ga_session_is_out_of_step (f->session));
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "Mona Lisa Octocat");
	g_assert_cmpstr (personal->email, ==, NOREPLY);
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->name, ==, "Hubot");
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	fixture_free (f);
}

static void
test_adopt_not_empty (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *gitconfig = g_build_filename (f->home->home, ".gitconfig", NULL);
	g_autofree char *content = NULL;

	/* git lost its name and email: the profile keeps its own. */
	g_assert_true (g_file_set_contents (gitconfig, "", -1, NULL));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_identity (f->session)->name);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->name, ==, "The Octocat");
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_outside_switch (void)
{
	/* `gh auth switch` at a terminal: gh uses one account, and git still
	 * has the name and email of the other. */
	Fixture *f = fixture_two ("hubot", "octo");
	g_autofree char *content = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "hubot");
	g_assert_true (ga_session_is_out_of_step (f->session));
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	/* Nothing is written: not git, and not the file, where the name and
	 * email of one would be taken for the other's. */
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	assert_git ("The Octocat", NOREPLY);
	fixture_free (f);
}

static void
test_outside_switch_in_full (void)
{
	/* The switch was made whole outside the app, or by the app before it
	 * was stopped: it is taken as made. */
	Fixture *f = fixture_two ("hubot", "hubot");
	g_autoptr(GaProfile) personal = NULL;
	g_autoptr(GaProfileStore) saved = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "hubot");
	g_assert_cmpstr (saved_profile (f, &saved)->id, ==, "hubot");
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");
	fixture_free (f);
}

static void
test_profile_gone (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) hubot = NULL;

	/* One of the accounts was signed out at a terminal. */
	ga_test_set_fake (f->home, "others", NULL);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpuint (ga_session_get_accounts (f->session)->len, ==, 1);
	hubot = saved_by_id (f, "hubot");
	g_assert_null (hubot);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	g_assert_false (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

static void
test_in_use_gone (void)
{
	Fixture *f = fixture_two ("hubot", "octo");
	g_autoptr(GaProfile) personal = NULL;
	g_autoptr(GaProfile) hubot = NULL;

	/* The account whose name and email git has was signed out at a
	 * terminal: no profile is in use, and git keeps what it has. */
	ga_test_set_fake (f->home, "others", NULL);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	personal = saved_by_id (f, "personal");
	g_assert_null (personal);
	g_assert_null (ga_session_get_profile_in_use (f->session));
	g_assert_true (ga_session_is_out_of_step (f->session));
	assert_git ("The Octocat", NOREPLY);
	/* The one that is left did not get that name. */
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->name, ==, "Hubot");
	g_assert_cmpstr (hubot->email, ==, HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_login_case (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);

	/* GitHub takes a login in any capitals, and gh has it as GitHub does. */
	ga_test_set_fake (f->home, "account", "Octo");
	ga_test_git_set ("user.name", "The Octocat");
	ga_test_git_set ("user.email", NOREPLY);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpuint (ga_profile_store_get_profiles (ga_session_get_store (f->session))->len, ==, 1);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	g_assert_false (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

/* The switch. */

static void
test_switch (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) personal = NULL;
	g_autoptr(GaProfile) hubot = NULL;
	g_autoptr(GaProfileStore) saved = NULL;
	g_autofree char *others = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_switching (f->session));
	ga_session_switch (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SWITCHING);
	g_assert_cmpstr (ga_session_get_switching (f->session), ==, "hubot");
	wait_state (f, GA_STATE_SIGNED_IN);

	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (ga_session_get_switching (f->session));
	g_assert_cmpuint (count_calls (f, "auth switch --hostname github.com --user hubot"), ==, 1);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "hubot");
	others = ga_test_get_fake (f->home, "others");
	g_assert_cmpstr (others, ==, "octo\n");
	assert_git ("Hubot", HUBOT_NOREPLY);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "hubot");
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpstr (saved_profile (f, &saved)->id, ==, "hubot");
	/* What git had stays where it belongs, and comes back with a switch. */
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");
	g_assert_cmpstr (personal->email, ==, NOREPLY);
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->name, ==, "Hubot");

	ga_session_switch (f->session, "personal");
	wait_in_use (f, "personal");
	assert_git ("The Octocat", NOREPLY);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	fixture_free (f);
}

static void
test_switch_no_email (void)
{
	Fixture *f = fixture_new (TRUE, TRUE,
				  "[git-accounts]\nversion=1\nactive=personal\n\n"
				  "[profile personal]\nname=The Octocat\nemail=" NOREPLY "\ngithub-login=octo\ngithub-id=583231\n\n"
				  "[profile hubot]\nname=Hubot\ngithub-login=hubot\ngithub-id=480938\n");
	g_autoptr(GaProfile) hubot = NULL;
	g_autoptr(GaProfile) personal = NULL;

	ga_test_set_fake (f->home, "account", "octo");
	ga_test_set_fake (f->home, "others", "hubot\n");
	ga_test_git_set ("user.name", "The Octocat");
	ga_test_git_set ("user.email", NOREPLY);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);

	/* To a profile that has no email: git has none after it, so that the
	 * email of the profile before does not go on as this one's. */
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	assert_git ("Hubot", NULL);
	g_assert_null (ga_session_get_error (f->session));
	hubot = saved_by_id (f, "hubot");
	g_assert_null (hubot->email);

	/* And away from it: the other has its email again. */
	ga_session_switch (f->session, "personal");
	wait_in_use (f, "personal");
	assert_git ("The Octocat", NOREPLY);
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->email, ==, NOREPLY);
	fixture_free (f);
}

static void
test_switch_git_fails (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfileStore) saved = NULL;
	g_autofree char *account = NULL;

	make_git_fail_email (f);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_switch (f->session, "hubot");
	wait_state (f, GA_STATE_SIGNED_IN);

	/* The name was written and the email was not: both are as before, and
	 * gh is back on the account it was on. */
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (ga_session_get_error (f->session)->message, ==, "error: could not lock config file");
	assert_git ("The Octocat", NOREPLY);
	account = ga_test_get_fake (f->home, "account");
	g_assert_cmpstr (account, ==, "octo");
	g_assert_cmpuint (count_calls (f, "auth switch --hostname github.com --user hubot"), ==, 1);
	g_assert_cmpuint (count_calls (f, "auth switch --hostname github.com --user octo"), ==, 1);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	g_assert_cmpstr (saved_profile (f, &saved)->id, ==, "personal");
	g_assert_false (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

static void
test_switch_gh_fails (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_test_set_fake (f->home, "mode", "switch-fail");
	ga_session_switch (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SWITCHING);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (ga_session_get_error (f->session)->message, ==, "failed to switch account: keyring is locked");
	assert_git ("The Octocat", NOREPLY);
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	fixture_free (f);
}

static void
test_switch_while_loading (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	/* Asked from the menu before anything was read, as after a start at
	 * login: gh and git are read first. */
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_LOADING);
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	assert_git ("Hubot", HUBOT_NOREPLY);
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 1);
	/* Between the read and the switch nothing said that all was done: the
	 * menu would have taken that for a switch that did not happen. */
	g_assert_false (f->saw_rest);
	fixture_free (f);
}

static void
test_switch_several_names (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *config = g_build_filename (f->home->home, ".gitconfig", NULL);
	g_autofree char *before = NULL;
	g_autofree char *more = NULL;
	g_autofree char *names = NULL;
	g_autoptr(GaProfile) hubot = NULL;

	/* git has the name twice, as files that were put together leave it. */
	g_assert_true (g_file_get_contents (config, &before, NULL, NULL));
	more = g_strconcat (before, "[user]\n\tname = The Octocat\n", NULL);
	g_assert_true (g_file_set_contents (config, more, -1, NULL));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	g_assert_null (ga_session_get_error (f->session));
	names = ga_test_git_get_all ("user.name");
	g_assert_cmpstr (names, ==, "Hubot\n");
	/* The profile did not take the name of the one before. */
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->name, ==, "Hubot");
	fixture_free (f);
}

static void
test_switch_login_case (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	/* gh spells the login its own way, and takes no other. */
	ga_test_set_fake (f->home, "others", "Hubot\n");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	g_assert_null (ga_session_get_error (f->session));
	g_assert_cmpuint (count_calls (f, "auth switch --hostname github.com --user Hubot"), ==, 1);
	assert_git ("Hubot", HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_switch_invalid (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	ga_test_set_fake (f->home, "invalid", "hubot\n");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* GitHub no longer takes that sign-in: a push would fail after it. */
	ga_session_switch (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "hubot"));
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	assert_git ("The Octocat", NOREPLY);
	fixture_free (f);
}

static void
test_switch_offline (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	/* GitHub is not reached, which says nothing of the sign-ins. gh and git
	 * switch on this computer alone. */
	ga_test_set_fake (f->home, "mode", "offline");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_false (ga_session_get_account (f->session)->valid);
	g_assert_false (ga_session_get_account (f->session)->rejected);
	ga_session_switch (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SWITCHING);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "hubot");
	assert_git ("Hubot", HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_switch_back (void)
{
	/* Out of step, to the profile in use: gh comes back to its account,
	 * and git, which has its name and email, is not written. */
	Fixture *f = fixture_two ("hubot", "octo");
	g_autofree char *gitconfig = g_build_filename (f->home->home, ".gitconfig", NULL);
	g_autofree char *before = NULL;
	g_autofree char *after = NULL;
	g_autofree char *content = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_true (ga_session_is_out_of_step (f->session));
	g_assert_true (g_file_get_contents (gitconfig, &before, NULL, NULL));
	g_assert_cmpint (g_chmod (gitconfig, 0400), ==, 0);
	ga_session_switch (f->session, "personal");
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	g_assert_cmpuint (count_calls (f, "auth switch --hostname github.com --user octo"), ==, 1);
	g_assert_true (g_file_get_contents (gitconfig, &after, NULL, NULL));
	g_assert_cmpstr (after, ==, before);
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_switch_finish (void)
{
	/* Out of step, to the profile of the account gh uses: gh is where it
	 * is to be, and git gets the name and email. */
	Fixture *f = fixture_two ("hubot", "octo");
	g_autoptr(GaProfile) personal = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	g_assert_null (ga_session_get_error (f->session));
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	assert_git ("Hubot", HUBOT_NOREPLY);
	g_assert_false (ga_session_is_out_of_step (f->session));
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");
	fixture_free (f);
}

static void
test_switch_busy (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	int changes;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* To the one in use, and to none: nothing. */
	changes = f->changes;
	ga_session_switch (f->session, "personal");
	ga_session_switch (f->session, "nobody");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_IN);
	g_assert_cmpint (f->changes, ==, changes);

	/* Asked again while one runs: one switch is made, the first. */
	ga_session_switch (f->session, "hubot");
	ga_session_switch (f->session, "personal");
	ga_session_refresh (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SWITCHING);
	ga_session_cancel (f->session);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SWITCHING);
	wait_in_use (f, "hubot");
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 1);
	assert_git ("Hubot", HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_next_profile (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	/* Nothing was read yet. */
	g_assert_null (ga_session_get_next_profile (f->session));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_cmpstr (ga_session_get_next_profile (f->session)->id, ==, "hubot");

	ga_session_switch (f->session, "hubot");
	g_assert_null (ga_session_get_next_profile (f->session));
	wait_in_use (f, "hubot");
	/* After the last one comes the first. */
	g_assert_cmpstr (ga_session_get_next_profile (f->session)->id, ==, "personal");
	fixture_free (f);
}

static void
test_next_profile_none (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	/* The only other one has a sign-in that GitHub no longer takes. */
	ga_test_set_fake (f->home, "invalid", "hubot\n");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_next_profile (f->session));
	fixture_free (f);

	/* Out of step: the person says which of the two they want. */
	f = fixture_two ("hubot", "octo");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_true (ga_session_is_out_of_step (f->session));
	g_assert_null (ga_session_get_next_profile (f->session));
	fixture_free (f);
}

/* One more account, leaving, signing out, another profile's identity. */

/* The Octocat signed in and in use, and Hubot the one who signs in next. */
static Fixture *
fixture_add (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, PROFILE_FILE);

	ga_test_set_fake (f->home, "account", "octo");
	ga_test_set_fake (f->home, "login-as", "hubot");
	ga_test_set_fake (f->home, "user-hubot.json",
			  "{\"login\":\"hubot\",\"id\":480938,\"name\":\"Hubot\",\"email\":null}\n");
	ga_test_git_set ("user.name", "The Octocat");
	ga_test_git_set ("user.email", NOREPLY);
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	return f;
}

static void
assert_fake_account (Fixture *f,
		     const char *active,
		     const char *others)
{
	g_autofree char *account = ga_test_get_fake (f->home, "account");
	g_autofree char *rest = ga_test_get_fake (f->home, "others");

	g_assert_cmpstr (account, ==, active);
	g_assert_cmpstr (rest != NULL && *rest != '\0' ? rest : NULL, ==, others);
}

static void
test_add (void)
{
	Fixture *f = fixture_add ();
	g_autoptr(GaProfile) personal = NULL;
	g_autoptr(GaProfile) hubot = NULL;
	g_autoptr(GaProfileStore) saved = NULL;
	g_autofree char *content = NULL;

	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "hubot");
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "hubot");
	g_assert_cmpuint (ga_session_get_accounts (f->session)->len, ==, 2);
	/* What git has is the Octocat's, and is not Hubot's to keep. */
	g_assert_false (ga_session_can_keep_identity (f->session));
	g_assert_cmpstr (ga_session_get_identity (f->session)->name, ==, "The Octocat");
	content = file (f);
	g_assert_cmpstr (content, ==, PROFILE_FILE);

	ga_session_apply_identity (f->session, "Hubot", HUBOT_NOREPLY);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	assert_git ("Hubot", HUBOT_NOREPLY);
	assert_fake_account (f, "hubot", "octo\n");
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	g_assert_cmpstr (saved_profile (f, &saved)->id, ==, "hubot");
	g_assert_cmpuint (ga_profile_store_get_profiles (saved)->len, ==, 2);
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->github_login, ==, "hubot");
	g_assert_cmpint (hubot->github_id, ==, 480938);
	g_assert_cmpstr (hubot->email, ==, HUBOT_NOREPLY);
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");
	g_assert_cmpstr (personal->email, ==, NOREPLY);
	g_assert_false (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

static void
test_add_keep_refused (void)
{
	Fixture *f = fixture_add ();

	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	/* There is nothing of Hubot's to keep. */
	ga_session_apply_identity (f->session, NULL, HUBOT_NOREPLY);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);
	ga_session_apply_identity (f->session, "Hubot", NULL);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);
	assert_git ("The Octocat", NOREPLY);
	fixture_free (f);
}

static void
test_add_same (void)
{
	Fixture *f = fixture_add ();
	g_autofree char *content = NULL;

	/* The browser signed in the account that is here already. */
	ga_test_set_fake (f->home, "login-as", "octo");
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (f->saw_choice);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "octo is already here"));
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	assert_git ("The Octocat", NOREPLY);
	content = file (f);
	g_assert_cmpstr (content, ==, PROFILE_FILE);
	fixture_free (f);
}

static void
test_add_existing_other (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *content = NULL;

	/* The browser signed in the other account that is here already: gh
	 * made it the one it uses, and is put back. */
	ga_test_set_fake (f->home, "login-as", "hubot");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (f->saw_choice);
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "hubot is already here"));
	assert_fake_account (f, "octo", "hubot\n");
	g_assert_cmpstr (ga_session_get_account (f->session)->login, ==, "octo");
	g_assert_false (ga_session_is_out_of_step (f->session));
	assert_git ("The Octocat", NOREPLY);
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_add_cancel (void)
{
	Fixture *f = fixture_add ();
	g_autofree char *content = NULL;

	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	/* Left at the identity: gh is back on the account it was on, and the
	 * one that signed in stays, with no profile. */
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	assert_fake_account (f, "octo", "hubot\n");
	g_assert_cmpuint (ga_session_get_accounts (f->session)->len, ==, 2);
	g_assert_null (ga_profile_store_find_login (ga_session_get_store (f->session), "hubot"));
	g_assert_false (ga_session_is_out_of_step (f->session));
	assert_git ("The Octocat", NOREPLY);
	content = file (f);
	g_assert_cmpstr (content, ==, PROFILE_FILE);
	fixture_free (f);
}

static void
test_add_setup_fails (void)
{
	Fixture *f = fixture_add ();

	ga_test_set_fake (f->home, "mode", "user-fail");
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (ga_session_get_error (f->session)->message, ==,
			 "check your internet connection or https://githubstatus.com");
	assert_fake_account (f, "octo", "hubot\n");
	g_assert_false (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

static void
test_add_write_fails (void)
{
	Fixture *f = fixture_add ();
	g_autoptr(GaProfile) personal = NULL;

	make_git_fail_email (f);
	ga_session_sign_in (f->session);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_apply_identity (f->session, "Hubot", HUBOT_NOREPLY);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SETTING_UP);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	/* The name was written and the email was not: the name is the
	 * Octocat's again, since leaving now puts gh back on that account. */
	assert_git ("The Octocat", NOREPLY);
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	assert_fake_account (f, "octo", "hubot\n");
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");
	fixture_free (f);
}

static void
test_again_other (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *content = NULL;

	ga_test_set_fake (f->home, "invalid", "hubot\n");
	ga_test_set_fake (f->home, "login-as", "hubot");
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* A sign-in is made again for the account that is not the one in
	 * use: nothing else is to change, and nothing is to be said. */
	ga_session_sign_in_again (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNING_IN);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (f->saw_choice);
	g_assert_null (ga_session_get_error (f->session));
	assert_fake_account (f, "octo", "hubot\n");
	g_assert_cmpuint (count_calls (f, "auth login"), ==, 1);
	assert_git ("The Octocat", NOREPLY);
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_again_same (void)
{
	Fixture *f = fixture_add ();

	ga_test_set_fake (f->home, "login-as", "octo");
	ga_session_sign_in_again (f->session, "octo");
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_false (f->saw_choice);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_cmpuint (count_calls (f, "auth login"), ==, 1);
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	fixture_free (f);
}

static gboolean
two_accounts_read (gpointer data)
{
	Fixture *f = data;

	return ga_session_get_accounts (f->session)->len == 2;
}

static void
test_use_other (void)
{
	Fixture *f = fixture_add ();
	g_autoptr(GaProfile) mona = NULL;
	g_autoptr(GaProfile) personal = NULL;

	/* An account that was signed in at a terminal, and is not the one gh
	 * uses. */
	ga_test_set_fake (f->home, "others", "mona\n");
	ga_session_refresh (f->session);
	g_assert_true (ga_test_wait (two_accounts_read, f, 10000));

	/* Taken and left: gh is back. */
	ga_session_use_account (f->session, "mona");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SETTING_UP);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "mona");
	g_assert_false (ga_session_can_keep_identity (f->session));
	assert_fake_account (f, "mona", "octo\n");
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	assert_fake_account (f, "octo", "mona\n");

	/* Taken to the end: its profile is the one in use. */
	ga_session_use_account (f->session, "mona");
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	ga_session_apply_identity (f->session, "Mona Lisa", "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	assert_git ("Mona Lisa", "mona@example.org");
	assert_fake_account (f, "mona", "octo\n");
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "mona");
	mona = saved_by_id (f, "mona");
	g_assert_cmpstr (mona->email, ==, "mona@example.org");
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->email, ==, NOREPLY);

	/* An account gh does not have: nothing. */
	ga_session_use_account (f->session, "nobody");
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_SIGNED_IN);
	fixture_free (f);
}

static void
test_sign_out_in_use (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) personal = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* gh goes on with the other account, and so does git. */
	ga_session_sign_out (f->session, "octo");
	wait_in_use (f, "hubot");
	g_assert_null (ga_session_get_error (f->session));
	assert_fake_account (f, "hubot", NULL);
	assert_git ("Hubot", HUBOT_NOREPLY);
	personal = saved_by_id (f, "personal");
	g_assert_null (personal);
	g_assert_false (ga_session_is_out_of_step (f->session));
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	fixture_free (f);
}

static gboolean
one_account_at_rest (gpointer data)
{
	Fixture *f = data;

	return ga_session_get_accounts (f->session)->len == 1 && ga_session_get_state (f->session) == GA_STATE_SIGNED_IN;
}

static void
test_sign_out_out_of_step (void)
{
	Fixture *f = fixture_two ("hubot", "octo");

	/* A terminal switched gh to hubot; git and the file are octo's. Octo
	 * signs out: gh does not move, and the question said that the name
	 * and email stay in git. */
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_true (ga_session_is_out_of_step (f->session));
	ga_session_sign_out (f->session, "octo");
	g_assert_true (ga_test_wait (one_account_at_rest, f, 10000));
	g_assert_null (ga_session_get_error (f->session));
	assert_fake_account (f, "hubot", NULL);
	assert_git ("The Octocat", NOREPLY);
	g_assert_null (ga_session_get_profile_in_use (f->session));
	g_assert_true (ga_session_is_out_of_step (f->session));
	fixture_free (f);
}

static void
test_sign_out_then_switch (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* A click in the menu while gh signs out: the switch waits for the
	 * sign-out, and does not end it. */
	ga_test_set_fake (f->home, "mode", "logout-slow");
	ga_session_sign_out (f->session, "octo");
	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	g_assert_cmpuint (ga_session_get_accounts (f->session)->len, ==, 1);
	assert_fake_account (f, "hubot", NULL);
	assert_git ("Hubot", HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_sign_out_then_refresh (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* The window gets the focus while gh signs out: what was promised
	 * for after the sign-out still happens. */
	ga_test_set_fake (f->home, "mode", "logout-slow");
	ga_session_sign_out (f->session, "octo");
	ga_session_refresh (f->session);
	wait_in_use (f, "hubot");
	assert_fake_account (f, "hubot", NULL);
	assert_git ("Hubot", HUBOT_NOREPLY);
	fixture_free (f);
}

static void
test_sign_out_other (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) hubot = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_sign_out (f->session, "hubot");
	g_assert_cmpint (ga_session_get_state (f->session), !=, GA_STATE_SIGNED_IN);
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_cmpuint (count_calls (f, "auth logout --hostname github.com --user hubot"), ==, 1);
	assert_fake_account (f, "octo", NULL);
	hubot = saved_by_id (f, "hubot");
	g_assert_null (hubot);
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	assert_git ("The Octocat", NOREPLY);
	fixture_free (f);
}

static void
test_edit_other (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) hubot = NULL;
	g_autoptr(GaProfile) personal = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* Of a profile that is not in use: the file alone, and git at the
	 * next switch. */
	ga_session_change_identity (f->session, "hubot");
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_cmpuint (count_calls (f, "api users/hubot"), ==, 1);
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "hubot");
	g_assert_false (ga_session_can_keep_identity (f->session));
	ga_session_apply_identity (f->session, "Hubot Robot", "robot@example.org");
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_null (ga_session_get_error (f->session));
	hubot = saved_by_id (f, "hubot");
	g_assert_cmpstr (hubot->name, ==, "Hubot Robot");
	g_assert_cmpstr (hubot->email, ==, "robot@example.org");
	assert_git ("The Octocat", NOREPLY);
	assert_fake_account (f, "octo", "hubot\n");
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->id, ==, "personal");
	personal = saved_by_id (f, "personal");
	g_assert_cmpstr (personal->name, ==, "The Octocat");

	/* Of the one in use: git too, and what git has can be kept. */
	ga_session_change_identity (f->session, "personal");
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_true (ga_session_can_keep_identity (f->session));
	g_assert_cmpstr (ga_session_get_user (f->session)->login, ==, "octo");
	ga_session_apply_identity (f->session, "Mona Lisa Octocat", NULL);
	wait_state (f, GA_STATE_SIGNED_IN);
	assert_git ("Mona Lisa Octocat", NOREPLY);

	ga_session_switch (f->session, "hubot");
	wait_in_use (f, "hubot");
	assert_git ("Hubot Robot", "robot@example.org");
	fixture_free (f);
}

static void
test_reset (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *log = NULL;
	g_autofree char *helper = NULL;
	const char *first;
	const char *last;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* A terminal signed in one more, which the app has not read. */
	ga_test_set_fake (f->home, "others", "hubot\nmona\n");
	g_assert_true (ga_session_reset (f->session));
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_LOADING);
	/* A second one, and a switch, while it runs: neither does anything. */
	g_assert_false (ga_session_reset (f->session));
	ga_session_switch (f->session, "hubot");
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	assert_fake_account (f, NULL, NULL);
	assert_git (NULL, NULL);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	g_assert_cmpuint (ga_session_get_accounts (f->session)->len, ==, 0);
	g_assert_cmpuint (count_calls (f, "auth logout"), ==, 3);
	g_assert_cmpuint (count_calls (f, "auth switch"), ==, 0);
	/* The one gh uses is the last, so that gh never moves to another. */
	log = calls (f);
	first = strstr (log, "auth logout --hostname github.com --user hubot");
	last = strstr (log, "auth logout --hostname github.com --user octo");
	g_assert_nonnull (first);
	g_assert_nonnull (last);
	g_assert_true (first < last);
	helper = ga_test_git_get ("credential.https://github.com.helper");
	g_assert_cmpstr (helper, ==, "!gh auth git-credential");
	fixture_free (f);
}

static void
test_reset_stuck (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autoptr(GaProfile) octo = NULL;
	g_autoptr(GaProfile) hubot = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* One account cannot be signed out: the other still is, and what goes
	 * with the one that stays is kept. */
	ga_test_set_fake (f->home, "stuck", "octo\n");
	g_assert_true (ga_session_reset (f->session));
	wait_state (f, GA_STATE_SIGNED_IN);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "octo"));
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "could not be revoked"));
	assert_fake_account (f, "octo", NULL);
	assert_git ("The Octocat", NOREPLY);
	octo = saved_by_id (f, "personal");
	hubot = saved_by_id (f, "hubot");
	g_assert_nonnull (octo);
	g_assert_null (hubot);

	/* Again, and it ends what was left. */
	ga_test_set_fake (f->home, "stuck", NULL);
	g_assert_true (ga_session_reset (f->session));
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	assert_git (NULL, NULL);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	fixture_free (f);
}

static void
test_reset_unread (void)
{
	Fixture *f = fixture_two ("octo", "octo");
	g_autofree char *content = NULL;

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	/* gh does not say who is signed in: nothing is taken away. */
	ga_test_set_fake (f->home, "mode", "status-fail");
	g_assert_true (ga_session_reset (f->session));
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_nonnull (ga_session_get_error (f->session));
	g_assert_cmpuint (count_calls (f, "auth logout"), ==, 0);
	assert_git ("The Octocat", NOREPLY);
	content = file (f);
	g_assert_cmpstr (content, ==, TWO_PROFILES);
	fixture_free (f);
}

static void
test_reset_git_fails (void)
{
	Fixture *f = fixture_two ("octo", "octo");

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_IN);
	make_git_fail_email (f);
	g_assert_true (ga_session_reset (f->session));
	wait_state (f, GA_STATE_SIGNED_OUT);
	/* The accounts are gone, and so are their profiles; git's words say
	 * what is left. */
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	g_assert_nonnull (strstr (ga_session_get_error (f->session)->message, "could not lock"));
	assert_fake_account (f, NULL, NULL);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	fixture_free (f);
}

static void
test_reset_signed_out (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, "not a key file\n");

	/* With nobody signed in there can still be a name, an email and a file
	 * that cannot be used. */
	ga_test_git_set ("user.name", "The Octocat");
	g_assert_false (ga_session_reset (f->session));
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_nonnull (ga_profile_store_get_problem (f->store));
	g_assert_true (ga_session_reset (f->session));
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_null (ga_session_get_error (f->session));
	g_assert_null (ga_profile_store_get_problem (f->store));
	assert_git (NULL, NULL);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	fixture_free (f);
}

/* Goes to the choice of git's name and email with nobody signed in. */
static void
signed_out_to_choice (Fixture *f)
{
	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_change_identity (f->session, NULL);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
}

static void
test_git_only (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);
	g_autofree char *helper = NULL;

	signed_out_to_choice (f);
	g_assert_null (ga_session_get_user (f->session));
	ga_session_apply_identity (f->session, "Mona", "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_no_error (ga_session_get_error (f->session));
	assert_git ("Mona", "mona@example.org");
	g_assert_cmpstr (ga_session_get_identity (f->session)->name, ==, "Mona");
	g_assert_cmpstr (ga_session_get_identity (f->session)->email, ==, "mona@example.org");
	/* git's name and email alone: no profile, and nothing of GitHub. */
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	helper = ga_test_git_get ("credential.https://github.com.helper");
	g_assert_null (helper);
	g_assert_cmpuint (count_calls (f, "auth login"), ==, 0);
	g_assert_cmpuint (count_calls (f, "auth setup-git"), ==, 0);
	g_assert_cmpuint (count_calls (f, "api"), ==, 0);
	fixture_free (f);
}

static void
test_git_only_keep (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	ga_session_refresh (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	/* Changed at a terminal since the last read: the choice has it. */
	ga_test_git_set ("user.name", "Mona");
	ga_session_change_identity (f->session, NULL);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_cmpstr (ga_session_get_identity (f->session)->name, ==, "Mona");
	g_assert_true (ga_session_can_keep_identity (f->session));
	/* git has no email to keep. */
	ga_session_apply_identity (f->session, NULL, NULL);
	g_assert_cmpint (ga_session_get_state (f->session), ==, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_INVALID);
	ga_session_apply_identity (f->session, NULL, "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_OUT);
	assert_git ("Mona", "mona@example.org");
	fixture_free (f);
}

static void
test_git_only_cancel (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	signed_out_to_choice (f);
	ga_session_cancel (f->session);
	wait_state (f, GA_STATE_SIGNED_OUT);
	g_assert_no_error (ga_session_get_error (f->session));
	assert_git (NULL, NULL);
	fixture_free (f);
}

static void
test_git_only_fails (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	signed_out_to_choice (f);
	make_git_fail_email (f);
	ga_session_apply_identity (f->session, "Mona", "mona@example.org");
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_error (ga_session_get_error (f->session), GA_ERROR, GA_ERROR_FAILED);
	/* The choice is still open: it can be tried again. */
	ga_test_set_fake (f->home, "git-fails-email", NULL);
	ga_session_apply_identity (f->session, "Mona", "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_OUT);
	assert_git ("Mona", "mona@example.org");
	fixture_free (f);
}

/* After a sign-out the session still knows whom GitHub said it was: the
 * choice is not that account's, and makes no profile of it. */
static void
test_git_only_after_sign_out (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	sign_in_to_choice (f);
	ga_session_apply_identity (f->session, "The Octocat", NOREPLY);
	wait_state (f, GA_STATE_SIGNED_IN);
	ga_session_sign_out (f->session, "octo");
	wait_state (f, GA_STATE_SIGNED_OUT);
	ga_session_change_identity (f->session, NULL);
	wait_state (f, GA_STATE_CHOOSING_IDENTITY);
	g_assert_null (ga_session_get_user (f->session));
	ga_session_apply_identity (f->session, "Mona", "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_OUT);
	assert_git ("Mona", "mona@example.org");
	g_assert_cmpuint (ga_profile_store_get_profiles (f->store)->len, ==, 0);
	fixture_free (f);
}

/* A later sign-in offers to keep what was set with no account. */
static void
test_git_only_then_sign_in (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	signed_out_to_choice (f);
	ga_session_apply_identity (f->session, "Mona", "mona@example.org");
	wait_state (f, GA_STATE_SIGNED_OUT);
	sign_in_to_choice (f);
	g_assert_true (ga_session_can_keep_identity (f->session));
	ga_session_apply_identity (f->session, NULL, NULL);
	wait_state (f, GA_STATE_SIGNED_IN);
	assert_git ("Mona", "mona@example.org");
	g_assert_cmpstr (ga_session_get_profile_in_use (f->session)->email, ==, "mona@example.org");
	fixture_free (f);
}

static void
test_ignored_calls (void)
{
	Fixture *f = fixture_new (TRUE, TRUE, NULL);

	/* What makes no sense in a state does nothing, and does not crash. */
	ga_session_apply_identity (f->session, "N", "e@x.y");
	ga_session_cancel (f->session);
	ga_session_use_account (f->session, NULL);
	ga_session_change_identity (f->session, NULL);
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
	g_test_add_func ("/session/several", test_several);
	g_test_add_func ("/session/adopt", test_adopt);
	g_test_add_func ("/session/adopt/not-empty", test_adopt_not_empty);
	g_test_add_func ("/session/outside-switch", test_outside_switch);
	g_test_add_func ("/session/outside-switch/in-full", test_outside_switch_in_full);
	g_test_add_func ("/session/profile-gone", test_profile_gone);
	g_test_add_func ("/session/in-use-gone", test_in_use_gone);
	g_test_add_func ("/session/login-case", test_login_case);
	g_test_add_func ("/session/switch", test_switch);
	g_test_add_func ("/session/switch/no-email", test_switch_no_email);
	g_test_add_func ("/session/switch/git-fails", test_switch_git_fails);
	g_test_add_func ("/session/switch/gh-fails", test_switch_gh_fails);
	g_test_add_func ("/session/switch/while-loading", test_switch_while_loading);
	g_test_add_func ("/session/switch/invalid", test_switch_invalid);
	g_test_add_func ("/session/switch/offline", test_switch_offline);
	g_test_add_func ("/session/switch/back", test_switch_back);
	g_test_add_func ("/session/switch/finish", test_switch_finish);
	g_test_add_func ("/session/switch/busy", test_switch_busy);
	g_test_add_func ("/session/next-profile", test_next_profile);
	g_test_add_func ("/session/next-profile/none", test_next_profile_none);
	g_test_add_func ("/session/add", test_add);
	g_test_add_func ("/session/add/keep-refused", test_add_keep_refused);
	g_test_add_func ("/session/add/same", test_add_same);
	g_test_add_func ("/session/add/existing-other", test_add_existing_other);
	g_test_add_func ("/session/add/cancel", test_add_cancel);
	g_test_add_func ("/session/add/setup-fails", test_add_setup_fails);
	g_test_add_func ("/session/add/write-fails", test_add_write_fails);
	g_test_add_func ("/session/again/other", test_again_other);
	g_test_add_func ("/session/again/same", test_again_same);
	g_test_add_func ("/session/use/other", test_use_other);
	g_test_add_func ("/session/sign-out/in-use", test_sign_out_in_use);
	g_test_add_func ("/session/sign-out/other", test_sign_out_other);
	g_test_add_func ("/session/sign-out/out-of-step", test_sign_out_out_of_step);
	g_test_add_func ("/session/sign-out/then-switch", test_sign_out_then_switch);
	g_test_add_func ("/session/sign-out/then-refresh", test_sign_out_then_refresh);
	g_test_add_func ("/session/switch/several-names", test_switch_several_names);
	g_test_add_func ("/session/switch/login-case", test_switch_login_case);
	g_test_add_func ("/session/edit/other", test_edit_other);
	g_test_add_func ("/session/reset", test_reset);
	g_test_add_func ("/session/reset/stuck", test_reset_stuck);
	g_test_add_func ("/session/reset/unread", test_reset_unread);
	g_test_add_func ("/session/reset/git-fails", test_reset_git_fails);
	g_test_add_func ("/session/reset/signed-out", test_reset_signed_out);
	g_test_add_func ("/session/git-only", test_git_only);
	g_test_add_func ("/session/git-only/keep", test_git_only_keep);
	g_test_add_func ("/session/git-only/cancel", test_git_only_cancel);
	g_test_add_func ("/session/git-only/git-fails", test_git_only_fails);
	g_test_add_func ("/session/git-only/after-sign-out", test_git_only_after_sign_out);
	g_test_add_func ("/session/git-only/then-sign-in", test_git_only_then_sign_in);
	g_test_add_func ("/session/ignored-calls", test_ignored_calls);
	g_test_add_func ("/session/versions", test_versions);
	return g_test_run ();
}
