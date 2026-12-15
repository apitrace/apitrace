/*
 * Copyright © 2019 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
/*
 * \file coherent_memory_write_threaded.cpp
 *
 * Test verifies the correctness of tracing when simultaneously writing
 * into coherent memory from multiple threads.
 *
 * \author Danylo Piliaiev <danylo.piliaiev@globallogic.com>
 */

#ifdef _WIN32
#include <windows.h>
#endif

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include <memory>
#include <vector>
#include <thread>
#include <atomic>

#include <glad/glad.h>
#include <GLFW/glfw3.h>

static const uint32_t values_count = 256 * 1024;
static const uint32_t fill_value = 0b01010101010101010101010101010101;
static const uint32_t max_thread_count = 4;

/*
 * The worker threads write the buffer in chunks of one 4 KiB page, and wait
 * for a glDispatchCompute (and therefore a commit of the coherent memory by
 * apitrace) between chunks.
 */
static const uint32_t chunk_size = 4096 / sizeof(uint32_t);
static const uint32_t chunk_count = values_count / chunk_size;

static GLuint cs_prog;
static GLuint cs_prog_dummy;
static GLuint check_prog;
static GLuint check_vao;

static const GLchar *compute_shader_dummy_text = "#version 430 core\n"
      "layout(local_size_x = 1) in;\n"
      "void main() {}";

static const GLchar *compute_shader_text = "#version 430 core\n"
      "#extension GL_ARB_uniform_buffer_object : require\n"
      "layout(local_size_x = 1, local_size_y = 1) in; \n"
      "\n"
      "layout(location = 0) uniform uint values_count; \n"
      "\n"
      "layout(std430, binding=0) buffer bo { uint data[]; }; \n"
      "\n"
      "void main()\n"
      "{\n"
      "   const uint id = gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * gl_NumWorkGroups.x;\n"
      "   if (id < values_count)\n"
      "     data[id] *= 2;\n"
      "}\n";

/*
 * Draw a full screen triangle that is green where the buffer has the expected
 * contents, and red elsewhere, so that the reference images verify the buffer
 * contents on replay, not just in the traced application.
 */
static const GLchar *check_vertex_shader_text = "#version 430 core\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4(float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1), 0.0, 1.0);\n"
      "}\n";

static const GLchar *check_fragment_shader_text = "#version 430 core\n"
      "layout(location = 0) uniform uint values_count;\n"
      "layout(location = 1) uniform uint width;\n"
      "layout(location = 2) uniform uint pixel_count;\n"
      "\n"
      "layout(std430, binding=0) readonly buffer bo { uint data[]; };\n"
      "\n"
      "out vec4 color;\n"
      "\n"
      "void main()\n"
      "{\n"
      "   bool ok = true;\n"
      "   for (uint i = uint(gl_FragCoord.y) * width + uint(gl_FragCoord.x); i < values_count; i += pixel_count)\n"
      "     ok = ok && data[i] == i * 2u;\n"
      "   color = ok ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);\n"
      "}\n";

void check_error(void)
{
    GLenum error = glGetError();
    switch (error)
    {
        case GL_NO_ERROR:
            break;
        case GL_OUT_OF_MEMORY:
            exit(EXIT_SKIP);
        default:
            exit(EXIT_FAILURE);
    }
}

static void require_extension(const char *extension, int gl_version = GLAD_GL_VERSION_4_4)
{
    if (!gl_version && !glfwExtensionSupported(extension))
    {
        fprintf(stderr, "error: %s not supported\n", extension);
        glfwTerminate();
        exit(EXIT_SKIP);
    }
}

static void attach_shader(GLuint prog, GLenum type, const GLchar *text)
{
    GLuint shader = glCreateShader(type);

    glShaderSource(shader, 1, &text, NULL);
    glCompileShader(shader);

    int success;
    char infoLog[512];
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

    if (!success)
    {
        glGetShaderInfoLog(shader, 512, NULL, infoLog);
        printf("error: shader compilation failed %s\n", infoLog);
        exit(EXIT_FAILURE);
    }

    glAttachShader(prog, shader);
}

static GLuint link_program(GLuint prog)
{
    int success;
    char infoLog[512];

    glLinkProgram(prog);

    glGetProgramiv(prog, GL_LINK_STATUS, &success);

    if (!success)
    {
        glGetProgramInfoLog(prog, 512, NULL, infoLog);
        printf("error: program link failed %s\n", infoLog);
        exit(EXIT_FAILURE);
    }

    assert(prog);

    return prog;
}

static GLuint build_program(const GLchar *compute_shader)
{
    GLuint prog = glCreateProgram();
    attach_shader(prog, GL_COMPUTE_SHADER, compute_shader);
    return link_program(prog);
}

static GLuint build_program(const GLchar *vertex_shader, const GLchar *fragment_shader)
{
    GLuint prog = glCreateProgram();
    attach_shader(prog, GL_VERTEX_SHADER, vertex_shader);
    attach_shader(prog, GL_FRAGMENT_SHADER, fragment_shader);
    return link_program(prog);
}

