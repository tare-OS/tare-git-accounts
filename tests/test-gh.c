/* SPDX-License-Identifier: MIT */

#include <glib/gstdio.h>

#include "ga-error.h"
#include "ga-gh.h"
#include "ga-test.h"

#include <unistd.h>

#define LOGIN_CALL "auth login --hostname github.com --git-protocol https --web --clipboard=false --scopes workflow,user:email\n"

typedef struct {
	int calls;
	char *code;
	char *uri;
	GAsyncResult **result;		/* to see that the prompt comes before the end */
	gboolean before_end;
	GCancellable *cancel_on_prompt;
} Prompt;

static void
prompt_cb (const char *code,
	   const char *uri,
	   gpointer user_data)
{
	Prompt *prompt = user_data;

	prompt->calls++;
	g_free (prompt->code);
	g_free (prompt->uri);
	prompt->code = g_strdup (code);
	prompt->uri = g_strdup (uri);
	prompt->before_end = prompt->result == NULL || *prompt->result == NULL;
	if (prompt->cancel_on_prompt != NULL)
		g_cancellable_cancel (prompt->cancel_on_prompt);
}

static void
prompt_clear (Prompt *prompt)
{
	g_free (prompt->code);
	g_free (prompt->uri);
}

static gboolean
sign_in (GaGh *gh,
	 Prompt *prompt,
	 GCancellable *cancellable,
	 GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	prompt->result = &res;
	ga_github_sign_in_async (GA_GITHUB (gh), prompt_cb, prompt, cancellable, ga_test_async_cb, &res);
	ga_test_wait_result (&res);
	prompt->result = NULL;
	return ga_github_sign_in_finish (GA_GITHUB (gh), res, error);
}

static void
assert_login_ended (GaTestHome *home)
{
	g_autofree char *pid = ga_test_get_fake (home, "pid");

	g_assert_nonnull (pid);
	for (int i = 0; i < 200 && ga_test_pid_alive (pid); i++)
		g_usleep (10000);
	g_assert_false (ga_test_pid_alive (pid));
}

static void
test_sign_in (gconstpointer mode)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autofree char *calls = NULL;
	g_autofree char *account = NULL;
	Prompt prompt = { 0 };

	ga_test_set_fake (home, "mode", mode);
	g_assert_true (sign_in (gh, &prompt, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpint (prompt.calls, ==, 1);
	g_assert_cmpstr (prompt.code, ==, "A1B2-C3D4");
	g_assert_cmpstr (prompt.uri, ==, "https://github.com/login/device");
	g_assert_true (prompt.before_end);
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, LOGIN_CALL);
	account = ga_test_get_fake (home, "account");
	g_assert_cmpstr (account, ==, "octo");
	prompt_clear (&prompt);
	ga_test_home_free (home);
}

