# BB10 C++20 toolchain plus the WPE dependency prefix. CMake's FindGLib and
# friends use find_library() with pkg-config hints; that needs the prefix in
# CMAKE_FIND_ROOT_PATH, and BOTH modes so /opt/bb10-wpe is searched as well as
# the QNX sysroot.
include(/opt/bb10-cxx20/share/bb10-cxx20.cmake)

list(PREPEND CMAKE_FIND_ROOT_PATH /opt/bb10-wpe)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
