/**************************************************************************
 *
 * Copyright 2011-2012 Jose Fonseca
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
 * Code for the DLL that will be injected in the target process.
 *
 * The injected DLL will manipulate the import tables to hook the
 * modules/functions of interest.
 *
 * See also:
 * - http://www.codeproject.com/KB/system/api_spying_hack.aspx
 * - http://www.codeproject.com/KB/threads/APIHooking.aspx
 * - http://msdn.microsoft.com/en-us/magazine/cc301808.aspx
 */


#include <stdlib.h>
#include <string.h>

#include <windows.h>


static void
#if defined(__MINGW32__)
    __attribute__ ((format (__MINGW_PRINTF_FORMAT, 1, 2)))
#elif  defined(__GNUC__)
    __attribute__ ((format (printf, 1, 2)))
#endif
debugPrintf(const char *format, ...);


static void
logLastError(const char *szMsg)
{
    DWORD dwLastError = GetLastError();

    // http://msdn.microsoft.com/en-gb/library/windows/desktop/ms680582.aspx
    LPSTR lpErrorMsg = NULL;
    DWORD cbWritten;
    cbWritten = FormatMessage(
        FORMAT_MESSAGE_ALLOCATE_BUFFER |
        FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL,
        dwLastError,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        (LPSTR) &lpErrorMsg,
        0, NULL);

    if (cbWritten) {
        debugPrintf("inject: error: %s: %s", szMsg, lpErrorMsg);
    } else {
        debugPrintf("inject: error: %s: %lu\n", szMsg, dwLastError);
    }

    LocalFree(lpErrorMsg);
}


static inline const char *
getSeparator(const char *szFilename) {
    const char *p, *q;
    p = NULL;
    q = szFilename;
    char c;
    do  {
        c = *q++;
        if (c == '\\' || c == '/' || c == ':') {
            p = q;
        }
    } while (c);
    return p;
}


static inline const char *
getBaseName(const char *szFilename) {
    const char *pSeparator = getSeparator(szFilename);
    if (!pSeparator) {
        return szFilename;
    }
    return pSeparator;
}


static inline void
getDirName(char *szFilename) {
    char *pSeparator = const_cast<char *>(getSeparator(szFilename));
    if (pSeparator) {
        *pSeparator = '\0';
    }
}


static inline void
getModuleName(char *szModuleName, size_t n, const char *szFilename) {
    char *p = szModuleName;
    const char *q = getBaseName(szFilename);
    char c;
    while (--n) {
        c = *q++;
        if (c == '.' || c == '\0') {
            break;
        }
        *p++ = c;
    };
    *p++ = '\0';
}


/*
 * Settings for a process, passed to the injectee through shared memory.
 *
 * Each process has its own, named after its ID, so that several can be traced
 * at the same time.  This works for both new and running processes, and doesn't
 * depend on the environment, which applications can replace when they create
 * child processes.
 */
struct SharedMem
{
    // Process that the injector created or attached to, i.e., the process
    // itself, or an ancestor of it.
    DWORD dwRootProcessId;

    // Whether any function was replaced, in the root process or its
    // descendants.  Only used in the shared memory of the root process.
    BOOL bReplaced;

    int nVerbosity;

    char szDllName[4096 - 2 * sizeof(DWORD) - sizeof(int)];
};


static inline void
getSharedMemName(char *szName, size_t n, DWORD dwProcessId)
{
    _snprintf(szName, n, "apitrace-inject-%lu", dwProcessId);
    szName[n - 1] = '\0';
}


/*
 * Create the shared memory for a process, before injecting into it.
 *
 * It lasts while there are handles to it, or views of it.
 */
