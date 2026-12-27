# https://cmake.org/cmake/help/latest/manual/cmake-toolchains.7.html
set (CMAKE_SYSTEM_NAME Windows)
set (CMAKE_SYSTEM_PROCESSOR ARM64)
set (triple aarch64-w64-mingw32)

# Use the llvm-mingw that ci/build-mingw.sh downloads, if there, by absolute
# path, so that the build tree doesn't need it in PATH.  Otherwise find the
# tools in PATH.
set (_llvm_mingw_bin "${CMAKE_CURRENT_LIST_DIR}/../../downloads/llvm-mingw/bin")
if (EXISTS "${_llvm_mingw_bin}/${triple}-clang")
    get_filename_component (_llvm_mingw_bin "${_llvm_mingw_bin}" REALPATH)
    set (_prefix "${_llvm_mingw_bin}/${triple}-")
else ()
    set (_prefix "${triple}-")
endif ()

set (CMAKE_C_COMPILER ${_prefix}clang)
set (CMAKE_CXX_COMPILER ${_prefix}clang++)
set (CMAKE_RC_COMPILER ${_prefix}windres)
set (CMAKE_DLLTOOL ${_prefix}dlltool)
set (CMAKE_ADDR2LINE ${_prefix}addr2line)
set (CMAKE_AR ${_prefix}ar)
set (CMAKE_NM ${_prefix}nm)
set (CMAKE_OBJCOPY ${_prefix}objcopy)
set (CMAKE_OBJDUMP ${_prefix}objdump)
set (CMAKE_RANLIB ${_prefix}ranlib)
set (CMAKE_READELF ${_prefix}readelf)
set (CMAKE_STRIP ${_prefix}strip)
set (CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set (CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set (CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set (CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
