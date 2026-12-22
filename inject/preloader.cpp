/**************************************************************************
 *
 * Copyright 2026 Jose Fonseca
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
 * Load a program into this very process, along with an injectee DLL, and run
 * it, for when injecting into another process (see injector.cpp) isn't
 * possible, such as with WINE under qemu.
 *
 *   preloader <injectee.dll> <wrapper.dll> <program> [args] ...
 *
 * The system's loader maps the program, so that it's listed among the process'
 * modules, but it treats it like a DLL loaded for its resources.  So here we do
 * the rest: apply relocations, bind imports, set up static TLS, and make the
 * program pass for the process' main module.
 *
 * This must not import any C runtime DLL, as these parse the command line when
 * loaded, which must happen after we strip our own arguments from it.  So there
 * is no C runtime at all: no static constructors, nor large stack frames.
 *
 * Limitations: the program's manifest is ignored, its TLS callbacks aren't
 * called for new threads, and .NET programs aren't supported.
 */


#include <stddef.h>

#include <windows.h>


#define MAX_PATH_LENGTH 32768
#define MAX_SECTIONS 96         // Windows' own limit
#define MAX_TLS_SIZE 4096


/*
 * Offsets into undocumented, yet stable, structures.
 */
#ifdef _WIN64
#  define TEB_TLS_POINTER           0x58
#  define TEB_PEB                   0x60
#  define PEB_IMAGE_BASE_ADDRESS    0x10
#  define PEB_PROCESS_PARAMETERS    0x20
#  define PARAMS_IMAGE_PATH_NAME    0x60
#  define PARAMS_COMMAND_LINE       0x70
#else
#  define TEB_TLS_POINTER           0x2c
#  define TEB_PEB                   0x30
#  define PEB_IMAGE_BASE_ADDRESS    0x08
#  define PEB_PROCESS_PARAMETERS    0x10
#  define PARAMS_IMAGE_PATH_NAME    0x38
#  define PARAMS_COMMAND_LINE       0x40
#endif

struct UnicodeString {
    USHORT Length;
    USHORT MaximumLength;
    WCHAR *Buffer;
};

template< class T >
static inline T *
offsetPtr(void *base, size_t offset)
{
    return reinterpret_cast<T *>(static_cast<BYTE *>(base) + offset);
}


/*
 * Our static TLS, reserved for the program.
 *
 * The loader initializes every new thread's block from the template, so
 * replacing its contents with the program's template is all it takes to
 * support threads.
 */

static ULONG g_TlsIndex = 0;
alignas(16) static BYTE g_TlsTemplate[MAX_TLS_SIZE] = { 1 };
static PIMAGE_TLS_CALLBACK g_TlsCallbacks[1] = { nullptr };

// IMAGE_TLS_DIRECTORY, but with pointers, so it's initialized statically
struct TlsDirectory {
    const void *StartAddressOfRawData;
    const void *EndAddressOfRawData;
    ULONG *AddressOfIndex;
    PIMAGE_TLS_CALLBACK *AddressOfCallBacks;
    DWORD SizeOfZeroFill;
    DWORD Characteristics;
};
static_assert(sizeof(TlsDirectory) == sizeof(IMAGE_TLS_DIRECTORY), "unexpected size");

// The linker points the TLS data directory to the symbol of this name
extern "C" {
extern const TlsDirectory _tls_used;
}
#ifdef __GNUC__
__attribute__ ((used))
#endif
const TlsDirectory _tls_used = {
    g_TlsTemplate,
    g_TlsTemplate + MAX_TLS_SIZE,
    &g_TlsIndex,
    g_TlsCallbacks,
    0,
    0
};


static void
print(const char *s)
{
    DWORD length = lstrlenA(s);
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), s, length, &written, nullptr);
}


static void
print(const WCHAR *s)
{
    static char buf[MAX_PATH_LENGTH];
    if (WideCharToMultiByte(CP_ACP, 0, s, -1, buf, sizeof buf, nullptr, nullptr)) {
        print(buf);
    }
}


