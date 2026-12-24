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
 * Crash reporting on Windows: registers, symbolized backtrace, and minidump.
 *
 * All DbgHelp work is done in a helper thread, which the faulting thread
 * signals and waits for, rather than in the faulting thread itself:
 *
 * - the faulting thread's stack might be exhausted (stack overflow) or
 *   corrupted;
 *
 * - DbgHelp is not thread safe, and doing everything in a single thread
 *   serializes it;
 *
 * - MiniDumpWriteDump is documented to work best when called from another
 *   thread.
 *
 * DbgHelp is loaded dynamically, and only when crash reporting is enabled, so
 * the tracers, which share this library and get injected in arbitrary
 * processes, don't gain a dependency on it.
 */

#ifdef _WIN32

#include <windows.h>
#include <dbghelp.h>

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "os.hpp"
#include "os_win32_stacktrace.hpp"


#ifndef IMAGE_FILE_MACHINE_ARM64
#define IMAGE_FILE_MACHINE_ARM64 0xAA64
#endif


namespace os {


typedef BOOL (WINAPI *PFNSYMINITIALIZE)(HANDLE, PCSTR, BOOL);
typedef DWORD (WINAPI *PFNSYMSETOPTIONS)(DWORD);
typedef BOOL (WINAPI *PFNSYMREFRESHMODULELIST)(HANDLE);
typedef BOOL (WINAPI *PFNSTACKWALK64)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID,
                                      PREAD_PROCESS_MEMORY_ROUTINE64,
                                      PFUNCTION_TABLE_ACCESS_ROUTINE64,
                                      PGET_MODULE_BASE_ROUTINE64,
                                      PTRANSLATE_ADDRESS_ROUTINE64);

/*
 * StackWalk2 (DbgHelp 10.0.22621.4602 or later) takes a callback for target
 * attributes, which on ARM64 gives it the pointer authentication mask to strip
 * from signed return addresses (e.g., in MSVC code and Windows' own DLLs).
 * Only used on ARM64, see enableCrashReporting().
 *
 * MinGW's dbghelp.h doesn't declare it, so declare what we need here.
 */
struct StackFrameEx {
    STACKFRAME64 frame;  // STACKFRAME_EX starts with STACKFRAME64's members
    DWORD StackFrameSize;
    DWORD InlineFrameContext;
};
static const DWORD inlineFrameContextIgnore = 0xFFFFFFFF;  // INLINE_FRAME_CONTEXT_IGNORE
static const DWORD targetAttributePacMask = 0x01;  // TARGET_ATTRIBUTE_PACMASK
static const DWORD64 targetAttributePacMaskLiveTarget = ~0ULL;  // TARGET_ATTIBUTE_PACMASK_LIVETARGET
typedef BOOL (__stdcall *PFNGETTARGETATTRIBUTEVALUE64)(HANDLE, DWORD, DWORD64, DWORD64 *);
typedef BOOL (WINAPI *PFNSTACKWALK2)(DWORD, HANDLE, HANDLE, StackFrameEx *, PVOID,
                                     PREAD_PROCESS_MEMORY_ROUTINE64,
                                     PFUNCTION_TABLE_ACCESS_ROUTINE64,
                                     PGET_MODULE_BASE_ROUTINE64,
                                     PTRANSLATE_ADDRESS_ROUTINE64,
                                     PFNGETTARGETATTRIBUTEVALUE64,
                                     DWORD);
typedef BOOL (WINAPI *PFNSYMFROMADDR)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
typedef BOOL (WINAPI *PFNSYMGETLINEFROMADDR64)(HANDLE, DWORD64, PDWORD, PIMAGEHLP_LINE64);
typedef BOOL (WINAPI *PFNMINIDUMPWRITEDUMP)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                            PMINIDUMP_EXCEPTION_INFORMATION,
                                            PMINIDUMP_USER_STREAM_INFORMATION,
                                            PMINIDUMP_CALLBACK_INFORMATION);

