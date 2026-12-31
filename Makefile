.PHONY: help check test dev demo dev-install dist deb install uninstall
.DEFAULT_GOAL := help

# Read here, before any include, so it names this file even when MAKEFILES loads others.
THIS_MAKEFILE := $(lastword $(MAKEFILE_LIST))

# The Check workflow runs make check, make test and make deb on every pull
# request, in a container of Debian testing: the app is built against its
# libraries.

BUILD_DIR ?= build
# make dev and make demo empty this directory, so the command line cannot name another.
override PREFIX := $(CURDIR)/install

# The app of install/ finds its settings schema, its icons and its desktop file
# through XDG_DATA_DIRS, where install/ comes before the system's.
DEV_ENV := XDG_DATA_DIRS="$(PREFIX)/share:$${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"

APP_ID := dev.tareos.GitAccounts
APP_PATH := /dev/tareos/GitAccounts

# The app's version is the one in meson.build. A release is named after its
# branch, dev/vVERSION, so on such a branch make check holds the two together.
VERSION := $(shell sed -n "s/^  version : '\(.*\)',$$/\1/p" meson.build)

# The files that git has, and the ones it would take: a file is checked
# before its first commit too.
LS_FILES := git ls-files --cached --others --exclude-standard

# The desktop files are templates, and the validator refuses the name. It
# gets copies named as the build names them, in one directory that each run
# writes over.
DESKTOP_COPIES := $(or $(TMPDIR),/tmp)/tare-git-accounts-check

# What make install and make uninstall become root with. SUDO= is for a shell
# that is root already, as in a container.
SUDO ?= sudo

help: ## List the targets
	@awk 'BEGIN {FS = ":.*## "} /^[a-zA-Z_-]+:.*## / {printf " %-9s %s\n", $$1, $$2}' $(THIS_MAKEFILE)
	@echo ' make demo MODE=login-fail ACCOUNT=octo: how the stand-in gh behaves (see tests/fake-gh.sh), and who it starts signed in as.'

check: ## Lint the scripts, the metainfo, the desktop files and the settings schema
	@branch=$${GITHUB_HEAD_REF:-$$(git rev-parse --abbrev-ref HEAD)}; \
	case $$branch in dev/v*) \
		if [ "$$branch" != "dev/v$(VERSION)" ]; then \
			echo "meson.build has version '$(VERSION)', and the release branch is $$branch." >&2; \
			exit 1; \
		fi; \
		echo "version $(VERSION) is the release branch's" ;; \
	esac
	$(LS_FILES) -z '*.sh' | xargs -0 shellcheck
	$(LS_FILES) -z '*.sh' | xargs -0 shfmt -d
	$(LS_FILES) -z '*.metainfo.xml.in' | xargs -0 appstreamcli validate --no-net
	@set -e; mkdir -p "$(DESKTOP_COPIES)"; \
	for f in $$($(LS_FILES) '*.desktop.in'); do \
		copy="$(DESKTOP_COPIES)/$$(basename "$$f" .in)"; \
		echo "desktop-file-validate $$f"; \
		cp -- "$$f" "$$copy"; \
		desktop-file-validate "$$copy"; \
	done
	glib-compile-schemas --strict --dry-run data

$(BUILD_DIR)/build.ninja:
	meson setup --werror --prefix "$(PREFIX)" $(BUILD_DIR)

test: $(BUILD_DIR)/build.ninja ## Build the app and run the tests
	meson test -C $(BUILD_DIR) --print-errorlogs

# The app of this tree, installed in install/, which is emptied first: an
# install only adds and replaces files. The app is single-instance, and a
# second one only raises the window of the first, which would show the old
# code. So the one that is running is told to quit, and the new one starts
# when the name is free. The build comes first: when it fails, the running app
# and install/ are as they were.
dev-install: $(BUILD_DIR)/build.ninja
	ninja -C $(BUILD_DIR)
	@running () { \
		gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
			--method org.freedesktop.DBus.NameHasOwner $(APP_ID) 2>/dev/null | grep -q true; \
	}; \
	if running; then \
		echo ' Git Accounts is running: telling it to quit.'; \
		gdbus call --session --dest $(APP_ID) --object-path $(APP_PATH) \
			--method org.gtk.Actions.Activate quit '[]' '{}' >/dev/null; \
		tries=0; \
		while running; do \
			tries=$$((tries + 1)); \
			if [ $$tries -gt 50 ]; then echo ' It did not quit.' >&2; exit 1; fi; \
			sleep 0.1; \
		done; \
	fi
	rm -rf -- "$(PREFIX)"
	meson install -C $(BUILD_DIR) --no-rebuild >/dev/null

