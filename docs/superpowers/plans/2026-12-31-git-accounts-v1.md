# Git Accounts version 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

> **After the plan:** the window of Task 7 was built again on 2026-12-31 as a sidebar with Profiles, Diagnostics and Settings, and the review's fixes changed the tray and the sign-in. `docs/design.md` says how it is now; where this plan differs, the design is right.

**Goal:** A GTK 4 and libadwaita app that signs one GitHub account in through gh, sets git's credential helper and identity, shows a top-bar icon, and builds as the Debian package `tare-git-accounts`.

**Architecture:** Three static layers under `src`: `core` (GLib, GIO, json-glib) runs git and gh and holds the state in one object, `GaSession`; `tray` (GIO) is a StatusNotifierItem with a `com.canonical.dbusmenu` menu; `app` (GTK 4, libadwaita) shows the session and drives it. The window never runs a program itself.

**Tech Stack:** C (gnu11), GLib 2.76+, GTK 4.14+, libadwaita 1.6+, json-glib, meson, debhelper 14. Tests are GLib tests run by `meson test`, with a shell stand-in for gh and the real git in a temporary home.

**Spec:** [`docs/design.md`](../../design.md)

## Global Constraints

- Application ID `dev.tareos.GitAccounts`; program `tare-git-accounts`; package `tare-git-accounts`; settings schema `dev.tareos.GitAccounts`, key `status-icon` (boolean, default true).
- `meson.build` has the version on a line of its own, exactly `  version : '0.1.0',`.
- C sources: `/* SPDX-License-Identifier: MIT */` first, tabs of width 8, prefix `ga_` / `Ga` / `GA_`, built with `warning_level=2` and `--werror` under `make test`.
- `src/core` includes no GTK header and `src/tray` nothing but GIO. `src/app` calls git and gh only through `GaSession`.
- No token is read, kept, printed or logged: `--show-token` is never passed, and what gh prints is never logged.
- Every user-visible string is in `_()`. English only.
- Tests need no network, and set `HOME`, `XDG_CONFIG_HOME`, `GH_CONFIG_DIR` and `PATH` to folders of their own before anything runs.
- No commit, push, tag or release unless the owner asks. Each task ends with its Conventional Commits message, for the owner.

## Review Focus

Each line is a case the design implies and no listed flow covers; the task named owns its test.

1. **The window, or the app, closes during a sign-in.** gh would wait for GitHub for 15 minutes with nobody watching. Disposing the session ends gh. Task 5.
2. **A profiles file that is broken, or from a newer version.** It is never written over: the store loads empty, says why, and refuses to save. Task 3.
3. **gh's code arrives in pieces, or with colour codes around it.** The code is still found, once. Task 2.
4. **A name or email with quotes, accents, spaces at the ends, or a pasted line break.** It reaches git as one argument, trimmed; a line break is refused. Task 4.
5. **gh fails for a moment (no keyring, no answer) while a profile exists.** The profile is removed only when gh ran and said there is no account, never when gh failed. Task 5.

---

## File structure

```
meson.build  Makefile  README.md  .gitignore  .editorconfig
src/core/     ga-error  ga-run  ga-github  ga-gh-parse  ga-gh  ga-git  ga-identity  ga-profile  ga-session   (.c and .h each)
src/tray/     ga-dbus-menu  ga-status-item
src/app/      main.c  ga-application  ga-window  ga-identity-page  ga-preferences
data/         dev.tareos.GitAccounts.desktop.in  dev.tareos.GitAccounts.autostart.desktop.in
              dev.tareos.GitAccounts.metainfo.xml.in  dev.tareos.GitAccounts.gschema.xml
              icons/hicolor/scalable/apps/dev.tareos.GitAccounts.svg
              icons/hicolor/symbolic/apps/dev.tareos.GitAccounts-symbolic.svg
po/           LINGUAS  POTFILES.in  meson.build
tests/        ga-test.c ga-test.h  fake-gh.sh  test-run.c  test-gh-parse.c  test-identity.c  test-profile.c
              test-git.c  test-gh.c  test-session.c  test-dbus-menu.c  test-status-item.c
build-aux/    deb.sh  debian/{control,rules,changelog,copyright,source/format}
.github/workflows/check.yml  release.yml          (changed)
```

---

### Task 1: The build, and running a program

**Files:** Create `meson.build`, `src/meson.build`, `src/core/meson.build`, `src/core/ga-error.[ch]`, `src/core/ga-run.[ch]`, `tests/meson.build`, `tests/ga-test.[ch]`, `tests/test-run.c`, `.gitignore`, `.editorconfig`. Modify `Makefile` (`test`).

**Interfaces — produces:**

