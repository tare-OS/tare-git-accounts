/* SPDX-License-Identifier: MIT */

#include <glib/gstdio.h>

#include "ga-error.h"
#include "ga-repository.h"
#include "ga-test.h"

static GaRepository *
check (const char *folder,
       GError **error)
{
	g_autoptr(GAsyncResult) res = NULL;

	ga_repository_check_async (folder, NULL, ga_test_async_cb, &res);
	return ga_repository_check_finish (ga_test_wait_result (&res), error);
}

/* A repository in the test's own folder, with nothing in it. */
static char *
make_repository (GaTestHome *home,
		 const char *name)
{
	char *folder = g_build_filename (home->dir, name, NULL);

	g_assert_cmpint (g_mkdir (folder, 0700), ==, 0);
	ga_test_git_in (folder, "init", "--quiet", NULL);
	return folder;
}

static void
test_clean_remote (void)
{
	const struct {
		const char   *address;
		const char   *clean;
		GaRemoteKind  kind;
		gboolean      has_account;
	} cases[] = {
		{ "https://github.com/o/r.git", "https://github.com/o/r.git", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "https://someone:secret@github.com/o/r.git", "https://github.com/o/r.git", GA_REMOTE_GITHUB_HTTPS, TRUE },
		{ "https://someone@github.com/o/r", "https://github.com/o/r", GA_REMOTE_GITHUB_HTTPS, TRUE },
		/* What git cannot use either, and what a person then comes to look at. */
		{ "someone:ghp_SECRET@github.com/o/r.git", "github.com/o/r.git", GA_REMOTE_OTHER, FALSE },
		{ "x-access-token:ghp_SECRET@github.com:o/r.git", "github.com:o/r.git", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "https://someone:se/cret@github.com/o/r", "https://github.com/o/r", GA_REMOTE_GITHUB_HTTPS, TRUE },
		{ "https://someone:ghp_SECRET/github.com/o/r", "https://someone/github.com/o/r", GA_REMOTE_OTHER, FALSE },
		{ "https://github.com:443/o/r@v1", "https://github.com:443/o/r@v1", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "https://[::1]:8080/o/r", "https://[::1]:8080/o/r", GA_REMOTE_OTHER, FALSE },
		{ "https://a:b@c:d@github.com/o/r", "https://github.com/o/r", GA_REMOTE_GITHUB_HTTPS, TRUE },
		{ "HTTPS://GitHub.com/o/r", "HTTPS://GitHub.com/o/r", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "http://github.com:80/o/r", "http://github.com:80/o/r", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "https://github.com", "https://github.com", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "  https://github.com/o/r \n", "https://github.com/o/r", GA_REMOTE_GITHUB_HTTPS, FALSE },
		{ "git@github.com:o/r.git", "git@github.com:o/r.git", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "github.com:o/r.git", "github.com:o/r.git", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "ssh://git@github.com/o/r", "ssh://git@github.com/o/r", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "ssh://git:secret@github.com:22/o/r", "ssh://git@github.com:22/o/r", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "ssh://git@ssh.github.com:443/o/r", "ssh://git@ssh.github.com:443/o/r", GA_REMOTE_GITHUB_SSH, FALSE },
		{ "https://gitlab.com/o/r", "https://gitlab.com/o/r", GA_REMOTE_OTHER, FALSE },
		{ "https://someone:secret@gitlab.com/o/r", "https://gitlab.com/o/r", GA_REMOTE_OTHER, TRUE },
		/* Not github.com for having its name somewhere. */
		{ "https://github.com.example.org/o/r", "https://github.com.example.org/o/r", GA_REMOTE_OTHER, FALSE },
		{ "https://example.org/github.com/o/r", "https://example.org/github.com/o/r", GA_REMOTE_OTHER, FALSE },
		{ "https://github.com@example.org/o/r", "https://example.org/o/r", GA_REMOTE_OTHER, TRUE },
		{ "git@example.org:github.com/r", "git@example.org:github.com/r", GA_REMOTE_OTHER, FALSE },
		{ "git://github.com/o/r", "git://github.com/o/r", GA_REMOTE_OTHER, FALSE },
		{ "ftp://someone:secret@example.org/r", "ftp://someone@example.org/r", GA_REMOTE_OTHER, FALSE },
		{ "/srv/git/r.git", "/srv/git/r.git", GA_REMOTE_OTHER, FALSE },
		{ "../r", "../r", GA_REMOTE_OTHER, FALSE },
		{ "./a:b/r", "./a:b/r", GA_REMOTE_OTHER, FALSE },
		{ "", NULL, GA_REMOTE_NONE, FALSE },
		{ "   ", NULL, GA_REMOTE_NONE, FALSE },
		{ NULL, NULL, GA_REMOTE_NONE, FALSE },
		{ "https://github.com/o/r\nhttps://someone:secret@github.com/o/r", NULL, GA_REMOTE_NONE, FALSE },
		{ "https://github.com/o/\033[31mr", NULL, GA_REMOTE_NONE, FALSE },
	};

	for (gsize i = 0; i < G_N_ELEMENTS (cases); i++) {
		GaRemoteKind kind = GA_REMOTE_OTHER;
		gboolean has_account = TRUE;
		g_autofree char *clean = ga_repository_clean_remote (cases[i].address, &kind, &has_account);

		g_test_message ("%s", cases[i].address != NULL ? cases[i].address : "(null)");
		g_assert_cmpstr (clean, ==, cases[i].clean);
		g_assert_cmpint (kind, ==, cases[i].kind);
		g_assert_cmpint (has_account, ==, cases[i].has_account);
	}
}

