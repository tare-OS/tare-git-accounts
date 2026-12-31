/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

/* A home that a test owns: its own HOME, settings folders and PATH, so that
 * git and gh, the stand-in one, see nothing of whoever runs the tests. */
typedef struct {
	char *dir;	/* everything below is in it */
	char *home;
	char *bin;	/* all of PATH */
	char *fake;	/* what the stand-in gh reads and writes: GA_FAKE_DIR */
} GaTestHome;

GaTestHome	*ga_test_home_new	(gboolean	 with_git,
					 gboolean	 with_gh);
void		 ga_test_home_free	(GaTestHome	*home);

/* A file of the stand-in gh. NULL content removes it. */
void		 ga_test_set_fake	(GaTestHome	*home,
					 const char	*name,
					 const char	*content);
/* Its content, or NULL when it is not there. */
char		*ga_test_get_fake	(GaTestHome	*home,
					 const char	*name);

/* What `git config --global --get KEY` prints, without the line break, or
 * NULL when git has no such value. */
char		*ga_test_git_get	(const char	*key);
/* Every value of a key, one a line; "" when git has none. */
char		*ga_test_git_get_all	(const char	*key);
void		 ga_test_git_set	(const char	*key,
					 const char	*value);
/* Runs `git -C FOLDER` with the arguments, up to a NULL: it has to go well. */
void		 ga_test_git_in		(const char	*folder,
					 ...) G_GNUC_NULL_TERMINATED;

/* Runs the main loop until done () says so, for max_ms at most. */
gboolean	 ga_test_wait		(gboolean      (*done) (gpointer data),
					 gpointer	 data,
					 guint		 max_ms);

/* For an _async call: give ga_test_async_cb and the address of a NULL
 * GAsyncResult *, then wait for it. */
void		 ga_test_async_cb	(GObject	*source,
					 GAsyncResult	*result,
					 gpointer	 slot);
GAsyncResult	*ga_test_wait_result	(GAsyncResult  **slot);

/* Whether a process is still there. */
gboolean	 ga_test_pid_alive	(const char	*pid_text);

/* A session bus that a test owns, with two connections to it: the app's, and
 * one for what the app talks to, the top bar. */
typedef struct {
	GTestDBus	*daemon;
	GDBusConnection	*app;
	GDBusConnection	*bar;
} GaTestBus;

GaTestBus	*ga_test_bus_new	(void);
void		 ga_test_bus_free	(GaTestBus	*bus);

/* Calls a method and runs the main loop until its answer. A synchronous call
 * would wait for ever: the object that is called is served by this same loop. */
GVariant	*ga_test_bus_call	(GDBusConnection *from,
					 const char	*name,
					 const char	*path,
					 const char	*interface,
					 const char	*method,
					 GVariant	*parameters,
					 GError	       **error);

/* Runs the main loop until what both connections had sent is answered and
 * handled: after it, what has not happened is not going to. */
void		 ga_test_bus_settle	(GaTestBus	*bus);
