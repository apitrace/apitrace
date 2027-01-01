#!/bin/bash

# Make a source tarball of HEAD that, unlike GitHub's own, includes all Git
# submodules, in build/apitrace-VERSION-src.tar.xz.
#
# Usage: ci/source-tarball.sh [VERSION]
#
# VERSION only affects the names, and defaults to git describe's.

set -eu -o pipefail

cd "$(dirname "$0")/.."

version=${1:-$(git describe --tags)}
name=apitrace-$version
tarball=build/$name-src.tar.xz

# git submodule foreach silently skips these
missing=$(git submodule status --recursive | sed -n 's/^-//p')
if [ -n "$missing" ]
then
    echo "error: missing submodules, run git submodule update --init --recursive" >&2
    echo "$missing" >&2
    exit 1
fi

tmpdir=$(mktemp -d)
trap 'rm -rf "$tmpdir"' EXIT

export STAGING="$tmpdir/$name"
mkdir "$STAGING"

git archive --format=tar HEAD | tar -x -C "$STAGING"

# The commands run in each submodule by sh, which has no pipefail
# shellcheck disable=SC2016
git submodule --quiet foreach --recursive '
    git archive --format=tar --output="$STAGING.tar" "$sha1" &&
    mkdir -p "$STAGING/$displaypath" &&
    tar -x -f "$STAGING.tar" -C "$STAGING/$displaypath"
'

# Make it reproducible
mkdir -p build
tar -c -C "$tmpdir" \
    --sort=name --format=gnu --mtime="@$(git log -1 --format=%ct)" \
    --owner=0 --group=0 --numeric-owner --mode=go=rX,u+rw,a-s \
    "$name" | xz -9 -T1 > "$tarball"

echo "$tarball"
