if (APITRACE_EXECUTABLE)
    file (GLOB TEST_SCRIPTS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} *.script)
    list (SORT TEST_SCRIPTS)
    foreach (TEST_SCRIPT ${TEST_SCRIPTS})
        get_filename_component (TEST_NAME ${TEST_SCRIPT} NAME_WE)
        add_test(
            NAME cli_${TEST_NAME}
            COMMAND
            ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/cli_driver.py
                --apitrace ${APITRACE_EXECUTABLE}
                --apitrace-source ${APITRACE_SOURCE_DIR}
                ${CMAKE_CURRENT_SOURCE_DIR}/${TEST_SCRIPT}
        )
        set_tests_properties (cli_${TEST_NAME} PROPERTIES
            ENVIRONMENT "APITRACE_SOURCE_DIR=${APITRACE_SOURCE_DIR};${TEST_ENVIRONMENT}"
        )
    endforeach ()

    # Native Windows gained support for activeCodePage in version 1903.
    if (WIN32 AND NOT CMAKE_CROSSCOMPILING AND
        CMAKE_HOST_SYSTEM_VERSION VERSION_GREATER_EQUAL "10.0.18362")
        set (unicode_trace "${CMAKE_CURRENT_BINARY_DIR}/café-東京.trace")
        configure_file (../traces/fixup-use-recreated.trace "${unicode_trace}" COPYONLY)
        add_test (NAME cli_unicode_path
            COMMAND ${APITRACE_EXECUTABLE} dump --color=never "${unicode_trace}")
        set_tests_properties (cli_unicode_path PROPERTIES
            PASS_REGULAR_EXPRESSION "IFoo::Draw")
    endif ()
endif ()
