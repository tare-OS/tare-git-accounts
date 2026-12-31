/* SPDX-License-Identifier: MIT */

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

/* One identity and the GitHub account it goes with. Two profiles can have
 * the same account. Version 1 has one profile; the folders and the
 * organizations a profile applies to are for the versions after it. */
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
/* There is an active profile whenever there is a profile. */
const GaProfile	*ga_profile_store_get_active	(GaProfileStore		*self);
/* The first profile of a GitHub account. */
const GaProfile	*ga_profile_store_find_login	(GaProfileStore		*self,
						 const char		*login);
/* Adds a profile, or replaces the one that has its ID. */
void		 ga_profile_store_put		(GaProfileStore		*self,
						 const GaProfile	*profile,
						 gboolean		 make_active);
gboolean	 ga_profile_store_remove	(GaProfileStore		*self,
						 const char		*id);
gboolean	 ga_profile_store_save		(GaProfileStore		*self,
						 GError		       **error);

/* Whether the file has a profile, for the start at login: it runs no
 * program. */
gboolean	 ga_profile_store_file_has_profile (const char		*path);

G_END_DECLS
