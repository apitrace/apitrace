# Warnings here aren't ours to fix
set (CMAKE_COMPILE_WARNING_AS_ERROR OFF)

# Force certain components to be optimized as release
macro (target_optimize TARGET)
    target_compile_definitions (${TARGET} PRIVATE -DNDEBUG)
    if (MSVC)
        # TODO: MSVC makes it impossible to override early options.
        if (ENABLE_ASAN)
            target_compile_options (${TARGET} PRIVATE -wd5072) # ASan enabled without debug info
        endif ()
    else ()
        target_compile_options (${TARGET} PRIVATE -O3)
    endif ()
endmacro ()

# Same as include command, but inside a function scope
function (include_with_scope)
    include (${ARGV})
endfunction ()

set (SUBMODULES_MISSING FALSE)
foreach (path IN ITEMS
    brotli/LICENSE
    gtest/LICENSE
    libbacktrace/LICENSE
    libpng/LICENSE
    snappy/COPYING
    zlib/README
    zstd/LICENSE
    directxmath/LICENSE
    detours/LICENSE.md
)
    if (NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${path}")
        message (SEND_ERROR "error: ${CMAKE_CURRENT_SOURCE_DIR}/${path} does not exist")
        set (SUBMODULES_MISSING TRUE)
    endif ()
endforeach ()
if (SUBMODULES_MISSING)
    message (FATAL_ERROR "Update Git submodules by running\ngit submodule update --init --depth 1 --recursive\nor, if this is not a Git clone, use the apitrace-*-src.tar.xz from https://github.com/apitrace/apitrace/releases, which includes them")
endif ()

if (ENABLE_STATIC_SNAPPY OR NOT Snappy_FOUND)
    message (STATUS "Using bundled Snappy")
    include_with_scope (snappy.cmake)
endif ()

if (NOT ZLIB_FOUND)
    message (STATUS "Using bundled ZLIB")
    include_with_scope (zlib.cmake)
endif ()

if (NOT PNG_FOUND)
    message (STATUS "Using bundled PNG")
    include_with_scope (libpng.cmake)
endif ()

if (NOT BROTLIDEC_FOUND OR NOT BROTLIENC_FOUND)
    message (STATUS "Using bundled Brotli")
    include_with_scope (brotli.cmake)
endif ()

if (NOT ZSTD_FOUND)
    message (STATUS "Using bundled zstd")
    include_with_scope (zstd.cmake)
endif ()

# Seekable format (builds on top of Zstd -- included in the source but not part
# of the shipped library)
add_convenience_library(zstd_seekable STATIC EXCLUDE_FROM_ALL
    zstd/contrib/seekable_format/zstdseek_compress.c
    zstd/contrib/seekable_format/zstdseek_decompress.c
    zstd/lib/common/xxhash.c
)
target_include_directories(zstd_seekable PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/zstd/lib/common
    ${CMAKE_CURRENT_SOURCE_DIR}/zstd/contrib/seekable_format
)
target_link_libraries (zstd_seekable PUBLIC
    PkgConfig::ZSTD
)

if(NOT MSVC)
    # Disable specific warnings that are common in zstd
    target_compile_options(zstd_seekable PRIVATE -Wno-uninitialized)
endif()

target_optimize(zstd_seekable)

if (CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF")
    include_with_scope (libbacktrace.cmake)
endif ()

if (BUILD_TESTING)
    # We use non-standard C++ flags, so we can't just use GTest's CMakeLists.txt
    if (NOT GTEST_FOUND)
        message (STATUS "Using bundled GTest")
        include_with_scope (gtest.cmake)
    endif ()
endif ()

if (MSVC)
    add_subdirectory (getopt)
else ()
    add_library (getopt INTERFACE)
endif ()

if (WIN32)
    add_subdirectory (dxerr)
    add_subdirectory (directxtex)
    add_subdirectory (devcon)
    if (HAVE_DETOURS)
        include_with_scope (detours.cmake)
    endif ()
endif ()

add_subdirectory (crc32c)
add_subdirectory (md5)
