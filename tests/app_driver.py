#!/usr/bin/env python3
##########################################################################
#
# Copyright 2011 Jose Fonseca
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

'''Application test driver.'''


import io
import os.path
import platform
import re
import struct
import subprocess
import sys
import time
import json
import base64


import tracematch
from base_driver import *


def pe_machine(path):
    '''The COFF machine type of a PE file (e.g., 0xaa64 for arm64), or None.'''
    try:
        with open(path, 'rb') as f:
            f.seek(0x3c)
            offset, = struct.unpack('<I', f.read(4))
            f.seek(offset)
            if f.read(4) != b'PE\0\0':
                return None
            machine, = struct.unpack('<H', f.read(2))
            return machine
    except (OSError, struct.error):
        return None


def is_emulated_wine(exe):
    '''Whether exe is an arm64 program run by WINE under qemu, i.e., through
    $APITRACE_EMULATOR on a host that isn't arm64.  Injection can't work there,
    as qemu doesn't implement the ptrace/cross-process memory it relies on.'''
    if not os.environ.get('APITRACE_EMULATOR'):
        return False
    if platform.machine().lower() in ('aarch64', 'arm64'):
        return False
    return pe_machine(exe) == 0xaa64


class SrcTraceParser(tracematch.SrcTraceParser):

    def __init__(self, stream):
        tracematch.SrcTraceParser.__init__(self, stream)
        self.swapbuffers = 0

    def handleCall(self, callNo, functionName, args, ret):
        tracematch.SrcTraceParser.handleCall(self, callNo, functionName, args, ret)

        if functionName.find('SwapBuffers') != -1 or \
           repr(args).find('kCGLPFADoubleBuffer') != -1:
            self.swapbuffers += 1


