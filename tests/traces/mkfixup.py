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

'''Generates the fixup-*.trace test traces.

These mimic traces recorded by old versions of the tracer, whose client memory
blobs are smaller than what drivers may read, which a current tracer can't
produce.  The traces are written in the (gzip) legacy container, using the trace
format described in docs/FORMAT.markdown.

Usage: mkfixup.py [OUTPUT_DIR]
'''


import gzip
import os
import struct
import sys


TRACE_VERSION = 6

EVENT_ENTER = 0
EVENT_LEAVE = 1

CALL_END = 0
CALL_ARG = 1
CALL_RET = 2
CALL_FLAGS = 5

TYPE_NULL = 0
TYPE_FALSE = 1
TYPE_TRUE = 2
TYPE_SINT = 3
TYPE_UINT = 4
TYPE_BLOB = 8
TYPE_ENUM = 9
TYPE_ARRAY = 11
TYPE_OPAQUE = 13

FLAG_FAKE = 1


GL = {
    'GL_TRIANGLES': 0x0004,
    'GL_FLOAT': 0x1406,
    'GL_UNSIGNED_INT': 0x1405,
    'GL_UNSIGNED_BYTE': 0x1401,
    'GL_TEXTURE_2D': 0x0DE1,
    'GL_RGB': 0x1907,
    'GL_RGB8': 0x8051,
    'GL_UNPACK_ALIGNMENT': 0x0CF5,
    'GL_MAX_TEXTURE_SIZE': 0x0D33,
}


class Blob:
    def __init__(self, size, fill=0):
        self.data = bytes((fill + i) & 0xff for i in range(size))


class Pointer:
    def __init__(self, address):
        self.address = address


class Enum:
    def __init__(self, name):
        self.name = name
        self.value = GL[name]


class Writer:

    def __init__(self):
        self.out = bytearray()
        self.functions = {}
        self.enums = {}
        self.callNo = 0

    def uint(self, value):
        while True:
            byte = value & 0x7f
            value >>= 7
            if value:
                self.out.append(byte | 0x80)
            else:
                self.out.append(byte)
                break

    def string(self, s):
        data = s.encode('utf-8')
        self.uint(len(data))
        self.out += data

    def sint(self, value):
        if value < 0:
            self.out.append(TYPE_SINT)
            self.uint(-value)
        else:
            self.out.append(TYPE_UINT)
            self.uint(value)

    def header(self):
        self.uint(TRACE_VERSION)
        self.uint(TRACE_VERSION)
        self.string('')  # no properties

    def value(self, value):
        if value is None:
            self.out.append(TYPE_NULL)
        elif isinstance(value, bool):
            self.out.append(TYPE_TRUE if value else TYPE_FALSE)
        elif isinstance(value, int):
            self.sint(value)
        elif isinstance(value, Enum):
            self.out.append(TYPE_ENUM)
            sigId = self.enums.get(value.name)
            if sigId is None:
                sigId = len(self.enums)
                self.enums[value.name] = sigId
                self.uint(sigId)
                self.uint(1)
                self.string(value.name)
                self.sint(value.value)
            else:
                self.uint(sigId)
            self.sint(value.value)
        elif isinstance(value, Pointer):
            self.out.append(TYPE_OPAQUE)
            self.uint(value.address)
        elif isinstance(value, Blob):
            self.out.append(TYPE_BLOB)
            self.uint(len(value.data))
            self.out += value.data
        elif isinstance(value, list):
            self.out.append(TYPE_ARRAY)
            self.uint(len(value))
            for element in value:
                self.value(element)
        else:
            raise TypeError(value)

    def enter(self, name, argNames, args, fake=False, thread=0):
        '''Writes the enter event, returning the call number.  args are the
        input arguments, given as an {index: value} dictionary.'''
        self.out.append(EVENT_ENTER)
        self.uint(thread)
        sigId = self.functions.get(name)
        if sigId is None:
            sigId = len(self.functions)
            self.functions[name] = sigId
            self.uint(sigId)
            self.string(name)
            self.uint(len(argNames))
            for argName in argNames:
                self.string(argName)
        else:
            self.uint(sigId)
        if fake:
            self.out.append(CALL_FLAGS)
            self.uint(FLAG_FAKE)
        for index in sorted(args):
            self.out.append(CALL_ARG)
            self.uint(index)
            self.value(args[index])
        self.out.append(CALL_END)
        callNo = self.callNo
        self.callNo += 1
        return callNo

    def leave(self, callNo, outArgs={}, ret=None, hasRet=False):
        self.out.append(EVENT_LEAVE)
        self.uint(callNo)
        for index in sorted(outArgs):
            self.out.append(CALL_ARG)
            self.uint(index)
            self.value(outArgs[index])
        if hasRet:
            self.out.append(CALL_RET)
            self.value(ret)
        self.out.append(CALL_END)

    def call(self, name, argNames, args, fake=False):
        callNo = self.enter(name, argNames, dict(enumerate(args)), fake)
        self.leave(callNo)
        return callNo

    def save(self, path):
        # mtime=0 for reproducible output
        with open(path, 'wb') as f:
            f.write(gzip.compress(bytes(self.out), mtime=0))


