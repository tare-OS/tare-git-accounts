/* SPDX-License-Identifier: MIT */

#include "ga-gh.h"

#include <glib/gi18n.h>
#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>

#include "ga-error.h"
#include "ga-gh-parse.h"
#include "ga-run.h"

#define DEFAULT_CODE_MS 30000
#define DEFAULT_EXPIRY_MS 960000
#define MAX_OUTPUT 65536	/* of a sign-in, which prints a few lines */
#define KILL_MS 2000

struct _GaGh {
	GObject parent_instance;

	guint code_ms;
	guint expiry_ms;
};

static void ga_gh_github_init (GaGithubInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (GaGh, ga_gh, G_TYPE_OBJECT,
			       G_IMPLEMENT_INTERFACE (GA_TYPE_GITHUB, ga_gh_github_init))

static void
ga_gh_class_init (GaGhClass *klass)
{
}

static void
ga_gh_init (GaGh *self)
{
	self->code_ms = DEFAULT_CODE_MS;
	self->expiry_ms = DEFAULT_EXPIRY_MS;
}

GaGh *
ga_gh_new (void)
{
	return g_object_new (GA_TYPE_GH, NULL);
}

void
ga_gh_set_timeouts (GaGh *self,
		    guint code_ms,
		    guint expiry_ms)
{
	g_return_if_fail (GA_IS_GH (self));
	self->code_ms = code_ms;
	self->expiry_ms = expiry_ms;
}

/* gh's full path, or NULL with the task ended. */
static char *
find_gh (GTask *task)
{
	char *gh = ga_run_find ("gh");

	if (gh == NULL)
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_GH_MISSING, _("GitHub CLI is not installed."));
	return gh;
}

static void
set_failure (GError **error,
	     GaRunResult *result)
{
	g_autofree char *line = ga_run_last_line (result->err);

	if (*line == '\0') {
		g_free (line);
		line = ga_run_last_line (result->out);
	}
	g_set_error_literal (error, GA_ERROR, GA_ERROR_FAILED, *line != '\0' ? line : _("GitHub CLI failed."));
}

/* The commands that run to their end and are then read. */

static void
ran_cb (GObject *source,
	GAsyncResult *res,
	gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	GError *error = NULL;
	GaRunResult *result = ga_run_finish (res, &error);

	if (result == NULL)
		g_task_return_error (task, error);
	else
		g_task_return_pointer (task, result, (GDestroyNotify) ga_run_result_free);
}

/* The arguments after "gh", up to a NULL. */
static void
run_gh (GaGh *self,
	GCancellable *cancellable,
	GAsyncReadyCallback callback,
	gpointer user_data,
	...)
{
	g_autoptr(GTask) task = g_task_new (self, cancellable, callback, user_data);
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
	g_autofree char *gh = find_gh (task);
	g_auto(GStrv) argv = NULL;
	const char *arg;
	va_list args;

	if (gh == NULL)
		return;
	g_strv_builder_add (builder, gh);
	va_start (args, user_data);
	while ((arg = va_arg (args, const char *)) != NULL)
		g_strv_builder_add (builder, arg);
	va_end (args);
	argv = g_strv_builder_end (builder);
	ga_run_async ((const char *const *) argv, cancellable, ran_cb, g_steal_pointer (&task));
}

static GaRunResult *
run_gh_finish (GaGh *self,
	       GAsyncResult *result,
	       GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, self), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}

static gboolean
run_gh_finish_succeeded (GaGh *self,
			 GAsyncResult *result,
			 GError **error)
{
	GaRunResult *ran = run_gh_finish (self, result, error);
	gboolean succeeded;

	if (ran == NULL)
		return FALSE;
	succeeded = ran->status == 0;
	if (!succeeded)
		set_failure (error, ran);
	ga_run_result_free (ran);
	return succeeded;
}

