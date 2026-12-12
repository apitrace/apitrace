# Debian testing's arm64 Wine (11), run natively on arm64 hosts, or through
# qemu-user (binfmt) on x86_64 ones, by ci/arm64/wine-docker.sh.
#
# Ubuntu's Wine 10 overflows the stack dispatching exceptions on arm64, and
# WineHQ has no arm64 builds, so Ubuntu's Wine isn't used.

FROM debian:testing
ENV container=docker

ENV DEBIAN_FRONTEND=noninteractive

RUN \
 apt-get update && apt-get install -qq -y --no-install-recommends \
  ca-certificates wine wine64 procps python3 python3-pil \
  libgl1 libegl1 libgl1-mesa-dri libglx-mesa0 libegl-mesa0 && \
 rm -rf /var/lib/apt/lists/*

# Debian puts wineserver in a private multiarch directory
RUN ln -s /usr/lib/aarch64-linux-gnu/wine/wineserver /usr/local/bin/wineserver

ENV \
  LANG=C.UTF-8 \
  LC_ALL=C.UTF-8

CMD ["/bin/bash"]
