/**************************************************************************
 *
 * Copyright 2027 Broadcom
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
 * Test that what's written to coherent memory is there when copying from the
 * buffer, including while tracing.
 */


#ifdef _WIN32
#include <windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glad/glad.h>
#include <GLFW/glfw3.h>


static const GLsizeiptr size = 1000;


static void
checkBuffer(GLuint buffer, GLubyte expected)
{
    GLubyte data[size];
    memset(data, 0, size);
    glGetNamedBufferSubData(buffer, 0, size, data);

    for (GLsizeiptr i = 0; i < size; ++i) {
        if (data[i] != expected) {
            fprintf(stderr, "error: byte %i is %u instead of %u\n", (int)i, data[i], expected);
            exit(EXIT_FAILURE);
        }
    }
}


static void
testCopies(void)
{
    const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;

    GLuint src = 0;
    glCreateBuffers(1, &src);
    glNamedBufferStorage(src, size, NULL, flags);

    GLuint dst = 0;
    glCreateBuffers(1, &dst);
    glNamedBufferStorage(dst, size, NULL, 0);

    GLubyte *map = (GLubyte *)glMapNamedBufferRange(src, 0, size, flags);
    if (!map) {
        fprintf(stderr, "error: failed to map buffer\n");
        exit(EXIT_FAILURE);
    }

    memset(map, 1, size);
    glBindBuffer(GL_COPY_READ_BUFFER, src);
    glBindBuffer(GL_COPY_WRITE_BUFFER, dst);
    glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, size);
    checkBuffer(dst, 1);

    // Don't overwrite what the GPU may still be reading
    glFinish();

    memset(map, 2, size);
    glCopyNamedBufferSubData(src, dst, 0, 0, size);
    checkBuffer(dst, 2);

    glUnmapNamedBuffer(src);
    glDeleteBuffers(1, &src);
    glDeleteBuffers(1, &dst);

    if (glGetError() != GL_NO_ERROR) {
        fprintf(stderr, "error: unexpected GL error\n");
        exit(EXIT_FAILURE);
    }
}


int main(int argc, char** argv)
{
    glfwInit();

    glfwWindowHint(GLFW_VISIBLE, GL_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(250, 250, argv[0], NULL, NULL);
    if (!window) {
        return EXIT_SKIP;
    }

    glfwMakeContextCurrent(window);

    if (!gladLoadGLLoader((GLADloadproc) glfwGetProcAddress)) {
        return EXIT_FAILURE;
    }

    testCopies();

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
