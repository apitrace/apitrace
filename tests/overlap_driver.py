#!/usr/bin/env python3
##########################################################################
#
# Copyright 2026 Broadcom
# All Rights Reserved.
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
##########################################################################/

'''Trace an application that creates and destroys objects from several threads
at once, and check how racy destroy calls are detected and repaired.

The tracer doesn't serialize the real call with writing the enter/leave
events, so a Release(P) on one thread can overlap a call on another thread
that returns the same P.  The replay order (the leave order) is then wrong.

The tracer serializes the calls that create or destroy objects, which prevents
the overlap.  There are two modes:

--mode=race traces with that disabled (APITRACE_NO_CREATE_DESTROY_LOCK), to
check how overlaps are detected and repaired.  Whether the overlap happens is
up to the scheduler, so the test is skipped when the trace has none.  When it
does:

- apitrace fixup must report it, and repair it with -o;
- the repaired trace must have no overlaps left, and replay without warnings;
  and
- the replayers must warn about the original trace (which may crash, so how
  it exits is not checked).

--mode=lock traces normally, and no destroy call may overlap any call on
another thread.

--names checks GL names (glGen*/glDelete*) instead of pointers.  These are only
audited so far, not repaired, so --mode=race just reports the overlaps (and
skips if there are none), checks that the replayers warn, and --mode=lock
requires there to be none.
'''


import os
import re
import shutil
import subprocess
import sys
import tempfile

from base_driver import *


WARNING = 'which returned the same pointer'


class OverlapDriver(Driver):

    def createOptParser(self):
        optparser = Driver.createOptParser(self)
        optparser.add_option(
            '--api', metavar='API',
            type='string', dest='api', default='d3d11',
            help='API to trace (default: d3d11)')
        optparser.add_option(
            '--mode', metavar='MODE',
            type='choice', choices=('race', 'lock'), dest='mode', default='race',
            help='race: trace without the create/destroy lock; lock: trace with it (default: race)')
        optparser.add_option(
            '--names',
            action='store_true', dest='names', default=False,
            help='check GL names instead of pointers')
        return optparser

    def run_(self, cmd, timeout=None, env=None):
        '''Returns (returncode, output).'''
        kwargs = {}
        if env is not None:
            kwargs['env'] = env
        p = popen(cmd, cwd=self.options.cwd,
                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                  universal_newlines=True, errors='replace', **kwargs)
        try:
            output, _ = p.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            p.kill()
            output, _ = p.communicate()
            output += '\ntimeout\n'
        if self.options.verbose:
            sys.stdout.write(output)
            sys.stdout.flush()
        return p.returncode, output

    def audit(self, trace):
        '''Returns the number of fixable overlaps and the number of calls, and
        the number of destroy calls overlapped by calls on other threads.'''
        ret, output = self.run_([self.options.apitrace, 'fixup', trace])
        sys.stdout.write(output)
        if ret != 0:
            fail('apitrace fixup failed with code %i' % ret)
        mo = re.search(r'^Destroy overlaps fixable: (\d+)', output, re.MULTILINE)
        calls = re.search(r'^Calls: (\d+)', output, re.MULTILINE)
        overlapped = re.search(r'^Destroy calls overlapped by calls leaving on other threads: (\d+)', output, re.MULTILINE)
        if not mo or not calls or not overlapped:
            fail('no audit summary in apitrace fixup output')
        return int(mo.group(1)), int(calls.group(1)), int(overlapped.group(1))

    def auditNames(self, trace):
        '''Returns the number of GL name overlaps and of delete calls.'''
        ret, output = self.run_([self.options.apitrace, 'fixup', '-q', trace])
        sys.stdout.write(output)
        if ret != 0:
            fail('apitrace fixup failed with code %i' % ret)
        deletes = re.search(r'^GL name delete calls: (\d+)', output, re.MULTILINE)
        overlaps = re.search(r'^GL name overlaps \(audit only\): (\d+)', output, re.MULTILINE)
        if not deletes or not overlaps:
            fail('no GL name audit summary in apitrace fixup output')
        return int(overlaps.group(1)), int(deletes.group(1))

    def run(self):
        self.parseOptions()

        tmpDir = tempfile.mkdtemp(prefix='overlap-')
        try:
            self.test(tmpDir)
        finally:
            shutil.rmtree(tmpDir, ignore_errors=True)

    def test(self, tmpDir):
        trace = os.path.join(tmpDir, 'stress.trace')
        repaired = os.path.join(tmpDir, 'repaired.trace')

        env = dict(os.environ)
        if self.options.mode == 'race':
            env['APITRACE_NO_CREATE_DESTROY_LOCK'] = '1'
        else:
            env.pop('APITRACE_NO_CREATE_DESTROY_LOCK', None)

        cmd = [self.options.apitrace, 'trace', '-a', self.options.api, '-o', trace]
        if use_preload(self.args[0], self.options.cwd):
            cmd += ['--preload']
        ret, output = self.run_(cmd + ['--'] + self.args, timeout=600, env=env)
        sys.stdout.write(output)
        if ret == 125:
            skip('application returned code %i' % ret)
        if ret != 0:
            fail('`apitrace trace` returned code %i' % ret)
        if not os.path.exists(trace):
            fail('no trace file generated')

        if self.options.names:
            overlaps, deletes = self.auditNames(trace)
            if not deletes:
                fail('no GL name delete calls in the trace')
            if self.options.mode == 'lock':
                if overlaps:
                    fail('%i GL name overlaps in spite of the lock' % overlaps)
                pass_()
            if not overlaps:
                skip('no overlapping calls in this trace')
            # The replayer must warn
            ret, output = self.run_([self.options.apitrace, 'replay', '--headless', trace], timeout=600)
            if not re.search(r'which returned the same [\w/-]+ name', output):
                sys.stdout.write(output)
                fail('replay of the original trace did not warn about the overlaps')
            sys.stdout.write('%i GL name overlaps detected\n' % overlaps)
            pass_()

        fixable, calls, overlapped = self.audit(trace)

        if self.options.mode == 'lock':
            if not calls:
                fail('empty trace')
            if overlapped:
                fail('%i destroy calls overlap calls on other threads in spite of the lock' % overlapped)
            pass_()

        if not fixable:
            skip('no overlapping calls in this trace')
        sys.stdout.write('%i overlapping destroy calls\n' % fixable)

        # The replayer must warn
        ret, output = self.run_([self.options.apitrace, 'replay', '--headless', trace], timeout=600)
        if WARNING not in output:
            sys.stdout.write(output)
            fail('replay of the original trace did not warn about the overlaps')

        # Repair
        ret, output = self.run_([self.options.apitrace, 'fixup', '-q', '-o', repaired, trace])
        sys.stdout.write(output)
        if ret != 0:
            fail('apitrace fixup -o failed with code %i' % ret)
        if not re.search(r'^Destroy calls repaired: [1-9]', output, re.MULTILINE):
            fail('no calls repaired')

        fixableAfter, callsAfter, _ = self.audit(repaired)
        if fixableAfter:
            fail('%i overlaps left after the repair' % fixableAfter)
        if callsAfter != calls:
            fail('repair changed the number of calls from %i to %i' % (calls, callsAfter))

        ret, output = self.run_([self.options.apitrace, 'replay', '--headless', repaired], timeout=600)
        sys.stdout.write(output)
        if WARNING in output:
            fail('replay of the repaired trace still warns')
        if ret != 0:
            fail('replay of the repaired trace failed with code %i' % ret)

        pass_()


if __name__ == '__main__':
    OverlapDriver().run()
