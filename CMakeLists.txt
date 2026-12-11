cmake_minimum_required(VERSION 3.25)
project(MudletInstaller VERSION 0.1 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(QT_STATIC ON)
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")

    # Enable static runtime linking (GCC/MinGW)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -static -static-libgcc -static-libstdc++")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -Wl,--gc-sections")

endif()

# Explicitly prevent CMake from finding system Qt6 when we want static build
if(WIN32 AND DEFINED CMAKE_PREFIX_PATH)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
    set(QT_NO_CMAKE_PACKAGE_CACHE ON)
endif()


find_package(QT NAMES Qt6 REQUIRED COMPONENTS Core Widgets Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Widgets Network)

# Try to find StateMachine module
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS StateMachine)

find_package(Qt6LinguistTools QUIET)

if(NOT Qt6LinguistTools_FOUND)
    message(STATUS "Qt6LinguistTools not found in static build, trying system installation...")
    # If not found, try to find it in the system installation
    find_path(Qt6LinguistTools_DIR
        NAMES Qt6LinguistToolsConfig.cmake
        PATHS
            /mingw64/lib/cmake/Qt6LinguistTools
            /mingw64/share/cmake/Qt6LinguistTools
        NO_DEFAULT_PATH
    )
    if(Qt6LinguistTools_DIR)
        find_package(Qt6LinguistTools PATHS ${Qt6LinguistTools_DIR} NO_DEFAULT_PATH)
    endif()
endif()

if(Qt6LinguistTools_FOUND)
    message(STATUS "Found Qt6LinguistTools at: ${Qt6LinguistTools_DIR}")
else()
    message(WARNING "Qt6LinguistTools not found - translations will be disabled")
endif()


set(TS_FILES MudletInstaller_en_US.ts)
set(PROJECT_SOURCES
        main.cpp
        MudletInstaller.h
        MudletInstaller.cpp
        ${TS_FILES}
)

qt_add_executable(MudletInstaller
    MANUAL_FINALIZATION
    ${PROJECT_SOURCES}
)

# Add resources
qt_add_resources(RESOURCES resources.qrc)
target_sources(MudletInstaller PRIVATE ${RESOURCES})

# Link Qt libraries
target_link_libraries(MudletInstaller PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::StateMachine
)


# A game can have its own icons in icons/, named after it as CI names its
# build: its name in GameList.txt with only letters, digits, '_' and '-' kept.
# Windows uses <game>.ico and macOS <game>.icns, for the launcher and for the
# shortcut or app it makes for the game; Linux uses <game>.png, for the
# launcher, which CI/package-linux.sh picks up. Without one, the launcher has
# Mudlet's icon, and makes no shortcut or app.
set(LAUNCHER_GAME "" CACHE STRING "Game the launcher is built for, as CI names its build")

