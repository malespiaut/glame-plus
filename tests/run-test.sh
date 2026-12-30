#!/bin/sh
# Run a Scheme test in cglame and report the results as TAP.
#
# usage: run-test.sh CGLAME SCRIPT COUNT [STATUS]
#
# GLAME_PLUGIN_PATH and GLAME_SCRIPT_PATH must be set to the build directory.
# Expects COUNT lines that end in "passed.", none with "failed", and the exit
# status STATUS, by default 0. Only standard output counts: debug output goes to
# standard error, can contain "failed" and can land inside of a result line.
set -u

cglame=$(realpath "$1") || exit 1
script=$(realpath "$2") || exit 1
count=$3
status=${4:-0}

# GLAME locks its swapfile and reads ~/.glamerc, so give each test its own HOME.
HOME=$(mktemp -d "$PWD/test-home.XXXXXX") || exit 1
export HOME
trap 'rm -rf "$HOME"' EXIT
trap 'exit 1' HUP INT TERM
cd "$HOME" || exit 1

echo "1..$count"
"$cglame" -c "$HOME/.glameswap" < "$script" > results 2> log
result=$?

cat results log >&2
awk '
	tolower($0) ~ /failed/ { print "not ok " ++n " - " $0; next }
	/ passed\.$/ { sub(/^glame.*> /, ""); print "ok " ++n " - " $0 }
' results

if [ "$result" -ne "$status" ]; then
	echo "Bail out! Exit status $result, expected $status"
	exit 1
fi
