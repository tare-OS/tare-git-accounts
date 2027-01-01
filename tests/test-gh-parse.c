/* SPDX-License-Identifier: MIT */

#include "ga-error.h"
#include "ga-gh-parse.h"

/* What gh 2.108.0 prints for a sign-in without a terminal. */
#define LOGIN_LINES \
	"\n" \
	"! First copy your one-time code: A1B2-C3D4\n" \
	"Open this URL to continue in your web browser: https://github.com/login/device\n"
#define CLIPBOARD_LINES \
	"\n" \
	"! Failed to copy one-time code to clipboard\n" \
	"  No clipboard utilities available. Please install xsel, xclip, wl-clipboard or Termux:API add-on for termux-clipboard-get/set.\n"

static void
assert_login (const char *text,
	      const char *expected_code,
	      const char *expected_uri)
{
	g_autofree char *code = NULL;
	g_autofree char *uri = NULL;
	gboolean found = ga_gh_parse_login (text, &code, &uri);

	if (expected_code == NULL) {
		g_assert_false (found);
		g_assert_null (code);
		g_assert_null (uri);
		return;
	}
	g_assert_true (found);
	g_assert_cmpstr (code, ==, expected_code);
	g_assert_cmpstr (uri, ==, expected_uri);
}

static void
test_login_plain (void)
{
	assert_login (LOGIN_LINES, "A1B2-C3D4", "https://github.com/login/device");
}

static void
test_login_noise (void)
{
	assert_login (CLIPBOARD_LINES LOGIN_LINES, "A1B2-C3D4", "https://github.com/login/device");
}

static void
test_login_no_address (void)
{
	assert_login ("code: 9ZZZ-0AAA\n", "9ZZZ-0AAA", GA_GH_DEVICE_URI);
	assert_login ("Copy WXYZ-1234, then open https://github.com/login/device?x=1.\n",
		      "WXYZ-1234", "https://github.com/login/device?x=1");
	/* Another address is not the one to open. */
	assert_login ("code: 9ZZZ-0AAA see https://example.org/login/device\n", "9ZZZ-0AAA", GA_GH_DEVICE_URI);
}

static void
test_login_none (void)
{
	assert_login ("", NULL, NULL);
	assert_login (NULL, NULL, NULL);
	assert_login (CLIPBOARD_LINES, NULL, NULL);
	assert_login ("1234-567\n", NULL, NULL);
	assert_login ("ABCDE-1234\n", NULL, NULL);
	assert_login ("XA1B2-C3D4\n", NULL, NULL);
	assert_login ("A1B2-C3D4-E5F6\n", NULL, NULL);
	assert_login ("A1B2_C3D4\n", NULL, NULL);
	assert_login ("wl-clipboard add-on\n", NULL, NULL);
}

static void
test_login_colour (void)
{
	assert_login ("! First copy your one-time code: \033[1mA1B2-C3D4\033[0m\n", "A1B2-C3D4", GA_GH_DEVICE_URI);
	/* A code that is still arriving is not taken for a shorter one. */
	assert_login ("code: A1B2-C3", NULL, NULL);
	assert_login ("code: A1B2-C3D4", NULL, NULL);
	assert_login ("code: A1B2-C3" "D4\n", "A1B2-C3D4", GA_GH_DEVICE_URI);
}

#define STATUS(accounts) "{\"hosts\":{\"github.com\":[" accounts "]}}"
#define ACCOUNT(login, active, state, source) \
	"{\"active\":" active ",\"gitProtocol\":\"https\",\"host\":\"github.com\",\"login\":\"" login "\"," \
	"\"refreshable\":true,\"scopes\":\"gist, read:org, repo, workflow\",\"state\":\"" state "\"," \
	"\"tokenSource\":\"" source "\"}"

static void
test_status_signed_in (void)
{
	g_autoptr(GError) error = NULL;
	gboolean found = FALSE;
	GaAccount *account = ga_gh_parse_status (STATUS (ACCOUNT ("octo", "true", "success", "keyring")), &found, &error);

	g_assert_no_error (error);
	g_assert_true (found);
	g_assert_cmpstr (account->login, ==, "octo");
	g_assert_true (account->valid);
	g_assert_true (account->in_keyring);
	g_assert_cmpstr (account->token_source, ==, "keyring");
	g_assert_cmpuint (g_strv_length (account->scopes), ==, 4);
	g_assert_cmpstr (account->scopes[0], ==, "gist");
	g_assert_cmpstr (account->scopes[1], ==, "read:org");
	g_assert_cmpstr (account->scopes[3], ==, "workflow");
	ga_account_free (account);
}

