#!/bin/sh

set -eu

set -x

cmake --version

ninja --version

build_dir=build/linux

export CTEST_PARALLEL_LEVEL=${CTEST_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}

# CMake uses the CMAKE_BUILD_TYPE environment variable as the initial value
if [ "${PACKAGE:-false}" = true ]
then
    export CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE:-Release}
fi

test -f $build_dir/CMakeCache.txt || cmake --preset ci
cmake --build $build_dir --use-stderr
ci/headless.sh cmake --build $build_dir --use-stderr --target check
if [ "${PACKAGE:-false}" = true -o "${GITHUB_ACTIONS:-false}" = true ]
then
    cmake --build $build_dir --use-stderr --target package
fi