static void
ga_gh_setup_git_async (GaGithub *github,
		       GCancellable *cancellable,
		       GAsyncReadyCallback callback,
		       gpointer user_data)
{
	run_gh (GA_GH (github), cancellable, callback, user_data,
		"auth", "setup-git", "--hostname", GA_GH_HOST, NULL);
}

static gboolean
ga_gh_setup_git_finish (GaGithub *github,
			GAsyncResult *result,
			GError **error)
{
	return run_gh_finish_succeeded (GA_GH (github), result, error);
}

static void
ga_gh_get_version_async (GaGithub *github,
			 GCancellable *cancellable,
			 GAsyncReadyCallback callback,
			 gpointer user_data)
{
	run_gh (GA_GH (github), cancellable, callback, user_data, "--version", NULL);
}

static char *
ga_gh_get_version_finish (GaGithub *github,
			  GAsyncResult *result,
			  GError **error)
{
	GaRunResult *ran = run_gh_finish (GA_GH (github), result, error);
	char *version;

	if (ran == NULL)
		return NULL;
	version = ran->status == 0 ? ga_run_parse_version (ran->out) : NULL;
	if (version == NULL && ran->status != 0)
		set_failure (error, ran);
	else if (version == NULL)
		g_set_error_literal (error, GA_ERROR, GA_ERROR_FAILED, _("GitHub CLI did not say its version."));
	ga_run_result_free (ran);
	return version;
}

static void
ga_gh_get_accounts_async (GaGithub *github,
			  GCancellable *cancellable,
			  GAsyncReadyCallback callback,
			  gpointer user_data)
{
	run_gh (GA_GH (github), cancellable, callback, user_data, "auth", "status", "--json", "hosts", NULL);
}

static gboolean
ga_gh_get_accounts_finish (GaGithub *github,
			   GAsyncResult *result,
			   GPtrArray **accounts,
			   GError **error)
{
	GaRunResult *ran = run_gh_finish (GA_GH (github), result, error);
	GError *local = NULL;

	*accounts = NULL;
	if (ran == NULL)
		return FALSE;
	/* gh prints the accounts even when it ends with a failure, as it does
	 * for a token that GitHub no longer takes. Nothing printed is gh that
	 * did not answer, which is not the same as nobody being signed in. */
	if (*g_strchug (ran->out) == '\0') {
		set_failure (error, ran);
		ga_run_result_free (ran);
		return FALSE;
	}
	*accounts = ga_gh_parse_accounts (ran->out, &local);
	ga_run_result_free (ran);
	if (local != NULL) {
		g_propagate_error (error, local);
		return FALSE;
	}
	return TRUE;
}

static void
ga_gh_switch_async (GaGithub *github,
		    const char *login,
		    GCancellable *cancellable,
		    GAsyncReadyCallback callback,
		    gpointer user_data)
{
	run_gh (GA_GH (github), cancellable, callback, user_data,
		"auth", "switch", "--hostname", GA_GH_HOST, "--user", login, NULL);
}

static gboolean
ga_gh_switch_finish (GaGithub *github,
		     GAsyncResult *result,
		     GError **error)
{
	return run_gh_finish_succeeded (GA_GH (github), result, error);
}

/* The emails are an extra: a sign-in without the permission to read them, or
 * any other failure, leaves the account's details without one. */
static void
user_emails_cb (GObject *source,
		GAsyncResult *res,
		gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	GaRunResult *ran = run_gh_finish (GA_GH (source), res, NULL);
	GaUser *user = g_task_get_task_data (task);

	if (ran != NULL && ran->status == 0)
		user->primary_email = ga_gh_parse_primary_email (ran->out);
	ga_run_result_free (ran);
	g_task_return_pointer (task, ga_user_copy (user), (GDestroyNotify) ga_user_free);
}

