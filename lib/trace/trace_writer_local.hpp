/**************************************************************************
 *
 * Copyright 2007-2013 VMware, Inc.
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
 * Trace writing functions, used to trace calls in the current process.
 */

#pragma once


#include <stdint.h>
#include <memory>

#include "os_thread.hpp"
#include "os_process.hpp"
#include "trace_writer.hpp"


namespace trace {

    extern const FunctionSig memcpy_sig;
    extern const FunctionSig malloc_sig;
    extern const FunctionSig free_sig;
    extern const FunctionSig realloc_sig;

    /**
     * A specialized Writer class, mean to trace the current process.
     *
     * In particular:
     * - it creates a trace file based on the current process name
     * - uses mutexes to allow tracing from multiple threades
     * - flushes the output to ensure the last call is traced in event of
     *   abnormal termination
     */
    class LocalWriter : public Writer {
    protected:
        /**
         * This mutex guarantees that only one thread writes to the trace file
         * at one given instance.
         *
         * We need a recursive mutex so that we don't dead lock in the event
         * of a segfault happens while the mutex is held.
         *
         * To prevent deadlocks, the call for the real function (the one being
         * traced) should not be done with the mutex held. That is, it should
         * be done outside the beginEnter/endEnter and beginLeave/endLeave
         * pairs. Preferably between these two pairs.
         */
        std::recursive_mutex mutex;
        int acquired;

        /// For getenv("FLUSH_EVERY_MS")
        const std::shared_ptr<LocalWriter*> sharedPtrThis;

        /**
         * ID of the processed that opened the trace file.
         */
        os::ProcessId pid;

        void checkProcessId();

    public:
        /**
         * Should never called directly -- use localWriter singleton below
         * instead.
         */
        LocalWriter();
        ~LocalWriter();

        void open(void);

        /**
         * It will acquire the mutex.
         */
        unsigned beginEnter(const FunctionSig *sig, bool fake = false);

        /**
         * It will release the mutex.
         */
        void endEnter(void);

        /**
         * It will acquire the mutex.
         */
        void beginLeave(unsigned call);

        /**
         * It will release the mutex.
         */
        void endLeave(void);

        void flush(void);
    };

    /**
     * Singleton.
     */
    extern LocalWriter localWriter;

    /**
     * Serializes the calls that create or destroy objects (the ones flagged
     * with create_destroy in the specs), for their whole duration.
     *
     * The real call is done outside the localWriter mutex, so without this the
     * runtime can free an object (and hand its address out again to a creation
     * on another thread) in between the enter and leave events of the
     * destroying call.  Replaying the trace in leave order would then destroy
     * the new object.
     *
     * This mutex is always taken before localWriter.mutex, never after.  Set
     * APITRACE_NO_CREATE_DESTROY_LOCK to disable it.
     *
     * TODO: This is a single mutex for all objects, so it serializes creations
     * among themselves and destroys among themselves too, which is not needed.
     * Only a creation racing a destroy of the same namespace matters, so a
     * read/write mutex per namespace (one for sync objects, one for textures,
     * etc, for the namespaces shared between contexts; none for the
     * per-context ones), allowing concurrent creations or concurrent
     * destroys, but not both at once, would cause less contention
     * (apitrace#446).
     */
    extern std::recursive_mutex createDestroyMutex;
    extern const bool createDestroyLockEnabled;

    class CreateDestroyGuard {
    public:
        CreateDestroyGuard() : locked(createDestroyLockEnabled) {
            if (locked) {
                createDestroyMutex.lock();
            }
        }

        ~CreateDestroyGuard() {
            if (locked) {
                createDestroyMutex.unlock();
            }
        }

        CreateDestroyGuard(const CreateDestroyGuard &) = delete;
        CreateDestroyGuard &operator = (const CreateDestroyGuard &) = delete;

    private:
        const bool locked;
    };

    void fakeMemcpy(const void *ptr, size_t size);

#ifdef _WIN32
    // Same parameters as VirtualAlloc, followed by what it returned
    void fakeVirtualAlloc(LPVOID lpAddress, SIZE_T dwSize, DWORD flAllocationType, DWORD flProtect, LPVOID result);

    NTSTATUS fakeWaitForSingleObject(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER pTimeout);
    NTSTATUS fakeWaitForMultipleObjects(DWORD nRealCount, const HANDLE* lpRealHandles, DWORD nFakeCount, const HANDLE* lpFakeHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER pTimeout);
#endif

} /* namespace trace */

