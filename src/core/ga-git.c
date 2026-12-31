/* SPDX-License-Identifier: MIT */

#include "ga-git.h"

#include <glib/gi18n.h>

#include "ga-error.h"
#include "ga-run.h"

#define HELPER_KEY "credential.https://github.com.helper"

/* git commands that run one after the other. The task gives their results,
 * a GPtrArray of GaRunResult, and stops at one that could not be run. */
typedef struct {
	GPtrArray *commands;	/* of GStrv */
	GPtrArray *results;
} Sequence;

static void
sequence_free (Sequence *sequence)
{
	g_ptr_array_unref (sequence->commands);
	g_ptr_array_unref (sequence->results);
	g_free (sequence);
}

static void sequence_next (GTask *task);

static void
sequence_ran_cb (GObject *source,
		 GAsyncResult *res,
		 gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	Sequence *sequence = g_task_get_task_data (task);
	GError *error = NULL;
	GaRunResult *result = ga_run_finish (res, &error);

	if (result == NULL) {
		g_task_return_error (task, error);
		return;
	}
	g_ptr_array_add (sequence->results, result);
	sequence_next (g_steal_pointer (&task));
}

static void
sequence_next (GTask *task)
{
	Sequence *sequence = g_task_get_task_data (task);

	if (sequence->results->len == sequence->commands->len) {
		g_task_return_pointer (task, g_ptr_array_ref (sequence->results), (GDestroyNotify) g_ptr_array_unref);
		g_object_unref (task);
		return;
	}
	ga_run_async (g_ptr_array_index (sequence->commands, sequence->results->len),
		      g_task_get_cancellable (task), sequence_ran_cb, task);
}

/* Starts the commands that were added with add_command (). */
static GTask *
sequence_new (GCancellable *cancellable,
	      GAsyncReadyCallback callback,
	      gpointer user_data)
{
	GTask *task = g_task_new (NULL, cancellable, callback, user_data);
	Sequence *sequence = g_new0 (Sequence, 1);

	sequence->commands = g_ptr_array_new_with_free_func ((GDestroyNotify) g_strfreev);
	sequence->results = g_ptr_array_new_with_free_func ((GDestroyNotify) ga_run_result_free);
	g_task_set_task_data (task, sequence, (GDestroyNotify) sequence_free);
	return task;
}

/* The arguments after "git config --global", up to a NULL. */
static void
add_command (GTask *task,
	     const char *git,
	     ...)
{
	Sequence *sequence = g_task_get_task_data (task);
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
	const char *arg;
	va_list args;

	g_strv_builder_add_many (builder, git, "config", "--global", NULL);
	va_start (args, git);
	while ((arg = va_arg (args, const char *)) != NULL)
		g_strv_builder_add (builder, arg);
	va_end (args);
	g_ptr_array_add (sequence->commands, g_strv_builder_end (builder));
}

/* Takes the task. FALSE, with the task ended, when git is not installed. */
static gboolean
sequence_start (GTask *task,
		char *git)
{
	if (git == NULL) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_GIT_MISSING, _("Git is not installed."));
		g_object_unref (task);
		return FALSE;
	}
	sequence_next (task);
	return TRUE;
}

static GPtrArray *
sequence_finish (GAsyncResult *result,
		 GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, NULL), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}

/* git ends with 1 when it has no such value, and with more when it failed. */
static gboolean
failed (GaRunResult *result,
	GError **error)
{
	g_autofree char *line = NULL;

	if (result->status == 0 || result->status == 1)
		return FALSE;
	line = ga_run_last_line (result->err);
	g_set_error_literal (error, GA_ERROR, GA_ERROR_FAILED, *line != '\0' ? line : _("git failed."));
	return TRUE;
}

/* What `git config --get` printed for a value: all but its line break. NULL
 * when git has none, or an empty one. */
static char *
value_of (GaRunResult *result)
{
	gsize length;

	if (result->status != 0)
		return NULL;
	length = strlen (result->out);
	if (length > 0 && result->out[length - 1] == '\n')
		length--;
	return length > 0 ? g_strndup (result->out, length) : NULL;
}

void
ga_git_get_identity_async (GCancellable *cancellable,
			   GAsyncReadyCallback callback,
			   gpointer user_data)
{
	GTask *task = sequence_new (cancellable, callback, user_data);
	g_autofree char *git = ga_run_find ("git");

	add_command (task, git != NULL ? git : "git", "--get", "user.name", NULL);
	add_command (task, git != NULL ? git : "git", "--get", "user.email", NULL);
	sequence_start (task, git);
}

GaIdentity *
ga_git_get_identity_finish (GAsyncResult *result,
			    GError **error)
{
	g_autoptr(GPtrArray) results = sequence_finish (result, error);
	GaIdentity *identity;

	if (results == NULL)
		return NULL;
	for (guint i = 0; i < results->len; i++)
		if (failed (g_ptr_array_index (results, i), error))
			return NULL;
	identity = g_new0 (GaIdentity, 1);
	identity->name = value_of (g_ptr_array_index (results, 0));
	identity->email = value_of (g_ptr_array_index (results, 1));
	return identity;
}

