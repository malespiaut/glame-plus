dnl Process this file with autoconf to produce a configure script.

AC_INIT(glame, 1.0CVS)
AC_CONFIG_SRCDIR(configure.ac)
AM_INIT_AUTOMAKE([subdir-objects])
AM_CONFIG_HEADER(config.h)

dnl Disable re-creation of *.in files by default
AM_MAINTAINER_MODE

dnl Recognize CC and CFLAGS
AC_ARG_VAR(CC, [compiler])
AC_ARG_VAR(CFLAGS, [compiler flags])

dnl
dnl Switches to configure debugging stuff - sane default for now.
dnl

dnl Swapfile debugginglevel is seperate (but enables other debugging)
AC_ARG_ENABLE(swapfiledebug,
[  --enable-swapfiledebug  include lots of timeconsuming checks to swapfile 
  --disable-swapfiledebug compile for maximum optimization], swdebug=$enableval, swdebug="no")
if test "$swdebug" = "yes"; then
	AC_DEFINE(SWDEBUG,, [swapfile debugging])
fi

dnl Global debug flag
AC_ARG_ENABLE(debug,
[  --enable-debug          include lots of debugging code 
  --disable-debug         compile for maximum optimization], glame_debug=$enableval, glame_debug="")
if test "$swdebug" = "yes" -o "$glame_debug" = "yes"; then
	AC_DEFINE(DEBUG,, [general debugging])
	glame_debug_gcc_cflags="-g3 -O"
elif test "$glame_debug" = "no"; then
	AC_DEFINE(NDEBUG,, [disable debugging code])
	glame_debug_gcc_cflags="-O3 -ffast-math -funroll-loops"
else
	if test -z "$CFLAGS"; then
		CFLAGS="-g -O2 -ffast-math"
	fi
	glame_debug_gcc_cflags="$CFLAGS"
fi


dnl
dnl Checks for programs.
dnl

dnl Compiling without gcc is not supported but may succeed.
AC_PROG_CC
if test "$GCC" = "yes"; then
	AC_DEFINE(HAVE_GCC,, [using gcc for build])
	CFLAGS="-Wall $glame_debug_gcc_cflags"
else
  AC_MSG_ERROR([Compilers other than gcc are not supported])
fi
AM_PROG_CC_C_O

dnl Apple's preprocessor on MacOS X causes headaches. Turning off
dnl preprocessing switches to a sane cpp.
AC_PROG_CPP
AC_MSG_CHECKING([how to mate preprocessor and vararg macros])
AC_PREPROC_IFELSE(
[
#define MACRO_WITH_VARARGS(dummy...)	/* nothing */
MACRO_WITH_VARARGS(foo, bar)
/* no body */
],
[
AC_MSG_RESULT([already in love])
],
[
CPPFLAGS="$CPPFLAGS -no-cpp-precomp"
AC_PREPROC_IFELSE(
[
#define MACRO_WITH_VARARGS(dummy...)	/* nothing */
MACRO_WITH_VARARGS(foo, bar)
/* no body */
],
[
AC_MSG_RESULT([-no-cpp-precomp])
],
[
AC_MSG_RESULT([no way])
AC_MSG_ERROR([GLAME needs a C preprocessor that can handle macros with a variable number of arguments. Go get one...])
])
])

AC_PROG_INSTALL
AC_LIBLTDL_CONVENIENCE
dnl libtool pre-1.4 used INCLTDL, but LTDLINCL is the proper namespace.
if test -z "${LTDLINCL}" -a ! -z "${INCLTDL}"; then
	LTDLINCL="${INCLTDL}"
fi
AC_LIBTOOL_DLOPEN
AM_PROG_LIBTOOL


dnl Translations so far
ALL_LINGUAS="de fr it da"

dnl Check for internationalization support
AM_GNU_GETTEXT
AM_GNU_GETTEXT_VERSION(0.11.5)


dnl FIXME: The next two checks break cross-compiling.
dnl        Unfortunately run-time checks would mean performance impacts or are
dnl        simply not an option. [dk]

