/* SPDX-License-Identifier: MIT */

#include "ga-repository.h"

#include <glib/gi18n.h>

#include "ga-error.h"
#include "ga-run.h"

void
ga_repository_free (GaRepository *repository)
{
	if (repository == NULL)
		return;
	g_free (repository->folder);
	g_free (repository->name);
	g_free (repository->name_origin);
	g_free (repository->email);
	g_free (repository->email_origin);
	g_free (repository->remote);
	g_free (repository);
}

/* The address. */

static gboolean
is_one_of (const char *text,
	   gsize length,
	   const char *const *words)
{
	for (gsize i = 0; words[i] != NULL; i++) {
		if (strlen (words[i]) == length && g_ascii_strncasecmp (text, words[i], length) == 0)
			return TRUE;
	}
	return FALSE;
}

/* The host of "host", "host:port" and "[address]:port". */
static void
host_of (const char *text,
	 gsize length,
	 const char **host,
	 gsize *host_length)
{
	const char *end;

	if (length > 0 && *text == '[') {
		end = memchr (text, ']', length);
		*host = text + 1;
		*host_length = end != NULL ? (gsize) (end - text - 1) : length - 1;
		return;
	}
	end = memchr (text, ':', length);
	*host = text;
	*host_length = end != NULL ? (gsize) (end - text) : length;
}

static gboolean
all_digits (const char *text,
	    gsize length)
{
	for (gsize i = 0; i < length; i++) {
		if (!g_ascii_isdigit (text[i]))
			return FALSE;
	}
	return TRUE;
}

char *
ga_repository_clean_remote (const char *address,
			    GaRemoteKind *kind,
			    gboolean *has_account)
{
	static const char *const web[] = { "http", "https", NULL };
	static const char *const ssh[] = { "ssh", "git+ssh", "ssh+git", NULL };
	static const char *const github[] = { "github.com", NULL };
	static const char *const github_ssh[] = { "github.com", "ssh.github.com", NULL };
	g_autofree char *text = NULL;
	const char *scheme_end;
	const char *colon;
	const char *start;
	const char *slash;
	const char *at;
	const char *host;
	gsize host_length;

	*kind = GA_REMOTE_NONE;
	*has_account = FALSE;
	if (address == NULL)
		return NULL;
	text = g_strstrip (g_strdup (address));
	if (*text == '\0')
		return NULL;
	/* One line of what can be read: nothing else is an address, and what
	 * has more could be shown as something it is not. */
	for (const char *p = text; *p != '\0'; p++) {
		if (g_ascii_iscntrl (*p))
			return NULL;
	}
	*kind = GA_REMOTE_OTHER;

	scheme_end = strstr (text, "://");
	if (scheme_end != NULL && scheme_end > text) {
		gsize scheme_length = (gsize) (scheme_end - text);
		const char *authority = scheme_end + 3;
		const char *path = strchr (authority, '/');
		gsize authority_length = path != NULL ? (gsize) (path - authority) : strlen (authority);
		const char *secret = NULL;
		const char *host_port;
		gsize host_port_length;
		gboolean is_web = is_one_of (text, scheme_length, web);
		GString *clean;

		at = g_strrstr_len (authority, (gssize) authority_length, "@");
		if (at == NULL && *authority != '[') {
			/* "NAME:PASSWORD" where a host and its port would be: a
			 * password with a slash in it, or an address that lost a
			 * character. git cannot use it, and it is not shown: the
			 * rest of it is the host when an "@" follows, and else
			 * the password alone goes. An address in brackets has
			 * colons of its own. */
			const char *port = memchr (authority, ':', authority_length);

			if (port != NULL && !all_digits (port + 1, authority_length - (gsize) (port + 1 - authority))) {
				at = strrchr (authority, '@');
				if (at == NULL)
					secret = port;
			}
		}
		if (secret != NULL) {
			clean = g_string_new_len (text, secret - text);
			g_string_append (clean, path != NULL ? path : "");
			return g_string_free (clean, FALSE);
		}
		host_port = at != NULL ? at + 1 : authority;
		path = strchr (host_port, '/');
		host_port_length = path != NULL ? (gsize) (path - host_port) : strlen (host_port);

		host_of (host_port, host_port_length, &host, &host_length);
		if (is_web && is_one_of (host, host_length, github))
			*kind = GA_REMOTE_GITHUB_HTTPS;
		else if (is_one_of (text, scheme_length, ssh) && is_one_of (host, host_length, github_ssh))
			*kind = GA_REMOTE_GITHUB_SSH;
		if (at == NULL)
			return g_steal_pointer (&text);

		/* An address of the web loses its name and its password: there
		 * the name can be a token too. Another loses its password. */
		clean = g_string_new_len (text, (gssize) scheme_length + 3);
		if (is_web) {
			*has_account = TRUE;
		} else {
			const char *password = memchr (authority, ':', (gsize) (at - authority));

			g_string_append_len (clean, authority, password != NULL ? password - authority : at - authority);
			g_string_append_c (clean, '@');
		}
		g_string_append (clean, host_port);
		return g_string_free (clean, FALSE);
	}

	/* No scheme. "NAME:PASSWORD@" before the first slash is an address of
	 * the web that lost its scheme, or a token put where scp has a name:
	 * all of it goes, since either part can be the token. */
	start = text;
	slash = strchr (text, '/');
	at = g_strrstr_len (text, slash != NULL ? slash - text : -1, "@");
	if (at != NULL && memchr (text, ':', (gsize) (at - text)) != NULL)
		start = at + 1;

	/* "git@github.com:owner/name", as scp has it: a colon before any slash. */
	colon = strchr (start, ':');
	if (colon != NULL && colon > start && memchr (start, '/', (gsize) (colon - start)) == NULL) {
		const char *user = g_strrstr_len (start, colon - start, "@");

		host = user != NULL ? user + 1 : start;
		host_length = (gsize) (colon - host);
		if (is_one_of (host, host_length, github_ssh))
			*kind = GA_REMOTE_GITHUB_SSH;
	}
	return g_strdup (start);
}

