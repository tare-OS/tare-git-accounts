/* SPDX-License-Identifier: MIT */

#include "ga-run.h"

void
ga_run_result_free (GaRunResult *result)
{
	if (result == NULL)
		return;
	g_free (result->out);
	g_free (result->err);
	g_free (result);
}

char *
ga_run_find (const char *program)
{
	return g_find_program_in_path (program);
}

GSubprocessLauncher *
ga_run_launcher (GSubprocessFlags flags)
{
	GSubprocessLauncher *launcher = g_subprocess_launcher_new (flags);

	g_subprocess_launcher_setenv (launcher, "NO_COLOR", "1", TRUE);
	g_subprocess_launcher_setenv (launcher, "GH_PROMPT_DISABLED", "1", TRUE);
	g_subprocess_launcher_setenv (launcher, "GH_NO_UPDATE_NOTIFIER", "1", TRUE);
	g_subprocess_launcher_setenv (launcher, "GIT_TERMINAL_PROMPT", "0", TRUE);
	return launcher;
}

static char *
bytes_to_text (GBytes *bytes)
{
	gsize size = 0;
	const char *data;

	if (bytes == NULL)
		return g_strdup ("");
	data = g_bytes_get_data (bytes, &size);
	return g_utf8_make_valid (data != NULL ? data : "", (gssize) size);
}

static void
communicate_cb (GObject *source,
		GAsyncResult *res,
		gpointer user_data)
{
	GSubprocess *subprocess = G_SUBPROCESS (source);
	g_autoptr(GTask) task = user_data;
	g_autoptr(GBytes) out = NULL;
	g_autoptr(GBytes) err = NULL;
	GError *error = NULL;
	GaRunResult *result;

	if (!g_subprocess_communicate_finish (subprocess, res, &out, &err, &error)) {
		/* Cancelled, most likely: the program is not left running. */
		g_subprocess_force_exit (subprocess);
		g_task_return_error (task, error);
		return;
	}

	result = g_new0 (GaRunResult, 1);
	result->status = g_subprocess_get_if_exited (subprocess) ? g_subprocess_get_exit_status (subprocess) : -1;
	result->out = bytes_to_text (out);
	result->err = bytes_to_text (err);
	g_task_return_pointer (task, result, (GDestroyNotify) ga_run_result_free);
}

void
ga_run_async (const char *const *argv,
	      GCancellable *cancellable,
	      GAsyncReadyCallback callback,
	      gpointer user_data)
{
	g_autoptr(GTask) task = g_task_new (NULL, cancellable, callback, user_data);
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess) subprocess = NULL;
	GError *error = NULL;

	g_task_set_source_tag (task, ga_run_async);
	launcher = ga_run_launcher (G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
	subprocess = g_subprocess_launcher_spawnv (launcher, argv, &error);
	if (subprocess == NULL) {
		g_task_return_error (task, error);
		return;
	}
	g_subprocess_communicate_async (subprocess, NULL, cancellable, communicate_cb, g_steal_pointer (&task));
}

GaRunResult *
ga_run_finish (GAsyncResult *result,
	       GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, NULL), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}

char *
ga_run_last_line (const char *text)
{
	g_auto(GStrv) lines = NULL;

	if (text == NULL)
		return g_strdup ("");
	lines = g_strsplit (text, "\n", -1);
	for (int i = (int) g_strv_length (lines) - 1; i >= 0; i--) {
		g_strstrip (lines[i]);
		if (*lines[i] != '\0')
			return g_strdup (lines[i]);
	}
	return g_strdup ("");
}

char *
ga_run_parse_version (const char *text)
{
	static const char word[] = "version";
	const char *at = text;

	if (text == NULL)
		return NULL;
	while ((at = strstr (at, word)) != NULL) {
		gboolean whole = at == text || g_ascii_isspace (at[-1]);
		const char *start = at + strlen (word);
		gsize length = 0;

		at = start;
		if (!whole || (*start != ' ' && *start != '\t'))
			continue;
		while (*start == ' ' || *start == '\t')
			start++;
		if (!g_ascii_isdigit (*start))
			continue;
		while (g_ascii_isalnum (start[length]) ||
		       (start[length] != '\0' && strchr (".-+~_", start[length]) != NULL))
			length++;
		/* A whole word, and no longer than a version is: it is shown
		 * to the person. */
		if (length > 40 || (start[length] != '\0' && !g_ascii_isspace (start[length])))
			continue;
		return g_strndup (start, length);
	}
	return NULL;
}
