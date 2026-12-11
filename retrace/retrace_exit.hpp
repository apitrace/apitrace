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
 * Orderly exit of the retracers (see retrace_exit.cpp).
 *
 * Kept apart from retrace.hpp so that the window system code can use it
 * without the rest.
 */

#pragma once


namespace retrace {


/**
 * Phases of the exit hooks (see retrace_exit.cpp).
 */
enum ExitPhase {
    /** Before the destructors of the global objects. */
    EXIT_EARLY = 0,
    /** After all static destructors, right before the C runtime shuts down. */
    EXIT_LATE,
};

/**
 * Register a hook to run when the process exits, however it exits (except
 * for crashes and os::abort()).
 */
void
onExit(ExitPhase phase, void (*hook)(void));

/**
 * Exit the process in an orderly way, running the exit hooks.
 *
 * Use this instead of exit() in retrace code.  Use os::abort() instead for
 * serious errors, where the process might be in an inconsistent state.
 */
[[noreturn]] void
quit(int status);


} /* namespace retrace */