/* The check: one git after the other. */

typedef enum {
	STEP_REPOSITORY,
	STEP_NAME,
	STEP_EMAIL,
	STEP_REMOTES,
	STEP_ADDRESS
} Step;

typedef struct {
	GaRepository *repository;
	char	     *git;
	Step	      step;
	char	     *remote_name;
} Check;

static void
check_free (Check *check)
{
	ga_repository_free (check->repository);
	g_free (check->git);
	g_free (check->remote_name);
	g_free (check);
}

static void check_run (GTask *task);

static void
check_done (GTask *task)
{
	Check *check = g_task_get_task_data (task);

	g_task_return_pointer (task, g_steal_pointer (&check->repository), (GDestroyNotify) ga_repository_free);
	g_object_unref (task);
}

/* What `git config --show-scope --show-origin --get` printed: the scope, the
 * origin and the value, with a tab between them. */
static void
take_value (GaRunResult *ran,
	    char **value,
	    char **origin,
	    gboolean *local)
{
	g_auto(GStrv) parts = NULL;
	gsize length;

	if (ran->status != 0)
		return;
	parts = g_strsplit (ran->out, "\t", 3);
	if (g_strv_length (parts) != 3)
		return;
	length = strlen (parts[2]);
	if (length > 0 && parts[2][length - 1] == '\n')
		parts[2][length - 1] = '\0';
	if (*parts[2] == '\0')
		return;
	*value = g_strdup (parts[2]);
	*local = g_str_equal (parts[0], "local") || g_str_equal (parts[0], "worktree");
	if (!*local)
		*origin = g_strdup (g_str_has_prefix (parts[1], "file:") ? parts[1] + strlen ("file:") : parts[1]);
}

