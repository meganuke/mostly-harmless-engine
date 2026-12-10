cmake_minimum_required(VERSION 3.20)
project(GameBehaviours LANGUAGES CXX)

# This solution belongs to the game project. It links an engine that is already built.
# It does not configure MostlyHarmlessEngine.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT MH_ENGINE_DIR)
    message(FATAL_ERROR "MH_ENGINE_DIR must point at the MostlyHarmlessEngine checkout")
endif()
if (NOT MH_ENGINE_BUILD)
    set(MH_ENGINE_BUILD "${MH_ENGINE_DIR}/build")
endif()
file(TO_CMAKE_PATH "${MH_ENGINE_DIR}" MH_ENGINE_DIR)
file(TO_CMAKE_PATH "${MH_ENGINE_BUILD}" MH_ENGINE_BUILD)

get_filename_component(MH_PROJECT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "${MH_PROJECT_DIR}" MH_PROJECT_DIR)

set(_mh_host "${MH_ENGINE_BUILD}/mh-behaviour-host.cmake")
if (NOT EXISTS "${_mh_host}")
    message(FATAL_ERROR "Build the engine before this solution. Missing ${_mh_host}")
endif()
include("${_mh_host}")

include("${CMAKE_CURRENT_SOURCE_DIR}/sources.cmake")

add_library(GameBehaviours SHARED ${MH_BEHAVIOUR_SOURCES})
target_include_directories(GameBehaviours PRIVATE
    "${MH_ENGINE_DIR}/Engine/include"
    "${MH_ENGINE_DIR}/Game/src"
    "${MH_PROJECT_DIR}"
    ${MH_BEHAVIOUR_INCLUDES}
)
target_compile_definitions(GameBehaviours PRIVATE
    GAME_BEHAVIOURS_BUILD
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
target_link_libraries(GameBehaviours PRIVATE MostlyHarmless)
if (MSVC)
    target_compile_options(GameBehaviours PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()
set_target_properties(GameBehaviours PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
