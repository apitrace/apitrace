# CMake will throw a cryptic message if an user unwittingly invokes it from
# this directory.
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    message (FATAL_ERROR
        "qapitrace must be built from the top source directory.\n"
        "Read docs/INSTALL.markdown for detailed build instructions."
    )
endif ()

add_compile_definitions (QT_FORCE_ASSERTS QT_DISABLE_DEPRECATED_BEFORE=0x050F00)

# Qt6 debug builds dynamic_cast QObjects that receive private slot calls
# (QtPrivate::assertObjectType), which faults on objects whose vftables were
# emitted without RTTI, so re-enable RTTI for the GUI.
if (MSVC)
    string (REPLACE "/GR-" "/GR" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif ()

add_library (qubjson STATIC
    qubjson.cpp
)
target_include_directories (qubjson PUBLIC ${PROJECT_SOURCE_DIR}/lib/ubjson)
target_link_libraries (qubjson PUBLIC Qt::Widgets)

# Make the Qt DLLs findable when running the test directly via ctest, without
# requiring the user to tweak Path beforehand.
function (set_qt_test_path name)
    if (NOT WIN32)
        return ()
    endif ()
    if (TARGET Qt6::qmake)
        get_target_property (_qmake Qt6::qmake IMPORTED_LOCATION)
    else ()
        get_target_property (_qmake Qt5::qmake IMPORTED_LOCATION)
    endif ()
    if (_qmake)
        get_filename_component (_qt_bin_dir "${_qmake}" DIRECTORY)
        set_property (TEST ${name} APPEND PROPERTY
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_qt_bin_dir}"
        )
    endif ()
endfunction ()

if (BUILD_TESTING)
    add_gtest (qubjson_test qubjson_test.cpp)
    target_link_libraries (qubjson_test PRIVATE qubjson)

    set_qt_test_path (qubjson_test)
endif ()

set(qapitrace_SRCS
   adaptivedoublespinbox.cpp
   apisurface.cpp
   apitrace.cpp
   apicalldelegate.cpp
   apitracecall.cpp
   apitracefilter.cpp
   apitracemodel.cpp
   argumentseditor.cpp
   glsledit.cpp
   imageviewer.cpp
   jumpwidget.cpp
   mainwindow.cpp
   pixelwidget.cpp
   profiledialog.cpp
   profiletablemodel.cpp
   retracer.cpp
   saverthread.cpp
   searchwidget.cpp
   settingsdialog.cpp
   shaderssourcewidget.cpp
   tracedialog.cpp
   traceloader.cpp
   traceprocess.cpp
   trimprocess.cpp
   vertexdatainterpreter.cpp
   leaktracethread.cpp
   graphing/frameaxiswidget.cpp
   graphing/graphwidget.cpp
   graphing/graphaxiswidget.cpp
   graphing/graphview.cpp
   graphing/heatmapview.cpp
   graphing/heatmapverticalaxiswidget.cpp
   graphing/histogramview.cpp
   graphing/timeaxiswidget.cpp
 )

qt_add_resources(qapitrace_SRCS qapitrace.qrc)

set(qapitrace_UIS
   ui/argumentseditor.ui
   ui/imageviewer.ui
   ui/jumpwidget.ui
   ui/mainwindow.ui
   ui/profiledialog.ui
   ui/profilereplaydialog.ui
   ui/retracerdialog.ui
   ui/settings.ui
   ui/tracedialog.ui
   ui/searchwidget.ui
   ui/shaderssourcewidget.ui
   )

set (CMAKE_AUTOMOC ON)

# Silence `Note: No relevant classes found. No output generated.`
set (CMAKE_AUTOMOC_MOC_OPTIONS "-nn")

QT_WRAP_UI (qapitrace_UIS_H ${qapitrace_UIS})

#add_app_icon(qapitrace_SRCS ../icons/hi*-qapitrace.png)

# Everything but main(), to share with the tests
add_library (qapitrace_objects OBJECT ${qapitrace_SRCS} ${qapitrace_UIS_H})

# Both the uic generated headers and the sources (what CMAKE_INCLUDE_CURRENT_DIR
# used to provide), and version.h.  The binary directory goes first so generated
# headers win over any stale copy in the source directory.
target_include_directories (qapitrace_objects PUBLIC
    ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_BINARY_DIR}
)

add_dependencies (qapitrace_objects version)

target_link_libraries (qapitrace_objects PUBLIC
    Qt::Widgets
    qubjson
    image
    common
    Threads::Threads
)

add_executable (qapitrace main.cpp)
target_link_libraries (qapitrace PRIVATE qapitrace_objects)

