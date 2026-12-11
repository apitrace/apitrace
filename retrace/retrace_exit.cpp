/**************************************************************************
 *
 * Copyright 2026 Broadcom
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 **************************************************************************/

/*
 * Orderly process exit for the retracers.
 *
 * Exit hooks run in two phases, from both retrace::quit() and any other
 * exit() (including a return from main, or an exit() inside a driver):
 *
 * - EXIT_EARLY hooks run from an atexit handler registered by the first
 *   onExit(EXIT_EARLY, ...) call, made from main.  They run before the
 *   destructors of the global objects, so the whole process is still intact.
 *
 * - EXIT_LATE hooks run from an atexit handler registered while initializing
 *   this file's static object, which is initialized before every other static
 *   object of the program (see below).  So they run after all static
 *   destructors, right before the C runtime tears itself down (flushing and
 *   closing the standard streams and deleting their locks), which makes it
 *   the place to disarm the process-wide hooks that log through the C
 *   runtime.
 *
 * Within a phase, hooks run in the reverse order of their registration, like
 * atexit handlers.
 *
 * Serious errors, where the process (or the C runtime) might be in an
 * inconsistent state, must not come through here, but use os::abort() instead,
 * which bypasses all of this.
 */


#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef _WIN32
#include <unistd.h> // _exit
#endif

#include <atomic>
#include <iostream>

#include "retrace_exit.hpp"


#ifdef _MSC_VER
#pragma warning(disable : 4073) // initializers put in library initialization area
#pragma init_seg(lib)
#define EXIT_INIT_PRIORITY
#else
#define EXIT_INIT_PRIORITY __attribute__((init_priority(101)))
#endif


namespace retrace {


static const unsigned maxExitHooks = 8;

struct ExitHooks {
    void (*hooks[maxExitHooks])(void);
    unsigned count;
};

static ExitHooks exitHooks[2];

static std::atomic<bool> exiting(false);


static void
flushStandardStreams(void)
{
    std::cout.flush();
    std::cerr.flush();
    fflush(stdout);
    fflush(stderr);
}


static void
runExitHooks(ExitPhase phase)
{
    ExitHooks &phaseHooks = exitHooks[phase];
    while (phaseHooks.count) {
        void (*hook)(void) = phaseHooks.hooks[--phaseHooks.count];
        hook();
    }
}


static void
runEarlyExitHooks(void)
{
    exiting = true;
    runExitHooks(EXIT_EARLY);
}


static void
runLateExitHooks(void)
{
    exiting = true;
    flushStandardStreams();
    runExitHooks(EXIT_LATE);
}


namespace {

struct LateExitRegistration {
    LateExitRegistration() {
        atexit(runLateExitHooks);
    }
};

}

static LateExitRegistration lateExitRegistration EXIT_INIT_PRIORITY;


void
onExit(ExitPhase phase, void (*hook)(void))
{
    assert(phase == EXIT_EARLY || phase == EXIT_LATE);

    if (phase == EXIT_EARLY) {
        static bool registered = false;
        if (!registered) {
            atexit(runEarlyExitHooks);
            registered = true;
        }
    }

    ExitHooks &phaseHooks = exitHooks[phase];
    assert(phaseHooks.count < maxExitHooks);
    if (phaseHooks.count < maxExitHooks) {
        phaseHooks.hooks[phaseHooks.count++] = hook;
    }
}


void
quit(int status)
{
    // Write out everything before exiting, rather than leaving it to the
    // C runtime: on Windows the process was seen to end during the exit
    // sequence, after the static destructors but before the C runtime
    // flushed the streams, losing buffered output.
    flushStandardStreams();

    if (exiting.exchange(true)) {
        // Already exiting (e.g., from a destructor or an exit hook, or on
        // another thread): calling exit() again is undefined behavior.
        _exit(status);
    }

    exit(status);
}


} /* namespace retrace */
