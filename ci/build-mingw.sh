#!/bin/bash

# Build MinGW binaries and run the unit tests.
#
# Tests run through WINE, inside a headless X session (ci/headless.sh),
# including inside WSL.
#
# Targets (default: i686-w64-mingw32-clang x86_64-w64-mingw32-clang):
#   i686-w64-mingw32-clang,
#   x86_64-w64-mingw32-clang    llvm-mingw's Clang, downloaded on first use,
#                               tested with the host's x86 WINE
#   mingw32, mingw64            the distribution's GCC, tested with the host's
#                               x86 WINE.  Needs mingw-w64 13 or later, which
#                               Ubuntu 24.04 doesn't have
#   aarch64-w64-mingw32-clang   llvm-mingw's Clang, tested with arm64 WINE, run
#                               in an arm64 container (see ci/arm64/wine), so
#                               natively on arm64 hosts, and emulated (qemu-user)
#                               on x86_64 ones
#
# Environment:
#   WINE         wine executable (default: wine from PATH), for the x86 and
#                x86_64 targets
#   WINESERVER   wineserver executable (default: wineserver from PATH or
#                /usr/lib/x86_64-linux-gnu/wine), for the x86 and x86_64 targets
#   WINEPREFIX   wine prefix (default: $BUILD_DIR/wine), for the x86 and x86_64
#                targets.  The Direct3D 12 tests use another, $WINEPREFIX-d3d12
#   VK_LOADER_DRIVERS_SELECT
#                Vulkan drivers for the Direct3D 12 tests, as file name patterns
#                (default: lvp_icd*, Mesa's software one)
#   BUILD_DIR    build directory (default: $PWD/build)
#   DOWNLOADS    cache directory for downloaded files (default: $PWD/downloads)
#   COVERAGE     1 to build with code coverage, and report it, with gcovr, in
#                $BUILD_DIR/<target> (default: 0).  See ci/coverage-report.sh
#   SANITIZE     1 to build, in $BUILD_DIR/<target>-sanitize, and test with
#                Address and Undefined Behavior Sanitizers.  Only for
#                x86_64-w64-mingw32-clang: GCC has no sanitizer runtimes for
#                Windows, and ASan's for i686 fails to start under WINE
#                (default: 0)
#   WERROR       1 to fail on compiler warnings (default: 1, or 0 on CI)

set -eux

# Run everything, including wineserver, inside a single headless X session.
if [ -z "${HEADLESS_SESSION:-}" ]
then
    export HEADLESS_SESSION=true
    exec ci/headless.sh "$0" "$@"
fi

test $# -gt 0 || set -- i686-w64-mingw32-clang x86_64-w64-mingw32-clang

if [ "${CI:-false}" = true ]
then
    WERROR=${WERROR:-0}
else
    WERROR=${WERROR:-1}
fi

# Unlike its clients, wineserver doesn't raise the limit of open files, and tests
# running in parallel can need more than the usual 1024
ulimit -Sn "$(ulimit -Hn)"

test ! -d /usr/lib/ccache || export PATH="/usr/lib/ccache:$PATH"

BUILD_DIR=${BUILD_DIR:-$PWD/build}
mkdir -p $BUILD_DIR
DOWNLOADS=${DOWNLOADS:-$PWD/downloads}
mkdir -p $DOWNLOADS

COVERAGE=${COVERAGE:-0}
SANITIZE=${SANITIZE:-0}

export CTEST_PARALLEL_LEVEL=${CTEST_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}

# The x86 and x64 WINE, used by the x86 and x86_64 targets (if any, as arm64
# hosts have none)
host_wine=${WINE:-$(command -v wine || true)}
host_wineprefix=${WINEPREFIX:-$BUILD_DIR/wine}
host_wineserver=${WINESERVER:-$(PATH=$PATH:/usr/lib/x86_64-linux-gnu/wine command -v wineserver || true)}

# Prevent Gecko/Mono installation dialogues, use Microsoft's d3dcompiler_47.dll
# (see below), and prefer apitrace's wrapper DLLs over WINE's builtin ones, as
# otherwise WINE resolves the wrappers to the already loaded builtins and
# nothing gets traced.  (tests/app_driver.py sets the latter too, but only when
# WINEDLLOVERRIDES is unset.)
#
# In the prefix for the Direct3D 12 tests, d3d12core.dll is vkd3d-proton's.
export WINEDLLOVERRIDES="mscoree,mshtml=;d3dcompiler_47=n;d3d12core=n,b;opengl32,ddraw,d3d8,d3d9,d3d10,d3d11,d3d12,dxgi=n,b"