static PFNSYMINITIALIZE pfnSymInitialize = NULL;
static PFNSYMSETOPTIONS pfnSymSetOptions = NULL;
static PFNSYMREFRESHMODULELIST pfnSymRefreshModuleList = NULL;
static PFNSTACKWALK64 pfnStackWalk64 = NULL;
static PFNSTACKWALK2 pfnStackWalk2 = NULL;
static PFUNCTION_TABLE_ACCESS_ROUTINE64 pfnSymFunctionTableAccess64 = NULL;
static PGET_MODULE_BASE_ROUTINE64 pfnSymGetModuleBase64 = NULL;
static PFNSYMFROMADDR pfnSymFromAddr = NULL;
static PFNSYMGETLINEFROMADDR64 pfnSymGetLineFromAddr64 = NULL;
static PFNMINIDUMPWRITEDUMP pfnMiniDumpWriteDump = NULL;


/*
 * Maximum time to wait for the helper thread.  It might deadlock if the
 * faulting thread holds a lock it needs (e.g., the loader lock, the heap lock,
 * or the CRT's stderr lock).
 */
static const DWORD helperTimeout = 60 * 1000;

static const unsigned maxFrames = 64;


enum RequestKind {
    REQUEST_BACKTRACE,
    REQUEST_MINIDUMP,
};

static HANDLE hHelperThread = NULL;
static DWORD helperThreadId = 0;
static HANDLE hRequestEvent = NULL;
static HANDLE hReplyEvent = NULL;

/*
 * Single request slot, claimed by the faulting thread with an interlocked
 * operation.  It's never released after a timeout, as the helper thread might
 * still be using it.
 */
static volatile LONG requestBusy = 0;
static RequestKind requestKind;
static PEXCEPTION_POINTERS requestExceptionInfo;
static DWORD requestThreadId;

static volatile bool crashReportingDisabled = false;

static char minidumpDir[MAX_PATH] = "";
static LPTOP_LEVEL_EXCEPTION_FILTER prevUnhandledExceptionFilter = NULL;


/*
 * Append formatted text to a fixed size buffer, truncating if necessary.
 */
static void
appendf(char *buf, size_t size, size_t &len, const char *format, ...)
{
    if (len + 1 >= size) {
        return;
    }
    va_list ap;
    va_start(ap, format);
    int ret = vsnprintf(buf + len, size - len, format, ap);
    va_end(ap);
    if (ret < 0) {
        buf[len] = '\0';
    } else if ((size_t)ret >= size - len) {
        len = size - 1;
    } else {
        len += ret;
    }
}


