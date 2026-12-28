message (STATUS "Using CMake ${CMAKE_MAJOR_VERSION}.${CMAKE_MINOR_VERSION}.${CMAKE_PATCH_VERSION}")

cmake_minimum_required (VERSION 3.22...4.0)

if (CMAKE_GENERATOR STREQUAL "Xcode")
    message (FATAL_ERROR "Xcode generator is not supported. Please build with \"Unix Makefiles\" or \"Ninja\" generators.")
endif ()


project (apitrace)

include(GNUInstallDirs)

##############################################################################
# Options

# We use a cached string variable instead of the standard (boolean) OPTION
# command so that we can default to auto-detecting optional dependencies, while
# still providing a mechanism to force/disable these optional dependencies, as
# prescribed in http://www.gentoo.org/proj/en/qa/automagic.xml
if (NOT MINGW)
    set (CMAKE_INTERPROCEDURAL_OPTIMIZATION True)
endif ()
set (ENABLE_GUI "AUTO" CACHE STRING "Enable Qt GUI.")

option (ENABLE_CLI "Enable command Line interface." ON)

option (ENABLE_X11 "Enable X11 support." ON)

option (ENABLE_EGL "Enable EGL support." ON)

option (ENABLE_WAFFLE "Enable WAFFLE support." OFF)

option (ENABLE_SSE42 "Enable SSE 4.2 intrinsics." OFF)

option (ENABLE_FRAME_POINTER "Disable frame pointer omission" ON)

option (ENABLE_ASAN "Enable Address Sanitizer" OFF)

option (ENABLE_COVERAGE "Enable code coverage (GCC or Clang, gcov format; clang-cl, source-based)" OFF)

option (ENABLE_SSP "Enable Stack Smashing Protection" OFF)

option (ENABLE_LLVM_PDB "Enable PDB with LLVM" OFF)

option (BUILD_TESTING "Enable unit tests" ON)

option (ENABLE_TESTS "Enable additional tests" OFF)

if (ANDROID)
    message (FATAL_ERROR "Android is no longer supported (https://git.io/vH2gW)")
endif ()

# Proprietary Linux games often ship their own libraries (zlib, libstdc++,
# etc.) in order to ship a single set of binaries across multiple
# distributions.  Given that apitrace wrapper modules will be loaded into those
# processes, they must not depend on any shared object that could also be
# provided by such applications.  See also
# http://lists.freedesktop.org/archives/mesa-dev/2015-March/079121.html
option (ENABLE_STATIC_SNAPPY "Statically link against snappy" ON)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option (ENABLE_STATIC_LIBGCC "Statically link LD_PRELOAD wrappers against libgcc" ON)
    option (ENABLE_STATIC_LIBSTDCXX "Statically link LD_PRELOAD wrappers against libstdc++" ON)
    if (NOT (ENABLE_STATIC_LIBGCC AND
             ENABLE_STATIC_LIBSTDCXX AND
             ENABLE_STATIC_SNAPPY) AND
        NOT "$ENV{CI}" MATCHES [[^[Tt]rue$]])
    message (WARNING "Wrapper dependencies not statically linked")
    endif ()
    option (ENABLE_STATIC_EXE "Statically link executables" OFF)
endif ()


##############################################################################
# Set global build options

# Use static runtime
# https://cmake.org/cmake/help/v3.15/variable/CMAKE_MSVC_RUNTIME_LIBRARY.html
if (MSVC)
    set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif ()

