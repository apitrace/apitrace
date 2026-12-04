include_directories (
    ${CMAKE_CURRENT_SOURCE_DIR}/../d3dcommon
)

link_libraries (
    d3d11
    dxgi
    d3d9
)

set (api d3d11)

set (targets
    tri
    map_buffer
    release_stress
)

foreach (target ${targets})
    add_executable (${api}_${target} ${target}.cpp)
    set_target_properties (${api}_${target} PROPERTIES OUTPUT_NAME ${target})
endforeach (target)

add_app_tests ()

# Stress test of the tracer with objects created and destroyed from several
# threads at once, which skips if the trace has no racy calls.
if (APITRACE_EXECUTABLE AND APITRACE_SOURCE_DIR)
    foreach (mode race lock)
        add_test (
            NAME app_d3d11_release_stress_${mode}
            COMMAND
            ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/overlap_driver.py
                --apitrace ${APITRACE_EXECUTABLE}
                --apitrace-source ${APITRACE_SOURCE_DIR}
                --api d3d11
                --mode ${mode}
                --
                "$<TARGET_FILE:d3d11_release_stress>"
        )
        set_tests_properties (app_d3d11_release_stress_${mode} PROPERTIES
            SKIP_RETURN_CODE 125
            TIMEOUT 900
            ENVIRONMENT "${TEST_ENVIRONMENT}"
        )
    endforeach (mode)
endif ()

