inc = include_directories('..', 'include', 'hash', 'swapfile', 'filter', 'glmid')

subdir('hash')
subdir('swapfile')
subdir('filter')
subdir('plugins')
subdir('glmid')

# Plugins resolve their symbols against cglame. Linking with -ffast-math also
# makes the CPU flush denormals to zero.
cglame = executable('cglame', 'cglame.c',
  include_directories: inc,
  dependencies: [guile, libxml],
  link_with: [libglmid, libglamebuiltins, libfilter, libhash, libswapfile],
  link_args: fast_math,
  export_dynamic: true,
  install: true)
