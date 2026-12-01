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

    # Replay a trace that crashes inside the GL driver, and check that the
    # crash gets reported, with the offending call and a backtrace.
    if (OpenGL_FOUND)
        set (CRASH_EXPECT
            --expect "caught an unhandled exception"
            --expect "^5 glTexImage2D\\(target = GL_TEXTURE_2D, .*pixels = 0x10\\)$"
        )
        if (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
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
    endif ()
endif ()