def vertexAttribPointer(w, size):
    w.call('glVertexAttribPointer',
           ['index', 'size', 'type', 'normalized', 'stride', 'pointer'],
           [0, 3, Enum('GL_FLOAT'), False, 0, Blob(size)],
           fake=True)


def drawRangeElements(w, end):
    w.call('glDrawRangeElements',
           ['mode', 'start', 'end', 'count', 'type', 'indices'],
           [Enum('GL_TRIANGLES'), 0, end, 3, Enum('GL_UNSIGNED_INT'), Blob(12)])


def texImage2D(w, width, height, size):
    w.call('glTexImage2D',
           ['target', 'level', 'internalformat', 'width', 'height', 'border',
            'format', 'type', 'pixels'],
           [Enum('GL_TEXTURE_2D'), 0, Enum('GL_RGB8'), width, height, 0,
            Enum('GL_RGB'), Enum('GL_UNSIGNED_BYTE'), Blob(size, 1)])


def pixelStorei(w, param):
    w.call('glPixelStorei', ['pname', 'param'], [Enum('GL_UNPACK_ALIGNMENT'), param])


def drawRange():
    w = Writer()
    w.header()

    # A call that encloses another one (e.g., a wrapper calling the real one),
    # and a call with an output argument, to check that the order of the events
    # and where the arguments are written are preserved.
    outer = w.enter('glFlush', [], {})
    w.call('glFinish', [], [])
    w.leave(outer)

    query = w.enter('glGetIntegerv', ['pname', 'params'], {0: Enum('GL_MAX_TEXTURE_SIZE')})
    w.leave(query, {1: [4096]})

    # Array one vertex short of the range: end=3 needs 4 vertices.
    vertexAttribPointer(w, 36)
    drawRangeElements(w, 3)

    # Large enough already
    vertexAttribPointer(w, 48)
    drawRangeElements(w, 3)

    # Not a range
    vertexAttribPointer(w, 36)
    drawRangeElements(w, 0xffffffff)

    # The pointer calls of a draw call that doesn't have a range are left alone
    vertexAttribPointer(w, 36)
    w.call('glDrawElements', ['mode', 'count', 'type', 'indices'],
           [Enum('GL_TRIANGLES'), 3, Enum('GL_UNSIGNED_INT'), Blob(12)])

    # Range only seen two calls after the pointer
    vertexAttribPointer(w, 36)
    w.call('glFlush', [], [])
    drawRangeElements(w, 3)

    return w


def unpackAlignment():
    w = Writer()
    w.header()

    # Default alignment (4): 2x2 RGB rows are 6 bytes, padded to 8, so 14 bytes
    texImage2D(w, 2, 2, 12)

    # Already large enough
    texImage2D(w, 2, 2, 14)

    # Tightly packed is right with alignment 1
    pixelStorei(w, 1)
    texImage2D(w, 2, 2, 12)

    # And is not with alignment 8
    pixelStorei(w, 8)
    texImage2D(w, 2, 2, 12)

    # Not tightly packed, so unknown how to fix
    texImage2D(w, 2, 2, 13)

    return w


# Addresses of the COM objects in releaseOverlap()
A = Pointer(0x1000)
B = Pointer(0x2000)
C = Pointer(0x3000)
D = Pointer(0x4000)
E = Pointer(0x5000)


def release(w, obj, thread):
    return w.enter('IFoo::Release', ['this'], {0: obj}, thread=thread)


def create(w, device, thread):
    return w.enter('IDevice::CreateFoo', ['this', 'ppFoo'], {0: device}, thread=thread)


def use(w, obj, thread):
    return w.enter('IFoo::Draw', ['this'], {0: obj}, thread=thread)


def releaseOverlap():
    '''Release calls and the calls that overlap them on other threads, which are
    returned in leave order by the parsers.'''
    w = Writer()
    w.header()

    device = Pointer(0x100)

    # The jc4 pattern: thread 1 enters Release(A), thread 2 creates a new
    # object reusing the address of A, then thread 1 leaves.
    r = release(w, A, 1)
    c = create(w, device, 2)
    w.leave(c, {1: [A]}, 0, True)
    w.leave(r, {}, 0, True)

    # Release that doesn't overlap the creation: no problem
    r = release(w, B, 1)
    w.leave(r, {}, 0, True)
    c = create(w, device, 2)
    w.leave(c, {1: [B]}, 0, True)

    # The pattern that made aee153a4 move Releases too far: R1 is pending, X
    # leaves, then R2 enters and leaves.  X and R2 don't overlap.
    r1 = release(w, C, 1)
    x = use(w, D, 2)
    w.leave(x)
    r2 = release(w, D, 2)
    w.leave(r2, {}, 0, True)
    w.leave(r1, {}, 1, True)

    # Same address returned on the same thread as the Release: not racy
    r = release(w, E, 1)
    c = create(w, device, 1)
    w.leave(c, {1: [E]}, 0, True)
    w.leave(r, {}, 0, True)

    # The Release doesn't drop the last reference, but the address was handed
    # out meanwhile
    r = release(w, A, 1)
    c = create(w, device, 2)
    w.leave(c, {1: [A]}, 0, True)
    w.leave(r, {}, 2, True)

    # Another thread uses the object while it's being destroyed
    r = release(w, B, 1)
    u = use(w, B, 2)
    w.leave(u)
    w.leave(r, {}, 0, True)

    # The same, but the object has more references
    r = release(w, C, 1)
    u = use(w, C, 2)
    w.leave(u)
    w.leave(r, {}, 1, True)

    # Truncated: Release never leaves
    r = release(w, D, 1)
    c = create(w, device, 2)
    w.leave(c, {1: [D]}, 0, True)

    return w


