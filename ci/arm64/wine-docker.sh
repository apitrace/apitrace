#!/bin/bash
#
# Pretend to be Wine for arm64, by running Ubuntu's arm64 Wine in an arm64
# Docker container, emulated through qemu-user (binfmt) on x86_64 hosts.
#
# Invoked as `wine` or `wineserver` (see the symlinks next to this script), so
# that it can be used as CMAKE_CROSSCOMPILING_EMULATOR, for example:
#
#   ci/arm64/wine --version
#   ci/headless.sh ci/arm64/wine wineboot.exe --init
#   ci/arm64/wineserver -p
#   ci/arm64/wine app.exe
#   ci/arm64/wineserver -k
#
# There is one container per WINEPREFIX, which lives exactly as long as its
# wineserver: `wineserver [-p[n]]` starts it, `wine` starts one on demand (that
# exits a few seconds after the last Wine process), or runs in the existing one,
# and `wineserver -k` kills it.
#
# The container runs as the current user, with $HOME and /tmp (and the current
# directory and WINEPREFIX, if elsewhere) mounted at the same paths, so that
# Unix paths, and Wine's Z: drive, work as on the host.  It shares the host's
# network namespace, so that it can reach X servers listening only on abstract
# sockets, such as ci/headless.sh's.
#
# Environment variables:
#
# - WINE*, DISPLAY, XAUTHORITY, LANG, LC_*, TZ, TERM are passed through
# - WINE_ARM64_QEMU_CPU: CPU model for qemu (default neoverse-n1), as Wine
#   loops on illegal instructions with qemu's default `max` model
#
# Limitations:
#
# - When the `docker exec` client is killed (e.g., when a CTest test times out)
#   the Windows process keeps running in the container, until `wineserver -k`.
# - `wine` may fail if its on-demand container exits just as it starts.
#

set -eu

self=$(basename "$0")
script_dir=$(dirname "$(readlink -f "$0")")
dockerfile=$(readlink -f "$script_dir/../docker/wine-arm64.Dockerfile")

die () {
    echo "$self: error: $*" 1>&2
    exit 1
}

note () {
    echo "$self: $*" 1>&2
}

command -v docker >/dev/null || die 'docker is required'

uid=$(id -u)
gid=$(id -g)
lock_dir=${XDG_RUNTIME_DIR:-/tmp}
image=apitrace-wine-arm64:$(sha256sum "$dockerfile" | cut -c1-12)

# Seconds that a server started on demand by `wine` lingers after the last
# Wine process exits.  Wine's default of 3 is short, given qemu's start up.
on_demand_persistence=10

common_args=(
    --platform linux/arm64
    -e "QEMU_CPU=${WINE_ARM64_QEMU_CPU:-neoverse-n1}"
    # Otherwise qemu dumps qemu_*.core files into the working directory
    --ulimit core=0
    # Avoid libwayland's "XDG_RUNTIME_DIR is invalid or not set" warnings
    -e XDG_RUNTIME_DIR=/dev/shm
)

# Environment variables passed through
env_args=()
for var in $(compgen -e)
do
    case "$var" in
    WINE_ARM64_*)
        ;;
    # WINE and WINESERVER are this script (or the host's paths to it), which
    # don't exist in the container, and python.sh would run them recursively.
    WINE|WINESERVER)
        ;;
    # apitrace's own settings (TRACE_FILE, GLTRACE_CONF, FLUSH_EVERY_MS, ...)
    WINE*|LC_*|DISPLAY|XAUTHORITY|LANG|TZ|TERM|_NO_DEBUG_HEAP|GITHUB_ACTIONS|TRACE_*|GLTRACE_*|FLUSH_EVERY_MS|_NT_SYMBOL_PATH|APITRACE_*)
        env_args+=(-e "$var")
        ;;
    esac
done

ensure_binfmt () {
    # Native on arm64 hosts (e.g., GitHub's arm64 runners), so nothing to emulate
    case $(uname -m) in
    aarch64|arm64)
        return 0
        ;;
    esac
    if ! test -e /proc/sys/fs/binfmt_misc/qemu-aarch64
    then
        # Like apitrace's ci/build-ubuntu-arm64-native.sh, but with a maintained
        # image.  It doesn't survive reboots.
        note 'registering qemu-aarch64 binfmt handler (install qemu-user-binfmt to make it permanent)'
        docker run --privileged --rm tonistiigi/binfmt --install arm64 1>&2
    fi
}

