#!/usr/bin/env python3
"""Report which of the pinned dependencies have updates, as Markdown.

Covers the submodules, the downloads in the ci scripts, the actions used by the
workflows, and the security advisories of the libraries we bundle.  It only
reports: see "Updating dependencies" in AGENTS.md.

With --issue, it keeps the report in a GitHub issue instead of printing it, as
.github/workflows/check-updates.yml does monthly.

It queries GitHub anonymously, unless GH_TOKEN is set.
"""

import argparse
import datetime
import glob
import json
import os
import re
import subprocess
import sys
import urllib.request


ISSUE_TITLE = 'Dependency updates'

MONTHS = ['jan', 'feb', 'mar', 'apr', 'may', 'jun', 'jul', 'aug', 'sep', 'oct', 'nov', 'dec']

# Submodules that follow releases, and what their tags look like
RELEASE_SUBMODULES = {
    'thirdparty/brotli': r'v\d+\.\d+\.\d+',
    'thirdparty/directxmath': r'(?:%s)[a-z]*\d{4}[a-z]?' % '|'.join(MONTHS),
    'thirdparty/gtest': r'v\d+\.\d+\.\d+',
    'thirdparty/libpng': r'v1\.6\.\d+',
    'thirdparty/snappy': r'\d+\.\d+\.\d+',
    'thirdparty/zlib': r'v\d+(?:\.\d+)+',
    'thirdparty/zstd': r'v\d+\.\d+\.\d+',
}

# Submodules of projects that make no releases, or none lately, which are only
# reported once the pinned commit is a year old
COMMIT_SUBMODULES = [
    'thirdparty/detours',
    'thirdparty/libbacktrace',
]

# Submodules that are only used by tests, and are updated when needed
IGNORED_SUBMODULES = [
    'frametrim/tests',
    'tests/thirdparty/glfw',
]


def fetch(url, headers={}):
    request = urllib.request.Request(url, headers={'User-Agent': 'check-updates', **headers})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read().decode()


def github(path):
    headers = {'Accept': 'application/vnd.github+json'}
    token = os.environ.get('GH_TOKEN')
    if token:
        headers['Authorization'] = 'Bearer ' + token
    return json.loads(fetch('https://api.github.com/repos/' + path, headers))


def run(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, text=True).stdout


def versionKey(version):
    match = re.fullmatch(r'([a-z]{3})[a-z]*(\d{4})([a-z]?)', version)
    if match:
        month, year, suffix = match.groups()
        return int(year), MONTHS.index(month), suffix
    return tuple(int(number) for number in re.findall(r'\d+', version))


def pinnedVersion(regex, *paths):
    """Get the version that the given files have, which must be the same."""
    versions = set()
    for path in paths:
        with open(path) as stream:
            matches = re.findall(regex, stream.read(), re.MULTILINE)
        if not matches:
            raise RuntimeError('no version found in ' + path)
        versions.update(matches)
    if len(versions) != 1:
        raise RuntimeError('different versions in %s: %s' % (', '.join(paths), ', '.join(sorted(versions))))
    return versions.pop()


def releaseTags(url, regex):
    """Map the release tags to the commits they point to."""
    commits = {}
    # Annotated tags are followed by the commit they point to, as TAG^{}
    for line in run('git', 'ls-remote', '--tags', url).splitlines():
        sha, ref = line.split('\t')
        tag = ref[len('refs/tags/'):].replace('^{}', '')
        if re.fullmatch(regex, tag):
            commits[tag] = sha
    if not commits:
        raise RuntimeError('no release tags found in ' + url)
    return commits


def newerAdvisories(repo, pinned, sha):
    """Get the published security advisories that may affect the pinned version."""
    pinnedKey = versionKey(pinned)
    date = github('%s/commits/%s' % (repo, sha))['commit']['committer']['date']
    for advisory in github(repo + '/security-advisories?state=published&per_page=100'):
        # Ignore the variants of the library, if any (e.g., libpng-apng)
        vulnerabilities = [v for v in advisory['vulnerabilities'] if (v.get('package') or {}).get('name') == repo.split('/')[1]]
        vulnerabilities = vulnerabilities or advisory['vulnerabilities']
        patched = ' '.join(v.get('patched_versions') or '' for v in vulnerabilities)
        # There may be a patched version per release series
        fixes = [versionKey(v) for v in re.findall(r'\d+\.\d+(?:\.\d+)?', patched)]
        fixes = [fix for fix in fixes if fix[:2] == pinnedKey[:2]] or fixes
        ranges = ' '.join(v.get('vulnerable_version_range') or '' for v in vulnerabilities)
        vulnerable = [versionKey(v) for v in re.findall(r'\d+\.\d+(?:\.\d+)?', ranges)]
        if vulnerable and '<' not in ranges and min(vulnerable)[:2] > pinnedKey[:2]:
            # Only affects a newer release series
            affected = False
        elif fixes:
            affected = min(fixes) > pinnedKey
        else:
            affected = advisory['published_at'] > date
        if affected:
            yield '%s: [%s](%s), %s severity, %s' % (
                repo, advisory['cve_id'] or advisory['ghsa_id'], advisory['html_url'],
                advisory['severity'] or 'unknown', advisory['summary'])


