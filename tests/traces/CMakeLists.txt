if (APITRACE_EXECUTABLE AND APITRACE_SOURCE_DIR)
    file (GLOB TEST_SCRIPTS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} *.script)
    list (SORT TEST_SCRIPTS)
    foreach (TEST_SCRIPT ${TEST_SCRIPTS})
        get_filename_component (TEST_NAME ${TEST_SCRIPT} NAME_WE)
        add_test(
            NAME ${TEST_NAME}
            COMMAND
            ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tool_driver.py
                --apitrace ${APITRACE_EXECUTABLE}
                --apitrace-source ${APITRACE_SOURCE_DIR}
                ${CMAKE_CURRENT_SOURCE_DIR}/${TEST_SCRIPT}
        )
        set_tests_properties (${TEST_NAME} PROPERTIES
            ENVIRONMENT "APITRACE_SOURCE_DIR=${APITRACE_SOURCE_DIR};${TEST_ENVIRONMENT}"
        )
    endforeach ()

    # Repair a long trace that always has a destroy call in flight.
    add_test (
        NAME fixup_release_chain
        COMMAND
        ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/fixup_chain_driver.py
            --apitrace ${APITRACE_EXECUTABLE}
            --apitrace-source ${APITRACE_SOURCE_DIR}
            30000
    )
    set_tests_properties (fixup_release_chain PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "${TEST_ENVIRONMENT}"
    )

    # Likewise, but with a single destroy call that takes long to leave.
    add_test (
        NAME fixup_release_stall
        COMMAND
        ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/fixup_chain_driver.py
            --apitrace ${APITRACE_EXECUTABLE}
            --apitrace-source ${APITRACE_SOURCE_DIR}
            --stall
            30000
    )
    set_tests_properties (fixup_release_stall PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "${TEST_ENVIRONMENT}"
    )

    # Replay a trace that crashes inside the GL driver, and check that the
    # crash gets reported, with the offending call and a backtrace.
    if (OpenGL_FOUND)
        set (CRASH_EXPECT
            --expect "caught an unhandled exception"
            --expect "^5 glTexImage2D\\(target = GL_TEXTURE_2D, .*pixels = 0x10\\)$"
        )
        if (TRACE_LIBGL)
            get_filename_component (TRACE_LIBGL_PDB "${TRACE_LIBGL}" DIRECTORY)
            get_filename_component (TRACE_LIBGL_NAME "${TRACE_LIBGL}" NAME_WE)
            set (TRACE_LIBGL_PDB "${TRACE_LIBGL_PDB}/${TRACE_LIBGL_NAME}.pdb")
        endif ()
        if (WIN32 AND TRACE_LIBGL AND EXISTS "${TRACE_LIBGL_PDB}")
            # With the PDB next to the driver (e.g., Mesa from
            # https://github.com/apitrace/build-mesa), found via
            # _NT_SYMBOL_PATH (see TEST_ENVIRONMENT), the driver frames are
            # symbolized, and the stack walk gets through them back into
            # glretrace, on x86 too.
            #
            # It should also get all the way to the thread's start, in ntdll.
            # On ARM64 that takes stripping the pointer authentication of
            # Windows' own frames, as signed addresses are in no module.
            list (APPEND CRASH_EXPECT
                --expect "^apitrace: backtrace:$"
                --expect "^apitrace:   [0-9a-f]+  \\S+\\+0x[0-9a-f]+  _mesa_TexImage2D\\+0x"
                --expect "^apitrace:   [0-9a-f]+  glretrace\\.exe\\+0x[0-9a-f]+  retrace_glTexImage2D\\+0x"
                --expect "^apitrace:   [0-9a-f]+  ntdll\\.dll\\+0x"
            )
        elseif (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
            # On x86 the stack walk can't get past driver frames without frame
            # pointers or debug info, so just check that a frame was logged.
            list (APPEND CRASH_EXPECT
                --expect "^apitrace: backtrace:$"
                --expect "^apitrace:   [0-9a-f]+  \\S+\\+0x[0-9a-f]+"
            )
        elseif (WIN32 OR CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF")
            # Frames are symbolized when debug info is available, but always
            # show the module and offset.
            list (APPEND CRASH_EXPECT
                --expect "retrace_glTexImage2D|glretrace(\\.exe)?\\+0x"
            )
        endif ()
        add_test (
            NAME replay_crash
            COMMAND
            ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/crash_driver.py
                --apitrace ${APITRACE_EXECUTABLE}
                --apitrace-source ${APITRACE_SOURCE_DIR}
                ${CRASH_EXPECT}
                ${CMAKE_CURRENT_SOURCE_DIR}/crash.trace
        )
        set_tests_properties (replay_crash PROPERTIES
            TIMEOUT 60
            ENVIRONMENT "${TEST_ENVIRONMENT}"
        )

        # Replay sync objects created from OpenCL events.  GL errors are only
        # reported as warnings, and waiting for a bad fence might never end.
        set (CL_EVENT_TRACE ${CMAKE_CURRENT_BINARY_DIR}/cl-event.trace)
        add_custom_command (
            OUTPUT ${CL_EVENT_TRACE}
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/mkclevent.py ${CL_EVENT_TRACE}
            DEPENDS mkclevent.py mkfixup.py
            VERBATIM
        )
        add_custom_target (cl_event_trace ALL DEPENDS ${CL_EVENT_TRACE})
        add_test (
            NAME replay_cl_event
            COMMAND
            ${CMAKE_CROSSCOMPILING_EMULATOR} ${APITRACE_EXECUTABLE} replay --headless ${CL_EVENT_TRACE}
        )
        set_tests_properties (replay_cl_event PROPERTIES
            FAIL_REGULAR_EXPRESSION "warning:"
            TIMEOUT 60
            ENVIRONMENT "${TEST_ENVIRONMENT}"
        )
    endif ()
endif ()
