/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-avatars.h"

#include <glib/gstdio.h>
#include <libsoup/soup.h>

#include "ga-gh-parse.h"

#define MAX_BYTES (1024 * 1024)
#define FRESH_SECONDS (7 * 24 * 60 * 60)
#define RETRY_SECONDS 60
#define TIMEOUT_SECONDS 15
#define LOGIN_KEY "ga-avatars-login"

static SoupSession *session;
static GHashTable *textures;	/* login → GdkTexture */
static GHashTable *waiting;	/* login → GPtrArray of GWeakRef, the avatars an answer is for */
static GHashTable *failed;	/* login → when, in seconds of the monotonic clock */

static void
weak_free (gpointer data)
{
	GWeakRef *weak = data;

	g_weak_ref_clear (weak);
	g_free (weak);
}

static void
ensure_tables (void)
{
	if (textures != NULL)
		return;
	textures = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	waiting = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_ptr_array_unref);
	failed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
}

static char *
cache_dir (void)
{
	return g_build_filename (g_get_user_cache_dir (), "tare-git-accounts", "avatars", NULL);
}

/* The login is one that ga_gh_avatar_uri () took: it can name a file. */
static char *
cache_path (const char *login)
{
	g_autofree char *dir = cache_dir ();

	return g_build_filename (dir, login, NULL);
}

static GdkTexture *
texture_from (GBytes *bytes)
{
	if (g_bytes_get_size (bytes) == 0 || g_bytes_get_size (bytes) > MAX_BYTES)
		return NULL;
	return gdk_texture_new_from_bytes (bytes, NULL);
}

/* The picture that was kept, and whether it is time to ask again. */
static GdkTexture *
load_kept (const char *login,
	   gboolean *stale)
{
	g_autofree char *path = cache_path (login);
	g_autoptr(GBytes) bytes = NULL;
	char *contents = NULL;
	gsize length = 0;
	GStatBuf info;

	*stale = TRUE;
	if (g_stat (path, &info) != 0 || info.st_size > MAX_BYTES)
		return NULL;
	if (!g_file_get_contents (path, &contents, &length, NULL))
		return NULL;
	bytes = g_bytes_new_take (contents, length);
	*stale = info.st_mtime + FRESH_SECONDS < g_get_real_time () / G_USEC_PER_SEC;
	return texture_from (bytes);
}

static void
keep (const char *login,
      GBytes *bytes)
{
	g_autofree char *dir = cache_dir ();
	g_autofree char *path = cache_path (login);
	gsize length = 0;
	const char *contents = g_bytes_get_data (bytes, &length);

	/* Not kept, then: it is asked for again the next time. */
	if (g_mkdir_with_parents (dir, 0700) == 0)
		g_file_set_contents (path, contents, (gssize) length, NULL);
}

static void
put (AdwAvatar *avatar,
     const char *login,
     GdkTexture *texture)
{
	/* The avatar can show another account by now. */
	if (g_strcmp0 (g_object_get_data (G_OBJECT (avatar), LOGIN_KEY), login) == 0)
		adw_avatar_set_custom_image (avatar, GDK_PAINTABLE (texture));
}

static void
fetched_cb (GObject *source,
	    GAsyncResult *result,
	    gpointer data)
{
	g_autofree char *login = data;
	SoupMessage *message = soup_session_get_async_result_message (SOUP_SESSION (source), result);
	g_autoptr(GBytes) bytes = soup_session_send_and_read_finish (SOUP_SESSION (source), result, NULL);
	g_autoptr(GdkTexture) texture = NULL;
	g_autoptr(GPtrArray) avatars = NULL;
	gpointer key = NULL;
	gpointer value = NULL;

	if (g_hash_table_steal_extended (waiting, login, &key, &value)) {
		g_free (key);
		avatars = value;
	}
	if (bytes != NULL && message != NULL && soup_message_get_status (message) == SOUP_STATUS_OK)
		texture = texture_from (bytes);
	if (texture == NULL) {
		/* No network, or no such account: the initials stay. */
		g_hash_table_insert (failed, g_strdup (login),
				     GINT_TO_POINTER ((int) (g_get_monotonic_time () / G_USEC_PER_SEC)));
		return;
	}
	keep (login, bytes);
	g_hash_table_insert (textures, g_strdup (login), g_object_ref (texture));
	for (guint i = 0; avatars != NULL && i < avatars->len; i++) {
		g_autoptr(AdwAvatar) avatar = g_weak_ref_get (g_ptr_array_index (avatars, i));

		if (avatar != NULL)
			put (avatar, login, texture);
	}
}

static gboolean
failed_lately (const char *login)
{
	gpointer when = NULL;

	if (!g_hash_table_lookup_extended (failed, login, NULL, &when))
		return FALSE;
	return g_get_monotonic_time () / G_USEC_PER_SEC - GPOINTER_TO_INT (when) < RETRY_SECONDS;
}

static void
fetch (AdwAvatar *avatar,
       const char *login,
       const char *uri)
{
	GPtrArray *avatars = g_hash_table_lookup (waiting, login);
	GWeakRef *weak = g_new0 (GWeakRef, 1);
	g_autoptr(SoupMessage) message = NULL;

	g_weak_ref_init (weak, avatar);
	if (avatars != NULL) {
		/* Already asked for: one answer serves them all. */
		g_ptr_array_add (avatars, weak);
		return;
	}
	message = soup_message_new (SOUP_METHOD_GET, uri);
	if (message == NULL) {
		weak_free (weak);
		return;
	}
	avatars = g_ptr_array_new_with_free_func (weak_free);
	g_ptr_array_add (avatars, weak);
	g_hash_table_insert (waiting, g_strdup (login), avatars);
	if (session == NULL)
		session = soup_session_new_with_options ("timeout", TIMEOUT_SECONDS,
							 "user-agent", "tare-git-accounts/" VERSION,
							 NULL);
	soup_session_send_and_read_async (session, message, G_PRIORITY_LOW, NULL, fetched_cb, g_strdup (login));
}

void
ga_avatars_show (AdwAvatar *avatar,
		 const char *login)
{
	g_autofree char *uri = ga_gh_avatar_uri (login);
	GdkTexture *texture = NULL;
	gboolean stale = FALSE;

	g_return_if_fail (ADW_IS_AVATAR (avatar));

	adw_avatar_set_text (avatar, login);
	g_object_set_data_full (G_OBJECT (avatar), LOGIN_KEY, g_strdup (login), g_free);
	if (uri == NULL) {
		adw_avatar_set_custom_image (avatar, NULL);
		return;
	}

	ensure_tables ();
	texture = g_hash_table_lookup (textures, login);
	if (texture == NULL) {
		texture = load_kept (login, &stale);
		if (texture != NULL)
			g_hash_table_insert (textures, g_strdup (login), texture);
		else
			stale = TRUE;
	}
	adw_avatar_set_custom_image (avatar, GDK_PAINTABLE (texture));
	if (!stale || g_getenv ("GIT_ACCOUNTS_OFFLINE") != NULL || failed_lately (login))
		return;
	fetch (avatar, login, uri);
}
