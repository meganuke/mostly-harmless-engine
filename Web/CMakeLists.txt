cmake_minimum_required(VERSION 3.20)
project(MostlyHarmlessWebPlayer LANGUAGES C CXX)

# The open project's web player. Configure with emcmake. The vs2026 preset does
# not build this target.

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Configure Web with emcmake. The Windows preset does not build this target.")
endif()

if(NOT MH_ENGINE_DIR)
    message(FATAL_ERROR "MH_ENGINE_DIR must point at the MostlyHarmlessEngine checkout")
endif()
if(NOT MH_PROJECT_DIR)
    message(FATAL_ERROR "MH_PROJECT_DIR must point at the open project")
endif()
file(TO_CMAKE_PATH "${MH_ENGINE_DIR}" MH_ENGINE_DIR)
file(TO_CMAKE_PATH "${MH_PROJECT_DIR}" MH_PROJECT_DIR)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT EXISTS "${MH_PROJECT_DIR}/Behaviours/sources.cmake")
    message(FATAL_ERROR "The project has no Behaviours/sources.cmake")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MH_PROJECT_DIR}/Behaviours/sources.cmake")
include("${MH_PROJECT_DIR}/Behaviours/sources.cmake")

set(MH_WEB_OPTIMIZE "dev" CACHE STRING "dev or prod")
if(NOT MH_PAGE_TITLE)
    set(MH_PAGE_TITLE "Mostly Harmless")
endif()
set(MH_PAGE_TITLE_HTML "${MH_PAGE_TITLE}")
string(REPLACE "&" "&amp;" MH_PAGE_TITLE_HTML "${MH_PAGE_TITLE_HTML}")
string(REPLACE "<" "&lt;" MH_PAGE_TITLE_HTML "${MH_PAGE_TITLE_HTML}")
string(REPLACE ">" "&gt;" MH_PAGE_TITLE_HTML "${MH_PAGE_TITLE_HTML}")
string(REPLACE "\"" "&quot;" MH_PAGE_TITLE_HTML "${MH_PAGE_TITLE_HTML}")
if(MH_PAGE_ICON)
    set(MH_FAVICON_HTML "<link rel=\"icon\" type=\"image/png\" href=\"favicon.png\">")
else()
    set(MH_FAVICON_HTML "")
endif()
# The frame the page shows while the game loads. The game sets the canvas to the project's
# resolution when it starts, so these only keep the page from jumping.
if(NOT MH_PAGE_WIDTH MATCHES "^[1-9][0-9]*$")
    set(MH_PAGE_WIDTH 1280)
endif()
if(NOT MH_PAGE_HEIGHT MATCHES "^[1-9][0-9]*$")
    set(MH_PAGE_HEIGHT 720)
endif()
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/shell.html.in" "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)


# The engine comes one of two ways. With its sources (a checkout), they are compiled into the
# player, so a change to the engine is in the next build. Without them (a distribution), or
# when asked with MH_WEB_PREBUILT, the player links the library that
# Web/EngineLib built once: build/web/lib/libMostlyHarmlessWeb.a and libJolt.a.
set(MH_WEB_LIB_DIR "${MH_ENGINE_DIR}/build/web/lib")
option(MH_WEB_PREBUILT "Link the prebuilt engine library instead of compiling the engine" OFF)
if(NOT EXISTS "${MH_ENGINE_DIR}/Engine/src/Scene.cpp")
    set(MH_WEB_PREBUILT ON)
endif()
if(MH_WEB_PREBUILT)
    if(NOT EXISTS "${MH_WEB_LIB_DIR}/libMostlyHarmlessWeb.a" OR NOT EXISTS "${MH_WEB_LIB_DIR}/libJolt.a")
        message(FATAL_ERROR "The engine library for the web was not found in ${MH_WEB_LIB_DIR}. Build it once with Editor.exe --build-web-engine.")
    endif()
    set(MH_ENGINE_SOURCES "")
    set(MH_ENGINE_INCLUDES
        "${MH_ENGINE_DIR}/Engine/include"
        "${MH_ENGINE_DIR}/build/_deps/json-src/include"
    )
    set(MH_WEB_PORT_FLAGS
        "SHELL:--use-port=emdawnwebgpu"
        "SHELL:--use-port=freetype"
        "SHELL:--use-port=harfbuzz"
    )
