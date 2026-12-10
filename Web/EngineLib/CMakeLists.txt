cmake_minimum_required(VERSION 3.20)
project(MostlyHarmlessWebEngine LANGUAGES C CXX)

# The engine for the browser, compiled once, optimized: libMostlyHarmlessWeb.a and libJolt.a
# in <engine>/build/web/lib. A distribution carries those two files in place of the engine's
# sources, and a project's web build links them (Web/CMakeLists.txt, MH_WEB_PREBUILT).
# Configure with emcmake, as the editor does for Editor.exe --build-web-engine.
#
# A player linked against them must be built with the same emsdk: the version is written
# beside the libraries, in emsdk-version.txt.

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure Web/EngineLib with emcmake.")
endif()
if(NOT MH_ENGINE_DIR)
    get_filename_component(MH_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
file(TO_CMAKE_PATH "${MH_ENGINE_DIR}" MH_ENGINE_DIR)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

include("${MH_ENGINE_DIR}/Web/engine.cmake")

add_library(MostlyHarmlessWeb STATIC ${MH_ENGINE_SOURCES})
target_include_directories(MostlyHarmlessWeb PRIVATE ${MH_ENGINE_INCLUDES})
target_compile_options(MostlyHarmlessWeb PRIVATE -fexceptions -O2 ${MH_WEB_PORT_FLAGS})
target_link_libraries(MostlyHarmlessWeb PRIVATE Jolt)

set(MH_WEB_LIB_DIR "${MH_ENGINE_DIR}/build/web/lib")
set_target_properties(MostlyHarmlessWeb Jolt PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${MH_WEB_LIB_DIR}")
file(MAKE_DIRECTORY "${MH_WEB_LIB_DIR}")
file(WRITE "${MH_WEB_LIB_DIR}/emsdk-version.txt" "${EMSCRIPTEN_VERSION}\n")
