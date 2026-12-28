This directory contains files to support continuous integration builds.

## Building Windows binaries with Clang

`ci/build-mingw.sh` builds 32- and 64-bit apitrace with
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw)'s Clang (downloaded on first use, see
`ci/dependencies-clang.sh`), and runs its tests with the host's x86 WINE.  Pass
`i686-w64-mingw32-clang` or `x86_64-w64-mingw32-clang` to build only one of them.

The `mingw32` and `mingw64` targets do the same with the distribution's GCC, but need mingw-w64 13
or later, which Ubuntu 24.04 doesn't have.

The `cmake/toolchain/*-clang.cmake` files use the llvm-mingw in `downloads/llvm-mingw`, a link
that the script makes, or the one in `PATH` if there is none.

## Testing Direct3D 12

`ci/build-mingw.sh` runs the Direct3D 12 tests with
[vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton), as apitrace can't trace WINE's own
Direct3D 12, and [DXVK](https://github.com/doitsujin/dxvk)'s `dxgi.dll`, which vkd3d-proton needs.  Both
are downloaded on first use, and installed in a prefix of their own (`build/wine-d3d12`), as WINE's
Direct3D 10 and 11 don't work with DXVK's DXGI.

They need Vulkan, by default Mesa's software driver, lavapipe (`mesa-vulkan-drivers` on Ubuntu).  Set
`VK_LOADER_DRIVERS_SELECT` to use another, such as `VK_LOADER_DRIVERS_SELECT='radeon_icd*'`.

These tests aren't run on arm64, as vkd3d-proton has no arm64 builds, nor with `SANITIZE=1`, as
applications then deadlock when traced.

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