else()
    include("${CMAKE_CURRENT_SOURCE_DIR}/engine.cmake")
endif()

add_executable(Player
    src/main.cpp
    ${MH_ENGINE_SOURCES}
    ${MH_ENGINE_DIR}/Game/src/Game.cpp
    ${MH_ENGINE_DIR}/Game/src/GameDebug.cpp
    ${MH_ENGINE_DIR}/Game/src/DebugHostWeb.cpp
    ${MH_BEHAVIOUR_SOURCES}
)
set_target_properties(Player PROPERTIES OUTPUT_NAME "index" SUFFIX ".html")

target_include_directories(Player PRIVATE
    ${MH_ENGINE_INCLUDES}
    "${MH_ENGINE_DIR}/Game/src"
    "${MH_PROJECT_DIR}"
    ${MH_BEHAVIOUR_INCLUDES}
)

target_compile_definitions(Player PRIVATE
    GAME_BEHAVIOURS_BUILD
)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}/shell.html" MH_SHELL_PATH)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/pre.js" MH_PRE_JS)

set(MH_WEB_OPT_FLAGS "-O1" "-g1")
set(MH_WEB_LINK_ASSERTIONS "-sASSERTIONS=1")
if(MH_WEB_OPTIMIZE STREQUAL "prod")
    set(MH_WEB_OPT_FLAGS "-O2")
    set(MH_WEB_LINK_ASSERTIONS "-sASSERTIONS=0")
endif()

target_compile_options(Player PRIVATE
    -fexceptions
    ${MH_WEB_OPT_FLAGS}
    "SHELL:--use-port=emdawnwebgpu"
    "SHELL:--use-port=freetype"
    "SHELL:--use-port=harfbuzz"
)

target_link_options(Player PRIVATE
    -fexceptions
    ${MH_WEB_OPT_FLAGS}
    "SHELL:--use-port=emdawnwebgpu"
    "SHELL:--use-port=freetype"
    "SHELL:--use-port=harfbuzz"
    "SHELL:-sALLOW_MEMORY_GROWTH=1"
    "SHELL:-sINITIAL_MEMORY=134217728"
    "SHELL:-sSTACK_SIZE=8388608"
    "SHELL:-sASYNCIFY=1"
    "SHELL:-sASYNCIFY_STACK_SIZE=262144"
    "SHELL:-sFORCE_FILESYSTEM=1"
    "SHELL:${MH_WEB_LINK_ASSERTIONS}"
    "SHELL:-sMINIFY_HTML=0"
    "SHELL:--shell-file=${MH_SHELL_PATH}"
    "SHELL:--pre-js=${MH_PRE_JS}"
)

set_property(TARGET Player APPEND PROPERTY LINK_DEPENDS "${MH_PRE_JS}" "${MH_SHELL_PATH}")

if(MH_WEB_PREBUILT)
    # The whole of the engine's library goes in: some of it is reached only from JavaScript
    # or by objects that register themselves.
    target_link_libraries(Player PRIVATE
        "-Wl,--whole-archive" "${MH_WEB_LIB_DIR}/libMostlyHarmlessWeb.a" "-Wl,--no-whole-archive"
        "${MH_WEB_LIB_DIR}/libJolt.a")
    set_property(TARGET Player APPEND PROPERTY LINK_DEPENDS
        "${MH_WEB_LIB_DIR}/libMostlyHarmlessWeb.a" "${MH_WEB_LIB_DIR}/libJolt.a")
else()
    target_link_libraries(Player PRIVATE Jolt)
endif()
