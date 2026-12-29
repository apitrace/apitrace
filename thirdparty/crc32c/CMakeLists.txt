add_convenience_library (crc32c EXCLUDE_FROM_ALL
    crc32c.c
)

target_include_directories (crc32c
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)

if (APPLE)
    # The system headers only define these without the underscores, and without
    # them crc32c.hpp assumes big endian
    target_compile_definitions (crc32c PUBLIC
        __LITTLE_ENDIAN=1234
        __BIG_ENDIAN=4321
        __BYTE_ORDER=1234
    )
endif ()
