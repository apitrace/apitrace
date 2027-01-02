/**************************************************************************
 *
 * Copyright 2007-2011 VMware, Inc.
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


#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "os.hpp"
#include "os_thread.hpp"
#include "os_string.hpp"
#include "os_version.hpp"
#include "trace_option.hpp"
#include "trace_ostream.hpp"
#include "trace_writer_local.hpp"
#include "trace_format.hpp"
#include "os_backtrace.hpp"

#ifdef _WIN32
#include <shlobj.h>
#endif


namespace trace {


static const char *memcpy_args[3] = {"dest", "src", "n"};
const FunctionSig memcpy_sig = {0, "memcpy", 3, memcpy_args};

static const char *malloc_args[1] = {"size"};
const FunctionSig malloc_sig = {1, "malloc", 1, malloc_args};

static const char *free_args[1] = {"ptr"};
const FunctionSig free_sig = {2, "free", 1, free_args};

static const char *realloc_args[2] = {"ptr", "size"};
const FunctionSig realloc_sig = {3, "realloc", 2, realloc_args};


static void exceptionCallback(void)
{
    localWriter.flush();
}


LocalWriter::LocalWriter() :
    acquired(0),
    sharedPtrThis(std::make_shared<LocalWriter*>(this))
{
    os::String process = os::getProcessName();
    os::log("apitrace: loaded into %s\n", process.str());

#ifdef _WIN32
    // Keep the wrapper loaded until the process exits, whatever the
    // application's FreeLibrary calls, as it is when injected.  Otherwise a
    // wrapper copied next to the program is unloaded, and the next
    // LoadLibrary starts a new trace, overwriting the one so far.
    HMODULE hModule = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCSTR>(&exceptionCallback),
                       &hModule);
#endif

    // Install the signal handlers as early as possible, to prevent
    // interfering with the application's signal handling.
    os::setExceptionCallback(exceptionCallback);
}

static void FlushLocalWriterThread(const std::weak_ptr<LocalWriter*> writerWeakPtr,
                                   const uint32_t intervalMs)
{
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(intervalMs));

        const auto locked = writerWeakPtr.lock();
        if (!locked)
            break;
        const auto writer = *locked;

        writer->flush();
    }
}

LocalWriter::~LocalWriter()
{
    os::resetExceptionCallback();
    checkProcessId();

    os::String process = os::getProcessName();
    os::log("apitrace: unloaded from %s\n", process.str());
}

/**
 * Choose the name of the trace file.
 *
 * Unless it's fine to overwrite it, this also creates the file, with a number
 * in its name if necessary, so that no other process chooses the same one.
 */
static os::String
getTraceFileName(void)
{
    char suffix[17] = "";
    bool hasTimestamp = boolOption(getenv("TRACE_TIMESTAMP"), false);
    if (hasTimestamp) {
        std::time_t time = std::time({});
        strftime(suffix, sizeof(suffix), ".%Y%m%dT%H%M%S", std::localtime(&time));
    }

    // Split the name into prefix and extension
    os::String prefix;
    os::String ext;
    bool overwrite;
    const char *lpFileName = getenv("TRACE_FILE");
    if (lpFileName) {
        overwrite = !boolOption(getenv("TRACE_NO_OVERWRITE"), false);

        os::String baseName(lpFileName);
        baseName.trimDirectory();
        const char *dot = strrchr(baseName, '.');
        ext = dot ? dot : "";
        prefix = lpFileName;
        prefix.truncate(prefix.length() - ext.length());
    } else {
        overwrite = false;

        os::String process = os::getProcessName();
#ifdef _WIN32
        process.trimExtension();
#endif
        process.trimDirectory();

        prefix = os::getCurrentDir();
#ifdef _WIN32
        // Default to user's desktop, as current directory often points to
        // system directory or program files, which are not generally writable.
        char szDesktopPath[MAX_PATH];
        HRESULT hr = SHGetFolderPathA(NULL, CSIDL_DESKTOP, NULL, 0, szDesktopPath);
        if (SUCCEEDED(hr)) {
            prefix = szDesktopPath;
        }
#endif
        prefix.join(process);
        ext = ".trace";
    }

    os::String szFileName = os::String::format("%s%s%s", prefix.str(), suffix, ext.str());
    if (!overwrite) {
        // If it fails for another reason, then so will opening it
        unsigned counter = 0;
        while (!os::createNewFile(szFileName) && szFileName.exists()) {
            ++counter;
            szFileName = os::String::format("%s%s.%u%s", prefix.str(), suffix, counter, ext.str());
        }
    }

    return szFileName;
}