static void
logRegisters(const CONTEXT *pContext)
{
#if defined(_M_ARM64) || defined(__aarch64__)
    for (unsigned i = 0; i < 28; i += 4) {
        log("apitrace:   x%-2u=%016" PRIx64 " x%-2u=%016" PRIx64 " x%-2u=%016" PRIx64 " x%-2u=%016" PRIx64 "\n",
            i + 0, (uint64_t)pContext->X[i + 0],
            i + 1, (uint64_t)pContext->X[i + 1],
            i + 2, (uint64_t)pContext->X[i + 2],
            i + 3, (uint64_t)pContext->X[i + 3]);
    }
    log("apitrace:   x28=%016" PRIx64 " fp =%016" PRIx64 " lr =%016" PRIx64 " sp =%016" PRIx64 "\n",
        (uint64_t)pContext->X[28], (uint64_t)pContext->Fp, (uint64_t)pContext->Lr, (uint64_t)pContext->Sp);
    log("apitrace:   pc =%016" PRIx64 " cpsr=%08lx\n",
        (uint64_t)pContext->Pc, (unsigned long)pContext->Cpsr);
#elif defined(_M_X64) || defined(__x86_64__)
    log("apitrace:   rax=%016" PRIx64 " rbx=%016" PRIx64 " rcx=%016" PRIx64 " rdx=%016" PRIx64 "\n",
        (uint64_t)pContext->Rax, (uint64_t)pContext->Rbx, (uint64_t)pContext->Rcx, (uint64_t)pContext->Rdx);
    log("apitrace:   rsi=%016" PRIx64 " rdi=%016" PRIx64 " rbp=%016" PRIx64 " rsp=%016" PRIx64 "\n",
        (uint64_t)pContext->Rsi, (uint64_t)pContext->Rdi, (uint64_t)pContext->Rbp, (uint64_t)pContext->Rsp);
    log("apitrace:   r8 =%016" PRIx64 " r9 =%016" PRIx64 " r10=%016" PRIx64 " r11=%016" PRIx64 "\n",
        (uint64_t)pContext->R8, (uint64_t)pContext->R9, (uint64_t)pContext->R10, (uint64_t)pContext->R11);
    log("apitrace:   r12=%016" PRIx64 " r13=%016" PRIx64 " r14=%016" PRIx64 " r15=%016" PRIx64 "\n",
        (uint64_t)pContext->R12, (uint64_t)pContext->R13, (uint64_t)pContext->R14, (uint64_t)pContext->R15);
    log("apitrace:   rip=%016" PRIx64 " efl=%08lx\n",
        (uint64_t)pContext->Rip, (unsigned long)pContext->EFlags);
#elif defined(_M_IX86) || defined(__i386__)
    log("apitrace:   eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx\n",
        (unsigned long)pContext->Eax, (unsigned long)pContext->Ebx,
        (unsigned long)pContext->Ecx, (unsigned long)pContext->Edx,
        (unsigned long)pContext->Esi, (unsigned long)pContext->Edi);
    log("apitrace:   eip=%08lx esp=%08lx ebp=%08lx efl=%08lx\n",
        (unsigned long)pContext->Eip, (unsigned long)pContext->Esp,
        (unsigned long)pContext->Ebp, (unsigned long)pContext->EFlags);
#else
    (void)pContext;
#endif
}


/*
 * Log one stack frame as
 *
 *   <pc>  <module>+0x<offset>  <function>+0x<displacement>  [<file> @ <line>]
 *
 * The module and offset are always printed, so the frame can be symbolized
 * afterwards against the matching PDB, even when no symbols are available
 * now.
 */
static void
logFrame(HANDLE hProcess, DWORD64 pc, bool isReturnAddress)
{
    char buf[2048];
    size_t len = 0;

    appendf(buf, sizeof buf, len, "apitrace:   %0*" PRIx64, (int)(sizeof(void *) * 2), (uint64_t)pc);

    HMODULE hModule = NULL;
    char szModule[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(ULONG_PTR)pc,
                           &hModule) &&
        hModule &&
        GetModuleFileNameA(hModule, szModule, sizeof szModule)) {
        const char *baseName = szModule;
        for (const char *p = szModule; *p; ++p) {
            if (*p == '\\' || *p == '/') {
                baseName = p + 1;
            }
        }
        appendf(buf, sizeof buf, len, "  %s+0x%" PRIx64,
                baseName, (uint64_t)(pc - (DWORD64)(ULONG_PTR)hModule));
    } else {
        appendf(buf, sizeof buf, len, "  ?");
    }

    /*
     * Look up return addresses one byte back, so that symbols and lines
     * correspond to the call instruction rather than whatever follows it.
     */
    DWORD64 lookupPc = isReturnAddress ? pc - 1 : pc;

    static union {
        SYMBOL_INFO info;
        char buf[sizeof(SYMBOL_INFO) + MAX_SYM_NAME];
    } symbol;
    memset(&symbol.info, 0, sizeof symbol.info);
    symbol.info.SizeOfStruct = sizeof symbol.info;
    symbol.info.MaxNameLen = MAX_SYM_NAME;
    DWORD64 displacement = 0;
    if (pfnSymFromAddr(hProcess, lookupPc, &displacement, &symbol.info)) {
        displacement += pc - lookupPc;
        appendf(buf, sizeof buf, len, "  %s+0x%" PRIx64, symbol.info.Name, (uint64_t)displacement);

        IMAGEHLP_LINE64 line;
        memset(&line, 0, sizeof line);
        line.SizeOfStruct = sizeof line;
        DWORD lineDisplacement = 0;
        if (pfnSymGetLineFromAddr64(hProcess, lookupPc, &lineDisplacement, &line)) {
            appendf(buf, sizeof buf, len, "  [%s @ %lu]", line.FileName, (unsigned long)line.LineNumber);
        }
    }

    log("%s\n", buf);
}


