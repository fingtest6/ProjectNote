cmake_minimum_required(VERSION 3.16)

project(ProjectNote VERSION 0.1 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network LinguistTools)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network LinguistTools)

set(TS_FILES ProjectNote_zh_CN.ts)

set(APP_RESOURCES
    resources/app.qrc
)
if(WIN32)
    list(APPEND APP_RESOURCES resources/app.rc)
endif()

set(PROJECT_SOURCES
    main.cpp
    ${APP_RESOURCES}
    src/theme/ThemeTokens.h
    src/theme/ThemeTokens.cpp
    src/theme/MarkdownHighlighter.h
    src/theme/MarkdownHighlighter.cpp
    src/storage/NoteTypes.h
    src/storage/StorageManager.h
    src/storage/StorageManager.cpp
    src/sync/LanSyncManager.h
    src/sync/LanSyncManager.cpp
    src/sync/WebSyncManager.h
    src/sync/WebSyncManager.cpp
    src/ui/VectorIcons.h
    src/ui/UiFx.h
    src/ui/UiFx.cpp
    src/ui/BoardWidgets.h
    src/ui/BoardWidgets.cpp
    src/ui/InWindowModalOverlay.h
    src/ui/InWindowModalOverlay.cpp
    src/ui/NoteCardWidget.h
    src/ui/NoteCardWidget.cpp
    src/ui/NoteEditor.h
    src/ui/NoteEditor.cpp
    src/ui/BoardOverlays.h
    src/ui/BoardOverlays.cpp
    src/ui/StickyNotesMainWindow.h
    src/ui/StickyNotesMainWindow.cpp
    ${TS_FILES}
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    if(COMMAND qt_policy)
        qt_policy(SET QTP0002 NEW)
    endif()
    qt_add_executable(ProjectNote
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
    )
    qt_create_translation(QM_FILES ${CMAKE_SOURCE_DIR} ${TS_FILES})
else()
    add_executable(ProjectNote ${PROJECT_SOURCES})
    qt5_create_translation(QM_FILES ${CMAKE_SOURCE_DIR} ${TS_FILES})
endif()

target_include_directories(ProjectNote PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/theme
    ${CMAKE_CURRENT_SOURCE_DIR}/src/storage
    ${CMAKE_CURRENT_SOURCE_DIR}/src/sync
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
)

target_link_libraries(ProjectNote PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
)

if(WIN32)
    target_link_libraries(ProjectNote PRIVATE dwmapi)
endif()

include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
if(ipo_supported)
    set_property(TARGET ProjectNote PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
endif()

if(MSVC)
    target_compile_options(ProjectNote PRIVATE $<$<CONFIG:Release>:/O2 /GL>)
    target_link_options(ProjectNote PRIVATE $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ProjectNote PRIVATE $<$<CONFIG:Release>:-O3 -ffunction-sections -fdata-sections>)
    target_link_options(ProjectNote PRIVATE $<$<CONFIG:Release>:-Wl,--gc-sections -s>)
endif()

if(ANDROID)
    set_target_properties(ProjectNote PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_PACKAGE_NAME "top.rdu.stzr.projectnote"
        QT_ANDROID_VERSION_CODE 1
        QT_ANDROID_VERSION_NAME "0.1.0"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 36
        QT_ANDROID_COMPILE_SDK_VERSION 36
    )
endif()

if(${QT_VERSION} VERSION_LESS 6.1.0)
    set(BUNDLE_ID_OPTION MACOSX_BUNDLE_GUI_IDENTIFIER com.example.ProjectNote)
endif()
set_target_properties(ProjectNote PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS ProjectNote
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(ProjectNote)
endif()

if(WIN32 AND NOT ANDROID AND TARGET Qt6::qmake)
    get_target_property(_qt_qmake_exe Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin_dir "${_qt_qmake_exe}" DIRECTORY)
    find_program(_windeployqt_exe windeployqt HINTS "${_qt_bin_dir}")
    if(_windeployqt_exe)
        add_custom_command(TARGET ProjectNote POST_BUILD
            COMMAND "${_windeployqt_exe}"
                "$<IF:$<CONFIG:Debug>,--debug,--release>"
                --no-system-d3d-compiler
                "$<TARGET_FILE:ProjectNote>"
            COMMENT "Deploying Qt and compiler runtime DLLs for ProjectNote..."
            VERBATIM
        )
    endif()
endif()