void
LocalWriter::open(void) {
    os::String szFileName = getTraceFileName();
    const char *lpFileName = szFileName;

    os::log("apitrace: tracing to %s\n", lpFileName);

    Properties properties;
    os::String processName = os::getProcessName();
    properties["process.name"] = processName;
    os::String processCommandLine = os::getProcessCommandLine();
    properties["process.commandLine"] = processCommandLine;

    if (!Writer::open(lpFileName, TRACE_VERSION, properties)) {
        os::log("apitrace: error: failed to open %s\n", lpFileName);
        os::abort();
    }

    pid = os::getCurrentProcessId();

    const auto flushIntervalStr = getenv("FLUSH_EVERY_MS");
    if (flushIntervalStr) {
        const auto intervalMs = atoi(flushIntervalStr);
        if (intervalMs < 0) {
            os::log("apitrace: error: invalid FLUSH_EVERY_MS: %s\n", flushIntervalStr);
            os::abort();
        }
        std::thread(FlushLocalWriterThread, this->sharedPtrThis, uint32_t(intervalMs)).detach();
    }

#if 0
    // For debugging the exception handler
    *((int *)0) = 0;
#endif
}

static uintptr_t next_thread_num = 1;

static OS_THREAD_LOCAL uintptr_t thread_num;

void LocalWriter::checkProcessId(void) {
    if (m_file &&
        os::getCurrentProcessId() != pid) {
        // We are a forked child process that inherited the trace file, so
        // create a new file.  We can't call any method of the current
        // file, as it may cause it to flush and corrupt the parent's
        // trace, so we effectively leak the old file object.
        m_file = nullptr;
        // Don't want to open the same file again
        if (!boolOption(getenv("TRACE_NO_OVERWRITE"), false)) {
            os::unsetEnvironment("TRACE_FILE");
        }
        open();
    }
}

unsigned LocalWriter::beginEnter(const FunctionSig *sig, bool fake) {
    mutex.lock();
    ++acquired;

    checkProcessId();
    if (!m_file) {
        open();
    }

    uintptr_t this_thread_num = thread_num;
    if (!this_thread_num) {
        this_thread_num = next_thread_num++;
        thread_num = this_thread_num;
    }

    assert(this_thread_num);
    unsigned thread_id = this_thread_num - 1;
    unsigned call_no = Writer::beginEnter(sig, thread_id);
    if (fake) {
        writeFlags(FLAG_FAKE);
    } else if (os::backtrace_is_needed(sig->name)) {
        std::vector<RawStackFrame> backtrace = os::get_backtrace();
        beginBacktrace(backtrace.size());
        for (auto & frame : backtrace) {
            writeStackFrame(&frame);
        }
        endBacktrace();
    }
    return call_no;
}

void LocalWriter::endEnter(void) {
    Writer::endEnter();
    --acquired;
    mutex.unlock();
}

void LocalWriter::beginLeave(unsigned call) {
    mutex.lock();
    ++acquired;
    Writer::beginLeave(call);
}

void LocalWriter::endLeave(void) {
    Writer::endLeave();
    --acquired;
    mutex.unlock();
}

