libswapfile = static_library('swapfile', 'swapfile_fs.c',
  c_args: '-D_GNU_SOURCE',
  include_directories: inc,
  dependencies: threads)

foreach tool : ['swapfile_mkswap', 'swapfile_fsck']
  executable(tool, tool + '.c',
    c_args: '-D_GNU_SOURCE',
    include_directories: inc,
    link_with: libswapfile,
    dependencies: threads)
endforeach