void
ga_git_set_identity_async (const char *name,
			   const char *email,
			   GCancellable *cancellable,
			   GAsyncReadyCallback callback,
			   gpointer user_data)
{
	GTask *task = sequence_new (cancellable, callback, user_data);
	g_autofree char *git = ga_run_find ("git");

	/* After "--" a value is a value, whatever it starts with. */
	if (name != NULL)
		add_command (task, git != NULL ? git : "git", "--", "user.name", name, NULL);
	if (email != NULL)
		add_command (task, git != NULL ? git : "git", "--", "user.email", email, NULL);
	sequence_start (task, git);
}

gboolean
ga_git_set_identity_finish (GAsyncResult *result,
			    GError **error)
{
	g_autoptr(GPtrArray) results = sequence_finish (result, error);

	if (results == NULL)
		return FALSE;
	for (guint i = 0; i < results->len; i++) {
		GaRunResult *ran = g_ptr_array_index (results, i);

		if (ran->status != 0) {
			g_autofree char *line = ga_run_last_line (ran->err);

			g_set_error_literal (error, GA_ERROR, GA_ERROR_FAILED, *line != '\0' ? line : _("git failed."));
			return FALSE;
		}
	}
	return TRUE;
}

/* On the task of a put: which of its commands take a value out. */
#define PUT_UNSETS_KEY "ga-git-put-unsets"

void
ga_git_put_identity_async (const GaIdentity *identity,
			   GCancellable *cancellable,
			   GAsyncReadyCallback callback,
			   gpointer user_data)
{
	GTask *task = sequence_new (cancellable, callback, user_data);
	g_autofree char *git = ga_run_find ("git");
	const char *program = git != NULL ? git : "git";

	guint unsets = 0;

	g_return_if_fail (identity != NULL);

	/* One value in the place of all there are: a file can have a key
	 * twice, and git then refuses to set one over them. */
	if (identity->name != NULL)
		add_command (task, program, "--replace-all", "--", "user.name", identity->name, NULL);
	else
		add_command (task, program, "--unset-all", "user.name", NULL);
	if (identity->email != NULL)
		add_command (task, program, "--replace-all", "--", "user.email", identity->email, NULL);
	else
		add_command (task, program, "--unset-all", "user.email", NULL);
	if (identity->name == NULL)
		unsets |= 1u << 0;
	if (identity->email == NULL)
		unsets |= 1u << 1;
	g_object_set_data (G_OBJECT (task), PUT_UNSETS_KEY, GUINT_TO_POINTER (unsets));
	sequence_start (task, git);
}

gboolean
ga_git_put_identity_finish (GAsyncResult *result,
			    GError **error)
{
	guint unsets = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (result), PUT_UNSETS_KEY));
	g_autoptr(GPtrArray) results = sequence_finish (result, error);

	if (results == NULL)
		return FALSE;
	for (guint i = 0; i < results->len; i++) {
		GaRunResult *ran = g_ptr_array_index (results, i);
		/* git ends with 5 when it is to take out what it does not have,
		 * which is no failure. From a value it was to set, 5 is one. */
		gboolean nothing_to_unset = ran->status == 5 && (unsets & (1u << i)) != 0;

		if (ran->status != 0 && !nothing_to_unset) {
			g_autofree char *line = ga_run_last_line (ran->err);

			g_set_error_literal (error, GA_ERROR, GA_ERROR_FAILED, *line != '\0' ? line : _("git failed."));
			return FALSE;
		}
	}
	return TRUE;
}

void
ga_git_uses_gh_async (GCancellable *cancellable,
		      GAsyncReadyCallback callback,
		      gpointer user_data)
{
	GTask *task = sequence_new (cancellable, callback, user_data);
	g_autofree char *git = ga_run_find ("git");

	add_command (task, git != NULL ? git : "git", "--get-all", HELPER_KEY, NULL);
	sequence_start (task, git);
}

gboolean
ga_git_uses_gh_finish (GAsyncResult *result,
		       gboolean *uses,
		       GError **error)
{
	g_autoptr(GPtrArray) results = sequence_finish (result, error);
	GaRunResult *ran;

	*uses = FALSE;
	if (results == NULL)
		return FALSE;
	ran = g_ptr_array_index (results, 0);
	if (failed (ran, error))
		return FALSE;
	*uses = ran->status == 0 && strstr (ran->out, "gh auth git-credential") != NULL;
	return TRUE;
}

static void
version_ran_cb (GObject *source,
		GAsyncResult *res,
		gpointer user_data)
{
	g_autoptr(GTask) task = user_data;
	GError *error = NULL;
	GaRunResult *result = ga_run_finish (res, &error);
	char *version;

	if (result == NULL) {
		g_task_return_error (task, error);
		return;
	}
	version = result->status == 0 ? ga_run_parse_version (result->out) : NULL;
	ga_run_result_free (result);
	if (version == NULL)
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_FAILED, _("git did not say its version."));
	else
		g_task_return_pointer (task, version, g_free);
}

void
ga_git_get_version_async (GCancellable *cancellable,
			  GAsyncReadyCallback callback,
			  gpointer user_data)
{
	g_autoptr(GTask) task = g_task_new (NULL, cancellable, callback, user_data);
	g_autofree char *git = ga_run_find ("git");
	const char *argv[] = { git, "--version", NULL };

	g_task_set_source_tag (task, ga_git_get_version_async);
	if (git == NULL) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_GIT_MISSING, _("Git is not installed."));
		return;
	}
	ga_run_async (argv, cancellable, version_ran_cb, g_steal_pointer (&task));
}

char *
ga_git_get_version_finish (GAsyncResult *result,
			   GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, NULL), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}