void LocalWriter::flush(void) {
    /*
     * Do nothing if the mutex is already acquired (e.g., if a segfault happen
     * while writing the file) as state could be inconsistent, therefore yield
     * inconsistent trace files and/or repeated segfaults till infinity.
     */

    mutex.lock();
    if (acquired) {
        os::log("apitrace: ignoring recurrent flush\n");
    } else {
        ++acquired;
        if (m_file) {
            if (os::getCurrentProcessId() != pid) {
                os::log("apitrace: ignoring flush in child process\n");
            } else {
                os::log("apitrace: flushing trace\n");
                m_file->flush();
            }
        }
        --acquired;
    }
    mutex.unlock();
}


LocalWriter localWriter;


std::recursive_mutex createDestroyMutex;

const bool createDestroyLockEnabled = !getenv("APITRACE_NO_CREATE_DESTROY_LOCK");


void fakeMemcpy(const void *ptr, size_t size) {
    assert(ptr);
    if (!size) {
        return;
    }

    unsigned _call = localWriter.beginEnter(&memcpy_sig, true);

#if defined(_WIN32) && !defined(NDEBUG)
    size_t maxSize = 0;
    MEMORY_BASIC_INFORMATION mi;
    while (VirtualQuery((const uint8_t *)ptr + maxSize, &mi, sizeof mi) == sizeof mi &&
           mi.Protect & (PAGE_READONLY|PAGE_READWRITE)) {
        maxSize = (const uint8_t *)mi.BaseAddress + mi.RegionSize - (const uint8_t *)ptr;
    }
    // Under WINE, memory mapped by native (Unix) drivers, such as buffer
    // mappings, is unknown to WINE's virtual memory manager, so VirtualQuery
    // can't be trusted.
    static const bool isWine = []() {
        HMODULE hNtDll = GetModuleHandleA("ntdll.dll");
        return hNtDll && GetProcAddress(hNtDll, "wine_get_version") != nullptr;
    }();
    if (maxSize < size && !isWine) {
        os::log("apitrace: warning: %u: clamping size from %zu to %zu\n", _call, size, maxSize);
        size = maxSize;
    }
#endif

    localWriter.beginArg(0);
    localWriter.writePointer((uintptr_t)ptr);
    localWriter.endArg();
    localWriter.beginArg(1);
    localWriter.writeBlob(ptr, size);
    localWriter.endArg();
    localWriter.beginArg(2);
    localWriter.writeUInt(size);
    localWriter.endArg();
    localWriter.endEnter();
    localWriter.beginLeave(_call);
    localWriter.endLeave();
}


#ifdef _WIN32

static const char *WaitForSingleObject_args[3] = { "hHandle", "bAlertable", "pTimeout" };
const FunctionSig WaitForSingleObject_sig = { 4, "WaitForSingleObject", 3, WaitForSingleObject_args };

static const char* WaitForMultipleObjects_args[5] = { "nCount", "lpHandles", "bWaitAny", "bAlertable", "pTimeout" };
const FunctionSig WaitForMultipleObjects_sig = { 5, "WaitForMultipleObjects", 5, WaitForMultipleObjects_args };

static const trace::EnumValue _bool_values[] = {
    {"TRUE",  TRUE},
    {"FALSE", FALSE},
};

static const trace::EnumSig _bool_sig = {
    1, 2, _bool_values
};

static const char *VirtualAlloc_args[4] = { "lpAddress", "dwSize", "flAllocationType", "flProtect" };
const FunctionSig VirtualAlloc_sig = { 6, "VirtualAlloc", 4, VirtualAlloc_args };

static const trace::BitmaskFlag _allocationType_flags[] = {
    {"MEM_COMMIT", MEM_COMMIT},
    {"MEM_RESERVE", MEM_RESERVE},
    {"MEM_RESET", MEM_RESET},
    {"MEM_TOP_DOWN", MEM_TOP_DOWN},
    {"MEM_WRITE_WATCH", MEM_WRITE_WATCH},
    {"MEM_PHYSICAL", MEM_PHYSICAL},
    {"MEM_RESET_UNDO", MEM_RESET_UNDO},
    {"MEM_LARGE_PAGES", MEM_LARGE_PAGES},
};