static void
user_details_cb (GObject *source,
		 GAsyncResult *res,
		 gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	GError *error = NULL;
	GaRunResult *ran = run_gh_finish (GA_GH (source), res, &error);
	GaUser *user = NULL;

	if (ran != NULL && ran->status != 0)
		set_failure (&error, ran);
	else if (ran != NULL)
		user = ga_gh_parse_user (ran->out, &error);
	ga_run_result_free (ran);
	if (user == NULL) {
		g_task_return_error (task, error);
		return;
	}
	/* GitHub tells the emails of the account that asks, and of no other. */
	if (!GPOINTER_TO_INT (g_object_get_data (G_OBJECT (task), "is-active"))) {
		g_task_return_pointer (task, user, (GDestroyNotify) ga_user_free);
		return;
	}
	g_task_set_task_data (task, user, (GDestroyNotify) ga_user_free);
	run_gh (GA_GH (source), g_task_get_cancellable (task), user_emails_cb, g_object_ref (task),
		"api", "user/emails", NULL);
}

static void
ga_gh_get_user_async (GaGithub *github,
		      const char *login,
		      GCancellable *cancellable,
		      GAsyncReadyCallback callback,
		      gpointer user_data)
{
	GTask *task = g_task_new (github, cancellable, callback, user_data);
	g_autofree char *of_login = login != NULL ? g_strconcat ("users/", login, NULL) : NULL;

	g_object_set_data (G_OBJECT (task), "is-active", GINT_TO_POINTER (login == NULL));
	/* Apart from the emails, GitHub says the same of any account as of the
	 * one that asks. */
	run_gh (GA_GH (github), cancellable, user_details_cb, task, "api", of_login != NULL ? of_login : "user", NULL);
}

static GaUser *
ga_gh_get_user_finish (GaGithub *github,
		       GAsyncResult *result,
		       GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, github), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}

static void
ga_gh_sign_out_async (GaGithub *github,
		      const char *login,
		      GCancellable *cancellable,
		      GAsyncReadyCallback callback,
		      gpointer user_data)
{
	run_gh (GA_GH (github), cancellable, callback, user_data,
		"auth", "logout", "--hostname", GA_GH_HOST, "--user", login, NULL);
}

static gboolean
ga_gh_sign_out_finish (GaGithub *github,
		       GAsyncResult *result,
		       GError **error)
{
	return run_gh_finish_succeeded (GA_GH (github), result, error);
}

/* The sign-in. gh prints a code, which the person types at GitHub in a
 * browser, and waits for GitHub to say that they did. It is read as it
 * prints, so that the code can be shown, and ended when it takes too long. */

typedef enum {
	STOP_NONE,
	STOP_NO_CODE,
	STOP_EXPIRED
} Stop;

typedef struct {
	GSubprocess		*subprocess;
	GInputStream		*output;
	GCancellable		*reading;	/* cancelled to stop: by the caller, or by a timer */
	gulong			 cancel_id;
	GString			*text;
	GaGithubPromptFunc	 prompt;
	gpointer		 prompt_data;
	gboolean		 prompted;
	Stop			 stop;
	guint			 timer_id;
	guint			 kill_id;
	guint			 expiry_ms;
} SignIn;

static void
sign_in_free (SignIn *data)
{
	g_clear_handle_id (&data->timer_id, g_source_remove);
	g_clear_handle_id (&data->kill_id, g_source_remove);
	g_clear_object (&data->subprocess);
	g_clear_object (&data->output);
	g_clear_object (&data->reading);
	g_string_free (data->text, TRUE);
	g_free (data);
}

static gboolean
sign_in_timer_cb (gpointer user_data)
{
	SignIn *data = g_task_get_task_data (user_data);

	data->timer_id = 0;
	data->stop = data->prompted ? STOP_EXPIRED : STOP_NO_CODE;
	g_cancellable_cancel (data->reading);
	return G_SOURCE_REMOVE;
}

static gboolean
sign_in_kill_cb (gpointer user_data)
{
	SignIn *data = g_task_get_task_data (user_data);

	data->kill_id = 0;
	g_subprocess_force_exit (data->subprocess);
	return G_SOURCE_REMOVE;
}

static void
sign_in_cancelled_cb (GCancellable *cancellable,
		      gpointer user_data)
{
	g_cancellable_cancel (user_data);
}

