/*********************************************************************
 *
 * Copyright 2011 Intel Corporation
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person
 * obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without
 * restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies
 * of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 *********************************************************************/


#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <getopt.h>
#include <limits.h> // for CHAR_MAX

#include <iostream>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

#ifndef __has_feature
#  define __has_feature(x) 0
#endif

#include "os_string.hpp"
#include "os_process.hpp"
#include "os_version.hpp"

#include "cli.hpp"
#include "cli_resources.hpp"


#if defined(_WIN32)
#define GL_TRACE_WRAPPER  "opengl32.dll"
#else
#define TRACE_VARIABLE "LD_PRELOAD"
#define GL_TRACE_WRAPPER  "glxtrace.so"
#define EGL_TRACE_WRAPPER  "egltrace.so"
#endif


#ifdef _WIN32

/*
 * Serializes the --copy traces of the programs in one directory, as they copy
 * their wrappers to the same place.  Holds an exclusive open of
 * .apitrace.lock there, which is released when the handle closes, even if the
 * process is killed, so the lock can't go stale.
 */
class ProgramLock {
public:
    ProgramLock() : handle(INVALID_HANDLE_VALUE) {}

    ~ProgramLock() {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }

    /* Wait for the lock, but not forever, as a stuck trace would otherwise
     * stall every test in the directory. */
    bool
    acquire(const char *programPath, ULONGLONG timeoutMs = 240000) {
        os::String lockPath(programPath);
        lockPath.trimFilename();
        lockPath.join(os::String(".apitrace.lock"));

        ULONGLONG deadline = GetTickCount64() + timeoutMs;
        for (;;) {
            handle = CreateFileA(lockPath.str(), GENERIC_READ | GENERIC_WRITE,
                                 0 /* exclusive */, NULL, OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE,
                                 NULL);
            if (handle != INVALID_HANDLE_VALUE) {
                return true;
            }
            if (GetTickCount64() > deadline) {
                std::cerr << "error: timed out waiting for " << lockPath.str() << "\n";
                return false;
            }
            Sleep(100);
        }
    }

private:
    HANDLE handle;
};

static inline bool
copyWrapper(const os::String & wrapperPath,
            const char *programPath,
            bool verbose)
{
    os::String tmpWrapper(programPath);
    tmpWrapper.trimFilename();

    os::String wrapperFilename(wrapperPath);
    wrapperFilename.trimDirectory();

    tmpWrapper.join(wrapperFilename);

    if (verbose) {
        std::cerr << wrapperPath << " -> " << tmpWrapper << "\n";
    }

    if (tmpWrapper.exists()) {
        std::cerr << "error: not overwriting " << tmpWrapper << "\n";
        return false;
    }

    if (!os::copyFile(wrapperPath, tmpWrapper, false)) {
        std::cerr << "error: failed to copy " << wrapperPath << " into " << tmpWrapper << "\n";
        return false;
    }

    return true;
}

#endif /* _WIN32 */