def glDelete(w, name, names, thread):
    return w.enter(name, ['n', 'names'], {0: len(names), 1: names}, thread=thread)


def glGen(w, name, n, thread):
    return w.enter(name, ['n', 'names'], {0: n}, thread=thread)


def glNameOverlap():
    '''GL name deletes and the creations of the same name on other threads.'''
    w = Writer()
    w.header()

    # Another thread generates a texture reusing the name being deleted
    d = glDelete(w, 'glDeleteTextures', [5], 1)
    g = glGen(w, 'glGenTextures', 1, 2)
    w.leave(g, {1: [5]})
    w.leave(d)

    # Same name, but another namespace
    d = glDelete(w, 'glDeleteTextures', [6], 1)
    g = glGen(w, 'glGenBuffers', 1, 2)
    w.leave(g, {1: [6]})
    w.leave(d)

    # Same thread
    d = glDelete(w, 'glDeleteTextures', [7], 1)
    g = glGen(w, 'glGenTextures', 1, 1)
    w.leave(g, {1: [7]})
    w.leave(d)

    # Several names, only one of the generated ones matches
    d = glDelete(w, 'glDeleteBuffers', [10, 11, 12], 1)
    g = glGen(w, 'glGenBuffers', 2, 2)
    w.leave(g, {1: [20, 11]})
    w.leave(d)

    # Name 0 is not an object
    d = glDelete(w, 'glDeleteTextures', [0], 1)
    g = glGen(w, 'glGenTextures', 1, 2)
    w.leave(g, {1: [0]})
    w.leave(d)

    # Framebuffers are not shared between contexts
    d = glDelete(w, 'glDeleteFramebuffers', [3], 1)
    g = glGen(w, 'glGenFramebuffers', 1, 2)
    w.leave(g, {1: [3]})
    w.leave(d)

    # Names returned by glCreateProgram and deleted by glDeleteShader
    d = w.enter('glDeleteShader', ['shader'], {0: 9}, thread=1)
    c = w.enter('glCreateProgram', [], {}, thread=2)
    w.leave(c, {}, 9, True)
    w.leave(d)

    # Display list range
    d = w.enter('glDeleteLists', ['list', 'range'], {0: 100, 1: 10}, thread=1)
    c = w.enter('glGenLists', ['range'], {0: 5}, thread=2)
    w.leave(c, {}, 105, True)
    w.leave(d)

    # The generation was before the delete leaves, with the delete entered
    # after it left: no overlap
    d = glDelete(w, 'glDeleteTextures', [5], 1)
    w.leave(d)
    g = glGen(w, 'glGenTextures', 1, 2)
    w.leave(g, {1: [5]})

    return w


def useOfRecreated():
    '''A call using a pointer returned by another call while the Release was in
    flight uses the new object, so it's not a race with the Release.'''
    w = Writer()
    w.header()

    device = Pointer(0x100)

    r = release(w, A, 1)
    c = create(w, device, 2)
    w.leave(c, {1: [A]}, 0, True)
    u = use(w, A, 2)
    w.leave(u)
    w.leave(r, {}, 0, True)

    # Used before it's recreated: a race
    r = release(w, B, 1)
    u = use(w, B, 2)
    w.leave(u)
    c = create(w, device, 2)
    w.leave(c, {1: [B]}, 0, True)
    w.leave(r, {}, 0, True)

    return w


def main():
    outDir = sys.argv[1] if len(sys.argv) > 1 else '.'
    drawRange().save(os.path.join(outDir, 'fixup-draw-range.trace'))
    unpackAlignment().save(os.path.join(outDir, 'fixup-unpack-alignment.trace'))
    releaseOverlap().save(os.path.join(outDir, 'fixup-release-overlap.trace'))
    useOfRecreated().save(os.path.join(outDir, 'fixup-use-recreated.trace'))
    glNameOverlap().save(os.path.join(outDir, 'fixup-gl-name-overlap.trace'))


if __name__ == '__main__':
    main()