static SharedMem *
createSharedMem(DWORD dwProcessId, DWORD dwRootProcessId, const char *szDllName, int nVerbosity, HANDLE *phFileMapping)
{
    // Use a NULL DACL to enable the shared memory being accessed by any process
    // we attach to, or that is created with different privileges.
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof sa);
    sa.nLength = sizeof sa;
    if (InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
        SetSecurityDescriptorDacl(&sd, TRUE, NULL, FALSE)) {
        sa.lpSecurityDescriptor = &sd;
    }

    char szName[64];
    getSharedMemName(szName, sizeof szName, dwProcessId);

    HANDLE hFileMapping = CreateFileMappingA(
        INVALID_HANDLE_VALUE,   // system paging file
        &sa,                    // lpAttributes
        PAGE_READWRITE,         // read/write access
        0,                      // dwMaximumSizeHigh
        sizeof(SharedMem),      // dwMaximumSizeLow
        szName);                // name of map object
    if (!hFileMapping) {
        logLastError("failed to create file mapping");
        return NULL;
    }

    SharedMem *pSharedMem = (SharedMem *)MapViewOfFile(hFileMapping, FILE_MAP_WRITE, 0, 0, sizeof *pSharedMem);
    if (!pSharedMem) {
        logLastError("failed to map view");
        CloseHandle(hFileMapping);
        return NULL;
    }

    // It might already exist, if the process ID was reused, or if it was
    // injected into before.
    pSharedMem->dwRootProcessId = dwRootProcessId;
    pSharedMem->bReplaced = FALSE;
    pSharedMem->nVerbosity = nVerbosity;
    lstrcpynA(pSharedMem->szDllName, szDllName, sizeof pSharedMem->szDllName);

    *phFileMapping = hFileMapping;
    return pSharedMem;
}


static inline void
closeSharedMem(SharedMem *pSharedMem, HANDLE hFileMapping)
{
    UnmapViewOfFile(pSharedMem);
    CloseHandle(hFileMapping);
}


/*
 * Open the shared memory of a process, from inside the target process.
 */
static inline SharedMem *
openSharedMem(DWORD dwProcessId, DWORD dwDesiredAccess)
{
    char szName[64];
    getSharedMemName(szName, sizeof szName, dwProcessId);

    HANDLE hFileMapping = OpenFileMappingA(dwDesiredAccess, FALSE, szName);
    if (!hFileMapping) {
        return NULL;
    }

    SharedMem *pSharedMem = (SharedMem *)MapViewOfFile(hFileMapping, dwDesiredAccess, 0, 0, sizeof *pSharedMem);

    // The view keeps it alive
    CloseHandle(hFileMapping);

    return pSharedMem;
}


/*
 * Settings of the injectee, which are passed on to child processes.
 */
struct Settings
{
    char szDllName[MAX_PATH];
    int nVerbosity;
    DWORD dwRootProcessId;

    // Shared memory of the root process.  NULL if inaccessible, e.g., when the
    // injector has already finished.
    SharedMem *pRootSharedMem;
};


/*
 * Get the settings, from inside the target process.
 *
 * The injector passes them through shared memory, whereas the preloader passes
 * the wrapper DLL's path and the verbosity through the INJECT_DLL and
 * INJECT_VERBOSITY environment variables.
 */
static inline BOOL
getSettings(Settings *pSettings)
{
    SharedMem *pSharedMem = openSharedMem(GetCurrentProcessId(), FILE_MAP_READ);
    if (pSharedMem) {
        BOOL bRet = lstrlenA(pSharedMem->szDllName) < (int)sizeof pSettings->szDllName;
        if (bRet) {
            lstrcpynA(pSettings->szDllName, pSharedMem->szDllName, sizeof pSettings->szDllName);
            pSettings->nVerbosity = pSharedMem->nVerbosity;
            pSettings->dwRootProcessId = pSharedMem->dwRootProcessId;
            pSettings->pRootSharedMem = openSharedMem(pSettings->dwRootProcessId, FILE_MAP_WRITE);
        } else {
            debugPrintf("inject: error: DLL path too long\n");
        }
        UnmapViewOfFile(pSharedMem);
        return bRet;
    }

    // Not getenv(), as the C runtime might have copied the environment before
    DWORD dwRet = GetEnvironmentVariableA("INJECT_DLL", pSettings->szDllName, sizeof pSettings->szDllName);
    if (!dwRet) {
        debugPrintf("inject: error: failed to open shared memory\n");
        return FALSE;
    }
    if (dwRet >= sizeof pSettings->szDllName) {
        debugPrintf("inject: error: INJECT_DLL too long\n");
        return FALSE;
    }

    char szVerbosity[16];
    dwRet = GetEnvironmentVariableA("INJECT_VERBOSITY", szVerbosity, sizeof szVerbosity);
    pSettings->nVerbosity = dwRet && dwRet < sizeof szVerbosity ? atoi(szVerbosity) : 0;
    pSettings->dwRootProcessId = GetCurrentProcessId();
    pSettings->pRootSharedMem = NULL;
    return TRUE;
}


