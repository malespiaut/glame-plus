#!/bin/sh
# Usage: manual.sh MAKEINFO SOURCE_DIR DOC_BUILD_DIR
# Checks that the manuals build without a warning, and that the manual describes
# each item of the menus.

makeinfo=$1
source=$2
build=$3
status=0

for manual in glame glame-dev; do
	warnings=$("$makeinfo" --no-split -I "$build" -I "$source/doc" \
		-o /dev/null "$source/doc/$manual.texi" 2>&1) || status=1
	if [ -n "$warnings" ]; then
		echo "$warnings"
		status=1
	fi
done

labels=$(cat "$source"/src/ui/*.ui "$source"/src/ui/*.c | tr '\n' ' ' \
	| grep -oE '<attribute name="label"[^>]*>[^<]*|g_menu_append[a-z_]*\([^;"]*_\("[^"]*' \
	| sed 's/.*[>"]//; s/_//g; s/…/.../g' | sort -u)
if [ "$(echo "$labels" | wc -l)" -lt 70 ]; then
	echo "Not all menus were found."
	status=1
fi
IFS='
'
for label in $labels; do
	if ! grep -qxF -e "@item $label" -e "@itemx $label" \
		"$source/doc/gui.texi"; then
		echo "The manual does not describe \"$label\"."
		status=1
	fi
done

exit $status