export WINEDEBUG="${WINEDEBUG:--all}"

# Wine servers started so far, as WINEPREFIX and WINESERVER pairs, stopped on
# exit.
wine_servers=()
stop_wine_servers () {
    local i
    for ((i = 0; i < ${#wine_servers[@]}; i += 2))
    do
        WINEPREFIX=${wine_servers[i]} ${wine_servers[i+1]} -k || true
    done
}
trap stop_wine_servers EXIT

# Select the WINE, wineserver and prefix for the given target
target_wine () {
    case $1 in
    aarch64-w64-mingw32-clang)
        # arm64 WINE, in its own container, with a prefix of its own (see
        # ci/arm64/wine)
        WINE=$PWD/ci/arm64/wine
        WINESERVER=$PWD/ci/arm64/wineserver
        WINEPREFIX=$BUILD_DIR/wine-arm64
        wine_arm64=1
        ;;
    *)
        if [ -z "$host_wine" ]
        then
            echo "error: no wine found, to test $1 with" >&2
            exit 1
        fi
        WINE=$host_wine
        WINESERVER=$host_wineserver
        WINEPREFIX=$host_wineprefix
        wine_arm64=0
        ;;
    esac
    d3d12=0
    export WINE WINESERVER WINEPREFIX
    $WINE --version
}

# Install Microsoft's d3dcompiler_47.dll into the prefix, for the given
# architectures, as arch:dir pairs, with dir in the prefix's drive_c/windows.
#
# Extracted from the Windows SDK's redistributables, packaged by Microsoft at
# https://www.nuget.org/packages/Microsoft.Windows.SDK.CPP
install_d3dcompiler () {
    local sdkVersion=10.0.28000.3231
    local sdkDigest=bd4d044d4ebde9841fcb89572f803ecf617f13740c433a87a5c1bab6e275fece
    local stamp=$WINEPREFIX/drive_c/windows/system32/d3dcompiler_47.native.$sdkVersion
    local sdkPackage=$DOWNLOADS/microsoft.windows.sdk.cpp.$sdkVersion.nupkg
    local pair

    if [ -f $stamp ]
    then
        return
    fi
    if [ ! -f $sdkPackage ]
    then
        curl -fsSL -o $sdkPackage https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.cpp/$sdkVersion/microsoft.windows.sdk.cpp.$sdkVersion.nupkg
    fi
    if ! echo "$sdkDigest  $sdkPackage" | sha256sum -c -
    then
        rm -f $sdkPackage
        exit 1
    fi
    rm -rf $DOWNLOADS/d3dcompiler
    7z x -y -o$DOWNLOADS/d3dcompiler $sdkPackage c/Redist/D3D/x64/d3dcompiler_47.dll c/Redist/D3D/x86/d3dcompiler_47.dll c/Redist/D3D/arm64/d3dcompiler_47.dll > /dev/null
    for pair in "$@"
    do
        install -m 644 $DOWNLOADS/d3dcompiler/c/Redist/D3D/${pair%%:*}/d3dcompiler_47.dll $WINEPREFIX/drive_c/windows/${pair#*:}/
    done
    touch $stamp
}

# Install vkd3d-proton's Direct3D 12 into the prefix, and DXVK's DXGI, which it
# needs, for the given architectures, as arch:dir pairs like above.
#
# With WINE's own Direct3D 12, the tracer can't track the writes to mapped
# memory.  WINE's Direct3D 10 and 11 need its own DXGI, hence the separate
# prefix.  DXVK 3 needs a newer Vulkan driver than Ubuntu 24.04's lavapipe.
install_vkd3d_proton () {
    local vkd3dVersion=3.2
    local vkd3dDigest=48c7bec7ce0846d045d97998a66a9d1a34bc7643ef6dae75a3cb81e810d08d9b
    local vkd3dArchive=$DOWNLOADS/vkd3d-proton-$vkd3dVersion.tar.zst
    local dxvkVersion=2.7.1
    local dxvkDigest=d85ce7c79f57ecd765aaa1b9e7007cb875e6fde9f6d331df799bce73d513ce87
    local dxvkArchive=$DOWNLOADS/dxvk-$dxvkVersion.tar.gz
    local stamp=$WINEPREFIX/drive_c/windows/system32/d3d12.vkd3d-proton.$vkd3dVersion.dxvk.$dxvkVersion
    local pair arch dir

    if [ -f $stamp ]
    then
        return
    fi
    if [ ! -f $vkd3dArchive ]
    then
        curl -fsSL -o $vkd3dArchive https://github.com/HansKristian-Work/vkd3d-proton/releases/download/v$vkd3dVersion/vkd3d-proton-$vkd3dVersion.tar.zst
    fi
    if [ ! -f $dxvkArchive ]
    then
        curl -fsSL -o $dxvkArchive https://github.com/doitsujin/dxvk/releases/download/v$dxvkVersion/dxvk-$dxvkVersion.tar.gz
    fi
    if ! echo "$vkd3dDigest  $vkd3dArchive" | sha256sum -c -
    then
        rm -f $vkd3dArchive
        exit 1
    fi
    if ! echo "$dxvkDigest  $dxvkArchive" | sha256sum -c -
    then
        rm -f $dxvkArchive
        exit 1
    fi
    tar -xf $vkd3dArchive -C $DOWNLOADS
    tar -xf $dxvkArchive -C $DOWNLOADS
    for pair in "$@"
    do
        arch=${pair%%:*}
        dir=$WINEPREFIX/drive_c/windows/${pair#*:}
        install -m 644 $DOWNLOADS/vkd3d-proton-$vkd3dVersion/$arch/d3d12.dll $DOWNLOADS/vkd3d-proton-$vkd3dVersion/$arch/d3d12core.dll $dir/
        # DXVK calls it x32
        install -m 644 $DOWNLOADS/dxvk-$dxvkVersion/${arch/x86/x32}/dxgi.dll $dir/
    done
    touch $stamp
}

# Create the prefix (once), and start its wineserver, with WINE's services
# started, with standard handles redirected, so that CTest doesn't wait for
# them, which it would if winedevice.exe inherited its output pipes.  Likewise
# for the desktop (explorer.exe), which exits unless a program, here Notepad,
# keeps using it.
#
# Ubuntu 26.04 installs wineserver only in /usr/lib/x86_64-linux-gnu/wine/.
wine_init () {
    case " ${wine_prefixes:-} " in
    *" $WINEPREFIX "*)
        return
        ;;
    esac
    wine_prefixes="${wine_prefixes:-} $WINEPREFIX"
    wine_servers+=("$WINEPREFIX" "$WINESERVER")

    if [ ! -f $WINEPREFIX/system.reg ]
    then
        $WINE wineboot.exe --init
        $WINE reg.exe ADD 'HKCU\Software\Wine\winedbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f
        # Otherwise wineserver -p below fails, as this one is still running
        $WINESERVER -w
    fi

    # Use Microsoft's d3dcompiler_47.dll instead of WINE's, so that shader
    # disassembly (which apitrace puts in traces) is the same as on Windows.
    # 64-bit DLLs go to system32, and 32-bit ones to syswow64 (on 64-bit
    # prefixes).
    if [ "$wine_arm64" = 1 ]
    then
        install_d3dcompiler arm64:system32
    elif [ -d $WINEPREFIX/drive_c/windows/syswow64 ]
    then
        install_d3dcompiler x64:system32 x86:syswow64
    else
        install_d3dcompiler x86:system32
    fi

    if [ "$d3d12" = 1 ]
    then
        if [ -d $WINEPREFIX/drive_c/windows/syswow64 ]
        then
            install_vkd3d_proton x64:system32 x86:syswow64
        else
            install_vkd3d_proton x86:system32
        fi
    fi

    # Fails if already running, e.g., after an interrupted run
    $WINESERVER -p </dev/null >/dev/null 2>&1 || true
    $WINE start.exe /min notepad.exe </dev/null >/dev/null 2>&1
}

# Use Mesa's llvmpipe software OpenGL implementation (the same one used on
# native Windows, see ci/build-msvc.ps1) for the OpenGL tests, instead of WINE's
# OpenGL, which is slower, depends on the host's GL driver, and has bugs that
# make some tests fail.  The tracer and glretrace honor TRACE_LIBGL.
#
# Binaries from https://github.com/apitrace/build-mesa/releases (single-DLL
# llvmpipe builds, statically linked, no extra DLL dependencies), the same as
# build-msvc.ps1 downloads, sharing the same cache.
#
# Set TRACE_LIBGL to override (a Windows or Unix path to an opengl32.dll).
mesa_llvmpipe() {
    # The release tag is the Mesa version, plus -N for rebuilds
    local mesaRelease=26.3.1-1 mesaVersion=26.3.1 mesaArch mesaDigest
    case $1 in
    mingw64|x86_64-w64-mingw32-clang) mesaArch=x64 mesaDigest=75380fb55a34102b2bd43dfe860ff87caff17a965c3d19de58354c43982ba290;;
    mingw32|i686-w64-mingw32-clang) mesaArch=x86 mesaDigest=1516ed42693d0638eb9336fd178966dd6512d9a2cb964d8150e4fcc348afecf4;;
    aarch64-w64-mingw32-clang) mesaArch=arm64 mesaDigest=103a59b009cd2ec808cacadbeff6a0facde5235ec0f5162abe9ffb1a9bfb6539;;
    *) return 0;;
    esac
    local mesaArchive=mesa-llvmpipe-$mesaArch-$mesaVersion.7z
    local mesaDir=$DOWNLOADS/apitrace-build-mesa-$mesaRelease/$mesaArch
    if [ ! -f $mesaDir/opengl32.dll ]
    then
        mkdir -p $mesaDir
        if [ ! -f $mesaDir/../$mesaArchive ]
        then
            curl -fsSL -o $mesaDir/../$mesaArchive https://github.com/apitrace/build-mesa/releases/download/$mesaRelease/$mesaArchive
        fi
        if ! echo "$mesaDigest  $mesaDir/../$mesaArchive" | sha256sum -c - >&2
        then
            rm -f $mesaDir/../$mesaArchive
            return 1
        fi
        7z x -y -o$mesaDir $mesaDir/../$mesaArchive opengl32.dll > /dev/null
    fi
    echo $mesaDir/opengl32.dll
}

