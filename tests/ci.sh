#!/bin/sh
# Build GLAME and run all tests, normal and with AddressSanitizer.
#
# usage: tests/ci.sh, as root in a Fedora container. See AGENTS.md.
set -eu

cd "$(dirname "$0")/.."

dnf -y --setopt=install_weak_deps=False install \
	gcc meson gettext texinfo libasan \
	guile30-devel libxml2-devel libtool-ltdl-devel \
	alsa-lib-devel audiofile-devel esound-devel fftw2-devel ladspa-devel \
	lame-devel libmad-devel libvorbis-devel ladspa-swh-plugins \
	gtk4-devel libadwaita-devel xorg-x11-server-Xvfb glibc-langpack-fr

# GLAME does not search this directory itself.
export LADSPA_PATH=/usr/lib64/ladspa

# Fail if an optional library is missing, instead of leaving out its plugin.
# The SGI audio library exists only on IRIX.
options='-Dauto_features=enabled -Dsgi=disabled'

meson setup build-ci $options
meson test -C build-ci --print-errorlogs

meson setup build-ci-asan $options -Db_sanitize=address
meson test -C build-ci-asan --setup=asan --print-errorlogs
