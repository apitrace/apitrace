#!/bin/bash

# Build MinGW binaries and run the unit tests.
#
# Tests run through WINE, inside a headless X session (xwfb-run), including
# inside WSL.
#
# Environment:
#   WINE         wine executable (default: wine from PATH)
#   WINESERVER   wineserver executable (default: wineserver from PATH or
#                /usr/lib/x86_64-linux-gnu/wine)
#   WINEPREFIX   wine prefix (default: $BUILD_DIR/wine)
#   BUILD_DIR    build directory (default: $PWD/build)
#   DOWNLOADS    cache directory for downloaded files (default: $PWD/downloads)

set -eux

# Run everything, including wineserver, inside a single headless X session.
if [ -z "${HEADLESS_SESSION:-}" ]
then
    export HEADLESS_SESSION=true
    # https://gitlab.freedesktop.org/ofourdan/xwayland-run
    exec xwfb-run -c weston -n 77 -s \\-nolisten -s unix -s \\-geometry -s 2024x1200 -- "$0" "$@"
else
    # xwfb-run redirects stderr to null, so redirect stderr to stdout here
    exec 2>&1
fi

test $# -gt 0 || set -- mingw32 mingw64

test ! -d /usr/lib/ccache || export PATH="/usr/lib/ccache:$PATH"

BUILD_DIR=${BUILD_DIR:-$PWD/build}
mkdir -p $BUILD_DIR
DOWNLOADS=${DOWNLOADS:-$PWD/downloads}
mkdir -p $DOWNLOADS

export CTEST_PARALLEL_LEVEL=${CTEST_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}

WINE=${WINE:-$(which wine)}

$WINE --version

# Prevent Gecko/Mono installation dialogues, use Microsoft's d3dcompiler_47.dll
# (see below), and prefer apitrace's wrapper DLLs over WINE's builtin ones, as
# otherwise WINE resolves the wrappers to the already loaded builtins and
# nothing gets traced.  (tests/app_driver.py sets the latter too, but only when
# WINEDLLOVERRIDES is unset.)
export WINEDLLOVERRIDES="mscoree,mshtml=;d3dcompiler_47=n;opengl32,ddraw,d3d8,d3d9,d3d10,d3d11,dxgi=n,b"

export WINEPREFIX=${WINEPREFIX:-$BUILD_DIR/wine}
if ! test -d $WINEPREFIX
then
    $WINE wineboot.exe --init
    $WINE reg.exe ADD 'HKCU\Software\Wine\winedbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f
fi

# Use Microsoft's d3dcompiler_47.dll instead of WINE's, so that shader
# disassembly (which apitrace puts in traces) is the same as on Windows.
#
# Extracted from the Windows SDK's redistributables, packaged by Microsoft at
# https://www.nuget.org/packages/Microsoft.Windows.SDK.CPP
sdkVersion=10.0.28000.3231
sdkDigest=bd4d044d4ebde9841fcb89572f803ecf617f13740c433a87a5c1bab6e275fece
sdkPackage=$DOWNLOADS/microsoft.windows.sdk.cpp.$sdkVersion.nupkg
if [ ! -f $WINEPREFIX/drive_c/windows/system32/d3dcompiler_47.native.$sdkVersion ]
then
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
    7z x -y -o$DOWNLOADS/d3dcompiler $sdkPackage c/Redist/D3D/x64/d3dcompiler_47.dll c/Redist/D3D/x86/d3dcompiler_47.dll > /dev/null
    # 64-bit DLLs go to system32, and 32-bit ones to syswow64 (on 64-bit prefixes)
    if [ -d $WINEPREFIX/drive_c/windows/syswow64 ]
    then
        install -m 644 $DOWNLOADS/d3dcompiler/c/Redist/D3D/x64/d3dcompiler_47.dll $WINEPREFIX/drive_c/windows/system32/
        install -m 644 $DOWNLOADS/d3dcompiler/c/Redist/D3D/x86/d3dcompiler_47.dll $WINEPREFIX/drive_c/windows/syswow64/
    else
        install -m 644 $DOWNLOADS/d3dcompiler/c/Redist/D3D/x86/d3dcompiler_47.dll $WINEPREFIX/drive_c/windows/system32/
    fi
    touch $WINEPREFIX/drive_c/windows/system32/d3dcompiler_47.native.$sdkVersion
