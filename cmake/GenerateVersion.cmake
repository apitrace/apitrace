# git archive replaces this file's placeholder with the version, see
# .gitattributes.  Takes precedence over everything else, which would describe
# the repository or the workflow that is building the archive, not apitrace.
file (STRINGS "${CMAKE_CURRENT_LIST_DIR}/ArchiveVersion.txt" ARCHIVE_VERSION LIMIT_COUNT 1)

# https://docs.github.com/en/actions/reference/environment-variables#default-environment-variables
if (ARCHIVE_VERSION AND NOT ARCHIVE_VERSION MATCHES "[$%]")
    set (APITRACE_VERSION "${ARCHIVE_VERSION}")
elseif ("$ENV{GITHUB_ACTIONS}" STREQUAL "true")
    if ("$ENV{GITHUB_REF}" MATCHES [[^refs/tags/([^/]*)$]])
        set (APITRACE_VERSION "${CMAKE_MATCH_1}")
    else ()
        # Git describe doesn't work with shallow clones
        string (SUBSTRING "$ENV{GITHUB_SHA}" 0 8 GIT_SHORT_SHA)
        set (APITRACE_VERSION "git-${GIT_SHORT_SHA} $ENV{GITHUB_SERVER_URL}/$ENV{GITHUB_REPOSITORY}/actions/runs/$ENV{GITHUB_RUN_ID}")
    endif ()
elseif (GIT_EXECUTABLE)
    get_filename_component (SRC_DIR ${SRC} DIRECTORY)
    # Generate a git-describe version string from Git repository tags
    execute_process (
        COMMAND "${GIT_EXECUTABLE}" describe --tags --dirty --match "*"
        WORKING_DIRECTORY ${SRC_DIR}
        OUTPUT_VARIABLE GIT_DESCRIBE_VERSION
        RESULT_VARIABLE GIT_DESCRIBE_ERROR_CODE
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if (NOT GIT_DESCRIBE_ERROR_CODE)
        set (APITRACE_VERSION "${GIT_DESCRIBE_VERSION}")
    endif ()
endif ()

if (NOT DEFINED APITRACE_VERSION)
    set (APITRACE_VERSION 0.0-unknown)
    message (WARNING "Failed to determine APITRACE_VERSION. Using default version \"${APITRACE_VERSION}\".")
endif ()

# propagate version into header
configure_file (${SRC} ${DST} @ONLY)