ensure_image () {
    if ! docker image inspect "$image" >/dev/null 2>&1
    then
        ensure_binfmt
        (
            flock 8
            if ! docker image inspect "$image" >/dev/null 2>&1
            then
                docker buildx version >/dev/null 2>&1 || die 'docker buildx plugin required (sudo apt install docker-buildx)'
                note "building $image"
                if [ "${GITHUB_ACTIONS:-false}" = true ]
                then
                    # https://docs.docker.com/build/cache/backends/gha/
                    docker buildx build --platform linux/arm64 --load \
                        --cache-from type=gha,scope=apitrace-wine-arm64 \
                        --cache-to type=gha,mode=max,scope=apitrace-wine-arm64 \
                        -t "$image" -f "$dockerfile" "$(dirname "$dockerfile")" 1>&2
                else
                    docker buildx build --platform linux/arm64 --load -t "$image" -f "$dockerfile" "$(dirname "$dockerfile")" 1>&2
                fi
            fi
        ) 8>"$lock_dir/apitrace-wine-arm64-image-$uid.lock"
    fi
}

# Sets stdin_args to docker's options to pass our stdin to the container.
#
# With -i, the docker client reads its stdin even if the command in the
# container never does.  So if stdin is a terminal of which we aren't in the
# foreground process group, the terminal stops us (SIGTTIN), along with our
# whole process group, e.g., when run by CTest under ci/headless.sh, as
# xwfb-run puts itself in a process group of its own.  So pass a terminal on
# only from the foreground, along with a pseudo-terminal, as Wine's console
# programs expect, and other stdin (e.g., a pipe or /dev/null) always.
set_stdin_args () {
    stdin_args=()
    if ! test -t 0
    then
        stdin_args=(-i)
    elif test "$(ps -o pgid= -p $$)" = "$(ps -o tpgid= -p $$)"
    then
        stdin_args=(-i)
        if test -t 1
        then
            stdin_args+=(-t)
        fi
    fi
}

# Run a one-shot command, which needs no Wine server, nor files
run_once () {
    ensure_image
    set_stdin_args
    exec docker run --rm "${stdin_args[@]}" "${common_args[@]}" "$image" "$@"
}

case "$self:${1:-}" in
wine:--version|wine:--help|wineserver:--version|wineserver:-v|wineserver:-h|wineserver:--help)
    run_once "$self" "$@"
    ;;
esac

WINEPREFIX=${WINEPREFIX:-$HOME/.wine}
mkdir -p "$WINEPREFIX"
WINEPREFIX=$(readlink -f "$WINEPREFIX")
export WINEPREFIX

name=apitrace-wine-arm64-$uid-$(printf %s "$WINEPREFIX" | sha256sum | cut -c1-12)

mounts=(-v "$HOME:$HOME" -v /tmp:/tmp)
add_mount () {
    case "$1/" in
    "$HOME"/*|/tmp/*)
        ;;
    *)
        mounts+=(-v "$1:$1")
        ;;
    esac
}
if test -n "${TMPDIR:-}"
then
    add_mount "$(readlink -f "$TMPDIR")"
fi
add_mount "$PWD"
add_mount "$WINEPREFIX"

is_running () {
    test "$(docker container inspect -f '{{.State.Running}}' "$name" 2>/dev/null)" = true
}

# Start the container, with a wineserver started with the given options
start_container () {
    ensure_image

    exec 9>"$lock_dir/$name.lock"
    flock 9

    if is_running
    then
        flock -u 9
        return 1
    fi

    docker rm -f "$name" >/dev/null 2>&1 || true

    # The server forks once it's ready to accept clients, so mark when it
    # does, then wait for it to exit, so the container exits along with it.
    local ready=/dev/shm/wineserver-ready
    docker run -d --rm --init \
        "${common_args[@]}" \
        --name "$name" \
        --network host \
        -u "$uid:$gid" \
        -e HOME -e USER \
        "${env_args[@]}" \
        "${mounts[@]}" \
        -w "$WINEPREFIX" \
        "$image" \
        sh -c "wineserver \"\$@\" && touch $ready && exec wineserver -w" sh "$@" \
        >/dev/null

    local i
    for i in $(seq 120)
    do
        if docker exec "$name" test -e $ready 2>/dev/null
        then
            flock -u 9
            return 0
        fi
        if ! is_running
        then
            die "wineserver $* failed to start"
        fi
        sleep 0.5
    done
    docker rm -f "$name" >/dev/null 2>&1 || true
    die "timed out waiting for wineserver $* to start"
}

case "$self" in
wine)
    if ! is_running
    then
        start_container -p$on_demand_persistence || true
    fi
    set_stdin_args
    exec docker exec "${stdin_args[@]}" -u "$uid:$gid" -w "$PWD" "${env_args[@]}" "$name" wine "$@"
    ;;
wineserver)
    case "${1:-}" in
    -k*)
        if is_running
        then
            docker exec "$name" wineserver "$@" || true
            docker rm -f "$name" >/dev/null 2>&1 || true
            docker wait "$name" >/dev/null 2>&1 || true
            exit 0
        fi
        exit 1
        ;;
    -w*)
        if is_running
        then
            docker wait "$name" >/dev/null 2>&1 || true
        fi
        exit 0
        ;;
    *)
        # Like wineserver, fail if one is already running
        start_container "$@" || exit 2
        ;;
    esac
    ;;
*)
    die "must be invoked as wine or wineserver"
    ;;
esac