static gboolean
mentions_expiry (const char *text)
{
	g_autofree char *lower = g_ascii_strdown (text, -1);

	return strstr (lower, "expired") != NULL || strstr (lower, "timed out") != NULL;
}

static void
sign_in_waited_cb (GObject *source,
		   GAsyncResult *res,
		   gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	SignIn *data = g_task_get_task_data (task);
	GCancellable *cancellable = g_task_get_cancellable (task);

	g_subprocess_wait_finish (data->subprocess, res, NULL);
	g_clear_handle_id (&data->timer_id, g_source_remove);
	g_clear_handle_id (&data->kill_id, g_source_remove);
	if (cancellable != NULL)
		g_cancellable_disconnect (cancellable, data->cancel_id);
	data->cancel_id = 0;

	if (g_cancellable_is_cancelled (cancellable)) {
		g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_CANCELLED, _("The sign-in was cancelled."));
	} else if (data->stop == STOP_NO_CODE) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_NO_CODE, _("GitHub gave no code to sign in with."));
	} else if (data->stop == STOP_EXPIRED) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_TIMED_OUT, _("The sign-in ran out of time."));
	} else if (g_subprocess_get_if_exited (data->subprocess) && g_subprocess_get_exit_status (data->subprocess) == 0) {
		g_task_return_boolean (task, TRUE);
	} else if (mentions_expiry (data->text->str)) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_TIMED_OUT, _("The sign-in ran out of time."));
	} else {
		g_autofree char *line = ga_run_last_line (data->text->str);

		g_task_return_new_error (task, GA_ERROR, GA_ERROR_FAILED, "%s",
					 *line != '\0' ? line : _("GitHub CLI could not sign in."));
	}
}

/* gh is ended, if it has not ended by itself, and waited for. */
static void
sign_in_end (GTask *task,
	     gboolean terminate)
{
	SignIn *data = g_task_get_task_data (task);

	if (terminate) {
		g_subprocess_send_signal (data->subprocess, SIGTERM);
		if (data->kill_id == 0)
			data->kill_id = g_timeout_add (KILL_MS, sign_in_kill_cb, task);
	}
	g_subprocess_wait_async (data->subprocess, NULL, sign_in_waited_cb, task);
}

static void sign_in_read (GTask *task);

static void
sign_in_read_cb (GObject *source,
		 GAsyncResult *res,
		 gpointer user_data)
{
	GTask *task = user_data;
	SignIn *data = g_task_get_task_data (task);
	g_autoptr(GBytes) bytes = g_input_stream_read_bytes_finish (G_INPUT_STREAM (source), res, NULL);
	g_autofree char *code = NULL;
	g_autofree char *uri = NULL;
	gsize size = 0;
	const char *chunk;

	if (bytes == NULL) {
		/* Stopped, by the caller or by a timer. */
		sign_in_end (task, TRUE);
		return;
	}
	chunk = g_bytes_get_data (bytes, &size);
	if (size == 0) {
		/* gh closed its output: it is ending. */
		sign_in_end (task, FALSE);
		return;
	}
	if (data->text->len + size <= MAX_OUTPUT) {
		g_autofree char *valid = g_utf8_make_valid (chunk, (gssize) size);

		g_string_append (data->text, valid);
	}
	if (!data->prompted && ga_gh_parse_login (data->text->str, &code, &uri)) {
		data->prompted = TRUE;
		g_clear_handle_id (&data->timer_id, g_source_remove);
		data->timer_id = g_timeout_add (data->expiry_ms, sign_in_timer_cb, task);
		/* Whoever asked may be gone once it has cancelled. */
		if (data->prompt != NULL && !g_cancellable_is_cancelled (g_task_get_cancellable (task)))
			data->prompt (code, uri, data->prompt_data);
	}
	sign_in_read (task);
}

static void
sign_in_read (GTask *task)
{
	SignIn *data = g_task_get_task_data (task);

	g_input_stream_read_bytes_async (data->output, 4096, G_PRIORITY_DEFAULT, data->reading, sign_in_read_cb, task);
}

