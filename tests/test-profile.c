/* SPDX-License-Identifier: MIT */

#include <glib/gstdio.h>
#include <sys/stat.h>

#include "ga-error.h"
#include "ga-profile.h"

typedef struct {
	char *dir;
	char *path;
} Fixture;

static void
set_up (Fixture *f,
	gconstpointer data)
{
	f->dir = g_dir_make_tmp ("ga-profile-XXXXXX", NULL);
	g_assert_nonnull (f->dir);
	f->path = g_build_filename (f->dir, "tare-git-accounts", "profiles.conf", NULL);
}

static void
tear_down (Fixture *f,
	   gconstpointer data)
{
	g_autofree char *folder = g_path_get_dirname (f->path);

	g_unlink (f->path);
	g_rmdir (folder);
	g_rmdir (f->dir);
	g_free (f->dir);
	g_free (f->path);
}

static void
write_file (Fixture *f,
	    const char *content)
{
	g_autofree char *folder = g_path_get_dirname (f->path);
	g_autoptr(GError) error = NULL;

	g_mkdir_with_parents (folder, 0700);
	g_file_set_contents (f->path, content, -1, &error);
	g_assert_no_error (error);
}

static char *
read_file (Fixture *f)
{
	char *content = NULL;

	g_file_get_contents (f->path, &content, NULL, NULL);
	return content;
}

static GaProfile *
make_profile (const char *id,
	      const char *login,
	      gint64 github_id)
{
	GaProfile *profile = g_new0 (GaProfile, 1);

	profile->id = g_strdup (id);
	profile->name = g_strdup_printf ("Name of %s", id);
	profile->email = g_strdup_printf ("%s@example.org", id);
	profile->github_login = g_strdup (login);
	profile->github_id = github_id;
	profile->folders = g_new0 (char *, 1);
	profile->organizations = g_new0 (char *, 1);
	return profile;
}

static void
test_id (void)
{
	const struct { const char *name; const char *id; } cases[] = {
		{ "Work, Inc.", "work-inc" },
		{ "personal", "personal" },
		{ "  Two  Words  ", "two-words" },
		{ "Caf\303\251", "caf" },
		{ "", "profile" },
		{ "!!!", "profile" },
		{ "A_b-9", "a-b-9" },
	};

	for (gsize i = 0; i < G_N_ELEMENTS (cases); i++) {
		g_autofree char *id = ga_profile_id_from_name (cases[i].name);

		g_assert_cmpstr (id, ==, cases[i].id);
	}
}

static void
test_missing_file (Fixture *f,
		   gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;

	g_assert_true (ga_profile_store_load (store, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 0);
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_null (ga_profile_store_get_problem (store));
	/* Loading writes nothing. */
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
}

static void
test_round_trip (Fixture *f,
		 gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GaProfileStore) again = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	g_autofree char *folder = g_path_get_dirname (f->path);
	GaProfile *first = make_profile ("personal", "octo", 583231);
	GaProfile *second = make_profile ("work", "octo-work", 9007199254740993);
	const GaProfile *read;
	GStatBuf st;

	g_strfreev (second->folders);
	second->folders = g_strsplit ("/home/o/work;/home/o/with;semicolon", "|", -1);
	g_strfreev (second->organizations);
	second->organizations = g_strsplit ("tare-OS|acme", "|", -1);

	g_assert_true (ga_profile_store_load (store, &error));
	ga_profile_store_put (store, first, TRUE);
	ga_profile_store_put (store, second, TRUE);
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);

	g_assert_cmpint (g_stat (f->path, &st), ==, 0);
	g_assert_cmpint (st.st_mode & 0077, ==, 0);
	g_assert_cmpint (g_stat (folder, &st), ==, 0);
	g_assert_cmpint (st.st_mode & 0777, ==, 0700);

	g_assert_true (ga_profile_store_load (again, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (ga_profile_store_get_profiles (again)->len, ==, 2);
	read = g_ptr_array_index (ga_profile_store_get_profiles (again), 0);
	g_assert_cmpstr (read->id, ==, "personal");
	g_assert_cmpstr (read->name, ==, "Name of personal");
	g_assert_cmpstr (read->email, ==, "personal@example.org");
	g_assert_cmpstr (read->github_login, ==, "octo");
	g_assert_cmpint (read->github_id, ==, 583231);
	g_assert_cmpuint (g_strv_length (read->folders), ==, 0);
	read = g_ptr_array_index (ga_profile_store_get_profiles (again), 1);
	g_assert_cmpstr (read->id, ==, "work");
	g_assert_cmpint (read->github_id, ==, 9007199254740993);
	g_assert_cmpuint (g_strv_length (read->folders), ==, 1);
	g_assert_cmpstr (read->folders[0], ==, "/home/o/work;/home/o/with;semicolon");
	g_assert_cmpuint (g_strv_length (read->organizations), ==, 2);
	g_assert_cmpstr (read->organizations[1], ==, "acme");
	g_assert_cmpstr (ga_profile_store_get_active (again)->id, ==, "work");
	g_assert_cmpstr (ga_profile_store_find_login (again, "OCTO")->id, ==, "personal");
	g_assert_null (ga_profile_store_find_login (again, "nobody"));
	g_assert_true (ga_profile_store_file_has_profile (f->path));

	ga_profile_free (first);
	ga_profile_free (second);
}

static void
test_replace (Fixture *f,
	      gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	GaProfile *first = make_profile ("personal", "octo", 1);
	GaProfile *other = make_profile ("work", "work", 2);
	GaProfile *changed = make_profile ("personal", "octo", 1);

	g_free (changed->email);
	changed->email = g_strdup ("new@example.org");
	g_assert_true (ga_profile_store_load (store, &error));
	ga_profile_store_put (store, first, TRUE);
	ga_profile_store_put (store, other, FALSE);
	ga_profile_store_put (store, changed, FALSE);
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 2);
	g_assert_cmpstr (((GaProfile *) g_ptr_array_index (ga_profile_store_get_profiles (store), 0))->email, ==,
			 "new@example.org");
	g_assert_cmpstr (ga_profile_store_get_active (store)->id, ==, "personal");
	ga_profile_free (first);
	ga_profile_free (other);
	ga_profile_free (changed);
}