static void
test_status_signed_out (void)
{
	const char *texts[] = {
		"{\"hosts\":{}}",
		"{\"hosts\":{\"ghe.example.org\":[" ACCOUNT ("octo", "true", "success", "keyring") "]}}",
		"{\"hosts\":{\"github.com\":[]}}",
	};

	for (gsize i = 0; i < G_N_ELEMENTS (texts); i++) {
		g_autoptr(GError) error = NULL;
		gboolean found = TRUE;

		g_assert_null (ga_gh_parse_status (texts[i], &found, &error));
		g_assert_no_error (error);
		g_assert_false (found);
	}
}

static void
test_status_two (void)
{
	g_autoptr(GError) error = NULL;
	gboolean found = FALSE;
	GaAccount *account;

	account = ga_gh_parse_status (STATUS (ACCOUNT ("first", "false", "success", "keyring") ","
					      ACCOUNT ("second", "true", "success", "keyring")), &found, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (account->login, ==, "second");
	ga_account_free (account);

	account = ga_gh_parse_status (STATUS (ACCOUNT ("first", "false", "success", "keyring") ","
					      ACCOUNT ("second", "false", "success", "keyring")), &found, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (account->login, ==, "first");
	ga_account_free (account);
}

static void
test_status_bad (void)
{
	g_autoptr(GError) error = NULL;
	gboolean found = FALSE;
	GaAccount *account;

	account = ga_gh_parse_status (STATUS (ACCOUNT ("octo", "true", "error", "keyring")), &found, &error);
	g_assert_no_error (error);
	g_assert_false (account->valid);
	ga_account_free (account);

	account = ga_gh_parse_status (STATUS (ACCOUNT ("octo", "true", "success", "GH_TOKEN")), &found, &error);
	g_assert_no_error (error);
	g_assert_false (account->in_keyring);
	g_assert_cmpstr (account->token_source, ==, "GH_TOKEN");
	ga_account_free (account);

	account = ga_gh_parse_status (STATUS (ACCOUNT ("octo", "true", "success", "/home/o/.config/gh/hosts.yml")),
				      &found, &error);
	g_assert_no_error (error);
	g_assert_false (account->in_keyring);
	ga_account_free (account);

	/* Fields that a later gh might drop. */
	account = ga_gh_parse_status ("{\"hosts\":{\"github.com\":[{\"login\":\"octo\"}]}}", &found, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (account->login, ==, "octo");
	g_assert_false (account->valid);
	g_assert_false (account->in_keyring);
	g_assert_cmpuint (g_strv_length (account->scopes), ==, 0);
	ga_account_free (account);

	{
		const char *texts[] = { "not json", "", "[]", "{}", "{\"hosts\":[]}", "{\"hosts\":{\"github.com\":{}}}" };

		for (gsize i = 0; i < G_N_ELEMENTS (texts); i++) {
			g_autoptr(GError) parse_error = NULL;

			found = TRUE;
			g_assert_null (ga_gh_parse_status (texts[i], &found, &parse_error));
			g_assert_error (parse_error, GA_ERROR, GA_ERROR_PARSE);
			g_assert_false (found);
		}
	}
}

static void
test_user (void)
{
	g_autoptr(GError) error = NULL;
	GaUser *user;

	user = ga_gh_parse_user ("{\"login\":\"octo\",\"id\":583231,\"name\":\"The Octocat\",\"email\":null}", &error);
	g_assert_no_error (error);
	g_assert_cmpint (user->id, ==, 583231);
	g_assert_cmpstr (user->login, ==, "octo");
	g_assert_cmpstr (user->name, ==, "The Octocat");
	g_assert_null (user->email);
	ga_user_free (user);

	user = ga_gh_parse_user ("{\"login\":\"octo\",\"id\":1,\"name\":\"\",\"email\":\"octo@example.org\"}", &error);
	g_assert_no_error (error);
	g_assert_null (user->name);
	g_assert_cmpstr (user->email, ==, "octo@example.org");
	ga_user_free (user);

	user = ga_gh_parse_user ("{\"login\":\"octo\",\"id\":1}", &error);
	g_assert_no_error (error);
	g_assert_null (user->name);
	g_assert_null (user->email);
	ga_user_free (user);

	{
		const char *texts[] = { "{\"id\":1}", "{\"login\":\"octo\"}", "{\"login\":\"\",\"id\":1}",
					"{\"login\":\"octo\",\"id\":0}", "{\"login\":7,\"id\":1}", "nope", "[]" };

		for (gsize i = 0; i < G_N_ELEMENTS (texts); i++) {
			g_autoptr(GError) parse_error = NULL;

			g_assert_null (ga_gh_parse_user (texts[i], &parse_error));
			g_assert_error (parse_error, GA_ERROR, GA_ERROR_PARSE);
		}
	}
}

static void
assert_primary_email (const char *json,
		      const char *expected)
{
	g_autofree char *email = ga_gh_parse_primary_email (json);

	g_assert_cmpstr (email, ==, expected);
}

static void
test_primary_email (void)
{
	assert_primary_email ("[{\"email\":\"old@example.org\",\"primary\":false,\"verified\":true,\"visibility\":null},"
			      "{\"email\":\"octo@example.org\",\"primary\":true,\"verified\":true,\"visibility\":\"private\"}]",
			      "octo@example.org");
	/* GitHub does not know that it is theirs. */
	assert_primary_email ("[{\"email\":\"octo@example.org\",\"primary\":true,\"verified\":false}]", NULL);
	assert_primary_email ("[{\"email\":\"octo@example.org\",\"primary\":false,\"verified\":true}]", NULL);
	assert_primary_email ("[17,{\"primary\":true,\"verified\":true},{\"email\":7,\"primary\":true,\"verified\":true}]",
			      NULL);
	assert_primary_email ("[{\"email\":\"octo@example.org\",\"primary\":\"yes\",\"verified\":1}]", NULL);
	assert_primary_email ("[]", NULL);
	assert_primary_email ("{\"message\":\"Not Found\"}", NULL);
	assert_primary_email ("nope", NULL);
	assert_primary_email ("", NULL);
	assert_primary_email (NULL, NULL);
}

static void
test_accounts_several (void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) accounts = ga_gh_parse_accounts (STATUS (ACCOUNT ("first", "false", "error", "keyring") ","
									      "17,"
									      "{\"active\":true},"
									      ACCOUNT ("Second", "true", "success", "keyring")),
							      &error);
	GaAccount *first;
	GaAccount *second;

	g_assert_no_error (error);
	/* In gh's order, and what is not an account is passed over. */
	g_assert_cmpuint (accounts->len, ==, 2);
	first = g_ptr_array_index (accounts, 0);
	second = g_ptr_array_index (accounts, 1);
	g_assert_cmpstr (first->login, ==, "first");
	g_assert_false (first->active);
	g_assert_false (first->valid);
	g_assert_cmpstr (second->login, ==, "Second");
	g_assert_true (second->active);
	g_assert_true (second->valid);
	g_assert_true (second->in_keyring);

	g_assert_true (ga_accounts_get_active (accounts) == second);
	g_assert_true (ga_accounts_find (accounts, "second") == second);
	g_assert_true (ga_accounts_find (accounts, "FIRST") == first);
	g_assert_null (ga_accounts_find (accounts, "third"));
	g_assert_null (ga_accounts_find (accounts, NULL));
	/* None says it is the active one: the first is. */
	second->active = FALSE;
	g_assert_true (ga_accounts_get_active (accounts) == first);
}

/* gh says "error" both of a token that GitHub refused and of a GitHub that it
 * did not reach. Only the first is a sign-in that is over. */
static void
test_accounts_rejected (void)
{
	static const struct {
		const char *state;
		gboolean rejected;
	} cases[] = {
		{ "\"state\":\"error\",\"error\":\"non-200 OK status code: 401 Unauthorized body: \\\"{}\\\"\"", TRUE },
		{ "\"state\":\"error\",\"error\":\"HTTP 401: Bad credentials (https://api.github.com/)\"", TRUE },
		{ "\"state\":\"error\",\"error\":\"Post \\\"https://api.github.com/graphql\\\": dial tcp: lookup "
		  "api.github.com: no such host\"", FALSE },
		{ "\"state\":\"error\",\"error\":\"non-200 OK status code: 503 Service Unavailable body: \\\"401\\\"\"", FALSE },
		{ "\"state\":\"timeout\"", FALSE },
		{ "\"state\":\"error\"", FALSE },
		{ "\"state\":\"success\"", FALSE },
	};

	for (gsize i = 0; i < G_N_ELEMENTS (cases); i++) {
		g_autofree char *json = g_strdup_printf ("{\"hosts\":{\"github.com\":[{\"login\":\"octo\",%s}]}}",
							 cases[i].state);
		g_autoptr(GError) error = NULL;
		g_autoptr(GPtrArray) accounts = ga_gh_parse_accounts (json, &error);
		g_autoptr(GaAccount) copy = NULL;

		g_assert_no_error (error);
		g_assert_cmpuint (accounts->len, ==, 1);
		copy = ga_account_copy (accounts->pdata[0]);
		g_assert_cmpint (copy->rejected, ==, cases[i].rejected);
	}
}

static void
test_accounts_none (void)
{
	const char *texts[] = {
		"{\"hosts\":{}}",
		"{\"hosts\":{\"github.com\":[]}}",
		"{\"hosts\":{\"example.com\":[{\"active\":true,\"login\":\"octo\"}]}}",
	};

	for (gsize i = 0; i < G_N_ELEMENTS (texts); i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(GPtrArray) accounts = ga_gh_parse_accounts (texts[i], &error);

		g_assert_no_error (error);
		g_assert_nonnull (accounts);
		g_assert_cmpuint (accounts->len, ==, 0);
		g_assert_null (ga_accounts_get_active (accounts));
	}
}

static void
test_accounts_broken (void)
{
	const char *texts[] = { "", "nothing of gh's", "[]", "{}", "{\"hosts\":[]}", "{\"hosts\":{\"github.com\":{}}}" };

	for (gsize i = 0; i < G_N_ELEMENTS (texts); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_null (ga_gh_parse_accounts (texts[i], &error));
		g_assert_error (error, GA_ERROR, GA_ERROR_PARSE);
	}
}

static void
test_copies (void)
{
	g_autoptr(GError) error = NULL;
	gboolean found;
	GaAccount *account = ga_gh_parse_status (STATUS (ACCOUNT ("octo", "true", "success", "keyring")), &found, &error);
	GaAccount *account_copy = ga_account_copy (account);
	GaUser *user = ga_gh_parse_user ("{\"login\":\"octo\",\"id\":5,\"name\":\"N\",\"email\":\"e@x.y\"}", &error);
	GaUser *user_copy;

	user->primary_email = g_strdup ("own@x.y");
	user_copy = ga_user_copy (user);
	ga_account_free (account);
	ga_user_free (user);
	g_assert_cmpstr (account_copy->login, ==, "octo");
	g_assert_true (account_copy->valid);
	g_assert_true (account_copy->in_keyring);
	g_assert_cmpuint (g_strv_length (account_copy->scopes), ==, 4);
	g_assert_cmpint (user_copy->id, ==, 5);
	g_assert_cmpstr (user_copy->name, ==, "N");
	g_assert_cmpstr (user_copy->email, ==, "e@x.y");
	g_assert_cmpstr (user_copy->primary_email, ==, "own@x.y");
	ga_account_free (account_copy);
	ga_user_free (user_copy);
	g_assert_null (ga_account_copy (NULL));
	g_assert_null (ga_user_copy (NULL));
}

/* The address is made from a login that gh printed: nothing but a login
 * may get into it. */
static void
test_avatar_uri (void)
{
	static const char *const bad[] = {
		"", "a/b", "a.b", "a b", "a?b", "a#b", "a%2Fb", "octo\n", "\xc3\xa4", "..",
		"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", /* 40 */
	};
	g_autofree char *plain = ga_gh_avatar_uri ("octo");
	g_autofree char *dashed = ga_gh_avatar_uri ("The-Octocat-2");
	g_autofree char *longest = ga_gh_avatar_uri ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"); /* 39 */
	/* The logins of managed accounts have one. */
	g_autofree char *managed = ga_gh_avatar_uri ("ada_corp");

	g_assert_cmpstr (plain, ==, "https://github.com/octo.png?size=160");
	g_assert_cmpstr (dashed, ==, "https://github.com/The-Octocat-2.png?size=160");
	g_assert_nonnull (longest);
	g_assert_cmpstr (managed, ==, "https://github.com/ada_corp.png?size=160");
	g_assert_null (ga_gh_avatar_uri (NULL));
	for (gsize i = 0; i < G_N_ELEMENTS (bad); i++) {
		g_autofree char *uri = ga_gh_avatar_uri (bad[i]);

		g_assert_null (uri);
	}
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/parse/login/plain", test_login_plain);
	g_test_add_func ("/parse/login/noise", test_login_noise);
	g_test_add_func ("/parse/login/no-address", test_login_no_address);
	g_test_add_func ("/parse/login/none", test_login_none);
	g_test_add_func ("/parse/login/colour", test_login_colour);
	g_test_add_func ("/parse/status/signed-in", test_status_signed_in);
	g_test_add_func ("/parse/status/signed-out", test_status_signed_out);
	g_test_add_func ("/parse/status/two", test_status_two);
	g_test_add_func ("/parse/status/bad", test_status_bad);
	g_test_add_func ("/parse/accounts/several", test_accounts_several);
	g_test_add_func ("/parse/accounts/rejected", test_accounts_rejected);
	g_test_add_func ("/parse/accounts/none", test_accounts_none);
	g_test_add_func ("/parse/accounts/broken", test_accounts_broken);
	g_test_add_func ("/parse/user", test_user);
	g_test_add_func ("/parse/primary-email", test_primary_email);
	g_test_add_func ("/parse/copies", test_copies);
	g_test_add_func ("/parse/avatar-uri", test_avatar_uri);
	return g_test_run ();
}