/* Runs in gh before it starts, so only what a signal handler may call. gh
 * waits up to a quarter of an hour for GitHub: it must not outlive the app
 * when the app quits, or is killed, before it could end gh itself. */
static void
end_with_parent (gpointer user_data)
{
	prctl (PR_SET_PDEATHSIG, SIGTERM);
	/* The app ended before this was asked for. */
	if (getppid () != (pid_t) GPOINTER_TO_INT (user_data))
		_exit (1);
}

static void
ga_gh_sign_in_async (GaGithub *github,
		     GaGithubPromptFunc prompt,
		     gpointer prompt_data,
		     GCancellable *cancellable,
		     GAsyncReadyCallback callback,
		     gpointer user_data)
{
	GaGh *self = GA_GH (github);
	g_autoptr(GTask) task = g_task_new (self, cancellable, callback, user_data);
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autofree char *gh = NULL;
	GError *error = NULL;
	SignIn *data;

	if (g_task_return_error_if_cancelled (task))
		return;
	gh = find_gh (task);
	if (gh == NULL)
		return;

	data = g_new0 (SignIn, 1);
	data->text = g_string_new (NULL);
	data->prompt = prompt;
	data->prompt_data = prompt_data;
	data->expiry_ms = self->expiry_ms;
	data->reading = g_cancellable_new ();
	g_task_set_task_data (task, data, (GDestroyNotify) sign_in_free);

	/* gh prints the code where it would print an error. Both are read as
	 * one, in the order they come. */
	launcher = ga_run_launcher (G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE);
	g_subprocess_launcher_set_child_setup (launcher, end_with_parent, GINT_TO_POINTER ((int) getpid ()), NULL);
	data->subprocess = g_subprocess_launcher_spawn (launcher, &error, gh, "auth", "login",
							"--hostname", GA_GH_HOST,
							"--git-protocol", "https",
							"--web",
							/* The window has its own button to copy the code. */
							"--clipboard=false",
							/* Without the first GitHub refuses a push that changes a
							 * workflow, and without the second it does not tell the
							 * account's own email, to offer beside the noreply one. */
							"--scopes", "workflow,user:email",
							NULL);
	if (data->subprocess == NULL) {
		g_task_return_error (task, error);
		return;
	}
	data->output = g_object_ref (g_subprocess_get_stdout_pipe (data->subprocess));
	data->timer_id = g_timeout_add (self->code_ms, sign_in_timer_cb, task);
	if (cancellable != NULL)
		data->cancel_id = g_cancellable_connect (cancellable, G_CALLBACK (sign_in_cancelled_cb),
							 g_object_ref (data->reading), g_object_unref);
	sign_in_read (g_steal_pointer (&task));
}

static gboolean
ga_gh_sign_in_finish (GaGithub *github,
		      GAsyncResult *result,
		      GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, github), FALSE);
	return g_task_propagate_boolean (G_TASK (result), error);
}

static void
ga_gh_github_init (GaGithubInterface *iface)
{
	iface->sign_in_async = ga_gh_sign_in_async;
	iface->sign_in_finish = ga_gh_sign_in_finish;
	iface->setup_git_async = ga_gh_setup_git_async;
	iface->setup_git_finish = ga_gh_setup_git_finish;
	iface->get_version_async = ga_gh_get_version_async;
	iface->get_version_finish = ga_gh_get_version_finish;
	iface->get_accounts_async = ga_gh_get_accounts_async;
	iface->get_accounts_finish = ga_gh_get_accounts_finish;
	iface->switch_async = ga_gh_switch_async;
	iface->switch_finish = ga_gh_switch_finish;
	iface->get_user_async = ga_gh_get_user_async;
	iface->get_user_finish = ga_gh_get_user_finish;
	iface->sign_out_async = ga_gh_sign_out_async;
	iface->sign_out_finish = ga_gh_sign_out_finish;
}
