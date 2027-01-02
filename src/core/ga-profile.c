/* SPDX-License-Identifier: MIT */

#include "ga-profile.h"

#include <glib/gi18n.h>
#include <glib/gstdio.h>

#include "ga-error.h"

#define GROUP_MAIN "git-accounts"
#define GROUP_PROFILE "profile "
#define FILE_VERSION 1

struct _GaProfileStore {
	GObject parent_instance;

	char		*path;
	GKeyFile	*key_file;	/* as it was read, so that what is not known here is kept */
	GPtrArray	*profiles;
	char		*active;
	char		*problem;
};

G_DEFINE_FINAL_TYPE (GaProfileStore, ga_profile_store, G_TYPE_OBJECT)

GaProfile *
ga_profile_copy (const GaProfile *profile)
{
	GaProfile *copy;

	if (profile == NULL)
		return NULL;
	copy = g_new0 (GaProfile, 1);
	copy->id = g_strdup (profile->id);
	copy->name = g_strdup (profile->name);
	copy->email = g_strdup (profile->email);
	copy->github_login = g_strdup (profile->github_login);
	copy->github_id = profile->github_id;
	copy->folders = profile->folders != NULL ? g_strdupv (profile->folders) : g_new0 (char *, 1);
	copy->organizations = profile->organizations != NULL ? g_strdupv (profile->organizations) : g_new0 (char *, 1);
	return copy;
}

void
ga_profile_free (GaProfile *profile)
{
	if (profile == NULL)
		return;
	g_free (profile->id);
	g_free (profile->name);
	g_free (profile->email);
	g_free (profile->github_login);
	g_strfreev (profile->folders);
	g_strfreev (profile->organizations);
	g_free (profile);
}

char *
ga_profile_id_from_name (const char *name)
{
	GString *id = g_string_new (NULL);

	for (const char *p = name; p != NULL && *p != '\0'; p++) {
		if (g_ascii_isalnum (*p))
			g_string_append_c (id, g_ascii_tolower (*p));
		else if (id->len > 0 && id->str[id->len - 1] != '-')
			g_string_append_c (id, '-');
	}
	while (id->len > 0 && id->str[id->len - 1] == '-')
		g_string_truncate (id, id->len - 1);
	if (id->len == 0)
		g_string_assign (id, "profile");
	return g_string_free (id, FALSE);
}

static void
ga_profile_store_finalize (GObject *object)
{
	GaProfileStore *self = GA_PROFILE_STORE (object);

	g_free (self->path);
	g_clear_pointer (&self->key_file, g_key_file_unref);
	g_ptr_array_unref (self->profiles);
	g_free (self->active);
	g_free (self->problem);
	G_OBJECT_CLASS (ga_profile_store_parent_class)->finalize (object);
}

static void
ga_profile_store_class_init (GaProfileStoreClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = ga_profile_store_finalize;
}

static void
ga_profile_store_init (GaProfileStore *self)
{
	self->profiles = g_ptr_array_new_with_free_func ((GDestroyNotify) ga_profile_free);
	self->key_file = g_key_file_new ();
}

GaProfileStore *
ga_profile_store_new (const char *path)
{
	GaProfileStore *self = g_object_new (GA_TYPE_PROFILE_STORE, NULL);

	self->path = path != NULL ? g_strdup (path)
				  : g_build_filename (g_get_user_config_dir (), "tare-git-accounts", "profiles.conf", NULL);
	return self;
}

static GaProfile *
find (GaProfileStore *self,
      const char *id,
      guint *index)
{
	for (guint i = 0; id != NULL && i < self->profiles->len; i++) {
		GaProfile *profile = g_ptr_array_index (self->profiles, i);

		if (g_strcmp0 (profile->id, id) == 0) {
			if (index != NULL)
				*index = i;
			return profile;
		}
	}
	return NULL;
}

/* The profile in use is one the store has, or none: it is not another's for
 * being the only one left, since git's name and email are not that one's. */
static void
settle_active (GaProfileStore *self)
{
	if (find (self, self->active, NULL) == NULL)
		g_clear_pointer (&self->active, g_free);
}

/* A value that is there and not empty, or NULL. */
static char *
get_text (GKeyFile *key_file,
	  const char *group,
	  const char *key)
{
	char *text = g_key_file_get_string (key_file, group, key, NULL);

	if (text != NULL && *g_strstrip (text) == '\0')
		g_clear_pointer (&text, g_free);
	return text;
}