static void
test_remove (Fixture *f,
	     gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GaProfileStore) again = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	GaProfile *first = make_profile ("personal", "octo", 1);
	GaProfile *second = make_profile ("work", "work", 2);

	g_assert_true (ga_profile_store_load (store, &error));
	ga_profile_store_put (store, first, FALSE);
	ga_profile_store_put (store, second, TRUE);
	g_assert_false (ga_profile_store_remove (store, "nobody"));
	g_assert_true (ga_profile_store_remove (store, "work"));
	/* The one in use left: the other is not put in its place, since git's
	 * name and email are not its own. */
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_true (ga_profile_store_remove (store, "personal"));
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);

	g_assert_true (ga_profile_store_load (again, &error));
	g_assert_cmpuint (ga_profile_store_get_profiles (again)->len, ==, 0);
	g_assert_null (ga_profile_store_get_active (again));
	g_assert_false (ga_profile_store_file_has_profile (f->path));
	ga_profile_free (first);
	ga_profile_free (second);
}

static void
test_none_in_use (Fixture *f,
		  gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GaProfileStore) again = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	GaProfile *first = make_profile ("personal", "octo", 1);
	GaProfile *second = make_profile ("work", "work", 2);

	g_assert_true (ga_profile_store_load (store, &error));
	/* A profile that is put is not in use for that. */
	ga_profile_store_put (store, first, FALSE);
	g_assert_null (ga_profile_store_get_active (store));
	ga_profile_store_put (store, second, TRUE);
	g_assert_cmpstr (ga_profile_store_get_active (store)->id, ==, "work");
	ga_profile_store_set_active (store, "personal");
	g_assert_cmpstr (ga_profile_store_get_active (store)->id, ==, "personal");
	ga_profile_store_set_active (store, "nobody");
	g_assert_null (ga_profile_store_get_active (store));
	ga_profile_store_set_active (store, "work");
	ga_profile_store_set_active (store, NULL);
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);

	g_assert_true (ga_profile_store_load (again, &error));
	g_assert_cmpuint (ga_profile_store_get_profiles (again)->len, ==, 2);
	g_assert_null (ga_profile_store_get_active (again));
	g_assert_true (ga_profile_store_file_has_profile (f->path));
	ga_profile_free (first);
	ga_profile_free (second);
}

