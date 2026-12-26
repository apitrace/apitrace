#!/bin/bash

# List the changes in a release, in Markdown, from the commits since the
# previous one, leaving out those that don't affect users.
#
# Usage: ci/release-notes.sh [TAG]
#
# TAG defaults to HEAD, to preview the next release's.

set -eu -o pipefail

tag=${1:-HEAD}
previous=$(git describe --tags --abbrev=0 --match '[0-9]*' "$tag^")

internal='(ci|cmake|docs|github|gtest|misc|tests?|apps/gl)'

echo "<details><summary>Changes since $previous</summary>"
echo
git log --no-merges --reverse --format='* %s (%h)' "$previous..$tag" |
    grep -v -E "^\* ($internal(, [a-z]+)*: |Revert \"$internal: )" |
    LC_ALL=C sort -s -t: -k1,1
echo
echo "</details>"
