# - try to find DirectX include directories
#
# Once done this will define:
#
#  DirectX_XYZ_INCLUDE_FOUND - system has the include for the XYZ API
#  DirectX_XYZ_INCLUDE_DIR   - include directory for the XYZ API
#
# Where XYZ can be any of:
#
#  DDRAW
#  D3D
#  D3D8
#  D3D9
#  D3D10
#  D3D10_1
#  D3D11
#  D3D11_1
#  D3D11_2
#  D2D1
#


include (CheckIncludeFileCXX)


if (WIN32)

    # Find a header in the Windows SDK, or MinGW's equivalent
    macro (find_winsdk_header var_name header)
        set (include_dir_var "DirectX_${var_name}_INCLUDE_DIR")
        set (include_found_var "DirectX_${var_name}_INCLUDE_FOUND")
        check_include_file_cxx (${header} ${include_found_var})
        set (${include_dir_var})
        mark_as_advanced (${include_found_var})
    endmacro ()

    find_winsdk_header  (D3D     d3d.h)

    # The Windows SDK doesn't have D3D8 headers, and MinGW's are incomplete
    set (DirectX_D3D8_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/../thirdparty/dxsdk_aug2007)
    set (DirectX_D3D8_INCLUDE_FOUND TRUE)
    mark_as_advanced (DirectX_D3D8_INCLUDE_FOUND)

    find_winsdk_header  (D3D9    d3d9.h)

    find_winsdk_header  (D3D11_4 d3d11_4.h)

    find_winsdk_header  (D2D1_1  d2d1_1.h)

endif ()
