#!/bin/sh

rm -f config.cache libtool ltconfig ltmain.sh po/Makefile.in.in
rm -rf intl/ ABOUT-NLS libltdl
if test -L configure.ac -o ! -e configure.ac; then
	ln -fs configure.in configure.ac
fi
yes n | gettextize --copy
aclocal -I . -I macros
libtoolize --copy --automake --ltdl
if test -L libltdl/configure.ac -o ! -e libltdl/configure.ac; then
	ln -fs configure.in libltdl/configure.ac
fi
autoheader
touch ltconfig
automake --copy --add-missing
autoconf
