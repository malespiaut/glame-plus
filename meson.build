project('glame', 'c',
  version: '2.0CVS',
  license: 'GPL-2.0-or-later',
  meson_version: '>=1.1',
  default_options: ['buildtype=debugoptimized'])

fs = import('fs')
cc = meson.get_compiler('c')
is_gcc = cc.get_argument_syntax() == 'gcc'
fast_math = is_gcc ? ['-ffast-math'] : []
add_project_arguments('-DHAVE_CONFIG_H', fast_math, language: 'c')


# Required libraries

libm = cc.find_library('m', required: false)
threads = dependency('threads')
guile = dependency('guile-3.0')
libxml = dependency('libxml-2.0')
ltdl = cc.find_library('ltdl', has_headers: 'ltdl.h')


# Optional libraries

alsa = dependency('alsa', version: '>=0.9.0', required: get_option('alsa'))
audiofile = dependency('audiofile', required: get_option('audiofile'))
esd = dependency('esound', version: '>=0.2.0', required: get_option('esd'))
sfftw = cc.find_library('sfftw', has_headers: 'sfftw.h',
  required: get_option('fftw'))
srfftw = cc.find_library('srfftw', has_headers: 'srfftw.h',
  required: get_option('fftw'))
lame = cc.find_library('mp3lame', has_headers: 'lame/lame.h',
  required: get_option('lame'))
mad = cc.find_library('mad', has_headers: 'mad.h',
  required: get_option('mad'))
sgi = cc.find_library('audio', has_headers: 'dmedia/audio.h',
  required: get_option('sgi'))
vorbis = []
foreach name : ['vorbisfile', 'vorbisenc', 'vorbis', 'ogg']
  vorbis += dependency(name, required: get_option('vorbis'))
endforeach

gtk = dependency('gtk4', version: '>=4.14', required: get_option('gui'))
adwaita = dependency('libadwaita-1', version: '>=1.5',
  required: get_option('gui'))

have_ladspa = cc.has_header('ladspa.h', required: get_option('ladspa'))

oss_header = ''
if not get_option('oss').disabled()
  foreach header : ['linux/soundcard.h', 'sys/soundcard.h', 'machine/soundcard.h']
    if oss_header == '' and cc.has_header(header)
      oss_header = header
    endif
  endforeach
  if oss_header == '' and get_option('oss').enabled()
    error('No soundcard.h found for OSS')
  endif
endif


# config.h

conf = configuration_data()
conf.set_quoted('VERSION', meson.project_version())
conf.set('SAMPLE', 'float', description: 'type to use as sample')
foreach type : ['short', 'int', 'long', 'long long']
  conf.set('SIZEOF_' + type.underscorify().to_upper(), cc.sizeof(type))
endforeach

# The CPU macros select the assembler version of atomic.h.
cpu_macros = {
  'x86': 'CPU_X86',
  'mips': 'CPU_MIPS',
  'mips64': 'CPU_MIPS',
  'ppc': 'CPU_PPC',
  'alpha': 'CPU_ALPHA',
}
cpu_macro = 'NO_ASM'
if is_gcc and get_option('asm')
  cpu_macro = cpu_macros.get(host_machine.cpu_family(), 'NO_ASM')
endif
conf.set(cpu_macro, 1)

macros = {
  'DEBUG': get_option('debugging') or get_option('swapfiledebug'),
  'SWDEBUG': get_option('swapfiledebug'),
  'HAVE_GCC': is_gcc,
  'HAVE_GCC_SIMD': get_option('simd') and cc.links('''
    typedef float v4sf __attribute__((vector_size(16)));
    int main(void)
    {
      v4sf a = { 0.0 }, b = { 0.0 }, c;
      c = a + b;
      return (int)((float *)&c)[0];
    }''', name: 'GCC SIMD extensions'),
  'HAVE_MIPS_LL_SC': cpu_macro == 'CPU_MIPS' and cc.compiles('''
    void f(void)
    {
      int i, j;
      unsigned long k;
      __asm__("ll %0,%1\n"
              "sc %0,%1\n"
              : "=&r" (k), "=m" (i)
              : "Ir" (j), "m" (i));
    }''', name: 'll and sc opcodes'),
  'WORDS_BIGENDIAN': host_machine.endian() == 'big',
  'OS_LINUX': host_machine.system() == 'linux',
  'HAVE_ALLOCA_H': cc.has_header('alloca.h'),
  'HAVE_BYTESWAP_H': cc.has_header('byteswap.h'),
  'HAVE_MADVISE': cc.has_function('madvise',
    prefix: '#include <sys/mman.h>'),
  'HAVE_PTHREAD_SIGMASK': cc.has_function('pthread_sigmask',
    prefix: '#include <signal.h>', dependencies: threads),
  'HAVE_SINF': cc.has_function('sinf',
    prefix: '#include <math.h>', dependencies: libm),
  'HAVE_SQRTF': cc.has_function('sqrtf',
    prefix: '#include <math.h>', dependencies: libm),
  'HAVE_LIBXML': libxml.found(),
  'HAVE_AUDIOFILE': audiofile.found(),
  'HAVE_LADSPA': have_ladspa,
  'HAVE_LIBMAD': mad.found(),
  'HAVE_LIBVORBISFILE': vorbis[0].found(),
  'ALSA_H_IN_SYS': alsa.found()
    and not cc.has_header('alsa/asoundlib.h', dependencies: alsa),
  'HAVE_OSS_LINUX': oss_header == 'linux/soundcard.h',
  'HAVE_OSS_SYS': oss_header == 'sys/soundcard.h',
  'HAVE_OSS_MACHINE': oss_header == 'machine/soundcard.h',
}
# The source tests some of these with #if, so give them a value.
foreach macro, enabled : macros
  if enabled
    conf.set(macro, 1)
  endif
endforeach

configure_file(output: 'config.h', configuration: conf)


pkglibdir = get_option('prefix') / get_option('libdir') / 'glame'
pkghelpdir = get_option('prefix') / get_option('datadir') / 'doc/glame/html'
pkgpixmapsdir = get_option('prefix') / get_option('datadir') / 'glame/pixmaps'
pkgscriptsdir = get_option('prefix') / get_option('datadir') / 'glame/scripts'

subdir('data/pixmaps')
subdir('doc')
subdir('po')
subdir('src')
if have_gui
  subdir('data')
endif


# Run from the build directory, without installing

build_src = meson.current_build_dir() / 'src'
uninstalled_env = environment({
  'GLAME_HELP_PATH': meson.current_build_dir() / 'doc/html',
  'GLAME_PIXMAP_PATH': meson.current_source_dir() / 'data/pixmaps',
  'GLAME_PLUGIN_PATH': build_src / 'plugins',
  'GLAME_SCRIPT_PATH': [build_src / 'glmid', build_src / 'plugins'],
})
meson.add_devenv(uninstalled_env)

subdir('tests')