static void
check_ran_cb (GObject *source,
	      GAsyncResult *res,
	      gpointer user_data)
{
	GTask *task = user_data;
	Check *check = g_task_get_task_data (task);
	GaRepository *repository = check->repository;
	GError *error = NULL;
	GaRunResult *ran = ga_run_finish (res, &error);

	if (ran == NULL) {
		g_task_return_error (task, error);
		g_object_unref (task);
		return;
	}
	switch (check->step) {
	case STEP_REPOSITORY:
		repository->is_repository = ran->status == 0;
		break;
	case STEP_NAME:
		take_value (ran, &repository->name, &repository->name_origin, &repository->name_local);
		break;
	case STEP_EMAIL:
		take_value (ran, &repository->email, &repository->email_origin, &repository->email_local);
		break;
	case STEP_REMOTES:
		if (ran->status == 0) {
			g_auto(GStrv) names = g_strsplit (ran->out, "\n", -1);

			/* "origin" is the one git itself takes when none is named. */
			for (gsize i = 0; names[i] != NULL && *names[i] != '\0'; i++) {
				if (check->remote_name == NULL || g_str_equal (names[i], "origin")) {
					g_free (check->remote_name);
					check->remote_name = g_strdup (names[i]);
				}
			}
		}
		break;
	case STEP_ADDRESS:
		if (ran->status == 0) {
			/* A remote can have several; the first is as good as any. */
			g_auto(GStrv) lines = g_strsplit (ran->out, "\n", 2);

			repository->remote = ga_repository_clean_remote (lines[0], &repository->remote_kind,
									 &repository->remote_has_account);
		}
		break;
	default:
		g_assert_not_reached ();
	}
	ga_run_result_free (ran);

	if (!repository->is_repository || check->step == STEP_ADDRESS ||
	    (check->step == STEP_REMOTES && check->remote_name == NULL)) {
		check_done (task);
		return;
	}
	check->step++;
	check_run (task);
}

static void
check_run (GTask *task)
{
	Check *check = g_task_get_task_data (task);
	const char *folder = check->repository->folder;
	const char *argv[10] = { check->git, "-C", folder, NULL };
	gsize n = 3;

	switch (check->step) {
	case STEP_REPOSITORY:
		argv[n++] = "rev-parse";
		argv[n++] = "--git-dir";
		break;
	case STEP_NAME:
	case STEP_EMAIL:
		argv[n++] = "config";
		argv[n++] = "--show-scope";
		argv[n++] = "--show-origin";
		argv[n++] = "--get";
		argv[n++] = check->step == STEP_NAME ? "user.name" : "user.email";
		break;
	case STEP_REMOTES:
		argv[n++] = "remote";
		break;
	case STEP_ADDRESS:
		argv[n++] = "remote";
		argv[n++] = "get-url";
		argv[n++] = "--push";
		argv[n++] = "--";
		argv[n++] = check->remote_name;
		break;
	default:
		g_assert_not_reached ();
	}
	argv[n] = NULL;
	ga_run_async (argv, g_task_get_cancellable (task), check_ran_cb, task);
}

void
ga_repository_check_async (const char *folder,
			   GCancellable *cancellable,
			   GAsyncReadyCallback callback,
			   gpointer user_data)
{
	GTask *task;
	Check *check;

	g_return_if_fail (folder != NULL);

	task = g_task_new (NULL, cancellable, callback, user_data);
	check = g_new0 (Check, 1);
	check->repository = g_new0 (GaRepository, 1);
	check->repository->folder = g_strdup (folder);
	check->git = ga_run_find ("git");
	g_task_set_task_data (task, check, (GDestroyNotify) check_free);
	if (check->git == NULL) {
		g_task_return_new_error (task, GA_ERROR, GA_ERROR_GIT_MISSING, _("Git is not installed."));
		g_object_unref (task);
		return;
	}
	check_run (task);
}

GaRepository *
ga_repository_check_finish (GAsyncResult *result,
			    GError **error)
{
	g_return_val_if_fail (g_task_is_valid (result, NULL), NULL);
	return g_task_propagate_pointer (G_TASK (result), error);
}