class AppDriver(Driver):

    cmd = None
    cwd = None

    api = 'gl'
    max_frames = None
    trace_file = None

    ref_dump = None

    doubleBuffer = True

    verbose = False

    threshold_precision = 12.0

    def __init__(self):
        Driver.__init__(self)
        self.stateCache = {}
    
    api_trace_map = {
        'gl': 'gl',
        'gles1': 'gl',
        'gles2': 'gl',
        'egl_gl': 'egl',
        'egl_gles1': 'egl',
        'egl_gles2': 'egl',
        'd3d7': 'd3d7',
        'd3d8': 'd3d8',
        'd3d9': 'd3d9',
        'd3d10': 'd3d10',
        'd3d10_1': 'd3d10_1',
        'd3d11': 'd3d11',
        'd3d11_1': 'd3d11',
    }

    api_replay_map = {
        'gl': 'glreplay',
        'gles1': 'glreplay',
        'gles2': 'glreplay',
        'egl_gl': 'eglreplay',
        'egl_gles1': 'eglreplay',
        'egl_gles2': 'eglreplay',
        'd3d7': 'd3dreplay',
        'd3d8': 'd3dreplay',
        'd3d9': 'd3dreplay',
        'd3d10': 'd3dreplay',
        'd3d10_1': 'd3dreplay',
        'd3d11': 'd3dreplay',
        'd3d11_1': 'd3dreplay',
    }

    def traceApp(self):
        if not self.cmd:
            return

        sys.stderr.write('Capturing trace...\n')

        if self.trace_file is None:
            if self.ref_dump is not None:
                name = self.ref_dump
            else:
                name = self.cmd[0]
            name, ext = os.path.splitext(os.path.basename(name))
            while ext:
                name, ext = os.path.splitext(os.path.basename(name))
            self.trace_file = os.path.abspath(os.path.join(self.results, name + '.trace'))
        if os.path.exists(self.trace_file):
            os.remove(self.trace_file)
        else:
            trace_dir = os.path.dirname(self.trace_file)
            if not os.path.exists(trace_dir):
                os.makedirs(trace_dir)

        env = os.environ.copy()

        # See https://github.com/apitrace/apitrace/wiki/WINE
        wineDllOverrides = ';'.join([dllName + '=n,b' for dllName in (
            'opengl32', 'ddraw', 'd3d8', 'd3d9', 'd3d10', 'd3d11', 'dxgi',
        )])
        copyWrapper = is_emulated_wine(os.path.join(self.cwd or '', self.cmd[0]))
        if copyWrapper and self.api.startswith('d3d1'):
            # `apitrace trace --copy` doesn't support DXGI (D3D10 and up) yet,
            # so these only run on arm64 hosts, where injection works
            skip('apitrace trace --copy does not support DXGI yet')
        if copyWrapper and os.path.basename(self.cmd[0]).lower().startswith('subprocess'):
            # A copied wrapper is loaded by every child, however created, so
            # these wouldn't test the injection into child processes
            skip('subprocess tests check injection, which --copy bypasses')
        if copyWrapper:
            # Load the wrapper copied next to the program, instead of injecting
            # it (see `apitrace trace --copy`), so that WINE prefers it
            env['WINEDLLOVERRIDES'] = ';'.join(filter(None, [
                wineDllOverrides, env.get('WINEDLLOVERRIDES'),
            ]))
        elif sys.platform != 'win32':
            env.setdefault('WINEDLLOVERRIDES', wineDllOverrides)
        if sys.platform != 'win32':
            # Run wined3d's commands on the calling thread.  Otherwise its
            # command stream thread, which a device's destruction ends without
            # waiting for it, may still be ending when the program exits, and
            # WINE before 11.2 then sometimes kills the process before the
            # wrapper writes the trace (fixed by WINE's commit 4a9bc42a4337,
            # "ntdll: Add SIGQUIT to the blocked signals").
            env.setdefault('WINE_D3D_CONFIG', 'csmt=0')

        cmd = [
            options.apitrace, 'trace',
            '-v',
            '-a', self.api_trace_map[self.api],
        ]
        if copyWrapper:
            cmd += ['--copy']
        if int(os.environ.get('USE_MHOOK', '0')):
            cmd += ['-m']
        cmd += [
            '-o', self.trace_file,
            '--'
        ]
        cmd += self.cmd
        if self.max_frames is not None:
            env['TRACE_FRAMES'] = str(self.max_frames)
        if self.getNamePrefix() == 'config':
            env['GLTRACE_CONF'] = os.path.join(os.path.dirname(self.ref_dump), 'gltrace.conf')

        p = popen(cmd, env=env, cwd=self.cwd)
        p.wait()
        if p.returncode == 125:
            # The application bailed out, e.g., a required feature is absent
            skip('application returned code %i' % p.returncode)
        if p.returncode != 0:
            if self.getNamePrefix() != 'exception':
                fail('`apitrace trace` returned code %i' % p.returncode)

        if not os.path.exists(self.trace_file):
            fail('no trace file generated\n')

        sys.stdout.flush()
        sys.stderr.write('\n')
    
    def checkTrace(self):
        sys.stderr.write('Comparing trace %s against %s...\n' % (self.trace_file, self.ref_dump))

        cmd = [options.apitrace, 'dump', '--verbose', '--color=never', self.trace_file]
        p = popen(cmd, stdout=subprocess.PIPE, universal_newlines=True)

        srcParser = SrcTraceParser(p.stdout)
        srcTrace = srcParser.parse()
        self.doubleBuffer = srcParser.swapbuffers > 0

        images = []
        states = []
        textures = []

        if self.ref_dump:
            refParser = tracematch.RefTraceParser(self.ref_dump)
            refTrace = refParser.parse()

            try:
                mo = refTrace.match(srcTrace)
            except tracematch.TraceMismatch as ex:
                fail(str(ex))

            dirName, baseName = os.path.split(os.path.abspath(self.ref_dump))
            prefix, _ = os.path.splitext(baseName)
            prefix += '.'
            fileNames = os.listdir(dirName)
            for fileName in fileNames:
                if fileName.startswith(prefix) and fileName != self.ref_dump:
                    rest = fileName[len(prefix):]
                    paramName, ext = os.path.splitext(rest)
                    if ext in ('.json', '.png'):
                        attachment = None
                        textureReference = ext == '.json' and paramName.endswith('.textures')
                        if textureReference:
                            paramName = paramName[:-len('.textures')]
                        if ext == '.png' and '.' in paramName:
                            # Optional suffix selects an individual framebuffer attachment.
                            paramName, attachment = paramName.rsplit('.', 1)
                        if paramName.isdigit():
                            callNo = int(paramName)
                        else:
                            try:
                                callNo = mo.params[paramName]
                            except KeyError:
                                fail('could not find parameter %s for %s' % (paramName, fileName))
                        filePath = os.path.join(dirName, fileName)
                        if ext == '.png':
                            images.append((callNo, filePath, attachment))
                        if textureReference:
                            textures.append((callNo, filePath))
                        elif ext == '.json':
                            states.append((callNo, filePath))
        p.wait()
        if p.returncode != 0:
            fail('`apitrace dump` returned code %i' % p.returncode)

        sys.stdout.flush()
        sys.stderr.write('\n')

        if self.api not in self.api_replay_map:
            return

        for callNo, refImageFileName, attachment in images:
            self.checkImage(callNo, refImageFileName, attachment)
        for callNo, refStateFileName in states:
            self.checkState(callNo, refStateFileName)
        for callNo, filename in textures:
            from texture_state import check_file
            try:
                check_file(self.getState(callNo), filename, self.stateStderr[callNo])
                assert 'was clobbered' not in self.stateStderr[callNo], 'dump clobbered application state'
            except (AssertionError, KeyError, ValueError) as error:
                fail('%s: %s' % (filename, error))

    def checkImage(self, callNo, refImageFileName, attachment=None):
        sys.stderr.write('Comparing snapshot from call %u against %s...\n' % (callNo, refImageFileName))
        from PIL import Image

        srcImage = self.getImage(callNo, attachment)
        refImage = Image.open(refImageFileName)

        from snapdiff import Comparer
        comparer = Comparer(refImage, srcImage)
        precision = comparer.precision(filter=True)
        sys.stdout.write('precision of %f bits against %s\n' % (precision, refImageFileName))
        if precision < self.threshold_precision:
            if self.unreliableReadPixels:
                sys.stderr.write('warning: ignoring call %u snapshot and %s mismatch' % (callNo, refImageFileName))
                return
            prefix = self.getNamePrefix()
            srcImageFileName = '%s.src.%u.png' % (prefix, callNo)
            diffImageFileName = '%s.diff.%u.png' % (prefix, callNo)
            srcImage.save(srcImageFileName)
            comparer.write_diff(diffImageFileName)
            fail('snapshot from call %u does not match %s' % (callNo, refImageFileName))

        sys.stdout.flush()
        sys.stderr.write('\n')

    def checkState(self, callNo, refStateFileName):
        sys.stderr.write('Comparing state dump from call %u against %s...\n' % (callNo, refStateFileName))

        srcState = self.getState(callNo)
        refState = self.getRefState(refStateFileName)

        from jsondiff import Comparer, Differ
        comparer = Comparer(ignore_added = True)
        match = comparer.visit(refState, srcState)
        if not match:
            prefix = self.getNamePrefix()
            srcStateFileName = '%s.src.%u.json' % (prefix, callNo)
            diffStateFileName = '%s.diff.%u.json' % (prefix, callNo)
            self.saveState(srcState, srcStateFileName)
            #diffStateFile = open(diffStateFileName, 'wt')
            diffStateFile = sys.stdout
            differ = Differ(diffStateFile, ignore_added = True)
            differ.visit(refState, srcState)
            fail('state from call %u does not match %s' % (callNo, refStateFileName))

        sys.stdout.flush()
        sys.stderr.write('\n')

    def getRefState(self, refStateFileName):
        stream = open(refStateFileName, 'rt')
        from jsondiff import load
        state = load(stream, strip_images=False)
        self.adjustRefState(state)
        return state

    def getNamePrefix(self):
        name = os.path.basename(self.ref_dump)
        try:
            index = name.index('.')
        except ValueError:
            pass
        else:
            name = name[:index]
        return name

    def saveState(self, state, filename):
        s = json.dumps(state, sort_keys=True, indent=2)
        open(filename, 'wt').write(s)

    def replay(self):
        if self.api not in self.api_replay_map:
            return

        sys.stderr.write('Retracing %s...\n' % (self.trace_file,))

        p = self._replay()
        p.wait()
        if p.returncode != 0:
            fail('replay failed with code %i' % (p.returncode))

        sys.stdout.flush()
        sys.stderr.write('\n')

    unreliableReadPixels = False

    def getImage(self, callNo, attachment=None):
        from PIL import Image
        state = self.getState(callNo)
        if sys.platform == 'linux':
            try:
                vendor = state['parameters']['GL_VENDOR']
            except KeyError:
                pass
            else:
                if vendor == 'NVIDIA Corporation':
                    # NVIDIA's glReadPixels is unreliable on Linux due to the
                    # fragment ownership test.
                    self.unreliableReadPixels = True
        if attachment is not None:
            attachments = [attachment]
        elif self.doubleBuffer:
            attachments = ['GL_BACK', 'GL_BACK_LEFT', 'GL_BACK_RIGHT', 'GL_COLOR_ATTACHMENT0', 'RENDER_TARGET_0']
        else:
            attachments = ['GL_FRONT', 'GL_FRONT_LEFT', 'GL_FRONT_RIGHT', 'GL_COLOR_ATTACHMENT0', 'RENDER_TARGET_0']
        imageObj = self.getFramebufferAttachment(state, attachments)
        data = imageObj['__data__']
        stream = io.BytesIO(base64.b64decode(data))
        im = Image.open(stream)
        return im

    def getFramebufferAttachment(self, state, attachments):
        framebufferObj = state['framebuffer']
        for attachment in attachments:
            try:
                attachmentObj = framebufferObj[attachment]
            except KeyError:
                pass
            else:
                return attachmentObj
        raise Exception("no attachment found")

    def getState(self, callNo):
        try:
            state = self.stateCache[callNo]
        except KeyError:
            pass
        else:
            return state

        p = self._replay(['-D', str(callNo)], stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, universal_newlines=True)
        output, errors = p.communicate()
        sys.stderr.write(errors)
        if not hasattr(self, 'stateStderr'):
            self.stateStderr = {}
        self.stateStderr[callNo] = errors
        if p.returncode != 0:
            fail('replay returned code %i' % (p.returncode))
        state = json.loads(output, strict=False)

        self.adjustSrcState(state)

        self.stateCache[callNo] = state

        return state

    def adjustSrcState(self, state):
        # Do some adjustments on the obtained state to eliminate failures from
        # bugs/issues outside of apitrace

        try:
            parameters = state['parameters']
        except KeyError:
            pass
        else:
            # NVIDIA
            self.replaceState(parameters, 'GL_INDEX_WRITEMASK', 255, -1)
            for key in ('GL_DRAW_BUFFER', 'GL_DRAW_BUFFER0'):
                self.replaceState(parameters, key, 'GL_FRONT_LEFT', 'GL_FRONT')
                self.replaceState(parameters, key, 'GL_BACK_LEFT', 'GL_BACK')

            # Mesa
            self.replaceState(parameters, 'GL_STENCIL_VALUE_MASK', 255, -1)
            self.replaceState(parameters, 'GL_STENCIL_WRITEMASK', 255, -1)

        try:
            shaders = state['shaders']
        except KeyError:
            pass
        else:
            for label, shader in shaders.items():
                if tracematch.isShaderDisassembly(shader):
                    shader = tracematch.normalizeShaderDisassembly(shader)
                    shaders[label] = shader

    def adjustRefState(self, state):
        # Do some adjustments on reference state to eliminate failures from
        # bugs/issues outside of apitrace

        try:
            parameters = state['parameters']
        except KeyError:
            return

        if platform.system() == 'Darwin':
            # Mac OS X drivers fail on GL_COLOR_SUM
            # XXX: investigate this
            self.removeState(parameters, 'GL_COLOR_SUM')

    def replaceState(self, obj, key, srcValue, dstValue):
        try:
            value = obj[key]
        except KeyError:
            pass
        else:
            if value == srcValue:
                obj[key] = dstValue

    def removeState(self, obj, key):
        try:
            del obj[key]
        except KeyError:
            pass

    def _replay(self, args = None, stdout=None, universal_newlines=False, stderr=None):
        replay = self.api_replay_map[self.api]
        #cmd = [get_build_program(replay)]
        cmd = [options.apitrace, 'replay']
        cmd += ['--headless']
        if not self.doubleBuffer:
            cmd += ['--sb']
        if args:
            cmd += args
        cmd += [self.trace_file]
        return popen(
            cmd,
            stdout=stdout,
            stderr=stderr,
            universal_newlines=universal_newlines
        )

    def createOptParser(self):
        optparser = Driver.createOptParser(self)

        optparser.add_option(
            '-a', '--api', metavar='API',
            type='string', dest='api', default='gl',
            help='api to trace')
        optparser.add_option(
            '-R', '--results', metavar='PATH',
            type='string', dest='results', default='.',
            help='results directory [default=%default]')
        optparser.add_option(
            '--ref-dump', metavar='PATH',
            type='string', dest='ref_dump', default=None,
            help='reference dump')

        return optparser

    def run(self):
        global options

        (options, args) = self.parseOptions()

        if not os.path.exists(options.results):
            os.makedirs(options.results)

        self.verbose = options.verbose

        self.cmd = args
        self.cwd = options.cwd
        self.api = options.api
        self.ref_dump = options.ref_dump
        self.results = options.results

        self.traceApp()
        self.checkTrace()
        self.replay()

        pass_()

if __name__ == '__main__':
    AppDriver().run()
