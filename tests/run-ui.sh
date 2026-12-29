#!/bin/sh
# Run a graphical program on a virtual display, with its own HOME.
#
# usage: run-ui.sh PROGRAM [ARGUMENT...]
#
# Needs Xvfb. The program sees neither the user's display nor the session bus,
# so it cannot disturb a GLAME that is already running.
set -u

program=$(realpath "$1") || exit 1
shift

if ! command -v Xvfb > /dev/null; then
	echo "Skipped: Xvfb is not installed" >&2
	exit 77
fi

HOME=$(mktemp -d "$PWD/ui-home.XXXXXX") || exit 1
export HOME
xvfb=
trap '[ -z "$xvfb" ] || kill "$xvfb" 2> /dev/null; rm -rf "$HOME"' EXIT
trap 'exit 1' HUP INT TERM

# Xvfb picks a free display and writes its number when it is ready.
mkfifo "$HOME/display" || exit 1
Xvfb -displayfd 3 -screen 0 1280x1024x24 -nolisten tcp \
	3> "$HOME/display" 2> "$HOME/xvfb.log" &
xvfb=$!
if ! read -r display < "$HOME/display"; then
	cat "$HOME/xvfb.log" >&2
	exit 1
fi

unset WAYLAND_DISPLAY XAUTHORITY
unset XDG_CONFIG_HOME XDG_CACHE_HOME XDG_DATA_HOME XDG_STATE_HOME
export DISPLAY=":$display" GDK_BACKEND=x11 GSK_RENDERER=cairo
export XDG_RUNTIME_DIR="$HOME" DBUS_SESSION_BUS_ADDRESS=disabled:
export GSETTINGS_BACKEND=memory GTK_A11Y=none ADW_DISABLE_PORTAL=1

"$program" "$@"
