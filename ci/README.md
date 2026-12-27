This directory contains files to support continuous integration builds.

## Building Windows binaries with Clang

`ci/build-mingw.sh i686-w64-mingw32-clang x86_64-w64-mingw32-clang` builds apitrace with
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw)'s Clang (downloaded on first use, see
`ci/dependencies-clang.sh`), and runs its tests with the host's x86 WINE, like the GCC
targets (`mingw32` and `mingw64`) do.

The `cmake/toolchain/*-clang.cmake` files use the llvm-mingw in `downloads/llvm-mingw`, a link
that the script makes, or the one in `PATH` if there is none.

## Testing arm64 Windows binaries

`ci/build-mingw.sh aarch64-w64-mingw32-clang` builds apitrace with llvm-mingw's
Clang, and runs its tests with arm64 WINE, through `ci/arm64/wine` (and `wineserver`).
That WINE runs in an arm64 Docker container (`ci/docker/wine-arm64.Dockerfile`, Debian
testing's Wine), natively on arm64 hosts, and through qemu-user (binfmt) on x86_64 ones,
which the script registers if missing (`tonistiigi/binfmt`, or install `qemu-user-binfmt`
to make it permanent).

Once a container is started, it lives as long as its wineserver, so `ci/arm64/wineserver -p`
starts it, and `ci/arm64/wineserver -k` stops it.

Under qemu-user, processes can't access each other's memory, so injecting the wrappers into
another process doesn't work.  There the application tests use `apitrace trace --preload`, which
loads the program and the wrapper into a single process (see `inject/preloader.cpp`), except the
ones that trace child processes, which are skipped.  Set `APITRACE_PRELOAD=1` to test that on
other targets too.

The MSVC arm64 build (`ci/build-msvc.ps1 -arch arm`) is also tested natively, without WINE, when run
on an arm64 host, such as GitHub's `windows-11-arm` runners.  Both run the OpenGL tests with an arm64
build of Mesa's llvmpipe (see `TRACE_LIBGL` in `ci/build-msvc.ps1` and `ci/build-mingw.sh`).
