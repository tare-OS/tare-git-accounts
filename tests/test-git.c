/* SPDX-License-Identifier: MIT */

#include <glib/gstdio.h>

#include "ga-error.h"
#include "ga-git.h"
#include "ga-test.h"

static GaIdentity *
get_identity (GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	ga_git_get_identity_async (NULL, ga_test_async_cb, &res);
	return ga_git_get_identity_finish (ga_test_wait_result (&res), error);
}

static gboolean
set_identity (const char *name,
	      const char *email,
	      GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	ga_git_set_identity_async (name, email, NULL, ga_test_async_cb, &res);
	return ga_git_set_identity_finish (ga_test_wait_result (&res), error);
}

static gboolean
put_identity (const char *name,
	      const char *email,
	      GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GaIdentity) identity = ga_identity_new (name, email);

	ga_git_put_identity_async (identity, NULL, ga_test_async_cb, &res);
	return ga_git_put_identity_finish (ga_test_wait_result (&res), error);
}

static void
test_put_identity (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) both = NULL;
	g_autoptr(GaIdentity) one = NULL;
	g_autoptr(GaIdentity) none = NULL;
	g_autofree char *helper = NULL;

	ga_test_git_set ("user.name", "Old Name");
	ga_test_git_set ("credential.https://github.com.helper", "!gh auth git-credential");
	g_assert_true (put_identity ("New -Name", "new@example.org", &error));
	g_assert_no_error (error);
	both = get_identity (&error);
	g_assert_cmpstr (both->name, ==, "New -Name");
	g_assert_cmpstr (both->email, ==, "new@example.org");

	/* What the identity lacks is taken out of git, and nothing else is. */
	g_assert_true (put_identity ("Only Name", NULL, &error));
	g_assert_no_error (error);
	one = get_identity (&error);
	g_assert_cmpstr (one->name, ==, "Only Name");
	g_assert_null (one->email);
	helper = ga_test_git_get ("credential.https://github.com.helper");
	g_assert_cmpstr (helper, ==, "!gh auth git-credential");

	/* Taking out what is not there is no failure. */
	g_assert_true (put_identity (NULL, NULL, &error));
	g_assert_no_error (error);
	g_assert_true (put_identity (NULL, NULL, &error));
	g_assert_no_error (error);
	none = get_identity (&error);
	g_assert_null (none->name);
	g_assert_null (none->email);
	ga_test_home_free (home);
}

static void
test_put_identity_several (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autofree char *config = g_build_filename (home->home, ".gitconfig", NULL);
	g_autofree char *names = NULL;

	/* As files that were put together leave it: git then refuses to set
	 * one value over the two, and ends as when it has nothing to unset. */
	g_assert_true (g_file_set_contents (config, "[user]\n\tname = First\n[user]\n\tname = Second\n", -1, NULL));
	g_assert_true (put_identity ("New Name", "new@example.org", &error));
	g_assert_no_error (error);
	names = ga_test_git_get_all ("user.name");
	g_assert_cmpstr (names, ==, "New Name\n");
	ga_test_home_free (home);
}

static void
test_put_identity_fails (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autofree char *config = g_build_filename (home->home, ".gitconfig", NULL);

	g_assert_true (g_file_set_contents (config, "[user\n", -1, NULL));
	g_assert_false (put_identity ("Name", "a@example.org", &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	ga_test_home_free (home);
}

static gboolean
uses_gh (gboolean *uses,
	 GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	ga_git_uses_gh_async (NULL, ga_test_async_cb, &res);
	return ga_git_uses_gh_finish (ga_test_wait_result (&res), uses, error);
}

static void
test_none (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) identity = get_identity (&error);
	g_autofree char *config = g_build_filename (home->home, ".gitconfig", NULL);

	g_assert_no_error (error);
	g_assert_nonnull (identity);
	g_assert_null (identity->name);
	g_assert_null (identity->email);
	/* Reading makes no file. */
	g_assert_false (g_file_test (config, G_FILE_TEST_EXISTS));
	ga_test_home_free (home);
}

static void
test_set_both (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) identity = NULL;
	g_autofree char *config = g_build_filename (home->home, ".gitconfig", NULL);

	g_assert_true (set_identity ("The Octocat", "583231+octo@users.noreply.github.com", &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (config, G_FILE_TEST_EXISTS));
	identity = get_identity (&error);
	g_assert_no_error (error);
	g_assert_cmpstr (identity->name, ==, "The Octocat");
	g_assert_cmpstr (identity->email, ==, "583231+octo@users.noreply.github.com");
	ga_test_home_free (home);
}

static void
test_set_one (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) identity = NULL;

	ga_test_git_set ("user.name", "Old Name");
	g_assert_true (set_identity (NULL, "new@example.org", &error));
	g_assert_no_error (error);
	identity = get_identity (&error);
	g_assert_cmpstr (identity->name, ==, "Old Name");
	g_assert_cmpstr (identity->email, ==, "new@example.org");

	/* Neither given: nothing is run, and nothing changes. */
	g_assert_true (set_identity (NULL, NULL, &error));
	g_assert_no_error (error);
	ga_test_home_free (home);
}

