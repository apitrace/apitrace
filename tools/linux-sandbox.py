#!/usr/bin/env python3
"""Run a 3rd-party Linux binary in a sandbox, e.g., to trace it.

For example, from a directory with the application:

  linux-sandbox.py unzip app.zip
  linux-sandbox.py ./app
  linux-sandbox.py apitrace trace -o app.trace ./app
  linux-sandbox.py apitrace replay app.trace
  linux-sandbox.py sh -c './app & sleep 5; import -window root app.png'
  linux-sandbox.py --window ./app               # to see it, and interact

The command can only write to the current directory.  Besides that it only
sees, read-only, the system's programs and libraries, apitrace's build (which
is in its PATH) and scripts, and whatever --ro adds.  Its home and /tmp are
empty, and discarded when it ends, which also kills any process left running.
It has no network.

It has a display of its own, headless unless --window is given, and never
access to the real X server, which would let it log keystrokes.  The network
must stay isolated for this, as X servers also listen on abstract sockets, and
let in any process of the same user.

It uses the real GPU, unless --no-gpu is given.

It shares the kernel and its GPU driver with the host, so it doesn't contain
something that exploits these, and hanging the GPU affects the whole desktop.

Traces of untrusted applications should be replayed in the sandbox too.  And to
debug them, run gdb inside it.

Requires bubblewrap, weston and xwayland (and imagemagick for the screenshot
above.)  On Ubuntu 24.04 bubblewrap also needs an AppArmor profile, which the
apparmor-profiles package has but doesn't enable:

  sudo cp /usr/share/apparmor/extra-profiles/bwrap-userns-restrict /etc/apparmor.d/
  sudo systemctl reload apparmor
"""

import argparse
import glob
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

SOURCE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Path of this script inside the sandbox, where it starts the display
INSIDE_SCRIPT = '/run/linux-sandbox.py'
INSIDE_RUNTIME_DIR = '/run/user'

WAYLAND_SOCKET = 'wayland-0'

TIMEOUT = 20

# What's needed from /etc, if it exists
ETC = [
    'X11',
    'alternatives',
    'drirc',
    'fonts',
    'glvnd',
    'group',
    'ld.so.cache',
    'ld.so.conf',
    'ld.so.conf.d',
    'localtime',
    'nsswitch.conf',
    'passwd',
    'vulkan',
]

# Environment variables passed through
ENV = re.compile(r'^(LANG|LC_\w+|TERM|(TRACE|GLTRACE|APITRACE|MESA|LIBGL|GALLIUM|INTEL)_\w+)$')


def die(message):
    sys.exit(f'linux-sandbox.py: error: {message}')


def start_weston(args, runtime_dir, log, **kwargs):
    """Start Weston, and wait until it's ready for clients."""
    with open(log, 'wb') as stream:
        weston = subprocess.Popen(
            [
                # Don't outlive this script, even if it's killed
                'setpriv', '--pdeathsig', 'TERM',
                'weston', '--no-config', '--shell=kiosk', '--idle-time=0',
                f'--socket={WAYLAND_SOCKET}', *args,
            ],
            env={**os.environ, 'XDG_RUNTIME_DIR': runtime_dir},
            stdin=subprocess.DEVNULL, stdout=stream, stderr=stream, **kwargs)
    try:
        wait_for_socket(weston, os.path.join(runtime_dir, WAYLAND_SOCKET), log)
    except BaseException:
        stop(weston)
        raise
    return weston


def wait_for_socket(process, path, log):
    deadline = time.monotonic() + TIMEOUT
    while not os.path.exists(path):
        if process.poll() is not None or time.monotonic() > deadline:
            with open(log, encoding='utf-8', errors='replace') as stream:
                sys.stderr.write(stream.read())
            die(f'{process.args[0]} failed to start')
        time.sleep(0.02)