```c
/* ga-error.h */
#define GA_ERROR (ga_error_quark ())
typedef enum {
	GA_ERROR_FAILED,	/* a program failed: the message is its own last line */
	GA_ERROR_GIT_MISSING,
	GA_ERROR_GH_MISSING,
	GA_ERROR_NO_CODE,	/* gh printed no code in time */
	GA_ERROR_TIMED_OUT,	/* the code expired */
	GA_ERROR_PARSE,		/* gh printed what could not be read */
	GA_ERROR_PROFILES,	/* the profiles file cannot be used */
	GA_ERROR_INVALID	/* a name or email that cannot be written */
} GaError;

/* ga-run.h */
typedef struct { int status; char *out; char *err; } GaRunResult;	/* status -1: killed by a signal */
void		 ga_run_result_free	(GaRunResult *result);
char		*ga_run_find		(const char *program);	/* full path from PATH, or NULL */
GSubprocessLauncher *ga_run_launcher	(GSubprocessFlags flags);
	/* the caller's environment, with NO_COLOR=1, GH_PROMPT_DISABLED=1, GH_NO_UPDATE_NOTIFIER=1,
	 * GIT_TERMINAL_PROMPT=0; standard input is /dev/null */
void		 ga_run_async		(const char *const *argv, GCancellable *, GAsyncReadyCallback, gpointer);
GaRunResult	*ga_run_finish		(GAsyncResult *, GError **);	/* NULL only if not run to its end */
char		*ga_run_last_line	(const char *text);	/* last line that is not blank, trimmed; "" if none */

/* tests/ga-test.h */
typedef struct { char *dir; char *home; char *bin; char *fake; } GaTestHome;
GaTestHome	*ga_test_home_new	(gboolean with_git, gboolean with_gh);
	/* temporary HOME, XDG_CONFIG_HOME, GH_CONFIG_DIR; PATH is bin alone, which links git to the real
	 * one and gh to tests/fake-gh.sh when asked; GA_FAKE_DIR is fake; GIT_CONFIG_NOSYSTEM=1 */
void		 ga_test_home_free	(GaTestHome *home);	/* deletes it all */
void		 ga_test_set_fake	(GaTestHome *home, const char *name, const char *content);	/* a file in fake; NULL removes */
char		*ga_test_get_fake	(GaTestHome *home, const char *name);
gboolean	 ga_test_wait		(gboolean (*done) (gpointer), gpointer data, guint max_ms);	/* runs the main loop */
```

- [ ] **Step 1:** Write `tests/test-run.c`: `/run/output` (`/bin/sh -c 'echo out; echo err >&2; exit 3'` gives status 3, `out` "out\n", `err` "err\n"); `/run/missing` (argv[0] that is not there: NULL and an error); `/run/cancel` (`sleep 30`, cancelled: `G_IO_ERROR_CANCELLED`, within a second); `/run/find` (`sh` is found, `ga-no-such-program` is NULL); `/run/last-line` ("a\n\n  b  \n\n" gives "b", "" gives "").
- [ ] **Step 2:** Write the meson files so that `core` is a static library, each `tests/test-*.c` a test with `GA_FAKE_GH` and `G_TEST_SRCDIR` in its environment, and `Makefile` `test` is `meson setup build --werror` once, then `meson test -C build --print-errorlogs`. Run `make test`: it fails to compile.
- [ ] **Step 3:** Implement `ga-error.c`, `ga-run.c`, `ga-test.c`.
- [ ] **Step 4:** `make test` passes.
- [ ] **Step 5:** Message: `build: add the meson build and the program runner`.

### Task 2: What gh prints

**Files:** Create `src/core/ga-github.[ch]` (the types and the interface), `src/core/ga-gh-parse.[ch]`, `tests/test-gh-parse.c`.

**Interfaces — produces:**

```c
/* ga-github.h */
typedef struct {
	char *login; gboolean valid;	/* gh's state is "success" */
	char **scopes;			/* from "gist, read:org, repo" */
	char *token_source; gboolean in_keyring;	/* tokenSource is "keyring" */
} GaAccount;
typedef struct { gint64 id; char *login; char *name; char *email; } GaUser;	/* name, email: NULL when absent or "" */
GaAccount *ga_account_copy (const GaAccount *); void ga_account_free (GaAccount *);
GaUser *ga_user_copy (const GaUser *); void ga_user_free (GaUser *);

typedef void (*GaGithubPromptFunc) (const char *code, const char *uri, gpointer user_data);

G_DECLARE_INTERFACE (GaGithub, ga_github, GA, GITHUB, GObject)
/* Each is NAME_async (self, ..., GCancellable *, GAsyncReadyCallback, gpointer) with NAME_finish. */
ga_github_sign_in	(self, GaGithubPromptFunc, gpointer)	-> gboolean
ga_github_setup_git	(self)					-> gboolean
ga_github_get_account	(self)					-> gboolean, and GaAccount **account: NULL when signed out
ga_github_get_user	(self)					-> GaUser *
ga_github_sign_out	(self, const char *login)		-> gboolean

/* ga-gh-parse.h */
#define GA_GH_HOST "github.com"
#define GA_GH_DEVICE_URI "https://github.com/login/device"
gboolean   ga_gh_parse_login	(const char *text, char **code, char **uri);
GaAccount *ga_gh_parse_status	(const char *json, gboolean *found, GError **error);
	/* the active account of github.com; the first when none is active. found FALSE, and no error, when there is none */
GaUser	  *ga_gh_parse_user	(const char *json, GError **error);
```

