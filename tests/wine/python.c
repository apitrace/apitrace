/*
 * Run the host's (Unix) Python from inside WINE.
 *
 * apitrace.exe runs "python" for `apitrace diff`, `apitrace diff-images`, etc.
 * WINE can start Unix executables with CreateProcess, but neither waits for
 * them to finish nor propagates their exit status, so this program (installed
 * as python.exe in the WINE prefix) starts the python.sh script next to it,
 * which records the exit status of Python in a file, waits for it to appear,
 * and exits with that status.
 *
 * Environment:
 *   WINE_PYTHON_SCRIPT   python.sh script to run (default: python.sh next to
 *                        this program)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>


int
main(void)
{
    char dir[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, dir, sizeof dir);
    if (len == 0 || len >= sizeof dir) {
        fprintf(stderr, "error: GetModuleFileName failed\n");
        return 255;
    }
    char *sep = strrchr(dir, '\\');
    if (!sep) {
        sep = dir;
    }
    *sep = '\0';

    char tempDir[MAX_PATH];
    char statusFile[MAX_PATH];
    if (!GetTempPathA(sizeof tempDir, tempDir) ||
        !GetTempFileNameA(tempDir, "pyw", 0, statusFile)) {
        fprintf(stderr, "error: failed to create temporary file\n");
        return 255;
    }
    // The script creates it atomically, once it is done.
    DeleteFileA(statusFile);

    // Skip the program name in our command line, and forward the rest as is.
    const char *args = GetCommandLineA();
    if (*args == '"') {
        args = strchr(args + 1, '"');
        if (args) {
            ++args;
        }
    } else {
        args += strcspn(args, " \t");
    }
    if (!args) {
        args = "";
    }

    const char *script = getenv("WINE_PYTHON_SCRIPT");
    char defaultScript[MAX_PATH + 16];
    if (!script) {
        snprintf(defaultScript, sizeof defaultScript, "%s\\python.sh", dir);
        script = defaultScript;
    }

    size_t cmdLen = strlen(script) + strlen(statusFile) + strlen(args) + 16;
    char *cmd = malloc(cmdLen);
    if (!cmd) {
        return 255;
    }
    snprintf(cmd, cmdLen, "\"%s\" \"%s\"%s", script, statusFile, args);

    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    int status = 255;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "error: failed to execute %s\n", script);
    } else {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);

        // Wait for the script to record the status of Python.  If it never
        // gets to that, consider it a failure.
        for (int i = 0; i < 60 * 60 * 100; ++i) {
            if (GetFileAttributesA(statusFile) != INVALID_FILE_ATTRIBUTES) {
                FILE *fp = fopen(statusFile, "r");
                if (fp) {
                    int value;
                    if (fscanf(fp, "%i", &value) == 1) {
                        status = value;
                    }
                    fclose(fp);
                }
                break;
            }
            Sleep(10);
        }
    }

    DeleteFileA(statusFile);
    free(cmd);
    return status;
}