def stop(process):
    process.terminate()
    try:
        process.wait(5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def inside(renderer, size, *command):
    """Run the command with a display, once inside the sandbox.

    Nothing needs to be cleaned up, as all processes are killed once this one
    ends, and the files written here are discarded.
    """
    width, height = size.split('x')
    runtime_dir = os.environ['XDG_RUNTIME_DIR']

    # Otherwise the socket is that of the Weston started outside
    if renderer != 'none':
        start_weston(['--backend=headless', f'--renderer={renderer}', f'--width={width}', f'--height={height}'],
                     runtime_dir, '/tmp/weston.log')

    log = '/tmp/xwayland.log'
    with open(log, 'wb') as stream:
        xwayland = subprocess.Popen(
            ['Xwayland', ':0', '-ac', '-noreset', '-fullscreen', '-geometry', size],
            env={**os.environ, 'WAYLAND_DISPLAY': WAYLAND_SOCKET},
            stdin=subprocess.DEVNULL, stdout=stream, stderr=stream)
    wait_for_socket(xwayland, '/tmp/.X11-unix/X0', log)

    # Run it as a child, rather than replace this process, as otherwise it
    # would inherit children that it doesn't know about, and never end.
    try:
        status = subprocess.call(command, env={**os.environ, 'DISPLAY': ':0'})
    except OSError as ex:
        die(f'{command[0]}: {ex.strerror}')
    return status if status >= 0 else 128 - status


def contains(parent, path):
    return os.path.commonpath([parent, path]) == parent


def check_writable(path):
    """Refuse to expose the home directory, or the source code."""
    for name, precious in [('home directory', os.path.expanduser('~')), ('source directory', SOURCE_DIR)]:
        if contains(path, os.path.realpath(precious)):
            die(f'the current directory, {path}, would be writable, but contains the {name}; '
                'run from a directory with only what the command needs')


def sandbox_command(read_only, writable, path, gpu):
    """The bwrap command line, except for the command to run."""
    home = os.path.expanduser('~')
    cmd = [
        'bwrap',
        '--unshare-all',
        '--die-with-parent',
        '--new-session',
        '--clearenv',
        '--proc', '/proc',
        '--dev', '/dev',
        '--ro-bind', '/usr', '/usr',
        '--tmpfs', '/tmp',
        '--tmpfs', home,
        '--perms', '0700', '--dir', INSIDE_RUNTIME_DIR,
        '--ro-bind', os.path.abspath(__file__), INSIDE_SCRIPT,
    ]

    for link in ['/bin', '/sbin', *glob.glob('/lib*')]:
        if os.path.islink(link):
            cmd += ['--symlink', os.readlink(link), link]
        elif os.path.isdir(link):
            cmd += ['--ro-bind', link, link]

    for name in ETC:
        cmd += ['--ro-bind-try', f'/etc/{name}', f'/etc/{name}']

    if gpu:
        nodes = glob.glob('/dev/dri/renderD*')
        if not nodes:
            die('no GPU found; use --no-gpu')
        for node in nodes:
            cmd += ['--dev-bind', node, node]
        # Where libdrm looks for the GPU's details
        for name in ['/sys/dev/char', '/sys/devices']:
            cmd += ['--ro-bind', name, name]

    # Parents first, so that they don't hide what's inside them
    mounts = {name: '--ro-bind' for name in read_only}
    mounts[writable] = '--bind'
    for name in sorted(mounts):
        cmd += [mounts[name], os.path.realpath(name), name]

    env = {name: value for name, value in os.environ.items() if ENV.match(name)}
    env.setdefault('LANG', 'C.UTF-8')
    env['HOME'] = home
    env['PATH'] = f'{path}:/usr/bin:/bin:/usr/games'
    env['XDG_RUNTIME_DIR'] = INSIDE_RUNTIME_DIR
    for name, value in env.items():
        cmd += ['--setenv', name, value]

    return cmd + ['--chdir', writable]


def size_arg(value):
    if not re.fullmatch(r'[1-9]\d*x[1-9]\d*', value):
        raise argparse.ArgumentTypeError('must be WIDTHxHEIGHT')
    return value


def on_signal(signum, frame):
    sys.exit(128 + signum)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--window', action='store_true',
                        help='show the display in a window')
    parser.add_argument('--no-gpu', dest='gpu', action='store_false',
                        help='use software rendering')
    parser.add_argument('--size', type=size_arg, default='1280x720', metavar='WxH',
                        help='size of the display (default: %(default)s)')
    parser.add_argument('--build', default=os.path.join(SOURCE_DIR, 'build', 'dev'), metavar='DIR',
                        help="apitrace's build directory (default: build/dev)")
    parser.add_argument('--ro', action='append', default=[], metavar='PATH',
                        help='another file or directory to expose, read-only')
    parser.add_argument('command', nargs=argparse.REMAINDER,
                        help='command to run, and its arguments')
    args = parser.parse_args()

    command = args.command
    if command[:1] == ['--']:
        command = command[1:]
    if not command:
        parser.error('no command given')

    for program in ['bwrap', 'weston', 'Xwayland']:
        if not shutil.which(program):
            die(f'{program} not found')

    build_dir = os.path.abspath(args.build)
    if not os.path.exists(os.path.join(build_dir, 'apitrace')):
        die(f'no apitrace in {build_dir}; build it, or use --build')
    read_only = [build_dir, os.path.join(SOURCE_DIR, 'scripts')]
    for path in args.ro:
        if not os.path.exists(path):
            die(f'{path} does not exist')
        read_only.append(os.path.abspath(path))

    writable = os.getcwd()
    check_writable(writable)

    cmd = sandbox_command(read_only, writable, build_dir, args.gpu)

    for signum in [signal.SIGINT, signal.SIGTERM, signal.SIGHUP]:
        signal.signal(signum, on_signal)

    weston = None
    sandbox = None
    with tempfile.TemporaryDirectory(prefix='linux-sandbox.') as runtime_dir:
        try:
            if args.window:
                width, height = args.size.split('x')
                weston = start_weston(
                    ['--backend=x11', '--renderer=gl', f'--width={width}', f'--height={height}'],
                    runtime_dir, os.path.join(runtime_dir, 'weston.log'))
                cmd += ['--ro-bind', os.path.join(runtime_dir, WAYLAND_SOCKET),
                        os.path.join(INSIDE_RUNTIME_DIR, WAYLAND_SOCKET)]
                renderer = 'none'
            else:
                renderer = 'gl' if args.gpu else 'pixman'

            sandbox = subprocess.Popen(
                [*cmd, '--', '/usr/bin/python3', '-I', INSIDE_SCRIPT, '--inside', renderer, args.size, *command])
            return sandbox.wait()
        finally:
            for process in [sandbox, weston]:
                if process is not None:
                    stop(process)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--inside']:
        sys.exit(inside(*sys.argv[2:]))
    sys.exit(main())