- [ ] **Step 1:** Write `tests/test-gh-parse.c`:
  - `/parse/login/plain`: the three lines gh 2.108 printed (`! First copy your one-time code: A1B2-C3D4`, `Open this URL to continue in your web browser: https://github.com/login/device`) give `A1B2-C3D4` and that address.
  - `/parse/login/noise`: the same after the two clipboard-failure lines.
  - `/parse/login/no-address`: a code and no address gives `GA_GH_DEVICE_URI`.
  - `/parse/login/none`: no code gives FALSE; `1234-567` and `ABCDE-1234` are not codes; neither is a code inside a longer word.
  - `/parse/login/colour` (Review Focus 3): `\033[1mA1B2-C3D4\033[0m` gives the code; `A1B2-C3` alone gives FALSE and with `D4\n` appended gives TRUE.
  - `/parse/status/signed-in`: `{"hosts":{"github.com":[{"active":true,"login":"octo","state":"success","scopes":"gist, read:org, repo, workflow","tokenSource":"keyring","gitProtocol":"https"}]}}` gives login `octo`, valid, four scopes, in the keyring.
  - `/parse/status/signed-out`: `{"hosts":{}}` and a hosts object with another host alone give found FALSE and no error.
  - `/parse/status/two`: two accounts, the second active: the second. None active: the first.
  - `/parse/status/bad`: state `error` gives valid FALSE; tokenSource `GH_TOKEN` or a path gives in_keyring FALSE; text that is not JSON gives `GA_ERROR_PARSE`.
  - `/parse/user`: `{"login":"octo","id":583231,"name":"The Octocat","email":null}` gives id 583231, name set, email NULL; `"name":""` gives NULL; no `login` or no `id` gives `GA_ERROR_PARSE`.
- [ ] **Step 2:** `make test` fails to compile.
- [ ] **Step 3:** Implement. The code is a token that is exactly four ASCII letters or digits, `-`, four more, once escape sequences are removed and the text is split at whitespace and `:`, `,`, `;`. A last token that the text does not end after (no whitespace follows it) is not taken yet.
- [ ] **Step 4:** `make test` passes.
- [ ] **Step 5:** Message: `feat(core): read what gh prints`.

### Task 3: The identity offer and the profiles file

**Files:** Create `src/core/ga-identity.[ch]`, `src/core/ga-profile.[ch]`, `tests/test-identity.c`, `tests/test-profile.c`.

**Interfaces — produces:**

```c
/* ga-identity.h */
typedef struct { char *name; char *email; } GaIdentity;		/* NULL: git has none */
GaIdentity *ga_identity_new (const char *name, const char *email); copy; free
typedef struct { char *name; char **emails; } GaIdentityOffer;	/* emails[0] is the noreply address */
char		*ga_identity_noreply	(gint64 id, const char *login);	/* "583231+octo@users.noreply.github.com" */
GaIdentityOffer	*ga_identity_offer	(const GaUser *user);		/* name: the user's, or the login */
void		 ga_identity_offer_free	(GaIdentityOffer *offer);
char		*ga_identity_clean	(const char *value, gboolean is_email, GError **error);
	/* trimmed; GA_ERROR_INVALID when empty, when it has a line break or another control character,
	 * and for an email with no "@" or with a space */

/* ga-profile.h */
typedef struct {
	char *id; char *name; char *email; char *github_login; gint64 github_id;
	char **folders; char **organizations;
} GaProfile;
GaProfile *ga_profile_copy (const GaProfile *); void ga_profile_free (GaProfile *);
char	*ga_profile_id_from_name (const char *name);	/* "Work, Inc." -> "work-inc"; "" -> "profile" */

G_DECLARE_FINAL_TYPE (GaProfileStore, ga_profile_store, GA, PROFILE_STORE, GObject)
GaProfileStore	*ga_profile_store_new		(const char *path);	/* NULL: USER_CONFIG_DIR/tare-git-accounts/profiles.conf */
gboolean	 ga_profile_store_load		(GaProfileStore *, GError **);	/* no file: TRUE and empty */
const char	*ga_profile_store_get_problem	(GaProfileStore *);	/* why the last load failed, or NULL */
GPtrArray	*ga_profile_store_get_profiles	(GaProfileStore *);	/* GaProfile *, in the file's order; not the caller's */
const GaProfile	*ga_profile_store_get_active	(GaProfileStore *);
const GaProfile	*ga_profile_store_find_login	(GaProfileStore *, const char *login);	/* ASCII case ignored */
void		 ga_profile_store_put		(GaProfileStore *, const GaProfile *, gboolean make_active);
gboolean	 ga_profile_store_remove	(GaProfileStore *, const char *id);
gboolean	 ga_profile_store_save		(GaProfileStore *, GError **);
gboolean	 ga_profile_store_file_has_profile (const char *path);	/* a quick read, for the start at login */
```

The file is the design's: group `git-accounts` with `version=1` and `active=ID`, and one group `profile ID` for each. The store keeps the `GKeyFile` it loaded and changes it in place, so keys it does not know survive a save. The folder is made with mode 0700 and the file written with `g_file_set_contents`.

- [ ] **Step 1:** Write `tests/test-identity.c`: `/identity/noreply`; `/identity/offer` (a name and a public email: the name, and two emails with the noreply one first; no name: the login; no email, or one equal to the noreply address: one email); `/identity/clean` (Review Focus 4: `"  Zoë \"Z\" O'Neil  "` comes back trimmed and whole; `"a\nb"`, `""`, `"   "` and `"a\tb"` are `GA_ERROR_INVALID`; emails `"a@b.c"` passes, `"ab.c"` and `"a @b.c"` do not).
- [ ] **Step 2:** Write `tests/test-profile.c`: `/profile/id`; `/profile/missing-file`; `/profile/round-trip` (put two, the second active, save, load in a new store: both, in order, the same fields, the second active; the file has mode 0600 or tighter and its folder 0700); `/profile/replace` (put with a known id replaces it); `/profile/remove` (removing the active one leaves no active; with one left, that one is active); `/profile/keeps-unknown` (a key `colour=red` in a profile's group, and a group `[later]`, are still in the file after a save); `/profile/newer` and `/profile/broken` (Review Focus 2: `version=2`, and a file of `not a key file`: load is FALSE with `GA_ERROR_PROFILES`, the store is empty, the problem is said, save is FALSE and the file's bytes are unchanged); `/profile/file-has-profile` (no file, an empty file, a file with one profile).
- [ ] **Step 3:** `make test` fails to compile. Implement both. `make test` passes.
- [ ] **Step 4:** Message: `feat(core): add the identity offer and the profiles file`.