static BOOL __stdcall
getTargetAttributeValue(HANDLE hProcess, DWORD Attribute, DWORD64 AttributeData, DWORD64 *AttributeValue)
{
    (void)hProcess;
    (void)AttributeData;
    // We only walk our own process's stacks.
    if (Attribute == targetAttributePacMask) {
        *AttributeValue = targetAttributePacMaskLiveTarget;
        return TRUE;
    }
    return FALSE;
}


static void
logBacktrace(const CONTEXT *pContextRecord, DWORD threadId)
{
    HANDLE hProcess = GetCurrentProcess();

    HANDLE hThread = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, threadId);
    if (!hThread) {
        log("apitrace: warning: failed to open thread %lu (%lu)\n",
            (unsigned long)threadId, (unsigned long)GetLastError());
        return;
    }

    // StackWalk64 updates the context, so work on a copy.
    CONTEXT context = *pContextRecord;

    StackFrameEx frameEx;
    memset(&frameEx, 0, sizeof frameEx);
    frameEx.StackFrameSize = sizeof frameEx;
    STACKFRAME64 &frame = frameEx.frame;
    DWORD machine;
#if defined(_M_ARM64) || defined(__aarch64__)
    machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context.Pc;
    frame.AddrStack.Offset = context.Sp;
    frame.AddrFrame.Offset = context.Fp;
#elif defined(_M_X64) || defined(__x86_64__)
    machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrFrame.Offset = context.Rbp;
#elif defined(_M_IX86) || defined(__i386__)
    machine = IMAGE_FILE_MACHINE_I386;
    frame.AddrPC.Offset = context.Eip;
    frame.AddrStack.Offset = context.Esp;
    frame.AddrFrame.Offset = context.Ebp;
#else
#  error "Unsupported architecture"
#endif
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrStack.Mode = AddrModeFlat;
    frame.AddrFrame.Mode = AddrModeFlat;

    log("apitrace: backtrace:\n");

    DWORD64 prevPc = 0;
    DWORD64 prevSp = 0;
    for (unsigned i = 0; i < maxFrames; ++i) {
        BOOL ok;
        if (pfnStackWalk2) {
            // Don't report inline frames, as StackWalk64 doesn't.  StackWalk2
            // overwrites this, so set it every time, as otherwise it returns
            // inline frames after the first one, with the same PC and SP as
            // their parents, which the check below takes for the stack's end.
            frameEx.InlineFrameContext = inlineFrameContextIgnore;
            ok = pfnStackWalk2(machine, hProcess, hThread, &frameEx, &context,
                               NULL,
                               pfnSymFunctionTableAccess64,
                               pfnSymGetModuleBase64,
                               NULL,
                               getTargetAttributeValue,
                               0 /* SYM_STKWALK_DEFAULT */);
        } else {
            ok = pfnStackWalk64(machine, hProcess, hThread, &frame, &context,
                                NULL,
                                pfnSymFunctionTableAccess64,
                                pfnSymGetModuleBase64,
                                NULL);
        }
        if (!ok) {
            break;
        }

        DWORD64 pc = frame.AddrPC.Offset;
        if (pc == 0) {
            break;
        }
        if (i > 0 && pc == prevPc && frame.AddrStack.Offset == prevSp) {
            break;
        }
        // Callers' frames are never below their callees', so the stack is
        // corrupt, or the walk went astray.  They can be at the same address,
        // as ARM64 leaf functions don't touch the stack pointer.
        if (i > 0 && frame.AddrStack.Offset < prevSp) {
            break;
        }
        prevPc = pc;
        prevSp = frame.AddrStack.Offset;

        // Only the first frame is the faulting instruction; the remaining ones
        // are return addresses.
        logFrame(hProcess, pc, i > 0);
    }

    CloseHandle(hThread);
}


