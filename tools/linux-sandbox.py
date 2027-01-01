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

It has no network, unless --network is given.  Even then it's a separate one,
without access to what listens only on the host's localhost, but with access to
the whole local network, as well as to the internet.

It has a display of its own, headless unless --window is given, and never
access to the real X server, which would let it log keystrokes.  Sharing the
host's network would give it that, as X servers also listen on abstract
sockets, and let in any process of the same user.

It uses the real GPU, unless --no-gpu is given.

It shares the kernel and its GPU driver with the host, so it doesn't contain
something that exploits these, and hanging the GPU affects the whole desktop.

Traces of untrusted applications should be replayed in the sandbox too.  And to
debug them, run gdb inside it.

Requires bubblewrap, weston and xwayland, passt for --network, and imagemagick
for the screenshot above.  On Ubuntu 24.04 bubblewrap also needs an AppArmor
profile, which the apparmor-profiles package has but doesn't enable:

  sudo cp /usr/share/apparmor/extra-profiles/bwrap-userns-restrict /etc/apparmor.d/
  sudo systemctl reload apparmor
"""

import argparse
import os
import sys

import sandbox


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build', default=os.path.join(sandbox.SOURCE_DIR, 'build', 'dev'), metavar='DIR',
                        help="apitrace's build directory (default: build/dev)")
    sandbox.add_arguments(parser)
    args = sandbox.parse_args(parser)

    build_dir = os.path.abspath(args.build)
    if not os.path.exists(os.path.join(build_dir, 'apitrace')):
        sandbox.die(f'no apitrace in {build_dir}; build it, or use --build')

    return sandbox.run(
        args, args.command,
        read_only=[build_dir, os.path.join(sandbox.SOURCE_DIR, 'scripts')],
        env={'PATH': f'{build_dir}:{sandbox.PATH}'})


if __name__ == '__main__':
    sys.exit(main())