### Task 4: git, and gh

**Files:** Create `src/core/ga-git.[ch]`, `src/core/ga-gh.[ch]`, `tests/fake-gh.sh`, `tests/test-git.c`, `tests/test-gh.c`.

**Interfaces — produces:**

```c
/* ga-git.h: each fails with GA_ERROR_GIT_MISSING when git is not in PATH */
ga_git_get_identity_async / _finish	-> GaIdentity *		/* git config --global --get user.name, user.email */
ga_git_set_identity_async (const char *name, const char *email, ...) / _finish -> gboolean	/* NULL: left as it is */
ga_git_uses_gh_async / _finish (res, gboolean *uses, error) -> gboolean
	/* a value of credential.https://github.com.helper has "gh auth git-credential" */

/* ga-gh.h */
G_DECLARE_FINAL_TYPE (GaGh, ga_gh, GA, GH, GObject)	/* implements GaGithub; GA_ERROR_GH_MISSING when gh is not in PATH */
GaGh	*ga_gh_new		(void);
void	 ga_gh_set_timeouts	(GaGh *, guint code_ms, guint expiry_ms);	/* defaults 30000 and 960000 */
```

`GaGh` runs, with `ga_run_launcher`:

| Method | Command | Result |
|---|---|---|
| sign_in | `gh auth login --hostname github.com --git-protocol https --web --clipboard=false --scopes workflow`, both outputs read as one | The prompt function is called once, when `ga_gh_parse_login` finds the code. Exit 0 is success |
| setup_git | `gh auth setup-git --hostname github.com` | |
| get_account | `gh auth status --json hosts` | `ga_gh_parse_status` |
| get_user | `gh api user` | `ga_gh_parse_user` |
| sign_out | `gh auth logout --hostname github.com --user LOGIN` | |

A sign-in that fails: no code after `code_ms` ends gh and gives `GA_ERROR_NO_CODE`; a failure whose text has `expired` or `timed out`, in any case, or gh still running `expiry_ms` after the code, gives `GA_ERROR_TIMED_OUT`; being cancelled ends gh and gives `G_IO_ERROR_CANCELLED`; anything else is `GA_ERROR_FAILED` with `ga_run_last_line` of what gh printed. At most 64 KiB of gh's output is kept. Dropping the last reference to the task's cancellable is not enough: the subprocess is sent `SIGTERM` on every one of these ends.

`tests/fake-gh.sh` is `gh` in the tests. It sets its own `PATH`, appends its arguments as one line to `$GA_FAKE_DIR/calls`, and its pid to `$GA_FAKE_DIR/pid` for `auth login`. The file `account` holds the signed-in login, or is absent. The file `mode` chooses how the next call behaves: `ok` (default), `login-no-code`, `login-fail` (prints `error: access_denied`, exit 1), `login-expire` (the code, then `failed to authenticate via web browser: This 'device_code' has expired. (expired_token)`, exit 1), `login-hang` (the code, then sleeps), `login-pieces` (the code in two writes 0.2 s apart), `setup-fail`, `user-fail`, `status-fail` (exit 1, nothing on standard output), `logout-fail`. `auth login` in mode `ok` prints the code `A1B2-C3D4`, waits 0.2 s and writes `account` as `octo`. `auth setup-git` runs `git config --global credential.https://github.com.helper '!gh auth git-credential'`. `auth status` prints the JSON for `account`, or the file `status.json` when it is there; `api user` prints `user.json`, or a default for `octo`, id 583231, name `The Octocat`, no email, and exits 4 when signed out.

