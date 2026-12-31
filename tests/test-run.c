/* SPDX-License-Identifier: MIT */

#include "ga-run.h"
#include "ga-test.h"

#include <glib/gstdio.h>

static void
test_output (void)
{
	const char *argv[] = { "/bin/sh", "-c", "echo out; echo err >&2; exit 3", NULL };
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GError) error = NULL;
	GaRunResult *result;

	ga_run_async (argv, NULL, ga_test_async_cb, &res);
	result = ga_run_finish (ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_nonnull (result);
	g_assert_cmpint (result->status, ==, 3);
	g_assert_cmpstr (result->out, ==, "out\n");
	g_assert_cmpstr (result->err, ==, "err\n");
	ga_run_result_free (result);
}

static void
test_environment (void)
{
	const char *argv[] = { "/bin/sh", "-c",
			       "echo \"$NO_COLOR $GH_PROMPT_DISABLED $GH_NO_UPDATE_NOTIFIER $GIT_TERMINAL_PROMPT\"; "
			       "if read -r line; then echo input; else echo none; fi", NULL };
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GError) error = NULL;
	GaRunResult *result;

	ga_run_async (argv, NULL, ga_test_async_cb, &res);
	result = ga_run_finish (ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_cmpstr (result->out, ==, "1 1 1 0\nnone\n");
	ga_run_result_free (result);
}

static void
test_not_text (void)
{
	const char *argv[] = { "/bin/sh", "-c", "printf 'a\\377b'", NULL };
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GError) error = NULL;
	GaRunResult *result;

	ga_run_async (argv, NULL, ga_test_async_cb, &res);
	result = ga_run_finish (ga_test_wait_result (&res), &error);
	g_assert_no_error (error);
	g_assert_true (g_utf8_validate (result->out, -1, NULL));
	g_assert_true (g_str_has_prefix (result->out, "a"));
	ga_run_result_free (result);
}

static void
test_missing (void)
{
	const char *argv[] = { "/nonexistent/ga-no-such-program", NULL };
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GError) error = NULL;

	ga_run_async (argv, NULL, ga_test_async_cb, &res);
	g_assert_null (ga_run_finish (ga_test_wait_result (&res), &error));
	g_assert_nonnull (error);
}

static void
test_cancel (void)
{
	const char *argv[] = { "/bin/sh", "-c", "echo $$ >\"$GA_PID_FILE\"; exec sleep 30", NULL };
	g_autoptr(GAsyncResult) res = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GCancellable) cancellable = g_cancellable_new ();
	g_autofree char *pid_file = NULL;
	g_autofree char *pid = NULL;
	gint64 start = g_get_monotonic_time ();
	int fd = g_file_open_tmp ("ga-pid-XXXXXX", &pid_file, NULL);

	g_assert_cmpint (fd, >=, 0);
	g_close (fd, NULL);
	g_setenv ("GA_PID_FILE", pid_file, TRUE);
	ga_run_async (argv, cancellable, ga_test_async_cb, &res);
	while (pid == NULL || *pid == '\0') {
		g_clear_pointer (&pid, g_free);
		g_main_context_iteration (NULL, FALSE);
		g_file_get_contents (pid_file, &pid, NULL, NULL);
	}
	g_cancellable_cancel (cancellable);
	g_assert_null (ga_run_finish (ga_test_wait_result (&res), &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_assert_cmpint (g_get_monotonic_time () - start, <, 5 * G_USEC_PER_SEC);
	/* The program is ended, not left behind. */
	for (int i = 0; i < 100 && ga_test_pid_alive (pid); i++)
		g_usleep (10000);
	g_assert_false (ga_test_pid_alive (pid));
	g_unlink (pid_file);
}

static void
test_find (void)
{
	g_autofree char *sh = ga_run_find ("sh");
	g_autofree char *none = ga_run_find ("ga-no-such-program");

	g_assert_nonnull (sh);
	g_assert_true (g_path_is_absolute (sh));
	g_assert_null (none);
}

static void
test_last_line (void)
{
	g_autofree char *a = ga_run_last_line ("a\n\n  b  \n\n");
	g_autofree char *b = ga_run_last_line ("");
	g_autofree char *c = ga_run_last_line (NULL);
	g_autofree char *d = ga_run_last_line ("only");

	g_assert_cmpstr (a, ==, "b");
	g_assert_cmpstr (b, ==, "");
	g_assert_cmpstr (c, ==, "");
	g_assert_cmpstr (d, ==, "only");
}

static void
test_version (void)
{
	static const struct {
		const char *text;
		const char *version;
	} cases[] = {
		{ "git version 2.53.0\n", "2.53.0" },
		{ "gh version 2.108.0 (2026-12-16)\nhttps://github.com/cli/cli/releases/tag/v2.108.0\n", "2.108.0" },
		{ "git version 2.39.3 (Apple Git-146)\n", "2.39.3" },
		{ "git version 2.53.0.windows.1", "2.53.0.windows.1" },
		{ "gh version 2.50.0-rc.1 (2026-01-01)", "2.50.0-rc.1" },
		{ "a new version is out\ngh version 2.1.0\n", "2.1.0" },
		{ "", NULL },
		{ "gh: command not found", NULL },
		{ "version", NULL },
		{ "version \n", NULL },
		{ "subversion 1.2", NULL },
		/* Not what a version looks like: it is shown to the person. */
		{ "x version 1<b>bold</b>", NULL },
		{ "x version 11111111111111111111111111111111111111111", NULL },
	};

	g_assert_null (ga_run_parse_version (NULL));
	for (gsize i = 0; i < G_N_ELEMENTS (cases); i++) {
		g_autofree char *version = ga_run_parse_version (cases[i].text);

		g_assert_cmpstr (version, ==, cases[i].version);
	}
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/run/output", test_output);
	g_test_add_func ("/run/environment", test_environment);
	g_test_add_func ("/run/not-text", test_not_text);
	g_test_add_func ("/run/missing", test_missing);
	g_test_add_func ("/run/cancel", test_cancel);
	g_test_add_func ("/run/find", test_find);
	g_test_add_func ("/run/last-line", test_last_line);
	g_test_add_func ("/run/version", test_version);
	return g_test_run ();
}
