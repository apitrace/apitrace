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

'''Replay a trace that is expected to crash, and check the crash report.'''


import re
import subprocess
import sys

from base_driver import *


class CrashDriver(Driver):

    def createOptParser(self):
        optparser = Driver.createOptParser(self)
        optparser.add_option(
            '--expect', metavar='REGEX',
            action='append', dest='expect', default=[],
            help='regular expression the output must match, in order (can be repeated)')
        return optparser

    def run(self):
        self.parseOptions()

        cmd = [self.options.apitrace, 'replay', '--headless'] + self.args
        p = popen(cmd, cwd=self.options.cwd,
                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                  universal_newlines=True, errors='replace')
        output, _ = p.communicate()
        sys.stdout.write(output)
        sys.stdout.flush()

        if p.returncode == 0:
            fail('replay did not crash')

        pos = 0
        for expect in self.options.expect:
            mo = re.compile(expect, re.MULTILINE).search(output, pos)
            if mo is None:
                fail('%r not found in the output' % expect)
            pos = mo.end()

        pass_()


if __name__ == '__main__':
    CrashDriver().run()
