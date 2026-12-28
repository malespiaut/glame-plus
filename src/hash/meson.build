# Unrolling is for the loops in glsimd.c.
libhash = static_library('hash',
  'glame_hash.c',
  'gldb.c',
  'gldb_string.c',
  'gldb_worm.c',
  'glsignal.c',
  'glsimd.c',
  c_args: is_gcc ? ['-funroll-loops'] : [],
  include_directories: inc)
