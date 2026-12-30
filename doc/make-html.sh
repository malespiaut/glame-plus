#!/bin/sh
# Make the manual as HTML, with a page for each node.
#
# usage: make-html.sh MAKEINFO INPUT OUTPUT VERSION_DIRECTORY
#
# The directory OUTPUT is new each time: this updates its date for Ninja, and
# leaves no pages of nodes that are gone.
set -eu

source=$(dirname "$2")
rm -rf "$3"
"$1" --html --split=node -c IGNORE_REF_TO_TOP_NODE_UP=1 \
	-I "$4" -I "$source" -o "$3" "$2"
cp -R "$source/pix" "$3"