static void
test_none (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) plain = NULL;
	g_autoptr(GaRepository) missing = NULL;
	g_autofree char *gone = g_build_filename (home->dir, "not-there", NULL);

	ga_test_git_set ("user.name", "Global Name");
	plain = check (home->dir, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (plain->folder, ==, home->dir);
	g_assert_false (plain->is_repository);
	g_assert_null (plain->name);
	g_assert_null (plain->remote);
	g_assert_cmpint (plain->remote_kind, ==, GA_REMOTE_NONE);

	/* A folder that is not there is not a repository either. */
	missing = check (gone, &error);
	g_assert_no_error (error);
	g_assert_false (missing->is_repository);
	ga_test_home_free (home);
}

static void
test_own_name (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) repository = NULL;
	g_autoptr(GaRepository) below = NULL;
	g_autofree char *folder = make_repository (home, "work");
	g_autofree char *inside = g_build_filename (folder, "src", NULL);
	g_autofree char *global = g_build_filename (home->home, ".gitconfig", NULL);

	ga_test_git_set ("user.name", "Global Name");
	ga_test_git_set ("user.email", "global@example.org");
	ga_test_git_in (folder, "config", "user.name", "Own\tName", NULL);
	ga_test_git_in (folder, "remote", "add", "origin", "https://github.com/o/r.git", NULL);

	repository = check (folder, &error);
	g_assert_no_error (error);
	g_assert_true (repository->is_repository);
	g_assert_cmpstr (repository->name, ==, "Own\tName");
	g_assert_true (repository->name_local);
	g_assert_null (repository->name_origin);
	g_assert_cmpstr (repository->email, ==, "global@example.org");
	g_assert_false (repository->email_local);
	g_assert_cmpstr (repository->email_origin, ==, global);
	g_assert_cmpstr (repository->remote, ==, "https://github.com/o/r.git");
	g_assert_cmpint (repository->remote_kind, ==, GA_REMOTE_GITHUB_HTTPS);
	g_assert_false (repository->remote_has_account);

	/* A folder inside it is in the repository too. */
	g_assert_cmpint (g_mkdir (inside, 0700), ==, 0);
	below = check (inside, &error);
	g_assert_no_error (error);
	g_assert_true (below->is_repository);
	g_assert_cmpstr (below->name, ==, "Own\tName");
	ga_test_home_free (home);
}