static char **
get_list (GKeyFile *key_file,
	  const char *group,
	  const char *key)
{
	char **list = g_key_file_get_string_list (key_file, group, key, NULL, NULL);

	return list != NULL ? list : g_new0 (char *, 1);
}

static gboolean
fail_load (GaProfileStore *self,
	   GError **error,
	   const char *reason)
{
	g_clear_pointer (&self->key_file, g_key_file_unref);
	self->problem = g_strdup_printf (_("The profiles file, %s, cannot be used: %s"), self->path, reason);
	g_set_error_literal (error, GA_ERROR, GA_ERROR_PROFILES, self->problem);
	return FALSE;
}

gboolean
ga_profile_store_load (GaProfileStore *self,
		       GError **error)
{
	g_autoptr(GError) local = NULL;
	g_auto(GStrv) groups = NULL;

	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), FALSE);

	g_ptr_array_set_size (self->profiles, 0);
	g_clear_pointer (&self->active, g_free);
	g_clear_pointer (&self->problem, g_free);
	g_clear_pointer (&self->key_file, g_key_file_unref);
	self->key_file = g_key_file_new ();

	if (!g_key_file_load_from_file (self->key_file, self->path,
					G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS, &local)) {
		if (g_error_matches (local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			return TRUE;
		return fail_load (self, error, local->message);
	}

	groups = g_key_file_get_groups (self->key_file, NULL);
	if (groups[0] == NULL)
		return TRUE;
	if (!g_key_file_has_group (self->key_file, GROUP_MAIN) ||
	    !g_key_file_has_key (self->key_file, GROUP_MAIN, "version", NULL))
		return fail_load (self, error, _("it does not say which version it is."));
	if (g_key_file_get_integer (self->key_file, GROUP_MAIN, "version", NULL) != FILE_VERSION)
		return fail_load (self, error, _("it was written by another version of Git Accounts."));

	for (gsize i = 0; groups[i] != NULL; i++) {
		g_autofree char *id = NULL;
		GaProfile *profile;

		if (!g_str_has_prefix (groups[i], GROUP_PROFILE))
			continue;
		id = g_strstrip (g_strdup (groups[i] + strlen (GROUP_PROFILE)));
		if (*id == '\0' || find (self, id, NULL) != NULL)
			continue;
		profile = g_new0 (GaProfile, 1);
		profile->id = g_steal_pointer (&id);
		profile->github_login = get_text (self->key_file, groups[i], "github-login");
		profile->name = get_text (self->key_file, groups[i], "name");
		profile->email = get_text (self->key_file, groups[i], "email");
		profile->github_id = g_key_file_get_int64 (self->key_file, groups[i], "github-id", NULL);
		profile->folders = get_list (self->key_file, groups[i], "folders");
		profile->organizations = get_list (self->key_file, groups[i], "organizations");
		/* A profile is of an account. */
		if (profile->github_login == NULL) {
			ga_profile_free (profile);
			continue;
		}
		g_ptr_array_add (self->profiles, profile);
	}
	self->active = get_text (self->key_file, GROUP_MAIN, "active");
	settle_active (self);
	return TRUE;
}

const char *
ga_profile_store_get_problem (GaProfileStore *self)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);
	return self->problem;
}

GPtrArray *
ga_profile_store_get_profiles (GaProfileStore *self)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);
	return self->profiles;
}

const GaProfile *
ga_profile_store_get_active (GaProfileStore *self)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);
	return find (self, self->active, NULL);
}

void
ga_profile_store_set_active (GaProfileStore *self,
			     const char *id)
{
	g_return_if_fail (GA_IS_PROFILE_STORE (self));

	if (g_strcmp0 (self->active, id) != 0) {
		g_free (self->active);
		self->active = g_strdup (id);
	}
	settle_active (self);
}

const GaProfile *
ga_profile_store_find_id (GaProfileStore *self,
			  const char *id)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);
	return find (self, id, NULL);
}

char *
ga_profile_store_new_id (GaProfileStore *self,
			 const char *login)
{
	g_autofree char *base = NULL;
	char *id;

	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);
	g_return_val_if_fail (login != NULL, NULL);

	base = ga_profile_id_from_name (login);
	id = g_strdup (base);
	for (guint n = 2; find (self, id, NULL) != NULL; n++) {
		g_free (id);
		id = g_strdup_printf ("%s-%u", base, n);
	}
	return id;
}

const GaProfile *
ga_profile_store_find_login (GaProfileStore *self,
			     const char *login)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), NULL);

	for (guint i = 0; login != NULL && i < self->profiles->len; i++) {
		GaProfile *profile = g_ptr_array_index (self->profiles, i);

		if (g_ascii_strcasecmp (profile->github_login, login) == 0)
			return profile;
	}
	return NULL;
}