/*
 * Create a directory and any missing parents.  The path must be absolute.
 */
static bool
createDirectories(const char *path)
{
    char szDir[MAX_PATH];
    size_t len = strlen(path);
    if (len >= sizeof szDir) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return false;
    }
    memcpy(szDir, path, len + 1);

    // Create every parent, ignoring failures (e.g., for the drive or the UNC
    // share), and let the final CreateDirectoryA report errors.
    for (size_t i = 1; i < len; ++i) {
        if (szDir[i] == '\\' || szDir[i] == '/') {
            char c = szDir[i];
            szDir[i] = '\0';
            CreateDirectoryA(szDir, NULL);
            szDir[i] = c;
        }
    }

    return CreateDirectoryA(szDir, NULL) ||
           GetLastError() == ERROR_ALREADY_EXISTS;
}


static void
writeMinidump(PEXCEPTION_POINTERS pExceptionInfo, DWORD threadId)
{
    if (!createDirectories(minidumpDir)) {
        log("apitrace: warning: failed to create directory %s (%lu)\n",
            minidumpDir, (unsigned long)GetLastError());
        return;
    }

    char szPath[MAX_PATH + 32];
    snprintf(szPath, sizeof szPath, "%s\\%lu.dmp",
             minidumpDir, (unsigned long)GetCurrentProcessId());

    HANDLE hFile = CreateFileA(szPath, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        log("apitrace: warning: failed to create %s (%lu)\n",
            szPath, (unsigned long)GetLastError());
        return;
    }

    /*
     * Enough to see the stacks and the memory they point to, and do post-mortem
     * analysis with `.ecxr`, `kp`, `dv`, `db`, etc, without dumping the whole
     * address space (which is often in the GBs for retracing.)
     *
     * MiniDumpWithModuleHeaders is spelled out, as old MinGW headers don't
     * define it.
     */
    MINIDUMP_TYPE dumpType = (MINIDUMP_TYPE)(MiniDumpNormal |
                                             MiniDumpWithDataSegs |
                                             MiniDumpWithIndirectlyReferencedMemory |
                                             MiniDumpWithUnloadedModules |
                                             MiniDumpWithThreadInfo |
                                             0x00080000 /* MiniDumpWithModuleHeaders */);

    MINIDUMP_EXCEPTION_INFORMATION exceptionInformation;
    exceptionInformation.ThreadId = threadId;
    exceptionInformation.ExceptionPointers = pExceptionInfo;
    exceptionInformation.ClientPointers = FALSE;

    BOOL bRet = pfnMiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile,
                                     dumpType, &exceptionInformation, NULL, NULL);
    DWORD dwError = GetLastError();

    CloseHandle(hFile);

    if (bRet) {
        log("apitrace: info: minidump written to %s\n", szPath);
    } else {
        log("apitrace: warning: failed to write minidump to %s (0x%08lx)\n",
            szPath, (unsigned long)dwError);
        DeleteFileA(szPath);
    }
}


static DWORD WINAPI
helperThreadProc(LPVOID lpParameter)
{
    HANDLE hReadyEvent = (HANDLE)lpParameter;

    HANDLE hProcess = GetCurrentProcess();

    pfnSymSetOptions(SYMOPT_LOAD_LINES |
                     SYMOPT_UNDNAME |
                     SYMOPT_DEFERRED_LOADS |
                     SYMOPT_FAIL_CRITICAL_ERRORS |
                     SYMOPT_NO_PROMPTS);

    // Use DbgHelp's default symbol search path, which includes the current
    // directory, _NT_SYMBOL_PATH, and _NT_ALTERNATE_SYMBOL_PATH, besides the
    // PDB path embedded in the module -- but not the module's directory.
    BOOL bSymInitialized = pfnSymInitialize(hProcess, NULL, TRUE);
    if (!bSymInitialized) {
        log("apitrace: warning: SymInitialize failed (%lu)\n", (unsigned long)GetLastError());
    }

    SetEvent(hReadyEvent);

    while (true) {
        WaitForSingleObject(hRequestEvent, INFINITE);

        switch (requestKind) {
        case REQUEST_BACKTRACE:
            logRegisters(requestExceptionInfo->ContextRecord);
            if (bSymInitialized) {
                // Pick up modules loaded since initialization (e.g., drivers).
                if (pfnSymRefreshModuleList) {
                    pfnSymRefreshModuleList(hProcess);
                }
                logBacktrace(requestExceptionInfo->ContextRecord, requestThreadId);
            }
            break;
        case REQUEST_MINIDUMP:
            writeMinidump(requestExceptionInfo, requestThreadId);
            break;
        }

        SetEvent(hReplyEvent);
    }

    return 0;
}


