cmake_minimum_required (VERSION 3.22)


project (apitrace-tests)

if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    find_path (APITRACE_SOURCE_DIR NAMES cmake/FindDirectX.cmake PATHS .. ../.. DOC "apitrace source tree" NO_DEFAULT_PATH)
    if (NOT EXISTS ${APITRACE_SOURCE_DIR})
        message (WARNING "Please specify path to apitrace source tree via APITRACE_SOURCE_DIR")
    endif ()

    find_program (APITRACE_EXECUTABLE NAMES apitrace PATHS ${APITRACE_SOURCE_DIR} DOC "apitrace executable")
    if (NOT EXISTS ${APITRACE_EXECUTABLE})
        message (WARNING "Please specify path to apitrace executable via APITRACE_EXECUTABLE")
    endif ()
else ()
    set (APITRACE_SOURCE_DIR ${CMAKE_SOURCE_DIR})
    set (APITRACE_EXECUTABLE $<TARGET_FILE:apitrace>)
    unset (CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    remove_definitions (-D_WIN32_WINNT=0x0602 -DWINVER=0x0602)

    # Don't inherit the main project's interprocedural optimization: it
    # merely slows down building these throwaway test binaries.  See also
    # https://cmake.org/cmake/help/latest/policy/CMP0069.html
    set (CMAKE_INTERPROCEDURAL_OPTIMIZATION FALSE)
endif ()

list (INSERT CMAKE_MODULE_PATH 0 ${PROJECT_SOURCE_DIR}/cmake)

# Optional OpenGL implementation to be used by the tracer and glretrace
# instead of the system's one (e.g., Mesa's llvmpipe opengl32.dll on Windows).
set (TRACE_LIBGL "" CACHE FILEPATH "OpenGL library to use when tracing/retracing (sets TRACE_LIBGL for tests)")

# Environment variables to be set on every test that traces/retraces.
set (TEST_ENVIRONMENT)
if (TRACE_LIBGL)
    list (APPEND TEST_ENVIRONMENT "TRACE_LIBGL=${TRACE_LIBGL}")
    if (WIN32)
        # DbgHelp doesn't search the modules' directories for PDBs, so point
        # the symbol path at TRACE_LIBGL's, so that crashes inside it get
        # symbolized backtraces (e.g., with Mesa's PDBs from
        # https://github.com/apitrace/build-mesa).
        get_filename_component (TRACE_LIBGL_DIR "${TRACE_LIBGL}" DIRECTORY)
        file (TO_NATIVE_PATH "${TRACE_LIBGL_DIR}" TRACE_LIBGL_DIR)
        list (APPEND TEST_ENVIRONMENT "_NT_SYMBOL_PATH=${TRACE_LIBGL_DIR}")
    endif ()
endif ()
# Python drivers launch the (cross-compiled) executables directly, so they need
# to be told about the emulator (e.g., WINE) too.
if (CMAKE_CROSSCOMPILING_EMULATOR)
    list (APPEND TEST_ENVIRONMENT "APITRACE_EMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}")
endif ()

find_package (Python3 REQUIRED)

# `apitrace diff` and `apitrace diff-images` run "python", which doesn't exist
# in WINE.  Build a python.exe which runs the host's Python (to be installed in
# the WINE prefix, see ci/build-mingw.sh).
if (CMAKE_CROSSCOMPILING_EMULATOR MATCHES "[Ww]ine")
    add_executable (wine_python wine/python.c)
    set_target_properties (wine_python PROPERTIES OUTPUT_NAME python)
    configure_file (wine/python.sh ${CMAKE_CURRENT_BINARY_DIR}/python.sh COPYONLY)
endif ()

if (WIN32)
    set (PKG_CONFIG_FOUND FALSE CACHE BOOL "" FORCE)
    set (PKG_CONFIG_EXECUTABLE NOTFOUND CACHE FILEPATH "" FORCE)
endif ()
find_package (PkgConfig)

# Set default built type
if (NOT CMAKE_BUILD_TYPE)
   set (CMAKE_BUILD_TYPE Debug
       CACHE
       STRING "Choose the build type, options are: None, Debug, Release, RelWithDebInfo, or MinSizeRel."
       FORCE)
endif (NOT CMAKE_BUILD_TYPE)

include (CMakeParseArguments)

find_package (OpenGL)

if (WIN32)
    find_package (DirectX)
elseif (PKG_CONFIG_FOUND)
    pkg_check_modules (EGL egl)
    pkg_check_modules (GLESV2 glesv2)
endif ()

# The tests compare snapshots against reference images, which requires PIL.
# Fail early, instead of silently skipping image comparisons.
execute_process(
    COMMAND ${Python3_EXECUTABLE} -c "import PIL"
    OUTPUT_QUIET
    ERROR_QUIET
    RESULT_VARIABLE IMPORT_PIL_RESULT)
if (NOT IMPORT_PIL_RESULT EQUAL 0)
    message (FATAL_ERROR "python PIL module not found for ${Python3_EXECUTABLE} (needed by tests; try `python3 -m pip install pillow` or the python3-pil package)")
endif ()

include (CheckCXXCompilerFlag)

if (UNIX)
	link_libraries(m)
endif (UNIX)

if (WIN32)
	# Don't define min/max macros
	add_definitions (-DNOMINMAX)
endif ()

if (MSVC)
    if (${MSVC_VERSION} LESS 1800)
        message (FATAL_ERROR "Visual Studio 2013 or later required")
    endif ()

    # Enable math constants defines
    add_definitions (-D_USE_MATH_DEFINES)

    # Silence several MSVC pedantic warnings
    add_definitions (-D_CRT_SECURE_NO_DEPRECATE -D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS)
    add_definitions (-D_SCL_SECURE_NO_DEPRECATE -D_SCL_SECURE_NO_WARNINGS)
    add_definitions (-wd4244) # conversion' conversion from 'type1' to 'type2', possible loss of data
    add_definitions (-wd4305) # truncation from 'type1' to 'type2'
else ()
    # Enable and require C++11
    #
    # We must use `-std=gnu++11` instead `-std=c++11` as the latter defines
    # __STRICT_ANSI__ which prevents _isnan from being declared with MinGW.
    #
    # See also:
    # - https://gcc.gnu.org/projects/cxx0x.html
    # - http://clang.llvm.org/cxx_status.html
    check_cxx_compiler_flag ("-std=gnu++11" CXX_COMPILER_FLAG_STD_GNUXX11)
    if (CXX_COMPILER_FLAG_STD_GNUXX11)
        set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=gnu++11")
    elseif (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        check_cxx_compiler_flag ("-std=gnu++0x" CXX_COMPILER_FLAG_STD_GNUXX0X)
        if (NOT CXX_COMPILER_FLAG_STD_GNUXX0X OR
            CMAKE_CXX_COMPILER_VERSION VERSION_LESS "4.6")
            message (FATAL_ERROR "GCC 4.6 or later required for adequate C++11 support")
        else ()
            set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=gnu++0x")
        endif ()
    else ()
        message (FATAL_ERROR "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} compiler does not support C++11")
    endif ()
endif ()

if (MINGW)
    # Avoid depending on MinGW runtime DLLs
    check_cxx_compiler_flag (-static-libgcc HAVE_STATIC_LIBGCC_FLAG)
    if (HAVE_STATIC_LIBGCC_FLAG)
        set (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static-libgcc")
        set (CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -static-libgcc")
        set (CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -static-libgcc")
    endif ()
    check_cxx_compiler_flag (-static-libstdc++ HAVE_STATIC_LIBSTDCXX_FLAG)
    if (HAVE_STATIC_LIBSTDCXX_FLAG)
        set (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static-libstdc++")
        set (CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -static-libstdc++")
        set (CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -static-libstdc++")
    endif ()
endif ()

if (APPLE)
    # Silence deprecated function warnings
    add_definitions (-Wno-deprecated-declarations)
endif ()

enable_testing()

add_test (NAME texture_state_checker
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/texture_state_test.py)

add_definitions (-DEXIT_SKIP=125)

include_directories (thirdparty/glad/include)
add_subdirectory (thirdparty/glad EXCLUDE_FROM_ALL)

# http://www.glfw.org/docs/latest/build.html#build_link_cmake_source
set (GLFW_BUILD_EXAMPLES 0)
set (GLFW_BUILD_TESTS 0)
set (GLFW_BUILD_DOCS 0)
set (GLFW_INSTALL 0)
set (GLFW_USE_RETINA 0)
add_subdirectory (thirdparty/glfw ${PROJECT_BINARY_DIR}/build/glfw EXCLUDE_FROM_ALL)
set (GLFW_INCLUDE_DIR ${PROJECT_SOURCE_DIR}/thirdparty/glfw/include)
set (GLFW_LIBRARY glfw ${GLFW_LIBRARIES})

# Warnings there aren't ours to fix
set_target_properties (glad glfw PROPERTIES COMPILE_WARNING_AS_ERROR OFF)

add_subdirectory (apps)
add_subdirectory (traces)

# FIXME: Some of these tests are not reliable on some platforms:
#
# - They use 64x64 drawables, but on Windows these get bumped to bigger sizes
#   to make space for title bar, buttons, etc.
# - The 64x64 resize is not effective on some platforms (e.g., xvfb-run)
#
if (OpenGL_FOUND)
    add_subdirectory (cli)
endif ()
