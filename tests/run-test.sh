#!/bin/sh
# Run a Scheme test in cglame and report the results as TAP.
#
# usage: run-test.sh CGLAME SCRIPT COUNT [STATUS]
#
# Expects COUNT lines that end in "passed.", none with "failed", and the exit
# status STATUS, by default 0.
set -u

cglame=$(realpath "$1") || exit 1
script=$(realpath "$2") || exit 1
count=$3
status=${4:-0}
src=$(realpath "$(dirname "$0")/../src") || exit 1

# GLAME locks its swapfile and reads ~/.glamerc, so give each test its own HOME.
HOME=$(mktemp -d "$PWD/test-home.XXXXXX") || exit 1
export HOME
trap 'rm -rf "$HOME"' EXIT
trap 'exit 1' HUP INT TERM
cd "$HOME" || exit 1

# In a directory with this layout, cglame loads its plugins and scripts from
# there, so it does not need to be installed.
mkdir -p glmid plugins/.libs || exit 1
touch cglame.c
ln -s "$src/glmid/glame.scm" glmid/
ln -s "$src"/plugins/*.scm plugins/
ln -s "$(dirname "$cglame")"/plugins/*.so plugins/.libs/

echo "1..$count"
cat "$src/glmid/glame_testsuite.scm" "$script" |
	"$cglame" -c "$HOME/.glameswap" > log 2>&1
result=$?

cat log >&2
awk '
	tolower($0) ~ /failed/ { print "not ok " ++n " - " $0; next }
	/ passed\.$/ { sub(/^glame.*> /, ""); print "ok " ++n " - " $0 }
' log

if [ "$result" -ne "$status" ]; then
	echo "Bail out! Exit status $result, expected $status"
	exit 1
fi
