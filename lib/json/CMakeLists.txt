add_library (json STATIC
    json.hpp
    json.cpp
)

target_include_directories (json
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)

if (BUILD_TESTING)
    add_gtest (json_test json_test.cpp)
    target_link_libraries (json_test PRIVATE json)
endif ()