if (BUILD_TESTING)
    add_executable (mainwindow_test mainwindow_test.cpp)
    target_link_libraries (mainwindow_test PRIVATE qapitrace_objects GTest::GTest)
    # It replays the trace
    add_dependencies (mainwindow_test glretrace)
    add_dependencies (check mainwindow_test)
    add_test (NAME mainwindow_test COMMAND mainwindow_test ${PROJECT_SOURCE_DIR}/tests/traces/glxsimple.trace)
    set_property (TEST mainwindow_test PROPERTY
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:glretrace>"
    )
    if (TRACE_LIBGL)
        set_property (TEST mainwindow_test PROPERTY ENVIRONMENT "TRACE_LIBGL=${TRACE_LIBGL}")
    endif ()
    set_qt_test_path (mainwindow_test)
endif ()

if (WIN32 AND NOT (CMAKE_BUILD_TYPE STREQUAL "Debug"))
    # Use Windows subsystem (i.e., no console).
    set_target_properties (qapitrace PROPERTIES CMAKE_WIN32_EXECUTABLE TRUE)
    if (MSVC)
        # When the Windows subsystem is chosen by default MSVC expects WinMain()
        # entry point, but we rather use plain old main() everywhere.
        target_link_options (qapitrace PRIVATE /ENTRY:mainCRTStartup)
    endif ()
endif ()


########### install files ###############

install (TARGETS qapitrace)
install_pdb (qapitrace TYPE BIN)
#install (FILES qapitrace.desktop DESTINATION ${XDG_APPS_INSTALL_DIR})

# Deployt Qt dependencies
#
# See:
# - http://doc.qt.io/qt-5/windows-deployment.html
#
# XXX: windeployqt can fail if there's weird stuff in the Path env var, so we
# invoke it with a sanitized Path, via `cmake -E env`.
if (WIN32 AND NOT CMAKE_CROSSCOMPILING)
    # http://stackoverflow.com/a/24676432
    if (TARGET Qt6::qmake)
        set (QT_QMAKE_TARGET Qt6::qmake)
    else ()
        set (QT_QMAKE_TARGET Qt5::qmake)
    endif ()
    get_target_property (QT_QMAKE_EXECUTABLE ${QT_QMAKE_TARGET} IMPORTED_LOCATION)
    if (NOT QT_QMAKE_EXECUTABLE)
        get_target_property (QT_QMAKE_EXECUTABLE ${QT_QMAKE_TARGET} IMPORTED_LOCATION_RELEASE)
    endif ()
    get_filename_component (QT_BIN_DIR "${QT_QMAKE_EXECUTABLE}" DIRECTORY)
    find_program (QT_WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${QT_BIN_DIR}")
    if (QT_WINDEPLOYQT_EXECUTABLE)
        file (TO_NATIVE_PATH "${QT_BIN_DIR}" QT_BIN_DIR_NATIVE)
        # It's safer to use `\` separateors in the Path, but we need to escape them
        string (REPLACE "\\" "\\\\" QT_BIN_DIR_NATIVE "${QT_BIN_DIR_NATIVE}")

        # windeployqt needs VCINSTALLDIR to copy MSVC Runtime files, but it's
        # usually not define with MSBuild builds.
        if (DEFINED ENV{VCINSTALLDIR})
            set (VCINSTALLDIR "$ENV{VCINSTALLDIR}" CACHE PATH "VC installation directory")
        elseif (MSVC14)
            # https://developercommunity.visualstudio.com/solutions/21956/view.html
            get_filename_component (VSINSTALLDIR [HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Microsoft\\VisualStudio\\SxS\\VS7;15.0] REALPATH CACHE)
            if (IS_DIRECTORY "${VSINSTALLDIR}")
                set (VCINSTALLDIR "${VSINSTALLDIR}/VC" CACHE PATH "VC installation directory")
            endif ()
        else ()
            message (FATAL_ERROR "Unsupported MSVC version ${MSVC_VERSION}")
        endif ()
        message (STATUS "VCINSTALLDIR: ${VCINSTALLDIR}")

        install (CODE "
            message (STATUS \"Running Qt Deploy Tool...\")
            if (CMAKE_INSTALL_CONFIG_NAME STREQUAL \"Debug\")
                list (APPEND QT_WINDEPLOYQT_FLAGS --debug)
            else ()
                list (APPEND QT_WINDEPLOYQT_FLAGS --release)
            endif ()
            execute_process (COMMAND
                \"${CMAKE_COMMAND}\" -E env
                \"Path=${QT_BIN_DIR_NATIVE};\$ENV{SystemRoot}\\\\System32;\$ENV{SystemRoot}\"
                \"VCINSTALLDIR=${VCINSTALLDIR}\"
                \"${QT_WINDEPLOYQT_EXECUTABLE}\"
                \${QT_WINDEPLOYQT_FLAGS}
                \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/qapitrace.exe\"
            )
        ")
    endif ()
endif ()