dnl Check endianness
AC_C_BIGENDIAN
AC_CHECK_HEADER(byteswap.h,AC_DEFINE(HAVE_BYTESWAP_H,, [have byteswap.h header]),)

dnl Check width of basic types
AC_CHECK_SIZEOF(short)
AC_CHECK_SIZEOF(int)
AC_CHECK_SIZEOF(long)
AC_CHECK_SIZEOF(long long)

dnl Check if we have certain functions and #define them
dnl to fallbacks if not
ACG_CHECK_STUFF


dnl Only supported SAMPLE type is float
sample=float
AC_DEFINE(SAMPLE_FLOAT,, [use float as sample type])
AC_DEFINE_UNQUOTED(SAMPLE, $sample, [type to use as sample])



dnl
dnl Checks for libraries.
dnl use GLAME_LIBS & GLAME_CFLAGS
dnl



dnl
dnl First check all _required_ stuff
dnl


dnl
dnl pthread lib - GLAME is threaded everywhere, so global
dnl LIBS and CFLAGS use is necessary
dnl

ACX_PTHREAD([
LIBS="$PTHREAD_LIBS"
CFLAGS="$CFLAGS $PTHREAD_CFLAGS"
CC="$PTHREAD_CC"
], [
AC_MSG_ERROR(You need pthreads to run glame!)
])

dnl
dnl GUILE check, we absolutely need it, so fail if its not there
dnl the check has AM_CONDITIONAL(GUILE, ...) and defines HAVE_GUILE
dnl

ACG_CHECK_GUILE(1.4.0, , [
AC_MSG_ERROR([You need at least guile 1.4.0 to run glame!
Hint: You also need to have the appropriate guile development package
installed, usually called libguile-dev, guile-devel, or similar.])
])


dnl
dnl The rest is optional stuff
dnl


dnl
dnl GUI stuff - require GNOME for anything
dnl

dnl switch to disable gui
AC_ARG_ENABLE(gui, [  --disable-gui           GUI - needs GNOME 1.x ], gui=$enableval, gui=yes)

