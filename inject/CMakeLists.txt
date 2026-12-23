set (CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})

add_library (injectee_iat MODULE
    injectee_iat.cpp
)
target_link_libraries (injectee_iat PRIVATE
    advapi32
)
set_target_properties (injectee_iat PROPERTIES
    PREFIX ""
)
if (MSVC)
    target_link_options (injectee_iat PRIVATE "/ENTRY:DllMainStartup")
else ()
    if (CMAKE_SIZEOF_VOID_P EQUAL 4)
        target_link_options (injectee_iat PRIVATE "-Wl,--entry=_DllMainStartup@12")
    else ()
        target_link_options (injectee_iat PRIVATE "-Wl,--entry=DllMainStartup")
    endif ()
endif ()
install (TARGETS injectee_iat LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR})
install_pdb (injectee_iat TYPE BIN)

if (HAVE_DETOURS)
    add_library (injectee_detours MODULE
        injectee_detours.cpp
    )
    set_target_properties (injectee_detours PROPERTIES
        PREFIX ""
    )
    if (MSVC)
        target_link_options (injectee_detours PRIVATE "/ENTRY:DllMainStartup")
    else ()
        if (CMAKE_SIZEOF_VOID_P EQUAL 4)
            target_link_options (injectee_detours PRIVATE "-Wl,--entry=_DllMainStartup@12")
        else ()
            target_link_options (injectee_detours PRIVATE "-Wl,--entry=DllMainStartup")
        endif ()
    endif ()
    target_link_libraries (injectee_detours PRIVATE
        os
        advapi32
        detours
    )
    install (TARGETS injectee_detours LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR})
    install_pdb (injectee_detours TYPE BIN)
endif ()

add_executable (injector
    injector.cpp
)
set_target_properties (injector PROPERTIES
    OUTPUT_NAME inject
)
target_link_libraries (injector PRIVATE
    os
    getopt
    devcon
    psapi
    advapi32
)
install (TARGETS injector)
install_pdb (injector TYPE BIN)

# Without the C runtime (see preloader.cpp), hence without ASan either.
if (NOT ENABLE_ASAN)
    add_executable (preloader
        preloader.cpp
    )
    target_link_libraries (preloader PRIVATE kernel32)
    # Stay clear of the addresses programs are usually linked at
    if (CMAKE_SIZEOF_VOID_P EQUAL 4)
        set (preloader_base 0x60000000)
    else ()
        set (preloader_base 0x160000000)
    endif ()
    if (MSVC)
        # The static C runtime, for memset() and the like, but with our own
        # entry point, so it's never initialized.
        set_target_properties (preloader PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
        target_compile_options (preloader PRIVATE /GS-)
        # The C runtime's own entry points are what pulls these in otherwise
        target_link_libraries (preloader PRIVATE
            libvcruntime$<$<CONFIG:Debug>:d>
            libucrt$<$<CONFIG:Debug>:d>
        )
        target_link_options (preloader PRIVATE
            /ENTRY:preloaderStartup
            /SUBSYSTEM:CONSOLE
            /BASE:${preloader_base}
            /STACK:8388608
        )
    else ()
        target_compile_options (preloader PRIVATE
            -fno-builtin
            # Exceptions can't be dispatched past our frame otherwise
            -fasynchronous-unwind-tables
            -fno-exceptions
            -fno-rtti
            -fno-stack-protector
            -fno-threadsafe-statics
            -fno-profile-arcs
            -fno-test-coverage
        )
        if (CMAKE_CXX_COMPILER_ID STREQUAL GNU)
            # Don't replace loops with calls to memset() and the like
            target_compile_options (preloader PRIVATE -fno-tree-loop-distribute-patterns)
        endif ()
        if (CMAKE_SIZEOF_VOID_P EQUAL 4)
            set (preloader_entry _preloaderStartup@0)
        else ()
            set (preloader_entry preloaderStartup)
        endif ()
        target_link_options (preloader PRIVATE
            -nostdlib
            -Wl,--entry=${preloader_entry}
            -Wl,--image-base,${preloader_base}
            -Wl,--stack,8388608
        )
    endif ()
    install (TARGETS preloader)
    install_pdb (preloader TYPE BIN)
endif ()
