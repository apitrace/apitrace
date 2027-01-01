#!/bin/bash
#
# Install Ubuntu packages on GitHub's runners, without hanging on a bad mirror:
#
#   ci/apt-get-install.sh [OPTION...] PACKAGE...
#
# The runner images already make apt time out stalled connections, and fall back
# from the cloud's mirror to Ubuntu's.  But that's for each file, and only when no
# data at all arrives, so a mirror which is merely very slow, or that fails for
# one file after another, can still take hours.  So limit the time of the whole
# download too, and retry with the mirrors in a different order.  Packages already
# downloaded, even if partially, are kept between attempts.
#
# See https://github.com/actions/runner-images/issues/14823
#

set -eu

attempts=4
# In seconds.  It normally takes under two minutes, including installing.
download_timeout=${APT_DOWNLOAD_TIMEOUT:-180}
install_timeout=600

mirrors=/etc/apt/apt-mirrors.txt

download() {
    # Not -qq, so that the log shows where it got stuck
    sudo timeout -k 10 "$download_timeout" sh -c '
        apt-get update -q && apt-get install -q -y --download-only "$@"
    ' sh "$@"
}

attempt=1
until download "$@"
do
    if [ $attempt -ge $attempts ]
    then
        echo "::error::Failed to download the packages after $attempts attempts"
        exit 1
    fi
    attempt=$((attempt + 1))
    echo "::warning::Failed to download the packages, or took over $download_timeout seconds; attempt $attempt of $attempts"

    # Alternate between trying the cloud's mirror (Azure's or AWS's) last and
    # first, as Ubuntu's stall too.  There are no mirrors to choose from on arm64,
    # before Ubuntu 26.04.
    if [ -f $mirrors ]
    then
        priority=$((attempt % 2 ? 1 : 9))
        sudo sed -i -E "/(azure|ec2)\.archive\.ubuntu\.com/s/priority:[0-9]*/priority:$priority/" $mirrors
    fi
done

# Don't retry this, as interrupting dpkg leaves packages half installed
sudo timeout -k 10 $install_timeout apt-get install -q -y --no-download "$@"
