include_directories (
    ${CMAKE_CURRENT_SOURCE_DIR}/../d3dcommon
    ${DirectX_D3D8_INCLUDE_DIR}
)

if (MSVC)
    # The D3D8 SDK import library is not installed with Visual Studio, so create it from d3d8.def
    # (the system d3d8.dll).  CMAKE_AR is lib.exe with the MSVC generators.
    set (d3d8_import ${CMAKE_CURRENT_BINARY_DIR}/d3d8.lib)
    add_custom_command (
        OUTPUT ${d3d8_import}
        COMMAND ${CMAKE_AR} /nologo /machine:x86 /def:${CMAKE_CURRENT_SOURCE_DIR}/d3d8.def /out:${d3d8_import}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/d3d8.def
        VERBATIM
    )
    add_custom_target (d3d8_import DEPENDS ${d3d8_import})
    link_libraries (${d3d8_import})
    # The header declares Direct3DCreate8 WINAPI (__stdcall), so the object references _Direct3DCreate8@4,
    # which the import library provides under its undecorated name
    add_link_options (/ALTERNATENAME:_Direct3DCreate8@4=_Direct3DCreate8)
else ()
    link_libraries (
        ${DirectX_D3D8_LIBRARY}
    )
endif ()

set (api d3d8)

set (targets
    map_cubemap
    map_nested
    map_readonly
    tex_readonly
    tri
    tri_pp
)

foreach (target ${targets})
    add_executable (${api}_${target} ${target}.cpp)
    set_target_properties (${api}_${target} PROPERTIES OUTPUT_NAME ${target})
    if (MSVC)
        add_dependencies (${api}_${target} d3d8_import)
    endif ()

    if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${target}.ref.txt)
        add_app_test(
            NAME ${api}_${target}
            TARGET ${api}_${target}
            REF ${target}.ref.txt
        )
    endif ()
endforeach (target)

