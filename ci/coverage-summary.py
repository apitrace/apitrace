#!/usr/bin/env python3

"""Print a Markdown table with the line coverage of each component, from the
coverage.json that ci/coverage-report.sh writes to the given build directory."""

import collections
import json
import os
import sys


def component(filename, build_dir):
    path = os.path.relpath(filename, build_dir)
    generated = not path.startswith(os.pardir)
    if not generated:
        path = filename
    parts = os.path.dirname(path).split(os.sep)
    name = '/'.join(parts[:2] if parts[0] == 'lib' else parts[:1])
    return name + ' (generated)' if generated else name


def main():
    build_dir = os.path.relpath(sys.argv[1])
    with open(os.path.join(build_dir, 'coverage.json')) as f:
        summary = json.load(f)

    components = collections.defaultdict(lambda: [0, 0])
    for file in summary['files']:
        counts = components[component(file['filename'], build_dir)]
        counts[0] += file['line_covered']
        counts[1] += file['line_total']
    rows = sorted(components.items())
    rows.append(('**Total**', (summary['line_covered'], summary['line_total'])))

    print('### Code coverage\n')
    print('| Component | Lines covered | Lines | % |')
    print('| --- | ---: | ---: | ---: |')
    for name, (covered, total) in rows:
        if total:
            print('| %s | %u | %u | %.1f |' % (name, covered, total, 100 * covered / total))


if __name__ == '__main__':
    main()