static int
traceProgram(trace::API api,
             char * const *argv,
             const char *output,
             int verbose,
             bool debug,
             bool lldb,
             bool mhook,
             bool timestamp,
             bool copy,
             bool preload)
{
    const char *wrapperFilename;
    std::vector<const char *> args;
    int status = 1;
    bool copied = false;
#ifdef _WIN32
    ProgramLock lock;
#endif

    /*
     * TODO: simplify code
     */

    bool useInject = false;
    switch (api) {
    case trace::API_GL:
        wrapperFilename = GL_TRACE_WRAPPER;
        break;
#ifdef EGL_TRACE_WRAPPER
    case trace::API_EGL:
        wrapperFilename = EGL_TRACE_WRAPPER;
        break;
#endif
#ifdef _WIN32
    case trace::API_D3D7:
        wrapperFilename = "ddraw.dll";
        break;
    case trace::API_D3D8:
        wrapperFilename = "d3d8.dll";
        break;
    case trace::API_D3D9:
        wrapperFilename = "d3d9.dll";
        break;
    case trace::API_DXGI:
        wrapperFilename = "dxgitrace.dll";
        useInject = true;
        break;
    case trace::API_D2D1:
        wrapperFilename = "d2d1trace.dll";
        useInject = true;
        break;
#endif
    default:
        std::cerr << "error: unsupported API\n";
        return 1;
    }

    os::String wrapperPath = findWrapper(wrapperFilename, verbose);
    if (!wrapperPath.length()) {
        std::cerr << "error: failed to find " << wrapperFilename << " wrapper (rerun with -v option for more details)\n";
        goto exit;
    }

#if defined(_WIN32)
    /*
     * Use DLL injection method on Windows, even for APIs that don't strictly
     * need it, unless asked to copy the wrapper next to the program instead.
     * Injection into another process doesn't work under WINE running under
     * qemu, whereas preloading does, and a copy loads with WINEDLLOVERRIDES.
     */
    useInject = !copy;

    if (copy && api == trace::API_DXGI) {
        std::cerr << "error: --copy isn't supported for " << wrapperFilename << " yet\n";
        goto exit;
    }
    if (copy && api == trace::API_D2D1) {
        std::cerr << "error: --copy isn't supported for " << wrapperFilename << ", as programs don't load it by name\n";
        goto exit;
    }

    if (preload) {
        /* Load the program and the injectee in a single process.  The injectee
         * reads INJECT_VERBOSITY. */
        os::setEnvironment("INJECT_VERBOSITY", std::to_string(verbose > 1 ? verbose - 1 : 0).c_str());
        args.push_back("preloader");
        args.push_back(mhook ? "injectee_detours.dll" : "injectee_iat.dll");
        args.push_back(wrapperPath);
    } else if (useInject) {
        args.push_back("inject");
        if (debug) {
            args.push_back("-d");
        }
        if (mhook) {
            args.push_back("-m");
        }
        for (int i = 1; i < verbose; ++i) {
            args.push_back("-v");
        }
        args.push_back("-D");
        args.push_back(wrapperPath);
        args.push_back("--");
    } else {
        /* Copy the wrapper to the program directory, so that the program
         * loads it instead of the system's DLL (see WINEDLLOVERRIDES).
         */
        if (!lock.acquire(argv[0])) {
            goto exit;
        }
        if (!copyWrapper(wrapperPath, argv[0], verbose)) {
            goto exit;
        }
        copied = true;
    }
#else  /* !_WIN32 */
    (void)useInject;
    (void)preload;
#endif /* !_WIN32 */

    /*
     * Spawn child process.
     */

    {
#if defined(TRACE_VARIABLE)
        const char *oldEnvVarValue = getenv(TRACE_VARIABLE);
        if (oldEnvVarValue) {
#if __has_feature(address_sanitizer) || defined(__SANITIZE_ADDRESS__)
            /* Ensure libasan.so is preloaded first. */
            os::String tmp = oldEnvVarValue;
            tmp.append(OS_PATH_SEP);
            tmp.append(wrapperPath);
            wrapperPath = tmp;
#else
            wrapperPath.append(OS_PATH_SEP);
            wrapperPath.append(oldEnvVarValue);
#endif
        }

        std::string ex;
        if (debug) {
            if (lldb) {
                /*
                 * Debug with LLDB.
                 *
                 * See also https://lldb.llvm.org/use/map.html
                 */

                ex = "env " TRACE_VARIABLE "='";
                ex.append(wrapperPath.str());
                ex.append("'");

                args.push_back("lldb");
                args.push_back("-o");
                args.push_back(ex.c_str());
                args.push_back("--");
            } else {
                /*
                 * Debug with GDB.
                 */

                ex = "set exec-wrapper env " TRACE_VARIABLE "='";
                ex.append(wrapperPath.str());
                ex.append("'");

                args.push_back("gdb");
                args.push_back("--ex");
                args.push_back(ex.c_str());
                args.push_back("--args");
            }

            os::unsetEnvironment(TRACE_VARIABLE);
        } else {
            /* FIXME: Don't modify our (ie parent) environment */
            os::setEnvironment(TRACE_VARIABLE, wrapperPath.str());
        }

        if (verbose) {
            std::cerr << TRACE_VARIABLE << "=" << wrapperPath.str() << "\n";
        }
#endif /* TRACE_VARIABLE */

        if (output) {
            /* The program might run from, or change to, another directory */
            os::String path = os::getAbsolutePath(output);

            /* Replace the trace of a previous run, but not those of other
             * processes of this one.  With a timestamp it has another name. */
            if (!os::isSpecialFile(path)) {
                if (!timestamp && path.exists() && !os::removeFile(path)) {
                    std::cerr << "error: failed to overwrite " << path.str() << "\n";
                    goto exit;
                }
                os::setEnvironment("TRACE_NO_OVERWRITE", "1");
            }

            os::setEnvironment("TRACE_FILE", path);
        }
        if (timestamp) {
            os::setEnvironment("TRACE_TIMESTAMP", "1");
        }

        for (char * const * arg = argv; *arg; ++arg) {
            args.push_back(*arg);
        }

        if (verbose) {
            const char *sep = "";
            for (auto & arg : args) {
                const char *quote;
                if (strchr(arg, ' ') != NULL) {
                    quote = "\"";
                } else {
                    quote = "";
                }
                std::cerr << sep << quote << arg << quote;
                sep = " ";
            }
            std::cerr << "\n";
        }

        args.push_back(NULL);

        status = os::execute((char * const *)&args[0]);

#if defined(TRACE_VARIABLE)
        if (oldEnvVarValue) {
            os::setEnvironment(TRACE_VARIABLE, oldEnvVarValue);
        } else {
            os::unsetEnvironment(TRACE_VARIABLE);
        }
#endif
    }

exit:
#if defined(_WIN32)
    /* Only remove a copy this run made, never a file that was already there */
    if (copied) {
        os::String tmpWrapper(argv[0]);
        tmpWrapper.trimFilename();
        tmpWrapper.join(wrapperFilename);
        os::removeFile(tmpWrapper);
    }
#endif

    if (output) {
        os::unsetEnvironment("TRACE_FILE");
        os::unsetEnvironment("TRACE_NO_OVERWRITE");
    }
    
    return status;

}