static const trace::BitmaskSig _allocationType_sig = {
    0, 8, _allocationType_flags
};

static const trace::BitmaskFlag _protect_flags[] = {
    {"PAGE_NOACCESS", PAGE_NOACCESS},
    {"PAGE_READONLY", PAGE_READONLY},
    {"PAGE_READWRITE", PAGE_READWRITE},
    {"PAGE_WRITECOPY", PAGE_WRITECOPY},
    {"PAGE_EXECUTE", PAGE_EXECUTE},
    {"PAGE_EXECUTE_READ", PAGE_EXECUTE_READ},
    {"PAGE_EXECUTE_READWRITE", PAGE_EXECUTE_READWRITE},
    {"PAGE_EXECUTE_WRITECOPY", PAGE_EXECUTE_WRITECOPY},
    {"PAGE_GUARD", PAGE_GUARD},
    {"PAGE_NOCACHE", PAGE_NOCACHE},
    {"PAGE_WRITECOMBINE", PAGE_WRITECOMBINE},
    {"PAGE_TARGETS_INVALID", PAGE_TARGETS_INVALID},
};

static const trace::BitmaskSig _protect_sig = {
    1, 12, _protect_flags
};

void fakeVirtualAlloc(LPVOID lpAddress, SIZE_T dwSize, DWORD flAllocationType, DWORD flProtect, LPVOID result)
{
    unsigned _call = localWriter.beginEnter(&VirtualAlloc_sig, true);

    localWriter.beginArg(0);
    localWriter.writePointer((uintptr_t)lpAddress);
    localWriter.endArg();
    localWriter.beginArg(1);
    localWriter.writeUInt(dwSize);
    localWriter.endArg();
    localWriter.beginArg(2);
    localWriter.writeBitmask(&_allocationType_sig, flAllocationType);
    localWriter.endArg();
    localWriter.beginArg(3);
    localWriter.writeBitmask(&_protect_sig, flProtect);
    localWriter.endArg();
    localWriter.endEnter();
    localWriter.beginLeave(_call);
    localWriter.beginReturn();
    localWriter.writePointer((uintptr_t)result);
    localWriter.endReturn();
    localWriter.endLeave();
}

using _ZwWaitForSingleObject = NTSTATUS(NTAPI *)(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER pTimeout);
static _ZwWaitForSingleObject TrueZwWaitForSingleObject = (_ZwWaitForSingleObject) GetProcAddress(GetModuleHandleA("ntdll"), "ZwWaitForSingleObject");

using _ZwWaitForMultipleObjects = NTSTATUS(NTAPI *)(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER pTimeout);
static _ZwWaitForMultipleObjects TrueZwWaitForMultipleObjects = (_ZwWaitForMultipleObjects) GetProcAddress(GetModuleHandleA("ntdll"), "ZwWaitForMultipleObjects");

NTSTATUS fakeWaitForSingleObject(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER pTimeout)
{
    unsigned _call = localWriter.beginEnter(&WaitForSingleObject_sig, true);

    localWriter.beginArg(0);
    localWriter.writePointer((uintptr_t)hHandle);
    localWriter.endArg();
    localWriter.beginArg(1);
    localWriter.writeEnum(&_bool_sig, bAlertable);
    localWriter.endArg();
    localWriter.beginArg(2);
    if (pTimeout) {
        trace::localWriter.beginArray(1);
        trace::localWriter.beginElement();
        localWriter.writeSInt(pTimeout->QuadPart);
        trace::localWriter.endElement();
        trace::localWriter.endArray();
    }
    else {
        localWriter.writeNull();
    }
    localWriter.endArg();
    localWriter.endEnter();
    DWORD _result = TrueZwWaitForSingleObject(hHandle, bAlertable, pTimeout);
    localWriter.beginLeave(_call);
    localWriter.beginReturn();
    localWriter.writeUInt(_result);
    localWriter.endReturn();
    localWriter.endLeave();
    return _result;
}