static void
test_sign_in_no_code (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	Prompt prompt = { 0 };

	ga_test_set_fake (home, "mode", "login-no-code");
	ga_gh_set_timeouts (gh, 300, 960000);
	g_assert_false (sign_in (gh, &prompt, NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_NO_CODE);
	g_assert_cmpint (prompt.calls, ==, 0);
	assert_login_ended (home);
	ga_test_home_free (home);
}

static void
test_sign_in_fail (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	Prompt prompt = { 0 };

	ga_test_set_fake (home, "mode", "login-fail");
	g_assert_false (sign_in (gh, &prompt, NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, ==, "error: access_denied");
	g_assert_cmpint (prompt.calls, ==, 0);
	ga_test_home_free (home);
}

static void
test_sign_in_expire (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	Prompt prompt = { 0 };

	ga_test_set_fake (home, "mode", "login-expire");
	g_assert_false (sign_in (gh, &prompt, NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_TIMED_OUT);
	g_assert_cmpint (prompt.calls, ==, 1);
	prompt_clear (&prompt);
	ga_test_home_free (home);
}

static void
test_sign_in_expiry_timer (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	Prompt prompt = { 0 };

	ga_test_set_fake (home, "mode", "login-hang");
	ga_gh_set_timeouts (gh, 30000, 300);
	g_assert_false (sign_in (gh, &prompt, NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_TIMED_OUT);
	g_assert_cmpint (prompt.calls, ==, 1);
	assert_login_ended (home);
	prompt_clear (&prompt);
	ga_test_home_free (home);
}

static void
test_sign_in_cancel (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GCancellable) cancellable = g_cancellable_new ();
	Prompt prompt = { .cancel_on_prompt = cancellable };

	ga_test_set_fake (home, "mode", "login-hang");
	g_assert_false (sign_in (gh, &prompt, cancellable, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_cmpint (prompt.calls, ==, 1);
	assert_login_ended (home);
	prompt_clear (&prompt);
	ga_test_home_free (home);
}

/* The app ends, or is killed, while gh waits for GitHub: gh, which would wait
 * a quarter of an hour, ends with it. The app is the test run once more. */
static void
test_sign_in_app_ends (void)
{
	GaTestHome *home;

	if (g_test_subprocess ()) {
		g_autoptr(GaGh) gh = ga_gh_new ();
		g_autoptr(GAsyncResult) res = NULL;
		Prompt prompt = { 0 };

		/* In the home that the test made. */
		ga_github_sign_in_async (GA_GITHUB (gh), prompt_cb, &prompt, NULL, ga_test_async_cb, &res);
		while (prompt.calls == 0)
			g_main_context_iteration (NULL, TRUE);
		_exit (0);
	}

	home = ga_test_home_new (TRUE, TRUE);
	ga_test_set_fake (home, "mode", "login-hang");
	g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed ();
	assert_login_ended (home);
	ga_test_home_free (home);
}

static void
test_sign_in_cancelled_before (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GCancellable) cancellable = g_cancellable_new ();
	g_autofree char *calls = NULL;
	Prompt prompt = { 0 };

	g_cancellable_cancel (cancellable);
	g_assert_false (sign_in (gh, &prompt, cancellable, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	calls = ga_test_get_fake (home, "calls");
	g_assert_null (calls);
	ga_test_home_free (home);
}

static gboolean
get_account (GaGh *gh,
	     GaAccount **account,
	     GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GPtrArray) accounts = NULL;
	gboolean answered;

	ga_github_get_accounts_async (GA_GITHUB (gh), NULL, ga_test_async_cb, &res);
	answered = ga_github_get_accounts_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &accounts, error);
	*account = answered ? ga_account_copy (ga_accounts_get_active (accounts)) : NULL;
	g_assert_true (answered || accounts == NULL);
	return answered;
}

static void
test_accounts (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GPtrArray) accounts = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "others", "hubot\nmona\n");
	ga_test_set_fake (home, "invalid", "mona\n");
	ga_github_get_accounts_async (GA_GITHUB (gh), NULL, ga_test_async_cb, &res);
	g_assert_true (ga_github_get_accounts_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &accounts, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (accounts->len, ==, 3);
	g_assert_cmpstr (ga_accounts_get_active (accounts)->login, ==, "octo");
	g_assert_false (ga_accounts_find (accounts, "hubot")->active);
	g_assert_true (ga_accounts_find (accounts, "hubot")->valid);
	g_assert_false (ga_accounts_find (accounts, "mona")->valid);
	g_assert_true (ga_accounts_find (accounts, "mona")->rejected);
	g_assert_false (ga_accounts_find (accounts, "hubot")->rejected);
	ga_test_home_free (home);
}

static gboolean
switch_to (GaGh *gh,
	   const char *login,
	   GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	ga_github_switch_async (GA_GITHUB (gh), login, NULL, ga_test_async_cb, &res);
	return ga_github_switch_finish (GA_GITHUB (gh), ga_test_wait_result (&res), error);
}

static void
test_switch (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autofree char *calls = NULL;
	g_autofree char *account = NULL;
	g_autofree char *others = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "others", "hubot\n");
	g_assert_true (switch_to (gh, "hubot", &error));
	g_assert_no_error (error);
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, "auth switch --hostname github.com --user hubot\n");
	account = ga_test_get_fake (home, "account");
	g_assert_cmpstr (account, ==, "hubot");
	others = ga_test_get_fake (home, "others");
	g_assert_cmpstr (others, ==, "octo\n");
	/* To the one that is the active one already: nothing to do, no failure. */
	g_assert_true (switch_to (gh, "hubot", &error));
	g_assert_no_error (error);

	/* An account gh does not have, and a gh that fails: its own words. */
	g_assert_false (switch_to (gh, "nobody", &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, ==, "not logged in to github.com account nobody");
	g_clear_error (&error);
	ga_test_set_fake (home, "mode", "switch-fail");
	g_assert_false (switch_to (gh, "octo", &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_free (account);
	account = ga_test_get_fake (home, "account");
	g_assert_cmpstr (account, ==, "hubot");
	ga_test_home_free (home);
}

static void
test_user_of_login (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autoptr(GaUser) user = NULL;
	g_autoptr(GaUser) other = NULL;
	g_autofree char *calls = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "others", "hubot\n");
	ga_github_get_user_async (GA_GITHUB (gh), "hubot", NULL, ga_test_async_cb, &res);
	user = ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_cmpstr (user->login, ==, "hubot");
	g_assert_cmpint (user->id, !=, 583231);
	g_assert_cmpint (user->id, >, 0);
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, "api users/hubot\n");

	ga_test_set_fake (home, "user-hubot.json",
			  "{\"login\":\"hubot\",\"id\":42,\"name\":\"Hubot\",\"email\":\"hubot@example.com\"}\n");
	ga_github_get_user_async (GA_GITHUB (gh), "hubot", NULL, ga_test_async_cb, &res2);
	other = ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error);
	g_assert_no_error (error);
	g_assert_cmpint (other->id, ==, 42);
	g_assert_cmpstr (other->email, ==, "hubot@example.com");
	ga_test_home_free (home);
}

static void
test_sign_in_second (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	Prompt first = { 0 };
	Prompt second = { 0 };
	g_autofree char *account = NULL;
	g_autofree char *after = NULL;
	g_autofree char *others = NULL;

	/* What make demo sets: the browser of the stand-in signs in the
	 * Octocat first, and another account once somebody is signed in. */
	ga_test_set_fake (home, "login-second", "hubot");
	g_assert_true (sign_in (gh, &first, NULL, &error));
	g_assert_no_error (error);
	account = ga_test_get_fake (home, "account");
	g_assert_cmpstr (account, ==, "octo");
	g_assert_true (sign_in (gh, &second, NULL, &error));
	g_assert_no_error (error);
	after = ga_test_get_fake (home, "account");
	g_assert_cmpstr (after, ==, "hubot");
	others = ga_test_get_fake (home, "others");
	g_assert_cmpstr (others, ==, "octo\n");
	prompt_clear (&first);
	prompt_clear (&second);
	ga_test_home_free (home);
}

static void
test_sign_out_other (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autofree char *account = NULL;
	g_autofree char *others = NULL;
	g_autofree char *after = NULL;

	/* Of an account that is not the active one: the active one stays. */
	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "others", "hubot\nmona\n");
	ga_github_sign_out_async (GA_GITHUB (gh), "hubot", NULL, ga_test_async_cb, &res);
	g_assert_true (ga_github_sign_out_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error));
	g_assert_no_error (error);
	account = ga_test_get_fake (home, "account");
	g_assert_cmpstr (account, ==, "octo");
	others = ga_test_get_fake (home, "others");
	g_assert_cmpstr (others, ==, "mona\n");

	/* Of the active one: gh makes another the active one, as gh does. */
	ga_github_sign_out_async (GA_GITHUB (gh), "octo", NULL, ga_test_async_cb, &res2);
	g_assert_true (ga_github_sign_out_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error));
	g_assert_no_error (error);
	after = ga_test_get_fake (home, "account");
	g_assert_cmpstr (after, ==, "mona");
	ga_test_home_free (home);
}