def checkSubmodules(updates, advisories):
    paths = {}
    urls = {}
    for line in run('git', 'config', '-f', '.gitmodules', '--get-regexp', r'\.(path|url)$').splitlines():
        key, value = line.split(' ', 1)
        name, key = key.rsplit('.', 1)
        (paths if key == 'path' else urls)[name] = value

    for name, path in sorted(paths.items(), key=lambda item: item[1]):
        if path in IGNORED_SUBMODULES:
            continue
        url = re.sub(r'\.git$', '', urls[name])
        repo = url.replace('https://github.com/', '')
        sha = run('git', 'ls-tree', '--format=%(objectname)', 'HEAD', path).strip()

        if path in COMMIT_SUBMODULES:
            comparison = github('%s/compare/%s...HEAD' % (repo, sha))
            count = comparison['ahead_by']
            date = comparison['base_commit']['commit']['committer']['date']
            age = datetime.datetime.now() - datetime.datetime.strptime(date, '%Y-%m-%dT%H:%M:%SZ')
            if count and age.days > 365:
                updates.append((path, sha[:8], '[%u newer commits](%s/compare/%s...HEAD)' % (count, url, sha[:8])))
            continue

        if path not in RELEASE_SUBMODULES:
            raise RuntimeError('unknown submodule %s, add it to %s' % (path, sys.argv[0]))
        tags = releaseTags(url, RELEASE_SUBMODULES[path])
        latest = max(tags, key=versionKey)
        pinned = [tag for tag in tags if tags[tag] == sha]
        if not pinned:
            updates.append((path, sha[:8] + ' (not a release)', latest))
            continue
        if versionKey(latest) > versionKey(pinned[0]):
            updates.append((path, pinned[0], '[%s](%s/compare/%s...%s)' % (latest, url, pinned[0], latest)))
        advisories.extend(newerAdvisories(repo, pinned[0], sha))


def checkDownloads(updates):
    def check(name, pinned, latest):
        if versionKey(latest) > versionKey(pinned):
            updates.append((name, pinned, latest))

    check('llvm-mingw (`ci/dependencies-clang.sh`)',
          pinnedVersion(r'^llvm_release=(\d+)', 'ci/dependencies-clang.sh'),
          github('mstorsjo/llvm-mingw/releases/latest')['tag_name'])

    check('Mesa (`ci/build-mingw.sh`, `ci/build-msvc.ps1`)',
          pinnedVersion(r'mesaRelease *= *[\'"]?([\d.-]+)', 'ci/build-mingw.sh', 'ci/build-msvc.ps1'),
          github('apitrace/build-mesa/releases/latest')['tag_name'])

    check('vkd3d-proton (`ci/build-mingw.sh`)',
          pinnedVersion(r'vkd3dVersion=([\d.]+)', 'ci/build-mingw.sh'),
          github('HansKristian-Work/vkd3d-proton/releases/latest')['tag_name'])

    # Not DXVK, which ci/build-mingw.sh keeps at version 2 for Ubuntu 24.04

    versions = json.loads(fetch('https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.cpp/index.json'))['versions']
    check('Windows SDK (`ci/build-mingw.sh`)',
          pinnedVersion(r'sdkVersion=([\d.]+)', 'ci/build-mingw.sh'),
          max((version for version in versions if '-' not in version), key=versionKey))

    # Stay in the same (long term support) series
    pinned = pinnedVersion(r'^\$?qtVersion *= *\'?([\d.]+)', 'ci/build-macos.sh', 'ci/build-msvc.ps1')
    series = pinned.rsplit('.', 1)[0]
    listing = fetch('https://download.qt.io/online/qtsdkrepository/mac_x64/desktop/')
    patches = re.findall(r'\bqt6_%s(\d+)/' % series.replace('.', ''), listing)
    if not patches:
        raise RuntimeError('no Qt %s releases found' % series)
    check('Qt (`ci/build-macos.sh`, `ci/build-msvc.ps1`)', pinned, series + '.' + max(patches, key=int))


def checkActions(updates):
    actions = set()
    for path in glob.glob('.github/workflows/*.yml'):
        with open(path) as stream:
            actions.update(re.findall(r'\buses: *([\w.-]+/[\w.-]+)@v(\d+)', stream.read()))
    if not actions:
        raise RuntimeError('no actions found')
    for repo, pinned in sorted(actions):
        latest = github(repo + '/releases/latest')['tag_name']
        if versionKey(latest)[0] > int(pinned):
            updates.append((repo, 'v' + pinned, latest))


def makeReport():
    updates = []
    advisories = []
    checkSubmodules(updates, advisories)
    checkDownloads(updates)
    checkActions(updates)

    lines = []
    if advisories:
        lines += ['**Security advisories that may affect the pinned versions**', '']
        lines += ['* ' + advisory for advisory in advisories]
        lines += ['']
    if updates:
        lines += ['| Dependency | Pinned | Latest |', '|---|---|---|']
        lines += ['| %s | %s | %s |' % update for update in updates]
    return '\n'.join(lines).strip()


def updateIssue(report):
    # The issues that the workflow opened, from newest to oldest
    issues = json.loads(run('gh', 'api', 'repos/{owner}/{repo}/issues?creator=github-actions%5Bbot%5D&state=all&per_page=100'))
    issues = [issue for issue in issues if issue['title'] == ISSUE_TITLE]
    issue = issues[0] if issues else None
    isOpen = issue and issue['state'] == 'open'

    if not report:
        if isOpen:
            run('gh', 'issue', 'close', str(issue['number']), '--comment', 'Everything is up to date.')
        return

    body = report + '\n\nReported by `ci/check-updates.py`.  Close this to skip these versions.'
    if issue and (issue['body'] or '').replace('\r\n', '\n').strip() == body:
        # Already reported, and maybe skipped
        return
    if isOpen:
        run('gh', 'issue', 'edit', str(issue['number']), '--body', body)
    else:
        run('gh', 'issue', 'create', '--title', ISSUE_TITLE, '--body', body)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--issue', action='store_true', help='keep the report in a GitHub issue')
    options = parser.parse_args()

    os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir))
    report = makeReport()
    if options.issue:
        updateIssue(report)
    print(report or 'Everything is up to date.')


if __name__ == '__main__':
    main()
