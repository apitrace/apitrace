"""Run commands in a sandbox, for the scripts in this directory.

It's described in linux-sandbox.py.

This is also run inside the sandbox, to start the display.
"""

import argparse
import fcntl
import glob
import json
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
INSIDE_SCRIPT = '/run/sandbox.py'
INSIDE_RUNTIME_DIR = '/run/user'

WAYLAND_SOCKET = 'wayland-0'

PATH = '/usr/bin:/bin:/usr/games'

TIMEOUT = 20

# Address of the DNS server inside the sandbox, which pasta forwards to the
# host's.  Any otherwise unused one will do.
DNS_ADDRESS = '169.254.1.1'

# From linux/nsfs.h
NS_GET_USERNS = 0xb701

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

# Environment variables always passed through
ENV = re.compile(r'^(LANG|LC_\w+|TERM|(TRACE|GLTRACE|APITRACE|MESA|LIBGL|GALLIUM|INTEL)_\w+)$')


def die(message):
    sys.exit(f'{os.path.basename(sys.argv[0])}: error: {message}')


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


def start_network(pid):
    """Connect the network namespace of a process to the host's network.

    It remains separate, as opposed to sharing the host's, which would also
    give access to the abstract sockets of X servers, and to what listens only
    on localhost.  Pasta ends by itself, once the namespace is gone.
    """
    # Bubblewrap may nest two user namespaces, and pasta needs the one that
    # owns the network namespace, which might not be the process' own.
    netns = f'/proc/{pid}/ns/net'
    with open(netns, 'rb') as stream:
        userns = fcntl.ioctl(stream, NS_GET_USERNS)
    try:
        subprocess.run(
            [
                'pasta', '--quiet', '--config-net',
                # Don't forward any port, in either direction, nor give access
                # to the host's localhost through the gateway's address
                '--tcp-ports=none', '--udp-ports=none', '--tcp-ns=none', '--udp-ns=none', '--no-map-gw',
                f'--dns-forward={DNS_ADDRESS}',
                f'--userns=/proc/{os.getpid()}/fd/{userns}', f'--netns={netns}',
            ],
            check=True, stdin=subprocess.DEVNULL, pass_fds=[userns])
    except subprocess.CalledProcessError:
        die('pasta failed to start')
    finally:
        os.close(userns)


def start_sandbox(cmd, command, network):
    """Start bwrap, with its network, if any, ready before the command runs."""
    if not network:
        return subprocess.Popen([*cmd, '--', *command])

    info_read, info_write = os.pipe()
    block_read, block_write = os.pipe()
    with open(info_read, encoding='utf-8') as info, open(block_write, 'wb') as block:
        sandbox = subprocess.Popen(
            [*cmd, '--info-fd', str(info_write), '--block-fd', str(block_read), '--', *command],
            pass_fds=[info_write, block_read])
        os.close(info_write)
        os.close(block_read)
        try:
            start_network(json.load(info)['child-pid'])
        except BaseException:
            # Before unblocking it
            stop(sandbox)
            raise
        block.write(b'x')
    return sandbox


def contains(parent, path):
    return os.path.commonpath([parent, path]) == parent


def check_writable(path):
    """Refuse to expose the home directory, or the source code."""
    for name, precious in [('home directory', os.path.expanduser('~')), ('source directory', SOURCE_DIR)]:
        if contains(path, os.path.realpath(precious)):
            die(f'the current directory, {path}, would be writable, but contains the {name}; '
                'run from a directory with only what the command needs')


def sandbox_command(read_only, writable, env, gpu):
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

    env = {
        'LANG': 'C.UTF-8',
        'PATH': PATH,
        **{name: value for name, value in os.environ.items() if ENV.match(name)},
        **env,
        'HOME': home,
        'XDG_RUNTIME_DIR': INSIDE_RUNTIME_DIR,
    }
    for name, value in env.items():
        cmd += ['--setenv', name, value]

    return cmd + ['--chdir', writable]


def size_arg(value):
    if not re.fullmatch(r'[1-9]\d*x[1-9]\d*', value):
        raise argparse.ArgumentTypeError('must be WIDTHxHEIGHT')
    return value


def on_signal(signum, frame):
    sys.exit(128 + signum)


def add_arguments(parser):
    """Add the options that all scripts have, and the command."""
    parser.add_argument('--window', action='store_true',
                        help='show the display in a window')
    parser.add_argument('--no-gpu', dest='gpu', action='store_false',
                        help='use software rendering')
    parser.add_argument('--network', action='store_true',
                        help='allow access to the internet, and to the local network')
    parser.add_argument('--size', type=size_arg, default='1280x720', metavar='WxH',
                        help='size of the display (default: %(default)s)')
    parser.add_argument('--ro', action='append', default=[], metavar='PATH',
                        help='another file or directory to expose, read-only')
    parser.add_argument('command', nargs=argparse.REMAINDER,
                        help='command to run, and its arguments')


def parse_args(parser):
    args = parser.parse_args()
    if args.command[:1] == ['--']:
        del args.command[0]
    if not args.command:
        parser.error('no command given')
    return args


def run(args, command, read_only, env):
    """Run a command in the sandbox, and return its exit status.

    It can write to the current directory, and read the given paths.
    """
    for program in ['bwrap', 'weston', 'Xwayland', *(['pasta'] if args.network else [])]:
        if not shutil.which(program):
            die(f'{program} not found')

    read_only = list(read_only)
    for path in args.ro:
        if not os.path.exists(path):
            die(f'{path} does not exist')
        read_only.append(os.path.abspath(path))

    writable = os.getcwd()
    check_writable(writable)

    cmd = sandbox_command(read_only, writable, env, args.gpu)

    for signum in [signal.SIGINT, signal.SIGTERM, signal.SIGHUP]:
        signal.signal(signum, on_signal)

    weston = None
    sandbox = None
    with tempfile.TemporaryDirectory(prefix='sandbox.') as runtime_dir:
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

            if args.network:
                resolv_conf = os.path.join(runtime_dir, 'resolv.conf')
                with open(resolv_conf, 'w', encoding='utf-8') as stream:
                    stream.write(f'nameserver {DNS_ADDRESS}\n')
                cmd += ['--ro-bind', resolv_conf, '/etc/resolv.conf',
                        '--ro-bind-try', '/etc/ssl/certs', '/etc/ssl/certs']

            sandbox = start_sandbox(
                cmd, ['/usr/bin/python3', '-I', INSIDE_SCRIPT, '--inside', renderer, args.size, *command],
                args.network)
            return sandbox.wait()
        finally:
            for process in [sandbox, weston]:
                if process is not None:
                    stop(process)


if __name__ == '__main__':
    assert sys.argv[1] == '--inside'
    sys.exit(inside(*sys.argv[2:]))