# Enable Address Sanitizer
if (ENABLE_ASAN)
    if (MSVC)
        # https://docs.microsoft.com/en-us/cpp/sanitizers/asan?view=msvc-160
        # https://devblogs.microsoft.com/cppblog/addresssanitizer-asan-for-windows-with-msvc/
        add_compile_options (/fsanitize=address)
        # ASan doesn't support incremental linking.
        add_link_options (/INCREMENTAL:NO)
        if (CMAKE_CXX_COMPILER_ID STREQUAL Clang)
            # Unlike MSVC's link.exe (/INFERASANLIBS), lld-link doesn't add
            # ASan's runtime by itself, so do as clang-cl does when it links.
            # clang-cl's ASan doesn't support the debug C runtime, so it's
            # always the static release one (/MT) here.
            if (NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL x64)
                message (FATAL_ERROR "ENABLE_ASAN with clang-cl requires x64")
            endif ()
            execute_process (
                COMMAND "${CMAKE_CXX_COMPILER}" /clang:-print-runtime-dir
                OUTPUT_VARIABLE CLANG_RUNTIME_DIR
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            add_link_options (
                "/LIBPATH:${CLANG_RUNTIME_DIR}"
                clang_rt.asan_dynamic-x86_64.lib
                /WHOLEARCHIVE:clang_rt.asan_static_runtime_thunk-x86_64.lib
                # Folding identical instrumented globals (e.g., string
                # literals) leads to false positives.
                /OPT:NOICF
            )
        endif ()
    else ()
        add_compile_options (-fsanitize=address)
        add_link_options (-fsanitize=address)
    endif ()
endif ()

# Enable stack protection
if (ENABLE_SSP)
    if (MSVC)
        add_compile_options (/GS)
    else ()
        add_compile_options (-fstack-protector-all)
        # MinGW doesn't link against libssp automatically, and furthermore
        # we want static linking.
        if (MINGW)
            set (SSP_LIBRARY "-Wl,-Bstatic -lssp -Wl,-Bdynamic")
            set (CMAKE_C_STANDARD_LIBRARIES "${SSP_LIBRARY} ${CMAKE_C_STANDARD_LIBRARIES}")
            set (CMAKE_CXX_STANDARD_LIBRARIES "${SSP_LIBRARY} ${CMAKE_CXX_STANDARD_LIBRARIES}")
        else ()
            add_link_options (-fstack-protector-all)
        endif ()
    endif ()
endif ()


##############################################################################
# Find dependencies

include (CheckCXXSourceCompiles)

if (MSVC)
    if (${MSVC_VERSION} LESS 1920)
        message (FATAL_ERROR "Visual Studio 2019 or later required")
    endif ()
endif ()

# Check for compiler TLS support.  We don't use compiler TLS support on Windows
# because, even if the compiler supports it, Windows XP does not support TLS on
# DLLs.
if (NOT WIN32)
    check_cxx_source_compiles ("__thread int i; int main() { return 0; }" HAVE_COMPILER_TLS)
    if (NOT HAVE_COMPILER_TLS)
        message (FATAL_ERROR "C++ compiler does not support __thread keyword.")
    endif ()
endif ()

# Check whether we're targeting Intel X86 architecture
check_cxx_source_compiles ("#if defined(__i386__) || defined(__x86_64__) || defined(_M_IX86) || defined(_M_AMD64)\nint main() { return 0; }\n#else\n#error\n#endif" HAVE_X86)

# Check whether we're targeting the Arm64 architecture
check_cxx_source_compiles ("#if defined(__aarch64__) || defined(_M_ARM64)\nint main() { return 0; }\n#else\n#error\n#endif" HAVE_ARM64)

# Microsoft Detours supports both x86/x64 and Arm64
set (HAVE_DETOURS FALSE)
if (WIN32 AND (HAVE_X86 OR HAVE_ARM64))
    set (HAVE_DETOURS TRUE)
endif ()

# CMake fails to detect we're crosscompiling when using MSVC Arm cross compilation toolchain
# (but on arm64 hosts, such as GitHub's windows-11-arm runners, arm64 builds are native)
if (MSVC AND NOT HAVE_X86 AND NOT (HAVE_ARM64 AND CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(ARM64|aarch64)$"))
    set (CMAKE_CROSSCOMPILING TRUE)
endif ()

list (APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)
include (ConvenienceLibrary)
include (InstallPDB)

find_package (Python3 REQUIRED COMPONENTS Interpreter)

find_package (Threads)

if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ENABLE_STATIC_EXE)
    find_package (procps)
    if (PROCPS_FOUND)
        add_compile_definitions (HAVE_READPROC_H)
    endif ()
endif ()

if (ENABLE_GUI)
    if (NOT (ENABLE_GUI STREQUAL "AUTO"))
        set (REQUIRE_GUI REQUIRED)
    endif ()
    if (APPLE)
        # Qt6's FindWrapOpenGL.cmake unconditionally links against the AGL
        # framework, which is deprecated and no longer linkable with recent
        # macOS SDKs (even when a stub AGL.framework is present).  We have
        # no use for it, so pre-seed its lookup result with a harmless
        # (duplicate) framework.
        set (WrapOpenGL_AGL "-framework OpenGL" CACHE STRING "Workaround for unlinkable AGL framework" FORCE)
    endif ()
    find_package (Qt6 COMPONENTS Widgets ${REQUIRE_GUI})
    if (MSVC AND Qt6_FOUND)
        # Qt's DLLs use the shared CRT.  Qt templates allocate in the DLL but
        # free() inline in the application, which trips the debug heap
        # assertion (__acrt_first_block == header) when the application uses
        # a different (static) debug CRT.  Release CRTs share the process
        # heap so are unaffected, hence only override Debug.
        set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:DebugDLL>")
    endif ()
endif ()

if (WIN32)
    # http://msdn.microsoft.com/en-us/library/aa383745.aspx
    # Windows 8
    add_compile_definitions (_WIN32_WINNT=0x0602 WINVER=0x0602)

    find_package (DirectX)

    if (MINGW)
        include (CheckCXXSourceCompiles)
        check_cxx_source_compiles ("
            #include <_mingw.h>
            #if __MINGW64_VERSION_MAJOR < 13
            #error
            #endif
            int main () { return 0; }"
            HAVE_MINGW_W64_13
        )
        if (NOT HAVE_MINGW_W64_13)
            if (CMAKE_SIZEOF_VOID_P EQUAL 4)
                set (clang_target i686-w64-mingw32-clang)
            else ()
                set (clang_target x86_64-w64-mingw32-clang)
            endif ()
            message (FATAL_ERROR
                "mingw-w64 13 or later is required, for its DirectX headers.\n"
                "If your Linux distribution has an older one, use llvm-mingw instead, which this downloads:\n"
                "  ci/build-mingw.sh ${clang_target}"
            )
        endif ()
    endif ()

    if (MSVC)
        # Log Windows SDK version
        unset (WINDOWS_SDK_VERSION)
        if (DEFINED CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
            set (WINDOWS_SDK_VERSION ${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION})
        elseif (DEFINED ENV{WindowsSDKLibVersion})
            string (REGEX REPLACE "\\\\$" "" WINDOWS_SDK_VERSION "$ENV{WindowsSDKLibVersion}")
        endif ()
        if (DEFINED WINDOWS_SDK_VERSION)
            message (STATUS "Using Windows SDK ${WINDOWS_SDK_VERSION}")
        endif ()

        # https://developer.microsoft.com/en-us/windows/projects/campaigns/windows-dev-essentials-how-windows-10-sdks-ship
        set (REQUIRED_WINDOWS_SDK 10.0.18362)
        if (NOT DirectX_D3D11_4_INCLUDE_FOUND)
            if (CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
                message (SEND_ERROR
                    "Windows ${REQUIRED_WINDOWS_SDK} SDK required, but ${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION} found.\n"
                    "Install it then select it by configuring with -DCMAKE_SYSTEM_VERSION=${REQUIRED_WINDOWS_SDK} option.")

            else ()
                message (SEND_ERROR
                    "Windows ${REQUIRED_WINDOWS_SDK} SDK required.\n"
                    "Install it then select it by invoking `vcvarsall.bat <arch> ${REQUIRED_WINDOWS_SDK}`"
                )
            endif ()
        endif ()
    endif ()

    set (ENABLE_EGL false)
elseif (APPLE)
    set (ENABLE_EGL false)
    add_compile_definitions (GL_SILENCE_DEPRECATION)
elseif (ENABLE_X11)
    find_package (X11)

    if (X11_FOUND)
        add_compile_definitions (HAVE_X11)
    else ()
        # Print a clear message when X11 is not found
        include (FindPackageMessage)
        find_package_message (X11 "Could not find X11" "")
    endif ()
endif ()

if (ENABLE_EGL AND ENABLE_WAFFLE)
    # Use Waffle for eglretrace
    find_package (PkgConfig REQUIRED)
    pkg_check_modules (WAFFLE REQUIRED IMPORTED_TARGET waffle-1)
endif ()

if (ENABLE_EGL AND NOT ENABLE_X11)
    add_compile_definitions (EGL_NO_X11)
endif ()


##############################################################################
# Set project build options

set (CMAKE_C_STANDARD 99)
set (CMAKE_C_STANDARD_REQUIRED ON)
set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

include (CheckCXXCompilerFlag)
include (CheckIncludeFileCXX)

# Project-wide compatibility headers
add_library (compat INTERFACE)
target_include_directories (compat INTERFACE ${PROJECT_SOURCE_DIR}/compat)

add_compile_definitions (
    __STDC_LIMIT_MACROS
    __STDC_FORMAT_MACROS
)

if (NOT WIN32)
    CHECK_CXX_COMPILER_FLAG("-fvisibility=hidden" CXX_COMPILER_FLAG_VISIBILITY)
    if (CXX_COMPILER_FLAG_VISIBILITY)
        add_compile_options (-fvisibility=hidden)
    endif ()
endif ()

if (MSVC)
    # NOTE: These two intentionally still edit CMAKE_CXX_FLAGS instead of using
    # add_compile_options: CMake has no abstraction for RTTI/exceptions, and the
    # defaults (/GR, /EHsc) can only be removed by editing the variable, as
    # otherwise cl.exe warns about (D9025) overriding them.  gui/ also relies
    # on being able to undo /GR- in CMAKE_CXX_FLAGS (Qt requires RTTI).
    #
    # No RTTI required
    string (REGEX REPLACE "/GR *" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /GR-")

    # Disable C++ exceptions
    add_compile_definitions (_HAS_EXCEPTIONS=0)
    string (REGEX REPLACE "/EHsc *" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /EHs-c-")

    # Avoid error LNK1322: cannot avoid potential ARM hazard
    if (NOT HAVE_X86)
        add_compile_options (/Gy)
    endif ()

    # Enable math constants defines
    add_compile_definitions (_USE_MATH_DEFINES)

    # No min/max macros
    add_compile_definitions (NOMINMAX)

    # Adjust warnings
    add_compile_definitions (_CRT_SECURE_NO_DEPRECATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
    add_compile_definitions (_SCL_SECURE_NO_DEPRECATE _SCL_SECURE_NO_WARNINGS)
    add_compile_options (-W3)
    # XXX: it's safer to use ssize_t everywhere instead of disabling warning
    add_compile_options (-wd4018) # signed/unsigned mismatch
    add_compile_options (-wd4063) # not a valid value for switch of enum
    add_compile_options (-wd4100) # unreferenced formal parameter
    add_compile_options (-wd4127) # conditional expression is constant
    add_compile_options (-wd4244) # conversion from 'type1' to 'type2', possible loss of data
    add_compile_options (-wd4267) # conversion from 'type1' to 'type2', possible loss of data
    add_compile_options (-wd4505) # unreferenced local function has been removed
    add_compile_options (-wd4512) # assignment operator could not be generated
    add_compile_options (-wd4577) # 'noexcept' used with no exception handling mode specified
    add_compile_options (-wd4800) # forcing value to bool 'true' or 'false' (performance warning)
else ()
    # Adjust warnings
    add_compile_options (-Wall)
    # XXX: it's safer to use ssize_t everywhere instead of disabling warning
    add_compile_options (-Wno-sign-compare) # comparison between signed and unsigned integer expressions
    add_compile_options (-Wno-address) # the address of ‘struct::member’ will never be NULL
    add_compile_options (-Wno-unused-variable -Wno-unused-but-set-variable) # common in generated code, and without assertions
    add_compile_options (-Wno-unknown-pragmas) # common in DirectX headers
    add_compile_options (-Wno-error=deprecated-declarations) # depends on the version of the dependencies

    # Disable strict aliasing assumptions.  We generate a lot of C++ code, and
    # it's not always easy to guarantee or spot when strict aliasing
    # assumptions are violated.  Above all, the benefit is not worth the risk.
    add_compile_options (-fno-strict-aliasing)

    if (CMAKE_CXX_COMPILER_ID MATCHES Clang)
        add_compile_options (-Wno-pointer-bool-conversion)
    else ()
        # Clang doesn't recognize the comments that mark the intended ones
        add_compile_options (-Wimplicit-fallthrough)
    endif ()

    # No RTTI required
    add_compile_options ($<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)

    # Disable C++ exceptions
    add_compile_options ($<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)

    if (HAVE_X86)
        # Enable SSE2 intrinsics on x86
        if (MINGW AND CMAKE_SIZEOF_VOID_P EQUAL 4)
            add_compile_options (-msse2 -mfpmath=sse)

            # And tell GCC to assume 4 bytes alignment, many Linux/Windows
            # applications only guarantee that, but not on systems where ABI
            # clearly states otherwise.
            #
            # See https://gcc.gnu.org/bugzilla/show_bug.cgi?id=38496
            if (CMAKE_CXX_COMPILER_ID MATCHES Clang)
                add_compile_options (-mstackrealign)
            else ()
                add_compile_options (-mincoming-stack-boundary=2)
            endif ()
        endif ()

        if (ENABLE_SSE42)
            if (CMAKE_CXX_COMPILER_ID STREQUAL GNU)
                add_compile_options (-msse4.2)
            endif ()
            add_compile_definitions (HAVE_SSE42)
        endif ()
    endif ()

    # Be nice to Eclipse
    add_compile_options (-fmessage-length=0)
endif ()

if (APPLE)
    check_cxx_source_compiles ("#include <AvailabilityMacros.h>\n#if MAC_OS_X_VERSION_MAX_ALLOWED >= 101200\nint main() { return 0; }\n#endif" HAVE_MACOSX_10_12_SDK)
    if (NOT HAVE_MACOSX_10_12_SDK)
        message (FATAL_ERROR "macOS 10.12 SDK or newer (i.e. Xcode 8.0 or newer) required")
    endif ()
endif ()

if (MINGW)
    if (NOT CMAKE_CXX_COMPILER_ID MATCHES Clang)
        execute_process (
            COMMAND "${CMAKE_COMMAND}" -E echo "#include <thread>\n#ifdef _GLIBCXX_GCC_GTHR_POSIX_H\n#error _GLIBCXX_GCC_GTHR_POSIX_H\n#endif"
            COMMAND "${CMAKE_CXX_COMPILER}" -x c++ -E -
            RESULT_VARIABLE STATUS_GTHREADS_POSIX
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if (NOT STATUS_GTHREADS_POSIX EQUAL 0)
            message (WARNING "MinGW with POSIX threads detected; Win32 threads recommended.")
        else ()
            # On older GCC versions use our C++11 threads implementation to avoid depending on winpthreads.
            # Newer GCC versions already support win32 threads.
            execute_process (
                COMMAND "${CMAKE_COMMAND}" -E echo "#include <thread>\n#ifdef _GLIBCXX_HAS_GTHREADS\n#error _GLIBCXX_HAS_GTHREADS\n#endif"
                COMMAND "${CMAKE_CXX_COMPILER}" -x c++ -E -
                RESULT_VARIABLE STATUS_GTHREADS
                OUTPUT_QUIET
                ERROR_QUIET
            )
            if (STATUS_GTHREADS EQUAL 0)
                target_include_directories (compat INTERFACE ${PROJECT_SOURCE_DIR}/compat/cxx11-threads)
            endif ()
        endif ()
    endif ()

    # Avoid depending on MinGW runtime DLLs
    if (NOT ENABLE_ASAN)
        add_link_options (-static -static-libgcc -static-libstdc++)
    endif ()

    if (CMAKE_CXX_COMPILER_ID MATCHES Clang)
        if (ENABLE_LLVM_PDB)
            # https://github.com/mstorsjo/llvm-mingw#pdb-support
            add_compile_options ($<$<CONFIG:Debug,RelWithDebInfo>:-gcodeview>)
            add_link_options (-Wl,-pdb=)
        else ()
            # Generate DWARF aranges debugging information.
            # https://github.com/jrfonseca/drmingw/issues/42
            add_compile_options ($<$<CONFIG:Debug,RelWithDebInfo>:-gdwarf-aranges>)
        endif ()
    endif ()

    # Avoid https://sourceforge.net/p/mingw-w64/bugs/892/
    #
    # XXX: This one is deliberately still directory-scoped: tests/ (a project in
    # its own right, built as a subdirectory) relies on inheriting it.
    include_directories (${PROJECT_SOURCE_DIR}/thirdparty/wrl)

elseif (ENABLE_STATIC_EXE)
    # Executables only: the wrappers (shared libraries) decide on their own
    # whether linking libstdc++ statically is safe.  See wrappers/CMakeLists.txt
    add_link_options ($<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:-static-libgcc>
                      $<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:-static-libstdc++>)
endif ()

if (ENABLE_FRAME_POINTER)
    # disable frame pointer omission
    if (MSVC)
        add_compile_options (/Oy-)
    else ()
        add_compile_options (-fno-omit-frame-pointer)
    endif ()
endif ()

if (WIN32)
    # Increase number of sections in obj files
    if (MSVC)
        add_compile_options (-bigobj)
    elseif (NOT CMAKE_CXX_COMPILER_ID MATCHES Clang)
        add_compile_options (-Wa,-mbig-obj)
    endif ()

    # Enable Data Execution Prevention and Address Space Layout Randomization
    if (MSVC)
        add_link_options (/NXCOMPAT /DYNAMICBASE)
    else ()
        add_link_options (-Wl,--nxcompat)

        # `--dynamicbase` causes ld segmentation fault with Ubuntu 20.04 MinGW
        # cross compilation toolchain, unless it's paired with
        # `--export-all-symbols`
        set (CMAKE_REQUIRED_LINK_OPTIONS "-Wl,--dynamicbase")
        check_cxx_source_compiles("int main() { return 0; }" HAVE_DYNAMICBASE)
        unset (CMAKE_REQUIRED_LINK_OPTIONS)
        if (HAVE_DYNAMICBASE)
            add_link_options (-Wl,--dynamicbase)
        endif ()
    endif ()

    # Use more than 2GB virtual memory address space for 32-bits processes
    # where available (3GB on 32-bits Windows with 4GT, 4GB on 64-bits Windows)
    if (CMAKE_SIZEOF_VOID_P EQUAL 4)
        if (MSVC)
            add_link_options (/LARGEADDRESSAWARE)
        else ()
            add_link_options (-Wl,--large-address-aware)
        endif ()
    endif ()
endif ()

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # For RTLD_DEFAULT and RTLD_NEXT
    add_compile_definitions (_GNU_SOURCE)
endif ()

include (TestBigEndian)
test_big_endian (HAVE_BIGENDIAN)
if (HAVE_BIGENDIAN)
    add_compile_definitions (HAVE_BIGENDIAN)
endif ()

# Put all executables into the same top level build directory, regardless of
# which subdirectory they are declared
set (CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})

if (BUILD_TESTING)
    enable_testing ()
endif ()
# Note that CMAKE_BUILD_TYPE cannot be used to tell the two apart: recent CMake
# gives it a default value even for multiple configuration generators, which
# would leave ctest without the `-C` it needs to find the test commands.
get_property (GENERATOR_IS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if (CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
    add_custom_target (check)
elseif (GENERATOR_IS_MULTI_CONFIG)
    # Multiple configuration
    add_custom_target (check COMMAND ${CMAKE_CTEST_COMMAND} -C "$<CONFIG>" --output-on-failure USES_TERMINAL)
else ()
    # Single configuration
    add_custom_target (check COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure USES_TERMINAL)
endif ()


##############################################################################
# Installation directories

if(DEFINED LIB_SUFFIX)
    message(WARNING
        "LIB_SUFFIX is no longer recognized, "
        "use the standard CMAKE_INSTALL_LIBDIR instead"
    )
endif()
if(DEFINED ARCH_SUBDIR)
    message(WARNING
        "ARCH_SUBDIR is no longer recognized, "
        "use the standard CMAKE_INSTALL_LIBDIR instead"
    )
endif()

if (WIN32 OR APPLE)
    # On Windows/MacOSX, applications are usually installed on a directory of
    # their own
    set (DOC_DEFAULT_INSTALL_DIR doc)
    set (LIB_INSTALL_DIR lib CACHE PATH "")
    set (LIB_ARCH_INSTALL_DIR lib CACHE PATH "")
else ()
    set (DOC_DEFAULT_INSTALL_DIR ${CMAKE_INSTALL_DOCDIR})
    set (LIB_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/${PROJECT_NAME} CACHE PATH "")
    set (LIB_ARCH_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/${PROJECT_NAME} CACHE PATH "")
endif ()

# Allow customization of the doc installation dir (Slackware uses different
# location)
set (DOC_INSTALL_DIR "${DOC_DEFAULT_INSTALL_DIR}" CACHE PATH "Documentation installation directory")

set (SCRIPTS_INSTALL_DIR ${LIB_INSTALL_DIR}/scripts CACHE PATH "")
set (WRAPPER_INSTALL_DIR ${LIB_ARCH_INSTALL_DIR}/wrappers CACHE PATH "")


##############################################################################
# Bundled dependencies
#
# We prefer to bundle and statically link against many dependencies:
# - on Windows to make it easy to deploy the wrappers DLLs
# - on unices to prevent symbol collisions when tracing applications that link
# against other versions of these libraries

if (NOT WIN32 AND NOT ENABLE_STATIC_EXE)

    if (NOT ENABLE_STATIC_SNAPPY)
        find_package (Snappy CONFIG)
    endif ()

    # zlib 1.2.4-1.2.5 made it impossible to read the last block of incomplete
    # gzip traces (e.g., apitrace-tests/traces/zlib-no-eof.trace).
    find_package (ZLIB 1.2.6)

    # FindPNG.cmake will search ZLIB internally (without requiring any particular
    # version), adding its include dirs and libraries, and overwriting ZLIB_FOUND.
    # So if the system's ZLIB was did not meet the our requirements, then there's
    # no safe way to use the system's PNG library.
    if (NOT APPLE AND ZLIB_FOUND)
        find_package (PNG)
    endif ()

    find_package (PkgConfig)
    if (PKG_CONFIG_FOUND)
        pkg_check_modules (BROTLIDEC IMPORTED_TARGET libbrotlidec>=1.0.7)
        pkg_check_modules (BROTLIENC IMPORTED_TARGET libbrotlienc>=1.0.7)
        pkg_check_modules (ZSTD IMPORTED_TARGET libzstd>=1.4.0)
    endif ()

    find_package (GTest)
endif ()

add_subdirectory (thirdparty)

# Instrument our own code for coverage, but not the third-party code above.
if (ENABLE_COVERAGE)
    if (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL Clang)
        # clang-cl: Clang's source-based coverage, as Visual Studio's LLVM has
        # the tools to report it (llvm-profdata and llvm-cov), but not gcov.
        #
        # Each instrumented binary writes a .profraw file, named after the
        # LLVM_PROFILE_FILE environment variable, when it exits (or, for a
        # DLL, when it's unloaded).  clang-cl makes the object files pull in
        # the profile runtime, so there's nothing to add when linking.
        add_compile_options (-fprofile-instr-generate -fcoverage-mapping)
    elseif (MSVC)
        message (FATAL_ERROR "ENABLE_COVERAGE requires GCC or Clang")
    else ()
        # gcov: each instrumented binary writes .gcda files next to its object
        # files when it exits (or, for a DLL, when it's unloaded), which gcovr
        # then reads.  Threads must update the counters atomically, otherwise
        # they can end up negative, which gcovr rejects.
        #
        # Not --coverage, as GCC ignores -fno-profile-arcs then, which
        # inject/preloader.cpp needs.
        add_compile_options (-fprofile-arcs -ftest-coverage -fprofile-update=prefer-atomic)
        add_link_options (--coverage)
    endif ()
    # For the DLLs whose custom entry point skips the runtime's atexit
    # handlers, which write the coverage data, to write it themselves.
    add_compile_definitions (ENABLE_COVERAGE)
endif ()

# We use bundled headers for all Khronos APIs, to guarantee support for both
# OpenGL and OpenGL ES at build time, because the OpenGL and OpenGL ES 1 APIs
# are so intertwined that conditional compilation extremely difficult. This
# also avoids missing/inconsistent declarations in system headers.
#
# XXX: This is deliberately still a directory-scoped include_directories(BEFORE):
# (a) it must precede system headers (e.g., Mesa's or the Windows SDK's) for
# every target that includes GL/EGL headers, however indirectly (Qt, X11,
# ...), and a per-target version can only guarantee ordering relative to the
# other dirs of the same target; and (b) tests/ inherits it.
include_directories (BEFORE ${PROJECT_SOURCE_DIR}/thirdparty/khronos)

# Convenience macro for adding unit tests
function (add_gtest name)
    add_executable (${name} ${ARGN})
    target_link_libraries (${name} PRIVATE GTest::GTest)
    add_dependencies (check ${name})
    add_test (NAME ${name} COMMAND ${name})
endfunction ()


##############################################################################
# Common libraries / utilities

add_subdirectory (lib)
add_subdirectory (dispatch)
add_subdirectory (helpers)
add_subdirectory (wrappers)
add_subdirectory (retrace)
add_subdirectory (frametrim)


##############################################################################
# CLI

if (ENABLE_CLI)
    if (WIN32)
        add_subdirectory (inject)
    endif ()
    add_subdirectory (cli)
    add_subdirectory (scripts)
endif ()


##############################################################################
# GUI

if (ENABLE_GUI AND Qt6_FOUND)
  add_subdirectory (gui)
endif ()


##############################################################################
# Additional tests

if (ENABLE_TESTS)
    if (NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
        message (EMIT_ERROR
                 "tests/CMakeLists.txt is missing, please do\n"
                 "  git clone https://github.com/apitrace/apitrace-tests tests")
    else ()
        add_subdirectory (tests)
    endif ()
endif ()

# clang-cl's ASan runtime is a DLL, which MSVC also has, incompatible, by the
# same name (and which MSBuild puts first in the Path, e.g., for the check
# target).  So copy the right one next to every binary, as Windows looks for
# DLLs in the executable's directory first.  This must be done at configure
# time, as add_custom_command can't add build events to targets of other
# directories.
if (ENABLE_ASAN AND MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL Clang)
    function (collect_binary_dirs dir)
        get_property (targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach (target IN LISTS targets)
            get_target_property (type ${target} TYPE)
            if (type STREQUAL EXECUTABLE OR type STREQUAL SHARED_LIBRARY)
                get_target_property (output_dir ${target} RUNTIME_OUTPUT_DIRECTORY)
            elseif (type STREQUAL MODULE_LIBRARY)
                get_target_property (output_dir ${target} LIBRARY_OUTPUT_DIRECTORY)
            else ()
                continue ()
            endif ()
            if (NOT output_dir)
                get_property (output_dir DIRECTORY "${dir}" PROPERTY BINARY_DIR)
            endif ()
            set_property (GLOBAL APPEND PROPERTY ASAN_BINARY_DIRS "${output_dir}")
        endforeach ()
        get_property (subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
        foreach (subdir IN LISTS subdirs)
            collect_binary_dirs ("${subdir}")
        endforeach ()
    endfunction ()
    collect_binary_dirs ("${CMAKE_CURRENT_SOURCE_DIR}")
    get_property (ASAN_BINARY_DIRS GLOBAL PROPERTY ASAN_BINARY_DIRS)
    list (REMOVE_DUPLICATES ASAN_BINARY_DIRS)
    set (ASAN_RUNTIME_DLL "${CLANG_RUNTIME_DIR}/clang_rt.asan_dynamic-x86_64.dll")
    foreach (output_dir IN LISTS ASAN_BINARY_DIRS)
        if (CMAKE_CONFIGURATION_TYPES)
            # Multi-config generators put binaries in per-config directories.
            # Debug isn't supported (see above).
            foreach (config IN LISTS CMAKE_CONFIGURATION_TYPES)
                if (NOT config STREQUAL Debug)
                    file (COPY "${ASAN_RUNTIME_DLL}" DESTINATION "${output_dir}/${config}")
                endif ()
            endforeach ()
        else ()
            file (COPY "${ASAN_RUNTIME_DLL}" DESTINATION "${output_dir}")
        endif ()
    endforeach ()
endif ()


##############################################################################
# Versioning

find_package (Git)
add_custom_target (version
    BYPRODUCTS
        ${PROJECT_BINARY_DIR}/version.h
    COMMAND
        ${CMAKE_COMMAND} -D SRC=${PROJECT_SOURCE_DIR}/version.h.in
                         -D DST=${PROJECT_BINARY_DIR}/version.h
                         -D GIT_EXECUTABLE="${GIT_EXECUTABLE}"
                         -P ${PROJECT_SOURCE_DIR}/cmake/GenerateVersion.cmake
)

##############################################################################
# Packaging

install (
    FILES
        README.markdown
        docs/BUGS.markdown
        docs/SECURITY.md
        docs/USAGE.markdown
    DESTINATION ${DOC_INSTALL_DIR}
)
install (
    FILES LICENSE
    DESTINATION ${DOC_INSTALL_DIR}
    RENAME LICENSE.txt
)

# External scripts rely upon CPACK_PACKAGE_VERSION=latest for determining URLs
# for the latest artifacts.
set (CPACK_PACKAGE_VERSION "latest")
# https://docs.github.com/en/actions/reference/environment-variables#default-environment-variables
if ("$ENV{GITHUB_ACTIONS}" STREQUAL "true" AND "$ENV{GITHUB_REF}" MATCHES [[^refs/tags/([^/]*)$]])
    set (CPACK_PACKAGE_VERSION "${CMAKE_MATCH_1}")
endif ()

# cpack mistakenly detects Mingw-w64 as win32
if (MINGW)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set (CPACK_SYSTEM_NAME win64)
    endif ()
endif ()

# distinguish the Windows Arm packages
if (WIN32 AND NOT HAVE_X86)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        set (CPACK_SYSTEM_NAME win64-arm)
    else ()
        set (CPACK_SYSTEM_NAME win32-arm)
    endif ()
endif ()
if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
    set (CPACK_SYSTEM_NAME Linux-arm64)
endif ()

# See http://www.vtk.org/Wiki/CMake:CPackPackageGenerators
if (WIN32)
    set (CPACK_GENERATOR "7Z")
elseif (APPLE)
    set (CPACK_GENERATOR "DragNDrop")
else ()
    set (CPACK_GENERATOR "TBZ2")
endif ()

include(CPack)
