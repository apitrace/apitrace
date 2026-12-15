[![Build Status](https://github.com/apitrace/apitrace/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/apitrace/apitrace/actions/workflows/build.yml)


# Requirements #

Requirements common for all platforms:

* C++ 17 compiler

* Python version 3.6 or newer

  * Python Image Library

* CMake version 3.22 or newer

Optional dependencies:

* zlib 1.2.6 or higher

* libpng

* brottli

* zstd

The GUI also dependends on:

* Qt version 6 (Qt 5.15 is also supported, by passing `-DENABLE_QT6=FALSE` to CMake)

Qt will be required if `-DENABLE_GUI=TRUE` is passed to CMake, and never used
if `-DENABLE_GUI=FALSE` is passed instead.  The implicit default is
`-DENABLE_GUI=AUTO`, which will build the GUI if Qt is available.

If you have Qt in a non-standard directory, you'll need to set
[`-DCMAKE_PREFIX_PATH`](https://doc.qt.io/qt-6/cmake-manual.html).


The code also depends on snappy libraries, but the bundled sources are always
used regardless of system availability, to make the wrapper shared-objects/DLL
self contained, and to prevent symbol collisions when tracing.


# Linux #

Optional dependencies:

* Xlib headers

* libprocps (procps development libraries)

* libdwarf

Build as:

    cmake -S. -Bbuild -DCMAKE_BUILD_TYPE=RelWithDebInfo
    make -C build

Other possible values for `CMAKE_BUILD_TYPE` `Debug`, `Release`,
`RelWithDebInfo`, and `MinSizeRel`.

You can also build the 32-bits GL wrapper on a 64-bits distribution, provided
you have a multilib gcc and 32-bits X11 libraries, by doing:

    cmake \
        -S. -Bbuild32 \
        -DCMAKE_C_FLAGS=-m32 \
        -DCMAKE_CXX_FLAGS=-m32 \
        -DCMAKE_SYSTEM_LIBRARY_PATH=/usr/lib32 \
        -DENABLE_GUI=FALSE
    make -C build32 glxtrace

The `/usr/lib32` refers to the path where the 32-bits shared objects are may
differ depending on the actual Linux distribution.


# Mac OS X #

First install Qt through [Homebrew](https://brew.sh/) like

    brew install qt@6

Then do:

    cmake -S. -Bbuild -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH=$(brew --prefix qt@6)
    make -C build


# Android #

Android is no longer supported.  See https://git.io/vH2gW for more information.


# Windows #

## Microsoft Visual Studio ##

Additional requirements:

* CMake 3.7 or later

* Microsoft Visual Studio 2019 or later

* [Windows 10 SDK](https://dev.windows.com/en-us/downloads/windows-10-sdk)
  for D3D11.3 headers.

### CMake GUI ###

To build with Visual Studio first open a Command Prompt window (*not* Visual
Studio Command Prompt window), change into the Apitrace source, and invoke
CMake GUI as:

    cmake-gui -S. -Bbuild -DCMAKE_PREFIX_PATH=C:\Qt\X.Y.Z\msvc2022_64

and press the _Configure_ button.

It will try to detect most required/optional dependencies automatically.  When
not found automatically, you can manually specify the location of the
dependencies from the CMake GUI.

If the source/build/compiler/tools are spread across multiple drives, you might
need to [use absolute paths](https://github.com/apitrace/apitrace/issues/352).

After you've successfully configured, you can start the build by opening the
generated `build\apitrace.sln` solution file

### CMake CLI ###

Another option is to use the commandline to configure the project. First of all find out which
generators are available on your system:

    cmake --help

At the end of the output, choose a generator and start configuring the project:

    cmake -S. -Bbuild -G "Visual Studio 18 2026" -A x64 -DCMAKE_PREFIX_PATH=C:\Qt\X.Y.Z\msvc2022_64

After you've successfully configured, you can start the build by invoking CMake as:

    cmake --build build --config RelWithDebInfo

### Clang ###

To build with the `clang-cl` that comes with Visual Studio (the _C++ Clang tools for Windows_
component), pass `-T ClangCL` to CMake.  `ci\build-msvc.ps1 -clang` does that, in a separate build
directory (e.g. `build\win64-clang`), and furthermore:

* `ci\build-msvc.ps1 -coverage` builds with `-DENABLE_COVERAGE=ON` (Clang's source-based coverage),
  runs the tests, and reports the coverage, with Visual Studio's `llvm-profdata` and `llvm-cov`, in
  `coverage\index.html` and `coverage.lcov` in the build directory (64-bit only);

* `ci\build-msvc.ps1 -clang -asan` builds with `-DENABLE_ASAN=ON` and runs the tests (x64 only).

### Deployment ###

To run qapitrace, either ensure that `C:\Qt\X.Y.Z\msvc????\bin` is in the system path, or use
[Qt's Windows deployment tool](https://doc.qt.io/qt-6/windows-deployment.html#the-windows-deployment-tool)
to copy all necessary DLLs, like:

    set Path=C:\Qt\X.Y.Z\msvc2022_64\bin;%Path%
    windeployqt build\qapitrace.exe

### 32-bits ###

The steps to build the 32-bits version are similar, but choosing `-A Win32` instead
of `-A x64`.  There are no official Qt 6 binaries for 32-bit Windows, so either
pass `-DENABLE_GUI=OFF`, or use Qt 5.15 (e.g. `C:\Qt\5.15.2\msvc2019`) with
`-DENABLE_QT6=FALSE`.

### Windows XP ###

Windows XP is no longer supported.  If you need Windows XP support, your best
bet is to user an [older version of the code](https://github.com/apitrace/apitrace/tree/windows-xp).

## MinGW ##

Additional requirements:

* [MinGW-w64](https://www.mingw-w64.org/) (tested with mingw-w64's gcc version 4.9)

* [DirectX headers](https://github.com/apitrace/dxsdk)

It's also possible to cross-compile Windows binaries from Linux with
[MinGW cross compilers](https://gitlab.kitware.com/cmake/community/-/wikis/doc/cmake/cross_compiling/Mingw).

