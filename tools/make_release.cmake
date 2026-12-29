# Writes the distribution of the engine (docs/release.md) into a folder, replacing what is there.
# Run by the EngineRelease target after a Release build of everything:
#   cmake -DMH_CONFIG=Release -DMH_SOURCE=<checkout> -DMH_BUILD=<checkout>/build
#         -DMH_DEST=<folder> -DMH_EDITOR=<Editor.exe> -P tools/make_release.cmake
# Any other configuration does nothing.

if(NOT MH_CONFIG STREQUAL "Release")
    return()
endif()
foreach(needed MH_SOURCE MH_BUILD MH_DEST MH_LAUNCHER)
    if(NOT ${needed})
        message(FATAL_ERROR "make_release: ${needed} is not set")
    endif()
endforeach()
get_filename_component(MH_SOURCE "${MH_SOURCE}" ABSOLUTE)
get_filename_component(MH_BUILD "${MH_BUILD}" ABSOLUTE)
get_filename_component(MH_DEST "${MH_DEST}" ABSOLUTE)

# The folder is emptied, so it must be one this script made, or an empty one: never the
# checkout, a folder above it, or a folder with something else in it.
set(marker "${MH_DEST}/mh-engine-release.txt")
string(FIND "${MH_SOURCE}/" "${MH_DEST}/" inside)
if(inside EQUAL 0)
    message(FATAL_ERROR "make_release: ${MH_DEST} is the engine's folder or one above it")
endif()
if(EXISTS "${MH_DEST}")
    file(GLOB present "${MH_DEST}/*" "${MH_DEST}/.*")
    list(FILTER present EXCLUDE REGEX "/\\.\\.?$")
    if(present AND NOT EXISTS "${marker}")
        message(FATAL_ERROR
            "make_release: ${MH_DEST} has files and was not made by this script (no mh-engine-release.txt). "
            "Empty it, or set MH_RELEASE_DIR to another folder.")
    endif()
endif()

# The Debug half: a project's behaviours are debugged against a Debug engine, loaded by a Debug
# editor or player, so the distribution carries those too. They are built here, by the same
# build system, so that they are of the same sources as the Release half.
if(MH_DEBUG_TARGETS)
    message(STATUS "make_release: building Debug (${MH_DEBUG_TARGETS})")
    string(REPLACE "," ";" debug_targets "${MH_DEBUG_TARGETS}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${MH_BUILD}" --config Debug --target ${debug_targets}
        RESULT_VARIABLE debug_result
        OUTPUT_VARIABLE debug_output
        ERROR_VARIABLE debug_output)
    if(NOT debug_result EQUAL 0)
        string(LENGTH "${debug_output}" debug_length)
        if(debug_length GREATER 3000)
            math(EXPR debug_from "${debug_length} - 3000")
            string(SUBSTRING "${debug_output}" ${debug_from} -1 debug_output)
        endif()
        message(FATAL_ERROR
            "make_release: the Debug build failed, so the folder was left as it was. "
            "A Debug editor or game left open keeps its files from being written.\n${debug_output}")
    endif()
endif()

# The engine for the browser: the library a web build links when the engine's sources are not
# there. The editor builds it; without emsdk it is left out and the web tab of the
# distribution will say what is missing.
set(web_lib "${MH_BUILD}/web/lib")
if(MH_EDITOR AND EXISTS "${MH_EDITOR}")
    message(STATUS "make_release: building the engine for the web (first time, minutes)")
    execute_process(COMMAND "${MH_EDITOR}" --build-web-engine RESULT_VARIABLE web_result OUTPUT_QUIET ERROR_QUIET)
    if(NOT web_result EQUAL 0)
        message(WARNING "make_release: the engine's web library was not built (is emsdk installed?). "
                        "The distribution will not be able to Build Game > Web.")
        set(web_lib "")
    endif()
endif()

# Everything the distribution needs must be there before the old one is taken away.
set(required
    "${MH_SOURCE}/CMakePresets.json"
    "${MH_SOURCE}/Game/CMakeLists.txt"
    "${MH_SOURCE}/Game/Standalone/CMakeLists.txt"
    "${MH_SOURCE}/Web/CMakeLists.txt"
    "${MH_SOURCE}/Content/ui/pause.json"
    "${MH_SOURCE}/Content/Content/engine_splash.png"
    "${MH_SOURCE}/Content/Content/engine_icon.png"
    "${MH_SOURCE}/tools/mh_editor_mcp/pyproject.toml"
    "${MH_SOURCE}/docs/guide/index.md"
    "${MH_BUILD}/CMakeCache.txt"
    "${MH_BUILD}/mh-behaviour-host.cmake"
    "${MH_BUILD}/lib/Release/MostlyHarmless.lib"
    "${MH_BUILD}/bin/Release/MostlyHarmless.dll"
    "${MH_BUILD}/bin/Editor/Release/Editor.exe"
    "${MH_BUILD}/bin/Game/Release/Game.exe"
    "${MH_BUILD}/lib/Debug/MostlyHarmless.lib"
    "${MH_BUILD}/bin/Debug/MostlyHarmless.dll"
    "${MH_BUILD}/bin/Editor/Debug/Editor.exe"
    "${MH_BUILD}/bin/Game/Debug/Game.exe"
    "${MH_BUILD}/_deps/json-src/include"
    "${MH_BUILD}/_deps/sdl2-src/include"
    "${MH_LAUNCHER}"
)
foreach(path ${required})
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "make_release: ${path} is missing; the folder was left as it was")
    endif()
endforeach()

file(REMOVE_RECURSE "${MH_DEST}")
file(MAKE_DIRECTORY "${MH_DEST}")