dnl GNOME check
if test x$gui = xyes; then
  ACG_GNOME_INIT_HOOK([have_gnome=yes],,)
  if test ! x$have_gnome = xyes; then
	AC_MSG_ERROR([You need Gnome 1.x to compile the graphical user interface.
(no, Gnome 2.x won't do it).
Hint: you also need the appropriate development packages for gnome1 installed,
usually called gnome-dev, libgnome-dev or similar. You can disable the
graphical user interface by providing the --disable-gui switch to the
configure script.])
  fi
else
  AC_MSG_RESULT([GUI was disabled.])
fi
AM_CONDITIONAL(HAVE_GNOME, test x$have_gnome = xyes)

dnl libglade check
if test x$gui = xyes -a x$have_gnome = xyes; then
  AC_PATH_PROG(ac_libglade_config, libglade-config, no)
  if test "$ac_libglade_config" != "no"; then
    GNOME_LIBS="$GNOME_LIBS `$ac_libglade_config --libs`"
    GNOME_INCLUDEDIR="$GNOME_INCLUDEDIR `$ac_libglade_config --cflags`"
    glade=yes
  else
    glade=yes
    ac_saved_cpp=$ac_cpp
    ac_cpp="$ac_cpp `glib-config --cflags`"
    AC_CHECK_HEADER([glade/glade.h], , glade=no)
    AC_CHECK_LIB(glade, glade_init, , glade=no, [$GNOME_LIBS])
    ac_cpp=$ac_saved_cpp
  fi
  if test x$glade = xyes; then
    AC_DEFINE(HAVE_LIBGLADE,, [have/use libglade])
  fi
fi


dnl
dnl We also need libxml -- dont check, if we have libglade, just
dnl fix generic cflags
dnl

if test x$glade = xyes; then
dnl HACK
	AC_MSG_WARN([Skipping libxml check due to possible conflicts with libglade])
	XML_CFLAGS="$GNOME_INCLUDEDIR"
	XML_LIBS="$GNOME_LIBS"
	AC_SUBST(XML_CFLAGS)
	AC_SUBST(XML_LIBS)
else
AMG_PATH_XML2(2.0.0, , [
	AMG_PATH_XML(1.8.0, , [
	AC_MSG_ERROR([You need at least libxml 1.8.0 to run glame!
Hint: You also need to have the appropriate xml development package
installed, usually called libxml-dev, libxmld, or similar.])
])
])
fi


dnl
dnl check for single/double precision fftw
dnl
if test "$sample" = "float"; then
	AC_CHECK_LIB(sfftw, fftw2d_create_plan, fftw=yes, fftw=no)
	AC_CHECK_HEADER(sfftw.h,, fftw=no)
	if test $fftw = yes; then
		GLAME_FFT_LIBS="$GLAME_FFT_LIBS -lsfftw -lsrfftw"
		AC_DEFINE(HAVE_FFTW,, [have fftw])
	fi
elif test "$sample" = "double"; then
	AC_CHECK_LIB(fftw, fftw2d_create_plan, fftw=yes, fftw=no)
	AC_CHECK_HEADER(fftw.h,, fftw=no)
	if test $fftw = yes; then
		GLAME_FFT_LIBS="$GLAME_FFT_LIBS -lfftw -lrfftw"
		AC_DEFINE(HAVE_FFTW,, [have fftw])
	fi
fi
AM_CONDITIONAL(HAVE_FFTW, test x$fftw = xyes)


dnl
dnl Checks for various audio stuff.
dnl

dnl check for libaudiofile, use audiofile-config, if available
AC_CHECK_PROG(afconfig, audiofile-config, yes, no)
ac_saved_ldflags=$LDFLAGS
ac_saved_cppflags=$CPPFLAGS
if test $afconfig = yes; then
	LDFLAGS="$LDFLAGS `audiofile-config --libs`"
	CPPFLAGS="$CPPFLAGS `audiofile-config --cflags`"
fi
AC_CHECK_LIB(audiofile, afGetVirtualFrameSize, laf=yes, laf=no)
AC_CHECK_HEADER(audiofile.h,, laf=no)
LDFLAGS=$ac_saved_ldflags
CPPFLAGS=$ac_saved_cppflags
if test $laf = yes; then
        if test $afconfig = yes; then
		GLAME_AUDIO_LIBS="$GLAME_AUDIO_LIBS `audiofile-config --libs`"
		GLAME_AUDIO_CFLAGS="$GLAME_AUDIO_CFLAGS `audiofile-config --cflags`"
	else
		GLAME_AUDIO_LIBS="$GLAME_AUDIO_LIBS $ac_audiofile_libs -laudiofile"
	fi
	AC_DEFINE(HAVE_AUDIOFILE,, [have audiofile])
fi

dnl check for OSS
dnl BSD keeps the header file
dnl in sys/, Linux in linux/, 
dnl other Unices in machine/
AC_CHECK_HEADER(linux/soundcard.h, oss=yes, oss=no)
if test $oss = yes; then
	AC_DEFINE(HAVE_OSS,, [support oss sound interface])
	AC_DEFINE(HAVE_OSS_LINUX,, [linux oss system])
else
	AC_CHECK_HEADER(sys/soundcard.h, oss=yes, oss=no)
	if test $oss = yes; then
		AC_DEFINE(HAVE_OSS,, [support oss sound interface])
		AC_DEFINE(HAVE_OSS_SYS,, [soundcard.h in sys])
	else 
		AC_CHECK_HEADER(machine/soundcard.h, oss=yes, oss=no)
		if test $oss = yes; then
			AC_DEFINE(HAVE_OSS,, [support oss sound interface])
			AC_DEFINE(HAVE_OSS_MACHINE,, [soundcard.h in machine])
		fi
	fi
fi
AM_CONDITIONAL(HAVE_OSS, test x$oss = xyes)

dnl check for esd
ACG_PATH_ESD(0.2.0, esd=yes, esd=no)
if test $esd = yes; then
	GLAME_AUDIO_CFLAGS="$GLAME_AUDIO_CFLAGS $ESD_CFLAGS"
	AC_DEFINE(HAVE_ESD,, [have esd daemon])
fi
AM_CONDITIONAL(HAVE_ESD, test x$esd = xyes)

dnl check for native IRIX audio
AC_CHECK_LIB(audio, alWriteBuffers, sgi=yes, sgi=no)
AC_CHECK_HEADER(dmedia/audio.h,, sgi=no)
if test $sgi = yes; then
	SGIAUDIO_LIBS="-laudio"
	AC_DEFINE(HAVE_SGIAUDIO,, [have irix audio interface])
	AC_SUBST(SGIAUDIO_LIBS)
fi
AM_CONDITIONAL(HAVE_SGI, test x$sgi = xyes)

dnl check for ALSA, first 1.x.x, then 0.9.x
ACG_PATH_ALSA(1.0.0, alsa="yes", alsa="no")
if test "x$alsa" = xno; then
        ACG_PATH_ALSA(0.9.0, alsa="yes", alsa="no")
fi
if test "x$alsa" = xyes; then
	GLAME_AUDIO_CFLAGS="$GLAME_AUDIO_CFLAGS $ALSA_CFLAGS"
	AC_DEFINE(HAVE_ALSA,, [have alsa library])
fi
AM_CONDITIONAL(HAVE_ALSA, test x$alsa = xyes)

dnl
dnl Check for LADSPA support
dnl
ACG_PATH_LADSPA([AC_DEFINE(HAVE_LADSPA,, [have ladspa.h])])

dnl
dnl UNIX flavours compatibility stuff
dnl

dnl Checks for header files.
AC_HEADER_STDC
AC_HEADER_TIME
AC_HEADER_DIRENT
AC_HEADER_SYS_WAIT
AC_CHECK_HEADERS(fcntl.h sys/file.h unistd.h)

dnl Checks for typedefs, structures, and compiler characteristics.
AC_C_INLINE
AC_TYPE_OFF_T
AC_STRUCT_ST_BLOCKS
AC_TYPE_SIGNAL
AC_TYPE_PID_T


dnl Checks for library functions.
AC_FUNC_MMAP
AC_FUNC_MADVISE
AC_FUNC_ALLOCA


dnl special code hooks for os
case "$host_os" in
*linux*)
	AC_DEFINE(OS_LINUX,, [am linux]);;