template< class T >
[[noreturn]] static void
fail(const char *message, const T *subject)
{
    print("preloader: error: ");
    print(message);
    print(subject);
    print("\n");
    ExitProcess(1);
}


template< class T >
[[noreturn]] static void
failLastError(const char *message, const T *subject)
{
    DWORD dwLastError = GetLastError();
    static char reason[512];
    if (!FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                        nullptr, dwLastError, 0, reason, sizeof reason, nullptr)) {
        lstrcpyA(reason, "unknown error\n");
    }
    print("preloader: error: ");
    print(message);
    print(subject);
    print(": ");
    print(reason);
    ExitProcess(1);
}


/*
 * Extract an argument from the command line, if arg is not null, and return
 * the start of the following one.
 *
 * See https://learn.microsoft.com/en-us/cpp/c-language/parsing-c-command-line-arguments
 */
static WCHAR *
parseArg(WCHAR *p, WCHAR *arg)
{
    bool quoted = false;
    size_t length = 0;
    while (*p && (quoted || (*p != L' ' && *p != L'\t'))) {
        size_t backslashes = 0;
        while (*p == L'\\') {
            ++backslashes;
            ++p;
        }
        bool literal = false;
        if (*p == L'"') {
            literal = backslashes & 1;
            backslashes /= 2;
        }
        if (arg && length + backslashes + 2 > MAX_PATH_LENGTH) {
            fail("argument too long", "");
        }
        while (backslashes--) {
            if (arg) {
                arg[length] = L'\\';
            }
            ++length;
        }
        if (*p == L'"' && !literal) {
            quoted = !quoted;
            ++p;
        } else if (*p && (literal || quoted || (*p != L' ' && *p != L'\t'))) {
            if (arg) {
                arg[length] = *p;
            }
            ++length;
            ++p;
        }
    }
    if (arg) {
        arg[length] = 0;
    }
    while (*p == L' ' || *p == L'\t') {
        ++p;
    }
    return p;
}


/*
 * Strip our own arguments from the command line, in place, as
 * GetCommandLineA/W return pointers to these buffers.
 */
static void
replaceCommandLine(void *pParams, const WCHAR *newCommandLine)
{
    char *commandLineA = GetCommandLineA();
    WCHAR *commandLineW = GetCommandLineW();

    int sizeA = lstrlenA(commandLineA) + 1;
    if (!WideCharToMultiByte(CP_ACP, 0, newCommandLine, -1, commandLineA, sizeA, nullptr, nullptr)) {
        failLastError("failed to convert command line", "");
    }

    // The new command line is the tail of the old one, so copy forwards
    size_t length = 0;
    while ((commandLineW[length] = newCommandLine[length])) {
        ++length;
    }

    UnicodeString *pCommandLine = offsetPtr<UnicodeString>(pParams, PARAMS_COMMAND_LINE);
    if (pCommandLine->Buffer != commandLineW) {
        for (size_t i = 0; i <= length; ++i) {
            pCommandLine->Buffer[i] = commandLineW[i];
        }
    }
    pCommandLine->Length = static_cast<USHORT>(length * sizeof(WCHAR));
}


class Image {
public:
    Image(HMODULE hModule, const WCHAR *path) :
        base(reinterpret_cast<BYTE *>(hModule)),
        path(path)
    {
        PIMAGE_DOS_HEADER pDosHeader = rva<IMAGE_DOS_HEADER>(0);
        pNtHeaders = rva<IMAGE_NT_HEADERS>(pDosHeader->e_lfanew);
    }

    void check(void);
    void unprotect(void);
    void relocate(void);
    void bindImports(void);
    void protect(void);
    void setupTls(void);