static void
test_new_id (Fixture *f,
	     gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	GaProfile *octo = make_profile ("octo", "octo", 1);
	GaProfile *second = make_profile ("octo-2", "someone", 2);
	GaProfile *personal = make_profile ("personal", "hubot", 3);
	g_autofree char *free_one = NULL;
	g_autofree char *taken = NULL;
	g_autofree char *taken_twice = NULL;
	g_autofree char *as_another = NULL;
	g_autofree char *upper = NULL;

	g_assert_true (ga_profile_store_load (store, &error));
	free_one = ga_profile_store_new_id (store, "octo");
	g_assert_cmpstr (free_one, ==, "octo");
	ga_profile_store_put (store, octo, TRUE);
	taken = ga_profile_store_new_id (store, "octo");
	g_assert_cmpstr (taken, ==, "octo-2");
	ga_profile_store_put (store, second, FALSE);
	taken_twice = ga_profile_store_new_id (store, "octo");
	g_assert_cmpstr (taken_twice, ==, "octo-3");
	/* The name the first release gave its one profile can be a login too. */
	ga_profile_store_put (store, personal, FALSE);
	as_another = ga_profile_store_new_id (store, "personal");
	g_assert_cmpstr (as_another, ==, "personal-2");
	upper = ga_profile_store_new_id (store, "Mona-Lisa");
	g_assert_cmpstr (upper, ==, "mona-lisa");
	ga_profile_free (octo);
	ga_profile_free (second);
	ga_profile_free (personal);
}

static void
test_find_id (Fixture *f,
	      gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	GaProfile *first = make_profile ("personal", "octo", 1);

	g_assert_true (ga_profile_store_load (store, &error));
	ga_profile_store_put (store, first, FALSE);
	g_assert_cmpstr (ga_profile_store_find_id (store, "personal")->github_login, ==, "octo");
	g_assert_null (ga_profile_store_find_id (store, "Personal"));
	g_assert_null (ga_profile_store_find_id (store, NULL));
	ga_profile_free (first);
}

/* Two profiles of one account are not what the app makes, and a person can
 * have written them: the first is the account's, and the other stays. */
static void
test_two_of_one_account (Fixture *f,
			 gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	g_autofree char *content = NULL;

	write_file (f, "[git-accounts]\nversion=1\n\n"
		       "[profile personal]\ngithub-login=octo\ngithub-id=1\nemail=one@example.com\n\n"
		       "[profile other]\ngithub-login=Octo\ngithub-id=1\nemail=two@example.com\n");
	g_assert_true (ga_profile_store_load (store, &error));
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 2);
	g_assert_cmpstr (ga_profile_store_find_login (store, "octo")->id, ==, "personal");
	/* No "active" in the file: none is in use. */
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);
	content = read_file (f);
	g_assert_nonnull (strstr (content, "two@example.com"));
	g_assert_nonnull (strstr (content, "[profile other]"));
}

static void
test_keeps_unknown (Fixture *f,
		    gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	g_autofree char *content = NULL;
	GaProfile *work = make_profile ("work", "work", 2);

	write_file (f,
		    "# A note of the person's own\n"
		    "[git-accounts]\nversion=1\nactive=personal\n\n"
		    "[profile personal]\nname=N\nemail=e@x.y\ngithub-login=octo\ngithub-id=1\ncolour=red\n\n"
		    "[later]\nkey=value\n");
	g_assert_true (ga_profile_store_load (store, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 1);
	ga_profile_store_put (store, work, FALSE);
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);

	content = read_file (f);
	g_assert_nonnull (strstr (content, "colour=red"));
	g_assert_nonnull (strstr (content, "[later]"));
	g_assert_nonnull (strstr (content, "key=value"));
	g_assert_nonnull (strstr (content, "# A note of the person's own"));
	g_assert_nonnull (strstr (content, "[profile work]"));
	ga_profile_free (work);
}

static void
test_unusable (Fixture *f,
	       gconstpointer data)
{
	const char *content = data;
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;
	g_autoptr(GError) save_error = NULL;
	g_autofree char *after = NULL;
	GaProfile *profile = make_profile ("personal", "octo", 1);

	write_file (f, content);
	g_assert_false (ga_profile_store_load (store, &error));
	g_assert_error (error, GA_ERROR, GA_ERROR_PROFILES);
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 0);
	g_assert_nonnull (ga_profile_store_get_problem (store));

	/* It is not written over, even after a change. */
	ga_profile_store_put (store, profile, TRUE);
	g_assert_false (ga_profile_store_save (store, &save_error));
	g_assert_error (save_error, GA_ERROR, GA_ERROR_PROFILES);
	after = read_file (f);
	g_assert_cmpstr (after, ==, content);
	ga_profile_free (profile);
}

