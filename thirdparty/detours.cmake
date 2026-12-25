# Microsoft Detours -- inline API hooking

# Only the core, native-arch sources are needed for in-process
# DetourAttach()/DetourDetach().  The disolXXX.cpp files build offline
# cross-architecture disassemblers used by Detours' binary rewriting tools,
# which apitrace doesn't use.
add_convenience_library (detours STATIC EXCLUDE_FROM_ALL
    detours/src/creatwth.cpp
    detours/src/detours.cpp
    detours/src/disasm.cpp
    detours/src/image.cpp
    detours/src/modules.cpp
)

target_include_directories (detours SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/detours/src
)

if (NOT MSVC)
    target_compile_options (detours PRIVATE
        -Wno-unused-parameter
        -Wno-unused-variable
        -Wno-unknown-pragmas
    )
endif ()

target_optimize (detours)

# Detours' ARM64 disassembly uses Microsoft's integer literal suffixes (e.g.,
# ui64), which Clang only accepts with -fms-extensions
if (CMAKE_CXX_COMPILER_ID MATCHES Clang)
    target_compile_options (detours PRIVATE -fms-extensions)
endif ()

install (
    FILES "detours/LICENSE.md"
    DESTINATION ${DOC_INSTALL_DIR}
    RENAME LICENSE-detours.txt
)

if (NOT MSVC)
    # Detours writes unaligned x86 instruction operands on purpose
    target_compile_options (detours PRIVATE -fno-sanitize=alignment)
endif ()
