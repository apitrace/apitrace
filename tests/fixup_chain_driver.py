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

'''Check that apitrace fixup repairs overlapping destroy calls when there is
always some destroy call in flight, as happens when many threads create and
destroy objects.

fixup can't delay an unbounded number of events, so it must not wait for a
moment without any destroy call in flight to write them.  The trace is
generated here, as it needs to be longer than that bound (maxDelayed in
cli/cli_fixup.cpp).

Usage: fixup_chain_driver.py [OPTIONS] NUM_LINKS

Each link is a destroy call and an overlapping creation, so four events.
'''


import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'traces'))

from base_driver import *
from mkfixup import Pointer, Writer, create, release


def releaseChain(numLinks):
    w = Writer()
    w.header()
    device = Pointer(0x100)

    previous = None
    for i in range(numLinks):
        # Alternate the threads and the objects, so that each Release only
        # overlaps the creation in its own link.
        thread = 1 + i % 2
        obj = Pointer(0x1000 + 0x1000 * (i % 2))
        r = release(w, obj, thread)
        c = create(w, device, 3)
        w.leave(c, {1: [obj]}, 0, True)
        # Leave only now, so that at any point there's a Release in flight
        # whose object was already recreated.
        if previous is not None:
            w.leave(previous, {}, 0, True)
        previous = r
    w.leave(previous, {}, 0, True)

    return w


class FixupChainDriver(Driver):

    def fixup(self, *args):
        cmd = [self.options.apitrace, 'fixup', '-q'] + list(args)
        p = popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        output, _ = p.communicate()
        sys.stdout.write(output)
        if p.returncode != 0:
            fail('`apitrace fixup` returned code %i' % p.returncode)
        if 'warning:' in output:
            fail('unexpected warning')
        return output

    def expect(self, output, name, value):
        mo = re.search('^' + re.escape(name) + r': (\d+)', output, re.MULTILINE)
        if not mo:
            fail('no "%s" in the output' % name)
        if int(mo.group(1)) != value:
            fail('%s: expected %i but got %s' % (name, value, mo.group(1)))

    def run(self):
        self.parseOptions()
        numLinks = int(self.args[0])

        tmpDir = tempfile.mkdtemp(prefix='fixup-chain-')
        try:
            trace = os.path.join(tmpDir, 'chain.trace')
            repaired = os.path.join(tmpDir, 'repaired.trace')
            releaseChain(numLinks).save(trace)

            output = self.fixup('-o', repaired, trace)
            self.expect(output, 'Calls', 2*numLinks)
            self.expect(output, 'Destroy overlaps fixable', numLinks)
            self.expect(output, 'Destroy calls repaired', numLinks)

            output = self.fixup(repaired)
            self.expect(output, 'Calls', 2*numLinks)
            self.expect(output, 'Destroy overlaps fixable', 0)
        finally:
            shutil.rmtree(tmpDir, ignore_errors=True)

        pass_()


if __name__ == '__main__':
    FixupChainDriver().run()
