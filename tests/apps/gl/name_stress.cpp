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
 * Creates and deletes buffers and textures from several threads at once, each
 * with its own context, all in one share group.
 *
 * The driver can reuse a name inside glDeleteBuffers(), before the tracer
 * writes the leave event.  So a thread can enter glDeleteBuffers({N}), while
 * another thread's glGenBuffers() returns N, and leaves before
 * glDeleteBuffers() does.  The trace then records the creation before the
 * deletion.
 *
 * See tests/overlap_driver.py.
 */

#ifdef _WIN32
#include <windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <thread>
#include <vector>

#include <glad/glad.h>
#include <GLFW/glfw3.h>


#ifndef EXIT_SKIP
#define EXIT_SKIP 125
#endif


int
main(int argc, char *argv[])
{
    unsigned numThreads = 8;
    unsigned numIterations = 20000;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "-threads") == 0 && i + 1 < argc) {
            numThreads = atoi(argv[++i]);
        } else if (strcmp(arg, "-iterations") == 0 && i + 1 < argc) {
            numIterations = atoi(argv[++i]);
        } else {
            fprintf(stderr, "error: unknown arg %s\n", arg);
            return 1;
        }
    }

    if (!glfwInit()) {
        return EXIT_SKIP;
    }

    glfwWindowHint(GLFW_VISIBLE, GL_FALSE);

    // One window (and context) per thread, sharing objects with the first.
    // Windows must be created on the main thread.
    std::vector<GLFWwindow *> windows;
    for (unsigned t = 0; t < numThreads; ++t) {
        GLFWwindow *window = glfwCreateWindow(16, 16, argv[0], NULL,
                                              windows.empty() ? NULL : windows[0]);
        if (!window) {
            return EXIT_SKIP;
        }
        windows.push_back(window);
    }

    glfwMakeContextCurrent(windows[0]);
    if (!gladLoadGLLoader((GLADloadproc) glfwGetProcAddress)) {
        return EXIT_SKIP;
    }
    glfwMakeContextCurrent(NULL);

    // Start all threads at the same time, to maximize the overlap
    std::atomic<bool> go(false);
    std::atomic<unsigned> failures(0);

    std::vector<std::thread> threads;
    for (unsigned t = 0; t < numThreads; ++t) {
        threads.emplace_back([&, t] {
            glfwMakeContextCurrent(windows[t]);

            while (!go) {
                std::this_thread::yield();
            }

            for (unsigned i = 0; i < numIterations; ++i) {
                GLuint buffer = 0;
                glGenBuffers(1, &buffer);
                GLuint texture = 0;
                glGenTextures(1, &texture);
                if (!buffer || !texture) {
                    ++failures;
                    break;
                }
                glDeleteBuffers(1, &buffer);
                glDeleteTextures(1, &texture);
            }

            glFinish();
            glfwMakeContextCurrent(NULL);
        });
    }

    go = true;

    for (std::thread &thread : threads) {
        thread.join();
    }

    glfwTerminate();

    return failures ? 1 : 0;
}