# Download (once) llvm-mingw's Clang, for the clang targets, and link it to where
# their toolchain files look for it.  It's not put on the PATH, as ccache would
# then run its g++ for the GCC targets.
llvm_mingw () {
    . ci/dependencies-clang.sh
    local archive=$DOWNLOADS/$llvm_archive
    if [ ! -f $archive ]
    then
        curl -fsSL -o $archive.tmp https://github.com/mstorsjo/llvm-mingw/releases/download/$llvm_release/$llvm_archive
        if ! echo "$llvm_sum  $archive.tmp" | sha256sum -c -
        then
            rm -f $archive.tmp
            return 1
        fi
        mv $archive.tmp $archive
    fi
    test -d $DOWNLOADS/$llvm_basename || tar -xJf $archive -C $DOWNLOADS
    mkdir -p downloads
    ln -sfn $DOWNLOADS/$llvm_basename downloads/llvm-mingw
}

# Delete the coverage data of earlier runs
coverage_reset () {
    if [ "$COVERAGE" = 1 ]
    then
        find "$1" -name '*.gcda' -delete
    fi
}

# Report the coverage, by the tests, of the given build directory and target
coverage_report () {
    local gcov
    if [ "$COVERAGE" != 1 ]
    then
        return
    fi
    case $2 in
    *-clang)
        gcov="$DOWNLOADS/$llvm_basename/bin/llvm-cov gcov"
        ;;
    mingw32)
        gcov=i686-w64-mingw32-gcov
        ;;
    mingw64)
        gcov=x86_64-w64-mingw32-gcov
        ;;
    esac
    ci/coverage-report.sh "$1" "$gcov"
}

