# Several profiles and the repository check: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Several GitHub accounts, each with a profile, one in use at a time and switched with a click; and a check of what git would do in a repository.

**Architecture:** The core gets the whole of it: gh's list of accounts, the switch, the rules that say which profile is in use and whether gh agrees, and the repository check. The tray stays as it is and the application turns a click on a profile into a switch. The window shows what the core says.

**Tech Stack:** C (gnu11), GLib, GIO, json-glib, GTK 4, libadwaita, meson; the real `git` and the stand-in `gh` of `tests/fake-gh.sh` in a temporary home.

**Spec:** `docs/design.md`: "Several profiles", "When gh and the file disagree", "Checking a repository", and the parts of "The window", "The identity", "Signed in", "The top-bar icon", "The profiles file" and "Tests" that name them.

## Global Constraints

- Nothing is committed, pushed or tagged; the work stays uncommitted for the owner.
- The app keeps, prints and logs no token: a remote's address is shown with no name or password in it.
- A name or email of git is replaced only on a click, and what was there stays in the profile it belonged to.
- What the app starts and does not finish leaves gh on the account it was on.
- The window's code runs neither git nor gh; `core` links no GTK.
- `make test` needs no network, no GitHub account, and nothing of the developer's home.
- Every test is seen to fail before the code that makes it pass.
- The version stays 1.0.0.

## Review Focus

- A login that differs only in case between gh and the file: one account, one profile.
- A switch asked while another switch, a sign-in or a refresh runs: the second is refused or waits; none runs half.
- A profile with a name and no email, both ways: switching to it, and switching away from it.
- A remote address that is not an address at all (a path, an empty value, a line break in it).
- A profiles file written by 1.0.0 before this change, with `active=personal`: read as it is, and in use.

---

### Task 1: The profile store: none in use, and ids from logins

**Files:** `src/core/ga-profile.h`, `src/core/ga-profile.c`, `tests/test-profile.c`

**Interfaces, produces:**

- `const GaProfile *ga_profile_store_get_active (GaProfileStore *self)`: NULL when no profile is in use, also when there are profiles.
- `void ga_profile_store_set_active (GaProfileStore *self, const char *id)`: NULL, or an id the store does not have, is none.
- `const GaProfile *ga_profile_store_find_id (GaProfileStore *self, const char *id)`
- `char *ga_profile_store_new_id (GaProfileStore *self, const char *login)`: `ga_profile_id_from_name (login)`, then with `-2`, `-3`… while a profile has it.
- Removing the profile in use leaves none in use. A file with no `active` has none in use.

- [ ] Tests, seen to fail: `/profile/none-in-use` (two profiles, `set_active (NULL)`, saved and read back: `get_active` is NULL, both profiles there), `/profile/remove-in-use` (the other is not made active), `/profile/new-id` (`octo` → `octo`; with a profile `octo` → `octo-2`; login `personal` beside a profile `personal` → `personal-2`), `/profile/two-of-one-account` (`find_login` gives the first; both are in the file after a save), `/profile/find-id`.
- [ ] The code; the older tests that count on the first profile becoming active are changed to say what they now mean.
- [ ] `meson test -C build profile`: OK.

### Task 2: gh: every account, the switch, the details of a login

**Files:** `src/core/ga-github.h`, `src/core/ga-github.c`, `src/core/ga-gh.c`, `src/core/ga-gh-parse.h`, `src/core/ga-gh-parse.c`, `tests/fake-gh.sh`, `tests/test-gh-parse.c`, `tests/test-gh.c`, and `src/core/ga-session.c` only so that it still builds.

**Interfaces, produces:**

- `GaAccount` gains `gboolean active`.
- `GPtrArray *ga_gh_parse_accounts (const char *json, GError **error)`: the accounts of github.com in gh's order, `GaAccount *` with a free function; empty when nobody is signed in; NULL with an error for what is not gh's JSON. `ga_gh_parse_status` stays.
- `GaGithub`: `get_account_async/finish` becomes `ga_github_get_accounts_async (self, cancellable, callback, user_data)` and `gboolean ga_github_get_accounts_finish (self, result, GPtrArray **accounts, GError **error)`, FALSE when gh did not answer.
- `void ga_github_switch_async (GaGithub *self, const char *login, GCancellable *, GAsyncReadyCallback, gpointer)`, `gboolean ga_github_switch_finish (GaGithub *self, GAsyncResult *, GError **)`: `gh auth switch --hostname github.com --user LOGIN`; a failure has gh's last line.
- `ga_github_get_user_async (GaGithub *self, const char *login, …)`: NULL is the active account, `gh api user`; a login is `gh api users/LOGIN`.
- `const GaAccount *ga_accounts_get_active (GPtrArray *accounts)`: the active one, or the first, or NULL.
- The stand-in gh: `account` is the active login; `others` has the other logins, one a line; `invalid` has the logins whose state is `error`; `login-as` is who the next `auth login` signs in (`octo` when absent); mode `switch-fail`; `auth switch`, `auth logout` of any account (the first of `others` becomes the active one when the active one leaves), `api users/LOGIN`.