static void
test_odd (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaIdentity) identity = NULL;
	const char *name = "Zo\303\253 \"Z\" O'Neil; $(touch x) #not `a` comment\\";
	g_autofree char *leak = g_build_filename (home->home, "x", NULL);

	g_assert_true (set_identity (name, "a+b@users.noreply.github.com", &error));
	g_assert_no_error (error);
	identity = get_identity (&error);
	g_assert_no_error (error);
	g_assert_cmpstr (identity->name, ==, name);
	g_assert_cmpstr (identity->email, ==, "a+b@users.noreply.github.com");
	g_assert_false (g_file_test (leak, G_FILE_TEST_EXISTS));

	/* A value that starts like an option is a value. */
	g_assert_true (set_identity ("--unset", NULL, &error));
	g_assert_no_error (error);
	g_clear_pointer (&identity, ga_identity_free);
	identity = get_identity (&error);
	g_assert_cmpstr (identity->name, ==, "--unset");
	ga_test_home_free (home);
}

/* Of the real git, whichever it is. */
static void
test_version (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GAsyncResult) gone = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree char *version = NULL;
	g_autofree char *link = g_build_filename (home->bin, "git", NULL);

	ga_git_get_version_async (NULL, ga_test_async_cb, &res);
	version = ga_git_get_version_finish (ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_nonnull (version);
	g_assert_true (g_ascii_isdigit (version[0]));
	g_assert_nonnull (strchr (version, '.'));

	g_assert_cmpint (g_remove (link), ==, 0);
	ga_git_get_version_async (NULL, ga_test_async_cb, &gone);
	g_assert_null (ga_git_get_version_finish (ga_test_wait_result (&gone), &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GIT_MISSING);
	ga_test_home_free (home);
}

static void
test_uses_gh (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	gboolean uses = TRUE;

	g_assert_true (uses_gh (&uses, &error));
	g_assert_no_error (error);
	g_assert_false (uses);

	/* Another helper is not gh. */
	ga_test_git_set ("credential.https://github.com.helper", "store");
	g_assert_true (uses_gh (&uses, &error));
	g_assert_false (uses);

	/* As gh auth setup-git writes it. */
	ga_test_git_set ("credential.https://github.com.helper", "!/usr/bin/gh auth git-credential");
	g_assert_true (uses_gh (&uses, &error));
	g_assert_no_error (error);
	g_assert_true (uses);
	ga_test_home_free (home);
}

static void
test_missing (void)
{
	GaTestHome *home = ga_test_home_new (FALSE, TRUE);
	g_autoptr(GError) error = NULL;
	gboolean uses = TRUE;

	g_assert_null (get_identity (&error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GIT_MISSING);
	g_clear_error (&error);
	g_assert_false (set_identity ("N", "e@x.y", &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GIT_MISSING);
	g_clear_error (&error);
	g_assert_false (uses_gh (&uses, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GIT_MISSING);
	ga_test_home_free (home);
}

static void
test_broken_config (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autofree char *config = g_build_filename (home->home, ".gitconfig", NULL);

	/* A file git cannot read is a failure, not "git has no name". */
	g_file_set_contents (config, "[user\nname = x\n", -1, NULL);
	g_assert_null (get_identity (&error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	g_assert_cmpstr (error->message, !=, "");
	g_clear_error (&error);
	g_assert_false (set_identity ("N", NULL, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_FAILED);
	ga_test_home_free (home);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/git/none", test_none);
	g_test_add_func ("/git/set-both", test_set_both);
	g_test_add_func ("/git/set-one", test_set_one);
	g_test_add_func ("/git/put-identity", test_put_identity);
	g_test_add_func ("/git/put-identity/several-values", test_put_identity_several);
	g_test_add_func ("/git/put-identity/fails", test_put_identity_fails);
	g_test_add_func ("/git/odd", test_odd);
	g_test_add_func ("/git/uses-gh", test_uses_gh);
	g_test_add_func ("/git/version", test_version);
	g_test_add_func ("/git/missing", test_missing);
	g_test_add_func ("/git/broken-config", test_broken_config);
	return g_test_run ();
}
