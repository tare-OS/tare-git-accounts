#!/bin/sh
# Git Accounts: the gh of the tests. It knows the few commands the app runs,
# keeps who is signed in as a file, and fails in the way that the file "mode"
# names. Everything it reads and writes is in GA_FAKE_DIR:
#   calls        one line for each time it ran, with its arguments
#   pid          the process of the last "auth login", which a test can look for
#   account      the login that is signed in; absent when nobody is
#   mode         how to behave: ok, when absent, or one of the names below
#   status.json  what "auth status" prints, in place of what "account" gives
#   user.json    what "api user" prints, in place of the Octocat
PATH=/usr/bin:/bin
dir=${GA_FAKE_DIR:?}
git=${GA_REAL_GIT:-git}

printf '%s\n' "$*" >>"$dir/calls"
mode=ok
[ -r "$dir/mode" ] && mode=$(cat "$dir/mode")
account=
[ -r "$dir/account" ] && account=$(cat "$dir/account")

print_code() {
	printf '\n! First copy your one-time code: A1B2-C3D4\n' >&2
	printf 'Open this URL to continue in your web browser: https://github.com/login/device\n' >&2
}

case "$1 $2" in
'auth login')
	echo $$ >"$dir/pid"
	case $mode in
	login-no-code)
		exec sleep 60
		;;
	login-fail)
		echo 'error: access_denied' >&2
		exit 1
		;;
	login-expire)
		print_code
		echo "failed to authenticate via web browser: This 'device_code' has expired. (expired_token)" >&2
		exit 1
		;;
	login-hang)
		print_code
		exec sleep 60
		;;
	login-slow)
		# As a person sees it: the code, then the time it takes to type it.
		print_code
		sleep "${GA_FAKE_LOGIN_SECONDS:-10}" &
		waiting=$!
		trap 'kill "$waiting" 2>/dev/null; exit 143' TERM
		wait "$waiting"
		;;
	login-pieces)
		printf '\n! First copy your one-time code: A1B2-C3' >&2
		sleep 0.2
		printf 'D4\nOpen this URL to continue in your web browser: https://github.com/login/device\n' >&2
		;;
	*)
		print_code
		;;
	esac
	sleep 0.2
	printf 'octo' >"$dir/account"
	echo '✓ Authentication complete.' >&2
	;;
'--version ')
	if [ "$mode" = version-fail ]; then
		echo 'unknown flag: --version' >&2
		exit 1
	fi
	echo 'gh version 2.99.0 (2026-01-01)'
	echo 'https://github.com/cli/cli/releases/tag/v2.99.0'
	;;
'auth setup-git')
	if [ "$mode" = setup-fail ]; then
		echo 'failed to set up git credential helper: could not lock config file' >&2
		exit 1
	fi
	if [ -z "$account" ]; then
		echo 'You are not logged into any GitHub hosts. Run gh auth login to authenticate.' >&2
		exit 1
	fi
	"$git" config --global credential.https://github.com.helper '!gh auth git-credential'
	;;
'auth status')
	if [ "$mode" = status-fail ]; then
		echo 'failed to read the keyring: no such interface' >&2
		exit 1
	fi
	if [ -r "$dir/status.json" ]; then
		cat "$dir/status.json"
	elif [ -n "$account" ]; then
		printf '{"hosts":{"github.com":[{"active":true,"gitProtocol":"https","host":"github.com","login":"%s",' "$account"
		printf '"refreshable":true,"scopes":"gist, read:org, repo, workflow","state":"success","tokenSource":"keyring"}]}}\n'
	else
		echo 'You are not logged into any GitHub hosts. To log in, run: gh auth login' >&2
		echo '{"hosts":{}}'
	fi
	;;
'api user')
	if [ -z "$account" ]; then
		echo 'To get started with GitHub CLI, please run:  gh auth login' >&2
		exit 4
	fi
	if [ "$mode" = user-fail ]; then
		echo 'error connecting to api.github.com' >&2
		echo 'check your internet connection or https://githubstatus.com' >&2
		exit 1
	fi
	if [ -r "$dir/user.json" ]; then
		cat "$dir/user.json"
	else
		printf '{"login":"%s","id":583231,"name":"The Octocat","email":null}\n' "$account"
	fi
	;;
'auth logout')
	if [ "$mode" = logout-fail ]; then
		echo 'failed to log out of github.com account octo: keyring is locked' >&2
		exit 1
	fi
	rm -f "$dir/account"
	;;
*)
	echo "fake gh: unknown command: $*" >&2
	exit 2
	;;
esac