- [ ] **Step 1:** Write `tests/test-git.c`, each in a `GaTestHome` with git: `/git/none` (no `~/.gitconfig`: both NULL); `/git/set-both` then read back, and the file is `~/.gitconfig`; `/git/set-one` (a name already there, only the email is given: the name is as it was); `/git/odd` (Review Focus 4: `Zoë "Z" O'Neil` and `a+b@users.noreply.github.com` read back byte for byte); `/git/uses-gh` (FALSE, then TRUE after the fake's `setup-git`); `/git/missing` (no git in PATH: `GA_ERROR_GIT_MISSING` from all three).
- [ ] **Step 2:** Write `tests/test-gh.c`: `/gh/sign-in` (the prompt is called once with `A1B2-C3D4` and the address, before the end; TRUE; `calls` has the exact command line above); `/gh/sign-in/pieces`; `/gh/sign-in/no-code` (with `code_ms` 300: `GA_ERROR_NO_CODE`, and the pid in `pid` is gone); `/gh/sign-in/fail` (`GA_ERROR_FAILED`, message `error: access_denied`); `/gh/sign-in/expire` (`GA_ERROR_TIMED_OUT`); `/gh/sign-in/expiry-timer` (mode `login-hang`, `expiry_ms` 300: `GA_ERROR_TIMED_OUT`, pid gone); `/gh/sign-in/cancel` (mode `login-hang`, cancelled after the prompt: `G_IO_ERROR_CANCELLED`, pid gone); `/gh/account` (signed out: found FALSE; signed in: `octo`); `/gh/account/fail` (mode `status-fail`: an error, not "signed out"); `/gh/user`; `/gh/setup-git` and `/gh/setup-git/fail`; `/gh/sign-out` (the account file is gone, `calls` has `--user octo`); `/gh/missing` (no gh in PATH: `GA_ERROR_GH_MISSING` from each).
- [ ] **Step 3:** `make test` fails to compile. Write `fake-gh.sh`; `shellcheck tests/fake-gh.sh && shfmt -d tests/fake-gh.sh` is clean. Implement `ga-git.c` and `ga-gh.c`. `make test` passes.
- [ ] **Step 4:** Message: `feat(core): drive git and gh`.

### Task 5: The session

**Files:** Create `src/core/ga-session.[ch]`, `tests/test-session.c`.

**Interfaces — consumes** Tasks 2 to 4. **Produces:**

```c
typedef enum {
	GA_STATE_LOADING, GA_STATE_TOOL_MISSING, GA_STATE_SIGNED_OUT, GA_STATE_SIGNING_IN,
	GA_STATE_FOUND_ACCOUNT, GA_STATE_SETTING_UP, GA_STATE_CHOOSING_IDENTITY, GA_STATE_SIGNED_IN
} GaState;

G_DECLARE_FINAL_TYPE (GaSession, ga_session, GA, SESSION, GObject)
GaSession	*ga_session_new			(GaGithub *github, GaProfileStore *store);
/* signal "changed": after anything below changed */
GaState		 ga_session_get_state		(GaSession *);
const char	*ga_session_get_missing_tool	(GaSession *);	/* "git" or "gh" in TOOL_MISSING; git is named first */
const char	*ga_session_get_code		(GaSession *);	/* NULL until gh printed it */
const char	*ga_session_get_uri		(GaSession *);
const GaAccount	*ga_session_get_account		(GaSession *);	/* FOUND_ACCOUNT and after */
const GaUser	*ga_session_get_user		(GaSession *);	/* CHOOSING_IDENTITY */
const GaIdentity *ga_session_get_identity	(GaSession *);	/* what git has now; never NULL, its fields can be */
gboolean	 ga_session_get_git_uses_gh	(GaSession *);
const GError	*ga_session_get_error		(GaSession *);	/* the last failure; cleared by the next action */
GaProfileStore	*ga_session_get_store		(GaSession *);

void	ga_session_refresh		(GaSession *);	/* reads gh, git and the file again; does nothing in SIGNING_IN, SETTING_UP, CHOOSING_IDENTITY */
void	ga_session_sign_in		(GaSession *);	/* from SIGNED_OUT, FOUND_ACCOUNT or SIGNED_IN */
void	ga_session_use_account		(GaSession *);	/* from FOUND_ACCOUNT, and from SIGNED_IN to set git up again */
void	ga_session_change_identity	(GaSession *);	/* from SIGNED_IN */
void	ga_session_apply_identity	(GaSession *, const char *name, const char *email);	/* NULL keeps git's */
void	ga_session_cancel		(GaSession *);	/* leaves SIGNING_IN, SETTING_UP or CHOOSING_IDENTITY; no error is set */
void	ga_session_sign_out		(GaSession *);
```

A refresh decides the state as the design's table "When gh and the file disagree" does. In order: git or gh not in PATH gives TOOL_MISSING; gh failing gives the state it had, or SIGNED_OUT from LOADING, with the error set and the file untouched; no account and a profile removes the profile and saves; an account with no profile for its login gives FOUND_ACCOUNT; else SIGNED_IN.

`sign_in` goes SIGNING_IN, then SETTING_UP (`setup_git`, `get_account`, `get_user`), then CHOOSING_IDENTITY. `use_account` starts at SETTING_UP. `change_identity` goes SETTING_UP with `get_user` alone. A failure in SIGNING_IN or SETTING_UP sets the error and refreshes. `apply_identity` cleans both values with `ga_identity_clean`, and on a bad one sets the error and stays; else it writes git, reads git back, puts the profile (the id of the profile that has this login, or `personal`; the name and email git now has; active), saves, and goes SIGNED_IN. Disposing the session cancels whatever runs.

- [ ] **Step 1:** Write `tests/test-session.c`, each in a `GaTestHome`, waiting on "changed" with `ga_test_wait`:
  - `/session/signed-out`, `/session/git-missing`, `/session/gh-missing`, `/session/both-missing` (names git).
  - `/session/sign-in`: SIGNED_OUT, `sign_in`, SIGNING_IN with a code, SETTING_UP, CHOOSING_IDENTITY with user `octo` and identity both NULL; `apply_identity ("The Octocat", "583231+octo@users.noreply.github.com")`; SIGNED_IN; git has both, `git_uses_gh` is TRUE, the file has profile `personal`, active, with login `octo` and id 583231.
  - `/session/keep-identity`: git already has `Old Name` and `old@example.org`; after the sign-in, `apply_identity (NULL, NULL)`: git is unchanged and the profile has the old values. Then `apply_identity ("New", NULL)` after `change_identity`: the name alone changed.
  - `/session/bad-identity`: `apply_identity ("a\nb", NULL)` sets `GA_ERROR_INVALID`, stays in CHOOSING_IDENTITY, git is untouched.
  - `/session/no-code`, `/session/fail`, `/session/expire`: back in SIGNED_OUT with `GA_ERROR_NO_CODE`, `GA_ERROR_FAILED` and gh's line, `GA_ERROR_TIMED_OUT`.
  - `/session/cancel`: mode `login-hang`; `cancel` in SIGNING_IN gives SIGNED_OUT, no error, pid gone.
  - `/session/dispose` (Review Focus 1): mode `login-hang`; the session is unreffed once the code is there; the pid is gone within a second.
  - `/session/found-account`: gh has `octo`, no file: FOUND_ACCOUNT, and `calls` has no `setup-git`; `use_account` leads to CHOOSING_IDENTITY, and now it has.
  - `/session/setup-fail`: mode `setup-fail` after a sign-in: FOUND_ACCOUNT with the error.
  - `/session/abandoned`: `cancel` in CHOOSING_IDENTITY after a first sign-in gives FOUND_ACCOUNT, and no profile was written.
  - `/session/sign-out`: SIGNED_IN, `sign_out`: SIGNED_OUT, the file has no profile, git still has the name and the email.
  - `/session/account-gone`: a profile in the file and gh signed out: SIGNED_OUT and the profile removed.
  - `/session/gh-fails` (Review Focus 5): a profile in the file and mode `status-fail`: the error is set and the profile is still in the file.
  - `/session/invalid`: `status.json` with state `error`: SIGNED_IN, and the account is not valid.
  - `/session/locked-file`: a `version=2` file and gh signed in: FOUND_ACCOUNT; after `use_account` and `apply_identity` the error is `GA_ERROR_PROFILES`, git has the identity, and the file's bytes are unchanged.
- [ ] **Step 2:** `make test` fails to compile. Implement. `make test` passes.
- [ ] **Step 3:** Message: `feat(core): add the session that holds the state`.

### Task 6: The tray

**Files:** Create `src/tray/meson.build`, `src/tray/ga-dbus-menu.[ch]`, `src/tray/ga-status-item.[ch]`, `tests/test-dbus-menu.c`, `tests/test-status-item.c`.

**Interfaces — produces:**

```c
/* ga-dbus-menu.h */
typedef enum { GA_MENU_MARK_NONE, GA_MENU_MARK_OFF, GA_MENU_MARK_ON } GaMenuMark;	/* OFF and ON are a radio */
typedef struct { const char *action; const char *label; gboolean enabled; GaMenuMark mark; } GaMenuEntry;	/* action NULL: a separator */
G_DECLARE_FINAL_TYPE (GaDbusMenu, ga_dbus_menu, GA, DBUS_MENU, GObject)
GaDbusMenu *ga_dbus_menu_new	(void);
gboolean ga_dbus_menu_export	(GaDbusMenu *, GDBusConnection *, const char *path, GError **);
void	 ga_dbus_menu_unexport	(GaDbusMenu *);
void	 ga_dbus_menu_set_entries (GaDbusMenu *, const GaMenuEntry *entries, gsize n);	/* copied; nothing is sent when they are the same */
/* signal "activated" (const char *action) */

/* ga-status-item.h */
G_DECLARE_FINAL_TYPE (GaStatusItem, ga_status_item, GA, STATUS_ITEM, GObject)
GaStatusItem *ga_status_item_new	(GDBusConnection *, const char *id, const char *icon_name, const char *title);
GaDbusMenu   *ga_status_item_get_menu	(GaStatusItem *);
void	      ga_status_item_set_enabled (GaStatusItem *, gboolean enabled);	/* FALSE at first */
/* properties, with notify: "watcher-present" (watched from the start, enabled or not), "registered" */
gboolean      ga_status_item_get_watcher_present (GaStatusItem *);
gboolean      ga_status_item_get_registered (GaStatusItem *);
char	     *ga_status_item_take_token	(GaStatusItem *);	/* the last ProvideXdgActivationToken, once; or NULL */
/* signal "activate": Activate or SecondaryActivate was called */
```

The item is the object `/StatusNotifierItem` on the given connection, with the menu at `/StatusNotifierItem/Menu`, and registers by calling `RegisterStatusNotifierItem ("/StatusNotifierItem")` on `org.kde.StatusNotifierWatcher` at `/StatusNotifierWatcher`. Enabled and with a watcher it exports and registers; it registers again each time the watcher's name gets an owner; not enabled, or with no watcher, it is not exported.

`org.kde.StatusNotifierItem`: properties `Category` "ApplicationStatus", `Id`, `Title`, `Status` "Active", `WindowId` 0, `IconName`, `IconThemePath` "", `OverlayIconName` "", `AttentionIconName` "", `ToolTip` ("", [], title, ""), `ItemIsMenu` false, `Menu`; methods `Activate (ii)`, `SecondaryActivate (ii)`, `ContextMenu (ii)`, `Scroll (is)`, `ProvideXdgActivationToken (s)`; signals `NewTitle`, `NewIcon`, `NewAttentionIcon`, `NewOverlayIcon`, `NewToolTip`, `NewStatus (s)`.

`com.canonical.dbusmenu`: properties `Version` 3, `TextDirection` "ltr", `Status` "normal", `IconThemePath` []; methods `GetLayout`, `GetGroupProperties`, `GetProperty`, `Event`, `EventGroup`, `AboutToShow` (false), `AboutToShowGroup`; signals `ItemsPropertiesUpdated`, `LayoutUpdated`, `ItemActivationRequested`. The root is id 0 with `children-display` "submenu"; entry i has id i + 1 and the properties `label`, `enabled`, `visible`, and `type` "separator" or `toggle-type` "radio" with `toggle-state` 0 or 1. `set_entries` raises the revision and emits `LayoutUpdated (revision, 0)`. `Event (id, "clicked", ...)` on an enabled entry emits "activated"; an id that is not there is the error `org.freedesktop.DBus.Error.InvalidArgs`, and a separator or a disabled entry does nothing.

- [ ] **Step 1:** Write `tests/test-dbus-menu.c` on a `GTestDBus` bus, with a second connection as the bar: `/menu/layout` (three entries, one a separator, one marked ON: `GetLayout (0, -1, [])` gives revision, the root and three children with the properties above); `/menu/update` (`LayoutUpdated` arrives with a higher revision; the same entries again send nothing); `/menu/click` (`Event (2, "clicked")` emits "activated" with that entry's action; `EventGroup` too); `/menu/bad-click` (id 99: the error; a separator and a disabled entry: nothing emitted); `/menu/group-properties` and `/menu/property`; `/menu/version` (the property `Version` is 3).
- [ ] **Step 2:** Write `tests/test-status-item.c`, with a stand-in watcher in the test that owns the name and records each `RegisterStatusNotifierItem` with its sender: `/item/no-watcher` (enabled: not registered, watcher-present FALSE, and `/StatusNotifierItem` is not there); `/item/register` (registered once, with the path and the item's unique name; `GetAll` has the properties above and `Menu` is the menu's path, which answers `GetLayout`); `/item/watcher-late` (enabled first, the watcher after: registered, both notifies); `/item/watcher-restarts` (the watcher's name is released and owned again: registered twice in all, and FALSE between); `/item/disable` (unexported, `registered` FALSE; the watcher is still seen); `/item/activate` (`ProvideXdgActivationToken ("tok")` then `Activate (0, 0)`: "activate" is emitted and `take_token` gives "tok" once, then NULL).
- [ ] **Step 3:** `make test` fails to compile. Implement. `make test` passes.
- [ ] **Step 4:** Message: `feat(tray): add the status notifier item and its menu`.

### Task 7: The application and the window

**Files:** Create `src/app/meson.build`, `src/app/main.c`, `src/app/ga-application.[ch]`, `src/app/ga-window.[ch]`, `src/app/ga-identity-page.[ch]`, `src/app/ga-preferences.[ch]`, `data/meson.build`, the four data files and two icons, `po/*`. Modify `Makefile` (`run`).

**Interfaces — consumes** `GaSession` and `GaStatusItem`. Produces the program. No automated test: the widgets are built in C, not from `.ui` files, so a wrong name is a compile error.

`GaApplication` (`AdwApplication`, `G_APPLICATION_HANDLES_COMMAND_LINE`, option `--background`):

- One `GaSession` with a `GaGh` and the default store, and one `GaStatusItem` on the application's own connection, id `dev.tareos.GitAccounts`, icon `dev.tareos.GitAccounts-symbolic`.
- The item is enabled when `status-icon` is true. Its entries follow the session: one for each profile, `NAME (LOGIN)`, marked ON for the active one, or `Sign In…` when there is none; a separator; `Open Git Accounts`; `Quit`. A profile's entry does nothing in version 1. `Sign In…`, `Open Git Accounts` and "activate" show the window, giving it the item's token with `gtk_window_set_startup_id`. `Quit` quits.
- It holds itself (`g_application_hold`) exactly while `status-icon` is true, the store has a profile, and the item is registered, was registered before, or the 30-second wait for a watcher that a `--background` start begins is still running. Every change of one of the four releases or takes the hold.
- `--background` on a first instance shows no window: with `ga_profile_store_file_has_profile` false or the setting off it returns at once, which ends the app. On a second instance it does nothing. Without it, the window is shown.
- Closing the window destroys it. With no hold, that ends the app.
- Actions `app.preferences`, `app.about`, `app.quit` (Ctrl+Q).

`GaWindow` (`AdwApplicationWindow`, 460 by 620) shows one page for the session's state, and an `AdwBanner` with the session's error: the message for `GA_ERROR_NO_CODE` is "GitHub could not be reached. Check the network and try again.", for `GA_ERROR_TIMED_OUT` "The sign-in ran out of time. Try again.", and for the others the error's own. It calls `ga_session_refresh` when it becomes the active window.

| State | Page |
|---|---|
| LOADING, SETTING_UP | A spinner, with "Setting up git…" in SETTING_UP |
| TOOL_MISSING | "Git is not installed" or "GitHub CLI is not installed"; "Install the package “git”/“gh”, then try again."; **Try Again** |
| SIGNED_OUT | "Sign in to GitHub"; "Git and the GitHub CLI on this computer will use your account."; **Sign In** |
| SIGNING_IN | Before the code: a spinner, "Contacting GitHub…". With it: the design's sketch. **Copy Code and Open GitHub** copies and opens the address with `GtkUriLauncher`; **Cancel** |
| FOUND_ACCOUNT | "GitHub CLI is already signed in as LOGIN"; "Git Accounts can set git up to use this account."; **Use This Account** |
| CHOOSING_IDENTITY | `GaIdentityPage` |
| SIGNED_IN | Group "GitHub account": the login; where the token is kept, "GNOME Keyring" or, with a warning icon, gh's own word for it; when the account is not valid, "The sign-in is no longer valid" and **Sign In Again**. Group "Git identity": name, email, **Change…**; "git uses GitHub CLI for github.com", or the warning "git is not set up to use GitHub CLI" with **Set Up**. **Sign Out**, which asks in an `AdwAlertDialog`: "Sign out of GitHub?", "LOGIN is signed out of GitHub CLI and its token is revoked. Your name and email stay in git." |

`GaIdentityPage` takes the offer and git's identity. For the name and for the email it shows a group of radio rows: "Keep NAME", selected, only when git has one; then what GitHub offers, the noreply address first and selected when git has no email, described as "Keeps your address private"; then, for the email, "Another address" with a field. The name offered can be edited. **Apply** calls `ga_session_apply_identity` with NULL for each "Keep", and cannot be pressed while the chosen value is refused by `ga_identity_clean`. **Cancel** calls `ga_session_cancel`.

`GaPreferences` (`AdwPreferencesDialog`): one `AdwSwitchRow`, "Show icon in the top bar", "Keeps Git Accounts running in the background and starts it when you log in", bound to `status-icon`. With no watcher it cannot be changed and its subtitle is "Nothing on this computer shows status icons."

Data: the desktop file has `Exec=tare-git-accounts`, `Icon=dev.tareos.GitAccounts`, `Categories=GNOME;GTK;Development;RevisionControl;`, `StartupNotify=true`, `DBusActivatable=false`. The autostart file is installed as `/etc/xdg/autostart/dev.tareos.GitAccounts.desktop`, with `Exec=tare-git-accounts --background`, `NoDisplay=true`, `X-GNOME-Autostart-enabled=true`. The metainfo is a `desktop-application` with the ID, the licences `CC0-1.0` and `MIT`, a `<description>` of two paragraphs, `<launchable>`, the developer `dev.tareos` named Tare, the homepage and bug tracker on GitHub, `<content_rating type="oars-1.1"/>`, and a release 0.1.0. The symbolic icon is one 16-pixel shape drawn with `currentColor`-style fills that the theme recolours.

- [ ] **Step 1:** Write the data files and `make check` (Task 8, Step 1, can come first): the validators pass on them.
- [ ] **Step 2:** Implement the four sources. `make test` still builds everything with `--werror`.
- [ ] **Step 3:** Run it under Broadway (`gtk4-broadwayd :7 &`, `GDK_BACKEND=broadway BROADWAY_DISPLAY=:7`), in a `GaTestHome`-like environment with the fake gh, for each state: no GLib or GTK warning is printed.
- [ ] **Step 4:** Message: `feat(app): add the window, the settings and the top-bar icon`.

### Task 8: check, the package, the workflows, the README

**Files:** Modify `Makefile`, `.github/workflows/check.yml`, `.github/workflows/release.yml`. Create `build-aux/deb.sh`, `build-aux/debian/*`, `README.md`.

- [ ] **Step 1:** `make check`: on a `dev/v*` branch the version of `meson.build` is the branch's, as Tare Store's `Makefile` does it; `shellcheck` and `shfmt -d` on every `*.sh`; `appstreamcli validate --no-net` on the metainfo; `desktop-file-validate` on both desktop files; `glib-compile-schemas --strict --dry-run data`.
- [ ] **Step 2:** `make dist` writes `dist/tare-git-accounts-VERSION.tar.xz` from `HEAD`, as Tare Store's does. `make deb` runs `build-aux/deb.sh`, which copies the files git tracks or would track into a folder `tare-git-accounts-VERSION`, moves `build-aux/debian` to `debian`, runs `dpkg-buildpackage -b -us -uc` with `DEB_BUILD_OPTIONS=noautodbgsym`, and leaves the one `.deb` in `dist`. It builds the working tree, not `HEAD`, so that it works before a commit.
- [ ] **Step 3:** The packaging: `debhelper-compat (= 14)`, `--buildsystem=meson`, `Architecture: linux-any`, `Depends: ${shlibs:Depends}, ${misc:Depends}, gh, git`, `Recommends: gnome-keyring`; `Build-Depends` has what `make test` needs, `git` and `dbus-daemon`, marked `<!nocheck>`. The package build runs the tests. `make deb` then `lintian dist/*.deb` has no error.
- [ ] **Step 4:** `check.yml`: the job `check` runs in the container `debian:testing`. It installs `git`, `ca-certificates` and `make` before the checkout, then what the packaging asks for with `apt-get build-dep` on a copy that has `debian/`, then the lint tools; it runs `make check`, `make test`, `make deb` and `lintian`. `release.yml` gets Tare Store's `build` job, with this project's archive name. `actionlint` on both.
- [ ] **Step 5:** `README.md`: what it is, how to build, test and run it, how a release is made, and that Tare packages it. For developers of Tare.
- [ ] **Step 6:** Install the package and go through the design's "Done" list with the owner.
- [ ] **Step 7:** Message: `build: add the checks, the Debian packaging and the workflows`.