static void
test_half_profile (Fixture *f,
		   gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;

	/* A group that is not a whole profile is passed over, and "active" that
	 * names nothing is as none. */
	write_file (f,
		    "[git-accounts]\nversion=1\nactive=gone\n\n"
		    "[profile empty]\nname=N\n\n"
		    "[profile ]\ngithub-login=x\n\n"
		    "[profile good]\ngithub-login=octo\ngithub-id=7\n");
	g_assert_true (ga_profile_store_load (store, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 1);
	/* No profile is in use, then: the one there is not put in its place. */
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_cmpstr (((GaProfile *) g_ptr_array_index (ga_profile_store_get_profiles (store), 0))->id, ==, "good");
	g_assert_null (ga_profile_store_find_id (store, "good")->name);
}

static void
test_file_has_profile (Fixture *f,
		       gconstpointer data)
{
	g_assert_false (ga_profile_store_file_has_profile (f->path));
	write_file (f, "");
	g_assert_false (ga_profile_store_file_has_profile (f->path));
	write_file (f, "[git-accounts]\nversion=1\n");
	g_assert_false (ga_profile_store_file_has_profile (f->path));
	write_file (f, "[git-accounts]\nversion=1\n[profile personal]\ngithub-login=octo\ngithub-id=1\n");
	g_assert_true (ga_profile_store_file_has_profile (f->path));
	write_file (f, "[git-accounts]\nversion=2\n[profile personal]\ngithub-login=octo\ngithub-id=1\n");
	g_assert_false (ga_profile_store_file_has_profile (f->path));
}

static void
test_copy (void)
{
	GaProfile *profile = make_profile ("personal", "octo", 5);
	GaProfile *copy = ga_profile_copy (profile);

	ga_profile_free (profile);
	g_assert_cmpstr (copy->id, ==, "personal");
	g_assert_cmpstr (copy->github_login, ==, "octo");
	g_assert_cmpint (copy->github_id, ==, 5);
	g_assert_nonnull (copy->folders);
	ga_profile_free (copy);
}

static void
test_clear (Fixture *f,
	    gconstpointer data)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (f->path);
	g_autoptr(GError) error = NULL;

	/* No file is no failure. */
	g_assert_true (ga_profile_store_clear (store, &error));
	g_assert_no_error (error);

	/* Any file goes, also one that the store cannot use. */
	write_file (f, data);
	ga_profile_store_load (store, NULL);
	g_assert_true (ga_profile_store_clear (store, &error));
	g_assert_no_error (error);
	g_assert_false (g_file_test (f->path, G_FILE_TEST_EXISTS));
	g_assert_cmpuint (ga_profile_store_get_profiles (store)->len, ==, 0);
	g_assert_null (ga_profile_store_get_active (store));
	g_assert_null (ga_profile_store_get_problem (store));
	/* The store can be used again. */
	g_assert_true (ga_profile_store_save (store, &error));
	g_assert_no_error (error);
}

#define ADD(path, func, data) g_test_add (path, Fixture, data, set_up, func, tear_down)

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/profile/id", test_id);
	g_test_add_func ("/profile/copy", test_copy);
	ADD ("/profile/missing-file", test_missing_file, NULL);
	ADD ("/profile/round-trip", test_round_trip, NULL);
	ADD ("/profile/replace", test_replace, NULL);
	ADD ("/profile/remove", test_remove, NULL);
	ADD ("/profile/none-in-use", test_none_in_use, NULL);
	ADD ("/profile/new-id", test_new_id, NULL);
	ADD ("/profile/find-id", test_find_id, NULL);
	ADD ("/profile/two-of-one-account", test_two_of_one_account, NULL);
	ADD ("/profile/keeps-unknown", test_keeps_unknown, NULL);
	ADD ("/profile/newer", test_unusable, "[git-accounts]\nversion=2\n\n[profile personal]\ngithub-login=octo\n");
	ADD ("/profile/broken", test_unusable, "not a key file\n");
	ADD ("/profile/no-version", test_unusable, "[profile personal]\ngithub-login=octo\ngithub-id=1\n");
	ADD ("/profile/clear", test_clear,
	     "[git-accounts]\nversion=1\nactive=personal\n\n[profile personal]\ngithub-login=octo\n");
	ADD ("/profile/clear/broken", test_clear, "not a key file\n");
	ADD ("/profile/half-profile", test_half_profile, NULL);
	ADD ("/profile/file-has-profile", test_file_has_profile, NULL);
	return g_test_run ();
}
