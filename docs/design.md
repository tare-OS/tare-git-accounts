# Git Accounts: design

Status: approved by the owner on 2026-12-31. Several profiles and the repository check were added to it the same day, after the first release was checked and before it was made; those parts wait for the owner.

## Why

A new account on Tare has no `~/.gitconfig` and no GitHub sign-in. Setting both up takes a terminal and four commands. GNOME Online Accounts has no GitHub provider and upstream declined one. [Git Identity Manager](https://github.com/phricardo/Git-Identity-Manager) does the job, but it is a web page in a Tauri window, is not in Debian and is idle. Git Accounts does what it does, as a GNOME app that Tare packages.

## Goals

For version 1:

1. Sign in to GitHub from the window: the one-time code is shown, the browser opens, and the window follows the sign-in to its end.
2. After it, git uses gh as its credential helper, and the global `user.name` and `user.email` are set, with the GitHub noreply address offered first. A name or email that git already has is never replaced unless the user chooses to.
3. The window shows the signed-in account and the git identity, and signs out.
4. A missing git or gh, a failed sign-in and a sign-in that ran out of time are each said in words.
5. An icon in the top bar lists the profiles, marks the active one and opens the window. A setting turns it off.
6. The app is one Debian package, built on Debian testing from a release archive, and listed by Tare Store when installed.
7. Several accounts can be signed in, each with a profile of its own. One is in use at a time, and a click on another, in the window or in the top bar's menu, switches to it.
8. Diagnostics checks a repository: the name and email git would use in it, where they are from, and who a push would be made as.

## Not in this work

- A profile for a folder or for an organization, the list of organizations and single sign-on. "Rules by folder and by organization" has what is known of them.
- SSH keys, commit signing, hosts other than github.com, an Online Accounts provider, self-updating, administering organizations.
- Tare's side: the pin in `packages/sources.conf`, a build script like `packages/store.sh`, the image and `install.sh`. That is a change in Tare, after the first release here.
- Translations of version 1.0.0, which ships English alone. 1.1.0 has 47: see "Translations".

## It has failed if

- the app keeps, prints or logs a token;
- a name or email that git had is replaced without the user choosing it, or is lost: a switch replaces them, and what was there stays in the profile it belonged to, for as long as its account is signed in;
- a switch leaves gh on one account and git with the name and email of another, and the window does not say so;
- the password or token in a remote's address is shown;
- a sign-in that failed or ran out of time leaves the window waiting;
- the window's code runs git or gh itself;
- `make test` needs a network or a GitHub account, or reads or writes the developer's own `~/.gitconfig`, gh configuration or keyring;
- the app does not start, or stays running unseen, where nothing draws status icons.

## Today

The repository has its defaults: `LICENSE`, a `Makefile` whose `check` and `test` only print, and the Check, Codacy and Release workflows. Check runs both targets on `ubuntu-latest`, which has libadwaita 1.5; Debian testing has 1.10. The Release workflow publishes a release with no file.

Tare Store is the model for a compiled package: `make dist` writes `tare-store-VERSION.tar.xz`, its Release workflow attaches it, the packaging is in `build-aux/debian` and makes one package, and `meson.build` has the version on a line of its own.

## Approaches

Sizes are rough. All of version 1 is about 45 files and 4,500 lines of C: the three layers below, their tests, the data files, the packaging and the workflows. It adds no privileged surface: no polkit action, no root, no setuid. Its public surface is one name on the session bus, one file in `/etc/xdg/autostart`, and what git and gh write for the user. Several profiles and the repository check touch about 25 of those files, tests and documents counted, and add two; the surface stays as it is.

**Several accounts.**

- **A. Profiles and switching**, as Git Identity Manager has them. Chosen by the owner on 2026-12-31. One profile is in use, for the whole computer: gh's active account and git's global name and email. It is the size given above. Its cost: a commit made in a repository of work while the personal profile is in use is a personal one, until the user switches.
- **B. A rule by the owner of the repository.** git reads another name and email where a remote is `github.com/OWNER/…` (`includeIf "hasconfig:remote.*.url:…"`), and asks gh for that account's token for such an address (`credential.https://github.com/OWNER.helper`, with `gh auth token --user LOGIN`). Commits and pushes are then right wherever a repository was cloned, with no switching; `gh` itself still acts as the active account. About 8 files more, and a block that the app keeps in git's global file. Tried with made-up values, and it holds. Not chosen: more than is needed now.
- **C. A rule by folder** (`includeIf "gitdir:…"`), with the same helper for pushes. The size of B. Work has to be kept under one folder.
- **D. The app as git's credential helper**, in place of the helper line of B and C. Rejected: a new way to start the program, through which a token passes.

**The top-bar icon.**

- **A. Our own StatusNotifierItem and menu, with GDBus.** Chosen by the owner on 2026-12-31. Two files and their tests, about 700 lines, no new dependency. The top bar reads `com.canonical.dbusmenu` and nothing else, so this is the one that works.
- **B. `libayatana-appindicator-glib`**, which Debian testing has (2.0.3) and which needs GLib alone. Less code here, about 100 lines. Rejected: it exports its menu as a GMenuModel (`org.gtk.Menus`), and Tare's top bar would show the icon with no menu.
- **C. `libayatana-appindicator3`.** Rejected: GTK 3, which cannot be loaded beside GTK 4.

**Where the check runs.**

- **A. The Check job in a container of Debian testing.** Proposed. One workflow file. `apt-get build-dep` reads the packaging, so `make test` compiles the whole app and the job also builds the package. It costs a minute or two of apt for each run. The job keeps its id, `check`.
- **B. On the Ubuntu runner, the core alone**, behind a meson option. No container, but the window and the package are never built before a release. Rejected.

**Starting at login.**

- **A. The package ships `/etc/xdg/autostart/ID.desktop`**, which starts the app with `--background`. The app then quits at once unless the icon and the start at login are on and a profile exists. Proposed. One data file. Nothing is written in a home folder, the default holds before the app is first opened, and the file goes with the package. It costs one short process at each login where either is off. That process also asks a new user the question below.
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
| `core` | GLib, GIO, json-glib | Runs git and gh, reads what they print, holds the state: tools missing, signed out, signing in, choosing the identity, switching, signed in. Reads and writes the profiles file. Everything is asynchronous, and one object says when the state changed |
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
 │                     │  Profiles                                   [+]  │
 │                     │  ┌──────────────────────────────────────────┐    │
 │                     │  │ Profile        Commits as         Status │    │
 │                     │  │ (AL) Ada L…    Ada Lovelace     [Active] ⋮    │
 │                     │  │      ada-lo…   12345+ada-lovel…          │    │
 │                     │  │ (AW) Ada L…    Ada Lovelace     [Switch] ⋮    │
 │                     │  │      ada-at…   ada@work.example          │    │
 │                     │  │ (O)  other-…   Not set up  [Use This A…] ⋮    │
 │                     │  └──────────────────────────────────────────┘    │
 └─────────────────────┴──────────────────────────────────────────────────┘
```

- **Profiles**: the account that gh has as the active one, and one line for each profile, with what its commits say, and for each account that gh has and the file does not. Signed out, the card says so and has "Sign In" and, for the name and email alone, "Only Set Name and Email…". The profile in use says "Active"; another has "Switch". An account with no profile says "Not set up" and has "Use This Account". A sign-in that GitHub no longer takes has "Sign In Again". A card with "Set Up" appears only when git is not set up to use gh. The ⋮ of a profile has "Change Name and Email…" and "Sign Out"; the ⋮ of an account with no profile has "Sign Out". The "+" beside "Profiles" signs in another account.
- **Diagnostics**: one line for each thing the app depends on, with a mark that says whether it holds: git installed and gh installed, each with its version, the sign-in, where gh keeps it, git's use of gh for github.com, and the name and email of commits. Where the app can put a line right, the line has the button. Under them, what the folder button beside "Repository" found.
- **Settings**: the switches of the top-bar icon, of the start at login, of the check of git then and of the warning of an expired sign-in, and the full reset. About is in the main menu alone.
- **Shortcuts**: the main menu's "Keyboard Shortcuts", or Ctrl+?, lists them, in libadwaita's window for it, which needs 1.8. They cannot be changed. Ctrl+W closes the window, and Ctrl+Q quits, which takes the top-bar icon too. Ctrl+, opens Settings. F5 or Ctrl+R reads gh and git again. Ctrl+Shift+P switches to the next profile, in the order of the page, and after the last to the first; it opens Profiles, where the switch is seen. It passes over a profile whose sign-in GitHub no longer takes, and out of step it switches nothing. Under a dialog, Ctrl+, and Ctrl+Shift+P do nothing.
- A sign-in, the wait while git and gh are run, and the choice of the name and email are a dialog over the window. Closing the dialog, or the window, leaves them.
- What failed last is a banner under the header, with "Dismiss"; a profiles file that cannot be used is said there too.
- git or gh missing takes the Profiles page, with which package to install and "Try Again".

The picture of an account is asked of `https://github.com/LOGIN.png`, by the login alone and with nothing of the sign-in, as a browser would with nobody signed in. It is kept in `~/.cache/tare-git-accounts/avatars` for a week. Until it comes, and without a network, the avatar shows the login's initial. It is the only thing the app itself asks of the network; everything else is gh's.

## Signing in

The core runs `gh auth login --hostname github.com --git-protocol https --web --clipboard=false --scopes workflow,user:email`, with no standard input and without colours. gh prints the code and the address on standard error and then waits for GitHub. The core finds the code by its shape, `XXXX-XXXX`, not by gh's wording.

The two scopes are not in the brief. The first is `workflow`. At a terminal gh adds that scope when it sets git up itself; without a terminal it does not, and GitHub then refuses a push that changes a file in `.github/workflows`. Git Identity Manager asks for it too.

The second, `user:email`, lets the app read the account's email addresses, and change nothing. Without it GitHub tells only an email that the account made public, and most have none. Chosen by the owner on 2027-01-01, over having the user type the address. Its cost is one more line on GitHub's page of permissions.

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
- When gh ends well, the core runs `gh auth setup-git --hostname github.com`, then `gh api user` and `gh api user/emails`, and the window goes on to the identity. The profile is written when the identity is settled, with the name and email that git was left with.

## The identity

From `gh api user` come the name, the login, the number and the public email, and from `gh api user/emails` the primary one, when GitHub has verified it. The window offers:

- **Name**: GitHub's name, or the login when the account has none.
- **Email**: `ID+LOGIN@users.noreply.github.com`, selected. Then the account's own email, its primary one, with a note that anyone can see it in the commits; the public email, when it is another; and a field for any other.

The primary email is an extra: when it cannot be read, the window offers the rest and says nothing. That is so for an account signed in without `user:email`, by an earlier version or in a terminal, until `gh auth refresh -h github.com -s user:email` is run for it. GitHub can also be set to refuse a push that exposes a private email; the app does not read that setting.

When git has neither a name nor an email, one button writes both with `git config --global`. When it has either, the window shows what git has beside what GitHub offers, with "Keep" selected, and replaces only what the user switches to "Replace". git is read and written only through `git config --global`, which follows `GIT_CONFIG_GLOBAL` and `~/.config/git/config`.

That is so while no profile is in use, when what git has is nobody's yet. When a profile is in use, what git has is that profile's and stays in it, so the identity of a further profile has no "Keep": the window offers GitHub's values for the new account, and one button writes them.

**With no account.** Somebody who keeps their code elsewhere, or nowhere, needs the name and the email and no sign-in. Chosen by the owner on 2027-01-01, over profiles with no account: a profile stays one of an account. Signed out, "Only Set Name and Email…" beside "Sign In", and "Change…" in Diagnostics, open the same dialog with no offer of GitHub's: the person types both, or keeps what git has. They are written to git's global settings alone; there is no profile, gh is not set up, and the top-bar icon and the start at login, which need a profile, stay as they are without one. The card then says "Commits use NAME <EMAIL>.", and the button "Change Name and Email…". A later sign-in finds them as what git has, with "Keep" selected.

## Signed in

The Profiles page shows the accounts, from `gh auth status --json hosts`, which has every account of github.com and says which is the active one, and git's name and email beside the profile in use. Diagnostics says where gh keeps the token, with a warning when that is not the keyring, and whether git uses gh for github.com. All of it is read again each time the window gets the focus, since a terminal can change it, and so are the versions, from `git --version` and `gh --version`: an upgrade can come while the app runs. A tool that does not say its version is shown as installed, with none.

"Sign Out", of any account, asks first, then runs `gh auth logout --hostname github.com --user LOGIN`, which also revokes the token, and removes the profile from the file. The credential helper stays in git's configuration: gh may have other accounts, and a later sign-in needs it again.

When the account was the active one, gh makes another of its accounts the active one. A switch or a read asked while gh signs out waits for it. If that account has a profile, the app finishes as a switch to it, and the question says so before: "Signing out makes another account the active one, with its name and email." It says so when the account is the one in use and another account with a profile is left; gh chooses which account it goes on with, and the app does not know it before. If it has none, or no account is left, the name and email stay in git as they were. gh cannot be put back after a sign-out, so when the switch fails it is said, and the card is out of step.

## Full reset

The bin beside "Full Reset", on the Settings page, takes away all that the app and its sign-ins left. Chosen by the owner on 2027-01-01, as Git Identity Manager has it. It names the accounts and asks first, with "Cancel" as the default, then:

1. Reads gh again, and runs `gh auth logout --hostname github.com --user LOGIN` for every account it has, also one that was signed in at a terminal and has no profile. gh revokes the token and takes it out of the keyring: the app does not touch the keyring itself. The active account is the last, so gh never goes on with another.
2. Takes `user.name` and `user.email` out of git's global settings, whoever set them. Leaving them was the other way, and a little less to build; commits would go on with the old name after a "full" reset.
3. Deletes the profiles file, also one that cannot be used, which nothing else writes over.
4. Deletes the pictures that were kept, and shows the Profiles page, with the sign-in.

Unlike in Git Identity Manager, a sign-out that fails stops it short of steps 2 to 4: gh keeps a token that it could not revoke, as with no network. The other accounts are signed out all the same, the banner names the ones that are left and gives gh's reason, and their profiles stay, so that the reset can be asked again. When gh does not say who is signed in, nothing is taken away. When git fails, the file still goes, since its accounts have gone.

Accounts of other hosts, the credential helper in git's configuration and the settings of the top-bar icon, of the start at login, of the check of git and of the question to a new user stay as they are.

## Several profiles

gh can have several accounts of github.com signed in, and one of them is the active one, for the whole computer. Each account that was set up here has one profile: its name and email. One profile is in use at a time: its account is gh's active one, and its name and email are git's global ones. Commits, pushes and `gh` all follow it.

**What "in use" is.** The file's `active` names the profile whose name and email git has. It is in step when that profile's account is also gh's active one. At each read of gh and git, in this order:

1. When gh's active account has a profile with exactly the name and email git has, that profile is the one in use, whatever the file said. So a switch that was made in full, by the app before it was stopped or by hand in a terminal, is taken as made; only `active` is written.
2. Otherwise, when the profile in use is the one of gh's active account, the name and the email git has are written into it. One that git lacks leaves the profile's as it was. So a name changed with `git config --global` is that profile's from then on, and a switch away loses nothing: the switch back brings it again.
3. Otherwise it is out of step, or no profile is in use, and the app writes what git has nowhere.

**Adding.** The "+" beside "Profiles" is the sign-in again. gh asks nothing when it already has an account, and the account that signs in becomes its active one. Then come `setup-git`, the account's details and the identity. The new profile is then the one in use. It is named in the file from the login, with a number after it when that name is taken; a file that has `personal` keeps it.

When the browser signed in an account that already has a profile, none is added, and the app says: "LOGIN is already here. To add another account, choose it in the browser when GitHub asks who you are."

**Leaving.** What the app starts and does not finish leaves gh on the account it was on. A "+" sign-in that ends on an account that is already here, or a "+" sign-in or a "Use This Account" that is cancelled or fails once gh's active account has changed, makes the account before the active one again. The account that signed in stays signed in, on its line, with no profile. When there was no account before, there is none to go back to, and the account stays the active one, as it does today.

One case leaves gh on the new account: the dialog is left while git's name and email are being written. git can have the new name already, and with gh put back the profile before would take that name for its own at the next read. So gh stays, the card is out of step, and "Switch" on the profile before puts all of it back. When git refuses the email after it took the name, the app writes back what git had before it goes back to the choice.

**Switching.** "Switch" on a profile's line, or a click on its entry in the top bar's menu:

1. `gh auth switch --hostname github.com --user LOGIN`.
2. `git config --global user.name` and `user.email`, with the profile's. One that the profile lacks is unset, so that nothing of the profile before stays. They are written with `--replace-all`: a file can have a key twice, git then refuses to set one value over the two, and the name of the profile before would stay beside the new email.
3. `active` in the file.

The order is this one. When the second step fails, also half way, the app puts back what it changed, git's name and email as they were and gh's account, and the window says what failed. When the third fails it is said and nothing is put back: the next read finds the profile in use by its name and email. While a switch runs, the lines take no click and the one that was clicked shows that it is working; there is no dialog. A switch asked from the menu before the app has read gh, as after a start at login, reads it first. One that fails opens the window, which has the banner.

A profile whose sign-in GitHub no longer takes has "Sign In Again" where "Switch" would be. A switch to it asked from the menu fails, and says that. With no network gh cannot check any sign-in, which is not the same: every line is as usual, and a switch works, since gh and git make it on this computer alone. "Sign In Again" of an account that is not the active one ends with the active one as it was, and says nothing more.

**An account with no profile.** "Use This Account" makes it gh's active account when it is not, and goes on as after a sign-in: `setup-git`, the account's details, the identity.

**Changing the name and email.** Of the profile in use, as before: the dialog, then git and the profile. Of another, the dialog writes the profile alone, and git gets it at the next switch; it offers what the profile has, with "Keep what the profile has now" selected, beside GitHub's values. The details of an account that is not the active one come from `gh api users/LOGIN`, which has the same fields. Its primary email is not offered, since GitHub tells that of the active account alone.

**Out of step.** A terminal can run `gh auth switch`, or sign an account in or out. gh's active account is then not the account of the profile in use, and may have no profile at all. The app changes nothing by itself. The card of the active account says "Commits use NAME <EMAIL>, which is not LOGIN's". When the account has a profile the card has "Use LOGIN's Name and Email", which finishes the switch; when it has none, "Use This Account". Diagnostics has the same sentence and button, in place of its line of the name and email, under "Git and GitHub CLI are not on the same account". No line says "Active" then, the menu has no ●, and each profile has "Switch": on the profile of gh's account it finishes the switch, and on the one in use it brings gh back.

## When gh and the file disagree

gh says who is signed in; the file never does. When the app starts, or the window gets the focus:

| gh | The file | The window |
|---|---|---|
| No account | No profile | Sign in, or the name and email alone |
| An account | No profile for it | Its line says "Not set up", with "Use This Account". Nothing is written before the click. This is also where a sign-in that was left at the identity step comes back to |
| An account | Its profile | Its line |
| An account whose token GitHub refused | Its profile | Its line, with "The sign-in is no longer valid" and "Sign In Again" |
| An account, and GitHub was not reached | Its profile | Its line as usual. Diagnostics says "GitHub could not be reached to check the sign-in", with no mark of something wrong |
| No such account | A profile | The profile is removed. When it was the one in use, none is in use: the name and email stay in git, and the card is out of step |
| No account | Profiles | Sign in. The profiles are removed |
| The active account is not the one of the profile in use | | Out of step, as above |

## The top-bar icon

The app owns an `org.kde.StatusNotifierItem` object, registers it with `org.kde.StatusNotifierWatcher`, and gives a `com.canonical.dbusmenu` menu. The icon is named, `dev.tareos.GitAccounts-symbolic`, and is a symbolic icon, so the bar colours it. It is Git's logo, the one-colour logomark as git-scm.com gives it, by Jason Long under CC BY 3.0; About, the README and the package's copyright file name him and the licence, and say that the app is not the Git project's.

```
 ● Miguel Mariz (mordilloSan)      one entry for each profile; ● is the one in use
   Miguel Mariz (work-login)
 ──────────────────────────
   Open Git Accounts
   Quit
```

Signed out, the first entry is "Sign In…". A click on a profile that is not in use switches to it; on the one in use it does nothing. Accounts with no profile are not in the menu. In Tare's top bar a click opens the menu and a double click opens the window. The bar hands the app an activation token before either, through `ProvideXdgActivationToken`, which the app uses to raise its window.

The icon has two settings, each a GSettings key shown as a switch under "Background" on the Settings page: `status-icon`, true by default, and `start-at-login`, false until the person says yes. So Tare can change a default with an override, as it does for other apps. The icon and staying in the background are one setting: without the icon an app in the background would do nothing and could not be seen.

- **On**: the icon is there while the app runs. Closing the window keeps the app when the file has a profile.
- **Off**: no icon. Closing the window quits. The start at login quits at once, and its switch cannot be changed. An icon that a bar already has is not taken off the bus, since a bar keeps the icon of an item that only leaves: the item says its status is `Passive`, which hides it, and `Active` when the switch is on again.
- **Start at login**: when it is on, the icon is on and a profile exists, the app starts in the background at login. Otherwise it quits at once. It changes nothing for an app that is running.
- **The question**: the window asks "Start at Login?" once, with "Not Now" and "Start at Login", when an account has a profile, which for a new user is right after the first sign-in. Closing the question is a no. It is not asked while the icon is off or nothing shows icons, nor when the key has a value of the person's own, which a no writes too, or a default of true from an override. 1.0.0 started at login without asking: whoever comes from it is asked at the next window, and until then the app does not start at login.
- **No watcher on the bus**: the app runs as with the icon off. No switch under "Background" can be changed, and the icon's says "Nothing on this computer shows status icons." The app watches the bus name, so the icon appears when a watcher does.
- **A watcher that is late, or leaves**: started at login, the app waits 30 seconds for a watcher, since the shell's extensions can come after it, and quits if none came. Once it has shown its icon it stays when the watcher leaves, as when the shell restarts, and registers again when one is back.
- **The menu needs no gh at login**: it comes from the profiles file. gh is asked when the window opens, and git too, but for the two checks below.

The menu's entries get new numbers each time the menu changes, so a click on a menu that the bar drew before the change is refused, not taken for another entry. A `_` in a name is sent as `__`, since the bar reads one as a mnemonic. `IconThemePath` names the app's own folder, `/usr/share/tare-git-accounts/icons`, which has the one icon file in it. The bar then looks in that folder alone, and with no icon theme there it finds only a file that lies in the folder itself; a folder laid out as a theme, as `share/icons` is, gave the bar's three-dot placeholder when the app ran from the tree.

## The check of git at login

An app that starts at login, and stays, looks at git once: whether it is installed, whether its global settings can be read and have a name and an email, and whether it uses gh for github.com. When all is in order it says nothing. Otherwise it sends one notification, "Git needs attention", with the first of these that does not hold, and a click opens Diagnostics. It is sent again at each login until it is put right.

Its setting is the GSettings key `check-git`, true by default, shown as a switch under the one of the start at login. It is on by default since it is only for people who said yes to the start at login; while that is off, this switch cannot be changed. Whether GitHub still takes the sign-in is not part of it: that takes gh and the network, and has a check of its own.

## The warning of an expired sign-in

While the app keeps itself in the background, it runs `gh auth status` once an hour, and at once when it was started at login. When GitHub no longer takes the sign-in of a profile's account, the app sends one notification, "GitHub sign-in expired", which names the account, or each of them. A click opens the Profiles page, which has "Sign In Again". An account of gh with no profile is not warned of.

- **Expired, or not reached**: gh's `state` is `error` for both, and only its words differ. The app warns only when they have GitHub's answer, 401, and never for a computer with no network. When GitHub was not reached, as at a login before the network is up, it is asked again after five minutes.
- **Once**: a sign-in is warned of once, and again only when it was good in between or after the next login. The notification is taken away when the sign-in is good again at a check, and when the window opens.
- **It only reads**: it does not go through the session, so the window, the menu and the profiles stay as they are.
- **Not before it happens**: gh does not say when a sign-in will end, so the app cannot warn ahead.
- **The setting** is the GSettings key `check-sign-in`, true by default, a switch on the Settings page. It has an effect only with the icon, without which the app does not stay.

## The question to a new user

At login, when the file has no profile, the app sends one notification and ends:

```
 Set up git and GitHub?
 Sign in once, and git is ready to push and puts your name on your commits.
                                                                  [ Set Up ]
```

"Set Up", or a click beside it, opens the window, which has "Sign In".

- **Once**: whoever does not use git is not asked again. The app turns the GSettings key `setup-reminder`, true by default, off when it has sent the notification.
- **No switch**: who sees the Settings page has found the app, and needs no question. The key is there so that Tare can turn the question off with an override.
- **On its own**: it needs neither the icon nor the start at login, since the autostart file runs the app at each login anyway.
- **No git and no gh is run**: no profile is all it looks at. The package brings git and gh, so what a new user lacks is the sign-in. Somebody who set git up by hand is asked once too.
- **A file that cannot be used** is not "no profile": nothing is sent, and the window says what is wrong with it.
- **The click**: the app has ended by then, so the bus starts it, with `dbus-1/services/dev.tareos.GitAccounts.service` and `DBusActivatable=true` in the desktop file. So any program of the session can start the app by its name, as it can by its command; the app grid starts it this way too. An install outside the system's folders, as `make dev`'s, has no service file that the bus reads, so there a click opens nothing once the app has ended.
- Opening the window takes the notification away.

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

[profile work-login]
name=Miguel Mariz
email=miguel@work.example
github-login=work-login
github-id=67890
folders=
organizations=
```

The file holds what git and gh cannot: which name and email go with which account, and which profile git's own name and email belong to. `active` is that profile, and is empty when there are profiles and none is in use. An account has one profile. A file that has two for one account, made by hand, is read: the first is the account's, and the other is left in the file. `folders` and `organizations` are written empty and not used. Whether the app stays in the background and starts at login is read from this file alone, and so is the menu, so a login runs no gh.

## Checking a repository

Diagnostics has a folder button beside "Repository", "Check a Repository", which opens the folder chooser. For the folder that was chosen the core asks git, and gh nothing:

- `git -C FOLDER rev-parse --git-dir`: whether the folder is in a repository, one with no working tree too.
- `git -C FOLDER config --show-scope --show-origin --get user.name`, and the same for `user.email`: what git would use there, and the file it is from.
- `git -C FOLDER remote get-url --push origin`, or of the first remote when none is `origin`: the address a push goes to, which can be another than the one a fetch comes from.

The page shows the folder, the name and the email, each with where it is from, "this repository's own settings" or the file, and the remote with who a push would be made as. The name and the email are compared with the ones of the profile in use, the email without regard to capitals; with no profile in use they are shown with no mark. Under them it says what does not fit:

| What git says | What the page says |
|---|---|
| Not in a repository | So, and nothing more |
| A name or email that is not the one of the profile in use | Which it is, and where it is from |
| No name, or no email | That git has none there |
| A remote of github.com over HTTPS | "Pushes are made as LOGIN", gh's active account; nothing of the kind when git does not use gh for github.com, which the line above it says |
| A remote of github.com over HTTPS whose address has a name or a password in it | That the address has an account of its own, and nothing of who pushes: git then uses what the address has, and gh may not be asked |
| A remote of github.com over SSH, `git@github.com:…` or `ssh://git@github.com/…` | That pushes there use an SSH key, and not this sign-in |
| A remote of another host | That this sign-in is not used there |
| No remote | So |

A remote's address can have a name and a password or token in it, `https://NAME:TOKEN@github.com/…`. The core cuts that part out, the name too, before anything else has the address. It does so for an address git itself cannot use, since that is when a person comes to look: one that lost its `https://`, a token where `git@` would be, a password with a slash in it.

What was found stays on the page and is read again with the rest when the window gets the focus. It is not kept when the app ends.

## Rules by folder and by organization

Not built, and not planned. What is known, for the day they are asked for:

- git can read another name and email in the repositories under a folder, `includeIf "gitdir:FOLDER/"`, or in those with a remote of an owner, `includeIf "hasconfig:remote.*.url:https://github.com/OWNER/**"`, with one more for each SSH form. git takes the last value it reads, so a rule has to come after the global `[user]`.
- The credential helper is a setting too, so the file that a folder's rule names can have one of its own, and `[credential "https://github.com/OWNER"]` gives one to the addresses of an owner, with no rule at all. A helper that runs `gh auth token --user LOGIN` then makes a push from there as that account, whichever is the active one.
- `gh` itself has one active account, and no folder or remote changes that: `gh pr create` acts as the active account everywhere.
- Organizations come from `gh api user/orgs`, which needs the `read:org` scope, and one with single sign-on needs the sign-in allowed for it on GitHub.

## Packaging and release

As Tare Store: `meson.build` has the version on its own line, `make dist` writes `dist/tare-git-accounts-VERSION.tar.xz` from the commit, and the packaging is in `build-aux/debian`. `make deb` builds the package from that archive, in `dist`. The Release workflow gets the store's build job, so a release has its archive.

The package installs the program, `dev.tareos.GitAccounts.desktop` with `Categories=GNOME;GTK;Development;RevisionControl;`, the metainfo with a `<description>`, the settings schema, the app's icon and its symbolic one, the autostart file, the D-Bus service file, and `LICENSE`.

No code is taken from Git Identity Manager, so its notice is not needed. If that changes while building, its copyright line goes in `LICENSE` and in `build-aux/debian/copyright`.

## Translations

A language is a file `po/LANGUAGE.po` and its line in `po/LINGUAS`. The 47 of 1.1.0 were written by Claude in one go, and read by no native speaker: one who finds a mistake is right. They are the languages of Tare Store that could be written well; the others were left out: a wrong word about a token or a reset is worse than an English one. A text that is changed is shown in English until it is translated again.

"Login" is the start of the session on the computer, and "sign-in" is GitHub's. Many languages have one word for both, so there the first is worded as the start of the session, or names the computer.

## Tests

- **`make check`**: shellcheck and shfmt on the scripts, `appstreamcli validate --no-net` on the metainfo, `desktop-file-validate`, the schema compiled strictly, and, on a release branch, the version of `meson.build` against the branch's.
- **`make test`**: builds everything with warnings as errors and runs `meson test`.
  - What gh prints: the code and address, among other lines and without them; the status, signed in and out, with one account and with several; the account's details, with and without a name or a public email; its primary email, and none that is not verified.
  - The identity: nothing set, one set, both set, kept and replaced.
  - The profiles file: written, read back, an unknown version, a broken file, several profiles, none in use, two of one account.
  - Whole flows, with a stand-in `gh` that is a script and the real `git`, in a temporary home: a sign-in to its end, no code, a failure, running out of time, cancelling, signing out, git missing, gh missing.
  - Several accounts, the same way, with a stand-in `gh` that has several and switches: a second account added; the same account signed in again, and an add left at the identity, each with gh back where it was; "Sign In Again" of an account that is not the active one; a switch, and git's name and email after it; a switch to a profile with no email; a switch whose second step fails half way, and git and gh back where they were; a switch asked before gh was read; a switch to an account GitHub no longer takes; a switch with no network; a name changed in git, taken into the profile in use and into no other, and a name taken out of git, which empties none; gh switched from outside, nothing written, then finished, and then brought back; a switch made in full outside, found by its name and email; the account in use signed out with another left; a profile whose account gh no longer has.
  - A repository, with the real `git` in temporary folders: no repository; a name of the repository's own; no email; each kind of remote and none; a push address that is not the fetch one; an address with a name and a token in it, shown without them and with no word of who pushes.
  - The tray, on a private bus with a stand-in watcher: registered, the menu's layout, a click, a click on a menu that has changed, the watcher leaving and coming back, no watcher, the icon switched off and on.
  - The start at login, with the app itself on a private bus and a stand-in watcher: it stays with the start at login on, and ends by default, with the icon off and with no profile. The question to a new user, on a stand-in for the desktop's notifications: sent with its button when there is no profile, whatever the settings of the icon and the start at login say, and not again at the next login; not sent when it is off, when there is a profile, or when the file cannot be used. The check of git, with the real git: nothing said when all is in order or the check is off; a notification that opens Diagnostics with git missing, with no name and email, with no gh as the helper, and with settings git cannot read. The sign-ins, with the stand-in `gh`: a notification that opens Profiles for one that GitHub refused; nothing said of one that is good, of a GitHub that was not reached, or of an account with no profile; gh not run when the setting is off. GTK needs a display, so without one, as in the build of the package, this test is skipped. The Check job gives it one, with `xvfb-run`.
  - gh ending when the app does, with the test run once more as the app that ends.
- The window itself has no automated test. The owner's list under Done is its test.

## Decisions

Made by the owner, in the brief: a rewrite in C with GTK 4 and libadwaita, built with meson; git and gh as subprocesses; no token kept by the app; one package from a release archive; the StatusNotifierItem protocol with a dbusmenu menu; the icon on by default.

Made by the owner on 2026-12-31: the application ID, `dev.tareos.GitAccounts`; the top-bar icon is built in version 1, with the one profile, and switching comes with version 2. The brief had it both ways. The tray is our own two D-Bus interfaces, not `libayatana-appindicator-glib`.

Made by the owner on 2026-12-31, after seeing the first window and three mock-ups: the window is a sidebar in GNOME's own look, with two sections on the Profiles page, and a Diagnostics page in version 1. The first release is 1.0.0, from the branch `dev/v1.0.0`.

Made by the owner on 2026-12-31, on seeing the bar: the top-bar icon is Git's logo. The app's own icon, in the app grid, is as it was.

Made by the owner on 2026-12-31, once the first release was checked: several profiles with switching, as Git Identity Manager has them, and the repository check are in 1.0.0, which is not released before them. No rule by folder or by organization.

Made by the owner on 2027-01-01: the start at login has a setting of its own. The icon and staying in the background stay one. A new user is asked once, at login, whether to set git and GitHub up, without a look at git. That question has no switch on the Settings page. The app starts at login only for a person who said yes: a new user who ignores the first question has nothing started, and one who sets an account up is asked in the window. An app that starts at login also looks at git, which has a switch.

Made while writing the part of several profiles, for the owner to overrule:

- An account has one profile.
- The profile in use is the one git's name and email belong to. In step, the app writes into it what git has, and never an empty value.
- A profile goes with its account: when gh no longer has the account, signed out here or in a terminal, the profile is removed, with the name and email it had.
- A further profile's identity has no "Keep".
- What the app starts and does not finish leaves gh on the account it was on: an add that is cancelled, a sign-in that ends on an account that is already here, "Sign In Again" of an account that is not the active one.
- A switch that fails half way puts git and gh back.
- The repository check reads the address a push goes to, and does not say who pushes when the address has an account of its own.
- gh switched from a terminal is shown and not followed: nothing is written before a click.
- Signing out the account in use goes on to the account that gh then makes active.
- The menu switches on a click, and has profiles alone.
- A switch has no dialog.
- The address of a remote is shown without the name and password in it.

Made while writing this, for the owner to overrule:

- The Check job runs in a container of Debian testing and also builds the package.
- The start at login is a file of the package, and the app quits at once when it has nothing to show.
- The app stays in the background, and starts at login, only when the file has a profile. A user who never signed in has no icon, and signing out removes the profile.
- The sign-in asks for the `workflow` and `user:email` scopes, which the brief's command does not.
- An account that gh already has is taken only on a click, "Use This Account".
- Signing out leaves the credential helper in git's configuration.
- Started at login, the app waits 30 seconds for a watcher.
- The menu has "Quit": with the icon on, nothing else ends the app.
- The browser opens on a button, not by itself.
- The tray setting is in GSettings; the profiles are in a key file, in `~/.config/tare-git-accounts`.
- The program is `tare-git-accounts`. `git-accounts` would also be a git subcommand, `git accounts`.
- The accounts' pictures are asked of github.com by the app itself, with libsoup, and kept for a week.
- An icon that is switched off says it is passive; it is not taken off the bus.
- gh is ended by the kernel when the app ends during a sign-in.

## Known limits

- One profile is in use for the whole computer. A commit or a push made while the wrong one is in use is made as the wrong account; the top bar's menu says which is in use, and the repository check says it for a folder.
- A repository can have a name and email of its own, or the user's own `includeIf` in git's global file. The app does not change those; the repository check shows them.
- The repository check reads one remote, and not the settings of a repository that name another helper for it.
- A switch that fails half way puts git back and then gh. When git refuses that too, gh is put back all the same, and the profile before can then take the new name at the next read. It takes two refusals by git in a row.
- "Use This Account" that is left in the moment gh changes account can leave gh on that account; the card then says that the two are not of one account.
- "Set Up" on Diagnostics, pressed while gh and git are on different accounts, opens the choice of the name and email with words for a profile that is not in use, and "Apply" finishes the switch.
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
- gh 2.108.0 with two made-up accounts, in a settings folder of its own and with no keyring: the JSON has both, the active one first. `gh auth switch --hostname github.com --user LOGIN` asks nothing and ends with 0, also for the account that is already active; for one gh does not have it ends with 1 and "not logged in to github.com account LOGIN". Logging out the active one prints "Switched active account for github.com to" the other, which is then the active one. A sign-in started with an account already there prints the code at once and asks nothing.
- Not checked, since it needs two accounts and a browser: a second sign-in to its end, and a push as each account after a switch. They are the owner's first two tries of this part.
- git 2.53, with made-up values: the name, the email and the credential helper all follow `includeIf "gitdir:…"`; the name and email follow `includeIf "hasconfig:remote.*.url:…"`; and `[credential "https://github.com/OWNER"]` gives its helper to an address of that owner, also outside any repository, as a clone is.
- `libayatana-appindicator-glib2` 2.0.3 exports its menu with `g_dbus_connection_export_menu_model` and has no dbusmenu in it. Its own example, run in a Tare session: the top bar showed the icon, asked its menu for `com.canonical.dbusmenu.GetLayout`, and was answered "No such interface". Ubuntu's extension, which the top bar copies at its latest commit, has an open request for that support, #597.
- Tare Topbar's tray is Ubuntu's AppIndicator extension. It reads `IconName`, `IconThemePath` and `Menu`, loads symbolic icons as symbolic, and has the interface files of the watcher, the item and `com.canonical.dbusmenu` alone. It calls `ProvideXdgActivationToken` before `Activate` and before a menu click. It stays on at the lock screen, so its watcher does not leave when the screen locks.
- Tare Topbar hides an item whose `Status` is `Passive`, and reads the status again on `NewStatus`. It drops an item when the name that registered it leaves the bus, or when a call to it fails; an item that only left its path keeps its icon until something makes the bar call it.
- The bar's lookup, run outside the shell with the shell's own `St.IconTheme`: a folder that has only `hicolor/symbolic/apps/NAME.svg` and no `index.theme` gives nothing; a folder that has `NAME.svg` itself gives the file, as symbolic.
- The bar's loading of the icon, with the shell's own `load_symbolic` in white: the file loads and every opaque pixel comes out white. A first version of the file, with its comment ahead of the `svg` element, did not load ("Unrecognized image file format"), so the comment is inside the element.
- Debian testing has git 2.53, gh 2.108.0, GTK 4.24, libadwaita 1.10, libsoup 3.8 and meson 1.12.