/*
 * XXX: Mixed architecture don't quite work.  See also
 * http://www.corsix.org/content/dll-injection-and-wow64
 */
static BOOL
isDifferentArch(HANDLE hProcess)
{
    typedef BOOL (WINAPI *PFNISWOW64PROCESS)(HANDLE, PBOOL);
    PFNISWOW64PROCESS pfnIsWow64Process;
    pfnIsWow64Process = (PFNISWOW64PROCESS)
        GetProcAddress(GetModuleHandleA("kernel32"), "IsWow64Process");
    if (!pfnIsWow64Process) {
        return FALSE;
    }

    // NOTE: IsWow64Process will return false on 32-bits Windows
    BOOL isThisWow64;
    BOOL isOtherWow64;
    if (!pfnIsWow64Process(GetCurrentProcess(), &isThisWow64) ||
        !pfnIsWow64Process(hProcess, &isOtherWow64)) {
        logLastError("IsWow64Process failed");
        return FALSE;
    }

    return bool(isThisWow64) != bool(isOtherWow64);
}


static BOOL
injectDll(HANDLE hProcess, const char *szDllPath)
{
    BOOL bRet = FALSE;
    PTHREAD_START_ROUTINE lpStartAddress;
    HANDLE hThread;
    DWORD hModule;

    // Allocate memory in the target process to hold the DLL name
    size_t szDllPathLength = strlen(szDllPath) + 1;
    void *lpMemory = VirtualAllocEx(hProcess, NULL, szDllPathLength, MEM_COMMIT, PAGE_READWRITE);
    if (!lpMemory) {
        logLastError("failed to allocate memory in the process");
        goto no_memory;
    }

    // Copy DLL name into the target process
    if (!WriteProcessMemory(hProcess, lpMemory, szDllPath, szDllPathLength, NULL)) {
        logLastError("failed to write into process memory");
        goto no_thread;
    }

    /*
     * Get LoadLibraryA address from kernel32.dll.  It's the same for all the
     * process (XXX: but only within the same architecture).
     */
    lpStartAddress =
        (PTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleA("KERNEL32"), "LoadLibraryA");

    // Create remote thread in another process
    hThread = CreateRemoteThread(hProcess, NULL, 0, lpStartAddress, lpMemory, 0, NULL);
    if (!hThread) {
        logLastError("failed to create remote thread");
        goto no_thread;
    }

    // Wait for it to finish
    WaitForSingleObject(hThread, INFINITE);

    GetExitCodeThread(hThread, &hModule);
    if (!hModule) {
        debugPrintf("inject: error: failed to load %s into the remote process %lu\n",
                    szDllPath, GetProcessId(hProcess));
    } else {
        bRet = TRUE;
    }

    CloseHandle(hThread);
no_thread:
    VirtualFreeEx(hProcess, lpMemory, 0, MEM_RELEASE);
no_memory:
    return bRet;
}


/*
 * Inject the injectee into a child process, from inside the parent process.
 */
static inline BOOL
injectChild(const PROCESS_INFORMATION *pProcessInformation, const char *szDllPath, const Settings *pSettings)
{
    HANDLE hFileMapping;
    SharedMem *pSharedMem = createSharedMem(pProcessInformation->dwProcessId,
                                            pSettings->dwRootProcessId,
                                            pSettings->szDllName,
                                            pSettings->nVerbosity,
                                            &hFileMapping);
    if (!pSharedMem) {
        return FALSE;
    }

    // The injectee has read the settings by the time this returns
    BOOL bRet = injectDll(pProcessInformation->hProcess, szDllPath);

    closeSharedMem(pSharedMem, hFileMapping);

    return bRet;
}