*bsd*)
	AC_DEFINE(OS_BSD,, [am bsd]);;
*irix*)
	AC_DEFINE(OS_IRIX,, [am irix]);;
esac

dnl
dnl Checks for asm code support
dnl


dnl
dnl Disable fast assembler routines, use slower C code instead.
dnl

AC_ARG_ENABLE(asm,
[  --disable-asm           disable fast assembler routines ], asm=$enableval, asm=yes)

dnl special asm code hooks for cpu -- require GCC.
if test "$asm" = "yes" -a "x$GCC" = "xyes"; then
	case "$host_cpu" in
	i?86)
		AC_DEFINE(CPU_X86,, [x86 cpu]);;
	mips*)
		AC_DEFINE(CPU_MIPS,, [mips cpu])
		ACG_CHECK_MIPS_LL_SC([
			AC_DEFINE(HAVE_MIPS_LL_SC,, [modern mips cpu with ll sc])
		]);;
	powerpc)
		AC_DEFINE(CPU_PPC,, [ppc cpu]);;
	alpha*)
		AC_DEFINE(CPU_ALPHA,, [alpha cpu]);;
	esac
fi


dnl
dnl Enable experimental features (extra plugins, timeline).
dnl

AC_ARG_ENABLE(experimental,
[  --enable-experimental   enable experimental features ], experimental=$enableval, experimental=no)
if test "$experimental" = "yes"; then
	AC_DEFINE(ENABLE_EXPERIMENTAL,, [experimental features])