static GLuint init_ssbo(void)
{
    GLuint data;

    glGenBuffers(1, &data);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, data);

    glBufferStorage(GL_SHADER_STORAGE_BUFFER, values_count * sizeof(uint32_t), nullptr,
        GL_MAP_READ_BIT |
        GL_MAP_WRITE_BIT |
        GL_MAP_PERSISTENT_BIT |
        GL_MAP_COHERENT_BIT);

    uint32_t *coherent_memory = reinterpret_cast<uint32_t*>(glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0,
        values_count * sizeof(uint32_t),
        GL_MAP_READ_BIT |
        GL_MAP_WRITE_BIT |
        GL_MAP_PERSISTENT_BIT |
        GL_MAP_COHERENT_BIT));

    memset(coherent_memory, fill_value, values_count * sizeof(uint32_t));
    glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);

    check_error();

    return data;
}

void fence()
{
    GLsync fence;
    fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
}

uint32_t *map_ssbo(const GLuint ssbo, const uint32_t byte_offset)
{
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);
    void *coherent_memory = glMapBufferRange(GL_SHADER_STORAGE_BUFFER, byte_offset,
        values_count * sizeof(uint32_t) - byte_offset,
        GL_MAP_READ_BIT |
        GL_MAP_WRITE_BIT |
        GL_MAP_PERSISTENT_BIT |
        GL_MAP_COHERENT_BIT);

    return reinterpret_cast<uint32_t*>(coherent_memory);
}

bool run_test(GLFWwindow *window, uint32_t thread_count)
{
    GLuint ssbo_id = init_ssbo();
    uint32_t *data = map_ssbo(ssbo_id, 0);

    glUseProgram(cs_prog_dummy);

    /**
     * Launch several background threads which populate writable coherent buffer,
     * meanwhile the main thread calls glDispatchCompute until background threads are
     * finished which makes apitrace commit writes while coherent buffer is changed from
     * the background threads.
     *
     * Each thread waits for another glDispatchCompute before writing its share
     * of the next chunk, so that the writes are spread over many commits, no
     * matter how fast the threads are, instead of possibly all happening
     * before the first one.
     */

    std::atomic<uint32_t> dispatches(0);
    std::atomic<uint32_t> threads_finished(0);
    std::vector<std::unique_ptr<std::thread>> threads;
    for (uint32_t thread_id = 0; thread_id < thread_count; thread_id++) {
        auto thread = new std::thread([thread_id, thread_count, data, &dispatches, &threads_finished]() {
            for (uint32_t chunk = 0; chunk < chunk_count; chunk++) {
                while (dispatches.load() <= chunk) {
                    std::this_thread::yield();
                }

                const uint32_t end = (chunk + 1) * chunk_size;
                for (uint32_t i = chunk * chunk_size + thread_id; i < end; i += thread_count) {
                    data[i] = i;
                }
            }

            threads_finished++;
        });
        threads.emplace_back(std::unique_ptr<std::thread>(thread));
    }

    while (threads_finished.load() < thread_count) {
        glDispatchCompute(1,1,1);
        dispatches++;
    }

    for (auto& it : threads) {
        it->join();
    }

    glUseProgram(cs_prog);

    glUniform1ui(glGetUniformLocation(cs_prog, "values_count"), values_count);

    const int dim = static_cast<int>(ceil(sqrt(values_count)));
    glDispatchCompute(dim, dim, 1);
    glMemoryBarrier(GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);

    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    glViewport(0, 0, width, height);
    glUseProgram(check_prog);
    glUniform1ui(0, values_count);
    glUniform1ui(1, width);
    glUniform1ui(2, width * height);
    glBindVertexArray(check_vao);
    // The reference images are compared against the replay state after this call
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    check_error();

    fence();

    for (uint32_t i = 0; i < values_count; i++) {
        if (data[i] != i * 2) {
            printf("Failure on data[%d], expected %d, got %d, thread count %d\n", i, i * 2, data[i], thread_count);
            return false;
        }
    }

    glfwSwapBuffers(window);

    return true;
}
int main(int argc, char **argv)
{
    bool pass = true;

    glfwInit();
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 4);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow *window = glfwCreateWindow(250, 250, argv[0], NULL, NULL);
    if (!window)
    {
        return EXIT_SKIP;
    }

    glfwMakeContextCurrent(window);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        return EXIT_FAILURE;
    }

    require_extension("GL_ARB_uniform_buffer_object");
    require_extension("GL_ARB_buffer_storage");
    require_extension("GL_ARB_map_buffer_range");

    cs_prog_dummy = build_program(compute_shader_dummy_text);
    cs_prog = build_program(compute_shader_text);
    check_prog = build_program(check_vertex_shader_text, check_fragment_shader_text);
    glGenVertexArrays(1, &check_vao);

    for (uint32_t i = 1; i < max_thread_count; i++)
    {
        pass = run_test(window, i) && pass;
        if (!pass)
        {
            break;
        }
    }
    glfwDestroyWindow(window);
    glfwTerminate();

    return pass ? 0 : EXIT_FAILURE;
}