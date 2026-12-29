inc = include_directories('..', 'include', 'hash', 'swapfile', 'filter', 'glmid')

subdir('hash')
subdir('swapfile')
subdir('filter')
subdir('plugins')
subdir('glmid')

engine = [libglmid, libglamebuiltins, libfilter, libhash, libswapfile]

# Plugins resolve their symbols against the program. Linking with -ffast-math
# also makes the CPU flush denormals to zero.
cglame = executable('cglame', 'cglame.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: engine,
  link_args: fast_math,
  export_dynamic: true,
  install: true)

have_gui = gtk.found() and adwaita.found()
if have_gui
  subdir('ui')
endif