    DWORD
    run(void)
    {
        typedef DWORD (__cdecl *PFNENTRY)(void);
        PFNENTRY pfnEntry = reinterpret_cast<PFNENTRY>(base + pNtHeaders->OptionalHeader.AddressOfEntryPoint);
        return pfnEntry();
    }

private:
    BYTE *base;
    const WCHAR *path;
    PIMAGE_NT_HEADERS pNtHeaders;

    static DWORD oldProtect[MAX_SECTIONS];

    template< class T >
    T *
    rva(size_t offset) const {
        return reinterpret_cast<T *>(base + offset);
    }

    // Return a data directory, or null if absent
    template< class T >
    T *
    directory(unsigned index, DWORD *pSize = nullptr) const {
        const IMAGE_OPTIONAL_HEADER & header = pNtHeaders->OptionalHeader;
        if (index >= header.NumberOfRvaAndSizes ||
            !header.DataDirectory[index].VirtualAddress ||
            !header.DataDirectory[index].Size) {
            return nullptr;
        }
        if (pSize) {
            *pSize = header.DataDirectory[index].Size;
        }
        return rva<T>(header.DataDirectory[index].VirtualAddress);
    }

    void changeProtection(bool restore);
};

DWORD Image::oldProtect[MAX_SECTIONS];


void
Image::check(void)
{
    if (pNtHeaders->FileHeader.Characteristics & IMAGE_FILE_DLL) {
        fail("not a program: ", path);
    }
    if (directory<void>(IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR)) {
        fail(".NET programs are not supported: ", path);
    }
    if (!pNtHeaders->OptionalHeader.AddressOfEntryPoint) {
        fail("no entry point: ", path);
    }
    if (pNtHeaders->FileHeader.NumberOfSections > MAX_SECTIONS) {
        fail("too many sections: ", path);
    }
}


void
Image::changeProtection(bool restore)
{
    PIMAGE_SECTION_HEADER pSection = IMAGE_FIRST_SECTION(pNtHeaders);
    for (unsigned i = 0; i < pNtHeaders->FileHeader.NumberOfSections; ++i, ++pSection) {
        DWORD size = pSection->Misc.VirtualSize;
        if (!size) {
            size = pSection->SizeOfRawData;
        }
        if (!size) {
            continue;
        }
        DWORD dummy;
        if (!VirtualProtect(rva<void>(pSection->VirtualAddress), size,
                            restore ? oldProtect[i] : PAGE_READWRITE,
                            restore ? &dummy : &oldProtect[i])) {
            failLastError("failed to change memory protection of ", path);
        }
    }
}


void
Image::unprotect(void)
{
    changeProtection(false);
}


void
Image::protect(void)
{
    changeProtection(true);
    FlushInstructionCache(GetCurrentProcess(), base, pNtHeaders->OptionalHeader.SizeOfImage);
}


void
Image::relocate(void)
{
    // The system updates ImageBase when it relocates the image itself
    UINT_PTR delta = reinterpret_cast<UINT_PTR>(base) - static_cast<UINT_PTR>(pNtHeaders->OptionalHeader.ImageBase);
    if (!delta) {
        return;
    }

    DWORD size = 0;
    BYTE *pBlock = directory<BYTE>(IMAGE_DIRECTORY_ENTRY_BASERELOC, &size);
    if (!pBlock || (pNtHeaders->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED)) {
        fail("address already in use, and no relocations: ", path);
    }

    BYTE *pEnd = pBlock + size;
    while (pBlock + sizeof(IMAGE_BASE_RELOCATION) <= pEnd) {
        PIMAGE_BASE_RELOCATION pHeader = reinterpret_cast<PIMAGE_BASE_RELOCATION>(pBlock);
        if (pHeader->SizeOfBlock < sizeof *pHeader) {
            break;
        }
        const WORD *pEntry = reinterpret_cast<const WORD *>(pHeader + 1);
        size_t count = (pHeader->SizeOfBlock - sizeof *pHeader) / sizeof *pEntry;
        for (size_t i = 0; i < count; ++i) {
            BYTE *pAddress = rva<BYTE>(pHeader->VirtualAddress + (pEntry[i] & 0xfff));
            switch (pEntry[i] >> 12) {
            case IMAGE_REL_BASED_ABSOLUTE:
                break;
#ifdef _WIN64
            case IMAGE_REL_BASED_DIR64:
                *reinterpret_cast<UNALIGNED ULONG_PTR *>(pAddress) += delta;
                break;
#else
            case IMAGE_REL_BASED_HIGHLOW:
                *reinterpret_cast<UNALIGNED ULONG_PTR *>(pAddress) += delta;
                break;
#endif
            default:
                fail("unsupported relocation: ", path);
            }
        }
        pBlock += pHeader->SizeOfBlock;
    }
}