file(COPY "${MH_SOURCE}/CMakePresets.json" DESTINATION "${MH_DEST}")
file(COPY "${MH_SOURCE}/Game/CMakeLists.txt" "${MH_SOURCE}/Game/behaviour-host.cmake.in" DESTINATION "${MH_DEST}/Game")
file(COPY "${MH_SOURCE}/Game/src" "${MH_SOURCE}/Game/Standalone" DESTINATION "${MH_DEST}/Game")
file(COPY "${MH_SOURCE}/Engine/include" "${MH_SOURCE}/Engine/resources" DESTINATION "${MH_DEST}/Engine")
file(COPY "${MH_SOURCE}/Web/CMakeLists.txt" "${MH_SOURCE}/Web/pre.js" "${MH_SOURCE}/Web/shell.html.in"
          "${MH_SOURCE}/Web/made-with.png" DESTINATION "${MH_DEST}/Web")
file(COPY "${MH_SOURCE}/Web/src" DESTINATION "${MH_DEST}/Web")
file(COPY "${MH_SOURCE}/Content/input.json" DESTINATION "${MH_DEST}/Content")
file(COPY "${MH_SOURCE}/Content/ui/pause.json" "${MH_SOURCE}/Content/ui/ui_atlas.png" DESTINATION "${MH_DEST}/Content/ui")
file(COPY "${MH_SOURCE}/Content/Content/engine_splash.png" "${MH_SOURCE}/Content/Content/engine_icon.png"
     DESTINATION "${MH_DEST}/Content/Content")
# The editor's MCP server, which a project's .mcp.json starts, and the docs its guide tool serves.
file(COPY "${MH_SOURCE}/tools/mh_editor_mcp" DESTINATION "${MH_DEST}/tools"
     PATTERN ".venv" EXCLUDE
     PATTERN "__pycache__" EXCLUDE
     PATTERN "*.egg-info" EXCLUDE
     PATTERN "*.log" EXCLUDE)
file(COPY "${MH_SOURCE}/docs" DESTINATION "${MH_DEST}")
file(COPY "${MH_SOURCE}/LICENSE" "${MH_SOURCE}/THIRD_PARTY.md" DESTINATION "${MH_DEST}")
file(COPY "${MH_SOURCE}/licenses" DESTINATION "${MH_DEST}")
file(COPY "${MH_SOURCE}/Content/ui/fonts" DESTINATION "${MH_DEST}/Content/ui")
file(COPY "${MH_SOURCE}/Content/Behaviours/PauseMenu.h" "${MH_SOURCE}/Content/Behaviours/PauseMenu.cpp"
     DESTINATION "${MH_DEST}/Content/Behaviours")

file(COPY "${MH_BUILD}/CMakeCache.txt" "${MH_BUILD}/mh-behaviour-host.cmake" DESTINATION "${MH_DEST}/build")
foreach(config Release Debug)
    file(COPY "${MH_BUILD}/lib/${config}/MostlyHarmless.lib" DESTINATION "${MH_DEST}/build/lib/${config}")
    file(COPY "${MH_BUILD}/bin/${config}/MostlyHarmless.dll" DESTINATION "${MH_DEST}/build/bin/${config}")
endforeach()
file(COPY "${MH_BUILD}/_deps/json-src/include" DESTINATION "${MH_DEST}/build/_deps/json-src")
file(COPY "${MH_BUILD}/_deps/sdl2-src/include" DESTINATION "${MH_DEST}/build/_deps/sdl2-src")
# The editor and the player as they were built, without what running them leaves behind.
foreach(program Editor Game)
    foreach(config Release Debug)
    file(COPY "${MH_BUILD}/bin/${program}/${config}" DESTINATION "${MH_DEST}/build/bin/${program}"
         PATTERN "behaviour-hot" EXCLUDE
         PATTERN "editor.ini" EXCLUDE
         PATTERN "*.log" EXCLUDE
         PATTERN "crash.txt" EXCLUDE
         PATTERN "*.dmp" EXCLUDE
         PATTERN "*.bak" EXCLUDE
         PATTERN "*.pdb" EXCLUDE
         PATTERN "*.ilk" EXCLUDE
         PATTERN "*.exp" EXCLUDE)
    endforeach()
endforeach()
if(web_lib AND EXISTS "${web_lib}/libMostlyHarmlessWeb.a" AND EXISTS "${web_lib}/libJolt.a")
    file(COPY "${web_lib}/libMostlyHarmlessWeb.a" "${web_lib}/libJolt.a" "${web_lib}/emsdk-version.txt"
         DESTINATION "${MH_DEST}/build/web/lib")
endif()

# Launchers in the base folder: the EditorLauncher program (Editor/src/LauncherMain.cpp), which
# has the editor's icon and starts the editor from where it is itself. Not .lnk shortcuts: a
# shortcut holds an absolute path and would break when the folder is moved to a tester's
# machine. The copy with "debug" in its name starts the Debug editor. Each editor writes its log
# beside its launcher (mheditor.log, mheditordebug.log).
file(COPY_FILE "${MH_LAUNCHER}" "${MH_DEST}/mheditor.exe")
file(COPY_FILE "${MH_LAUNCHER}" "${MH_DEST}/mheditordebug.exe")

string(TIMESTAMP made "%Y-%m-%d %H:%M")
file(WRITE "${marker}"
    "Mostly Harmless Engine, a distribution made ${made} by tools/make_release.cmake.\n"
    "This folder is replaced whole by the next Release build of the engine: keep nothing here.\n"
    "docs/release.md says what it carries.\n")
message(STATUS "make_release: ${MH_DEST} is ready")
