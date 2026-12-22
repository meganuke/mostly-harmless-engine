cmake_minimum_required(VERSION 3.20)
project(MostlyHarmlessEngine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

include(CTest)
include(FetchContent)

# Linux: a program finds the engine's libraries beside itself, wherever its folder is moved to.
if (UNIX AND NOT APPLE)
    set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
    set(CMAKE_BUILD_RPATH "$ORIGIN")
endif()

# macOS: the same, in its own words. A library is asked for as @rpath/<its file> and a program
# looks for it beside itself. 11.0 is the first macOS for Apple Silicon.
if (APPLE)
    set(CMAKE_MACOSX_RPATH ON)
    set(CMAKE_BUILD_RPATH "@loader_path")
    if (NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Oldest macOS the programs run on" FORCE)
    endif()
endif()

# An ARM processor (Apple Silicon) has none of the x86 instruction sets Jolt is asked for below.
set(MH_CPU_IS_ARM OFF)
if (CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$" OR CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
    set(MH_CPU_IS_ARM ON)
endif()

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)

FetchContent_Declare(
    SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-2.32.8
    GIT_SHALLOW TRUE
)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
)

FetchContent_MakeAvailable(SDL2 json)

# OpenAL Soft — DYNAMIC ONLY (shared DLL). Never static-link Soft into MostlyHarmless.dll.
# Static Soft is unsupported for ship (LGPL + replaceable Soft DLL policy). See docs/audio.md.
set(LIBTYPE SHARED CACHE STRING "OpenAL Soft library type (SHARED required)" FORCE)
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_TESTS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_CONFIG OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_HRTF_DATA OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL_AMBDEC_PRESETS OFF CACHE BOOL "" FORCE)
set(ALSOFT_UPDATE_BUILD_VERSION OFF CACHE BOOL "" FORCE)
# Soft backend SDL2 is optional and off by default; keep it off to avoid dual SDL2 ownership.
set(ALSOFT_BACKEND_SDL2 OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_SDL3 OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    OpenALSoft
    GIT_REPOSITORY https://github.com/kcat/openal-soft.git
    GIT_TAG 1.24.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(OpenALSoft)

if (TARGET OpenAL)
    set_target_properties(OpenAL PROPERTIES FOLDER ThirdParty)
    get_target_property(_mh_openal_type OpenAL TYPE)
    message(STATUS "OpenAL Soft target TYPE: ${_mh_openal_type} (must be SHARED_LIBRARY)")
endif()


# Jolt — static into MostlyHarmless.dll. Options MUST be set before MakeAvailable.
# Jolt's Build/CMakeLists.txt defaults will fight us if left alone:
#   USE_STATIC_MSVC_RUNTIME_LIBRARY ON  -> would switch the tree to /MT
#   OVERRIDE_CXX_FLAGS ON               -> would clobber Debug /Od /RTC1
#   ENABLE_ALL_WARNINGS ON              -> /Wall /WX on the Jolt target
#   FLOATING_POINT_EXCEPTIONS_ENABLED ON
#   INTERPROCEDURAL_OPTIMIZATION ON     -> LTO; skipped for compile time
#   JPH_USE_DX12 / VK / MTL ON          -> 5.6.0 GPU compute; needs extra SDKs
#   USE_AVX2 ON (Jolt default)          -> Jolt.cmake puts /arch:AVX2 PUBLIC
#                                          on the Jolt target, so the whole
#                                          MostlyHarmless.dll compiles as AVX2.
#                                          PINNED: accept AVX2 for the DLL.
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS ON CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(CROSS_PLATFORM_DETERMINISTIC OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED OFF CACHE BOOL "" FORCE)
set(OBJECT_LAYER_BITS 16 CACHE STRING "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DISTRIBUTION OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DISTRIBUTION OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
if (MH_CPU_IS_ARM)
    set(USE_SSE4_1 OFF CACHE BOOL "" FORCE)
    set(USE_SSE4_2 OFF CACHE BOOL "" FORCE)
    set(USE_AVX OFF CACHE BOOL "" FORCE)
    set(USE_AVX2 OFF CACHE BOOL "" FORCE)
else()
    set(USE_SSE4_1 ON CACHE BOOL "" FORCE)
    set(USE_SSE4_2 ON CACHE BOOL "" FORCE)
    set(USE_AVX ON CACHE BOOL "" FORCE)
    set(USE_AVX2 ON CACHE BOOL "" FORCE)
endif()
set(USE_AVX512 OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG v5.6.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR Build
)
FetchContent_MakeAvailable(JoltPhysics)

if (TARGET Jolt)
    set_target_properties(Jolt PROPERTIES FOLDER ThirdParty POSITION_INDEPENDENT_CODE ON)
    get_target_property(MH_JOLT_COMPILE_OPTIONS Jolt INTERFACE_COMPILE_OPTIONS)
    get_target_property(MH_JOLT_COMPILE_DEFS Jolt INTERFACE_COMPILE_DEFINITIONS)
    message(STATUS "Jolt INTERFACE_COMPILE_OPTIONS: ${MH_JOLT_COMPILE_OPTIONS}")
    message(STATUS "Jolt INTERFACE_COMPILE_DEFINITIONS: ${MH_JOLT_COMPILE_DEFS}")
endif()


# Recast and Detour (zlib licence) — static into MostlyHarmless.dll, for the navigation mesh
# (Engine/src/Navigation.cpp). Only the sources are fetched: SOURCE_SUBDIR names a folder
# that is not there, so the project's own CMake (demo, tests, install) is not run, and the
# library is built here from the two parts the engine uses. The browser build compiles the
# same sources from build/_deps/recastnavigation-src (Web/engine.cmake).
FetchContent_Declare(
    recastnavigation
    GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
    GIT_TAG v1.6.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR mh-sources-only
)
FetchContent_MakeAvailable(recastnavigation)
file(GLOB MH_RECAST_SOURCES
    "${recastnavigation_SOURCE_DIR}/Recast/Source/*.cpp"
    "${recastnavigation_SOURCE_DIR}/Detour/Source/*.cpp"
)
add_library(MHRecast STATIC ${MH_RECAST_SOURCES})
target_include_directories(MHRecast PUBLIC
    "${recastnavigation_SOURCE_DIR}/Recast/Include"
    "${recastnavigation_SOURCE_DIR}/Detour/Include"
)
set_target_properties(MHRecast PROPERTIES FOLDER ThirdParty POSITION_INDEPENDENT_CODE ON)
if (MSVC)
    target_compile_options(MHRecast PRIVATE /W0)
endif()

# FreeType — static into MostlyHarmless.dll (FTL/GPL dual; we use FTL).
# FT_DISABLE_HARFBUZZ stays on: this FreeType must not search for a system HarfBuzz.
# The engine calls HarfBuzz itself (fetched below, after the freetype target exists).
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
set(_mh_ft_saved_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG VER-2-13-3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(freetype)
set(BUILD_SHARED_LIBS "${_mh_ft_saved_shared}" CACHE BOOL "" FORCE)
unset(_mh_ft_saved_shared)
if (TARGET freetype)
    set_target_properties(freetype PROPERTIES FOLDER ThirdParty POSITION_INDEPENDENT_CODE ON)
endif()

# HarfBuzz 10.4.0 — static into MostlyHarmless.dll.
# Do not set HB_HAVE_FREETYPE here. HarfBuzz turns that on when TARGET freetype
# already exists, then links that target and skips find_package.
set(HB_BUILD_SUBSET OFF CACHE BOOL "" FORCE)
set(HB_BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(HB_HAVE_GLIB OFF CACHE BOOL "" FORCE)
set(HB_HAVE_ICU OFF CACHE BOOL "" FORCE)
set(HB_HAVE_GOBJECT OFF CACHE BOOL "" FORCE)
set(HB_HAVE_INTROSPECTION OFF CACHE BOOL "" FORCE)
set(_mh_hb_saved_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    harfbuzz
    GIT_REPOSITORY https://github.com/harfbuzz/harfbuzz.git
    GIT_TAG 10.4.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(harfbuzz)
set(BUILD_SHARED_LIBS "${_mh_hb_saved_shared}" CACHE BOOL "" FORCE)
unset(_mh_hb_saved_shared)
if (TARGET harfbuzz)
    set_target_properties(harfbuzz PROPERTIES FOLDER ThirdParty POSITION_INDEPENDENT_CODE ON)
    if (MSVC)
        target_compile_options(harfbuzz PRIVATE /bigobj /wd4244 /wd4267)
    endif()
endif()

# meshoptimizer 0.25 — static into MostlyHarmless.dll. It cuts a mesh into clusters and
# simplifies them for virtualized geometry (Engine/src/Import/VirtualMeshBuild.cpp).
set(_mh_mo_saved_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG v0.25
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(meshoptimizer)
set(BUILD_SHARED_LIBS "${_mh_mo_saved_shared}" CACHE BOOL "" FORCE)
unset(_mh_mo_saved_shared)
if (TARGET meshoptimizer)
    set_target_properties(meshoptimizer PROPERTIES FOLDER ThirdParty POSITION_INDEPENDENT_CODE ON)
endif()

# The Visual C++ runtime the programs are built against (vcruntime140, msvcp140 and theirs),
# copied beside the editor and the player so that a machine without it, or with an older one,
# still runs them: a tester's machine has no Visual Studio. An older msvcp140.dll does not say
# so, the program just closes. The distribution (tools/make_release.cmake) and a packaged game
# (Editor/src/GameBuild.cpp) take them from those folders. The release ones go beside the Debug
# programs too: the WebGPU DLL uses the release runtime in every configuration. The debug
# runtime may not be redistributed; a Debug program needs Visual Studio on the machine.
set(MH_VC_RUNTIME_DLLS "")
if (MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    set(CMAKE_INSTALL_UCRT_LIBRARIES FALSE)
    include(InstallRequiredSystemLibraries)
    set(MH_VC_RUNTIME_DLLS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
    if (NOT MH_VC_RUNTIME_DLLS)
        message(WARNING "The Visual C++ runtime DLLs were not found; the editor and the player "
                        "will need the Visual C++ Redistributable installed where they run.")
    endif()
endif()
function(mh_copy_vc_runtime target)
    if (MH_VC_RUNTIME_DLLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${MH_VC_RUNTIME_DLLS} $<TARGET_FILE_DIR:${target}>
            VERBATIM)
    endif()
endfunction()

# The editor builds on Windows, Linux and macOS: elsewhere it is left out unless asked for.
if (WIN32 OR UNIX)
    set(MH_BUILD_EDITOR_DEFAULT ON)
else()
    set(MH_BUILD_EDITOR_DEFAULT OFF)
endif()
option(MH_BUILD_EDITOR "Build the editor" ${MH_BUILD_EDITOR_DEFAULT})

add_subdirectory(Engine)
add_subdirectory(Game)
if (MH_BUILD_EDITOR)
    add_subdirectory(Editor)
endif()
add_subdirectory(Bench)

# Debug symbols for the Release programs (Visual C++): a .pdb beside each, which turns the
# address a crash report gives into a function and a line. The code that runs is the same:
# /OPT:REF and /OPT:ICF are named because /DEBUG would otherwise turn them off, and
# /PDBALTPATH keeps this machine's folders out of the program (only the .pdb's file name is
# written into it). The .pdb files stay in the build folder: neither the distribution
# (tools/make_release.cmake) nor a packaged game (Editor/src/GameBuild.cpp) copies them.
if (MSVC)
    foreach(_mh_target MostlyHarmless Game Editor)
        if (TARGET ${_mh_target})
            target_compile_options(${_mh_target} PRIVATE $<$<CONFIG:Release>:/Zi>)
            target_link_options(${_mh_target} PRIVATE
                $<$<CONFIG:Release>:/DEBUG>
                $<$<CONFIG:Release>:/OPT:REF>
                $<$<CONFIG:Release>:/OPT:ICF>
                $<$<CONFIG:Release>:/PDBALTPATH:$<TARGET_FILE_BASE_NAME:${_mh_target}>.pdb>)
        endif()
    endforeach()
endif()

# The distribution (docs/release.md). Building everything in Release ends by writing it into
# MH_RELEASE_DIR, replacing what is there: the editor, the player, the engine's libraries (the
# one for the web too, which the editor builds) and what a project compiles against. Other
# configurations do nothing here. Set MH_RELEASE_DIR to an empty string to turn it off.
set(MH_RELEASE_DIR "${CMAKE_SOURCE_DIR}/../MHEngineRelease" CACHE PATH "Where a Release build writes the distribution")
if(MH_RELEASE_DIR AND TARGET Editor AND TARGET EditorLauncher)
    # What the Debug half of the distribution is made of.
    set(MH_RELEASE_DEBUG_TARGETS "Editor,Game,MostlyHarmless")
    if(TARGET MostlyHarmlessWebGpu)
        string(APPEND MH_RELEASE_DEBUG_TARGETS ",MostlyHarmlessWebGpu")
    endif()
    if(TARGET BlendCook)
        string(APPEND MH_RELEASE_DEBUG_TARGETS ",BlendCook")
    endif()
    add_custom_target(EngineRelease ALL
        COMMAND ${CMAKE_COMMAND}
            -DMH_CONFIG=$<CONFIG>
            "-DMH_SOURCE=${CMAKE_SOURCE_DIR}"
            "-DMH_BUILD=${CMAKE_BINARY_DIR}"
            "-DMH_DEST=${MH_RELEASE_DIR}"
            "-DMH_EDITOR=$<TARGET_FILE:Editor>"
            "-DMH_LAUNCHER=$<TARGET_FILE:EditorLauncher>"
            "-DMH_DEBUG_TARGETS=${MH_RELEASE_DEBUG_TARGETS}"
            -P "${CMAKE_SOURCE_DIR}/tools/make_release.cmake"
        COMMENT "Writing the distribution (Release only)"
        VERBATIM)
    add_dependencies(EngineRelease Editor EditorLauncher Game MostlyHarmless)
    if(TARGET MostlyHarmlessWebGpu)
        add_dependencies(EngineRelease MostlyHarmlessWebGpu)
    endif()
    if(TARGET BlendCook)
        add_dependencies(EngineRelease BlendCook)
    endif()
endif()

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Game)