fi
AM_CONDITIONAL(EXPERIMENTAL, test x$experimental = xyes)

dnl check for libmad
ACG_PKG_CHECK_MODULES(MAD, mad,
[
  AC_DEFINE(HAVE_LIBMAD,, [have mad library])
  GLAME_CFLAGS="$GLAME_CFLAGS $MAD_CFLAGS"
  GLAME_LIBS="$GLAME_LIBS $MAD_LIBS"
], [])

dnl check for libvorbisfile
AC_CHECK_HEADERS([vorbis/codec.h],
[
  AC_CHECK_HEADERS([vorbis/vorbisfile.h],
  [
    acg_save_LIBS="$LIBS"
    AC_CHECK_LIB(vorbisfile, ov_open,
    [ 
      AC_MSG_CHECKING([for number of arguments in ov_read_float])
      AC_COMPILE_IFELSE(
      [
        #include <vorbis/vorbisfile.h>
	void acg_check_func(void)
	{
	  OggVorbis_File *f;
	  float ***ch;
	  int *bs;
	  ov_read_float(f, ch, bs);
	}
      ],
      [
        AC_MSG_RESULT([3])
        AC_DEFINE(GL_OV_READ_FLOAT_ARGS, 3, [Define to the number of arguments ov_read_float() from libvorbisfile takes])
        AC_DEFINE(HAVE_LIBVORBISFILE, 1, [have libvorbisfile library])
        GLAME_LIBS="$GLAME_LIBS -lvorbisfile -lvorbis -logg -lm"
      ],
      [
        AC_COMPILE_IFELSE(
        [
          #include <vorbis/vorbisfile.h>
  	  void acg_check_func(void)
  	  {
  	    OggVorbis_File *f;
  	    float ***ch;
	    int s;
  	    int *bs;
  	    ov_read_float(f, ch, s, bs);
  	  }
        ],
        [
          AC_MSG_RESULT([4])
	  AC_DEFINE(GL_OV_READ_FLOAT_ARGS, 4, [Define to the number of arguments ov_read_float() from libvorbisfile takes])
          AC_DEFINE(HAVE_LIBVORBISFILE, 1, [have libvorbisfile library])
          GLAME_LIBS="$GLAME_LIBS -lvorbisfile -lvorbis -logg -lm"
	],
	[
	  AC_MSG_RESULT([failed])
	  AC_MSG_WARN([Unsupported version of ov_read_float(). Vorbis support disabled.])
	])
      ])
    ],,[-lvorbis -logg -lm])
    LIBS="$acg_save_LIBS"
  ])
])


dnl
AM_CONDITIONAL(STATICLIBS, test x$enable_static = xyes)

dnl Several subdirs to clean up our own data layout.
pkgpixmapsdir='$(pkgdatadir)/pixmaps'
pkgscriptsdir='$(pkgdatadir)/scripts'

dnl Define install targets pkgpixmaps_FOO and pkgscrips_FOO.
AC_SUBST(pkgpixmapsdir)
AC_SUBST(pkgscriptsdir)

AC_SUBST(GLAME_LIBS)
AC_SUBST(GLAME_CFLAGS)
AC_SUBST(GLAME_AUDIO_LIBS)
AC_SUBST(GLAME_AUDIO_CFLAGS)
AC_SUBST(GLAME_FFT_LIBS)

AC_SUBST(LIBLTDL)
AC_SUBST(LTDLINCL)
AC_CONFIG_SUBDIRS(libltdl)

AC_OUTPUT(Makefile macros/Makefile doc/Makefile doc/pix/Makefile data/Makefile data/pixmaps/Makefile src/Makefile src/filter/Makefile src/swapfile/Makefile src/hash/Makefile src/plugins/Makefile src/include/Makefile src/gui/Makefile src/glmid/Makefile  intl/Makefile po/Makefile.in )
