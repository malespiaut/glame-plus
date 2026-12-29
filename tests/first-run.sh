#!/bin/sh
# Checks that cglame saves the path of the swapfile only once it exists.
# Usage: first-run.sh CGLAME, with GLAME_PLUGIN_PATH and GLAME_SCRIPT_PATH set
# to the build directory.

cglame=$(realpath "$1") || exit 1
status=0

mkdir -p ~/.cache
HOME=$(mktemp -d ~/.cache/glame-home.XXXXXX) || exit 1
export HOME
trap 'rm -rf "$HOME"' EXIT
cd "$HOME" || exit 1

# check NAME EXPRESSION [OPTION...]: starts cglame, where the expression must
# be true
check() {
	name=$1
	expression=$2
	shift 2
	if echo "(begin (write (list 'result $expression)) (newline) (quit))" |
			"$cglame" "$@" > log 2>&1 && grep -q '(result #t)' log; then
		echo "$name passed."
	else
		echo "$name failed."
		cat log
		status=1
	fi
}

check "First run without a swapfile" "(not (false-if-exception (gpsm-root)))"
check "Second run without a swapfile" "(not (false-if-exception (gpsm-root)))"
check "Creating a swapfile" "(gpsm-grp? (gpsm-root))" -c swap
check "The created swapfile is the default" "(gpsm-grp? (gpsm-root))"
check "Creating a second swapfile" "(gpsm-grp? (gpsm-root))" -c other
check "The default stays" \
	"(equal? (glame-config-get 'swapfile/defaultpath) \"$HOME/swap\")"

exit $status
