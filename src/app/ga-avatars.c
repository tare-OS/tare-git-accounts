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
static GHashTable *kept_at;	/* login → gint64, when its picture was fetched, in seconds */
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
	kept_at = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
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

static gint64
now (void)
{
	return g_get_real_time () / G_USEC_PER_SEC;
}

static void
remember (const char *login,
	  GdkTexture *texture,
	  gint64 at)
{
	gint64 *when = g_new (gint64, 1);

	*when = at;
	g_hash_table_insert (textures, g_strdup (login), g_object_ref (texture));
	g_hash_table_insert (kept_at, g_strdup (login), when);
}

/* A picture is asked for again a week after it was fetched, whether it was
 * read from the file in this run or has been in memory since. */
static gboolean
is_stale (const char *login)
{
	gint64 *when = g_hash_table_lookup (kept_at, login);

	return when == NULL || *when + FRESH_SECONDS < now ();
}

/* The picture that was kept, and when it was fetched. */
static GdkTexture *
load_kept (const char *login,
	   gint64 *at)
{
	g_autofree char *path = cache_path (login);
	g_autoptr(GBytes) bytes = NULL;
	char *contents = NULL;
	gsize length = 0;
	GStatBuf info;

	if (g_stat (path, &info) != 0 || info.st_size > MAX_BYTES)
		return NULL;
	if (!g_file_get_contents (path, &contents, &length, NULL))
		return NULL;
	bytes = g_bytes_new_take (contents, length);
	*at = info.st_mtime;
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

typedef struct {
	char		*login;
	GInputStream	*body;
	guint8		*buffer;
} Fetch;

static void
fetch_free (Fetch *fetch)
{
	g_free (fetch->login);
	g_clear_object (&fetch->body);
	g_free (fetch->buffer);
	g_free (fetch);
}

/* The end of a request. BYTES is the picture, or NULL when there is none. */
static void
fetched (const char *login,
	 GBytes *bytes)
{
	g_autoptr(GdkTexture) texture = NULL;
	g_autoptr(GPtrArray) avatars = NULL;
	gpointer key = NULL;
	gpointer value = NULL;

	/* Nobody waits for it any more: the pictures were forgotten. */
	if (!g_hash_table_steal_extended (waiting, login, &key, &value))
		return;
	g_free (key);
	avatars = value;
	if (bytes != NULL)
		texture = texture_from (bytes);
	if (texture == NULL) {
		/* No network, or no such account: what is shown stays. */
		g_hash_table_insert (failed, g_strdup (login),
				     GINT_TO_POINTER ((int) (g_get_monotonic_time () / G_USEC_PER_SEC)));
		return;
	}
	keep (login, bytes);
	remember (login, texture, now ());
	for (guint i = 0; i < avatars->len; i++) {
		g_autoptr(AdwAvatar) avatar = g_weak_ref_get (g_ptr_array_index (avatars, i));

		if (avatar != NULL)
			put (avatar, login, texture);
	}
}

static void
read_cb (GObject *source,
	 GAsyncResult *result,
	 gpointer data)
{
	Fetch *fetch = data;
	g_autoptr(GBytes) bytes = NULL;
	gsize length = 0;

	/* One byte more than a picture can have was asked for: a body that
	 * fills it is too big, and the rest of it is not read. */
	if (g_input_stream_read_all_finish (G_INPUT_STREAM (source), result, &length, NULL) &&
	    length > 0 && length <= MAX_BYTES)
		bytes = g_bytes_new_take (g_steal_pointer (&fetch->buffer), length);
	fetched (fetch->login, bytes);
	fetch_free (fetch);
}

static void
sent_cb (GObject *source,
	 GAsyncResult *result,
	 gpointer data)
{
	Fetch *fetch = data;
	SoupMessage *message = soup_session_get_async_result_message (SOUP_SESSION (source), result);

	fetch->body = soup_session_send_finish (SOUP_SESSION (source), result, NULL);
	if (fetch->body == NULL || message == NULL || soup_message_get_status (message) != SOUP_STATUS_OK) {
		fetched (fetch->login, NULL);
		fetch_free (fetch);
		return;
	}
	fetch->buffer = g_malloc (MAX_BYTES + 1);
	g_input_stream_read_all_async (fetch->body, fetch->buffer, MAX_BYTES + 1, G_PRIORITY_LOW, NULL,
				       read_cb, fetch);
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
	Fetch *request;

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
	request = g_new0 (Fetch, 1);
	request->login = g_strdup (login);
	soup_session_send_async (session, message, G_PRIORITY_LOW, NULL, sent_cb, request);
}

void
ga_avatars_show (AdwAvatar *avatar,
		 const char *login)
{
	g_autofree char *uri = ga_gh_avatar_uri (login);
	GdkTexture *texture = NULL;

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
		g_autoptr(GdkTexture) kept = NULL;
		gint64 at = 0;

		kept = load_kept (login, &at);
		if (kept != NULL) {
			remember (login, kept, at);
			texture = kept;
		}
	}
	adw_avatar_set_custom_image (avatar, GDK_PAINTABLE (texture));
	if (!is_stale (login) || g_getenv ("GIT_ACCOUNTS_OFFLINE") != NULL || failed_lately (login))
		return;
	fetch (avatar, login, uri);
}

void
ga_avatars_forget (void)
{
	g_autofree char *path = cache_dir ();
	g_autoptr(GDir) dir = g_dir_open (path, 0, NULL);
	const char *name;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL) {
		g_autofree char *file = g_build_filename (path, name, NULL);

		g_unlink (file);
	}
	ensure_tables ();
	g_hash_table_remove_all (textures);
	g_hash_table_remove_all (kept_at);
	g_hash_table_remove_all (waiting);
	g_hash_table_remove_all (failed);
}