static void
test_account (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GaAccount) account = NULL;
	g_autofree char *calls = NULL;

	g_assert_true (get_account (gh, &account, &error));
	g_assert_no_error (error);
	g_assert_null (account);

	ga_test_set_fake (home, "account", "octo");
	g_assert_true (get_account (gh, &account, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (account->login, ==, "octo");
	g_assert_true (account->valid);
	g_assert_true (account->in_keyring);
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, "auth status --json hosts\nauth status --json hosts\n");
	ga_test_home_free (home);
}

static void
test_account_fail (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	GaAccount *account = NULL;

	/* gh that did not answer is not "nobody is signed in". */
	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "mode", "status-fail");
	g_assert_false (get_account (gh, &account, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, ==, "failed to read the keyring: no such interface");
	g_assert_null (account);
	g_clear_error (&error);

	ga_test_set_fake (home, "mode", NULL);
	ga_test_set_fake (home, "status.json", "this is not JSON\n");
	g_assert_false (get_account (gh, &account, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_PARSE);
	ga_test_home_free (home);
}

static void
test_user (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autoptr(GAsyncResult) res3 = NULL;
	g_autoptr(GaUser) user = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_github_get_user_async (GA_GITHUB (gh), NULL, NULL, ga_test_async_cb, &res);
	user = ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_cmpstr (user->login, ==, "octo");
	g_assert_cmpint (user->id, ==, 583231);
	g_assert_cmpstr (user->name, ==, "The Octocat");
	g_assert_null (user->email);
	/* An account signed in without the permission to read its emails: gh
	 * fails at them, and the rest is as good. */
	g_assert_null (user->primary_email);

	ga_test_set_fake (home, "mode", "user-fail");
	ga_github_get_user_async (GA_GITHUB (gh), NULL, NULL, ga_test_async_cb, &res2);
	g_assert_null (ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, ==, "check your internet connection or https://githubstatus.com");
	g_clear_error (&error);

	/* Signed out. */
	ga_test_set_fake (home, "mode", NULL);
	ga_test_set_fake (home, "account", NULL);
	ga_github_get_user_async (GA_GITHUB (gh), NULL, NULL, ga_test_async_cb, &res3);
	g_assert_null (ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res3), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	ga_test_home_free (home);
}

static void
test_user_primary_email (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autoptr(GaUser) user = NULL;
	g_autoptr(GaUser) other = NULL;
	g_autofree char *calls = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "others", "hubot\n");
	ga_test_set_fake (home, "emails.json",
			  "[{\"email\":\"octo@private.example\",\"primary\":true,\"verified\":true,\"visibility\":\"private\"}]\n");
	ga_github_get_user_async (GA_GITHUB (gh), NULL, NULL, ga_test_async_cb, &res);
	user = ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_null (user->email);
	g_assert_cmpstr (user->primary_email, ==, "octo@private.example");

	/* GitHub tells the emails of the active account alone: they are not
	 * taken for another's. */
	ga_github_get_user_async (GA_GITHUB (gh), "hubot", NULL, ga_test_async_cb, &res2);
	other = ga_github_get_user_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error);
	g_assert_no_error (error);
	g_assert_null (other->primary_email);
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, "api user\napi user/emails\napi users/hubot\n");
	ga_test_home_free (home);
}

