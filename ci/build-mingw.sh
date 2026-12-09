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

set -eux

# Run everything, including wineserver, inside a single headless X session.
if [ -z "${HEADLESS_SESSION:-}" ]
then
    export HEADLESS_SESSION=true
    # https://gitlab.freedesktop.org/ofourdan/xwayland-run
    exec xwfb-run -c weston -n 77 -s \\-nolisten -s unix -s \\-geometry -s 2024x768 -- "$0" "$@"
else
    # xwfb-run redirects stderr to null, so redirect stderr to stdout here
    exec 2>&1
fi

test $# -gt 0 || set -- mingw32 mingw64

test ! -d /usr/lib/ccache || export PATH="/usr/lib/ccache:$PATH"

BUILD_DIR=${BUILD_DIR:-$PWD/build}
mkdir -p $BUILD_DIR

WINE=${WINE:-$(which wine)}

$WINE --version

# Prevent Gecko/Mono installation dialogues
export WINEDLLOVERRIDES="mscoree,mshtml="

export WINEPREFIX=${WINEPREFIX:-$BUILD_DIR/wine}
if ! test -d $WINEPREFIX
then
    $WINE wineboot.exe --init
    $WINE reg.exe ADD 'HKCU\Software\Wine\winedbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f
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
    cmake -B $BUILD_DIR/$target -DCMAKE_CROSSCOMPILING_EMULATOR=$WINE
    cmake --build $BUILD_DIR/$target --use-stderr
    cmake --build $BUILD_DIR/$target --use-stderr --target check
    if [ "${PACKAGE:-false}" = true -o "${GITHUB_ACTIONS:-false}" = true ]
    then
        cmake --build $BUILD_DIR/$target --use-stderr --target package
    fi
done