fi

export WINEDEBUG="${WINEDEBUG:--all}"

# Start a persistent wineserver, and run a process to start WINE's services,
# with standard handles redirected, so that CTest doesn't wait for them, which
# it would if winedevice.exe inherited its output pipes.  Kill it on exit.
#
# Ubuntu 26.04 installs wineserver only in /usr/lib/x86_64-linux-gnu/wine/.
WINESERVER=${WINESERVER:-$(PATH=$PATH:/usr/lib/x86_64-linux-gnu/wine which wineserver)}
trap '$WINESERVER -k || true' EXIT
{ $WINESERVER -p && $WINE cmd.exe /c exit; } </dev/null >/dev/null 2>&1 || true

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
    local mesaVersion=26.3.1 mesaArch mesaDigest
    case $1 in
    mingw64) mesaArch=x64 mesaDigest=78747cf3e4f364c8087150d88f1785f514f4168239c4c1a813dc227eb9860e50;;
    mingw32) mesaArch=x86 mesaDigest=c8eee81dc02b2b5480db123b278936362348e2da24c567aca8fe8d05ad5cc607;;
    *) return 0;;
    esac
    local mesaArchive=mesa-llvmpipe-$mesaArch-$mesaVersion.7z
    local mesaDir=$DOWNLOADS/apitrace-build-mesa-$mesaVersion/$mesaArch
    if [ ! -f $mesaDir/opengl32.dll ]
    then
        mkdir -p $mesaDir
        if [ ! -f $mesaDir/../$mesaArchive ]
        then
            curl -fsSL -o $mesaDir/../$mesaArchive https://github.com/apitrace/build-mesa/releases/download/$mesaVersion/$mesaArchive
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

for target
do
    test -f cmake/toolchain/$target.cmake
    test -f dxsdk/Cache-$target.cmake
    if [ ! $BUILD_DIR/$target/CMakeCache.txt -nt "$0" ]
    then
        cmake \
            -S . \
            -B $BUILD_DIR/$target \
            -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchain/$target.cmake \
            -C dxsdk/Cache-$target.cmake \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_EXPORT_COMPILE_COMMANDS=YES \
            -DENABLE_GUI=NO
    fi
    traceLibGL=${TRACE_LIBGL:-$(mesa_llvmpipe $target)}
    cmake -B $BUILD_DIR/$target -DCMAKE_CROSSCOMPILING_EMULATOR=$WINE -DENABLE_TESTS=1 -DTRACE_LIBGL:STRING=${traceLibGL:+$(winepath -w "$traceLibGL")}
    cmake --build $BUILD_DIR/$target --use-stderr
    # Make "python" (run by `apitrace diff`, etc) available to WINE, by running
    # the host's Python.
    install -m 755 $BUILD_DIR/$target/tests/python.exe $BUILD_DIR/$target/tests/python.sh $WINEPREFIX/drive_c/windows/
    export WINE
    # Tracing under WINE is occasionally flaky when the machine is loaded: the
    # traced process sometimes ends without the wrapper flushing its trace, so
    # retry failed tests a couple of times (the root cause is still being
    # investigated).
    (cd $BUILD_DIR/$target && ctest --output-on-failure --repeat until-pass:3)
    if [ "${PACKAGE:-false}" = true -o "${GITHUB_ACTIONS:-false}" = true ]
    then
        cmake --build $BUILD_DIR/$target --use-stderr --target package
    fi
done
