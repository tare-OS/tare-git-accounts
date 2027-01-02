/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* One identity and the GitHub account it goes with. Two profiles can have
 * the same account in a file a person wrote; the app makes one for each. The
 * folders and the organizations are written empty and not used. */
typedef struct {
	char	 *id;		/* its name in the file: [profile ID] */
	char	 *name;		/* NULL when not known */
	char	 *email;
	char	 *github_login;
	gint64	  github_id;
	char	**folders;	/* never NULL */
	char	**organizations;
} GaProfile;

GaProfile	*ga_profile_copy		(const GaProfile	*profile);
void		 ga_profile_free		(GaProfile		*profile);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (GaProfile, ga_profile_free)

/* An ID made from a name a person gave: "Work, Inc." gives "work-inc". */
char		*ga_profile_id_from_name	(const char		*name);

/* The profiles file. It holds what git and gh cannot say: which identity
 * goes with which account, and which profile is the active one.
 *
 * A file that cannot be read, or that a newer Git Accounts wrote, is never
 * written over: the store is then empty, says why, and refuses to save. */
#define GA_TYPE_PROFILE_STORE (ga_profile_store_get_type ())
G_DECLARE_FINAL_TYPE (GaProfileStore, ga_profile_store, GA, PROFILE_STORE, GObject)

/* NULL is the file of the person: tare-git-accounts/profiles.conf in their
 * settings folder. */
GaProfileStore	*ga_profile_store_new		(const char		*path);
/* A file that is not there is no profiles, and no failure. */
gboolean	 ga_profile_store_load		(GaProfileStore		*self,
						 GError		       **error);
/* Why the file cannot be used, for the person, or NULL. */
const char	*ga_profile_store_get_problem	(GaProfileStore		*self);
/* GaProfile *, in the file's order. The array is the store's. */
GPtrArray	*ga_profile_store_get_profiles	(GaProfileStore		*self);
/* The profile in use: the one git's name and email belong to. NULL when
 * none is, which can be so with profiles in the file. */
const GaProfile	*ga_profile_store_get_active	(GaProfileStore		*self);
/* NULL, or an ID the store does not have, is none. */
void		 ga_profile_store_set_active	(GaProfileStore		*self,
						 const char		*id);
const GaProfile	*ga_profile_store_find_id	(GaProfileStore		*self,
						 const char		*id);
/* The first profile of a GitHub account. */
const GaProfile	*ga_profile_store_find_login	(GaProfileStore		*self,
						 const char		*login);
/* An ID that no profile has, made from the login of an account: "octo",
 * and "octo-2" when a profile is named so already. */
char		*ga_profile_store_new_id	(GaProfileStore		*self,
						 const char		*login);
/* Adds a profile, or replaces the one that has its ID. */
void		 ga_profile_store_put		(GaProfileStore		*self,
						 const GaProfile	*profile,
						 gboolean		 make_active);
gboolean	 ga_profile_store_remove	(GaProfileStore		*self,
						 const char		*id);
gboolean	 ga_profile_store_save		(GaProfileStore		*self,
						 GError		       **error);
/* Deletes the file, whatever is in it, also one that cannot be used: only
 * for a person who asked for all of it to go. The store is then empty. */
gboolean	 ga_profile_store_clear		(GaProfileStore		*self,
						 GError		       **error);

/* Whether the file has a profile, for the start at login: it runs no
 * program. */
gboolean	 ga_profile_store_file_has_profile (const char		*path);

G_END_DECLS
