<div align="center">

<img src="media/tare-logo.svg" alt="Tare logo" width="160">

<h1>Git Accounts</h1>

<p>The GitHub accounts of <a href="https://github.com/tare-OS/tare"><b>Tare</b></a>, for GNOME.<br>
It signs you in, and sets up git and the GitHub CLI to use the account.</p>

<a href="https://github.com/tare-OS/tare-git-accounts/releases/latest"><img src="https://img.shields.io/github/v/release/tare-OS/tare-git-accounts?style=flat-square" alt="Latest release"></a>
<a href="https://github.com/tare-OS/tare-git-accounts/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/tare-OS/tare-git-accounts/ci.yml?branch=main&style=flat-square&label=CI" alt="CI status"></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-blue.svg?style=flat-square" alt="MIT license"></a>

<p>
<a href="#build-and-run"><b>Build and run</b></a> &nbsp;·&nbsp;
<a href="#layout"><b>Layout</b></a> &nbsp;·&nbsp;
<a href="https://github.com/tare-OS/tare-git-accounts/releases"><b>Releases</b></a> &nbsp;·&nbsp;
<a href="#license"><b>License</b></a>
</p>

</div>

> **Git Accounts is not part of GitHub or of the Git project,** and neither supports it. Please report problems with it [here](https://github.com/tare-OS/tare-git-accounts/issues), not to them.
>
> Git Accounts was developed with the help of generative AI. See [Use of AI](#use-of-ai).

After signing in from the window:

- `gh auth status` shows the account.
- `git push` over HTTPS works without a prompt, because git asks `gh` for the credential.
- `git config --global user.name` and `user.email` are set. The app offers GitHub's noreply address first, then your own email on GitHub, and never replaces a name or email without asking.

You can sign in more than one account, such as a personal and a work one. Each has a profile: its name and email. One profile is in use at a time, for the whole computer, and "Switch" puts another in use: `gh` changes to its account, and git gets its name and email. Nothing is set by folder or by organization.

The app stores no token. `gh` keeps it, in GNOME Keyring when there is one. An icon in the top bar shows the profile in use and keeps the app in the background; its menu lists the profiles, and a click on one switches to it. Once an account is set up, the app asks whether to start when you log in. While none is, it asks you once, with a notification at login, whether to set git and GitHub up. When it starts at login it also looks at git, and notifies you if something is wrong. While it is in the background it asks GitHub once an hour whether your sign-ins are still good, and notifies you if one expired. Settings has a switch for each of these.

The window has three pages: Profiles, with one line for each account and the name and email its commits carry; Diagnostics, which says in one line each whether git, `gh`, the sign-in and git's use of `gh` are in order, and which can check a repository of your choice: whose name and email a commit there would have, and who a push would be made as; and Settings, with those switches and a full reset, which signs out every GitHub account, removes the profiles and takes the name and email out of git.

If you do not use GitHub, you can set only the name and email of your commits, with no sign-in and no profile. The accounts it handles are on github.com only. The design is in [docs/design.md](docs/design.md).

## Build and run

The app is written in C with GTK 4, libadwaita and libsoup, and builds with meson against the libraries of Debian testing. [build-aux/debian/control](build-aux/debian/control) lists the packages the build needs.

| Command | What it does |
|---|---|
| `make dev` | Builds the app and runs it in your session with your own git and `gh`. Sign Out there signs you out of `gh`. |
| `make demo` | Runs the same app with a stand-in `gh` in a throwaway home. Nothing reaches GitHub, the keyring or `~/.gitconfig`, and the accounts show initials in place of pictures. |
| `make test` | Builds everything and runs the tests. They need git and `dbus-daemon`, and no network. |
| `make check` | Lints the scripts, the metainfo, the desktop files and the settings schema. |
| `make deb` | Builds the Debian package of the tree as it is into `dist/`. |
| `make install` | Builds that package and installs it with `sudo apt-get`, so the app is on this computer as Tare has it. A copy that is running keeps the old code until it quits. |
| `make uninstall` | Purges the installed package with `sudo apt-get`, the file that starts the app at login included. Your profiles and settings stay in your home. |

`make demo MODE=login-fail` makes the stand-in `gh` fail in a chosen way, and `make demo ACCOUNT=octo` starts with `gh` already signed in. In the demo the first sign-in is the account `octo` and the "+" beside "Profiles" signs in a second one, `hubot`, so switching can be tried. [tests/fake-gh.sh](tests/fake-gh.sh) lists the modes.

`make dev` and `make demo` install into `install/`, which they empty first.

## Layout

| Folder | What is in it |
|---|---|
| `src/core` | Runs git and `gh` and holds the state. No GTK. |
| `src/tray` | The top-bar icon: a StatusNotifierItem and its `com.canonical.dbusmenu` menu, on D-Bus. |
| `src/app` | The application, its window and pages, and the loader of the accounts' pictures, the one thing the app itself asks of the network. |
| `data` | The desktop files, the metainfo, the settings schema and the icons. |
| `tests` | The tests, and the stand-in `gh` they use. |
| `build-aux` | The Debian packaging and the scripts behind `make deb` and `make demo`. |

## Releases

A release is a pull request from a branch named `dev/vVERSION`, made with [gh-release-flow](https://github.com/mordilloSan/gh-release-flow). `make check` fails on such a branch unless `meson.build` has the same version. When the pull request is merged, the Release workflow tags the merge, builds `tare-git-accounts-VERSION.tar.xz` with `make dist` and attaches it to the release.

Tare builds its package from that archive, pinned by version and SHA-256 in Tare's `packages/sources.conf`. The archive has the packaging in `build-aux/debian`, which makes the one package `tare-git-accounts`.

## Reporting problems

Please report a problem in the [issue tracker](https://github.com/tare-OS/tare-git-accounts/issues). Say what you did, what happened and what you expected, which version you have (it is in the app's About window), and what the Diagnostics page says. Never paste a token.

Please don't report a security problem in a public issue. Use GitHub's [private vulnerability reporting](https://github.com/tare-OS/tare-git-accounts/security/advisories/new), as the [security policy](https://github.com/tare-OS/.github/blob/main/SECURITY.md) says.

## Use of AI

AI tools are used to develop Git Accounts. They help write its code, tests and documentation.

## Maintainers

Git Accounts is maintained by [@mordilloSan](https://github.com/mordilloSan).

## License

MIT. See [LICENSE](LICENSE).

The icon in the top bar is the [Git logo](https://git-scm.com/community/logos) by Jason Long, in one colour, licensed under the [Creative Commons Attribution 3.0 Unported License](https://creativecommons.org/licenses/by/3.0/). Git and the Git logo are trademarks of Software Freedom Conservancy, held for the Git project. Git Accounts is not part of the Git project and is not endorsed by it.
