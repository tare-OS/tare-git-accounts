/* SPDX-License-Identifier: MIT */

#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

/* Makes an avatar show an account: its initials at once, and the picture
 * that github.com has of it when that is to be had. A NULL login gives the
 * avatar of nobody.
 *
 * The picture is asked of github.com by the login alone, as a browser would
 * with nobody signed in: nothing of the sign-in is sent. It is kept in
 * memory, and in ~/.cache/tare-git-accounts/avatars for a week. With
 * GIT_ACCOUNTS_OFFLINE set nothing is asked for: make demo sets it. */
void	 ga_avatars_show	(AdwAvatar	*avatar,
				 const char	*login);

/* Deletes every picture that was kept, and forgets what is in memory. An
 * answer that is still on its way is dropped. */
void	 ga_avatars_forget	(void);

G_END_DECLS
