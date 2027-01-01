#!/bin/sh
# Git Accounts: the gh of the tests. It knows the few commands the app runs,
# keeps who is signed in as a file, and fails in the way that the file "mode"
# names. Everything it reads and writes is in GA_FAKE_DIR:
#   calls        one line for each time it ran, with its arguments
#   pid          the process of the last "auth login", which a test can look for
#   account      the login that is signed in and active; absent when nobody is
#   others       the other logins that are signed in, one a line
#   invalid      the logins whose sign-in GitHub no longer takes, one a line
#   stuck        the logins that "auth logout" fails for, one a line
#   login-as     who the next "auth login" signs in; octo when absent
#   login-second who an "auth login" signs in when somebody is signed in
#                already and there is no login-as: the demo's second account
#   mode         how to behave: ok, when absent, or one of the names below;
#                "offline" is a GitHub that is not reached
#   status.json  what "auth status" prints, in place of what "account" gives
#   user.json    what "api user" prints, in place of the Octocat
#   user-LOGIN.json  the same for one account, also for "api users/LOGIN"
#   emails.json  what "api user/emails" prints; absent for a sign-in without
#                the permission to read them
#   emails-LOGIN.json  the same for one account
PATH=/usr/bin:/bin
dir=${GA_FAKE_DIR:?}
git=${GA_REAL_GIT:-git}

printf '%s\n' "$*" >>"$dir/calls"
mode=ok
[ -r "$dir/mode" ] && mode=$(cat "$dir/mode")
account=
[ -r "$dir/account" ] && account=$(cat "$dir/account")
others=
[ -r "$dir/others" ] && others=$(cat "$dir/others")
invalid=
[ -r "$dir/invalid" ] && invalid=$(cat "$dir/invalid")

# What follows --user among the arguments.
wanted=
previous=
for arg in "$@"; do
	[ "$previous" = --user ] && wanted=$arg
	previous=$arg
done

has_other() {
	printf '%s\n' "$others" | grep -qxF -- "$1"
}

drop_other() {
	printf '%s\n' "$others" | grep -vxF -- "$1" | sed '/^$/d' >"$dir/others.new"
	mv "$dir/others.new" "$dir/others"
	others=$(cat "$dir/others")
}

add_other() {
	printf '%s\n' "$1" >>"$dir/others"
	others=$(cat "$dir/others")
}

# One account of "auth status": its login, and true or false for active.
entry() {
	state=success
	error=
	# One state for both, as gh has: only the words differ.
	if [ "$mode" = offline ]; then
		state=error
		error='"error":"dial tcp: lookup api.github.com: no such host",'
	elif printf '%s\n' "$invalid" | grep -qxF -- "$1"; then
		state=error
		error='"error":"non-200 OK status code: 401 Unauthorized",'
	fi
	printf '{"active":%s,"gitProtocol":"https","host":"github.com","login":"%s",' "$2" "$1"
	printf '%s"refreshable":true,"scopes":"gist, read:org, repo, workflow","state":"%s","tokenSource":"keyring"}' "$error" "$state"
}

# What GitHub says of an account.
user_of() {
	if [ -r "$dir/user-$1.json" ]; then
		cat "$dir/user-$1.json"
	elif [ "$1" = "$account" ] && [ -r "$dir/user.json" ]; then
		cat "$dir/user.json"
	elif [ "$1" = octo ]; then
		printf '{"login":"octo","id":583231,"name":"The Octocat","email":null}\n'
	else
		printf '{"login":"%s","id":%s,"name":null,"email":null}\n' "$1" "$(printf '%s' "$1" | cksum | cut -d' ' -f1)"
	fi
}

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
	new=octo
	[ -n "$account" ] && [ -r "$dir/login-second" ] && new=$(cat "$dir/login-second")
	[ -r "$dir/login-as" ] && new=$(cat "$dir/login-as")
	has_other "$new" && drop_other "$new"
	[ -n "$account" ] && [ "$account" != "$new" ] && add_other "$account"
	printf '%s' "$new" >"$dir/account"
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
		printf '{"hosts":{"github.com":['
		entry "$account" true
		for other in $others; do
			printf ','
			entry "$other" false
		done
		printf ']}}\n'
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
	if [ "$mode" = user-fail ] || [ "$mode" = offline ]; then
		echo 'error connecting to api.github.com' >&2
		echo 'check your internet connection or https://githubstatus.com' >&2
		exit 1
	fi
	user_of "$account"
	;;
'api user/emails')
	if [ "$mode" = offline ]; then
		echo 'error connecting to api.github.com' >&2
		exit 1
	elif [ -n "$account" ] && [ -r "$dir/emails-$account.json" ]; then
		cat "$dir/emails-$account.json"
	elif [ -n "$account" ] && [ -r "$dir/emails.json" ]; then
		cat "$dir/emails.json"
	else
		echo 'gh: Not Found (HTTP 404)' >&2
		echo 'gh: This API operation needs the "user:email" scope. To request it, run:  gh auth refresh -h github.com -s user:email' >&2
		exit 1
	fi
	;;
'api users/'*)
	if [ -z "$account" ]; then
		echo 'To get started with GitHub CLI, please run:  gh auth login' >&2
		exit 4
	fi
	if [ "$mode" = user-fail ] || [ "$mode" = offline ]; then
		echo 'error connecting to api.github.com' >&2
		echo 'check your internet connection or https://githubstatus.com' >&2
		exit 1
	fi
	user_of "${2#users/}"
	;;
'auth switch')
	if [ "$mode" = switch-fail ]; then
		echo 'failed to switch account: keyring is locked' >&2
		exit 1
	fi
	if [ -n "$account" ] && [ "$wanted" = "$account" ]; then
		:
	elif has_other "$wanted"; then
		drop_other "$wanted"
		add_other "$account"
		printf '%s' "$wanted" >"$dir/account"
	else
		echo "not logged in to github.com account $wanted" >&2
		exit 1
	fi
	echo "✓ Switched active account for github.com to $wanted" >&2
	;;
'auth logout')
	# A sign-out that takes its time, as one that waits for GitHub.
	[ "$mode" = logout-slow ] && sleep 1
	if [ "$mode" = logout-fail ]; then
		echo 'failed to log out of github.com account octo: keyring is locked' >&2
		exit 1
	fi
	[ -z "$wanted" ] && wanted=$account
	if [ -r "$dir/stuck" ] && grep -qxF -- "$wanted" "$dir/stuck"; then
		echo "failed to log out of github.com account $wanted: token could not be revoked" >&2
		exit 1
	fi
	if [ "$wanted" = "$account" ]; then
		rm -f "$dir/account"
		# As gh does: another account that is signed in becomes the active one.
		first=$(printf '%s\n' "$others" | sed -n '1p')
		if [ -n "$first" ]; then
			drop_other "$first"
			printf '%s' "$first" >"$dir/account"
			echo "✓ Switched active account for github.com to $first" >&2
		fi
	elif has_other "$wanted"; then
		drop_other "$wanted"
	else
		echo "not logged in to github.com account $wanted" >&2
		exit 1
	fi
	;;
*)
	echo "fake gh: unknown command: $*" >&2
	exit 2
	;;
esac