void
Image::bindImports(void)
{
    PIMAGE_IMPORT_DESCRIPTOR pDescriptor = directory<IMAGE_IMPORT_DESCRIPTOR>(IMAGE_DIRECTORY_ENTRY_IMPORT);
    if (!pDescriptor) {
        return;
    }

    for (; pDescriptor->Name && pDescriptor->FirstThunk; ++pDescriptor) {
        const char *szDll = rva<const char>(pDescriptor->Name);
        HMODULE hDll = LoadLibraryA(szDll);
        if (!hDll) {
            failLastError("failed to load ", szDll);
        }

        PIMAGE_THUNK_DATA pAddress = rva<IMAGE_THUNK_DATA>(pDescriptor->FirstThunk);
        PIMAGE_THUNK_DATA pName = pDescriptor->OriginalFirstThunk
                                ? rva<IMAGE_THUNK_DATA>(pDescriptor->OriginalFirstThunk)
                                : pAddress;
        for (; pName->u1.AddressOfData; ++pName, ++pAddress) {
            const char *szFunction;
            if (IMAGE_SNAP_BY_ORDINAL(pName->u1.Ordinal)) {
                szFunction = reinterpret_cast<const char *>(static_cast<UINT_PTR>(IMAGE_ORDINAL(pName->u1.Ordinal)));
            } else {
                szFunction = rva<IMAGE_IMPORT_BY_NAME>(pName->u1.AddressOfData)->Name;
            }
            FARPROC pfnFunction = GetProcAddress(hDll, szFunction);
            if (!pfnFunction) {
                print("preloader: error: ");
                print(szDll);
                print(" has no ");
                print(IMAGE_SNAP_BY_ORDINAL(pName->u1.Ordinal) ? "such ordinal" : szFunction);
                print("\n");
                ExitProcess(1);
            }
            pAddress->u1.Function = reinterpret_cast<UINT_PTR>(pfnFunction);
        }
    }
}


void
Image::setupTls(void)
{
    PIMAGE_TLS_DIRECTORY pTls = directory<IMAGE_TLS_DIRECTORY>(IMAGE_DIRECTORY_ENTRY_TLS);
    if (!pTls) {
        return;
    }

    const BYTE *pData = reinterpret_cast<const BYTE *>(static_cast<UINT_PTR>(pTls->StartAddressOfRawData));
    size_t size = static_cast<size_t>(pTls->EndAddressOfRawData - pTls->StartAddressOfRawData);
    if (size > MAX_TLS_SIZE || pTls->SizeOfZeroFill > MAX_TLS_SIZE - size) {
        fail("too much thread local storage: ", path);
    }

    void **ppBlocks = *offsetPtr<void **>(NtCurrentTeb(), TEB_TLS_POINTER);
    BYTE *pBlock = static_cast<BYTE *>(ppBlocks[g_TlsIndex]);
    for (size_t i = 0; i < MAX_TLS_SIZE; ++i) {
        g_TlsTemplate[i] = pBlock[i] = i < size ? pData[i] : 0;
    }

    if (pTls->AddressOfIndex) {
        *reinterpret_cast<ULONG *>(static_cast<UINT_PTR>(pTls->AddressOfIndex)) = g_TlsIndex;
    }

    PIMAGE_TLS_CALLBACK *ppCallback = reinterpret_cast<PIMAGE_TLS_CALLBACK *>(static_cast<UINT_PTR>(pTls->AddressOfCallBacks));
    if (ppCallback) {
        for (; *ppCallback; ++ppCallback) {
            (*ppCallback)(base, DLL_PROCESS_ATTACH, nullptr);
        }
    }
}


