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

'''Generates a trace with sync objects created from OpenCL events
(GL_ARB_cl_event), which Mesa doesn't support.

Usage: mkclevent.py OUTPUT
'''


import sys

from mkfixup import Pointer, Writer


GL_ALREADY_SIGNALED = 0x911A


def clEvent():
    w = Writer()
    w.header()

    display = Pointer(0x100)
    context = Pointer(0x200)
    drawable = 0x300
    sync = Pointer(0x400)
    clContext = Pointer(0x500)
    event = Pointer(0x600)

    def call(name, argNames, args, ret):
        callNo = w.enter(name, argNames, dict(enumerate(args)))
        w.leave(callNo, {}, ret, True)

    def createSync(event, ret):
        call('glCreateSyncFromCLeventARB', ['context', 'event', 'flags'],
             [clContext, event, 0], ret)

    call('glXCreateContext', ['dpy', 'vis', 'shareList', 'direct'],
         [display, None, None, True], context)
    call('glXMakeCurrent', ['dpy', 'drawable', 'ctx'],
         [display, drawable, context], True)

    createSync(event, sync)
    w.call('glWaitSync', ['sync', 'flags', 'timeout'],
           [sync, 0, 0xffffffffffffffff])
    # Without GL_SYNC_FLUSH_COMMANDS_BIT, nor any glFlush
    call('glClientWaitSync', ['sync', 'flags', 'timeout'],
         [sync, 0, 1000000000], GL_ALREADY_SIGNALED)
    w.call('glDeleteSync', ['sync'], [sync])

    # Failed
    createSync(None, None)

    return w


if __name__ == '__main__':
    clEvent().save(sys.argv[1])