static void
test_no_email (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) repository = NULL;
	g_autofree char *folder = make_repository (home, "bare-of-email");

	ga_test_git_set ("user.name", "Global Name");
	repository = check (folder, &error);
	g_assert_no_error (error);
	g_assert_true (repository->is_repository);
	g_assert_cmpstr (repository->name, ==, "Global Name");
	g_assert_false (repository->name_local);
	g_assert_null (repository->email);
	g_assert_null (repository->email_origin);
	g_assert_false (repository->email_local);
	g_assert_null (repository->remote);
	g_assert_cmpint (repository->remote_kind, ==, GA_REMOTE_NONE);
	ga_test_home_free (home);
}

static void
test_push_address (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) repository = NULL;
	g_autofree char *folder = make_repository (home, "two-ways");

	/* Where a push goes is not always where a fetch comes from. */
	ga_test_git_in (folder, "remote", "add", "origin", "https://example.org/o/r.git", NULL);
	ga_test_git_in (folder, "remote", "set-url", "--push", "origin", "git@github.com:o/r.git", NULL);
	repository = check (folder, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (repository->remote, ==, "git@github.com:o/r.git");
	g_assert_cmpint (repository->remote_kind, ==, GA_REMOTE_GITHUB_SSH);
	ga_test_home_free (home);
}

static void
test_token (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) repository = NULL;
	g_autofree char *folder = make_repository (home, "with-token");
	const char *fields[6];

	ga_test_git_in (folder, "remote", "add", "origin", "https://someone:ghp_secret@github.com/o/r.git", NULL);
	repository = check (folder, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (repository->remote, ==, "https://github.com/o/r.git");
	g_assert_cmpint (repository->remote_kind, ==, GA_REMOTE_GITHUB_HTTPS);
	g_assert_true (repository->remote_has_account);
	/* Nothing of what is given has the name or the token. */
	fields[0] = repository->folder;
	fields[1] = repository->name;
	fields[2] = repository->name_origin;
	fields[3] = repository->email;
	fields[4] = repository->email_origin;
	fields[5] = repository->remote;
	for (gsize i = 0; i < G_N_ELEMENTS (fields); i++) {
		g_assert_true (fields[i] == NULL || strstr (fields[i], "ghp_secret") == NULL);
		g_assert_true (fields[i] == NULL || strstr (fields[i], "someone") == NULL);
	}
	ga_test_home_free (home);
}

static void
test_first_remote (void)
{
	GaTestHome *home = ga_test_home_new (TRUE, TRUE);
	g_autoptr(GError) error = NULL;
	g_autoptr(GaRepository) repository = NULL;
	g_autoptr(GaRepository) with_origin = NULL;
	g_autofree char *folder = make_repository (home, "no-origin");

	ga_test_git_in (folder, "remote", "add", "upstream", "https://gitlab.com/o/r.git", NULL);
	repository = check (folder, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (repository->remote, ==, "https://gitlab.com/o/r.git");
	g_assert_cmpint (repository->remote_kind, ==, GA_REMOTE_OTHER);

	/* "origin" is the one, when there is one, whatever comes first. */
	ga_test_git_in (folder, "remote", "add", "origin", "https://github.com/o/r.git", NULL);
	ga_test_git_in (folder, "remote", "add", "another", "https://example.org/o/r.git", NULL);
	with_origin = check (folder, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (with_origin->remote, ==, "https://github.com/o/r.git");
	ga_test_home_free (home);
}

static void
test_missing (void)
{
	GaTestHome *home = ga_test_home_new (FALSE, TRUE);
	g_autoptr(GError) error = NULL;

	g_assert_null (check (home->dir, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_GIT_MISSING);
	ga_test_home_free (home);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/repository/clean-remote", test_clean_remote);
	g_test_add_func ("/repository/none", test_none);
	g_test_add_func ("/repository/own-name", test_own_name);
	g_test_add_func ("/repository/no-email", test_no_email);
	g_test_add_func ("/repository/push-address", test_push_address);
	g_test_add_func ("/repository/token", test_token);
	g_test_add_func ("/repository/first-remote", test_first_remote);
	g_test_add_func ("/repository/missing", test_missing);
	return g_test_run ();
}