/*
 * Have the helper thread service a request about the current thread's
 * exception, and wait for it.
 */
static void
sendRequest(RequestKind kind, PEXCEPTION_POINTERS pExceptionInfo)
{
    if (!hHelperThread || crashReportingDisabled) {
        return;
    }

    // The helper thread is gone once the process is exiting.
    if (WaitForSingleObject(hHelperThread, 0) != WAIT_TIMEOUT) {
        return;
    }

    // An exception in the helper thread itself can't be serviced.
    if (GetCurrentThreadId() == helperThreadId) {
        return;
    }

    if (InterlockedCompareExchange(&requestBusy, 1, 0) != 0) {
        log("apitrace: warning: crash report already in progress\n");
        return;
    }

    requestKind = kind;
    requestExceptionInfo = pExceptionInfo;
    requestThreadId = GetCurrentThreadId();

    SetEvent(hRequestEvent);

    if (WaitForSingleObject(hReplyEvent, helperTimeout) != WAIT_OBJECT_0) {
        // Leave requestBusy set, as the helper thread might still be busy.
        log("apitrace: warning: timed out waiting for crash report\n");
        return;
    }

    InterlockedExchange(&requestBusy, 0);
}


void
logExceptionBacktrace(PEXCEPTION_POINTERS pExceptionInfo)
{
    sendRequest(REQUEST_BACKTRACE, pExceptionInfo);
}


static LONG WINAPI
unhandledExceptionFilter(PEXCEPTION_POINTERS pExceptionInfo)
{
    sendRequest(REQUEST_MINIDUMP, pExceptionInfo);

    if (prevUnhandledExceptionFilter) {
        return prevUnhandledExceptionFilter(pExceptionInfo);
    }

    return EXCEPTION_CONTINUE_SEARCH;
}