# In the session and with the git and gh of whoever runs make: it shows their
# account, and what it is told to do is done. Sign Out signs them out of gh.
# ARGS goes to the app: make dev ARGS=--background.
dev: dev-install ## Build the app and run it, with your own git and gh
	$(DEV_ENV) "$(PREFIX)/bin/tare-git-accounts" $(ARGS)

# With the gh of the tests, tests/fake-gh.sh, and a home that is deleted when
# the app ends: nothing reaches GitHub, the keyring or ~/.gitconfig, so every
# button can be tried. MODE is how the stand-in behaves, such as login-fail or
# login-no-code: the script lists them. ACCOUNT=octo starts with gh signed in.
demo: dev-install ## Build the app and run it with a stand-in gh, in a throwaway home
	$(DEV_ENV) build-aux/demo.sh '$(MODE)' '$(ACCOUNT)' "$(PREFIX)/bin/tare-git-accounts" $(ARGS)

# The archive is the last commit as git has it, under tare-git-accounts-VERSION/:
# what is not committed is not in it. The release attaches it, and Tare's
# package is built from it.
dist: ## Write the source archive, dist/tare-git-accounts-VERSION.tar.xz
	@test -n "$(VERSION)" || { echo 'meson.build names no version.' >&2; exit 1; }
	mkdir -p dist
	git archive --format=tar --prefix=tare-git-accounts-$(VERSION)/ -o dist/tare-git-accounts-$(VERSION).tar HEAD
	xz -9 -f dist/tare-git-accounts-$(VERSION).tar

# The package of the tree as it is, committed or not, to try on this computer.
# Tare builds its own from the release's archive, with Tare's version added.
deb: ## Build the Debian package of this tree into dist/
	build-aux/deb.sh

# On this computer as Tare has it: the package, which apt installs with what it
# depends on, and whose triggers compile the schema and renew the caches. The
# package is built again each time, so it is this tree's, and its name is the
# one dpkg gives it: the version of the changelog and this computer's
# architecture. --reinstall is for a tree whose version is installed already,
# which apt would otherwise leave as it is. A copy of the app that is running
# keeps the old code until it quits.
#
# apt reads a package as the user _apt, who cannot look into a home, and says
# so each time before it reads as root instead. So apt gets a copy that _apt
# can read: in /tmp itself and not in TMPDIR, which can be in a home too. The
# copy is deleted when apt ends, however it ends.
install: deb ## Build the Debian package and install it with apt, as root
	@set -e; \
	package="dist/tare-git-accounts_$$(dpkg-parsechangelog -l build-aux/debian/changelog -S Version)_$$(dpkg --print-architecture).deb"; \
	copy=$$(mktemp /tmp/tare-git-accounts-XXXXXX.deb); \
	trap 'rm -f -- "$$copy"' EXIT INT TERM; \
	cp -- "$$package" "$$copy"; \
	chmod 644 -- "$$copy"; \
	echo "$(SUDO) apt-get install --reinstall $$package (as $$copy)"; \
	$(SUDO) apt-get install --reinstall "$$copy"

# A purge, since the file that starts the app at login is in /etc, where a
# plain remove would leave it. The profiles and the settings are in the home of
# whoever used the app, and stay there. apt fails on a name it has never heard
# of, so it is asked only for a package that dpkg has.
uninstall: ## Remove the installed package with apt, as root
	@if dpkg-query -W tare-git-accounts >/dev/null 2>&1; then \
		echo '$(SUDO) apt-get purge tare-git-accounts'; \
		$(SUDO) apt-get purge tare-git-accounts; \
	else \
		echo ' Git Accounts is not installed as a package.'; \
	fi