static const char *synopsis = "Generate a new trace by executing the given program.";

static void
usage(void)
{
    std::cout << "usage: apitrace trace [OPTIONS] PROGRAM [ARGS ...]\n"
        << synopsis << "\n"
        "\n"
        "    The given program will be executed with the given arguments.\n"
        "    During execution, all OpenGL calls will be captured to a trace\n"
        "    file. That trace file can then be used\n"
        "    with other apitrace utilities for replay or analysis.\n"
        "\n"
        "    -v, --verbose       verbose output\n"
        "    -a, --api=API       specify API to trace: "
#ifdef _WIN32
                                                      "gl, d3d7, d3d8, d3d9, or dxgi (for d3d10 and higher)"
#else
                                                      "gl (for glx) or egl"
#endif
                                                      ";\n"
        "                        default is `gl`\n"
        "    -o, --output=TRACE  specify output trace file;\n"
        "                        default is `PROGRAM.trace`\n"
        "                        other processes of PROGRAM add a number to it\n"
        "    -t, --timestamp     append timestamp to output trace filename\n"
#ifdef TRACE_VARIABLE
        "    -d,  --debug        run inside debugger (gdb)\n"
        "         --lldb         run inside lldb instead of gdb\n"
#endif
#ifdef _WIN32
        "    -m,  --mhook        use Detours (instead of IAT patching)\n"
        "    -c,  --copy         copy the wrapper next to the program, instead of\n"
        "                        injecting it\n"
        "    -p,  --preload      load the program and the wrapper in the same process,\n"
        "                        instead of injecting the wrapper into another one\n"
        "                        (e.g., for WINE under qemu)\n"
#endif
    ;
}