static void
test_setup_git (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autofree char *helper = NULL;
	g_autofree char *calls = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_github_setup_git_async (GA_GITHUB (gh), NULL, ga_test_async_cb, &res);
	g_assert_true (ga_github_setup_git_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error));
	g_assert_no_error (error);
	helper = ga_test_git_get ("credential.https://github.com.helper");
	g_assert_cmpstr (helper, ==, "!gh auth git-credential");
	calls = ga_test_get_fake (home, "calls");
	g_assert_cmpstr (calls, ==, "auth setup-git --hostname github.com\n");

	ga_test_set_fake (home, "mode", "setup-fail");
	ga_github_setup_git_async (GA_GITHUB (gh), NULL, ga_test_async_cb, &res2);
	g_assert_false (ga_github_setup_git_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, ==, "failed to set up git credential helper: could not lock config file");
	ga_test_home_free (home);
}

static void
test_sign_out (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) res2 = NULL;
	g_autofree char *calls = NULL;
	g_autofree char *account = NULL;

	ga_test_set_fake (home, "account", "octo");
	ga_test_set_fake (home, "mode", "logout-fail");
	ga_github_sign_out_async (GA_GITHUB (gh), "octo", NULL, ga_test_async_cb, &res);
	g_assert_false (ga_github_sign_out_finish (GA_GITHUB (gh), ga_test_wait_result (&res), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_clear_error (&error);

	ga_test_set_fake (home, "mode", NULL);
	ga_github_sign_out_async (GA_GITHUB (gh), "octo", NULL, ga_test_async_cb, &res2);
	g_assert_true (ga_github_sign_out_finish (GA_GITHUB (gh), ga_test_wait_result (&res2), &error));
	g_assert_no_error (error);
	account = ga_test_get_fake (home, "account");
	g_assert_null (account);
	calls = ga_test_get_fake (home, "calls");
	g_assert_true (g_str_has_suffix (calls, "auth logout --hostname github.com --user octo\n"));
	ga_test_home_free (home);
}

static void
test_version (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	GaGithub *github = GA_GITHUB (gh);
	g_autoptr(GAsyncResult) r1 = NULL, r2 = NULL, r3 = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree char *version = NULL;
	g_autofree char *link = g_build_filename (home->bin, "gh", NULL);

	ga_github_get_version_async (github, NULL, ga_test_async_cb, &r1);
	version = ga_github_get_version_finish (github, ga_test_wait_result (&r1), &error);
	g_assert_no_error (error);
	g_assert_cmpstr (version, ==, "2.99.0");

	/* A gh that does not say is a gh that is there. */
	ga_test_set_fake (home, "mode", "version-fail");
	ga_github_get_version_async (github, NULL, ga_test_async_cb, &r2);
	g_assert_null (ga_github_get_version_finish (github, ga_test_wait_result (&r2), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_clear_error (&error);

	g_assert_cmpint (g_remove (link), ==, 0);
	ga_github_get_version_async (github, NULL, ga_test_async_cb, &r3);
	g_assert_null (ga_github_get_version_finish (github, ga_test_wait_result (&r3), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	ga_test_home_free (home);
}

static void
test_missing (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, FALSE);
	g_autoptr(GaGh) gh = ga_gh_new ();
	GaGithub *github = GA_GITHUB (gh);
	g_autoptr(GError) error = NULL;
	g_autoptr(GAsyncResult) r1 = NULL, r2 = NULL, r3 = NULL, r4 = NULL;
	GaAccount *account = NULL;
	Prompt prompt = { 0 };

	g_assert_false (sign_in (gh, &prompt, NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	g_clear_error (&error);
	g_assert_false (get_account (gh, &account, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	g_clear_error (&error);
	ga_github_setup_git_async (github, NULL, ga_test_async_cb, &r1);
	g_assert_false (ga_github_setup_git_finish (github, ga_test_wait_result (&r1), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	g_clear_error (&error);
	ga_github_get_user_async (github, NULL, NULL, ga_test_async_cb, &r2);
	g_assert_null (ga_github_get_user_finish (github, ga_test_wait_result (&r2), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	g_clear_error (&error);
	ga_github_sign_out_async (github, "octo", NULL, ga_test_async_cb, &r3);
	g_assert_false (ga_github_sign_out_finish (github, ga_test_wait_result (&r3), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GH_MISSING);
	ga_test_home_free (home);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_data_func ("/gh/sign-in", "ok", test_sign_in);
	g_test_add_data_func ("/gh/sign-in/pieces", "login-pieces", test_sign_in);
	g_test_add_func ("/gh/sign-in/no-code", test_sign_in_no_code);
	g_test_add_func ("/gh/sign-in/fail", test_sign_in_fail);
	g_test_add_func ("/gh/sign-in/expire", test_sign_in_expire);
	g_test_add_func ("/gh/sign-in/expiry-timer", test_sign_in_expiry_timer);
	g_test_add_func ("/gh/sign-in/cancel", test_sign_in_cancel);
	g_test_add_func ("/gh/sign-in/app-ends", test_sign_in_app_ends);
	g_test_add_func ("/gh/sign-in/cancelled-before", test_sign_in_cancelled_before);
	g_test_add_func ("/gh/account", test_account);
	g_test_add_func ("/gh/account/fail", test_account_fail);
	g_test_add_func ("/gh/accounts", test_accounts);
	g_test_add_func ("/gh/switch", test_switch);
	g_test_add_func ("/gh/user", test_user);
	g_test_add_func ("/gh/user-primary-email", test_user_primary_email);
	g_test_add_func ("/gh/user/of-login", test_user_of_login);
	g_test_add_func ("/gh/sign-in/second", test_sign_in_second);
	g_test_add_func ("/gh/sign-out/other", test_sign_out_other);
	g_test_add_func ("/gh/setup-git", test_setup_git);
	g_test_add_func ("/gh/sign-out", test_sign_out);
	g_test_add_func ("/gh/version", test_version);
	g_test_add_func ("/gh/missing", test_missing);
	return g_test_run ();
}
