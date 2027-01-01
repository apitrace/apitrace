#!/usr/bin/env python3
"""Run a 3rd-party Windows application with WINE in a sandbox, e.g., to trace it.

For example, from a directory with the application:

  wine-sandbox.py setup.exe
  wine-sandbox.py msiexec /i setup.msi
  wine-sandbox.py 'C:\\Program Files\\App\\app.exe'
  wine-sandbox.py apitrace.exe trace -a dxgi -o app.trace app.exe
  wine-sandbox.py d3dretrace.exe app.trace
  wine-sandbox.py --window app.exe              # to see it, and interact

The sandbox is the same as linux-sandbox.py's: see its description for what's
accessible, and for the requirements besides WINE.  WINE itself doesn't isolate
anything, as Windows programs can also use Linux's system calls.

The WINE prefix is created on first use, in the current directory, and kept.
The default one, ~/.wine, is never used.

It ends when all Windows processes do, and not just the given one, as many
launchers start another process and exit.  Interrupt it to end them all.

To trace 32-bit applications use --build with a 32-bit build.

WINE's variables, such as WINEDEBUG, are passed through.
"""

import argparse
import os
import shutil
import sys

import sandbox

# Arguments: path of wineserver, program, and its arguments
SCRIPT = r'''
wineserver=$1
shift
if ! test -f "$WINEPREFIX/system.reg"
then
    wine wineboot.exe --init &&
    wine reg.exe ADD 'HKCU\Software\Wine\winedbg' /v ShowCrashDialog /t REG_DWORD /d 0 /f >/dev/null ||
    exit 1
fi
wine "$@"
status=$?
# Also lets it save the registry
"$wineserver" -w
exit $status
'''

# As in ci/build-mingw.sh: don't offer to install Gecko and Mono, and prefer
# apitrace's wrapper DLLs over WINE's builtin ones
DLL_OVERRIDES = 'mscoree,mshtml=;opengl32,ddraw,d3d8,d3d9,d3d10,d3d11,d3d12,dxgi=n,b'


def find_wineserver():
    # Ubuntu 26.04 only has it in the latter
    path = os.pathsep.join([sandbox.PATH, '/usr/lib/wine', '/usr/lib/x86_64-linux-gnu/wine'])
    wineserver = shutil.which('wineserver', path=path)
    if wineserver is None or shutil.which('wine', path=sandbox.PATH) is None:
        sandbox.die('WINE not found')
    return wineserver


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build', default=os.path.join(sandbox.SOURCE_DIR, 'build', 'x86_64-w64-mingw32-clang'),
                        metavar='DIR',
                        help="apitrace's build directory (default: build/x86_64-w64-mingw32-clang)")
    parser.add_argument('--prefix', default='wine', metavar='DIR',
                        help='WINE prefix, inside the current directory (default: %(default)s)')
    sandbox.add_arguments(parser)
    args = sandbox.parse_args(parser)

    build_dir = os.path.abspath(args.build)
    if not os.path.exists(os.path.join(build_dir, 'apitrace.exe')):
        sandbox.die(f'no apitrace.exe in {build_dir}; build it with ci/build-mingw.sh, or use --build')

    prefix = os.path.realpath(args.prefix)
    if prefix == os.getcwd() or not sandbox.contains(os.getcwd(), prefix):
        sandbox.die('the WINE prefix must be inside the current directory')

    # Add to the user's overrides, which take precedence, as the last ones do
    dll_overrides = ';'.join(filter(None, [DLL_OVERRIDES, os.environ.get('WINEDLLOVERRIDES')]))

    env = {
        'WINEDEBUG': '-all',
        # Otherwise WINE before 11.2 often kills applications that exit right
        # after destroying a device, before the trace is written: see
        # tests/app_driver.py
        'WINE_D3D_CONFIG': 'csmt=0',
        **{name: value for name, value in os.environ.items() if name.startswith('WINE')},
        'WINEDLLOVERRIDES': dll_overrides,
        'WINEPATH': f'Z:{build_dir}',
        'WINEPREFIX': prefix,
    }
    # These could be paths that don't exist in the sandbox
    for name in ['WINE', 'WINESERVER', 'WINELOADER', 'WINEDLLPATH']:
        env.pop(name, None)

    return sandbox.run(
        args, ['sh', '-c', SCRIPT, 'sh', find_wineserver(), *args.command],
        read_only=[build_dir],
        env=env)


if __name__ == '__main__':
    sys.exit(main())
