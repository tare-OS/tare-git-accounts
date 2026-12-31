/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

/* What a program that ran to its end left. */
typedef struct {
	int	 status;	/* its exit status, or -1 when a signal ended it */
	char	*out;		/* always valid UTF-8 */
	char	*err;
} GaRunResult;

void		 ga_run_result_free	(GaRunResult		*result);

/* The full path of a program of PATH, or NULL when it is not installed. */
char		*ga_run_find		(const char		*program);

/* How git and gh are started: with the caller's environment, so that they
 * find the home folder and the keyring, but told not to ask at a terminal,
 * not to colour what they print and not to look for updates. Standard input
 * is /dev/null. */
GSubprocessLauncher *ga_run_launcher	(GSubprocessFlags	 flags);

/* Runs a program and keeps what it prints. Cancelling ends the program. */
void		 ga_run_async		(const char *const	*argv,
					 GCancellable		*cancellable,
					 GAsyncReadyCallback	 callback,
					 gpointer		 user_data);
/* NULL only when the program was not run to its end: it could not be
 * started, or was cancelled. A program that failed is a result. */
GaRunResult	*ga_run_finish		(GAsyncResult		*result,
					 GError		       **error);

/* The last line of a program's output that is not blank, trimmed: what it
 * said went wrong. "" when there is none. */
char		*ga_run_last_line	(const char		*text);

/* The version in what a program printed for --version: the word after the
 * word "version" that starts with a digit, as in "git version 2.53.0" and
 * "gh version 2.108.0 (2026-12-16)". NULL when there is none. */
char		*ga_run_parse_version	(const char		*text);