for target
do
    test -f cmake/toolchain/$target.cmake
    build_dir=$BUILD_DIR/$target
    case $target in
    *-clang)
        llvm_mingw
        ;;
    esac
    sanitize_args=()
    test_env=()
    if [ "$SANITIZE" = 1 ]
    then
        if [ $target != x86_64-w64-mingw32-clang ]
        then
            echo "error: SANITIZE=1 is not supported for $target" >&2
            exit 1
        fi
        build_dir=$build_dir-sanitize
        # GL functions are commonly called through pointers of slightly
        # different types (e.g., by GLFW and glad), hence no function check
        sanitize_flags="-fsanitize=undefined -fno-sanitize=function"
        sanitize_args=(-DENABLE_ASAN=ON "-DCMAKE_C_FLAGS=$sanitize_flags" "-DCMAKE_CXX_FLAGS=$sanitize_flags")
        # ASan's runtime is a DLL, and disables static linking of the others
        export WINEPATH="Z:$DOWNLOADS/$llvm_basename/x86_64-w64-mingw32/bin"
        # WINE's C runtime compares strings with memcmp, past their end
        export ASAN_OPTIONS=${ASAN_OPTIONS:-strict_memcmp=0}
        export UBSAN_OPTIONS=${UBSAN_OPTIONS:-halt_on_error=1:print_stacktrace=1}
        # Otherwise every process would use over 4 GiB of memory
        test_env=(LD_PRELOAD=$build_dir/wine-vprot.so)
    fi
    target_wine $target
    wine_init
    # From scratch, as CMake doesn't change the compiler of existing build trees
    if [ ! $build_dir/CMakeCache.txt -nt "$0" ] || [ ! $build_dir/CMakeCache.txt -nt ci/dependencies-clang.sh ]
    then
        cmake --fresh \
            -S . \
            -B $build_dir \
            -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchain/$target.cmake \
            "${sanitize_args[@]}" \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_COMPILE_WARNING_AS_ERROR=$WERROR \
            -DCMAKE_EXPORT_COMPILE_COMMANDS=YES \
            -DENABLE_GUI=NO
    fi
    traceLibGL=${TRACE_LIBGL:-$(mesa_llvmpipe $target)}
    # With the target's WINE, as the host's (if any, as arm64 hosts have none)
    # would turn the arm64 prefix into an x86_64 one, which arm64 WINE then
    # fails to start in.
    cmake -B $build_dir -DCMAKE_CROSSCOMPILING_EMULATOR=$WINE -DENABLE_TESTS=1 -DENABLE_COVERAGE=$([ "$COVERAGE" = 1 ] && echo ON || echo OFF) -DTRACE_LIBGL:STRING=${traceLibGL:+$($WINE winepath -w "$traceLibGL")}
    cmake --build $build_dir --use-stderr
    # Make "python" (run by `apitrace diff`, etc) available to WINE, by running
    # the host's Python.
    install -m 755 $build_dir/tests/python.exe $build_dir/tests/python.sh $WINEPREFIX/drive_c/windows/
    if [ "$SANITIZE" = 1 ]
    then
        cc -O2 -Wall -fno-builtin -shared -fPIC -o $build_dir/wine-vprot.so ci/wine-vprot.c
    fi
    # Time out tests after 5 minutes, so that a hung one fails, instead of
    # stalling the whole build.  Tests take a few seconds at most.
    excluded_tests=()
    if [ -z "$traceLibGL" ]
    then
        # Without Mesa's opengl32.dll (no download for the target), GL goes
        # through WINE's opengl32, which doesn't crash on the bad pointers that
        # app_gl_exception and replay_crash pass, and gives a double buffered
        # default framebuffer where app_gl_default_sb expects a single one.
        excluded_tests+=(app_gl_exception app_gl_default_sb replay_crash)
    fi
    case $target in
    aarch64-w64-mingw32-clang)
        if [ -n "$traceLibGL" ]
        then
            # With Mesa's opengl32.dll under arm64 WINE, LoadLibrary("OPENGL32")
            # returns Mesa's rather than the wrapper, so app_gl_dlopen's
            # glClearColor isn't traced, and replay_crash's stack walk stops in
            # Mesa's frames, never reaching glretrace's.
            excluded_tests+=(app_gl_dlopen replay_crash)
        fi
        ;;
    mingw32|i686-w64-mingw32-clang)
        # The replayed snapshot doesn't match the reference image for x86
        # binaries under WINE 10 (it does under WINE 9), with GCC and Clang
        # alike.
        excluded_tests+=(app_d3d9_map_readonly)
        ;;
    esac
    # Run below
    excluded_tests+=('app_d3d12_.*')
    ctest_args=()
    if [ ${#excluded_tests[@]} -gt 0 ]
    then
        ctest_args+=(--exclude-regex "^($(IFS='|'; echo "${excluded_tests[*]}"))\$")
    fi
    coverage_reset $build_dir
    ctest_status=0
    (cd $build_dir && env "${test_env[@]}" ctest --output-on-failure --timeout 300 "${ctest_args[@]}") || ctest_status=$?
    # vkd3d-proton has no arm64 builds.  With ASan, the application deadlocks when
    # traced, after creating the device, which is when the tracer hooks the
    # system's wait functions.
    if [ "$wine_arm64" = 0 ] && [ "$SANITIZE" != 1 ]
    then
        d3d12=1
        WINEPREFIX=$WINEPREFIX-d3d12
        wine_init
        # Otherwise vkd3d-proton writes its shader cache to the current directory
        test_env+=(VKD3D_SHADER_CACHE_PATH=0 "VK_LOADER_DRIVERS_SELECT=${VK_LOADER_DRIVERS_SELECT:-lvp_icd*}")
        (cd $build_dir && env "${test_env[@]}" ctest --output-on-failure --timeout 300 --tests-regex '^app_d3d12_' --no-tests=error) || ctest_status=$?
    fi
    coverage_report $build_dir $target
    test $ctest_status -eq 0
    if [ "$SANITIZE" != 1 ] && [ "${PACKAGE:-false}" = true -o "${GITHUB_ACTIONS:-false}" = true ]
    then
        cmake --build $build_dir --use-stderr --target package
    fi
done