NTSTATUS fakeWaitForMultipleObjects(DWORD nRealCount, const HANDLE* lpRealHandles, DWORD nFakeCount, const HANDLE* lpFakeHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER pTimeout)
{
    unsigned _call = localWriter.beginEnter(&WaitForMultipleObjects_sig, true);

    localWriter.beginArg(0);
    localWriter.writeUInt(nFakeCount);
    localWriter.endArg();

    localWriter.beginArg(1);
    localWriter.beginArray(nFakeCount);
    for (DWORD i = 0; i < nFakeCount; i++)
    {
        localWriter.beginElement();
        localWriter.writePointer((uintptr_t)lpFakeHandles[i]);
        localWriter.endElement();
    }
    localWriter.endArray();
    localWriter.endArg();

    localWriter.beginArg(2);
    localWriter.writeEnum(&_bool_sig, bWaitAny);
    localWriter.endArg();

    localWriter.beginArg(3);
    localWriter.writeEnum(&_bool_sig, bAlertable);
    localWriter.endArg();

    localWriter.beginArg(4);
    if (pTimeout) {
        trace::localWriter.beginArray(1);
        trace::localWriter.beginElement();
        localWriter.writeSInt(pTimeout->QuadPart);
        trace::localWriter.endElement();
        trace::localWriter.endArray();
    }
    else {
        localWriter.writeNull();
    }
    localWriter.endArg();

    localWriter.endEnter();

    DWORD _result = TrueZwWaitForMultipleObjects(nRealCount, lpRealHandles, bWaitAny, bAlertable, pTimeout);

    localWriter.beginLeave(_call);
    localWriter.beginReturn();
    localWriter.writeUInt(_result);
    localWriter.endReturn();
    localWriter.endLeave();
    return _result;
}

#endif /* _WIN32 */

} /* namespace trace */


#if defined(_WIN32) && defined(__MINGW32__)

/*
 * Don't let the MinGW C/C++ runtime run static destructors when the process
 * terminates.
 *
 * MinGW (GCC) emulates __thread with heap allocated per-thread arrays, which
 * the runtime's TLS callback frees on DLL_PROCESS_DETACH, i.e., *before* the
 * entry point is called for the same event, and therefore before static
 * destructors run.  Those destructors (libstdc++'s ios_base::Init, locale
 * and exception state) then touch __thread variables, so libgcc's
 * __emutls_get_address reallocates the already freed array, which fails with
 * some heaps (observed with WINE), and aborts the process.
 *
 * So, like inject/injectee_iat.cpp, use a custom entry point (see
 * target_trace_dll_entry in wrappers/CMakeLists.txt) which, when the process
 * is terminating, only flushes and closes the trace file, and skips the
 * runtime's own cleanup.  Everything else is reclaimed by the OS.
 *
 * Normal unloads (FreeLibrary) go through the runtime as usual.
 */

#  pragma GCC optimize ("no-stack-protector")

extern "C" BOOL WINAPI
DllMainCRTStartup(HANDLE hDllHandle, DWORD dwReason, LPVOID lpvReserved);

#  ifdef ENABLE_COVERAGE
extern "C" void __gcov_dump(void);
#  endif

extern "C" BOOL WINAPI
DllMainStartup(HANDLE hDllHandle, DWORD dwReason, LPVOID lpvReserved)
{
    if (dwReason == DLL_PROCESS_DETACH && lpvReserved) {
        // Runs the destructor body and the base class one (which closes the
        // trace file) exactly once, as the runtime's atexit handler will
        // never run.
        trace::localWriter.~LocalWriter();
#  ifdef ENABLE_COVERAGE
        // Nor will the one that writes the coverage data.
        __gcov_dump();
#  endif
        return TRUE;
    }

    return DllMainCRTStartup(hDllHandle, dwReason, lpvReserved);
}

#endif /* _WIN32 && __MINGW32__ */

