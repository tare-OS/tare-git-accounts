# Git Accounts: design

Status: approved by the owner on 2026-12-31.

## Why

A new account on Tare has no `~/.gitconfig` and no GitHub sign-in. Setting both up takes a terminal and four commands. GNOME Online Accounts has no GitHub provider and upstream declined one. [Git Identity Manager](https://github.com/phricardo/Git-Identity-Manager) does the job, but it is a web page in a Tauri window, is not in Debian and is idle. Git Accounts does what it does, as a GNOME app that Tare packages.

## Goals

For version 1, with one account:

1. Sign in to GitHub from the window: the one-time code is shown, the browser opens, and the window follows the sign-in to its end.
2. After it, git uses gh as its credential helper, and the global `user.name` and `user.email` are set, with the GitHub noreply address offered first. A name or email that git already has is never replaced unless the user chooses to.
3. The window shows the signed-in account and the git identity, and signs out.
4. A missing git or gh, a failed sign-in and a sign-in that ran out of time are each said in words.
5. An icon in the top bar lists the profiles, marks the active one and opens the window. A setting turns it off.
6. The app is one Debian package, built on Debian testing from a release archive, and listed by Tare Store when installed.
7. Versions 2 and 3 fit without a new settings file or a new shape of the code.

## Not in this work

- Version 2: several profiles, a profile for a folder, switching the account, the diagnostics view.
- Version 3: a profile for an organization, the list of organizations, the `read:org` scope and single sign-on.
- SSH keys, commit signing, hosts other than github.com, an Online Accounts provider, self-updating, administering organizations.
- Tare's side: the pin in `packages/sources.conf`, a build script like `packages/store.sh`, the image and `install.sh`. That is a change in Tare, after the first release here.
- Translations. The strings are marked for gettext; version 1 ships English alone.

## It has failed if

- the app keeps, prints or logs a token;
- a name or email that git had is replaced without the user choosing it;
- a sign-in that failed or ran out of time leaves the window waiting;
- the window's code runs git or gh itself;
- `make test` needs a network or a GitHub account, or reads or writes the developer's own `~/.gitconfig`, gh configuration or keyring;
- the app does not start, or stays running unseen, where nothing draws status icons.

## Today

The repository has its defaults: `LICENSE`, a `Makefile` whose `check` and `test` only print, and the Check, Codacy and Release workflows. Check runs both targets on `ubuntu-latest`, which has libadwaita 1.5; Debian testing has 1.10. The Release workflow publishes a release with no file.

Tare Store is the model for a compiled package: `make dist` writes `tare-store-VERSION.tar.xz`, its Release workflow attaches it, the packaging is in `build-aux/debian` and makes one package, and `meson.build` has the version on a line of its own.

## Approaches

Sizes are rough. All of version 1 is about 45 files and 4,500 lines of C: the three layers below, their tests, the data files, the packaging and the workflows. It adds no privileged surface: no polkit action, no root, no setuid. Its public surface is one name on the session bus, one file in `/etc/xdg/autostart`, and what git and gh write for the user.

**The top-bar icon.**

- **A. Our own StatusNotifierItem and menu, with GDBus.** Chosen by the owner on 2026-12-31. Two files and their tests, about 700 lines, no new dependency. The top bar reads `com.canonical.dbusmenu` and nothing else, so this is the one that works.
- **B. `libayatana-appindicator-glib`**, which Debian testing has (2.0.3) and which needs GLib alone. Less code here, about 100 lines. Rejected: it exports its menu as a GMenuModel (`org.gtk.Menus`), and Tare's top bar would show the icon with no menu.
- **C. `libayatana-appindicator3`.** Rejected: GTK 3, which cannot be loaded beside GTK 4.

**Where the check runs.**

- **A. The Check job in a container of Debian testing.** Proposed. One workflow file. `apt-get build-dep` reads the packaging, so `make test` compiles the whole app and the job also builds the package. It costs a minute or two of apt for each run. The job keeps its id, `check`.
- **B. On the Ubuntu runner, the core alone**, behind a meson option. No container, but the window and the package are never built before a release. Rejected.

**Starting at login.**

- **A. The package ships `/etc/xdg/autostart/ID.desktop`**, which starts the app with `--background`. The app then quits at once unless the icon is on and a profile exists. Proposed. One data file. Nothing is written in a home folder, the default holds before the app is first opened, and the file goes with the package. It costs one short process at each login where the icon is off.
- **B. The app writes `~/.config/autostart/ID.desktop`** when the switch is on. One more source file. Nothing runs at login when it is off, but "on by default" starts only after the first launch, and the file outlives the package.
- **C. The Background portal.** Rejected: it ends in the same file as B, through more parts.

**The profiles file.**

- **A. A key file**, read and written by GLib. Proposed. One source file. A profile is one group; its folders and organizations are lists. It can be read and repaired by hand.
- **B. JSON**, with json-glib, which the app has anyway for gh's output. Same size. It nests better, and nothing here needs nesting.

## The application

| | |
|---|---|
| Name | Git Accounts |
| Application ID | `dev.tareos.GitAccounts`, under Tare's domain, as the polkit actions of `tare-sources` are |
| Program | `/usr/bin/tare-git-accounts` |
| Package | `tare-git-accounts`, one package, `Architecture: linux-any` |
| Depends on | `git`, `gh`, and the libraries the build links. Recommends `gnome-keyring` |
| Built with | C, GTK 4, libadwaita, json-glib, libsoup, meson |

Three layers, each a folder of `src`, each linked only to what it names:

| Layer | Linked to | What it does |
|---|---|---|
| `core` | GLib, GIO, json-glib | Runs git and gh, reads what they print, holds the state: tools missing, signed out, signing in, choosing the identity, signed in. Reads and writes the profiles file. Everything is asynchronous, and one object says when the state changed |
| `tray` | GIO | The StatusNotifierItem and its menu. Knows nothing of git or gh: it is given entries and says which was clicked |
| `app` | GTK 4, libadwaita, libsoup, the two above | The application, the window, the settings. Shows the core's state and calls it. libsoup is for the accounts' pictures alone |

The GitHub side of the core is behind one small interface: sign in, sign out, the account, its details. gh is its one implementation. A source that takes its token from Online Accounts would be a second, with nothing above it changed.

The app is single-instance. It runs with or without a window: `--background` starts it with none, and activating it shows the window.

## The window

A sidebar and a page, in libadwaita's own widgets and colours, so light, dark and the accent are the system's. Beyond libadwaita's own buttons the accent is in three places: a ring around the picture of the account in use, the code of a sign-in, and a short bar beside the sidebar's open page. The look is Git Identity Manager's, cut down to what version 1 has. A narrow window shows the sidebar and the page in turn.

```
 ┌ Git Accounts      ≡ ┬──────────────── Profiles ───────────────── – □ × ┐
 │ ▸ Profiles          │  Active Account                                  │
 │   Diagnostics       │  ┌──────────────────────────────────────────┐    │
 │   Settings          │  │ (AL)  Ada Lovelace              [Active] │    │
 │                     │  │       ada-lovelace                       │    │
 │                     │  └──────────────────────────────────────────┘    │
 │                     │  Profiles                                        │
 │                     │  ┌──────────────────────────────────────────┐    │
 │                     │  │ Profile        Commits as         Status │    │
 │                     │  │ (AL) Ada L…    Ada Lovelace     [Active] ⋮    │
 │                     │  │      ada-lo…   12345+ada-lovel…          │    │
 │                     │  └──────────────────────────────────────────┘    │
 └─────────────────────┴──────────────────────────────────────────────────┘
```

- **Profiles**: the account that gh has signed in, and one line for each profile, with what its commits say. Signed out, the card says so and has "Sign In". An account that gh has and the file does not is shown as "Not set up", with "Use This Account" and "Sign Out". A sign-in that GitHub no longer takes has "Sign In Again". A card with "Set Up" appears only when git is not set up to use gh. The ⋮ of a profile has "Change Name and Email…" and "Sign Out". Version 1 has no "Add profile": there is one account.
- **Diagnostics**: one line for each thing the app depends on, with a mark that says whether it holds: git installed and gh installed, each with its version, the sign-in, where gh keeps it, git's use of gh for github.com, and the name and email of commits. Where the app can put a line right, the line has the button. It is a small start of version 2's diagnostics view.
- **Settings**: the switch of the top-bar icon, and About.
- A sign-in, the wait while git and gh are run, and the choice of the name and email are a dialog over the window. Closing the dialog, or the window, leaves them.
- What failed last is a banner under the header, with "Dismiss"; a profiles file that cannot be used is said there too.
- git or gh missing takes the Profiles page, with which package to install and "Try Again".

The picture of an account is asked of `https://github.com/LOGIN.png`, by the login alone and with nothing of the sign-in, as a browser would with nobody signed in. It is kept in `~/.cache/tare-git-accounts/avatars` for a week. Until it comes, and without a network, the avatar shows the login's initial. It is the only thing the app itself asks of the network; everything else is gh's.

## Signing in

The core runs `gh auth login --hostname github.com --git-protocol https --web --clipboard=false --scopes workflow`, with no standard input and without colours. gh prints the code and the address on standard error and then waits for GitHub. The core finds the code by its shape, `XXXX-XXXX`, not by gh's wording.

`--scopes workflow` is not in the brief. At a terminal gh adds that scope when it sets git up itself; without a terminal it does not, and GitHub then refuses a push that changes a file in `.github/workflows`. Git Identity Manager asks for it too.

```
 ┌───────────── Sign In to GitHub ───────── × ─┐
 │                                             │
 │              A1B2-C3D4   [Copy]             │
 │                                             │
 │   Enter this code on github.com to let      │
 │   this computer use your account.           │
 │                                             │
 │       [ Copy Code and Open GitHub ]         │
 │                  Cancel                     │
 └─────────────────────────────────────────────┘
```

- gh opens no browser without a terminal, so the app does, on the button: the code is seen and copied before the browser covers it.
- No code within 30 seconds: the sign-in is stopped and the window says GitHub could not be reached. gh ends by itself when the code expires, after 15 minutes: the window says the sign-in ran out of time. Cancel stops gh, and so does closing the dialog or the window. Any other failure shows gh's own last line.
- gh does not outlive the app: the kernel ends it when the app quits or is killed while gh waits (`PR_SET_PDEATHSIG`).
- When gh ends well, the core runs `gh auth setup-git --hostname github.com`, then `gh api user`, and the window goes on to the identity. The profile is written when the identity is settled, with the name and email that git was left with.

## The identity

From `gh api user` come the name, the login, the number and the public email. The window offers:

- **Name**: GitHub's name, or the login when the account has none.
- **Email**: `ID+LOGIN@users.noreply.github.com`, selected. Then the public email, when there is one, and a field for another.

When git has neither a name nor an email, one button writes both with `git config --global`. When it has either, the window shows what git has beside what GitHub offers, with "Keep" selected, and replaces only what the user switches to "Replace". git is read and written only through `git config --global`, which follows `GIT_CONFIG_GLOBAL` and `~/.config/git/config`.

## Signed in

The Profiles page shows the account, from `gh auth status --json hosts`, the active account of github.com, and git's name and email beside it. Diagnostics says where gh keeps the token, with a warning when that is not the keyring, and whether git uses gh for github.com. All of it is read again each time the window gets the focus, since a terminal can change it, and so are the versions, from `git --version` and `gh --version`: an upgrade can come while the app runs. A tool that does not say its version is shown as installed, with none.

"Sign Out" asks first, then runs `gh auth logout --hostname github.com --user LOGIN`, which also revokes the token, and removes the profile from the file. The name and email stay in git, and so does the credential helper: gh may have other accounts, and a later sign-in needs it again. Other accounts that gh may have are not shown in version 1, and are left alone.

## When gh and the file disagree

gh says who is signed in; the file never does. When the app starts, or the window gets the focus:

| gh | The file | The window |
|---|---|---|
| No account | No profile | Sign in |
| An account | No profile for it | "GitHub CLI is already signed in as LOGIN", with "Use This Account". Nothing is written before the click; then `setup-git`, the account's details and the identity, as after a sign-in. This is also where a sign-in that was left at the identity step comes back to |
| An account | Its profile | Signed in |
| An account whose token gh calls bad | Its profile | Signed in, with "The sign-in is no longer valid" and "Sign In Again" |
| No account | A profile | Sign in. The profile is removed |

## The top-bar icon

The app owns an `org.kde.StatusNotifierItem` object, registers it with `org.kde.StatusNotifierWatcher`, and gives a `com.canonical.dbusmenu` menu. The icon is named, `dev.tareos.GitAccounts-symbolic`, and is a symbolic icon, so the bar colours it. It is Git's logo, the one-colour logomark as git-scm.com gives it, by Jason Long under CC BY 3.0; About, the README and the package's copyright file name him and the licence, and say that the app is not the Git project's.

```
 ● Miguel Mariz (mordilloSan)      one entry for each profile; ● is the active one
 ──────────────────────────
   Open Git Accounts
   Quit
```

Signed out, the first entry is "Sign In…". In version 1 there is one profile, and clicking it does nothing; version 2 makes a click switch. In Tare's top bar a click opens the menu and a double click opens the window. The bar hands the app an activation token before either, through `ProvideXdgActivationToken`, which the app uses to raise its window.

The setting is a GSettings key, `status-icon`, true by default, shown as a switch on the Settings page. So Tare can change the default with an override, as it does for other apps.

- **On**: the icon is there while the app runs. Closing the window keeps the app when the file has a profile. At login the app starts in the background when a profile exists.
- **Off**: no icon. Closing the window quits. The start at login quits at once. An icon that a bar already has is not taken off the bus, since a bar keeps the icon of an item that only leaves: the item says its status is `Passive`, which hides it, and `Active` when the switch is on again.
- **No watcher on the bus**: the app runs as with the setting off. The switch cannot be changed and says "Nothing on this computer shows status icons." The app watches the bus name, so the icon appears when a watcher does.
- **A watcher that is late, or leaves**: started at login, the app waits 30 seconds for a watcher, since the shell's extensions can come after it, and quits if none came. Once it has shown its icon it stays when the watcher leaves, as when the shell restarts, and registers again when one is back.
- **At login no gh is run**: the menu comes from the profiles file. gh and git are asked when the window opens.

The menu's entries get new numbers each time the menu changes, so a click on a menu that the bar drew before the change is refused, not taken for another entry. A `_` in a name is sent as `__`, since the bar reads one as a mnemonic. `IconThemePath` names the app's own folder, `/usr/share/tare-git-accounts/icons`, which has the one icon file in it. The bar then looks in that folder alone, and with no icon theme there it finds only a file that lies in the folder itself; a folder laid out as a theme, as `share/icons` is, gave the bar's three-dot placeholder when the app ran from the tree.

## The profiles file

`~/.config/tare-git-accounts/profiles.conf`, a key file, written whole and atomically:

```ini
[git-accounts]
version=1
active=personal

[profile personal]
name=Miguel Mariz
email=12345+mordilloSan@users.noreply.github.com
github-login=mordilloSan
github-id=12345
folders=
organizations=
```

The file holds what git and gh cannot: which identity goes with which account, which profile is the active one, and later the rules. A profile has a name of its own, and two profiles can have the same GitHub account: one account with another email for an organization is the usual case of version 3. So gh's active account cannot say which profile is active, and the file does. Version 1 writes one profile, named `personal`, and reads the list. Whether the app stays in the background and starts at login is read from this file alone, so a login runs no gh.

## Versions 2 and 3

Not built. What version 1 leaves ready:

- Each profile gets a file of its own, `~/.config/tare-git-accounts/NAME.gitconfig`, with its `[user]`. The app keeps one block at the end of the file git calls global, `~/.gitconfig` unless `GIT_CONFIG_GLOBAL` or `~/.config/git/config` says another, between two comment lines, and writes only inside it. The block has to stay last: `git config --global` can add a section after it, whose values would then win. So the app puts the block back at the end after each of its own writes, and the diagnostics view shows when something after it wins.
- The block has the folder rules first, `includeIf "gitdir:FOLDER/"`, the shorter path before the longer, and then the organization rules, `includeIf "hasconfig:remote.*.url:..."`, one for the HTTPS form and one for each SSH form, `git@github.com:ORG/**` and `ssh://git@github.com/ORG/**`. git takes the last value it reads. So **an organization rule wins over a folder rule, a deeper folder over a shallower one, and any rule over the global identity.** The remote says whose repository it is, wherever it was cloned.
- Switching is `gh auth switch --hostname github.com --user LOGIN`, when the profile's account is not gh's active one, then the profile's name and email as the global ones, and `active` in the file. The menu entry and the core's "active profile" are already there.
- The diagnostics view asks git: `git -C REPO config --show-origin user.email`.
- Organizations come from `gh api user/orgs`. The scopes are already read from `gh auth status`, so a missing `read:org` is known before asking, and `gh auth refresh --scopes read:org` is the same code-and-browser flow as the sign-in.

## Packaging and release

As Tare Store: `meson.build` has the version on its own line, `make dist` writes `dist/tare-git-accounts-VERSION.tar.xz` from the commit, and the packaging is in `build-aux/debian`. `make deb` builds the package from that archive, in `dist`. The Release workflow gets the store's build job, so a release has its archive.

The package installs the program, `dev.tareos.GitAccounts.desktop` with `Categories=GNOME;GTK;Development;RevisionControl;`, the metainfo with a `<description>`, the settings schema, the app's icon and its symbolic one, the autostart file, and `LICENSE`.

No code is taken from Git Identity Manager, so its notice is not needed. If that changes while building, its copyright line goes in `LICENSE` and in `build-aux/debian/copyright`.

## Tests

- **`make check`**: shellcheck and shfmt on the scripts, `appstreamcli validate --no-net` on the metainfo, `desktop-file-validate`, the schema compiled strictly, and, on a release branch, the version of `meson.build` against the branch's.
- **`make test`**: builds everything with warnings as errors and runs `meson test`.
  - What gh prints: the code and address, among other lines and without them; the status, signed in and out; the account's details, with and without a name or a public email.
  - The identity: nothing set, one set, both set, kept and replaced.
  - The profiles file: written, read back, an unknown version, a broken file.
  - Whole flows, with a stand-in `gh` that is a script and the real `git`, in a temporary home: a sign-in to its end, no code, a failure, running out of time, cancelling, signing out, git missing, gh missing.
  - The tray, on a private bus with a stand-in watcher: registered, the menu's layout, a click, a click on a menu that has changed, the watcher leaving and coming back, no watcher, the icon switched off and on.
  - gh ending when the app does, with the test run once more as the app that ends.
- The window has no automated test. The owner's list under Done is its test.

## Decisions

Made by the owner, in the brief: a rewrite in C with GTK 4 and libadwaita, built with meson; git and gh as subprocesses; no token kept by the app; one package from a release archive; the StatusNotifierItem protocol with a dbusmenu menu; the icon on by default.

Made by the owner on 2026-12-31: the application ID, `dev.tareos.GitAccounts`; the top-bar icon is built in version 1, with the one profile, and switching comes with version 2. The brief had it both ways. The tray is our own two D-Bus interfaces, not `libayatana-appindicator-glib`.

Made by the owner on 2026-12-31, after seeing the first window and three mock-ups: the window is a sidebar in GNOME's own look, with two sections on the Profiles page, and a Diagnostics page in version 1. The first release is 1.0.0, from the branch `dev/v1.0.0`.

Made by the owner on 2026-12-31, on seeing the bar: the top-bar icon is Git's logo. The app's own icon, in the app grid, is as it was.

Made while writing this, for the owner to overrule:

- The Check job runs in a container of Debian testing and also builds the package.
- The start at login is a file of the package, and the app quits at once when it has nothing to show.
- The app stays in the background, and starts at login, only when the file has a profile. A user who never signed in has no icon, and signing out removes the profile.
- The sign-in asks for the `workflow` scope, which the brief's command does not.
- An account that gh already has is taken only on a click, "Use This Account".
- Two profiles can have the same GitHub account, so the file names the active profile.
- Signing out leaves the credential helper in git's configuration.
- Started at login, the app waits 30 seconds for a watcher.
- The menu has "Quit": with the icon on, nothing else ends the app.
- The browser opens on a button, not by itself.
- The tray setting is in GSettings; the profiles are in a key file, in `~/.config/tare-git-accounts`.
- The profiles' git files will be in that folder too, not in the home folder as Git Identity Manager's are.
- An organization rule wins over a folder rule.
- The program is `tare-git-accounts`. `git-accounts` would also be a git subcommand, `git accounts`.
- The accounts' pictures are asked of github.com by the app itself, with libsoup, and kept for a week.
- An icon that is switched off says it is passive; it is not taken off the bus.
- gh is ended by the kernel when the app ends during a sign-in.

## Known limits

- gh has one active account for the whole computer. In version 2 a folder's profile will set the name and email of a commit there, but a push is made by gh's active account, whichever folder it is from. Version 2 has to say so, or find a way round it.
- gh's wording can change. The code is found by its shape and the address has a default, but a gh that prints no code at all ends in the 30-second message.
- The app sees a watcher, not a top bar. A watcher that draws nothing gives an app that runs with no icon; the window still opens from the app grid.
- Git's trademark policy, read on 2026-12-31, has no clause for the logo as another program's icon. It allows the marks to refer to Git, and forbids a use that is "likely to cause confusion as to the identity of the Git Project" or "indicates a greater degree of association between you and the Git Project than actually exists". The app says in About that it is not the project's; whether that is enough is Software Freedom Conservancy's to say, at trademark@sfconservancy.org.
- A bar may show a passive item in a list of hidden ones, as Plasma's does, where Tare's shows nothing. The icon is gone from every bar when the app quits.
- The picture is of whoever has the login on github.com. An account of GitHub Enterprise Managed Users has none there, and keeps its initial.

## Checked while writing this

- gh 2.108.0, without a terminal: it prints the code and `https://github.com/login/device` on standard error, does not wait for Enter, with standard input closed or left open, and does not open the browser. Without `--clipboard=false` it also tries the clipboard and prints two lines of failure.
- `gh auth logout` revokes the token: its help has `--no-revoke`, to "remove local credentials without revoking the GitHub CLI OAuth token".
- Not checked, since it needs a whole sign-in: that a sign-in without a terminal lacks the `workflow` scope. The first sign-in from the window will show it, in `gh auth status`.
- Signed out, `gh auth status --json hosts` prints `{"hosts":{}}` and ends with 0; `gh api user` ends with 4 and `gh auth setup-git` with 1.
- Signed in, each account of that JSON has `login`, `active`, `state`, `scopes`, `tokenSource` and `gitProtocol`.
- `libayatana-appindicator-glib2` 2.0.3 exports its menu with `g_dbus_connection_export_menu_model` and has no dbusmenu in it. Its own example, run in a Tare session: the top bar showed the icon, asked its menu for `com.canonical.dbusmenu.GetLayout`, and was answered "No such interface". Ubuntu's extension, which the top bar copies at its latest commit, has an open request for that support, #597.
- Tare Topbar's tray is Ubuntu's AppIndicator extension. It reads `IconName`, `IconThemePath` and `Menu`, loads symbolic icons as symbolic, and has the interface files of the watcher, the item and `com.canonical.dbusmenu` alone. It calls `ProvideXdgActivationToken` before `Activate` and before a menu click. It stays on at the lock screen, so its watcher does not leave when the screen locks.
- Tare Topbar hides an item whose `Status` is `Passive`, and reads the status again on `NewStatus`. It drops an item when the name that registered it leaves the bus, or when a call to it fails; an item that only left its path keeps its icon until something makes the bar call it.
- The bar's lookup, run outside the shell with the shell's own `St.IconTheme`: a folder that has only `hicolor/symbolic/apps/NAME.svg` and no `index.theme` gives nothing; a folder that has `NAME.svg` itself gives the file, as symbolic.
- The bar's loading of the icon, with the shell's own `load_symbolic` in white: the file loads and every opaque pixel comes out white. A first version of the file, with its comment ahead of the `svg` element, did not load ("Unrecognized image file format"), so the comment is inside the element.
- Debian testing has git 2.53, gh 2.108.0, GTK 4.24, libadwaita 1.10, libsoup 3.8 and meson 1.12.
