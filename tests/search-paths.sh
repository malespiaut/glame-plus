#!/bin/sh
# Checks where cglame looks for plugins and scripts.
# Usage: search-paths.sh CGLAME, with GLAME_PLUGIN_PATH and GLAME_SCRIPT_PATH
# set to the build directory.

mkdir -p ~/.cache
HOME=$(mktemp -d ~/.cache/glame-home.XXXXXX) || exit 1
export HOME
trap 'rm -rf "$HOME"' EXIT

# Meson adds the plugins to it, and cglame falls back to it.
unset LD_LIBRARY_PATH

# Two directories with the same files: those of the first one must win.
mkdir "$HOME/first" "$HOME/second"
for dir in first second; do
	echo "(define same-name \"$dir\")" > "$HOME/$dir/same-name.scm"
	cat > "$HOME/$dir/glame.scm" <<-END
		(primitive-load (search-path (parse-path "$GLAME_SCRIPT_PATH")
		                             "glame.scm"))
		(define glame-scm "$dir")
	END
done
echo '(define other-name "second")' > "$HOME/second/other-name.scm"

# A working directory that looks like the old source tree: must be ignored.
mkdir -p "$HOME/src/glmid" "$HOME/src/plugins"
touch "$HOME/src/cglame.c"
echo '(define from-cwd #t)' > "$HOME/src/glmid/glame.scm"
echo '(define from-cwd #t)' > "$HOME/src/plugins/cwd.scm"
cd "$HOME/src" || exit 1

run() {
	echo "(begin (write $1) (newline) (quit))" | "$cglame" 2>&1
}

# check NAME EXPRESSION: the expression must be true in cglame
check() {
	if run "(list 'result $2)" | grep -q '(result #t)'; then
		echo "$1 passed."
	else
		echo "$1 failed."
		run "$2"
		status=1
	fi
}

cglame=$1
status=0

echo '(begin (swapfile-creat (string-append (getenv "HOME") "/.glameswap") 0) (quit))' |
	"$cglame" > /dev/null 2>&1

check "Scripts from GLAME_SCRIPT_PATH" \
	"(and (plugin-get \"echo2\") (defined? 'gpsm-import) (defined? 'test-glame))"
check "Working directory ignored" \
	"(not (defined? 'from-cwd))"

GLAME_SCRIPT_PATH="$HOME/first::$HOME/second:$GLAME_SCRIPT_PATH"
check "First script wins" \
	"(equal? (list same-name other-name) '(\"first\" \"second\"))"
check "First glame.scm wins" \
	"(equal? glame-scm \"first\")"

# Plugins are also searched in the script directories, so use one without any.
# An installed tutorial.so would hide a failure.
GLAME_SCRIPT_PATH="$HOME/first"
check "Plugin from GLAME_PLUGIN_PATH" \
	"(and (plugin-get \"tutorial\") #t)"

exit $status
