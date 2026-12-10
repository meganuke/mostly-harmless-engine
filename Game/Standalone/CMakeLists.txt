cmake_minimum_required(VERSION 3.20)
project(MostlyHarmlessStandaloneGame LANGUAGES CXX)

# One project's game as a single executable: the player's own sources and the project's
# behaviours compiled together, so the package carries no GameBehaviours.dll. The editor's
# Build Game configures this for an optimized Windows package; the engine itself is not
# configured here, it is linked as it was last built.
#
#   cmake -S Game/Standalone -B <dir> -DMH_ENGINE_DIR=<checkout> -DMH_PROJECT_DIR=<project>
#   cmake --build <dir> --config Release

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT MH_ENGINE_DIR)
    message(FATAL_ERROR "MH_ENGINE_DIR must point at the MostlyHarmlessEngine checkout")
endif()
if (NOT MH_PROJECT_DIR)
    message(FATAL_ERROR "MH_PROJECT_DIR must point at the game project")
endif()
if (NOT MH_ENGINE_BUILD)
    set(MH_ENGINE_BUILD "${MH_ENGINE_DIR}/build")
endif()
file(TO_CMAKE_PATH "${MH_ENGINE_DIR}" MH_ENGINE_DIR)
file(TO_CMAKE_PATH "${MH_ENGINE_BUILD}" MH_ENGINE_BUILD)
file(TO_CMAKE_PATH "${MH_PROJECT_DIR}" MH_PROJECT_DIR)

set(_mh_host "${MH_ENGINE_BUILD}/mh-behaviour-host.cmake")
if (NOT EXISTS "${_mh_host}")
    message(FATAL_ERROR "Build the engine before this. Missing ${_mh_host}")
endif()
include("${_mh_host}")

if (NOT EXISTS "${MH_PROJECT_DIR}/Behaviours/sources.cmake")
    message(FATAL_ERROR "The project has no Behaviours/sources.cmake")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MH_PROJECT_DIR}/Behaviours/sources.cmake")
include("${MH_PROJECT_DIR}/Behaviours/sources.cmake")

# The window title is part of the executable: main.cpp includes it from this header. The
# title is written as a C string, so quotes and backslashes in it are escaped.
if (NOT DEFINED MH_GAME_TITLE)
    set(MH_GAME_TITLE "")
endif()
set(MH_GAME_TITLE_C "${MH_GAME_TITLE}")
string(REPLACE "\\" "\\\\" MH_GAME_TITLE_C "${MH_GAME_TITLE_C}")
string(REPLACE "\"" "\\\"" MH_GAME_TITLE_C "${MH_GAME_TITLE_C}")
file(WRITE "${CMAKE_BINARY_DIR}/generated/GameTitle.h.in" "#pragma once\n#define MH_GAME_TITLE \"@MH_GAME_TITLE_C@\"\n")
configure_file("${CMAKE_BINARY_DIR}/generated/GameTitle.h.in" "${CMAKE_BINARY_DIR}/generated/GameTitle.h" @ONLY)

set(MH_GAME_SRC "${MH_ENGINE_DIR}/Game/src")
add_executable(Game
    ${MH_GAME_SRC}/main.cpp
    ${MH_GAME_SRC}/CrashReport.cpp
    ${MH_GAME_SRC}/Game.cpp
    ${MH_GAME_SRC}/GameDebug.cpp
    ${MH_GAME_SRC}/DebugHost.cpp
    ${MH_BEHAVIOUR_SOURCES}
)
if (WIN32)
    target_sources(Game PRIVATE "${MH_ENGINE_DIR}/Engine/resources/app.rc")
endif()

target_include_directories(Game PRIVATE
    "${MH_GAME_SRC}"
    "${CMAKE_BINARY_DIR}/generated"
    "${MH_ENGINE_DIR}/Engine/include"
    "${MH_PROJECT_DIR}"
    ${MH_BEHAVIOUR_INCLUDES}
)
# MH_STATIC_BEHAVIOURS: Game.cpp calls registerGameBehaviours itself instead of loading a DLL.
# GAME_BEHAVIOURS_BUILD: the behaviours' sources see their own declarations as they do in the DLL.
target_compile_definitions(Game PRIVATE
    MH_STATIC_BEHAVIOURS
    GAME_BEHAVIOURS_BUILD
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
target_link_libraries(Game PRIVATE MostlyHarmless)
if (WIN32)
    target_link_libraries(Game PRIVATE shell32 ws2_32)
elseif (UNIX AND NOT APPLE)
    # The game finds the engine's libraries beside itself, wherever its folder is copied to.
    # Only that: the folder this was built from must not be written into the game.
    set_target_properties(Game PROPERTIES
        SKIP_BUILD_RPATH OFF
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "$ORIGIN")
    target_link_libraries(Game PRIVATE ${CMAKE_DL_LIBS})
elseif (APPLE)
    # macOS: the same, in its own words.
    set_target_properties(Game PROPERTIES
        SKIP_BUILD_RPATH OFF
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "@loader_path")
endif()
if (MSVC)
    target_compile_options(Game PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()
set_target_properties(Game PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