void
enableCrashReporting(const char *dir)
{
    if (hHelperThread) {
        return;
    }

    HMODULE hDbgHelp = LoadLibraryExA("dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hDbgHelp) {
        // LOAD_LIBRARY_SEARCH_SYSTEM32 is not supported on unpatched Windows 7
        hDbgHelp = LoadLibraryA("dbghelp.dll");
    }
    if (!hDbgHelp) {
        log("apitrace: warning: failed to load dbghelp.dll (%lu)\n", (unsigned long)GetLastError());
        return;
    }

    pfnSymInitialize = (PFNSYMINITIALIZE)GetProcAddress(hDbgHelp, "SymInitialize");
    pfnSymSetOptions = (PFNSYMSETOPTIONS)GetProcAddress(hDbgHelp, "SymSetOptions");
    pfnSymRefreshModuleList = (PFNSYMREFRESHMODULELIST)GetProcAddress(hDbgHelp, "SymRefreshModuleList");
    pfnStackWalk64 = (PFNSTACKWALK64)GetProcAddress(hDbgHelp, "StackWalk64");
#if defined(_M_ARM64) || defined(__aarch64__)
    // Optional, only in recent DbgHelp versions.  Other architectures have no
    // pointer authentication to strip, so StackWalk64 does for them.
    pfnStackWalk2 = (PFNSTACKWALK2)GetProcAddress(hDbgHelp, "StackWalk2");
#endif
    pfnSymFunctionTableAccess64 = (PFUNCTION_TABLE_ACCESS_ROUTINE64)GetProcAddress(hDbgHelp, "SymFunctionTableAccess64");
    pfnSymGetModuleBase64 = (PGET_MODULE_BASE_ROUTINE64)GetProcAddress(hDbgHelp, "SymGetModuleBase64");
    pfnSymFromAddr = (PFNSYMFROMADDR)GetProcAddress(hDbgHelp, "SymFromAddr");
    pfnSymGetLineFromAddr64 = (PFNSYMGETLINEFROMADDR64)GetProcAddress(hDbgHelp, "SymGetLineFromAddr64");
    pfnMiniDumpWriteDump = (PFNMINIDUMPWRITEDUMP)GetProcAddress(hDbgHelp, "MiniDumpWriteDump");
    if (!pfnSymInitialize ||
        !pfnSymSetOptions ||
        !pfnStackWalk64 ||
        !pfnSymFunctionTableAccess64 ||
        !pfnSymGetModuleBase64 ||
        !pfnSymFromAddr ||
        !pfnSymGetLineFromAddr64 ||
        !pfnMiniDumpWriteDump) {
        log("apitrace: warning: dbghelp.dll is missing required functions\n");
        return;
    }

    if (dir) {
        DWORD dwRet = GetFullPathNameA(dir, sizeof minidumpDir, minidumpDir, NULL);
        if (dwRet == 0 || dwRet >= sizeof minidumpDir) {
            log("apitrace: warning: invalid minidump directory %s\n", dir);
            minidumpDir[0] = '\0';
        }
    }

    hRequestEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    hReplyEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!hRequestEvent || !hReplyEvent) {
        log("apitrace: warning: failed to create events (%lu)\n", (unsigned long)GetLastError());
        return;
    }

    HANDLE hReadyEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!hReadyEvent) {
        log("apitrace: warning: failed to create events (%lu)\n", (unsigned long)GetLastError());
        return;
    }

    hHelperThread = CreateThread(NULL, 0, helperThreadProc, hReadyEvent, 0, &helperThreadId);
    if (!hHelperThread) {
        log("apitrace: warning: failed to create crash report thread (%lu)\n", (unsigned long)GetLastError());
        CloseHandle(hReadyEvent);
        return;
    }

    /*
     * Wait for the helper thread to initialize DbgHelp, so that it's idle
     * by the time the process exits.  Otherwise, with short runs, it might
     * still be initializing (and logging) while exit() tears down the C
     * runtime, and crash when writing to stderr.
     */
    if (WaitForSingleObject(hReadyEvent, helperTimeout) == WAIT_OBJECT_0) {
        CloseHandle(hReadyEvent);
    } else {
        // Leak the event, as the helper thread might still signal it.
        log("apitrace: warning: timed out waiting for crash report thread\n");
    }

    if (minidumpDir[0]) {
        prevUnhandledExceptionFilter = SetUnhandledExceptionFilter(unhandledExceptionFilter);
    }

    /*
     * Reserve stack for the exception handlers on stack overflows, otherwise
     * they only get what's left of the guard page, and overflow the stack
     * again before anything gets logged.  This only covers the calling thread,
     * which is the one doing most of the retracing.
     */
    ULONG stackSizeInBytes = 64 * 1024;
    if (!SetThreadStackGuarantee(&stackSizeInBytes)) {
        log("apitrace: warning: SetThreadStackGuarantee failed (%lu)\n", (unsigned long)GetLastError());
    }
}


void
disableCrashReporting(void)
{
    if (!hHelperThread || crashReportingDisabled) {
        return;
    }

    crashReportingDisabled = true;

    if (minidumpDir[0]) {
        // Restore the previous filter, unless somebody replaced ours since.
        LPTOP_LEVEL_EXCEPTION_FILTER pCurrentFilter = SetUnhandledExceptionFilter(prevUnhandledExceptionFilter);
        if (pCurrentFilter != unhandledExceptionFilter) {
            SetUnhandledExceptionFilter(pCurrentFilter);
        }
    }

    // Leave the helper thread waiting, as it will die with the process.
}


} /* namespace os */

#endif  // defined(_WIN32)