if(WIN32)
    # SignPath's artifact configuration requires every launcher to carry a
    # product name and version, so CI passes in the release's version.
    set(LAUNCHER_VERSION "0.0.0" CACHE STRING "Launcher version as X.Y.Z")
    if(NOT LAUNCHER_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
        message(FATAL_ERROR "LAUNCHER_VERSION must be X.Y.Z, got '${LAUNCHER_VERSION}'")
    endif()
    set(LAUNCHER_VERSION_MAJOR ${CMAKE_MATCH_1})
    set(LAUNCHER_VERSION_MINOR ${CMAKE_MATCH_2})
    set(LAUNCHER_VERSION_PATCH ${CMAKE_MATCH_3})

    set(LAUNCHER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icons/mudlet.ico")
    if(LAUNCHER_GAME AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icons/${LAUNCHER_GAME}.ico")
        set(LAUNCHER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icons/${LAUNCHER_GAME}.ico")
        # also bundled, for the launcher to give the game's shortcut, which it
        # makes only if this is there
        set_source_files_properties("${LAUNCHER_ICON}" PROPERTIES QT_RESOURCE_ALIAS "resources/game.ico")
        qt_add_resources(MudletInstaller "game_icon" PREFIX "/" FILES "${LAUNCHER_ICON}")
    endif()
    message(STATUS "Launcher icon: ${LAUNCHER_ICON}")

    configure_file(MudletInstaller.rc.in "${CMAKE_CURRENT_BINARY_DIR}/MudletInstaller.rc" @ONLY)
    target_sources(MudletInstaller PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/MudletInstaller.rc"
        GameShortcut.h
        GameShortcut.cpp
    )
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/MudletInstaller.rc" PROPERTIES OBJECT_DEPENDS "${LAUNCHER_ICON}")

    if(DEFINED ENV{MINGW_PREFIX})
        # MINGW_PREFIX should be set by GHA
        set(MSYS2_LIB_PATH "$ENV{MINGW_PREFIX}/lib")
        message(STATUS "Using MINGW_PREFIX: ${MSYS2_LIB_PATH}")
    elseif(DEFINED ENV{MSYSTEM_PREFIX})
        # MSYSTEM_PREFIX is another MSYS2 environment variable
        set(MSYS2_LIB_PATH "$ENV{MSYSTEM_PREFIX}/lib")
        message(STATUS "Using MSYSTEM_PREFIX: ${MSYS2_LIB_PATH}")
    elseif(EXISTS "D:/a/_temp/msys64/mingw64/lib")
        # GHA path (D: drive)
        set(MSYS2_LIB_PATH "D:/a/_temp/msys64/mingw64/lib")
        message(STATUS "Using GitHub Actions D: path: ${MSYS2_LIB_PATH}")
    elseif(EXISTS "C:/a/_temp/msys64/mingw64/lib")
        # GHA path (C: drive)
        set(MSYS2_LIB_PATH "C:/a/_temp/msys64/mingw64/lib")
        message(STATUS "Using GitHub Actions C: path: ${MSYS2_LIB_PATH}")
    elseif(EXISTS "C:/msys64/mingw64/lib")
        # Local MSYS2 installation
        set(MSYS2_LIB_PATH "C:/msys64/mingw64/lib")
        message(STATUS "Using local MSYS2 path: ${MSYS2_LIB_PATH}")
    else()
        # Fallback: detect from compiler path
        get_filename_component(COMPILER_DIR ${CMAKE_CXX_COMPILER} DIRECTORY)
        get_filename_component(MSYS2_ROOT ${COMPILER_DIR} DIRECTORY)
        get_filename_component(MSYS2_ROOT ${MSYS2_ROOT} DIRECTORY)
        set(MSYS2_LIB_PATH "${MSYS2_ROOT}/lib")
        message(STATUS "Detected MSYS2 lib path from compiler: ${MSYS2_LIB_PATH}")
    endif()
    
    # Verify the path exists and contains expected libraries
    if(NOT EXISTS "${MSYS2_LIB_PATH}")
        message(WARNING "MSYS2 lib path does not exist: ${MSYS2_LIB_PATH}")
    endif()
    
    message(STATUS "Using MSYS2 lib path: ${MSYS2_LIB_PATH}")
    
    # Verify the libraries exist
    if(NOT EXISTS "${MSYS2_LIB_PATH}/libbz2.a")
        message(FATAL_ERROR "libbz2.a not found at ${MSYS2_LIB_PATH}/libbz2.a")
    endif()
    if(NOT EXISTS "${MSYS2_LIB_PATH}/libbrotlicommon.a")
        message(FATAL_ERROR "libbrotlicommon.a not found at ${MSYS2_LIB_PATH}/libbrotlicommon.a")
    endif()
    if(NOT EXISTS "${MSYS2_LIB_PATH}/libzstd.a")
        message(FATAL_ERROR "libzstd.a not found at ${MSYS2_LIB_PATH}/libzstd.a")
    endif()

    # Don't link libraries early - let Qt's dependencies handle them
    # Just ensure they're available at the end with --whole-archive
    target_link_options(MudletInstaller PRIVATE
        "LINKER:--whole-archive"
        "LINKER:${MSYS2_LIB_PATH}/libbz2.a"
        "LINKER:${MSYS2_LIB_PATH}/libbrotlicommon.a"
        "LINKER:${MSYS2_LIB_PATH}/libzstd.a"
        "LINKER:${MSYS2_LIB_PATH}/libmd4c.a"
        "LINKER:--no-whole-archive"
    )

    # Only link Windows system libraries
    target_link_libraries(MudletInstaller PRIVATE
        ws2_32 winmm imm32 wtsapi32 dwmapi uxtheme
        rpcrt4 crypt32 secur32 ole32 oleaut32 uuid
        advapi32 shell32 user32 kernel32 gdi32 comdlg32 winspool
    )
endif()


message(STATUS
    "Project Version: ${PROJECT_VERSION}\n"
    "Project Version Major: ${PROJECT_VERSION_MAJOR}\n"
    "Project Version Minor: ${PROJECT_VERSION_MINOR}"
)

set_target_properties(MudletInstaller PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE_LONG_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME MudletInstaller
    MACOSX_BUNDLE_GUI_IDENTIFIER org.mudlet.installer
    WIN32_EXECUTABLE TRUE
)

if(APPLE)
    set(LAUNCHER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/mudlet.icns")
    if(LAUNCHER_GAME AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icons/${LAUNCHER_GAME}.icns")
        set(LAUNCHER_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icons/${LAUNCHER_GAME}.icns")
        # for the launcher to give the game's app, which it makes only if this
        # is set
        target_compile_definitions(MudletInstaller PRIVATE LAUNCHER_GAME_ICON="${LAUNCHER_GAME}.icns")
    endif()
    message(STATUS "Launcher icon: ${LAUNCHER_ICON}")
    get_filename_component(LAUNCHER_ICON_NAME "${LAUNCHER_ICON}" NAME)

    target_sources(MudletInstaller PRIVATE
        "${LAUNCHER_ICON}"
        GameShortcut.h
        GameShortcutMac.cpp
    )
    set_source_files_properties("${LAUNCHER_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(MudletInstaller PROPERTIES MACOSX_BUNDLE_ICON_FILE "${LAUNCHER_ICON_NAME}")
endif()

include(GNUInstallDirs)
install(TARGETS MudletInstaller
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(MudletInstaller)
endif()