extern "C" DWORD WINAPI
preloaderStartup(void)
{
    static WCHAR szInjecteeName[MAX_PATH_LENGTH];
    static WCHAR szInjectee[MAX_PATH_LENGTH];
    static WCHAR szWrapper[MAX_PATH_LENGTH];
    static WCHAR szArg[MAX_PATH_LENGTH];
    static WCHAR szFound[MAX_PATH_LENGTH];
    static WCHAR szProgram[MAX_PATH_LENGTH];

    /*
     * Parse the command line.
     */

    WCHAR *p = parseArg(GetCommandLineW(), nullptr);
    p = parseArg(p, szInjecteeName);
    p = parseArg(p, szWrapper);
    WCHAR *newCommandLine = p;
    parseArg(p, szArg);
    if (!szArg[0]) {
        print("usage: preloader <injectee.dll> <wrapper.dll> <program> [args] ...\n");
        return 1;
    }

    // The injectee is in our directory
    DWORD length = GetModuleFileNameW(nullptr, szInjectee, MAX_PATH_LENGTH);
    while (length && szInjectee[length - 1] != L'\\') {
        --length;
    }
    if (length + lstrlenW(szInjecteeName) >= MAX_PATH_LENGTH) {
        fail("path too long: ", szInjecteeName);
    }
    lstrcpyW(szInjectee + length, szInjecteeName);

    // Read by the injectee
    SetEnvironmentVariableW(L"INJECT_DLL", szWrapper);

    length = SearchPathW(nullptr, szArg, L".exe", MAX_PATH_LENGTH, szFound, nullptr);
    if (!length || length >= MAX_PATH_LENGTH) {
        failLastError("failed to find ", szArg);
    }
    length = GetFullPathNameW(szFound, MAX_PATH_LENGTH, szProgram, nullptr);
    if (!length || length >= MAX_PATH_LENGTH) {
        failLastError("failed to get full path of ", szFound);
    }

    /*
     * Map the program.
     */

    HMODULE hProgram = LoadLibraryExW(szProgram, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!hProgram) {
        if (GetLastError() == ERROR_BAD_EXE_FORMAT) {
            fail("not a program for this architecture: ", szProgram);
        }
        failLastError("failed to load ", szProgram);
    }
    Image image(hProgram, szProgram);
    image.check();

    /*
     * Make it pass for the main module, before loading any DLL that might
     * look.  The path also determines where to look for DLLs.
     */

    void *pPeb = *offsetPtr<void *>(NtCurrentTeb(), TEB_PEB);
    void *pParams = *offsetPtr<void *>(pPeb, PEB_PROCESS_PARAMETERS);
    replaceCommandLine(pParams, newCommandLine);
    UnicodeString *pImagePathName = offsetPtr<UnicodeString>(pParams, PARAMS_IMAGE_PATH_NAME);
    pImagePathName->Buffer = szProgram;
    pImagePathName->Length = static_cast<USHORT>(length * sizeof(WCHAR));
    pImagePathName->MaximumLength = static_cast<USHORT>(pImagePathName->Length + sizeof(WCHAR));
    *offsetPtr<HMODULE>(pPeb, PEB_IMAGE_BASE_ADDRESS) = hProgram;

    /*
     * Finish loading it.
     */

    image.unprotect();
    image.relocate();
    image.bindImports();
    image.protect();
    image.setupTls();

    // Like when injecting, once imports are bound, so that it can patch them
    if (!LoadLibraryW(szInjectee)) {
        failLastError("failed to load ", szInjectee);
    }

    ExitProcess(image.run());
}
