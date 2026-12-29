# Guide for agents

GLAME is a GNU/Linux audio editor from 2000–2007, being ported to GTK 4 and
libadwaita. The engine and `cglame`, the Scheme console, already run on Guile 3.
The GUI in `src/gui/` still needs GTK 2 and GNOME 2, so it does not build on a
current system. The new GUI goes in `src/ui/`.

The tag `archive` is the last original version. It is the reference for how
the GUI must behave, together with `doc/gui.texi`.

## Picking work

- Take the lowest open issue whose blockers are all closed. Assign yourself.
- One issue per agent, one agent per issue.
- `needs-human`: do your part, then ask the owner in the issue.
- Found something outside the issue? File a new issue. Do not fix it on the way.
- An issue is wrong or unclear? Say so in the issue before writing code.

## Branches and pull requests

- Branch `issue-N-short-name` from `master`. One pull request per issue, with
  `Closes #N`.
- Report what you tested and what you did not.
- The owner merges, by rebase only.

## Commits

- Each commit builds and passes all tests on its own, so `git bisect` works.
- Bug fix: write a failing test first, then the fix. Commit them together.
- Subject: imperative, capitalized, no period, at most 50 characters. Body:
  what and why, wrapped at 72 characters.

## Architecture

    src/ui/        GTK 4 application (new)
    src/plugins/   filters, audio input and output
    src/glmid/     projects (gpsm), Scheme API, configuration, plugin loading
    src/filter/    filter networks
    src/swapfile/  audio storage
    src/hash/      hash tables, signals

- The engine (everything but `src/ui/`) never includes GTK.
- The GUI edits audio through `gpsm`, not through swapfile calls.
- Logic found in old dialogs moves to the engine, with tests.
- `src/gui/` is reference only. Delete the parts your issue replaces.

## GTK rules

- C, GTK 4.14, libadwaita 1.5. No Blueprint. No deprecated API.
- `G_DECLARE_FINAL_TYPE`, `.ui` templates in a GResource, `GAction` for every
  command, `GListModel` with `GtkColumnView`, `snapshot()` for drawing, event
  controllers, `GtkFileDialog`, `AdwDialog`.
- No nested main loops, and no waiting on the main thread. Run networks and
  long engine functions in a `GlameJob`.
- Same features as the old GUI, in modern form: separate windows for the
  project, the wave editor and the network editor.
- Scheme stays a feature. Keep the `waveedit-*` and `editfilter-*` procedures
  and the format of `~/.glame-accels`.

## Code style

- Follow `doc/coding-style.txt`. Always use braces. Return early.
- Function names under 30 characters. Enums, not boolean parameters.
- Short comments that say what a block does and why.
- Do not touch unrelated lines.

## Traps

- GLAME locks its swapfile and reads `~/.glamerc`. Give each test its own HOME.
- SMOB finalizers must run on the main thread. See `glscript_init()`, and
  `glame_application.c` for how they run while only the GTK main loop does.
- An uncaught Scheme error ends GLAME without saving. Signal handlers of the
  user can throw in any Guile call, so `src/ui/` blocks asyncs on the main
  thread. See `run_code()` in `glame_console.c`.
- `LC_NUMERIC` must stay `C`, or saved numbers break in some languages.
- Load Scheme files with `primitive-load`, not `load`, which writes compiled
  copies to the user's cache.
- Engine signals run in the thread that emits them. UI code gets them on the
  main thread through `glame_forward_new()`, never `glsig_add_handler()`.
- Three `glame-error` lines at startup are normal without FFTW 2.

## Commands

Build and test with Meson, normal and with AddressSanitizer:

    meson setup build
    meson test -C build
    meson setup build-asan -Db_sanitize=address
    meson test -C build-asan --setup=asan

ThreadSanitizer finds races between threads. It needs a build of its own and
works for tests of the engine in C, such as `swapfile threads`, and for tests of
the GUI that open no window, such as `ui peaks`:

    meson setup build-tsan -Db_sanitize=thread
    meson test -C build-tsan -t 4 'swapfile threads' 'ui peaks'

`tests/run-test.sh` gives each test its own HOME. Add a test as `tests/NAME.scm`
and a line in `tests/meson.build`.

Tests of the GTK interface are in `tests/ui/`. They run on a virtual display and
need Xvfb. Add a test as `tests/ui/NAME.c` and a line in
`tests/ui/meson.build`. `tests/ui/ui_test.h` has what they share:

- `ui_add_test()` adds a function that gets the open window while the main loop
  runs. Closing the window must then quit without an error.
- `ui_wait_until()` runs the main loop until something has happened.
- `ui_save_png()` saves the window in `build/tests/ui/`. Look at the picture
  before you claim anything about it.

A GTK warning fails the test. To run any program on a virtual display, with its
own HOME:

    meson devenv -C build ../tests/run-ui.sh src/ui/glame

`tests/ci.sh` does all of this in a Fedora container, for every pull request.
Add the packages that a change needs to its list. To run it here, without
writing to the clone:

    podman run --rm -v .:/glame:O -w /glame registry.fedoraproject.org/fedora:45 sh tests/ci.sh

The workflow in `.github/workflows/` only calls this script. Agents never change
that directory: post the change in the issue for the owner to commit.

Run Scheme code in `cglame` from the build directory, with its own HOME:

    H=$(mktemp -d ~/.cache/glame-home.XXXX)
    echo '(begin (test-glame) (quit))' | HOME=$H meson devenv -C build src/cglame -c $H/.glameswap

The original GUI runs in a Debian 5 (lenny) container. The owner's machine has
the image `glame-installed`:

    D=$(mktemp ~/.cache/glame-display.XXXX)
    Xvfb -displayfd 3 -screen 0 1280x1024x24 -ac 3> $D &
    sleep 1
    podman run --rm -e DISPLAY=:$(cat $D) -v /tmp/.X11-unix:/tmp/.X11-unix glame-installed glame

Temporary files go in `~/.cache` or `~/tmp`, not in `/tmp` or the repository.
