/*
 * Copyright (C) 2026, the apitrace contributors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN
 * AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

/*
 * Use two HDCs of the same window in turn: replay must use a single window.
 */

#include <windows.h>
#include <stdlib.h>
#include <GL/gl.h>

int
main(int argc, char *argv[])
{
    // No CS_OWNDC, so that GetDC returns a different HDC every time
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "wglhdc";
    if (!RegisterClassA(&wc)) {
        abort();
    }

    HWND hwnd = CreateWindowA(wc.lpszClassName, "wglhdc", WS_POPUP,
                              0, 0, 250, 250,
                              NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        abort();
    }

    HDC hdc1 = GetDC(hwnd);
    HDC hdc2 = GetDC(hwnd);
    if (!hdc1 || !hdc2 || hdc1 == hdc2) {
        abort();
    }

    PIXELFORMATDESCRIPTOR pfd;
    ZeroMemory(&pfd, sizeof pfd);
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DOUBLEBUFFER | PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int iPixelFormat = ChoosePixelFormat(hdc1, &pfd);
    if (!iPixelFormat || !SetPixelFormat(hdc1, iPixelFormat, &pfd)) {
        abort();
    }

    HGLRC hglrc = wglCreateContext(hdc1);
    if (!hglrc) {
        abort();
    }

    if (!wglMakeCurrent(hdc1, hglrc)) {
        abort();
    }

    glClearColor(0.0, 1.0, 0.0, 1.0);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!wglMakeCurrent(hdc2, hglrc)) {
        abort();
    }

    // Same window, so still green
    glFlush();

    // The window of both HDCs is already known by now
    if (!wglMakeCurrent(hdc1, hglrc)) {
        abort();
    }

    SwapBuffers(hdc2);

    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(hglrc);
    ReleaseDC(hwnd, hdc1);
    ReleaseDC(hwnd, hdc2);
    DestroyWindow(hwnd);

    return 0;
}
