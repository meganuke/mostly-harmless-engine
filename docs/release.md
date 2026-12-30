# What a distribution of the engine carries

The editor, the player and what a project needs to compile its behaviours and build its game,
in Debug and in Release, without the engine's own sources.

```
MostlyHarmless/
  mheditor.exe                      launchers with the editor's icon: each starts the editor
  mheditordebug.exe                 of its configuration from where the folder is now, and
                                    that editor writes its log beside them (mheditor.log,
                                    mheditordebug.log)
  CMakePresets.json
  Game/CMakeLists.txt
  Game/src/                         the player's sources: Build Game compiles them with the
  Game/Standalone/CMakeLists.txt    project's behaviours into the game's one executable
  Engine/include/
  Engine/resources/                 app.rc and app.ico, the executable's icon
  Web/CMakeLists.txt                the web player of a project: its own few sources,
  Web/src/main.cpp                  compiled with the project's behaviours and linked
  Web/pre.js                        against the engine's library for the web
  Web/shell.html.in
  Web/made-with.png
  Content/
    input.json
    ui/pause.json
    ui/ui_atlas.png
    ui/fonts/default.fnt
    ui/fonts/default.png
    ui/fonts/DejaVuSans.ttf         the pause menu's font
    ui/fonts/DejaVuSans.LICENSE.txt
    Behaviours/PauseMenu.h
    Behaviours/PauseMenu.cpp
    Content/engine_splash.png       the splash screen and the icon a new project starts with
    Content/engine_icon.png
  tools/mh_editor_mcp/              the editor's MCP server, which a project's .mcp.json starts
  docs/                             the documentation, this file included; docs/guide is what
                                    the guide tool returns
  LICENSE                           the engine's license, and those of the libraries it uses
  THIRD_PARTY.md
  licenses/
  build/
    CMakeCache.txt
    mh-behaviour-host.cmake
    lib/Release/MostlyHarmless.lib
    lib/Debug/MostlyHarmless.lib
    bin/Release/MostlyHarmless.dll
    bin/Debug/MostlyHarmless.dll
    _deps/json-src/include/
    _deps/sdl2-src/include/
    bin/Editor/Release/            the editor and the player, each with the engine DLL it
    bin/Editor/Debug/              loads: a project's behaviours are compiled in the
    bin/Game/Release/              configuration of the editor or player that loads them
    bin/Game/Debug/
    web/lib/libMostlyHarmlessWeb.a   the engine compiled for the browser, optimized, once:
    web/lib/libJolt.a               Editor.exe --build-web-engine writes these
    web/lib/emsdk-version.txt
```

`build/mh-behaviour-host.cmake` tells its paths from where it is, so the folder can be put
anywhere on the user's machine.

The four program folders also hold the Visual C++ runtime the programs were built against
(`vcruntime140*.dll`, `msvcp140*.dll`, `concrt140.dll`; `mh_copy_vc_runtime` in the root
`CMakeLists.txt` copies them after each build of the editor and of the player). So the Release
editor and player start on a machine that has no runtime installed or an older one, which
otherwise closes them at once with no message; Build Game copies them into a packaged game for
the same reason. The debug runtime may not be given away: the Debug editor and player need
Visual Studio on the machine.

The folder carries no project. Opened with no project named, the editor shows its start
window (`docs/editor-mcp.md`, Which project). The first time on a machine the window has no
project to list, and offers to make `Documents/MostlyHarmless/FirstProject`.

What is the user's is kept outside the folder, so a new copy of it opens as the last one was
left: the projects opened (`editor.json`), where the editor's windows are (`layout.ini`) and
the agents of its panel (`agents.json`).

| System | Folder |
| --- | --- |
| Windows | `%APPDATA%\MostlyHarmless` |
| macOS | `~/Library/Application Support/MostlyHarmless` |
| Linux | `$XDG_CONFIG_HOME/MostlyHarmless`, or `~/.config/MostlyHarmless` |

What a user needs installed: Visual Studio 2026 with the C++ workload (its CMake and Ninja
are used when they are not on the PATH), to compile behaviours and build a game; the editor
itself opens without it. For Build Game > Web, also emsdk, of the version
`build/web/lib/emsdk-version.txt` names: the editor finds it on the PATH, by the `EMSDK`
variable that emsdk's own `emsdk_env` sets, or in an `emsdk` folder in the user's folder. The
first web build fetches three Emscripten ports (WebGPU, FreeType, HarfBuzz) from the network.

Making it: build everything in Release (the `release` build preset, or the whole solution in
Visual Studio with Release chosen). The last step, the `EngineRelease` target, builds the Debug
editor, player and engine as well (it fails, leaving the folder as it was, when a Debug editor
or game left open keeps them from being written), has the editor
compile the engine for the browser into `build/web/lib` (minutes the first time, seconds when
little changed; left out with a warning when emsdk is not installed) and then
`tools/make_release.cmake` replaces the content of `../MHEngineRelease`, a folder beside the
checkout, with the folder above. That folder is emptied each time: nothing kept there survives. `MH_RELEASE_DIR` in the
CMake cache names another folder, or turns the step off when empty; a folder that has files
and was not made by this step is refused. Building one target (`--target Editor`) does not
run it.

A web build from the distribution compiles only the player's few sources and the project's
behaviours, but still takes about three minutes: nearly all of it is the link, which
optimizes the whole program.

Debug and Release: the Debug editor compiles a project's behaviours in Debug and loads them,
so they can be stepped through in Visual Studio; Build Game > development packages the Debug
player with them, and optimized the Release one. The engine's own debug symbols (`.pdb`) are
not in the folder: a call stack shows the project's code by name and the engine's by address.
The build that made the distribution keeps them, also for Release (`build/bin/Release`,
`build/bin/Editor/Release`, `build/bin/Game/Release`), and they resolve those addresses as
long as that build is not made again. When the editor crashes it writes the module, the kind
of access and the call stack into its log, and a dump (`mheditor.dmp`, the log's name with
`.dmp`) beside it.

If Build Game cannot compile the one executable (a missing `Game/src`, no compiler), the
package is still made, with the stock player and `GameBehaviours.dll`, and the editor's log
says why.
