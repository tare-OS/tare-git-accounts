/* SPDX-License-Identifier: MIT */

#include "ga-error.h"
#include "ga-identity.h"

static void
test_noreply (void)
{
	g_autofree char *address = ga_identity_noreply (583231, "octo");

	g_assert_cmpstr (address, ==, "583231+octo@users.noreply.github.com");
}

static void
test_offer (void)
{
	GaUser user = { .id = 583231, .login = "octo", .name = "The Octocat", .email = "octo@example.org" };
	GaIdentityOffer *offer = ga_identity_offer (&user);

	g_assert_cmpstr (offer->name, ==, "The Octocat");
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 2);
	g_assert_cmpstr (offer->emails[0], ==, "583231+octo@users.noreply.github.com");
	g_assert_cmpstr (offer->emails[1], ==, "octo@example.org");
	ga_identity_offer_free (offer);

	user.name = NULL;
	user.email = NULL;
	offer = ga_identity_offer (&user);
	g_assert_cmpstr (offer->name, ==, "octo");
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 1);
	ga_identity_offer_free (offer);

	/* A public email that is the noreply address is offered once. */
	user.email = "583231+OCTO@users.noreply.github.com";
	offer = ga_identity_offer (&user);
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 1);
	ga_identity_offer_free (offer);

	/* The account's own email, which is not public. */
	user.email = NULL;
	user.primary_email = "octo@private.example";
	offer = ga_identity_offer (&user);
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 2);
	g_assert_cmpstr (offer->emails[0], ==, "583231+octo@users.noreply.github.com");
	g_assert_cmpstr (offer->emails[1], ==, "octo@private.example");
	ga_identity_offer_free (offer);

	/* Another one is public. */
	user.email = "octo@example.org";
	offer = ga_identity_offer (&user);
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 3);
	g_assert_cmpstr (offer->emails[1], ==, "octo@private.example");
	g_assert_cmpstr (offer->emails[2], ==, "octo@example.org");
	ga_identity_offer_free (offer);

	/* One that is both is offered once. */
	user.email = "Octo@Private.example";
	offer = ga_identity_offer (&user);
	g_assert_cmpuint (g_strv_length (offer->emails), ==, 2);
	ga_identity_offer_free (offer);
}

static void
assert_clean (const char *value,
	      gboolean is_email,
	      const char *expected)
{
	g_autoptr(GError) error = NULL;
	g_autofree char *clean = ga_identity_clean (value, is_email, &error);

	if (expected == NULL) {
		g_assert_null (clean);
		g_assert_error (error, GA_ERROR, GA_ERROR_INVALID);
		g_assert_nonnull (error->message);
		return;
	}
	g_assert_no_error (error);
	g_assert_cmpstr (clean, ==, expected);
}

static void
test_clean (void)
{
	assert_clean ("  Zo\303\253 \"Z\" O'Neil  ", FALSE, "Zo\303\253 \"Z\" O'Neil");
	assert_clean ("x", FALSE, "x");
	assert_clean ("a\nb", FALSE, NULL);
	assert_clean ("a\rb", FALSE, NULL);
	assert_clean ("a\tb", FALSE, NULL);
	assert_clean ("a\033[1mb", FALSE, NULL);
	assert_clean ("", FALSE, NULL);
	assert_clean ("   ", FALSE, NULL);
	assert_clean (NULL, FALSE, NULL);
	assert_clean ("\377\376", FALSE, NULL);

	assert_clean (" a@b.c ", TRUE, "a@b.c");
	assert_clean ("583231+octo@users.noreply.github.com", TRUE, "583231+octo@users.noreply.github.com");
	assert_clean ("ab.c", TRUE, NULL);
	assert_clean ("a @b.c", TRUE, NULL);
	assert_clean ("@b.c", TRUE, NULL);
	assert_clean ("a@", TRUE, NULL);
	assert_clean ("a@b\n", TRUE, "a@b");
	assert_clean ("a@b\nc", TRUE, NULL);
	assert_clean ("<a@b.c>", TRUE, NULL);
}

static void
test_copy (void)
{
	GaIdentity *identity = ga_identity_new ("N", NULL);
	GaIdentity *copy = ga_identity_copy (identity);

	ga_identity_free (identity);
	g_assert_cmpstr (copy->name, ==, "N");
	g_assert_null (copy->email);
	ga_identity_free (copy);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/identity/noreply", test_noreply);
	g_test_add_func ("/identity/offer", test_offer);
	g_test_add_func ("/identity/clean", test_clean);
	g_test_add_func ("/identity/copy", test_copy);
	return g_test_run ();
}
