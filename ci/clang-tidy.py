#!/usr/bin/env python3
"""Look for bugs with clang-tidy.

It's meant for occasional manual runs, as most of what it reports aren't bugs.
The checks are in .clang-tidy.  It takes a few minutes, and needs a build, as
much of the code is generated:

  ci/build-mingw.sh x86_64-w64-mingw32-clang
  ci/clang-tidy.py                              # everything
  ci/clang-tidy.py --since 15.0                 # only lines changed since then
  ci/clang-tidy.py --build build/dev            # Linux code

The default build covers the most code, including Direct3D.
"""

import argparse
import collections
import concurrent.futures
import json
import os
import re
import shlex
import shutil
import subprocess
import sys

SOURCE_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TIMEOUT = 300

FINDING = re.compile(r'^(/.+?):(\d+):\d+: (?:warning|error): .* \[([\w.,-]+)\]$')


def changed_lines(rev):
    """Lines of each file that were added or changed since a revision."""
    diff = subprocess.run(
        ['git', 'diff', '--unified=0', '--no-color', '--no-ext-diff', '--no-prefix', '--ignore-submodules', rev, '--'],
        cwd=SOURCE_DIR, check=True, stdout=subprocess.PIPE, encoding='utf-8', errors='replace').stdout
    lines = collections.defaultdict(set)
    path = None
    for line in diff.splitlines():
        if line.startswith('+++ '):
            path = line[4:].rstrip('\t')
        elif line.startswith('@@ '):
            start, count = re.match(r'@@ -\S+ \+(\d+)(?:,(\d+))? @@', line).groups()
            start = int(start)
            lines[path].update(range(start, start + int(count or 1)))
    return lines


def run(clang_tidy, build_dir, path):
    cmd = [
        clang_tidy, '-p', build_dir, '--quiet',
        # Not the compiler's warnings, nor errors about flags only GCC knows
        '--extra-arg=-w', '--extra-arg=-Wno-error',
        path,
    ]
    if path.startswith(build_dir + os.sep):
        # Too slow for the generated code
        cmd.append('--checks=-clang-analyzer-*')
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           encoding='utf-8', errors='replace', timeout=TIMEOUT)
    except subprocess.TimeoutExpired:
        return '', 'timed out'
    return p.stdout, p.stderr if p.returncode else ''


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build', default='build/x86_64-w64-mingw32-clang', help='build directory (default: %(default)s)')
    parser.add_argument('--since', metavar='REV', help='only report lines changed since a commit, branch or tag')
    parser.add_argument('-j', '--jobs', type=int, default=os.cpu_count(), help='processes to run at once (default: %(default)s)')
    parser.add_argument('files', nargs='*', metavar='FILE', help='source files (default: all)')
    args = parser.parse_args()

    build_dir = os.path.abspath(args.build)
    try:
        with open(os.path.join(build_dir, 'compile_commands.json')) as f:
            commands = json.load(f)
    except FileNotFoundError:
        sys.exit(f'error: no compile_commands.json in {build_dir}: build it first, see --help')

    # The compiler's own clang-tidy, if any, as it finds its headers
    compiler = shlex.split(commands[0]['command'])[0]
    clang_tidy = os.path.join(os.path.dirname(compiler), 'clang-tidy')
    if not os.path.exists(clang_tidy):
        clang_tidy = shutil.which('clang-tidy')
        if not clang_tidy:
            sys.exit('error: clang-tidy not found')

    changed = changed_lines(args.since) if args.since else None

    third_party = os.path.join(SOURCE_DIR, 'thirdparty') + os.sep
    paths = {os.path.normpath(os.path.join(c['directory'], c['file'])) for c in commands}
    paths = {p for p in paths if p.endswith(('.c', '.cpp')) and not p.startswith(third_party) and '/thirdparty/' not in p}
    if args.files:
        wanted = {os.path.abspath(f) for f in args.files}
        for path in sorted(wanted - paths):
            sys.exit(f'error: {path} is not in the build')
        paths = wanted

    findings = {}
    failures = []
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as executor:
        # Largest first, so that none is left running alone at the end
        futures = {executor.submit(run, clang_tidy, build_dir, path): path
                   for path in sorted(paths, key=os.path.getsize, reverse=True)}
        for i, future in enumerate(concurrent.futures.as_completed(futures), 1):
            if sys.stderr.isatty():
                print(f'\r{i}/{len(futures)}', end='', file=sys.stderr)
            stdout, error = future.result()
            if error:
                failures.append((os.path.relpath(futures[future], SOURCE_DIR), stdout + error))
            # Each finding is followed by its source and notes
            lines = None
            for line in stdout.splitlines():
                mo = FINDING.match(line)
                if mo:
                    path = os.path.relpath(os.path.normpath(mo.group(1)), SOURCE_DIR)
                    key = path, int(mo.group(2)), mo.group(3)
                    # Headers are checked many times
                    lines = None
                    if key not in findings and (changed is None or key[1] in changed.get(path, ())):
                        lines = findings[key] = []
                if lines is not None:
                    lines.append(line.replace(SOURCE_DIR + os.sep, ''))
    if sys.stderr.isatty():
        print('\r', end='', file=sys.stderr)

    for key in sorted(findings):
        print('\n'.join(findings[key]))
        print()
    for name, count in collections.Counter(check for _, _, check in findings).most_common():
        print(f'{count:5}  {name}')
    print(f'{len(findings):5}  findings in {len(paths)} files')

    for path, error in sorted(failures):
        print(f'error: {path}: {error.strip()[-1000:]}', file=sys.stderr)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