static void
set_text (GKeyFile *key_file,
	  const char *group,
	  const char *key,
	  const char *value)
{
	g_key_file_set_string (key_file, group, key, value != NULL ? value : "");
}

void
ga_profile_store_put (GaProfileStore *self,
		      const GaProfile *profile,
		      gboolean make_active)
{
	guint index = 0;

	g_return_if_fail (GA_IS_PROFILE_STORE (self));
	g_return_if_fail (profile != NULL && profile->id != NULL && profile->github_login != NULL);

	if (find (self, profile->id, &index) != NULL) {
		ga_profile_free (g_ptr_array_index (self->profiles, index));
		g_ptr_array_index (self->profiles, index) = ga_profile_copy (profile);
	} else {
		g_ptr_array_add (self->profiles, ga_profile_copy (profile));
	}
	if (make_active) {
		g_free (self->active);
		self->active = g_strdup (profile->id);
	}
	settle_active (self);

	if (self->key_file != NULL) {
		g_autofree char *group = g_strconcat (GROUP_PROFILE, profile->id, NULL);
		const char *const none[] = { NULL };

		set_text (self->key_file, group, "name", profile->name);
		set_text (self->key_file, group, "email", profile->email);
		set_text (self->key_file, group, "github-login", profile->github_login);
		g_key_file_set_int64 (self->key_file, group, "github-id", profile->github_id);
		g_key_file_set_string_list (self->key_file, group, "folders",
					    profile->folders != NULL ? (const char *const *) profile->folders : none,
					    profile->folders != NULL ? g_strv_length (profile->folders) : 0);
		g_key_file_set_string_list (self->key_file, group, "organizations",
					    profile->organizations != NULL ? (const char *const *) profile->organizations : none,
					    profile->organizations != NULL ? g_strv_length (profile->organizations) : 0);
	}
}

gboolean
ga_profile_store_remove (GaProfileStore *self,
			 const char *id)
{
	guint index = 0;

	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), FALSE);

	if (find (self, id, &index) == NULL)
		return FALSE;
	if (self->key_file != NULL) {
		g_autofree char *group = g_strconcat (GROUP_PROFILE, id, NULL);

		g_key_file_remove_group (self->key_file, group, NULL);
	}
	g_ptr_array_remove_index (self->profiles, index);
	settle_active (self);
	return TRUE;
}

gboolean
ga_profile_store_save (GaProfileStore *self,
		       GError **error)
{
	g_autofree char *folder = NULL;
	g_autofree char *data = NULL;
	gsize length = 0;

	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), FALSE);

	if (self->problem != NULL || self->key_file == NULL) {
		g_set_error_literal (error, GA_ERROR, GA_ERROR_PROFILES,
				     self->problem != NULL ? self->problem : _("The profiles file cannot be used."));
		return FALSE;
	}

	g_key_file_set_integer (self->key_file, GROUP_MAIN, "version", FILE_VERSION);
	if (self->active != NULL)
		g_key_file_set_string (self->key_file, GROUP_MAIN, "active", self->active);
	else
		g_key_file_remove_key (self->key_file, GROUP_MAIN, "active", NULL);

	folder = g_path_get_dirname (self->path);
	if (g_mkdir_with_parents (folder, 0700) != 0) {
		int saved = errno;

		g_set_error (error, GA_ERROR, GA_ERROR_PROFILES, _("The folder %s cannot be made: %s"), folder,
			     g_strerror (saved));
		return FALSE;
	}
	data = g_key_file_to_data (self->key_file, &length, NULL);
	return g_file_set_contents_full (self->path, data, (gssize) length, G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}

gboolean
ga_profile_store_clear (GaProfileStore *self,
			GError **error)
{
	g_return_val_if_fail (GA_IS_PROFILE_STORE (self), FALSE);

	if (g_unlink (self->path) != 0 && errno != ENOENT) {
		int saved = errno;

		g_set_error (error, GA_ERROR, GA_ERROR_PROFILES, _("The profiles file, %s, cannot be deleted: %s"),
			     self->path, g_strerror (saved));
		return FALSE;
	}
	return ga_profile_store_load (self, error);
}

gboolean
ga_profile_store_file_has_profile (const char *path)
{
	g_autoptr(GaProfileStore) store = ga_profile_store_new (path);

	return ga_profile_store_load (store, NULL) && store->profiles->len > 0;
}
