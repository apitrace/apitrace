This directory contains files to support continuous integration builds.

## Testing arm64 Windows binaries

`ci/build-mingw.sh aarch64-w64-mingw32-clang` builds apitrace with llvm-mingw's
Clang, and runs its tests with arm64 WINE, through `ci/arm64/wine` (and `wineserver`).
That WINE runs in an arm64 Docker container (`ci/docker/wine-arm64.Dockerfile`, Debian
testing's Wine), natively on arm64 hosts, and through qemu-user (binfmt) on x86_64 ones,
which the script registers if missing (`tonistiigi/binfmt`, or install `qemu-user-binfmt`
to make it permanent).

Once a container is started, it lives as long as its wineserver, so `ci/arm64/wineserver -p`
starts it, and `ci/arm64/wineserver -k` stops it.
