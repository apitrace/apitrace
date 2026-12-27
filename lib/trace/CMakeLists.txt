add_convenience_library (common
    trace_callset.cpp
    trace_dump.cpp
    trace_fast_callset.cpp
    trace_file.cpp
    trace_file_read.cpp
    trace_file_zlib.cpp
    trace_file_brotli.cpp
    trace_file_snappy.cpp
    trace_file_zstd.cpp
    trace_file_zstd_seekable.cpp
    trace_format.hpp
    trace_model.cpp
    trace_overlap.cpp
    trace_parser.cpp
    trace_parser_flags.cpp
    trace_parser_loop.cpp
    trace_writer.cpp
    trace_writer_local.cpp
    trace_writer_model.cpp
    trace_profiler.cpp
    trace_option.cpp
    trace_ostream_snappy.cpp
    trace_ostream_zlib.cpp
    trace_ostream_zstd.cpp
)

target_include_directories (common
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${PROJECT_SOURCE_DIR}/thirdparty
)

target_link_libraries (common PUBLIC
    guids
    highlight
    os
    Snappy::snappy
    ZLIB::ZLIB
    PkgConfig::BROTLIDEC
    PkgConfig::ZSTD
    zstd_seekable
)

if (BUILD_TESTING)
    add_gtest (trace_parser_flags_test trace_parser_flags_test.cpp)
    target_link_libraries (trace_parser_flags_test PRIVATE common)
    add_gtest (trace_parser_test trace_parser_test.cpp)
    target_link_libraries (trace_parser_test PRIVATE common PkgConfig::BROTLIENC)
    add_gtest (trace_overlap_test trace_overlap_test.cpp)
    target_link_libraries (trace_overlap_test PRIVATE common)
endif ()
