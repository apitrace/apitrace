#!/bin/bash
#
# Run a command with a headless display, as needed by Wine to run tests that
# create windows (and by some that merely show message boxes.)  For example:
#
#   ci/headless.sh wine wineboot.exe --init
#   ci/headless.sh cmake --build build/mingw64 --target check
#
# Each invocation gets its own display, so several can run concurrently.
#

set -eu

# xwfb-run puts itself, and so the command, in a process group of its own,
# which isn't the terminal's foreground one (unless it already led its own,
# as when run directly from an interactive shell.)  This has two consequences:
#
# - The terminal would stop the whole group (SIGTTIN) as soon as anything in it
#   read stdin (e.g., docker exec -i, under ci/arm64/wine.)  So don't pass a
#   terminal on.
#
# - Ctrl-C (SIGINT), and Ctrl-\ (SIGQUIT), only reach the terminal's
#   foreground process group, so they'd leave the command running.  So stay
#   in the foreground, and forward these, and other termination signals, to
#   xwfb-run's process group.
#
# And xwfb-run sends its stderr, which the command inherits, to its error file
# (/dev/null by default), whereas sending it to ours would also send it
# Weston's verbose log.  So the command sends its stderr to a FIFO instead,
# which we copy to ours.  The command can't simply inherit ours on another
# file descriptor, as xwfb-run (through Python's subprocess) closes those, nor
# reopen ours through /proc/$$/fd/2, which fails for sockets, and, for files,
# gets a file offset of its own, so would overwrite, or be overwritten by,
# other output.
#
if test -t 0
then
    exec </dev/null
fi

# Job control gives xwfb-run a process group of its own from the start (so
# that its setpgrp changes nothing), and, unlike background commands of
# non-interactive shells, doesn't make it ignore SIGINT and SIGQUIT.
set -m

tmp_dir=$(mktemp -d "${TMPDIR:-/tmp}/headless.XXXXXX")
fifo=$tmp_dir/stderr
mkfifo "$fifo"
cat "$fifo" >&2 &
cat_pid=$!

received=
pid=
forward () {
    received=$1
    test -z "$pid" || kill -s "$1" -- "-$pid" 2>/dev/null || true
}
for signal in INT QUIT TERM HUP
do
    trap "forward $signal" $signal
done

# Whether X display :$1 is taken.  Xwayland, as run here, only listens on an
# abstract socket, and creates no lock file.
display_taken () {
    grep -q "@/tmp/.X11-unix/X$1\$" /proc/net/unix
}

# https://gitlab.freedesktop.org/ofourdan/xwayland-run
#
# Pick the first free display from :77, rather than letting Xwayland pick one,
# which it would start looking for at :0, which WSLg's X server has under WSL.
# Two invocations starting at once may still pick the same display, in which
# case one's Xwayland fails to start, before running the command, so try the
# next display then.
#
# The command is run through sh, which marks that it's about to open the FIFO
# (see below), and does.
display=77
for _ in $(seq 10)
do
    while display_taken $display
    do
        display=$((display + 1))
    done

    xwfb-run -c weston -n $display -s \\-nolisten -s unix -s \\-geometry -s 2024x1200 -- \
        sh -c 'touch "$1.opened" && exec 2>"$1" && shift && exec "$@"' headless.sh "$fifo" "$@" &
    pid=$!

    # wait returns early whenever a trapped signal arrives, so wait again until
    # xwfb-run is gone.
    while true
    do
        status=0
        wait "$pid" || status=$?
        if ! kill -0 "$pid" 2>/dev/null
        then
            break
        fi
    done

    if test -n "$received" || test -e "$fifo.opened"
    then
        break
    fi
    display=$((display + 1))
done

# Let cat copy what's left, until all the FIFO's writers are gone, but not for
# long, as some may linger, e.g., a wineserver, which stays a few seconds after
# the last Wine process exits.  If the command never opened the FIFO (e.g.,
# when xwfb-run fails before running it), cat waits for a writer in vain.
if test -e "$fifo.opened"
then
    for i in $(seq 50)
    do
        kill -0 "$cat_pid" 2>/dev/null || break
        sleep 0.1
    done
fi
kill "$cat_pid" 2>/dev/null || true
wait "$cat_pid" 2>/dev/null || true
rm -rf "$tmp_dir"

# Die of the signal received, if any, rather than merely exit, as shells only
# stop running a script on Ctrl-C when the command it ran died of SIGINT.
if test -n "$received"
then
    trap - "$received"
    kill -s "$received" $$
fi
exit $status