- [ ] Tests, seen to fail: `/gh-parse/accounts/several` (two accounts, the second active: order kept, `active` flags, `valid` of an account whose state is `error` FALSE), `/gh-parse/accounts/none`, `/gh-parse/accounts/broken`; `/gh/accounts` (with `others`), `/gh/switch` (`calls` has the exact line; the stand-in's `account` changed), `/gh/switch/unknown` (the error has "not logged in"), `/gh/user/of-login` (`calls` has `api users/hubot`; the login of the answer is `hubot`), `/gh/sign-out/other` (the active one stays).
- [ ] The code; the session reads the active account from the list and behaves as before.
- [ ] `meson test -C build`: all OK.

### Task 3: git: an identity put exactly, and the repository check

**Files:** `src/core/ga-git.h`, `src/core/ga-git.c`, `tests/test-git.c`; new `src/core/ga-repository.h`, `src/core/ga-repository.c`, `tests/test-repository.c`; `src/core/meson.build`, `tests/meson.build`.

**Interfaces, produces:**

- `void ga_git_put_identity_async (const GaIdentity *identity, GCancellable *, GAsyncReadyCallback, gpointer)`, `gboolean ga_git_put_identity_finish (GAsyncResult *, GError **)`: sets each field that the identity has and unsets each that it lacks; an unset of what git does not have is no failure.
- ```c
  typedef enum { GA_REMOTE_NONE, GA_REMOTE_GITHUB_HTTPS, GA_REMOTE_GITHUB_SSH, GA_REMOTE_OTHER } GaRemoteKind;
  typedef struct {
  	char	     *folder;
  	gboolean      is_repository;
  	char	     *name, *name_origin;	/* the file it is from; NULL with name_local */
  	gboolean      name_local;		/* the repository's own settings */
  	char	     *email, *email_origin;
  	gboolean      email_local;
  	char	     *remote;			/* where a push goes, with no name or password; NULL when none */
  	GaRemoteKind  remote_kind;
  	gboolean      remote_has_account;	/* the address had a name or a password */
  } GaRepository;
  char	     *ga_repository_clean_remote (const char *address, GaRemoteKind *kind, gboolean *has_account);
  void	      ga_repository_check_async  (const char *folder, GCancellable *, GAsyncReadyCallback, gpointer);
  GaRepository *ga_repository_check_finish (GAsyncResult *, GError **);
  void	      ga_repository_free	 (GaRepository *);
  ```
- The commands are the design's: `rev-parse --show-toplevel`, `config --show-scope --show-origin --get user.name` and `user.email`, `remote`, `remote get-url --push NAME` with `origin` or the first.

- [ ] Tests, seen to fail: `/git/put-identity` (both set; then an identity with no email: git has no email), `/git/put-identity/nothing-to-unset`; `/repository/clean-remote` (a table: `https://github.com/o/r.git`; `https://someone:secret@github.com/o/r.git` → without them, has an account; `https://someone@github.com/o/r` → the same; `git@github.com:o/r.git` and `ssh://git@github.com/o/r` → SSH; `ssh://git:secret@github.com/o/r` → no `secret`; `https://gitlab.com/o/r` and `/srv/r.git` → other; `""` and a value with a line break → none), `/repository/none`, `/repository/own-name` (the name local, the email from the global file, whose path is the origin), `/repository/no-email`, `/repository/push-address`, `/repository/token` (`secret` is in no field), `/repository/no-remote`, `/repository/first-remote`.
- [ ] The code.
- [ ] `meson test -C build git repository`: OK.

### Task 4: The session: what a read settles

**Files:** `src/core/ga-session.h`, `src/core/ga-session.c`, `tests/test-session.c`, `tests/ga-test.h`, `tests/ga-test.c`

**Interfaces, consumes:** Tasks 1 and 2. **Produces:**

- `GPtrArray *ga_session_get_accounts (GaSession *self)`: every account gh has, never NULL.
- `const GaProfile *ga_session_get_profile_in_use (GaSession *self)`
- `gboolean ga_session_is_out_of_step (GaSession *self)`: there are accounts, and the active one is not the account of the profile in use, and a profile is in use or the active account has one.
- A read, in the design's order: profiles of accounts gh no longer has are removed (the one in use then leaves none in use); the profile of the active account that has exactly git's name and email is in use; else the profile in use, when it is the active account's, takes what git has and never an empty value; else nothing is written. Nothing of this when git could not be read.
- `ga_test_set_accounts (GaTestHome *, const char *active, const char *others)` and `ga_test_put_profile (store, id, login, name, email, make_active)` for the tests.

- [ ] Tests, seen to fail: `/session/several`, `/session/adopt` (the profile in use gets git's new name; the other does not), `/session/adopt/not-empty`, `/session/outside-switch` (out of step; the file's bytes are as before), `/session/outside-switch/in-full` (in use by its name and email; `active` written), `/session/account-gone`, `/session/in-use-gone` (none in use, out of step, git as it was), `/session/login-case`.
- [ ] The code. A new profile is named with `ga_profile_store_new_id`.
- [ ] `meson test -C build session`: OK.

### Task 5: The session: the switch

**Files:** `src/core/ga-session.h`, `src/core/ga-session.c`, `tests/test-session.c`

**Produces:**

- `GA_STATE_SWITCHING`, before `GA_STATE_SIGNED_IN`.
- `void ga_session_switch (GaSession *self, const char *profile_id)`: from SIGNED_IN and FOUND_ACCOUNT; in LOADING it waits for the read, which it starts when none runs; elsewhere it does nothing. Nothing when the profile is in use and in step.
- `const char *ga_session_get_switching (GaSession *self)`: the id, in SWITCHING.
- Steps and failures as the design's "Switching". The state stays SWITCHING until the read after it ends.

- [ ] Tests, seen to fail: `/session/switch`, `/session/switch/no-email`, `/session/switch/git-fails` (a `git` that fails on `user.email`: git's name, the stand-in's account and `active` as before, the failure said), `/session/switch/gh-fails`, `/session/switch/while-loading`, `/session/switch/invalid` (no `auth switch` in `calls`), `/session/switch/back` (out of step, to the one in use: gh moves, git is not written), `/session/switch/finish` (out of step, to the active account's: no `auth switch`), `/session/switch/busy` (asked twice at once: one switch runs).
- [ ] The code.
- [ ] `meson test -C build session`: OK.

### Task 6: The session: adding, leaving, signing out, another profile's identity

**Files:** `src/core/ga-session.h`, `src/core/ga-session.c`, `tests/test-session.c`

**Produces:**

- `void ga_session_sign_in (GaSession *self)`: also "Add Profile…".
- `void ga_session_sign_in_again (GaSession *self, const char *login)`
- `void ga_session_use_account (GaSession *self, const char *login)`: NULL is the active account.
- `void ga_session_change_identity (GaSession *self, const char *profile_id)`: NULL is the profile of the active account.
- `gboolean ga_session_can_keep_identity (GaSession *self)`: in CHOOSING_IDENTITY, whether what git has can be kept: no profile is in use, or the choice is for the one in use.
- `void ga_session_sign_out (GaSession *self, const char *login)`: any account gh has.
- Leaving, signing out and the identity of a profile that is not in use, as the design says.

- [ ] Tests, seen to fail: `/session/add`, `/session/add/same`, `/session/add/existing-other`, `/session/add/cancel`, `/session/add/keep-refused`, `/session/again/other`, `/session/use/other`, `/session/sign-out/in-use`, `/session/sign-out/other`, `/session/edit/other`.
- [ ] The code.
- [ ] `meson test -C build`: all OK.

### Task 7: The menu switches

**Files:** `src/app/ga-application.c`

- A click on a profile's entry asks the session for a switch to it. ● is on the profile in use, and on none when the session says out of step. A switch asked from the menu that ends with a failure shows the window.

- [ ] The code; the build has no warning; a picture of the menu is not possible headless, so the entries are checked by a run of the app on a private bus with the scratch tool, or said to be unchecked.

### Task 8: The window: lines, Switch, Add Profile, out of step, the identity

**Files:** `src/app/ga-profiles-page.c`, `src/app/ga-window.c`, `src/app/ga-identity-page.c`, `src/app/ga-sign-in-dialog.c`

- The Profiles page as the design draws it; "Add Profile…"; the card's out-of-step sentence and button; "Sign In Again" where "Switch" would be; the sign-out question's second sentence when the account is the one in use and another is left; the identity without "Keep" when the session says so; no dialog for SWITCHING.

- [ ] The code; pictures of the page with two profiles, with an account that has none, out of step, and of the identity with no "Keep", looked at.

### Task 9: Diagnostics: out of step, and the repository

**Files:** `src/app/ga-diagnostics-page.c`

- The out-of-step line with its button; "Check a Repository…" with the folder chooser; what was found and what does not fit, read again with the rest.

- [ ] The code; pictures with a repository of each kind, looked at.

### Task 10: The words around it, and the whole

**Files:** `README.md`, `data/dev.tareos.GitAccounts.metainfo.xml.in` or its name here, `docs/design.md` where the build differs.

- [ ] `make test`, `make check`, `make deb`, lintian: as before this plan, or better.