enum {
    LLDB_OPT = CHAR_MAX + 1,
};

const static char *
shortOptions = "+hva:o:dmtcp";

const static struct option
longOptions[] = {
    { "help", no_argument, 0, 'h' },
    { "verbose", no_argument, 0, 'v' },
    { "api", required_argument, 0, 'a' },
    { "output", required_argument, 0, 'o' },
    { "debug", no_argument, 0, 'd' },
    { "lldb", no_argument, 0, LLDB_OPT },
    { "mhook", no_argument, 0, 'm' },
    { "timestamp", no_argument, 0, 't' },
    { "copy", no_argument, 0, 'c' },
    { "preload", no_argument, 0, 'p' },
    { 0, 0, 0, 0 }
};

static int
command(int argc, char *argv[])
{
    int verbose = 0;
    trace::API api =
#if defined(__linux__) && !defined(HAVE_X11)
        trace::API_EGL
#else
        trace::API_GL
#endif
    ;
    const char *output = NULL;
    bool debug = false;
    bool lldb = false;
    bool mhook = false;
    bool timestamp = false;
    bool copy = false;
    bool preload = false;

    int opt;
    while ((opt = getopt_long(argc, argv, shortOptions, longOptions, NULL)) != -1) {
        switch (opt) {
        case 'h':
            usage();
            return 0;
        case 'v':
            ++verbose;
            break;
        case 'a':
            if (strcmp(optarg, "gl") == 0) {
                api = trace::API_GL;
            } else if (strcmp(optarg, "egl") == 0) {
                api = trace::API_EGL;
            } else if (strcmp(optarg, "ddraw") == 0 ||
                       strcmp(optarg, "d3d6") == 0 ||
                       strcmp(optarg, "d3d7") == 0) {
                api = trace::API_D3D7;
            } else if (strcmp(optarg, "d3d8") == 0) {
                api = trace::API_D3D8;
            } else if (strcmp(optarg, "d3d9") == 0) {
                api = trace::API_D3D9;
            } else if (strcmp(optarg, "dxgi") == 0 ||
                       strcmp(optarg, "d3d10") == 0 ||
                       strcmp(optarg, "d3d10_1") == 0 ||
                       strcmp(optarg, "d3d11") == 0 ||
                       strcmp(optarg, "d3d11_1") == 0 ||
                       strcmp(optarg, "d3d12") == 0) {
                api = trace::API_DXGI;
            } else if (strcmp(optarg, "d2d") == 0 ||
                       strcmp(optarg, "d2d1") == 0) {
                api = trace::API_D2D1;
            } else {
                std::cerr << "error: unknown API `" << optarg << "`\n";
                usage();
                return 1;
            }
            break;
        case 'o':
            output = optarg;
            break;
        case 'd':
            debug = true;
            break;
        case LLDB_OPT:
#ifndef _WIN32
            debug = true;
            lldb = true;
#else
            std::cerr << "error: --lldb is not supported on Windows\n";
            return 1;
#endif
            break;
        case 'm':
            mhook = true;
            break;
        case 't':
            timestamp = true;
            break;
        case 'c':
#ifdef _WIN32
            copy = true;
#else
            std::cerr << "error: --copy is only supported on Windows\n";
            return 1;
#endif
            break;
        case 'p':
#ifdef _WIN32
            preload = true;
#else
            std::cerr << "error: --preload is only supported on Windows\n";
            return 1;
#endif
            break;
        default:
            std::cerr << "error: unexpected option `" << (char)opt << "`\n";
            usage();
            return 1;
        }
    }

    if (preload && (copy || debug)) {
        std::cerr << "error: --preload can't be combined with --copy or --debug\n";
        return 1;
    }

    if (optind == argc) {
        std::cerr << "error: no command specified\n";
        usage();
        return 1;
    }

    assert(argv[argc] == 0);
    return traceProgram(api, argv + optind, output, verbose, debug, lldb, mhook, timestamp, copy, preload);
}

const Command trace_command = {
    "trace",
    synopsis,
    usage,
    command
};
