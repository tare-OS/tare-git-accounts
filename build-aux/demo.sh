#!/bin/sh
# Git Accounts: run the app with the gh of the tests, tests/fake-gh.sh, in a
# home of its own that is deleted when the app ends. Nothing reaches GitHub,
# the keyring or the ~/.gitconfig of whoever runs it, so every button can be
# tried. git is the real one, writing in that home. The settings are kept in
# memory alone, and the pictures of the accounts are not asked for: the
# stand-in's logins are other people's on github.com.
#
# Usage: build-aux/demo.sh MODE ACCOUNT PROGRAM [ARGUMENT...]
#   MODE     how the stand-in gh behaves, one of the names in tests/fake-gh.sh;
#            "" is login-slow, a sign-in that shows its code for ten seconds
#            and then succeeds
#   ACCOUNT  the login that gh starts signed in with; "" starts signed out
# The first sign-in is the account octo, and each one after it hubot.
set -eu

[ $# -ge 3 ] || {
	echo "usage: $0 MODE ACCOUNT PROGRAM [ARGUMENT...]" >&2
	exit 2
}
mode=${1:-login-slow}
account=$2
shift 2

here=$(cd -- "$(dirname -- "$0")" && pwd)
git=$(command -v git) || {
	echo 'demo: git is required.' >&2
	exit 1
}
dir=$(mktemp -d)
trap 'rm -rf -- "$dir"' EXIT
mkdir -p "$dir/home/.config/gh" "$dir/bin" "$dir/fake"
ln -s "$here/../tests/fake-gh.sh" "$dir/bin/gh"
printf '%s' "$mode" >"$dir/fake/mode"
[ -z "$account" ] || printf '%s' "$account" >"$dir/fake/account"
# The "+" of the Profiles page has a second account to sign in, as the browser would have.
printf 'hubot' >"$dir/fake/login-second"
printf '{"login":"hubot","id":480938,"name":"Hubot","email":null}\n' >"$dir/fake/user-hubot.json"
# Each has an email of its own that is not public, as most accounts do.
for login in octo hubot; do
	printf '[{"email":"%s@example.org","primary":true,"verified":true,"visibility":"private"}]\n' "$login" >"$dir/fake/emails-$login.json"
done

echo "demo: the stand-in gh behaves as '$mode', and the home is $dir/home"
env -u GIT_CONFIG_GLOBAL -u GH_TOKEN -u GITHUB_TOKEN \
	HOME="$dir/home" XDG_CONFIG_HOME="$dir/home/.config" GH_CONFIG_DIR="$dir/home/.config/gh" \
	GIT_CONFIG_NOSYSTEM=1 GA_FAKE_DIR="$dir/fake" GA_REAL_GIT="$git" PATH="$dir/bin:$PATH" \
	XDG_CACHE_HOME="$dir/home/.cache" GIT_ACCOUNTS_OFFLINE=1 GSETTINGS_BACKEND=memory "$@"
