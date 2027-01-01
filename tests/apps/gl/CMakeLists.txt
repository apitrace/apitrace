if (NOT OPENGL_GLU_FOUND)
    message (SEND_ERROR "GLU library not found (e.g., install libglu1-mesa-dev)")
endif ()

add_definitions (-DGLFW_INCLUDE_GL)

include_directories (
    ${OPENGL_INCLUDE_DIR}
    ${GLFW_INCLUDE_DIR}
)

link_libraries (
    glad
    ${GLFW_LIBRARY}
    ${OPENGL_LIBRARIES}
)

set (api gl)

set (targets
    child
    config
    coherent_memory_copy
    coherent_memory_read
    coherent_memory_write
    coherent_memory_write_threaded
    compiled_vertex_array
    debug
    default
    dlopen
    draw_range_elements
    tri
    tri_glsl
    tri_glsl_core
    tri_glsl_es2
    gremedy
    varray
    map_buffer
    map_coherent
    name_stress
    msaa4
    program_binary
    exception
    unpack_alignment
    window_resize
)

if (CMAKE_SYSTEM_NAME MATCHES Linux)
    set (targets ${targets} fork glvnd)
endif ()

if (WIN32)
    set (targets ${targets} wglfont wglhdc)
endif ()

foreach (target ${targets})
    add_executable (${api}_${target} ${target}.cpp)
    target_link_libraries (${api}_${target} ${CMAKE_DL_LIBS})
    set_target_properties (${api}_${target} PROPERTIES OUTPUT_NAME ${target})
endforeach (target)


add_app_tests ()

# Stress test of the tracer with names created and deleted from several
# threads at once, which skips if the trace has no racy calls.
if (APITRACE_EXECUTABLE AND APITRACE_SOURCE_DIR)
    foreach (mode race lock)
        add_test (
            NAME app_gl_name_stress_${mode}
            COMMAND
            ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/overlap_driver.py
                --apitrace ${APITRACE_EXECUTABLE}
                --apitrace-source ${APITRACE_SOURCE_DIR}
                --api gl
                --names
                --mode ${mode}
                --
                "$<TARGET_FILE:gl_name_stress>"
        )
        set_tests_properties (app_gl_name_stress_${mode} PROPERTIES
            SKIP_RETURN_CODE 125
            TIMEOUT 900
            ENVIRONMENT "${TEST_ENVIRONMENT}"
        )
    endforeach (mode)
endif ()

if (WIN32)
    set_tests_properties (app_gl_msaa4 PROPERTIES WILL_FAIL TRUE)
endif ()
